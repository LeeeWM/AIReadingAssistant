#include "app/home_model.h"
#include "core/selection.h"
#include "query/prompt.h"
#include <algorithm>
#include <cwctype>
#include <cstdio>

namespace reader::app::home {
namespace {
std::wstring wide(const std::string& text) {
    try { return fromUtf8(text); } catch (...) { return {}; }
}
std::wstring trim(const std::wstring& value) {
    size_t a = 0, b = value.size();
    while (a < b && std::iswspace(value[a])) ++a;
    while (b > a && std::iswspace(value[b - 1])) --b;
    return value.substr(a, b - a);
}
std::wstring lower(std::wstring value) {
    for (auto& c : value) c = static_cast<wchar_t>(std::towlower(c));
    return value;
}
std::wstring capitalize(std::wstring value) {
    if (value.empty()) return value;
    value[0] = static_cast<wchar_t>(std::towupper(value[0]));
    return value;
}
std::wstring formatSeconds(long long ms) {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%.1f 秒", double(ms) / 1000.0);
    return buf;
}
} // namespace

std::wstring hotkeyDisplay(const std::wstring& hotkey) {
    std::wstring out;
    std::wstring token;
    auto flush = [&]() {
        const std::wstring t = trim(token);
        token.clear();
        if (t.empty()) return;
        std::wstring part = lower(t);
        if (part == L"ctrl" || part == L"control") part = L"Ctrl";
        else if (part == L"alt") part = L"Alt";
        else if (part == L"shift") part = L"Shift";
        else if (part == L"win" || part == L"windows") part = L"Win";
        else if (part == L"mbutton" || part == L"middle") part = L"鼠标中键";
        else if (part == L"xbutton1") part = L"鼠标侧键 4";
        else if (part == L"xbutton2") part = L"鼠标侧键 5";
        else part = capitalize(part);
        if (!out.empty()) out += L" + ";
        out += part;
    };
    for (wchar_t c : hotkey) {
        if (c == L'+') flush();
        else token += c;
    }
    flush();
    return out;
}

std::wstring modeLabel(const std::string& mode) {
    if (mode == "word") return L"单词";
    if (mode == "phrase") return L"短语";
    if (mode == "sentence") return L"句子";
    if (mode == "nuance") return L"细读";
    if (mode == "concept") return L"概念";
    return wide(mode);
}

std::wstring shortDate(const std::string& created) {
    const std::wstring text = wide(created);
    if (text.size() >= 16 && text[4] == L'-' && text[7] == L'-' && (text[10] == L' ' || text[10] == L'T'))
        return text.substr(5, 5) + L" " + text.substr(11, 5);
    return text.substr(0, std::min<size_t>(16, text.size()));
}

std::wstring firstLine(const std::string& text) {
    const std::wstring value = wide(text);
    size_t pos = 0;
    while (pos < value.size()) {
        size_t end = value.find_first_of(L"\r\n", pos);
        if (end == std::wstring::npos) end = value.size();
        const std::wstring line = trim(value.substr(pos, end - pos));
        if (!line.empty()) return line;
        pos = end + 1;
    }
    return {};
}

ServiceStatus describeService(ModelState state, long long loadMs, LifecycleMode mode,
                              const std::wstring& hotkey, bool hotkeyActive,
                              const std::wstring& lastError) {
    ServiceStatus status;
    status.caption = L"推理服务";
    const std::wstring key = hotkeyDisplay(hotkey);
    switch (state) {
    case ModelState::Ready: {
        status.tone = Tone::Ok;
        status.title = L"就绪，可以开始划词";
        std::wstring detail = L"加载用时 " + formatSeconds(loadMs >= 0 ? loadMs : 0) + L" · " + lifecycleModeLabel(mode);
        if (!hotkeyActive) detail += L" · 取词已暂停";
        else if (!key.empty()) detail += L" · 快捷键 " + key;
        status.detail = detail;
        status.sidebar = L"推理服务就绪";
        break;
    }
    case ModelState::Loading:
        status.tone = Tone::Busy;
        status.title = L"正在加载模型…";
        status.detail = L"首次加载通常需要几秒，完成后即可查询";
        status.sidebar = L"正在加载模型…";
        break;
    case ModelState::Failed:
        status.tone = Tone::Error;
        status.title = L"加载失败";
        status.detail = lastError.empty() ? L"请检查模型路径与引擎设置，然后重试" : trim(lastError);
        status.sidebar = L"模型加载失败";
        break;
    case ModelState::Stopped:
    default:
        status.tone = Tone::Idle;
        status.title = L"模型未加载";
        if (mode == LifecycleMode::Manual)
            status.detail = L"当前为手动模式，点击「加载模型」后再查询";
        else if (!hotkeyActive)
            status.detail = L"取词已暂停，可在托盘菜单重新启用";
        else
            status.detail = L"首次查询时会自动加载 · 快捷键 " + (key.empty() ? std::wstring(L"-") : key);
        status.sidebar = L"模型未加载";
        break;
    }
    return status;
}

std::vector<size_t> filterVocabulary(const std::vector<storage::VocabEntry>& items,
                                     const std::wstring& query) {
    const std::wstring needle = lower(trim(query));
    std::vector<size_t> result;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!needle.empty()) {
            const auto& e = items[i];
            const std::wstring hay = lower(wide(e.selected + " " + e.answer + " " + e.note + " " +
                                                e.definition + " " + e.sentence + " " + e.partOfSpeech +
                                                " " + e.source));
            if (hay.find(needle) == std::wstring::npos) continue;
        }
        result.push_back(i);
    }
    return result;
}

