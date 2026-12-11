#include "stdafx.h"
#include "WeaselTSF.h"
#include "CandidateList.h"
#include "EditSession.h"
#include "ResponseParser.h"

class CUpdateCompositionEditSession : public CEditSession {
  const unsigned _focusGeneration;
  bool _requested = false;

 public:
  CUpdateCompositionEditSession(WeaselTSF* service, ITfContext* context)
      : CEditSession(service, context),
        _focusGeneration(service->_focusGeneration),
        status(service->_status) {}

  ~CUpdateCompositionEditSession() override {
    if (_requested && _focusGeneration == _pTextService->_focusGeneration)
      --_pTextService->_pendingCompositionEdits;
  }

  void Request(TfClientId clientId) {
    const DWORD flags = _pTextService->_pendingCompositionEdits
                            ? TF_ES_ASYNC
                            : TF_ES_ASYNCDONTCARE;
    _requested = true;
    ++_pTextService->_pendingCompositionEdits;
    HRESULT result = E_FAIL;
    const HRESULT hr = _pContext->RequestEditSession(
        clientId, this, flags | TF_ES_READWRITE, &result);
    if ((FAILED(hr) || FAILED(result)) &&
        _focusGeneration == _pTextService->_focusGeneration) {
      DLOG(INFO) << "Host rejected Weasel's TSF write session";
      _pTextService->_InvalidateComposition(true);
    }
  }

  STDMETHODIMP DoEditSession(TfEditCookie ec) {
    if (_focusGeneration != _pTextService->_focusGeneration)
      return S_OK;
    if (_pContext != _pTextService->_pEditSessionContext)
      return S_OK;
    com_ptr<ITfDocumentMgr> focusedDocument;
    com_ptr<ITfDocumentMgr> document;
    com_ptr<ITfContext> focusedContext;
    auto threadMgr = _pTextService->_GetThreadMgr();
    if (!threadMgr || threadMgr->GetFocus(&focusedDocument) != S_OK ||
        _pContext->GetDocumentMgr(&document) != S_OK || !document ||
        focusedDocument != document ||
        focusedDocument->GetTop(&focusedContext) != S_OK ||
        focusedContext != _pContext) {
      if (_focusGeneration == _pTextService->_focusGeneration)
        _pTextService->_InvalidateComposition(true);
      return S_OK;
    }
    if (_focusGeneration != _pTextService->_focusGeneration)
      return S_OK;
    _pTextService->_ApplyCompositionResponse(ec, _pContext, commit, context,
                                             status, config);
    return S_OK;
  }

  std::wstring commit;
  weasel::Context context;
  weasel::Status status;
  weasel::Config config;
};

bool WeaselTSF::_UpdateComposition(ITfContext* pContext, BOOL keyEaten) {
  if (!pContext)
    return false;

  com_ptr<CUpdateCompositionEditSession> edit;
  edit.Attach(new CUpdateCompositionEditSession(this, pContext));
  // The next pipe transaction can overwrite this response before TSF grants
  // the write lock. Parse it now and give the edit session its own snapshot.
  weasel::ResponseParser parser(&edit->commit, &edit->context, &edit->status,
                                &edit->config, &_cand->style());
  if (!m_client.GetResponseData(std::ref(parser))) {
    _serverConnected = false;
    _lastEchoTick = 0;
    return false;
  }
  if (!keyEaten && !_IsComposing() && !_status.composing &&
      !edit->status.composing && edit->commit.empty() &&
      _pendingCompositionEdits == 0) {
    _status = edit->status;
    _committed = FALSE;
    _UpdateLanguageBar(_status);
    return true;
  }

  _pEditSessionContext = pContext;
  edit->Request(_tfClientId);
  return true;
}
