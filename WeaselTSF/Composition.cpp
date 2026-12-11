#include "stdafx.h"
#include "WeaselTSF.h"
#include "EditSession.h"
#include "CandidateList.h"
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

void SetCaret(TfEditCookie ec, ITfContext* context, ITfRange* range) {
  TF_SELECTION selection = {};
  selection.range = range;
  selection.style.ase = TF_AE_NONE;
  context->SetSelection(ec, 1, &selection);
}

void SetPreeditCaret(TfEditCookie ec,
                     ITfContext* context,
                     ITfRange* range,
                     const weasel::Text& preedit) {
  LONG cursor = -1;
  for (const auto& attribute : preedit.attributes) {
    if (attribute.type == weasel::HIGHLIGHTED) {
      cursor = attribute.range.cursor;
      break;
    }
  }

  const LONG length = static_cast<LONG>(preedit.str.size());
  if (cursor < 0 || cursor >= length) {
    if (range->Collapse(ec, TF_ANCHOR_END) == S_OK)
      SetCaret(ec, context, range);
    return;
  }

  // Some text stores accept Collapse but fail or truncate ShiftStart. The
  // resulting range must not become the selection unless the shift completed.
  LONG shifted = 0;
  if (range->Collapse(ec, TF_ANCHOR_START) == S_OK &&
      (cursor == 0 ||
       (range->ShiftStart(ec, cursor, &shifted, nullptr) == S_OK &&
        shifted == cursor))) {
    SetCaret(ec, context, range);
  }
}

bool RangeMatchesPreedit(TfEditCookie ec,
                         ITfRange* range,
                         const std::wstring& preedit) {
  std::wstring text(preedit.size() + 1, L'\0');
  ULONG count = 0;
  return range->GetText(ec, 0, text.data(), static_cast<ULONG>(text.size()),
                        &count) == S_OK &&
         text.compare(0, count, preedit) == 0;
}

bool SyncPreeditRange(TfEditCookie ec,
                      ITfComposition* composition,
                      ITfRange* writtenRange,
                      const std::wstring& preedit,
                      ITfRange** updatedRange) {
  com_ptr<ITfRange> range;
  if (composition->GetRange(&range) != S_OK || !range)
    return false;

  // Some hosts leave the composition end at the old boundary after SetText.
  // Extend it only if the whole proposed range contains exactly our preedit.
  LONG endOrder;
  if (range->CompareEnd(ec, writtenRange, TF_ANCHOR_END, &endOrder) == S_OK &&
      endOrder != 0 && RangeMatchesPreedit(ec, writtenRange, preedit)) {
    if (composition->ShiftEnd(ec, writtenRange) != S_OK)
      return false;
    range = writtenRange;
  }

  com_ptr<ITfRangeACP> acp;
  if (range->QueryInterface(&acp) == S_OK && acp) {
    LONG start, length;
    if (acp->GetExtent(&start, &length) == S_OK &&
        length != static_cast<LONG>(preedit.size())) {
      com_ptr<ITfRange> expanded;
      com_ptr<ITfRangeACP> expandedAcp;
      if (range->Clone(&expanded) != S_OK ||
          !expanded ||
          expanded->QueryInterface(&expandedAcp) != S_OK ||
          !expandedAcp ||
          expandedAcp->SetExtent(start, static_cast<LONG>(preedit.size())) !=
              S_OK) {
        return false;
      }
      if (!RangeMatchesPreedit(ec, expanded, preedit) ||
          composition->ShiftEnd(ec, expanded) != S_OK) {
        return false;
      }
      range = expanded;
    }
  }
  *updatedRange = range.Detach();
  return true;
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
                             BOOL clear)
      : CEditSession(service, context),
        _composition(composition),
        _clear(clear) {}

  STDMETHODIMP DoEditSession(TfEditCookie ec) {
    com_ptr<ITfRange> range;
    if (_composition->GetRange(&range) == S_OK && range) {
      _pTextService->_ClearCompositionDisplayAttributes(ec, _pContext, range);
      if (_clear)
        range->SetText(ec, 0, L"", 0);
    }
    return _composition->EndComposition(ec);
  }

 private:
  com_ptr<ITfComposition> _composition;
  BOOL _clear;
};

class CGetTextExtentEditSession : public CEditSession {
 public:
  CGetTextExtentEditSession(WeaselTSF* service,
                            ITfContext* context,
                            ITfComposition* composition,
                            bool enhancedPosition)
      : CEditSession(service, context),
        _composition(composition),
        _enhancedPosition(enhancedPosition) {}

  STDMETHODIMP DoEditSession(TfEditCookie ec) {
    RECT rect;
    if (_pTextService->_IsCurrentComposition(_composition) &&
        GetCompositionRect(ec, _pContext, _composition, _enhancedPosition,
                           rect)) {
      _pTextService->_SetCompositionPosition(rect);
    }
    return S_OK;
  }

 private:
  com_ptr<ITfComposition> _composition;
  bool _enhancedPosition;
};
}  // namespace

bool WeaselTSF::_StartComposition(TfEditCookie ec, ITfContext* context) {
  com_ptr<ITfInsertAtSelection> insert;
  com_ptr<ITfRange> range;
  com_ptr<ITfContextComposition> contextComposition;
  com_ptr<ITfComposition> composition;
  if (context->QueryInterface(&insert) != S_OK ||
      insert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &range) !=
          S_OK ||
      !range || context->QueryInterface(&contextComposition) != S_OK ||
      contextComposition->StartComposition(ec, range, this, &composition) !=
          S_OK ||
      !composition) {
    return false;
  }
  _pComposition = composition;
  _pCompositionContext = context;
  range->Collapse(ec, TF_ANCHOR_END);
  SetCaret(ec, context, range);
  return true;
}

