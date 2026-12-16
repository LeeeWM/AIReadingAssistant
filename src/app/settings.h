#pragma once
#include "app/config.h"
#include <windows.h>
#include <functional>
#include <string>

namespace reader::app {
struct SettingsValues {
    std::wstring hotkey;
    std::wstring hoverHotkey;                 // 悬停取词; empty = the feature is off
    double temperature{0.2};
    LifecycleMode lifecycle{LifecycleMode::Resident};
    int idleUnloadMinutes{10};
    ReadAloud readAloud{ReadAloud::Click};   // 点击朗读 / 一查词就朗读
    std::wstring voice;                       // SAPI voice name fragment, empty = best English
};

// Validates user input before applying. Pure so it can be unit-tested; the hub window
// (home_window.cpp) owns the settings UI that calls it.
// `hoverHotkeyText` may be empty (悬停取词 off); otherwise it must parse like the main
// shortcut and must not repeat it. Both shortcuts come back in their stored lowercase form.
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, SettingsValues* out, std::wstring* error);
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, const std::wstring& idleText,
                      LifecycleMode lifecycle, SettingsValues* out, std::wstring* error);
} // namespace reader::app
