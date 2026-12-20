#include "app/config.h"
#include "app/weblink.h"
#include "core/json.h"
#include "core/selection.h"
#include "query/request.h"
#include <windows.h>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <vector>

namespace reader::app {
namespace {
std::wstring env(const wchar_t* name) {
    wchar_t buffer[2048];
    const DWORD n = GetEnvironmentVariableW(name, buffer, 2048);
    return n && n < 2048 ? std::wstring(buffer, n) : std::wstring();
}
std::string toUtf8(const std::wstring& text) {
    try { return utf8(text); } catch (...) { return {}; }
}
std::wstring wideFromUtf8(const std::string& text) {
    try { return fromUtf8(text); } catch (...) { return {}; }
}
std::wstring exeDirectory() {
    wchar_t buffer[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    std::wstring path(buffer, n);
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}
// A config boolean: only a real JSON true / false is adopted, anything else keeps `fallback`.
bool boolSetting(const json::Value* value, bool fallback) {
    return value && value->kind == json::Value::Kind::Bool ? value->boolean : fallback;
}
} // namespace

std::wstring appDataDir() { return env(L"APPDATA") + L"\\ReadingAssistant"; }
std::wstring configPath() { return appDataDir() + L"\\config.json"; }
std::wstring dictionaryPath() {
    // READING_ASSISTANT_DICTIONARY overrides the user's own dictionary.json, the same rule the
    // settings and dictionary views already apply.
    const std::wstring overridePath = env(L"READING_ASSISTANT_DICTIONARY");
    return overridePath.empty() ? appDataDir() + L"\\dictionary.json" : overridePath;
}

std::wstring defaultPromptsDir() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path exe = exeDirectory();
    for (const fs::path& candidate : {exe / L"prompts", exe / L".." / L".." / L"prompts",
                                      fs::current_path(ec) / L"prompts"}) {
        if (fs::exists(candidate / L"common.txt", ec)) return candidate.lexically_normal().wstring();
    }
    return (exe / L"prompts").wstring();
}

const wchar_t* lifecycleModeKey(LifecycleMode mode) {
    switch (mode) {
    case LifecycleMode::Resident: return L"resident";
    case LifecycleMode::Eco: return L"eco";
    case LifecycleMode::Manual: return L"manual";
    }
    return L"resident";
}

const char* lifecycleModeKeyUtf8(LifecycleMode mode) {
    switch (mode) {
    case LifecycleMode::Resident: return "resident";
    case LifecycleMode::Eco: return "eco";
    case LifecycleMode::Manual: return "manual";
    }
    return "resident";
}

std::wstring lifecycleModeLabel(LifecycleMode mode) {
    switch (mode) {
    case LifecycleMode::Resident: return L"始终就绪";
    case LifecycleMode::Eco: return L"空闲时释放显存";
    case LifecycleMode::Manual: return L"手动加载";
    }
    return L"始终就绪";
}

bool parseLifecycleMode(const std::wstring& text, LifecycleMode* out) {
    std::wstring lower;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) lower += static_cast<wchar_t>(towlower(c));
    }
    LifecycleMode mode = LifecycleMode::Resident;
    if (lower == L"resident") mode = LifecycleMode::Resident;
    else if (lower == L"eco") mode = LifecycleMode::Eco;
    else if (lower == L"manual") mode = LifecycleMode::Manual;
    else return false;
    if (out) *out = mode;
    return true;
}

const char* readAloudKeyUtf8(ReadAloud mode) {
    return mode == ReadAloud::Auto ? "auto" : "click";
}

std::wstring readAloudLabel(ReadAloud mode) {
    return mode == ReadAloud::Auto ? L"一查词就朗读" : L"点击朗读";
}

bool parseReadAloud(const std::wstring& text, ReadAloud* out) {
    std::wstring lower;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) lower += static_cast<wchar_t>(towlower(c));
    }
    ReadAloud mode = ReadAloud::Click;
    if (lower == L"auto") mode = ReadAloud::Auto;
    else if (lower == L"click") mode = ReadAloud::Click;
    else return false;
    if (out) *out = mode;
    return true;
}

