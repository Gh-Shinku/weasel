#include "stdafx.h"
#include "WeaselTSF.h"
#include "CandidateList.h"
#include <WeaselInputTrace.h>

STDMETHODIMP WeaselTSF::OnInitDocumentMgr(ITfDocumentMgr* pDocMgr) {
  return S_OK;
}

STDMETHODIMP WeaselTSF::OnUninitDocumentMgr(ITfDocumentMgr* pDocMgr) {
  return S_OK;
}

STDMETHODIMP WeaselTSF::OnSetFocus(ITfDocumentMgr* pDocMgrFocus,
                                   ITfDocumentMgr* pDocMgrPrevFocus) {
  WEASEL_INPUT_TRACE("DocumentFocus",
                     TraceLoggingBool(pDocMgrFocus != nullptr, "Focused"),
                     TraceLoggingUInt32(_focusGeneration, "Generation"));
  _InitTextEditSink(pDocMgrFocus);
  com_ptr<ITfContext> context;
  if (pDocMgrFocus)
    pDocMgrFocus->GetTop(&context);
  _UpdatePreeditDocument(context);
  _cand->OnDocumentFocus(pDocMgrFocus);

  return S_OK;
}

STDMETHODIMP WeaselTSF::OnPushContext(ITfContext* pContext) {
  return S_OK;
}

STDMETHODIMP WeaselTSF::OnPopContext(ITfContext* pContext) {
  if (_pEditSessionContext == pContext || _pCompositionContext == pContext)
    _InvalidateComposition(true);
  return S_OK;
}

void WeaselTSF::_UpdatePreeditDocument(ITfContext* context) {
  if ((_pEditSessionContext && _pEditSessionContext != context) ||
      (_pCompositionContext && _pCompositionContext != context))
    _InvalidateComposition(true);
}

BOOL WeaselTSF::_InitThreadMgrEventSink() {
  ITfSource* pSource;
  if (_pThreadMgr->QueryInterface(IID_ITfSource, (void**)&pSource) != S_OK)
    return FALSE;
  if (pSource->AdviseSink(IID_ITfThreadMgrEventSink,
                          (ITfThreadMgrEventSink*)this,
                          &_dwThreadMgrEventSinkCookie) != S_OK) {
    _dwThreadMgrEventSinkCookie = TF_INVALID_COOKIE;
    pSource->Release();
    return FALSE;
  }
  pSource->Release();
  return TRUE;
}

void WeaselTSF::_UninitThreadMgrEventSink() {
  ITfSource* pSource;
  if (_dwThreadMgrEventSinkCookie == TF_INVALID_COOKIE)
    return;
  if (SUCCEEDED(_pThreadMgr->QueryInterface(IID_ITfSource, (void**)&pSource))) {
    pSource->UnadviseSink(_dwThreadMgrEventSinkCookie);
    pSource->Release();
  }
  _dwThreadMgrEventSinkCookie = TF_INVALID_COOKIE;
}
