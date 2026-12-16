#pragma once
#include "app/config.h"
#include <windows.h>
#include <functional>
#include <string>

namespace reader::app {
struct SettingsValues {
    std::wstring hotkey;
    double temperature{0.2};
    LifecycleMode lifecycle{LifecycleMode::Resident};
    int idleUnloadMinutes{10};
};

// Validates user input before applying. Pure so it can be unit-tested.
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& temperatureText,
                      SettingsValues* out, std::wstring* error);
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& temperatureText,
                      const std::wstring& idleText, LifecycleMode lifecycle,
                      SettingsValues* out, std::wstring* error);

// Small native settings window: global hotkey text + sampling temperature.
// Apply returns false with an error message when the hotkey is occupied.
class SettingsWindow {
public:
    using Apply = std::function<bool(const SettingsValues&, std::wstring*)>;
    SettingsWindow(HINSTANCE instance, HWND owner, Apply apply);
    ~SettingsWindow();
    bool open(const SettingsValues& current);
    void close();
    bool visible() const { return hwnd_ && IsWindowVisible(hwnd_); }
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);
    bool ensureCreated();
    int sc(int v) const;
    void layout();
    void save();

    HINSTANCE instance_;
    HWND owner_;
    Apply apply_;
    HWND hwnd_{};
    HWND editHotkey_{}, editTemp_{}, comboMode_{}, editIdle_{}, status_{}, btnSave_{}, btnCancel_{};
    HFONT font_{};
    UINT dpi_{96};
    bool error_{};
};

} // namespace reader::app
