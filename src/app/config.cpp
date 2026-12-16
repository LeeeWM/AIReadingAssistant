#include "app/config.h"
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
} // namespace

std::wstring appDataDir() { return env(L"APPDATA") + L"\\ReadingAssistant"; }
std::wstring configPath() { return appDataDir() + L"\\config.json"; }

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

Config loadConfig() {
    Config config;
    const auto detected = rt::defaultConfig();
    config.runtime = detected;
    config.promptsDir = defaultPromptsDir();
    const std::wstring path = configPath();
    std::error_code ec;
    std::filesystem::create_directories(appDataDir(), ec);
    {
        std::ifstream in(std::filesystem::path(path), std::ios::binary);
        if (in) {
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (const auto parsed = json::parse(bytes); parsed && parsed->isObject()) {
                if (const auto* v = parsed->find("hotkey"); v && v->isString() && !v->string.empty())
                    config.hotkey = wideFromUtf8(v->string);
                if (const auto* v = parsed->find("temperature"); v && v->isNumber())
                    config.temperature = v->number;
                if (const auto* v = parsed->find("engine"); v && v->isString() && !v->string.empty())
                    config.runtime.engine = wideFromUtf8(v->string);
                if (const auto* v = parsed->find("vendor"); v && v->isString() && !v->string.empty())
                    config.runtime.vendor = wideFromUtf8(v->string);
                if (const auto* v = parsed->find("model"); v && v->isString() && !v->string.empty())
                    config.runtime.model = wideFromUtf8(v->string);
                if (const auto* v = parsed->find("prompts"); v && v->isString() && !v->string.empty())
                    config.promptsDir = wideFromUtf8(v->string);
            }
        }
    }
    // Normalise the file so the user can see and edit every effective value.
    const std::string out =
        "{\n"
        "  \"hotkey\": " + json::quote(toUtf8(config.hotkey)) + ",\n"
        "  \"temperature\": " + numberText(config.temperature) + ",\n" +
        "  \"engine\": " + json::quote(toUtf8(config.runtime.engine)) + ",\n"
        "  \"vendor\": " + json::quote(toUtf8(config.runtime.vendor)) + ",\n"
        "  \"model\": " + json::quote(toUtf8(config.runtime.model)) + ",\n"
        "  \"prompts\": " + json::quote(toUtf8(config.promptsDir)) + "\n}\n";
    std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (file) file << out;
    return config;
}

bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk) {
    std::wstring lower;
    for (wchar_t c : text) lower += static_cast<wchar_t>(towlower(c));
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
            break;
        }
        if (part == L"ctrl" || part == L"control") mods |= MOD_CONTROL;
        else if (part == L"alt") mods |= MOD_ALT;
        else if (part == L"shift") mods |= MOD_SHIFT;
        else if (part == L"win") mods |= MOD_WIN;
        else return false;
        start = plus + 1;
    }
    if (!key || !mods) return false;
    *modifiers = mods;
    *vk = key;
    return true;
}
} // namespace reader::app
