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
Capture captureHoverAt(HWND source, POINT point, CaptureInfo* diagnostics = nullptr, bool recentOcr = false);

// Chromium builds its accessibility tree lazily on the first UIA query, so the very first hover
// lookup right after a browser cold start can come back empty/unsupported even with the pointer
// resting on a word. Only Chromium sources get one short retry; other apps keep their result.
// Repeated image lookups still check UIA, but need not wait for cold startup every time.
bool shouldRetryHover(Issue issue, bool chromiumSource, bool recentOcr = false);
} // namespace reader
