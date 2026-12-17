#include "app/weblink.h"
#include "core/selection.h"
#include <cwctype>

namespace reader::app::web {
namespace {
// Built-in templates, keyed by engine key. "custom" is not in here: it comes from config.
struct Builtin {
    const wchar_t* key;
    const wchar_t* templ;
};
constexpr Builtin kBuiltins[] = {
    {L"bing", L"https://www.bing.com/search?q={q}"},
    {L"google", L"https://www.google.com/search?q={q}"},
    {L"baidu", L"https://www.baidu.com/s?wd={q}"},
    {L"youdao", L"https://dict.youdao.com/result?word={q}&lang=en"},
    {L"cambridge", L"https://dictionary.cambridge.org/dictionary/english/{q}"},
    {L"wiki_zh", L"https://zh.wikipedia.org/w/index.php?search={q}"},
    {L"wiki_en", L"https://en.wikipedia.org/w/index.php?search={q}"},
    {L"baike", L"https://baike.baidu.com/search/word?word={q}"},
};

const std::vector<Engine> kEngines = {
    {L"bing", L"必应", Group::Search},
    {L"google", L"Google", Group::Search},
    {L"baidu", L"百度", Group::Search},
    {L"custom", L"自定义", Group::Search},
    {L"youdao", L"有道", Group::Dictionary},
    {L"cambridge", L"剑桥", Group::Dictionary},
    {L"wiki_zh", L"维基中文", Group::Encyclopedia},
    {L"wiki_en", L"维基英文", Group::Encyclopedia},
    {L"baike", L"百度百科", Group::Encyclopedia},
};

const wchar_t* builtinTemplate(const std::wstring& key) {
    for (const auto& entry : kBuiltins)
        if (key == entry.key) return entry.templ;
    return nullptr;
}

std::wstring trim(const std::wstring& value) {
    size_t a = 0, b = value.size();
    while (a < b && std::iswspace(value[a])) ++a;
    while (b > a && std::iswspace(value[b - 1])) --b;
    return value.substr(a, b - a);
}

// Replaces every `{q}` of the template with the encoded query. A template without `{q}` gets
// the query appended to its end: https://www.google.com/search?q= is a valid base on its own.
std::wstring applyTemplate(const std::wstring& templ, const std::wstring& encoded) {
    std::wstring out;
    size_t at = 0;
    bool placed = false;
    for (;;) {
        const size_t hit = templ.find(L"{q}", at);
        if (hit == std::wstring::npos) break;
        out += templ.substr(at, hit - at);
        out += encoded;
        at = hit + 3;
        placed = true;
    }
    out += templ.substr(at);
    if (!placed) out += encoded;
    return out;
}
} // namespace

const std::vector<Engine>& engines() { return kEngines; }

const Engine* findEngine(const std::wstring& key) {
    for (const auto& engine : kEngines)
        if (key == engine.key) return &engine;
    return nullptr;
}

bool isSearchEngineKey(const std::wstring& key) {
    const Engine* engine = findEngine(key);
    return engine && engine->group != Group::Encyclopedia;
}

bool isEncyclopediaKey(const std::wstring& key) {
    const Engine* engine = findEngine(key);
    return engine && engine->group == Group::Encyclopedia;
}

std::wstring engineLabel(const std::wstring& key) {
    const Engine* engine = findEngine(key);
    return engine ? std::wstring(engine->label) : key;
}

std::wstring webQueryText(const std::wstring& input) {
    std::wstring out;
    bool pendingSpace = false;
    for (wchar_t c : input) {
        if (std::iswspace(c)) {
            pendingSpace = !out.empty();
            continue;
        }
        if (pendingSpace) {
            out += L' ';
            pendingSpace = false;
        }
        out += c;
    }
    return out;
}

std::wstring percentEncode(const std::wstring& text) {
    std::string bytes;
    try {
        bytes = utf8(text);
    } catch (...) {
        return {};
    }
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::wstring out;
    for (unsigned char c : bytes) {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                           c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) {
            out += wchar_t(c);
        } else if (c == ' ') {
            out += L"%20";
        } else {
            out += L'%';
            out += wchar_t(kHex[c >> 4]);
            out += wchar_t(kHex[c & 0x0F]);
        }
    }
    return out;
}

bool validTemplate(const std::wstring& templ) {
    const std::wstring text = trim(templ);
    if (text.empty() || text.size() > 512) return false;
    const bool http = text.rfind(L"http://", 0) == 0;
    const bool https = text.rfind(L"https://", 0) == 0;
    if (!http && !https) return false;
    const size_t hostStart = https ? 8 : 7;
    if (text.size() <= hostStart) return false;                      // no host at all
    if (text.find(L' ') != std::wstring::npos) return false;         // a URL never has blanks
    for (wchar_t c : text) {
        if (c < 0x21 || c == 0x7F) return false;                     // control characters
    }
    return true;
}

std::wstring webSearchUrl(const std::wstring& engineKey, const std::wstring& query,
                          const std::wstring& customTemplate) {
    const std::wstring encoded = percentEncode(webQueryText(query));
    std::wstring templ;
    if (engineKey == L"custom") {
        if (validTemplate(customTemplate)) templ = trim(customTemplate);
    } else if (const wchar_t* builtin = builtinTemplate(engineKey)) {
        templ = builtin;
    }
    // Unknown engine, or 自定义 without a usable template: the default 必应 URL, never an
    // empty string, so a button that opens it always does something sensible.
    if (templ.empty()) templ = kBuiltins[0].templ;
    return applyTemplate(templ, encoded);
}

std::wstring searchUrl(const Config& config, const std::wstring& query) {
    const std::wstring engine = isSearchEngineKey(config.webSearchEngine) ? config.webSearchEngine
                                                                          : std::wstring(L"bing");
    return webSearchUrl(engine, query, config.webSearchTemplate);
}

std::wstring encyclopediaUrl(const Config& config, const std::wstring& query) {
    const std::wstring engine = isEncyclopediaKey(config.webEncyclopedia) ? config.webEncyclopedia
                                                                         : std::wstring(L"wiki_zh");
    return webSearchUrl(engine, query, config.webSearchTemplate);
}
} // namespace reader::app::web
