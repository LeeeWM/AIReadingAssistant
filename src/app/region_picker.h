#pragma once
#include <windows.h>
#include <cstdint>

namespace reader::app {
// Only draws a transparent shade and a selection frame. It never copies the desktop.
// The worker validates the underlying source *after* the overlay is gone.
class RegionPicker {
public:
    static constexpr UINT finished = WM_APP + 38;
    enum Result { Cancel, Accept, LostFocus };
    RegionPicker() = default;
    RegionPicker(const RegionPicker&) = delete;
    RegionPicker& operator=(const RegionPicker&) = delete;
    ~RegionPicker() { dismiss(); }
    bool start(HINSTANCE instance, HWND target);
    void showProgress(HINSTANCE instance);
    void dismiss();
    bool active() const { return window_ != nullptr; }
    RECT selection() const { return selected_; }
    static RECT bounds(POINT from, POINT to, const RECT& area);

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l);
    LRESULT handle(UINT message, WPARAM w, LPARAM l);
    void finish(Result result);
    bool paint();
    HWND window_{}, target_{};
    HDC dc_{};
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
    HFONT font_{};
    uint32_t* pixels_{};
    RECT area_{}, selected_{};
    POINT start_{}, cursor_{};
    int width_{}, height_{}, dpi_{96};
    bool dragging_{}, closing_{}, progress_{};
};
} // namespace reader::app