void WeaselTSF::_ApplyCompositionResponse(TfEditCookie ec,
                                          ITfContext* pContext,
                                          const std::wstring& commit,
                                          const weasel::Context& context,
                                          const weasel::Status& status,
                                          const weasel::Config& config) {
  const auto generation = _focusGeneration;
  if (_pComposition && _pCompositionContext != pContext)
    _EndComposition(TRUE);

  _status = status;
  _committed = !commit.empty();
  if (!commit.empty()) {
    com_ptr<ITfComposition> composition = _pComposition;
    com_ptr<ITfRange> range;
    bool inserted = false;
    if (composition && composition->GetRange(&range) == S_OK && range) {
      // The host may terminate the composition from inside SetText. Committed
      // text must survive that callback even when it equals the old preedit.
      _inlinePreedit.clear();
      _ClearCompositionDisplayAttributes(ec, pContext, range);
      inserted = range->SetText(ec, 0, commit.c_str(),
                                static_cast<LONG>(commit.length())) == S_OK;
      if (inserted) {
        range->Collapse(ec, TF_ANCHOR_END);
        SetCaret(ec, pContext, range);
      }
    }
    if (composition && _IsCurrentComposition(composition)) {
      _FinalizeComposition();
      composition->EndComposition(ec);
    }
    if (!inserted && generation == _focusGeneration) {
      range.Release();
      com_ptr<ITfInsertAtSelection> insert;
      if (pContext->QueryInterface(&insert) == S_OK &&
          insert->InsertTextAtSelection(ec, 0, commit.c_str(),
                                        static_cast<LONG>(commit.length()),
                                        &range) == S_OK &&
          range) {
        range->Collapse(ec, TF_ANCHOR_END);
        SetCaret(ec, pContext, range);
      }
    }
  }

  if (generation != _focusGeneration)
    return;
  if (!status.composing) {
    com_ptr<ITfComposition> composition = _pComposition;
    _FinalizeComposition();
    if (composition) {
      CEndCompositionEditSession end(this, pContext, composition, TRUE);
      end.DoEditSession(ec);
    }
    _cand->EndUI();
    _UpdateLanguageBar(status);
    return;
  }

  if (!_pComposition)
    _StartComposition(ec, pContext);

  if (_pComposition && config.inline_preedit) {
    com_ptr<ITfComposition> composition = _pComposition;
    com_ptr<ITfRange> range;
    const auto& preedit = context.preedit;
    if (composition->GetRange(&range) == S_OK && range) {
      bool updated = true;
      if (_inlinePreedit != preedit.str) {
        auto previous = std::exchange(_inlinePreedit, preedit.str);
        updated =
            range->SetText(ec, 0, preedit.str.c_str(),
                           static_cast<LONG>(preedit.str.length())) == S_OK;
        if (!updated && _IsCurrentComposition(composition))
          _inlinePreedit = std::move(previous);
      }
      if (updated && _IsCurrentComposition(composition)) {
        com_ptr<ITfRange> fullRange;
        if (SyncPreeditRange(ec, composition, range, preedit.str, &fullRange) &&
            _IsCurrentComposition(composition)) {
          _SetCompositionDisplayAttributes(ec, pContext, fullRange);
          if (_IsCurrentComposition(composition))
            SetPreeditCaret(ec, pContext, fullRange, preedit);
        }
      }
    }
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
    _cand->UpdateUI(context, status);
    _UpdateLanguageBar(status);
  }
}

void WeaselTSF::_EndComposition(BOOL clear) {
  com_ptr<ITfContext> context = _pCompositionContext;
  com_ptr<ITfComposition> composition = _pComposition;
  _FinalizeComposition();
  _cand->EndUI();
  if (context && composition) {
    com_ptr<ITfEditSession> edit;
    edit.Attach(
        new CEndCompositionEditSession(this, context, composition, clear));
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

  com_ptr<ITfContext> context = _pCompositionContext;
  std::wstring preedit = std::move(_inlinePreedit);
  _FinalizeComposition();
  if (preedit.empty())
    return S_OK;

  // The host has removed TSF's composing property. Erase our temporary text
  // while we still have a write cookie, but preserve any host edits to it.
  com_ptr<ITfRange> range;
  if (pComposition->GetRange(&range) == S_OK && range) {
    if (RangeMatchesPreedit(ecWrite, range, preedit)) {
      _ClearCompositionDisplayAttributes(ecWrite, context, range);
      if (range->SetText(ecWrite, TF_ST_CORRECTION, L"", 0) == S_OK)
        return S_OK;
    }
  }

  // The document now owns the text. Drop queued edits and clear Rime before
  // the next key; the termination callback runs under the host's write lock.
  ++_focusGeneration;
  _pendingCompositionEdits = 0;
  _status.composing = false;
  _resetEngineComposition = true;
  DLOG(INFO) << "Host terminated inline preedit with document changes";
  _cand->EndUI();
  return S_OK;
}

void WeaselTSF::_AbortComposition(bool clear) {
  const bool composing = _IsComposing() || _status.composing ||
                         _pendingCompositionEdits != 0 ||
                         _resetEngineComposition;
  ++_focusGeneration;
  _pendingCompositionEdits = 0;
  _hasLastInputRect = false;
  _fTestKeyDownPending = _fTestKeyUpPending = FALSE;
  _status.composing = false;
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