Config parseConfigJson(const std::string& text, const Config& defaults) {
    Config config = defaults;
    const auto parsed = json::parse(text);
    if (!parsed || !parsed->isObject()) return config;
    if (const auto* v = parsed->find("hotkey"); v && v->isString() && !v->string.empty())
        config.hotkey = wideFromUtf8(v->string);
    // 悬停取词快捷键. Empty (the default) means hover lookup shares the main hotkey: a
    // selection wins, otherwise the word under the pointer is read. A valid shortcut adds
    // a separate key; a missing key, wrong type or unparsable value keeps the default.
    if (const auto* v = parsed->find("hoverHotkey"); v && v->isString()) {
        std::wstring hoverText;
        for (wchar_t c : wideFromUtf8(v->string)) {
            if (!std::iswspace(c)) hoverText += c;
        }
        if (hoverText.empty()) {
            config.hoverHotkey.clear();
        } else {
            UINT hoverMods = 0, hoverVk = 0;
            if (parseHotkey(hoverText, &hoverMods, &hoverVk))
                config.hoverHotkey = formatHotkey(hoverMods, hoverVk);
        }
    }
    // 迷你查词快捷键. Missing key or an unparsable value keeps the default (ctrl+m); an empty
    // string is the user turning the shortcut off and is kept as such.
    if (const auto* v = parsed->find("miniHotkey"); v && v->isString()) {
        std::wstring miniText;
        for (wchar_t c : wideFromUtf8(v->string)) {
            if (!std::iswspace(c)) miniText += c;
        }
        if (miniText.empty()) {
            config.miniHotkey.clear();
        } else {
            UINT miniMods = 0, miniVk = 0;
            if (parseHotkey(miniText, &miniMods, &miniVk))
                config.miniHotkey = formatHotkey(miniMods, miniVk);
        }
    }
    if (const auto* v = parsed->find("temperature");
        v && v->isNumber() && v->number >= 0.0 && v->number <= 2.0)
        config.temperature = v->number;
    if (const auto* v = parsed->find("engine"); v && v->isString() && !v->string.empty())
        config.runtime.engine = wideFromUtf8(v->string);
    if (const auto* v = parsed->find("vendor"); v && v->isString() && !v->string.empty())
        config.runtime.vendor = wideFromUtf8(v->string);
    if (const auto* v = parsed->find("model"); v && v->isString() && !v->string.empty())
        config.runtime.model = wideFromUtf8(v->string);
    if (const auto* v = parsed->find("prompts"); v && v->isString() && !v->string.empty())
        config.promptsDir = wideFromUtf8(v->string);
    if (const auto* v = parsed->find("lifecycle"); v && v->isString())
        parseLifecycleMode(wideFromUtf8(v->string), &config.lifecycle);
    if (const auto* v = parsed->find("idle_unload_minutes");
        v && v->isNumber() && v->number >= 1.0 && v->number <= 1440.0 &&
        v->number == static_cast<int>(v->number))
        config.idleUnloadMinutes = static_cast<int>(v->number);
    // Floating window geometry. Out-of-range or non-integer values keep the default, so a
    // hand-edited file can never produce a window smaller than its own rows.
    if (const auto* v = parsed->find("popupWidth");
        v && v->isNumber() && v->number >= kPopupWidthMin && v->number <= kPopupWidthMax &&
        v->number == static_cast<int>(v->number))
        config.popupWidth = static_cast<int>(v->number);
    if (const auto* v = parsed->find("popupHeight");
        v && v->isNumber() && v->number >= kPopupHeightMin && v->number <= kPopupHeightMax &&
        v->number == static_cast<int>(v->number))
        config.popupHeight = static_cast<int>(v->number);
    // 迷你查词 window geometry: same treatment as the floating window size just above.
    if (const auto* v = parsed->find("miniWidth");
        v && v->isNumber() && v->number >= kMiniWidthMin && v->number <= kMiniWidthMax &&
        v->number == static_cast<int>(v->number))
        config.miniWidth = static_cast<int>(v->number);
    if (const auto* v = parsed->find("miniHeight");
        v && v->isNumber() && v->number >= kMiniHeightMin && v->number <= kMiniHeightMax &&
        v->number == static_cast<int>(v->number))
        config.miniHeight = static_cast<int>(v->number);
    // Result-cache capacity. Out-of-range or non-integer values keep the default, so a
    // hand-edited file cannot disable eviction or ask for an absurd cache.
    if (const auto* v = parsed->find("cacheMaxEntries");
        v && v->isNumber() && v->number >= 1.0 && v->number <= 10000000.0 &&
        v->number == static_cast<int>(v->number))
        config.cacheMaxEntries = static_cast<size_t>(v->number);
    if (const auto* v = parsed->find("cacheMaxBytes");
        v && v->isNumber() && v->number >= 1024.0 && v->number <= 1073741824.0 &&
        v->number == static_cast<double>(static_cast<long long>(v->number)))
        config.cacheMaxBytes = static_cast<size_t>(v->number);
    // Pronunciation. A config written by an older build has neither key: 点击朗读 + the default
    // English voice. An unknown value is ignored the same way.
    if (const auto* v = parsed->find("readAloud"); v && v->isString())
        parseReadAloud(wideFromUtf8(v->string), &config.readAloud);
    if (const auto* v = parsed->find("voice"); v && v->isString())
        config.voice = wideFromUtf8(v->string);
    // 自动朗读的口音: "us" (default) / "uk"; also accepts en-US / en-GB spellings.
    if (const auto* v = parsed->find("accent"); v && v->isString()) {
        std::wstring value = wideFromUtf8(v->string);
        for (auto& c : value) c = static_cast<wchar_t>(towlower(c));
        if (value == L"uk" || value == L"gb" || value == L"en-gb" || value == L"british")
            config.accent = L"uk";
        else if (value == L"us" || value == L"en-us" || value == L"american")
            config.accent = L"us";
    }
    // 网页搜索 / 百科 (stage 4). A key that is not in its group's list keeps the default, so a
    // hand-edited file can never leave the 网页搜索 button without an engine. The template is
    // only adopted while it is a usable URL base; anything else falls back to empty (= 必应).
    if (const auto* v = parsed->find("webSearchEngine"); v && v->isString()) {
        const std::wstring key = wideFromUtf8(v->string);
        if (web::isSearchEngineKey(key)) config.webSearchEngine = key;
    }
    if (const auto* v = parsed->find("webEncyclopedia"); v && v->isString()) {
        const std::wstring key = wideFromUtf8(v->string);
        if (web::isEncyclopediaKey(key)) config.webEncyclopedia = key;
    }
    if (const auto* v = parsed->find("webSearchTemplate"); v && v->isString()) {
        const std::wstring templ = wideFromUtf8(v->string);
        if (web::validTemplate(templ)) config.webSearchTemplate = templ;
    }
    // 启动与常规 (stage 5). A missing key, a wrong type or any non-boolean keeps the default.
    config.silentStart = boolSetting(parsed->find("silentStart"), config.silentStart);
    config.preloadModel = boolSetting(parsed->find("preloadModel"), config.preloadModel);
    config.closeToTray = boolSetting(parsed->find("closeToTray"), config.closeToTray);
    return config;
}

