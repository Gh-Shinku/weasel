#include "stdafx.h"
#include "WeaselTSF.h"
#include "EditSession.h"
#include "CandidateList.h"
#include "PreeditRange.h"
#include <WeaselInputTrace.h>
#include <utility>

namespace {
HRESULT GetSelectionRange(TfEditCookie ec,
                          ITfContext* context,
                          ITfRange** range) {
  TF_SELECTION selection = {};
  ULONG count = 0;
  const HRESULT hr =
      context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &count);
  if (hr != S_OK || count != 1 || !selection.range)
    return E_FAIL;
  *range = selection.range;
  return S_OK;
}

bool GetCompositionRect(TfEditCookie ec,
                        ITfContext* context,
                        ITfComposition* composition,
                        bool enhancedPosition,
                        RECT& rect) {
  com_ptr<ITfContextView> view;
  if (context->GetActiveView(&view) != S_OK || !view)
    return false;

  com_ptr<ITfRange> range;
  if (composition && composition->GetRange(&range) == S_OK && range)
    range->Collapse(ec, TF_ANCHOR_START);
  else
    GetSelectionRange(ec, context, &range);

  BOOL clipped = FALSE;
  if (!range || view->GetTextExt(ec, range, &rect, &clipped) != S_OK ||
      rect.top == rect.bottom) {
    return false;
  }
  if (enhancedPosition) {
    RECT windowRect;
    if (::GetWindowRect(::GetForegroundWindow(), &windowRect) &&
        !PtInRect(&windowRect, POINT{rect.left, rect.top})) {
      POINT caret = {};
      ::GetCaretPos(&caret);
      OffsetRect(&rect, windowRect.left + caret.x - rect.left,
                 windowRect.top + caret.y - rect.top);
    }
  }
  return true;
}

class CEndCompositionEditSession : public CEditSession {
 public:
  CEndCompositionEditSession(WeaselTSF* service,
                             ITfContext* context,
                             ITfComposition* composition,
                             BOOL clear,
                             std::wstring preedit)
      : CEditSession(service, context),
        _composition(composition),
        _clear(clear),
        _preedit(std::move(preedit)) {}

  STDMETHODIMP DoEditSession(TfEditCookie ec) {
    com_ptr<ITfRange> range;
    if (_composition->GetRange(&range) == S_OK && range) {
      _pTextService->_ClearCompositionDisplayAttributes(ec, _pContext, range);
      if (_clear && weasel::tsf::RangeMatchesPreedit(ec, range, _preedit))
        range->SetText(ec, 0, L"", 0);
    }
    return _composition->EndComposition(ec);
  }

 private:
  com_ptr<ITfComposition> _composition;
  BOOL _clear;
  const std::wstring _preedit;
};

}  // namespace

class CGetTextExtentEditSession : public CEditSession {
 public:
  CGetTextExtentEditSession(WeaselTSF* service,
                            ITfContext* context,
                            ITfComposition* composition,
                            bool enhancedPosition)
      : CEditSession(service, context),
        _generation(service->_focusGeneration),
        _composition(composition),
        _enhancedPosition(enhancedPosition) {}

  STDMETHODIMP DoEditSession(TfEditCookie ec) {
    RECT rect;
    if (_generation == _pTextService->_focusGeneration &&
        _pContext == _pTextService->_pEditSessionContext &&
        _composition == _pTextService->_pComposition &&
        _pTextService->_status.composing &&
        GetCompositionRect(ec, _pContext, _composition, _enhancedPosition,
                           rect)) {
      _pTextService->_SetCompositionPosition(rect);
    }
    return S_OK;
  }

 private:
  const unsigned _generation;
  com_ptr<ITfComposition> _composition;
  bool _enhancedPosition;
};

bool WeaselTSF::_StartComposition(TfEditCookie ec, ITfContext* context) {
  com_ptr<ITfInsertAtSelection> insert;
  com_ptr<ITfRange> range;
  com_ptr<ITfContextComposition> contextComposition;
  com_ptr<ITfComposition> composition;
  if (context->QueryInterface(&insert) != S_OK ||
      insert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &range) !=
          S_OK ||
      !range || range->Collapse(ec, TF_ANCHOR_END) != S_OK ||
      context->QueryInterface(&contextComposition) != S_OK ||
      contextComposition->StartComposition(ec, range, this, &composition) !=
          S_OK ||
      !composition) {
    return false;
  }
  _pComposition = composition;
  _pCompositionContext = context;
  return true;
}

