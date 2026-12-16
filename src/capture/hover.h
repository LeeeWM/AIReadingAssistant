#pragma once
#include "capture/automation.h"
#include <optional>

namespace reader {
// Pure hover-word selection helpers (no UIA): find the word at a UTF-16 offset and build the
// same Snapshot as a selection, optionally pulling in complete previous/next sentences.
std::optional<Span> hoverWordAt(View text, size_t offset);
Selection hoverLocate(View context, size_t offset, bool leftClipped = false,
                      bool rightClipped = false, bool surround = true);

// Reads the word under the mouse pointer via UIA TextPattern.RangeFromPoint. Only call this in
// response to an explicit user hotkey; it never tracks the mouse, reads the clipboard or logs text.
Capture captureHover(HWND source, CaptureInfo* diagnostics = nullptr);
Capture captureHoverAt(HWND source, POINT point, CaptureInfo* diagnostics = nullptr);
} // namespace reader