std::string serializeConfig(const Config& config) {
    return "{\n"
           "  \"hotkey\": " + json::quote(toUtf8(config.hotkey)) + ",\n"
           "  \"hoverHotkey\": " + json::quote(toUtf8(config.hoverHotkey)) + ",\n"
           "  \"miniHotkey\": " + json::quote(toUtf8(config.miniHotkey)) + ",\n"
           "  \"temperature\": " + numberText(config.temperature) + ",\n" +
           "  \"engine\": " + json::quote(toUtf8(config.runtime.engine)) + ",\n"
           "  \"vendor\": " + json::quote(toUtf8(config.runtime.vendor)) + ",\n"
           "  \"model\": " + json::quote(toUtf8(config.runtime.model)) + ",\n"
           "  \"prompts\": " + json::quote(toUtf8(config.promptsDir)) + ",\n"
           "  \"lifecycle\": " + json::quote(std::string(lifecycleModeKeyUtf8(config.lifecycle))) + ",\n"
           "  \"idle_unload_minutes\": " + std::to_string(config.idleUnloadMinutes) + ",\n"
           "  \"popupWidth\": " + std::to_string(config.popupWidth) + ",\n"
           "  \"popupHeight\": " + std::to_string(config.popupHeight) + ",\n" +
           "  \"miniWidth\": " + std::to_string(config.miniWidth) + ",\n"
           "  \"miniHeight\": " + std::to_string(config.miniHeight) + ",\n" +
           "  \"cacheMaxEntries\": " + std::to_string(config.cacheMaxEntries) + ",\n" +
           "  \"cacheMaxBytes\": " + std::to_string(config.cacheMaxBytes) + ",\n" +
           "  \"readAloud\": " + json::quote(std::string(readAloudKeyUtf8(config.readAloud))) + ",\n"
           "  \"voice\": " + json::quote(toUtf8(config.voice)) + ",\n"
           "  \"accent\": " + json::quote(toUtf8(config.accent)) + ",\n"
           "  \"webSearchEngine\": " + json::quote(toUtf8(config.webSearchEngine)) + ",\n"
           "  \"webEncyclopedia\": " + json::quote(toUtf8(config.webEncyclopedia)) + ",\n" +
           "  \"webSearchTemplate\": " + json::quote(toUtf8(config.webSearchTemplate)) + ",\n" +
           "  \"silentStart\": " + (config.silentStart ? "true" : "false") + ",\n" +
           "  \"preloadModel\": " + (config.preloadModel ? "true" : "false") + ",\n" +
           "  \"closeToTray\": " + (config.closeToTray ? "true" : "false") + "\n}\n";
}