bool WeaselTSF::_EndInlinePreedit(TfEditCookie ec, ITfContext* context) {
  auto composition = _pComposition;
  if (!composition)
    return _inlinePreedit.empty();
  com_ptr<ITfRange> range;
  if (composition->GetRange(&range) != S_OK || !range ||
      !weasel::tsf::RangeMatchesPreedit(ec, range, _inlinePreedit))
    return false;

  auto preedit = std::move(_inlinePreedit);
  _inlinePreedit.clear();
  _ClearCompositionDisplayAttributes(ec, context, range);
  if (!_IsCurrentComposition(composition))
    return preedit.empty();
  if (!preedit.empty() && range->SetText(ec, 0, L"", 0) != S_OK) {
    if (_IsCurrentComposition(composition))
      _inlinePreedit = std::move(preedit);
    return false;
  }
  if (_IsCurrentComposition(composition)) {
    if (composition->EndComposition(ec) != S_OK)
      return false;
    if (_IsCurrentComposition(composition))
      _FinalizeComposition();
  }
  return true;
}

bool WeaselTSF::_UpdateInlinePreedit(TfEditCookie ec,
                                     ITfContext* context,
                                     const weasel::Text& preedit) {
  if (!_pComposition && !_StartComposition(ec, context)) {
    WEASEL_INPUT_TRACE("PreeditFailure", TraceLoggingString("start", "Stage"));
    return false;
  }

  auto composition = _pComposition;
  com_ptr<ITfRange> writtenRange;
  if (composition->GetRange(&writtenRange) != S_OK || !writtenRange ||
      !weasel::tsf::RangeMatchesPreedit(ec, writtenRange, _inlinePreedit)) {
    WEASEL_INPUT_TRACE("PreeditFailure",
                       TraceLoggingString("old-range", "Stage"));
    return false;
  }

  LONG originalStart = -1;
  if (_inlinePreedit != preedit.str) {
    com_ptr<ITfRangeACP> acp;
    if (writtenRange->QueryInterface(&acp) == S_OK && acp) {
      LONG length;
      if (acp->GetExtent(&originalStart, &length) != S_OK)
        originalStart = -1;
    }
    // Keep the boundary of our actual write across insertions at either end.
    // The host's composing range has its own gravity and is checked separately.
    if (writtenRange->SetGravity(ec, TF_GRAVITY_BACKWARD, TF_GRAVITY_FORWARD) !=
        S_OK) {
      WEASEL_INPUT_TRACE("PreeditFailure",
                         TraceLoggingString("gravity", "Stage"));
      return false;
    }
    auto previous = std::exchange(_inlinePreedit, preedit.str);
    const HRESULT hr = writtenRange->SetText(
        ec, 0, preedit.str.c_str(), static_cast<LONG>(preedit.str.size()));
    if (hr != S_OK) {
      WEASEL_INPUT_TRACE("PreeditFailure",
                         TraceLoggingString("write", "Stage"),
                         TraceLoggingHResult(hr, "Result"));
      if (_IsCurrentComposition(composition))
        _inlinePreedit = std::move(previous);
      return false;
    }
  }
  com_ptr<ITfRange> fullRange;
  if (!_IsCurrentComposition(composition))
    return false;
  if (!weasel::tsf::SyncPreeditRange(ec, composition, writtenRange, preedit.str,
                                     originalStart, &fullRange)) {
    WEASEL_INPUT_TRACE("PreeditFailure",
                       TraceLoggingString("verify-range", "Stage"),
                       TraceLoggingUInt64(preedit.str.size(), "PreeditUnits"));
    // An incomplete composing span may still leave a verified write range.
    // Remove only that exact temporary text before switching to floating UI.
    if (!_IsCurrentComposition(composition) ||
        !weasel::tsf::HasOriginalStart(writtenRange, originalStart) ||
        !weasel::tsf::RangeMatchesPreedit(ec, writtenRange, preedit.str))
      return false;
    _inlinePreedit.clear();
    if (writtenRange->SetText(ec, 0, L"", 0) != S_OK &&
        _IsCurrentComposition(composition))
      _inlinePreedit = preedit.str;
    return false;
  }
  if (!_IsCurrentComposition(composition) ||
      !_SetCompositionDisplayAttributes(ec, context, fullRange) ||
      !_IsCurrentComposition(composition) ||
      !weasel::tsf::SetPreeditCaret(ec, context, fullRange, preedit)) {
    WEASEL_INPUT_TRACE("PreeditFailure",
                       TraceLoggingString("attributes-or-caret", "Stage"));
    return false;
  }
  return _IsCurrentComposition(composition);
}

