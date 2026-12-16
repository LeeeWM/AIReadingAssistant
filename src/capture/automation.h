#pragma once
#include "core/selection.h"
#include <windows.h>

namespace reader {
struct CaptureInfo {
    int focused{}, provider{}, enclosing{}, ranges{-1};
    bool pdf{};
};
bool unsafeDocument(const CaptureInfo& info);
struct Capture {
    Selection selection;
    RECT rect{};
    size_t before{}, after{};
    bool verifiedRange{};
    bool hasRect() const { return rect.right > rect.left && rect.bottom > rect.top; }
};
// Call on a worker initialized with COINIT_MULTITHREADED.
Capture capture(HWND source, CaptureInfo* diagnostics = nullptr);
} // namespace reader
