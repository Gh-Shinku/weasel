#include "stdafx.h"

#include <WeaselIPCData.h>
#include <WeaselInputTrace.h>
#include <thread>
#include <shellapi.h>
#include <tlhelp32.h>
#include "WeaselTSF.h"
#include "CandidateList.h"
#include "LanguageBar.h"
#include "Compartment.h"
#include "ResponseParser.h"

namespace {
SRWLOCK inputTraceLock = SRWLOCK_INIT;
unsigned inputTraceUsers = 0;
}  // namespace

static void error_message(const WCHAR* msg) {
  static DWORD next_tick = 0;
  DWORD now = GetTickCount();
  if (now > next_tick) {
    next_tick = now + 10000;  // (ms)
    MessageBox(NULL, msg, get_weasel_ime_name().c_str(), MB_ICONERROR | MB_OK);
  }
}

WeaselTSF::WeaselTSF() {
  AcquireSRWLockExclusive(&inputTraceLock);
  if (inputTraceUsers++ == 0)
    TraceLoggingRegister(g_weaselInputTrace);
  ReleaseSRWLockExclusive(&inputTraceLock);
  _cRef = 1;

  _dwThreadMgrEventSinkCookie = TF_INVALID_COOKIE;

  _dwTextEditSinkCookie = TF_INVALID_COOKIE;
  _dwTextLayoutSinkCookie = TF_INVALID_COOKIE;
  _dwThreadFocusSinkCookie = TF_INVALID_COOKIE;
  _fTestKeyDownPending = FALSE;
  _fTestKeyUpPending = FALSE;

  _cand = new CCandidateList(this);

  DllAddRef();
}

WeaselTSF::~WeaselTSF() {
  AcquireSRWLockExclusive(&inputTraceLock);
  if (--inputTraceUsers == 0)
    TraceLoggingUnregister(g_weaselInputTrace);
  ReleaseSRWLockExclusive(&inputTraceLock);
  DllRelease();
}

STDMETHODIMP WeaselTSF::QueryInterface(REFIID riid, void** ppvObject) {
  if (ppvObject == NULL)
    return E_INVALIDARG;

  *ppvObject = NULL;

  if (IsEqualIID(riid, IID_IUnknown) ||
      IsEqualIID(riid, IID_ITfTextInputProcessor))
    *ppvObject = (ITfTextInputProcessor*)this;
  else if (IsEqualIID(riid, IID_ITfTextInputProcessorEx))
    *ppvObject = (ITfTextInputProcessorEx*)this;
  else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink))
    *ppvObject = (ITfThreadMgrEventSink*)this;
  else if (IsEqualIID(riid, IID_ITfTextEditSink))
    *ppvObject = (ITfTextEditSink*)this;
  else if (IsEqualIID(riid, IID_ITfTextLayoutSink))
    *ppvObject = (ITfTextLayoutSink*)this;
  else if (IsEqualIID(riid, IID_ITfKeyEventSink))
    *ppvObject = (ITfKeyEventSink*)this;
  else if (IsEqualIID(riid, IID_ITfCompositionSink))
    *ppvObject = (ITfCompositionSink*)this;
  else if (IsEqualIID(riid, IID_ITfThreadFocusSink))
    *ppvObject = (ITfThreadFocusSink*)this;
  else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider))
    *ppvObject = (ITfDisplayAttributeProvider*)this;

  if (*ppvObject) {
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) WeaselTSF::AddRef() {
  return ++_cRef;
}

STDMETHODIMP_(ULONG) WeaselTSF::Release() {
  LONG cr = --_cRef;

  assert(_cRef >= 0);

  if (_cRef == 0)
    delete this;

  return cr;
}

STDMETHODIMP WeaselTSF::Activate(ITfThreadMgr* pThreadMgr,
                                 TfClientId tfClientId) {
  return ActivateEx(pThreadMgr, tfClientId, 0U);
}

