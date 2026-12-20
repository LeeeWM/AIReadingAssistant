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

// Geometry of the floating lookup window, in logical px at 96 dpi (scaled by sc() at run time).
// The window can be dragged bigger like 欧路's floating lookup window; the size the user chose
// is remembered in config.json under popupWidth / popupHeight. A config written by an older
// build has neither key and keeps the defaults below.
constexpr int kPopupWidthDefault = 420;
constexpr int kPopupHeightDefault = 336;   // +32 for the 英/美 pronunciation row
constexpr int kPopupWidthMin = 340;    // title row, mode row and footer still fit
constexpr int kPopupHeightMin = 252;   // 220 + 32: still fits the 英/美 pronunciation row
constexpr int kPopupWidthMax = 4000;
constexpr int kPopupHeightMax = 3000;

// 迷你查词 window geometry, logical px at 96 dpi. The mini window has an input row plus the
// result area in the same window and remembers the size the user dragged it to (miniWidth /
// miniHeight). A config.json written by an older build has neither key: the defaults below.
// The minimum width is the same 340 the floating window needs (five mode chips and the footer
// still fit); the minimum height is the head (title row, input row, 原句 toggle) plus the fixed
// rows of the result area with the smallest usable body viewport. Before submission
// the input window grows to fit its contents and leaves the result height intact.
constexpr int kMiniWidthDefault = 470;
constexpr int kMiniHeightDefault = 460;
constexpr int kMiniWidthMin = 340;
constexpr int kMiniHeightMin = 380;
constexpr int kMiniWidthMax = 4000;
constexpr int kMiniHeightMax = 3000;

// Whether a lookup reads the selected word out loud on its own. 点击朗读 (the default) only
// answers the speaker button of the popup; 一查词就朗读 also starts speaking as soon as a
// word / phrase answer appears. Sentence and reading modes never read themselves.
enum class ReadAloud { Click = 0, Auto = 1 };
const char* readAloudKeyUtf8(ReadAloud mode);   // "click" / "auto"
std::wstring readAloudLabel(ReadAloud mode);    // 点击朗读 / 一查词就朗读
bool parseReadAloud(const std::wstring& text, ReadAloud* out);

struct Config {
    std::wstring hotkey{L"ctrl+alt+q"};
    // 悬停取词: a second global shortcut that confirms the word the pointer is resting on.
    // Only a parseHotkey-valid string is ever adopted; an empty value is the user turning the
    // feature off and is kept as such. A config.json written by an older build has no such key
    // and gets the default below.
    std::wstring hoverHotkey;  // optional extra shortcut; empty (default) shares the main hotkey
    // 迷你查词: a global shortcut that opens the mini lookup box (one input line + the result
    // in the same window). Only a parseHotkey-valid string is ever adopted; an empty value is
    // the user turning the shortcut off and is kept as such. A config.json written by an older
    // build has no such key and gets the default below.
    std::wstring miniHotkey{L"ctrl+m"};
    double temperature{0.2};
    rt::RuntimeConfig runtime;
    std::wstring promptsDir; // empty = auto-detect
    LifecycleMode lifecycle{LifecycleMode::Resident};
    int idleUnloadMinutes{10}; // Eco mode: unload after this many idle minutes (1..1440)
    int popupWidth{kPopupWidthDefault};   // floating window width, logical px
    int popupHeight{kPopupHeightDefault}; // floating window height, logical px
    int miniWidth{kMiniWidthDefault};     // 迷你查词 window width, logical px
    int miniHeight{kMiniHeightDefault};   // 迷你查词 window height, logical px
    // Result-cache capacity (docs 需求对照): oldest entries are evicted when either budget is
    // exceeded. Defaults: at most 5000 entries and 50 MB of answer text.
    size_t cacheMaxEntries{5000};
    size_t cacheMaxBytes{50u * 1024u * 1024u};
    // Pronunciation: offline neural speech (Piper, 英/美 each) when runtime\piper is present,
    // otherwise Windows local speech (SAPI). `voice` is a name fragment of an installed SAPI
    // voice ("Zira", "David"); empty picks the best one for the accent. `accent` ("us"/"uk")
    // is what 一查词就朗读 speaks on its own; both accents stay one click away in the popup.
    ReadAloud readAloud{ReadAloud::Click};
    std::wstring voice;
    std::wstring accent{L"us"};
    // 网页搜索 / 百科 (stage 4). `webSearchEngine` holds a 搜索 or 词典 group engine key or
    // "custom", `webEncyclopedia` a 百科 one; an unknown value falls back to the default below
    // (app/weblink.h owns the list). `webSearchTemplate` is the 自定义 URL base: `{q}` marks
    // where the encoded query goes, a template without it gets the query appended.
    std::wstring webSearchEngine{L"bing"};
    std::wstring webEncyclopedia{L"wiki_zh"};
    std::wstring webSearchTemplate;
    // 启动与常规 (stage 5). Missing keys keep these defaults, so a config.json written by an
    // older build starts silently, preloads the model and hides to the tray. 开机自动启动 is
    // not here: the registry Run key is its only source of truth (app/startup.h).
    bool silentStart{true};   // true: start in the tray only; false: show the hub window
    bool preloadModel{true};  // true: warm the model up at start; false: load on first lookup
    bool closeToTray{true};   // true: the hub ✕ hides to the tray; false: quit the app
};

// %APPDATA%\ReadingAssistant\config.json
std::wstring configPath();
std::wstring appDataDir();
// READING_ASSISTANT_DICTIONARY, else %APPDATA%\ReadingAssistant\dictionary.json.
std::wstring dictionaryPath();
// <exe>\prompts, <exe>\..\..\prompts, <cwd>\prompts — first that has common.txt.
std::wstring defaultPromptsDir();
// Loads config.json, fills missing runtime paths from rt::defaultConfig(), writes the file back.
Config loadConfig();
// Pure helpers shared by loadConfig, the settings window and tests.
Config parseConfigJson(const std::string& text, const Config& defaults);
std::string serializeConfig(const Config& config);
bool saveConfig(const Config& config);
// Floating window geometry only (popupWidth / popupHeight): loadPopupSize reads the file
// without rewriting it, savePopupSize updates just those two numbers and keeps every other
// stored value as it is. Missing or invalid keys fall back to the popup defaults.
void loadPopupSize(int* width, int* height);
bool savePopupSize(int width, int height);
// 迷你查词 window geometry (miniWidth / miniHeight), the same treatment: the two pairs are
// independent keys, so a mini resize never rewrites the floating window size and the other
// way round. Missing or invalid keys fall back to the mini defaults.
void loadMiniSize(int* width, int* height);
bool saveMiniSize(int width, int height);
// 朗读 fallback for a config.json written by an older build (no readAloud / voice key).
void loadReadAloud(ReadAloud* mode, std::wstring* voice, std::wstring* accent = nullptr);
// The popup owns the four size keys: it writes them on every resize. A save that starts from
// a Config read at startup would put the sizes the user had then back on disk, so every writer
// that is not the popup calls this first and lets the file supply the numbers (both the
// floating window pair and the mini window pair).
void adoptPopupSize(Config* config);
// Parses "ctrl+alt+q" / "ctrl+shift+f5" / "win+space" / "ctrl+mbutton" (middle mouse button,
// alias "middle") require a modifier. Only xbutton1 and xbutton2 may stand alone.
bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk);
// Formats modifiers + key back to the stored lowercase form.
std::wstring formatHotkey(UINT modifiers, UINT vk);
} // namespace reader::app
