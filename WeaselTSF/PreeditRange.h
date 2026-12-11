#pragma once

#include "stdafx.h"
#include <WeaselIPCData.h>

namespace weasel {
namespace tsf {

inline HRESULT SetPreeditSelection(TfEditCookie ec,
                                   ITfContext* context,
                                   ITfRange* range) {
  TF_SELECTION selection = {};
  selection.range = range;
  selection.style.ase = TF_AE_NONE;
  return context->SetSelection(ec, 1, &selection);
}

inline bool SetPreeditCaret(TfEditCookie ec,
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
  if (cursor > 0 && cursor < length &&
      preedit.str[cursor - 1] >= 0xd800 && preedit.str[cursor - 1] <= 0xdbff &&
      preedit.str[cursor] >= 0xdc00 && preedit.str[cursor] <= 0xdfff)
    return false;
  if (cursor < 0 || cursor >= length) {
    return range->Collapse(ec, TF_ANCHOR_END) == S_OK &&
           SetPreeditSelection(ec, context, range) == S_OK;
  }

  // Some text stores accept Collapse but fail or truncate ShiftStart. The
  // resulting range must not become the selection unless the shift completed.
  LONG shifted = 0;
  return range->Collapse(ec, TF_ANCHOR_START) == S_OK &&
         (cursor == 0 ||
          (range->ShiftStart(ec, cursor, &shifted, nullptr) == S_OK &&
           shifted == cursor)) &&
         SetPreeditSelection(ec, context, range) == S_OK;
}

inline bool RangeMatchesPreedit(TfEditCookie ec,
                                ITfRange* range,
                                const std::wstring& preedit) {
  if (preedit.empty()) {
    BOOL empty = FALSE;
    return range->IsEmpty(ec, &empty) == S_OK && empty;
  }
  std::wstring text(preedit.size() + 1, L'\0');
  ULONG count = 0;
  return range->GetText(ec, 0, text.data(), static_cast<ULONG>(text.size()),
                        &count) == S_OK &&
         text.compare(0, count, preedit) == 0;
}

inline bool HasOriginalStart(ITfRange* range, LONG originalStart) {
  if (originalStart < 0)
    return true;
  com_ptr<ITfRangeACP> acp;
  LONG start, length;
  return range->QueryInterface(&acp) == S_OK && acp &&
         acp->GetExtent(&start, &length) == S_OK && start == originalStart;
}

inline bool SyncPreeditRange(TfEditCookie ec,
                             ITfComposition* composition,
                             ITfRange* writtenRange,
                             const std::wstring& preedit,
                             LONG originalStart,
                             ITfRange** updatedRange) {
  com_ptr<ITfRange> range;
  if (composition->GetRange(&range) != S_OK || !range)
    return false;

  const auto startsAtWrite = [&] {
    BOOL same = FALSE;
    return range->IsEqualStart(ec, writtenRange, TF_ANCHOR_START, &same) ==
               S_OK &&
           same;
  };
  if (!startsAtWrite() || !HasOriginalStart(writtenRange, originalStart))
    return false;
  if (!RangeMatchesPreedit(ec, range, preedit)) {
    // The range used for SetText can expand even when the composition does
    // not. Only use boundaries grounded in the original write.
    if (!RangeMatchesPreedit(ec, writtenRange, preedit) ||
        composition->ShiftEnd(ec, writtenRange) != S_OK)
      return false;
    range.Release();
    if (composition->GetRange(&range) != S_OK || !range || !startsAtWrite() ||
        !RangeMatchesPreedit(ec, range, preedit))
      return false;
  }
  *updatedRange = range.Detach();
  return true;
}
}  // namespace tsf
}  // namespace weasel