bool saveConfig(const Config& config) {
    const std::wstring path = configPath();
    std::error_code ec;
    std::filesystem::create_directories(appDataDir(), ec);
    std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << serializeConfig(config);
    return static_cast<bool>(file);
}

Config loadConfig() {
    Config config;
    config.runtime = rt::defaultConfig();
    config.promptsDir = defaultPromptsDir();
    {
        std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
        if (in) {
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            config = parseConfigJson(bytes, config);
        }
    }
    // Normalise the file so the user can see and edit every effective value.
    saveConfig(config);
    return config;
}

namespace {
// Folds whatever is already on disk into *config: keys the file does not have keep the value
// *config came in with, so "missing" and "unreadable" both fall back to the caller's defaults.
void mergeStoredConfig(Config* config) {
    if (!config) return;
    std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
    if (!in) return;
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    *config = parseConfigJson(bytes, *config);
}
} // namespace

// The popup reads and writes only its own two numbers: it never loads the whole config, and a
// resize never rewrites the fields the user set in the settings window.
void loadPopupSize(int* width, int* height) {
    Config config;
    mergeStoredConfig(&config);
    if (width) *width = config.popupWidth;
    if (height) *height = config.popupHeight;
}

bool savePopupSize(int width, int height) {
    Config config;
    config.runtime = rt::defaultConfig();
    config.promptsDir = defaultPromptsDir();
    mergeStoredConfig(&config);
    if (width >= kPopupWidthMin && width <= kPopupWidthMax) config.popupWidth = width;
    if (height >= kPopupHeightMin && height <= kPopupHeightMax) config.popupHeight = height;
    return saveConfig(config);
}

// 迷你查词 geometry: the very same "only my two keys" write, so a mini resize keeps the
// floating window size (and every other stored key) exactly as the file has it.
void loadMiniSize(int* width, int* height) {
    Config config;
    mergeStoredConfig(&config);
    if (width) *width = config.miniWidth;
    if (height) *height = config.miniHeight;
}

