#include "app/region_picker.h"
#include <windowsx.h>
#include <algorithm>

namespace reader::app {
namespace {
constexpr wchar_t kClass[] = L"ReadingAssistantRegionPicker";
constexpr uint32_t kShade = 0x5204110F; // premultiplied ARGB
constexpr uint32_t kAccent = 0xFF77D9C3;
}

RECT RegionPicker::bounds(POINT a, POINT b, const RECT& r) {
    return {std::clamp(std::min(a.x,b.x), r.left, r.right),
            std::clamp(std::min(a.y,b.y), r.top, r.bottom),
            std::clamp(std::max(a.x,b.x), r.left, r.right),
            std::clamp(std::max(a.y,b.y), r.top, r.bottom)};
}

bool RegionPicker::start(HINSTANCE instance, HWND target) {
    dismiss();
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &info)) return false;
    area_ = info.rcWork;
    width_ = area_.right - area_.left;
    height_ = area_.bottom - area_.top;
    if (width_ < 200 || height_ < 100 || int64_t(width_) * height_ > 33554432) return false;
    target_ = target;
    selected_ = {};
    closing_ = dragging_ = false;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClass, L"框选识别",
                               WS_POPUP, area_.left, area_.top, width_, height_, nullptr, nullptr,
                               instance, this);
    if (!window_) return false;
    dpi_ = int(GetDpiForWindow(window_));
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width_;
    bmi.bmiHeader.biHeight = -height_;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    dc_ = CreateCompatibleDC(nullptr);
    void* bits{};
    bitmap_ = CreateDIBSection(dc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc_ || !bitmap_ || !bits) { dismiss(); return false; }
    pixels_ = static_cast<uint32_t*>(bits);
    previous_ = SelectObject(dc_, bitmap_);
    font_ = CreateFontW(-MulDiv(15,dpi_,96), 0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
                         DEFAULT_PITCH,L"Microsoft YaHei UI");
    if (!paint()) { dismiss(); return false; }
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    SetFocus(window_);
    if (GetForegroundWindow() != window_) { dismiss(); return false; }
    return true;
}

// This compact window is only shown for slower requests. Keep it outside the
// selected pixels and never take focus from the document being inspected.
void RegionPicker::showProgress(HINSTANCE instance) {
    if (window_ || !target_ || IsRectEmpty(&selected_)) return;
    const auto sc = [&](int v) { return MulDiv(v, dpi_, 96); };
    const int width = sc(174), height = sc(38);
    if (width > width_) return;
    const int left = std::clamp<int>(selected_.left, area_.left, area_.right - width);
    int top = selected_.bottom + sc(8);
    if (top + height > area_.bottom) top = selected_.top - height - sc(8);
    if (top < area_.top) return;
    closing_ = false;
    progress_ = true;
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                               kClass, L"正在识别", WS_POPUP, left, top, width, height,
                               nullptr, nullptr, instance, this);
    if (!window_) { progress_ = false; return; }
    font_ = CreateFontW(-sc(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                         DEFAULT_PITCH, L"Microsoft YaHei UI");
    ShowWindow(window_, SW_SHOWNOACTIVATE);
}