std::wstring dictionaryStatus(const dictionary::Lexicon& lexicon, std::wstring* detail) {
    if (lexicon.size() == 0) {
        if (detail) *detail = L"放入 dictionary.json 后启用";
        return L"未加载";
    }
    const auto& meta = lexicon.metadata();
    std::wstring name = wide(meta.name);
    if (name.empty()) name = L"已加载";
    if (detail) {
        std::wstring line = std::to_wstring(lexicon.size()) + L" 条";
        if (!meta.version.empty()) line += L" · 版本 " + wide(meta.version);
        if (!meta.license.empty()) line += L" · " + wide(meta.license);
        *detail = line;
    }
    return name;
}

std::wstring lifecycleHint(LifecycleMode mode) {
    switch (mode) {
    case LifecycleMode::Eco: return L"空闲一段时间后自动卸载模型，下一次查询再重新加载。";
    case LifecycleMode::Manual: return L"由你决定何时加载和卸载模型，适合显存紧张时。";
    case LifecycleMode::Resident:
    default: return L"模型始终就绪，查询随时可用；需要时可手动卸载释放显存。";
    }
}

// Status line of the 欧路词典 index in the settings card. The two books are what the popup
// prints as its 词典 area; without the index the area is simply not shown.
std::wstring eudicStatus(int etymologyEntries, int comprehensiveEntries) {
    if (etymologyEntries <= 0 && comprehensiveEntries <= 0)
        return L"欧路词典未索引 · 运行 tools/import_eudic_dicts.py 后显示词源与综合词典";
    std::wstring line = L"欧路词典已索引：";
    if (etymologyEntries > 0)
        line += L"优词词源 " + std::to_wstring(etymologyEntries) + L" 条";
    if (comprehensiveEntries > 0) {
        if (etymologyEntries > 0) line += L" · ";
        line += L"英汉大词典 " + std::to_wstring(comprehensiveEntries) + L" 条";
    }
    return line;
}

std::wstring readAloudHint(ReadAloud mode) {
    if (mode == ReadAloud::Auto)
        return L"每次查词结果出来就自动朗读单词（句子与细读模式不朗读）。";
    return L"只在你点击浮窗标题行的喇叭时朗读。";
}

const wchar_t* hoverHotkeyLabel() { return L"悬停取词快捷键"; }

std::wstring hoverHotkeyHint(const std::wstring& hoverHotkey) {
    const std::wstring key = hotkeyDisplay(hoverHotkey);
    if (key.empty()) return L"留空：与主取词快捷键共用，有选区先读选区，否则读鼠标下的词。";
    return L"鼠标停在词上时按 " + key + L" 取词；留空则与主取词快捷键共用。";
}

namespace {
// The stored form of a shortcut text (" Ctrl + Middle " -> "ctrl+mbutton"), empty when the
// text is blank or could never be registered. Same normalisation the config file uses.
std::wstring normalisedHotkey(const std::wstring& text) {
    UINT mods = 0, vk = 0;
    if (!parseHotkey(text, &mods, &vk)) return {};
    return formatHotkey(mods, vk);
}
} // namespace

std::wstring hoverHotkeyMergeNote(const std::wstring& hoverHotkey, const std::wstring& hotkey) {
    const std::wstring hover = normalisedHotkey(hoverHotkey);
    const std::wstring main = normalisedHotkey(hotkey);
    if (hover.empty() || main.empty() || hover != main) return {};
    return L"与取词键相同，已合并";
}