void WeaselTSF::_ApplyCompositionResponse(TfEditCookie ec,
                                          ITfContext* pContext,
                                          const std::wstring& commit,
                                          const weasel::Context& context,
                                          const weasel::Status& status,
                                          const weasel::Config& config) {
  const auto generation = _focusGeneration;
  if (_pComposition && _pCompositionContext != pContext) {
    _InvalidateComposition(true);
    return;
  }

  _status = status;
  _committed = !commit.empty();
  if (!commit.empty()) {
    _useFloatingPreedit = false;
    com_ptr<ITfComposition> composition = _pComposition;
    com_ptr<ITfRange> range;
    if (composition) {
      if (composition->GetRange(&range) != S_OK || !range ||
          !weasel::tsf::RangeMatchesPreedit(ec, range, _inlinePreedit)) {
        _InvalidateComposition();
        return;
      }
      // The host may terminate the composition from inside SetText. Committed
      // text must survive that callback even when it equals the old preedit.
      _ClearCompositionDisplayAttributes(ec, pContext, range);
      if (generation != _focusGeneration)
        return;
      if (!_IsCurrentComposition(composition)) {
        _InvalidateComposition();
        return;
      }
      _inlinePreedit.clear();
      if (range->SetText(ec, 0, commit.c_str(),
                         static_cast<LONG>(commit.length())) != S_OK) {
        _InvalidateComposition();
        return;
      }
      if (_IsCurrentComposition(composition)) {
        if (composition->EndComposition(ec) != S_OK) {
          _InvalidateComposition();
          return;
        }
        if (_IsCurrentComposition(composition))
          _FinalizeComposition();
      }
    } else {
      com_ptr<ITfInsertAtSelection> insert;
      if (pContext->QueryInterface(&insert) != S_OK ||
          insert->InsertTextAtSelection(ec, 0, commit.c_str(),
                                        static_cast<LONG>(commit.length()),
                                        &range) != S_OK) {
        _InvalidateComposition();
        return;
      }
    }
    if (generation == _focusGeneration && range &&
        range->Collapse(ec, TF_ANCHOR_END) == S_OK)
      weasel::tsf::SetPreeditSelection(ec, pContext, range);
  }

  if (generation != _focusGeneration)
    return;
  if (!status.composing) {
    _useFloatingPreedit = false;
    if (!_EndInlinePreedit(ec, pContext)) {
      _InvalidateComposition();
      return;
    }
    _cand->EndUI();
    _UpdateLanguageBar(status);
    return;
  }

  bool inlinePreedit = config.inline_preedit && !_useFloatingPreedit;
  if (inlinePreedit && !_UpdateInlinePreedit(ec, pContext, context.preedit)) {
    if (generation != _focusGeneration)
      return;
    DLOG(INFO) << "Host could not maintain the inline preedit range";
    _useFloatingPreedit = true;
    inlinePreedit = false;
    WEASEL_INPUT_TRACE("FloatingPreedit",
                       TraceLoggingUInt64(context.preedit.str.size(),
                                          "PreeditUnits"),
                       TraceLoggingUInt32(_focusGeneration, "Generation"));
  }
  if (generation != _focusGeneration)
    return;
  if (!inlinePreedit && !_EndInlinePreedit(ec, pContext)) {
    _InvalidateComposition();
    return;
  }

  if (generation != _focusGeneration)
    return;
  _cand->StartUI(pContext);
  RECT rect;
  if (GetCompositionRect(ec, pContext, _pComposition,
                         _cand->style().enhanced_position, rect)) {
    _SetCompositionPosition(rect);
  } else if (!_hasLastInputRect) {
    com_ptr<ITfContextView> view;
    RECT screen;
    if (pContext->GetActiveView(&view) == S_OK && view &&
        view->GetScreenExt(&screen) == S_OK && !IsRectEmpty(&screen)) {
      _SetCompositionPosition(
          RECT{screen.left, screen.top, screen.left, screen.top});
    }
  }
  // A host can report TF_E_NOLAYOUT while it updates its text store. Publish
  // candidates at the last position and let OnLayoutChange relocate them.
  if (generation == _focusGeneration) {
    _cand->UpdateUI(context, status, inlinePreedit);
    _UpdateLanguageBar(status);
  }
}

void WeaselTSF::_EndComposition(BOOL clear) {
  com_ptr<ITfContext> context = _pCompositionContext;
  com_ptr<ITfComposition> composition = _pComposition;
  auto preedit = std::move(_inlinePreedit);
  _FinalizeComposition();
  _cand->EndUI();
  if (context && composition) {
    com_ptr<ITfEditSession> edit;
    edit.Attach(new CEndCompositionEditSession(this, context, composition,
                                               clear, std::move(preedit)));
    HRESULT result;
    context->RequestEditSession(_tfClientId, edit,
                                TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &result);
  }
}