bool saveMiniSize(int width, int height) {
    Config config;
    config.runtime = rt::defaultConfig();
    config.promptsDir = defaultPromptsDir();
    mergeStoredConfig(&config);
    if (width >= kMiniWidthMin && width <= kMiniWidthMax) config.miniWidth = width;
    if (height >= kMiniHeightMin && height <= kMiniHeightMax) config.miniHeight = height;
    return saveConfig(config);
}

void loadReadAloud(ReadAloud* mode, std::wstring* voice, std::wstring* accent) {
    Config config;
    mergeStoredConfig(&config);
    if (mode) *mode = config.readAloud;
    if (voice) *voice = config.voice;
    if (accent) *accent = config.accent;
}

void adoptPopupSize(Config* config) {
    if (!config) return;
    Config onDisk;                       // defaults, then whatever the file really says
    mergeStoredConfig(&onDisk);
    config->popupWidth = onDisk.popupWidth;
    config->popupHeight = onDisk.popupHeight;
    // Both pairs belong to the popup, so a settings save must not put the mini window size a
    // drag has already changed back to the value the app read at startup.
    config->miniWidth = onDisk.miniWidth;
    config->miniHeight = onDisk.miniHeight;
}

bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk) {
    std::wstring lower;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) lower += static_cast<wchar_t>(towlower(c));
    }
    if (lower.empty()) return false;
    UINT mods = 0, key = 0;
    size_t start = 0;
    for (;;) {
        const size_t plus = lower.find(L'+', start);
        const std::wstring part = lower.substr(start, plus == std::wstring::npos ? std::wstring::npos : plus - start);
        if (plus == std::wstring::npos) {
            if (part.size() == 1 && ((part[0] >= L'a' && part[0] <= L'z') || (part[0] >= L'0' && part[0] <= L'9')))
                key = static_cast<UINT>(towupper(part[0]));
            else if (part.size() >= 2 && part[0] == L'f') {
                const int n = _wtoi(part.c_str() + 1);
                if (n >= 1 && n <= 12 && part.size() == 2 + (n >= 10 ? 1 : 0)) key = VK_F1 + n - 1;
            } else if (part == L"space") key = VK_SPACE;
            else if (part == L"mbutton" || part == L"middle") key = VK_MBUTTON;
            else if (part == L"xbutton1") key = VK_XBUTTON1;
            else if (part == L"xbutton2") key = VK_XBUTTON2;
            break;
        }
        if (part == L"ctrl" || part == L"control") mods |= MOD_CONTROL;
        else if (part == L"alt") mods |= MOD_ALT;
        else if (part == L"shift") mods |= MOD_SHIFT;
        else if (part == L"win") mods |= MOD_WIN;
        else return false;
        start = plus + 1;
    }
    if (!key || (!mods && key != VK_XBUTTON1 && key != VK_XBUTTON2)) return false;
    *modifiers = mods;
    *vk = key;
    return true;
}

std::wstring formatHotkey(UINT modifiers, UINT vk) {
    if (!modifiers && vk != VK_XBUTTON1 && vk != VK_XBUTTON2) return {};
    std::wstring out;
    auto add = [&](const wchar_t* name) {
        if (!out.empty()) out += L"+";
        out += name;
    };
    if (modifiers & MOD_CONTROL) add(L"ctrl");
    if (modifiers & MOD_ALT) add(L"alt");
    if (modifiers & MOD_SHIFT) add(L"shift");
    if (modifiers & MOD_WIN) add(L"win");
    std::wstring key;
    if (vk >= L'A' && vk <= L'Z') key = static_cast<wchar_t>(vk - L'A' + L'a');
    else if (vk >= L'0' && vk <= L'9') key = static_cast<wchar_t>(vk);
    else if (vk >= VK_F1 && vk <= VK_F12) key = L"f" + std::to_wstring(vk - VK_F1 + 1);
    else if (vk == VK_SPACE) key = L"space";
    else if (vk == VK_MBUTTON) key = L"mbutton";
    else if (vk == VK_XBUTTON1) key = L"xbutton1";
    else if (vk == VK_XBUTTON2) key = L"xbutton2";
    if (key.empty()) return {};
    if (!out.empty()) out += L"+";
    return out + key;
}
} // namespace reader::app