STDMETHODIMP WeaselTSF::Deactivate() {
  _AbortComposition();
  m_client.EndSession();

  _InitTextEditSink(com_ptr<ITfDocumentMgr>());

  _UninitThreadMgrEventSink();

  _UninitKeyEventSink();
  _UninitPreservedKey();

  _UninitLanguageBar();

  _UninitCompartment();

  _UninitThreadFocusSink();

  _pThreadMgr = NULL;

  _tfClientId = TF_CLIENTID_NULL;

  _cand->DestroyAll();

  return S_OK;
}

STDMETHODIMP WeaselTSF::ActivateEx(ITfThreadMgr* pThreadMgr,
                                   TfClientId tfClientId,
                                   DWORD dwFlags) {
  LoadWeaselLogLevelFromRegistry();
  com_ptr<ITfDocumentMgr> pDocMgrFocus;
  _activateFlags = dwFlags;

  _pThreadMgr = pThreadMgr;
  _tfClientId = tfClientId;

  if (!_InitThreadMgrEventSink())
    goto ExitError;

  if ((_pThreadMgr->GetFocus(&pDocMgrFocus) == S_OK) &&
      (pDocMgrFocus != NULL)) {
    _InitTextEditSink(pDocMgrFocus);
  }

  if (!_InitKeyEventSink())
    goto ExitError;

  // if (!_InitDisplayAttributeGuidAtom())
  //	goto ExitError;
  //	some app might init failed because it not provide DisplayAttributeInfo,
  // like some opengl stuff
  _InitDisplayAttributeGuidAtom();

  if (!_InitPreservedKey())
    goto ExitError;

  if (!_InitLanguageBar())
    goto ExitError;

  if (!_IsKeyboardOpen())
    _SetKeyboardOpen(TRUE);

  if (!_InitCompartment())
    goto ExitError;
  if (!_InitThreadFocusSink())
    goto ExitError;

  _EnsureServerConnected(true);

  return S_OK;

ExitError:
  Deactivate();
  return E_FAIL;
}

STDMETHODIMP WeaselTSF::OnSetThreadFocus() {
  WEASEL_INPUT_TRACE("ThreadFocus", TraceLoggingBool(true, "Focused"),
                     TraceLoggingUInt32(_focusGeneration, "Generation"));
  const ULONGLONG now = GetTickCount64();
  constexpr ULONGLONG kToggleRegRefreshMs = 5000;
  if (_lastToggleRegTick == 0 ||
      (now - _lastToggleRegTick) >= kToggleRegRefreshMs) {
    _lastToggleRegTick = now;
    std::wstring _ToggleImeOnOpenClose{};
    RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\weasel",
                      L"ToggleImeOnOpenClose", _ToggleImeOnOpenClose);
    _isToOpenClose = (_ToggleImeOnOpenClose == L"yes");
  }
  if (!_isToOpenClose && !_IsKeyboardOpen()) {
    _reopeningKeyboard = true;
    _SetKeyboardOpen(TRUE);
    _reopeningKeyboard = false;
  }
  _hasLastInputRect = false;
  // Never start a new session during focus transitions
  // (e.g. Alt-Tab switcher or non-typing windows with no active session).
  if (m_client.Echo()) {
    _serverConnected = true;
    _lastEchoTick = now;
    m_client.ProcessKeyEvent(0);
    weasel::ResponseParser parser(NULL, NULL, &_status, NULL, &_cand->style());
    bool ok = m_client.GetResponseData(std::ref(parser));
    if (ok)
      _UpdateLanguageBar(_status);
  } else {
    _serverConnected = false;
    _lastEchoTick = 0;
  }
  return S_OK;
}
STDMETHODIMP WeaselTSF::OnKillThreadFocus() {
  WEASEL_INPUT_TRACE("ThreadFocus", TraceLoggingBool(false, "Focused"),
                     TraceLoggingUInt32(_focusGeneration, "Generation"));
  _AbortComposition();
  return S_OK;
}
BOOL WeaselTSF::_InitThreadFocusSink() {
  com_ptr<ITfSource> pSource;
  if (FAILED(_pThreadMgr->QueryInterface(&pSource)))
    return FALSE;
  if (FAILED(pSource->AdviseSink(IID_ITfThreadFocusSink,
                                 (ITfThreadFocusSink*)this,
                                 &_dwThreadFocusSinkCookie)))
    return FALSE;
  return TRUE;
}
void WeaselTSF::_UninitThreadFocusSink() {
  if (_dwThreadFocusSinkCookie == TF_INVALID_COOKIE)
    return;
  com_ptr<ITfSource> pSource;
  if (FAILED(_pThreadMgr->QueryInterface(&pSource)))
    return;
  pSource->UnadviseSink(_dwThreadFocusSinkCookie);
  _dwThreadFocusSinkCookie = TF_INVALID_COOKIE;
}