const wchar_t* miniHotkeyLabel() { return L"迷你查词快捷键"; }

std::wstring miniHotkeyHint(const std::wstring& miniHotkey) {
    const std::wstring key = hotkeyDisplay(miniHotkey);
    if (key.empty()) return L"留空：关闭迷你查词热键，仍可从托盘菜单打开迷你查词。";
    return L"按 " + key + L" 呼出迷你查词窗口；留空则关闭这个热键。";
}

std::wstring vocabMeta(const storage::VocabEntry& entry) {
    std::wstring meta = modeLabel(entry.mode);
    const std::wstring when = wide(entry.created);
    if (!when.empty()) meta += L" · " + when;
    return meta;
}

std::wstring cacheUsageText(size_t entries, size_t bytes, size_t maxEntries, size_t maxBytes) {
    auto size = [](size_t value) -> std::wstring {
        wchar_t buf[48];
        if (value < 1024) std::swprintf(buf, 48, L"%zu B", value);
        else if (value < 1024u * 1024u) std::swprintf(buf, 48, L"%.1f KB", double(value) / 1024.0);
        else std::swprintf(buf, 48, L"%.1f MB", double(value) / (1024.0 * 1024.0));
        return buf;
    };
    return L"结果缓存：已存 " + std::to_wstring(entries) + L" 条 · " + size(bytes) +
           L"（上限 " + std::to_wstring(maxEntries) + L" 条 · " + size(maxBytes) + L"）";
}

TileRow overviewTiles(int left, int right, int top, int height, int gap) {
    TileRow row;
    row.gap = gap < 0 ? 0 : gap;
    const int width = (right - left - 2 * row.gap) / 3;
    row.width = width < 1 ? 1 : width;
    for (int i = 0; i < 3; ++i) {
        const int x = left + i * (row.width + row.gap);
        row.tiles[i] = RECT{x, top, x + row.width, top + height};
    }
    return row;
}

bool showHowTo(bool lookedUp, size_t historyCount, size_t vocabCount) {
    return !(lookedUp || historyCount > 0 || vocabCount > 0);
}

std::wstring howToHeadline(const std::wstring& hotkey) {
    const std::wstring key = hotkeyDisplay(hotkey);
    if (key.empty()) return L"去任意英文页面选中一个词";
    return L"去任意英文页面选中一个词，按 " + key;
}

std::wstring historySubtitle(const storage::HistoryEntry& entry) {
    std::wstring line = firstLine(entry.answer);
    if (!line.empty()) return line;
    return firstLine(entry.context);   // an empty explanation falls back to the context
}

bool showHistoryContext(const storage::HistoryEntry& entry) {
    const std::wstring context = trim(wide(entry.context));
    if (context.empty()) return false;
    return context != trim(wide(entry.selected));
}

void toggleAdvanced(SettingsView& view) { view.advancedOpen = !view.advancedOpen; }

bool showIdleMinutes(LifecycleMode mode) { return mode == LifecycleMode::Eco; }

// ---------- 查词 page ----------

std::wstring searchQuery(const std::wstring& input) {
    // One cleaning rule for a lookup and for a 网页搜索 URL (app/weblink.h owns it).
    return web::webQueryText(input);
}

std::string searchModeKey(const std::wstring& query) {
    const std::wstring text = searchQuery(query);
    if (text.empty()) return "word";
    switch (classify(text)) {
    case Mode::Phrase: return "phrase";
    case Mode::Sentence: return "sentence";
    case Mode::Nuance: return "nuance";
    case Mode::Concept: return "concept";
    case Mode::Word:
    default: return "word";
    }
}

std::wstring searchModeLabel(const std::wstring& query) {
    return modeLabel(searchModeKey(query));
}

bool searchLooksUpDictionary(const std::wstring& query) {
    const std::wstring text = searchQuery(query);
    if (text.empty()) return false;
    const Mode mode = classify(text);
    return mode == Mode::Word || mode == Mode::Phrase;
}

