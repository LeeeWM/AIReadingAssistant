#pragma once
#include "app/config.h"
#include <string>
#include <vector>

namespace reader::app::web {
// 网页搜索 / 百科: the URLs the three entry points (hub 查词 page, popup "…" menu, 迷你查词)
// open in the default browser. Nothing here touches the network: the app only ever hands a
// finished URL to ShellExecuteW, so the engine list stays a table of pure functions.
//
// Engines come in three groups and every one of them is switchable from the settings page:
//   搜索 必应 / Google / 百度 (+ 自定义模板)
//   词典 有道 / 剑桥
//   百科 维基中文 / 维基英文 / 百度百科
// webSearchEngine holds the 搜索 or 词典 choice (or "custom"); webEncyclopedia holds the 百科 one.
enum class Group { Search, Dictionary, Encyclopedia };

struct Engine {
    const wchar_t* key;    // stored in config.json ("bing", "youdao", "wiki_zh", "custom" …)
    const wchar_t* label;  // shown on the settings page and in the menus
    Group group;
};

// All engines in group order (搜索, 词典, 百科), including "custom". The settings page and the
// menus enumerate this one list instead of hard-coding the names again.
const std::vector<Engine>& engines();
// nullptr when the key is not in the list.
const Engine* findEngine(const std::wstring& key);
// Admissible for webSearchEngine: the 搜索 group (with "custom") or the 词典 group.
bool isSearchEngineKey(const std::wstring& key);
// Admissible for webEncyclopedia: the 百科 group.
bool isEncyclopediaKey(const std::wstring& key);
// Label of an engine key; unknown keys come back as the key itself.
std::wstring engineLabel(const std::wstring& key);

// The text a search actually runs on: trimmed, inner blank runs and line breaks collapsed to
// one space (the same cleaning the 查词 page applies before a lookup).
std::wstring webQueryText(const std::wstring& input);
// UTF-8 percent encoding: unreserved bytes stay, a space becomes %20, everything else %XX.
std::wstring percentEncode(const std::wstring& text);

// A custom template is used as a URL base: it has to start with http:// or https:// and must
// not contain whitespace. `{q}` marks where the encoded query goes; a template without `{q}`
// gets the encoded query appended to its end (https://www.google.com/search?q= works that way).
bool validTemplate(const std::wstring& templ);

// The finished URL of one engine. An unknown key falls back to 必应 (the default engine) and
// "custom" with an empty or invalid template does the same, so a button is never dead.
std::wstring webSearchUrl(const std::wstring& engineKey, const std::wstring& query,
                          const std::wstring& customTemplate);
// The configured 搜索 engine ("网页搜索" button) and the configured 百科 engine ("百科" button).
std::wstring searchUrl(const Config& config, const std::wstring& query);
std::wstring encyclopediaUrl(const Config& config, const std::wstring& query);
} // namespace reader::app::web