STDMETHODIMP WeaselTSF::OnActivated(REFCLSID clsid,
                                    REFGUID guidProfile,
                                    BOOL isActivated) {
  if (!IsEqualCLSID(clsid, c_clsidTextService)) {
    return S_OK;
  }

  if (isActivated) {
    _ShowLanguageBar(TRUE);
    _UpdateLanguageBar(_status);
  } else {
    _AbortComposition();
    _ShowLanguageBar(FALSE);
  }
  return S_OK;
}

static unsigned int retry = 0;

bool WeaselTSF::_EnsureServerConnected(bool forceEcho) {
  const ULONGLONG now = GetTickCount64();
  constexpr ULONGLONG kEchoIntervalMs = 1000;
  if (!forceEcho && _serverConnected &&
      (now - _lastEchoTick) < kEchoIntervalMs) {
    return true;
  }
  WeaselInputTraceTimer timer("ServerConnectionCheck");
  if (!m_client.Echo()) {
    _serverConnected = false;
    _lastEchoTick = 0;
    constexpr ULONGLONG kReconnectCooldownMs = 500;
    if (!forceEcho && _lastReconnectAttemptTick != 0 &&
        (now - _lastReconnectAttemptTick) < kReconnectCooldownMs) {
      return false;
    }
    _lastReconnectAttemptTick = now;
    if (m_client.StartSession()) {
      weasel::ResponseParser parser(nullptr, nullptr, &_status, nullptr,
                                    &_cand->style());
      if (m_client.GetResponseData(std::ref(parser))) {
        if (_pComposition || _pendingCompositionEdits) {
          DLOG(INFO) << "Rime session restarted with an active TSF composition";
          _AbortComposition();
        }
        _resetEngineComposition = false;
        _UpdateLanguageBar(_status);
      }
      _serverConnected = true;
      _lastEchoTick = GetTickCount64();
      retry = 0;
      return true;
    }
    retry++;
    if (retry >= 6) {
      HANDLE hMutex = CreateMutex(NULL, TRUE, L"WeaselDeployerExclusiveMutex");
      const DWORD mutexErr = GetLastError();
      const auto count_server_process = []() -> int {
        int count = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
          return 0;
        PROCESSENTRY32 pe;
        pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe)) {
          do {
            if (_wcsicmp(pe.szExeFile, L"WeaselServer.exe") == 0)
              count++;
          } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
        return count;
      };
      if (mutexErr != ERROR_ALREADY_EXISTS && !m_client.Echo() &&
          !count_server_process()) {
        std::wstring dir = _GetRootDir();
        std::thread th([dir]() {
          ShellExecuteW(NULL, L"open", (dir + L"\\start_service.bat").c_str(),
                        NULL, dir.c_str(), SW_HIDE);
        });
        th.detach();
      }
      if (hMutex) {
        CloseHandle(hMutex);
      }
      retry = 0;
    }
    return false;
  } else {
    _serverConnected = true;
    _lastEchoTick = now;
    retry = 0;
    return true;
  }
}
