#pragma once
#include "core/selection.h"
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>

namespace reader {
// Whether a TextPattern range should stay selection-only (no sentence context).
// Edit fields can grow a range into unrelated labels, so they are read as the selection alone.
// Word's document provider reports an Edit enclosing element for its whole text area; because
// the range itself comes from a Document TextPattern it is safe to read context around it.
inline bool selectionOnlyRange(bool foundEdit, CONTROLTYPEID provider, CONTROLTYPEID enclosing) {
    return foundEdit ||
           (enclosing == UIA_EditControlTypeId && provider != UIA_DocumentControlTypeId);
}
enum class SwitchCause { Foreground, Owner, Focus, Selection };
struct CaptureInfo {
    // Only a hover failure may substitute a single word for an unreliable range.
    int focused{}, provider{}, enclosing{}, ranges{-1};
    bool pdf{};
    bool hoverAttempt{};
    SwitchCause cause{SwitchCause::Foreground};
};
inline bool allowPointerOcr(Issue issue, const CaptureInfo& info) {
    return issue == Issue::Empty || issue == Issue::Unsupported ||
           (info.hoverAttempt && (issue == Issue::UntrustedDocument ||
            (issue == Issue::Switched && info.cause == SwitchCause::Focus)));
}
bool unsafeDocument(const CaptureInfo& info);
// Checks focus and the selected area for sensitive controls without reading any selected text.
Issue checkRegionControls(HWND source, const RECT& region);
struct Capture {
    Selection selection;
    RECT rect{};
    size_t before{}, after{};
    bool verifiedRange{};
    // Hover capture only: the word under the pointer was read with RangeFromPoint (no selection
    // was involved), and the surrounding text window was cut by the read limit on that side.
    bool hover{};
    // Set by the OCR fallback: the text came from a screenshot of the pointer area, not from
    // UIA (it counts as hover for the phrase expansion).
    bool ocr{};
    bool leftClipped{};
    bool rightClipped{};
    bool hasRect() const { return rect.right > rect.left && rect.bottom > rect.top; }
};
// Call on a worker initialized with COINIT_MULTITHREADED.
// capture() is the 取词 entry: a selection wins, otherwise the word under the pointer.
Capture capture(HWND source, CaptureInfo* diagnostics = nullptr, const POINT* at = nullptr,
                bool recentOcr = false);
// 迷你查词 划词带入: the current selection only. No pointer fallback and no OCR — an empty
// selection, an unsupported window or a protected field all simply answer Issue::Empty /
// Unsupported, and the mini input row stays empty.
Capture captureSelection(HWND source, CaptureInfo* diagnostics = nullptr);
} // namespace reader
