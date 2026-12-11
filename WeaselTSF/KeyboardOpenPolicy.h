#pragma once

namespace weasel {
namespace tsf {

inline bool ShouldToggleAsciiOnKeyboardClose(bool keyboardOpen,
                                             bool threadFocused,
                                             bool explicitShortcut) {
  // Host open/close notifications alone do not express a Rime mode change.
  return !keyboardOpen && threadFocused && explicitShortcut;
}

}  // namespace tsf
}  // namespace weasel
