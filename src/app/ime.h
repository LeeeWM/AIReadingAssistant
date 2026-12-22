#pragma once
#include <windows.h>
#include <imm.h>

namespace reader::app {
// True while an input method owns the keyboard in `edit`: the IME turns every key into
// VK_PROCESSKEY while it is composing, and a composition that is still open (GCS_COMPSTR) means
// Enter belongs to the candidate list, not to the lookup.
inline bool imeComposing(HWND edit) {
    if (edit && GetKeyState(VK_PROCESSKEY) < 0) return true;
    if (!edit) return false;
    const HIMC context = ImmGetContext(edit);
    if (!context) return false;
    const LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
    ImmReleaseContext(edit, context);
    return bytes > 0;
}
} // namespace reader::app
