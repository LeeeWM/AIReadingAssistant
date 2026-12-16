#pragma once
#include "inference/runtime.h"
#include <windows.h>
#include <string>

namespace reader::app {
// Model lifecycle modes described in requirement 4.3.
enum class LifecycleMode { Resident, Eco, Manual };

const wchar_t* lifecycleModeKey(LifecycleMode mode);   // resident / eco / manual
const char* lifecycleModeKeyUtf8(LifecycleMode mode);
// User-facing names: 始终就绪 / 空闲时释放显存 / 手动加载. The stored keys stay unchanged,
// so config.json written by an older build keeps its meaning.
std::wstring lifecycleModeLabel(LifecycleMode mode);
bool parseLifecycleMode(const std::wstring& text, LifecycleMode* out);

struct Config {
    std::wstring hotkey{L"ctrl+alt+q"};
    double temperature{0.2};
    rt::RuntimeConfig runtime;
    std::wstring promptsDir; // empty = auto-detect
    LifecycleMode lifecycle{LifecycleMode::Resident};
    int idleUnloadMinutes{10}; // Eco mode: unload after this many idle minutes (1..1440)
};

// %APPDATA%\ReadingAssistant\config.json
std::wstring configPath();
std::wstring appDataDir();
// <exe>\prompts, <exe>\..\..\prompts, <cwd>\prompts — first that has common.txt.
std::wstring defaultPromptsDir();
// Loads config.json, fills missing runtime paths from rt::defaultConfig(), writes the file back.
Config loadConfig();
// Pure helpers shared by loadConfig, the settings window and tests.
Config parseConfigJson(const std::string& text, const Config& defaults);
std::string serializeConfig(const Config& config);
bool saveConfig(const Config& config);
// Parses "ctrl+alt+q" / "ctrl+shift+f5" / "win+space" style text (at least one modifier).
bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk);
// Formats modifiers + key back to the stored lowercase form.
std::wstring formatHotkey(UINT modifiers, UINT vk);
} // namespace reader::app
