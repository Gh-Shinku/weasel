#include "../../WeaselTSF/KeyboardOpenPolicy.h"
#include "../../WeaselTSF/PreeditRange.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
  if (!condition)
    throw std::runtime_error(message);
}

// Model a TSF text store whose ranges move independently of the composing span.
class Range : public ITfRangeACP {
 public:
  Range(const std::wstring& text, LONG start, LONG end)
      : text(text), start(start), end(end) {}

  STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
    *object = nullptr;
    if (iid != __uuidof(IUnknown) && iid != __uuidof(ITfRange) &&
        (iid != __uuidof(ITfRangeACP) || !acp))
      return E_NOINTERFACE;
    *object = static_cast<ITfRangeACP*>(this);
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs; }
  STDMETHODIMP_(ULONG) Release() override { return --refs; }

  STDMETHODIMP GetText(TfEditCookie,
                       DWORD,
                       WCHAR* buffer,
                       ULONG max,
                       ULONG* count) override {
    *count = static_cast<ULONG>((std::min)(size_t(end - start), size_t(max)));
    text.copy(buffer, *count, start);
    return S_OK;
  }
  STDMETHODIMP IsEmpty(TfEditCookie, BOOL* empty) override {
    *empty = start == end;
    return S_OK;
  }
  STDMETHODIMP IsEqualStart(TfEditCookie,
                            ITfRange* other,
                            TfAnchor anchor,
                            BOOL* equal) override {
    auto* range = static_cast<Range*>(other);
    *equal = start == (anchor == TF_ANCHOR_START ? range->start : range->end);
    return S_OK;
  }
  STDMETHODIMP GetExtent(LONG* anchor, LONG* length) override {
    *anchor = start;
    *length = end - start;
    return S_OK;
  }
  STDMETHODIMP Collapse(TfEditCookie, TfAnchor anchor) override {
    start = end = anchor == TF_ANCHOR_START ? start : end;
    return S_OK;
  }
  STDMETHODIMP ShiftStart(TfEditCookie,
                          LONG requested,
                          LONG* shifted,
                          const TF_HALTCOND*) override {
    *shifted = (std::min)(requested, maxShift);
    start += *shifted;
    end = (std::max)(start, end);
    return S_OK;
  }

  STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR*, LONG) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftEnd(TfEditCookie,
                        LONG,
                        LONG*,
                        const TF_HALTCOND*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
  STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP Clone(ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
  STDMETHODIMP SetExtent(LONG, LONG) override { return E_NOTIMPL; }

  const std::wstring& text;
  LONG start;
  LONG end;
  LONG maxShift = LONG_MAX;
  bool acp = true;

 private:
  ULONG refs = 1;
};

class Composition : public ITfComposition {
 public:
  explicit Composition(Range& active) : active(active) {}

  STDMETHODIMP QueryInterface(REFIID, void**) override { return E_NOTIMPL; }
  STDMETHODIMP_(ULONG) AddRef() override { return 1; }
  STDMETHODIMP_(ULONG) Release() override { return 1; }
  STDMETHODIMP GetRange(ITfRange** result) override {
    *result = &active;
    active.AddRef();
    return S_OK;
  }
  STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange* range) override {
    ++shiftCalls;
    if (shiftResult == S_OK && applyShift)
      active.end = static_cast<Range*>(range)->end;
    return shiftResult;
  }
  STDMETHODIMP EndComposition(TfEditCookie) override { return E_NOTIMPL; }

  Range& active;
  HRESULT shiftResult = S_OK;
  bool applyShift = true;
  int shiftCalls = 0;
};

void TestRange(const std::wstring& preedit, bool acp) {
  using weasel::tsf::SyncPreeditRange;

  const std::wstring document = L">" + preedit + L"<" + preedit;
  const LONG start = 1;
  const LONG end = start + static_cast<LONG>(preedit.size());
  Range written(document, start, end);
  written.acp = acp;
  const LONG originalStart = acp ? start : -1;

  for (LONG hostEnd = start; hostEnd <= end + 1; ++hostEnd) {
    Range current(document, start, hostEnd);
    Composition composition(current);
    com_ptr<ITfRange> accepted;
    Require(SyncPreeditRange(0, &composition, &written, preedit, originalStart,
                             &accepted),
            "a verifiable write range should fix the composing boundary");
    Require(current.end == end, "host composing span must match the write");
  }

  if (end > start) {
    Range current(document, start, end - 1);
    Composition composition(current);
    for (const HRESULT result : {E_FAIL, S_OK}) {
      composition.shiftResult = result;
      composition.applyShift = false;
      com_ptr<ITfRange> accepted;
      Require(!SyncPreeditRange(0, &composition, &written, preedit,
                                originalStart, &accepted) &&
                  !accepted,
              "failed or ineffective ShiftEnd must not publish a range");
    }
    composition.shiftCalls = 0;
    Range wrong(document, start, end + 1);
    wrong.acp = acp;
    com_ptr<ITfRange> accepted;
    Require(!SyncPreeditRange(0, &composition, &wrong, preedit, originalStart,
                              &accepted) &&
                composition.shiftCalls == 0,
            "a range containing host text must never be adopted");
  }

  Range elsewhere(document, end + 1,
                  end + 1 + static_cast<LONG>(preedit.size()));
  Composition other(elsewhere);
  com_ptr<ITfRange> accepted;
  Require(
      !SyncPreeditRange(0, &other, &written, preedit, originalStart, &accepted),
      "equal text at a different position is not the same composition");
  if (acp) {
    Require(!SyncPreeditRange(0, &other, &elsewhere, preedit, originalStart,
                              &accepted),
            "matching ranges must retain the original write anchor");
  }
}

void TestUnsuccessfulCaretShift() {
  const std::wstring text = L"abcd";
  Range range(text, 0, static_cast<LONG>(text.size()));
  range.maxShift = 0;
  weasel::Text preedit(text);
  preedit.attributes.emplace_back(0, 4, weasel::HIGHLIGHTED);
  preedit.attributes.back().range.cursor = 2;
  // Passing no context also detects an accidental SetSelection on failure.
  Require(!weasel::tsf::SetPreeditCaret(0, nullptr, &range, preedit),
          "an incomplete shift must stop before publishing the caret");

  const std::wstring emoji = L"a\U0001f642b";
  Range emojiRange(emoji, 0, static_cast<LONG>(emoji.size()));
  weasel::Text splitSurrogate(emoji);
  splitSurrogate.attributes.emplace_back(0, 4, weasel::HIGHLIGHTED);
  splitSurrogate.attributes.back().range.cursor = 2;
  Require(!weasel::tsf::SetPreeditCaret(0, nullptr, &emojiRange, splitSurrogate),
          "a caret must not split a UTF-16 surrogate pair");
}
}  // namespace

int main() {
  try {
    using weasel::tsf::ShouldToggleAsciiOnKeyboardClose;
    for (bool open : {false, true}) {
      for (bool focused : {false, true}) {
        Require(!ShouldToggleAsciiOnKeyboardClose(open, focused, false),
                "host keyboard status must not change Rime's mode");
        Require(ShouldToggleAsciiOnKeyboardClose(open, focused, true) ==
                    (!open && focused),
                "the keyboard shortcut only applies to a focused close");
      }
    }
    for (const auto& preedit : {std::wstring(), std::wstring(L"a"),
                                std::wstring(L"any length or segments"),
                                std::wstring(L"\u4e2d\u6587\U0001f642")}) {
      TestRange(preedit, true);
      TestRange(preedit, false);
    }
    TestUnsuccessfulCaretShift();
    std::cout << "Preedit range regressions passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