void RegionPicker::dismiss() {
    closing_ = true;
    if (window_) {
        if (GetCapture() == window_) ReleaseCapture();
        DestroyWindow(window_);
        window_ = nullptr;
    }
    if (dc_ && previous_) SelectObject(dc_, previous_);
    if (font_) DeleteObject(font_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    previous_ = nullptr;
    font_ = nullptr;
    pixels_ = nullptr;
    dragging_ = progress_ = false;
}

void RegionPicker::finish(Result result) {
    if (closing_) return;
    if (result == Accept) selected_ = bounds(start_, cursor_, area_);
    dismiss();
    PostMessageW(target_, finished, result, 0);
}

bool RegionPicker::paint() {
    if (!pixels_) return false;
    const auto sc = [&](int units) { return MulDiv(units, dpi_, 96); };
    std::fill_n(pixels_, size_t(width_) * height_, kShade);
    RECT r{};
    if (dragging_) {
        r = bounds(start_, cursor_, area_);
        OffsetRect(&r, -area_.left, -area_.top);
        const int border = sc(2);
        for (int y = r.top; y < r.bottom; ++y) {
            auto* row = pixels_ + y * width_;
            std::fill(row + r.left, row + r.right, kAccent);
            if (y >= r.top + border && y < r.bottom - border && r.right-r.left > 2*border)
                std::fill(row + r.left + border, row + r.right - border, 0x01000000u);
        }
    }
    // Move the hint out of the way for selections at the very top.
    const int boxW = std::min(width_-12, sc(326)), boxH = std::min(height_-8, sc(42));
    const int top = dragging_ && r.top < boxH + sc(26) ?
        std::max(0, height_-boxH-sc(16)) : std::min(height_-boxH, sc(16));
    RECT tip{(width_-boxW)/2,top,(width_+boxW)/2,top+boxH};
    for (int y=tip.top; y<tip.bottom; ++y)
        std::fill(pixels_+y*width_+tip.left, pixels_+y*width_+tip.right, 0xFF162C28u);
    const auto oldFont = SelectObject(dc_, font_);
    SetTextColor(dc_, RGB(216,251,242));
    SetBkMode(dc_, TRANSPARENT);
    DrawTextW(dc_, L"拖动框选英文   ·   松开核对   ·   Esc 取消", -1, &tip,
              DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc_, oldFont);
    GdiFlush();
    // GDI draws RGB text with zero alpha.
    for (int y=tip.top; y<tip.bottom; ++y)
        for (int x=tip.left; x<tip.right; ++x) pixels_[y*width_+x] |= 0xFF000000u;
    POINT at{area_.left,area_.top}, origin{};
    SIZE size{width_,height_};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    return UpdateLayeredWindow(window_, nullptr, &at, &size, dc_, &origin, 0, &blend, ULW_ALPHA) != FALSE;
}

LRESULT CALLBACK RegionPicker::proc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<RegionPicker*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<RegionPicker*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(msg,w,l) : DefWindowProcW(window,msg,w,l);
}

LRESULT RegionPicker::handle(UINT msg, WPARAM w, LPARAM l) {
    const auto point = [&]() -> POINT {
        return {area_.left+GET_X_LPARAM(l), area_.top+GET_Y_LPARAM(l)};
    };
    switch (msg) {
    case WM_MOUSEACTIVATE:
        if (progress_) return MA_NOACTIVATE;
        break;
    case WM_SETCURSOR:
        if (progress_) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (progress_) { finish(Cancel); return 0; }
        start_ = cursor_ = point();
        dragging_ = true;
        SetCapture(window_);
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_ && (w & MK_LBUTTON)) {
            const POINT next = point();
            if (next.x != cursor_.x || next.y != cursor_.y) {
                cursor_ = next;
                InvalidateRect(window_, nullptr, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            cursor_ = point();
            finish(Accept);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window_, &ps);
        if (progress_ && dc) {
            RECT r{};
            GetClientRect(window_, &r);
            SetDCBrushColor(dc, RGB(22,44,40));
            FillRect(dc, &r, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            const auto old = SelectObject(dc, font_);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(216,251,242));
            DrawTextW(dc, L"正在识别…    × 取消", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
        }
        EndPaint(window_, &ps);
        if (!closing_ && !progress_) paint();
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) finish(Cancel);
        return 0;
    case WM_RBUTTONDOWN: case WM_CLOSE: finish(Cancel); return 0;
    case WM_CAPTURECHANGED:
        if (dragging_) finish(LostFocus);
        return 0;
    case WM_ACTIVATE:
        if (!progress_ && LOWORD(w) == WA_INACTIVE) finish(LostFocus);
        return 0;
    case WM_DISPLAYCHANGE: case WM_CANCELMODE: finish(LostFocus); return 0;
    }
    return DefWindowProcW(window_,msg,w,l);
}
} // namespace reader::app