std::vector<AnswerRow> answerRows(const std::wstring& body, Mode mode, bool chinese) {
    std::vector<AnswerRow> rows;
    if (body.empty()) return rows;
    const ResultLabels known = chinese ? chineseResultLabels() : resultLabels(mode);
    if (known.labels.empty()) {
        rows.push_back({{}, body, false});
        return rows;
    }
    std::vector<AnswerRow> parsed;
    bool labelled = false;
    size_t pos = 0;
    while (pos <= body.size()) {
        const size_t eol = body.find(L'\n', pos);
        std::wstring line = body.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? body.size() + 1 : eol + 1;
        const std::wstring text = trim(line);
        if (text.empty()) continue;                 // blank lines separate, they are not content
        AnswerRow row{{}, text, false};
        // The label ends at the first colon and is only a couple of characters long.
        for (size_t sep = 1; sep <= 4 && sep < text.size(); ++sep) {
            if (text[sep] != L'：' && text[sep] != L':') continue;
            const std::wstring head = text.substr(0, sep);
            for (const auto& label : known.labels) {
                if (label != head) continue;
                row.label = head + L"：";
                row.text = searchQuery(text.substr(sep + 1));
                row.focus = head == known.focus;
                labelled = true;
                break;
            }
            break;
        }
        parsed.push_back(std::move(row));
    }
    if (!labelled || parsed.empty()) {
        rows.push_back({{}, body, false});
        return rows;
    }
    return parsed;
}

std::wstring answerStatusText(Phase phase, bool hasBody, const std::wstring& error) {
    switch (phase) {
    case Phase::LoadingModel: return L"正在加载模型…";
    case Phase::Querying: return hasBody ? std::wstring() : std::wstring(L"查询中…");
    case Phase::Done: return {};
    case Phase::Cancelled: return L"已停止";
    case Phase::Truncated: return L"已截断（达到长度上限）";
    case Phase::Error: return error.empty() ? std::wstring(L"出错了，请重试") : error;
    case Phase::NeedsLoad: return error.empty() ? std::wstring(L"模型未加载，点击「加载模型」") : error;
    }
    return {};
}

std::wstring answerMetaText(long long totalMs, bool cacheHit) {
    std::wstring text;
    if (totalMs >= 0) {
        wchar_t buf[32];
        std::swprintf(buf, 32, L"%.2f s", double(totalMs) / 1000.0);
        text = buf;
    }
    if (cacheHit) {
        if (!text.empty()) text += L" · ";
        text += L"缓存命中";
    }
    return text;
}

std::wstring dictionaryEmptyNote(const std::wstring& query, Mode mode) {
    const std::wstring text = searchQuery(query);
    if (text.empty()) return L"输入单词或短语后，这里显示词源与综合词典的释义";
    if (mode != Mode::Word && mode != Mode::Phrase)
        return L"整句不查词典，看上面的 AI 详解；也可以选中一个词再查";
    return L"离线词典里没有「" + text + L"」：看 AI 详解，或到网页查一查";
}

std::wstring reverseDictionaryNote(const std::wstring& englishTerm) {
    if (englishTerm.empty()) return L"AI 给出英文对应词后，这里显示它的词典释义";
    return L"离线词典里没有「" + englishTerm + L"」：看 AI 详解，或到网页查一查";
}

const wchar_t* webGroupLabel(web::Group group) {
    switch (group) {
    case web::Group::Search: return L"搜索";
    case web::Group::Dictionary: return L"词典";
    case web::Group::Encyclopedia: return L"百科";
    }
    return L"搜索";
}

std::wstring webEngineSummary(const std::wstring& searchEngineKey,
                              const std::wstring& encyclopediaKey) {
    return L"网页搜索用「" + web::engineLabel(searchEngineKey) + L"」，百科用「" +
           web::engineLabel(encyclopediaKey) + L"」";
}

const wchar_t* startupLabel(StartupSwitch which) {
    switch (which) {
    case StartupSwitch::Autostart: return L"开机自动启动";
    case StartupSwitch::SilentStart: return L"静默启动";
    case StartupSwitch::PreloadModel: return L"启动时加载模型";
    case StartupSwitch::CloseToTray: return L"关闭主窗口最小化到托盘";
    }
    return L"";
}

std::wstring startupHint(StartupSwitch which, bool on) {
    switch (which) {
    case StartupSwitch::Autostart:
        return on ? L"登录 Windows 后自动运行" : L"登录 Windows 后不会自动运行";
    case StartupSwitch::SilentStart:
        return on ? L"启动后只在托盘，不弹出主界面" : L"启动后直接显示主界面";
    case StartupSwitch::PreloadModel:
        return on ? L"启动时就绪，第一次查词不用等" : L"第一次查词时才加载模型";
    case StartupSwitch::CloseToTray:
        return on ? L"点 ✕ 只隐藏到托盘，程序继续在后台" : L"点 ✕ 直接退出程序";
    }
    return {};
}
} // namespace reader::app::home