BOOL WeaselTSF::_UpdateCompositionWindow(com_ptr<ITfContext> pContext) {
  com_ptr<ITfEditSession> edit;
  edit.Attach(new CGetTextExtentEditSession(this, pContext, _pComposition,
                                            _cand->style().enhanced_position));
  HRESULT result = E_FAIL;
  return SUCCEEDED(pContext->RequestEditSession(
             _tfClientId, edit, TF_ES_ASYNCDONTCARE | TF_ES_READ, &result)) &&
         SUCCEEDED(result);
}

void WeaselTSF::_SetCompositionPosition(const RECT& rc) {
  if (!_hasLastInputRect || !EqualRect(&rc, &_lastInputRect)) {
    _lastInputRect = rc;
    _hasLastInputRect = true;
    m_client.UpdateInputPosition(rc);
  }
  _cand->UpdateInputPosition(rc);
}

STDMETHODIMP WeaselTSF::OnCompositionTerminated(TfEditCookie ecWrite,
                                                ITfComposition* pComposition) {
  if (!_IsCurrentComposition(pComposition))
    return S_OK;

  WEASEL_INPUT_TRACE("HostTerminatedComposition",
                     TraceLoggingUInt64(_inlinePreedit.size(), "PreeditUnits"),
                     TraceLoggingBool(_status.composing, "RimeComposing"),
                     TraceLoggingUInt32(_focusGeneration, "Generation"));
  com_ptr<ITfContext> context = _pCompositionContext;
  std::wstring preedit = std::move(_inlinePreedit);
  _FinalizeComposition();
  if (preedit.empty())
    return S_OK;

  // The host has removed TSF's composing property. Erase our temporary text
  // while we still have a write cookie, but preserve any host edits to it.
  com_ptr<ITfRange> range;
  if (pComposition->GetRange(&range) == S_OK && range) {
    if (weasel::tsf::RangeMatchesPreedit(ecWrite, range, preedit)) {
      _ClearCompositionDisplayAttributes(ecWrite, context, range);
      if (range->SetText(ecWrite, TF_ST_CORRECTION, L"", 0) == S_OK) {
        _useFloatingPreedit = true;
        return S_OK;
      }
    }
  }

  _InvalidateComposition();
  return S_OK;
}

void WeaselTSF::_InvalidateComposition(bool clear) {
  WEASEL_INPUT_TRACE("CompositionInvalidated",
                     TraceLoggingBool(clear, "Clear"),
                     TraceLoggingUInt32(_focusGeneration, "Generation"));
  // Drop queued edits and clear Rime before the next key. This can run in a
  // host callback that already holds the document lock.
  ++_focusGeneration;
  _pendingCompositionEdits = 0;
  _status.composing = false;
  _resetEngineComposition = true;
  _useFloatingPreedit = false;
  _fTestKeyDownPending = _fTestKeyUpPending = FALSE;
  _hasLastInputRect = false;
  _lastResponseHadCandidates = false;
  _pEditSessionContext.Release();
  _EndComposition(clear);
  DLOG(INFO) << "Invalidated TSF composition and queued updates";
}

void WeaselTSF::_AbortComposition(bool clear) {
  const bool composing = _IsComposing() || _status.composing ||
                         _pendingCompositionEdits != 0 ||
                         _resetEngineComposition;
  if (composing) {
    WEASEL_INPUT_TRACE("CompositionAborted",
                       TraceLoggingBool(clear, "Clear"),
                       TraceLoggingUInt32(_focusGeneration, "Generation"));
  }
  ++_focusGeneration;
  _pendingCompositionEdits = 0;
  _hasLastInputRect = false;
  _lastResponseHadCandidates = false;
  _fTestKeyDownPending = _fTestKeyUpPending = FALSE;
  _status.composing = false;
  _useFloatingPreedit = false;
  _committed = TRUE;
  _EndComposition(clear);
  _pEditSessionContext.Release();
  if (isImmersive())
    _cand->Destroy();
  if (composing)
    _resetEngineComposition = !m_client.ClearComposition();
}

void WeaselTSF::_FinalizeComposition() {
  _pComposition.Release();
  _pCompositionContext.Release();
  _inlinePreedit.clear();
}

BOOL WeaselTSF::_IsComposing() {
  return _pComposition != nullptr;
}

BOOL WeaselTSF::_IsCurrentComposition(ITfComposition* pComposition) {
  return _pComposition && _pComposition == pComposition;
}
