#pragma once
#include "app/config.h"
#include "app/controller.h"
#include "app/settings.h"
#include "app/weblink.h"
#include "dictionary/lexicon.h"
#include "storage/learning.h"
#include <string>
#include <vector>

namespace reader::app::home {
// Presentation helpers for the hub window. Pure functions so they can be unit-tested
// without creating any window.
enum class Tone { Ok, Busy, Idle, Error };

struct ServiceStatus {
    std::wstring caption;  // small caption above the title
    std::wstring title;    // large status line
    std::wstring detail;   // supporting line
    std::wstring sidebar;  // short line for the sidebar footer
    Tone tone{Tone::Idle};
};

// "ctrl+alt+q" -> "Ctrl + Alt + Q"
std::wstring hotkeyDisplay(const std::wstring& hotkey);
// word/phrase/sentence/nuance/concept -> Chinese label (单词/短语/句子/细读/概念)
std::wstring modeLabel(const std::string& mode);
// "2026-12-16 13:44:05" -> "12-16 13:44"
std::wstring shortDate(const std::string& created);
// First non-empty line, trimmed.
std::wstring firstLine(const std::string& text);
ServiceStatus describeService(ModelState state, long long loadMs, LifecycleMode mode,
                              const std::wstring& hotkey, bool hotkeyActive,
                              const std::wstring& lastError);
// Case-insensitive substring filter over selected/answer/note/definition/sentence.
std::vector<size_t> filterVocabulary(const std::vector<storage::VocabEntry>& items,
                                     const std::wstring& query);
// Main line and supporting line for the offline dictionary tile.
std::wstring dictionaryStatus(const dictionary::Lexicon& lexicon, std::wstring* detail);
std::wstring lifecycleHint(LifecycleMode mode);
std::wstring vocabMeta(const storage::VocabEntry& entry);
// One-line result-cache occupancy for the history page: entries and answer bytes against the
// configured limits (from config.json).
std::wstring cacheUsageText(size_t entries, size_t bytes, size_t maxEntries, size_t maxBytes);
// Status line of the 欧路词典 index (词源 + 综合) in the settings card.
std::wstring eudicStatus(int etymologyEntries, int comprehensiveEntries);
// One-line explanation under the 朗读 segmented control.
std::wstring readAloudHint(ReadAloud mode);
// 悬停取词 row of the settings page: its label and the line under its field. Blank (or a
// value that could never be registered) reads as 已关闭.
const wchar_t* hoverHotkeyLabel();
std::wstring hoverHotkeyHint(const std::wstring& hoverHotkey);
// 悬停取词 = 取词快捷键 is one key, not two: the row shows this note instead of the regular
// hint. Empty while the two shortcuts differ (or one of them is blank).
std::wstring hoverHotkeyMergeNote(const std::wstring& hoverHotkey, const std::wstring& hotkey);
// 迷你查词 row of the settings page: its label and the hint next to its field. Blank reads as
// 已关闭 (the mini box then opens from the tray menu only).
const wchar_t* miniHotkeyLabel();
std::wstring miniHotkeyHint(const std::wstring& miniHotkey);

// ---- overview page ----
// The three stat tiles share one width and sit exactly `gap` apart. Any leftover
// pixel (the content width is rarely divisible by three) stays in the right margin,
// so no tile is ever wider than its neighbours.
struct TileRow {
    RECT tiles[3]{};
    int width{};
    int gap{};
};
TileRow overviewTiles(int left, int right, int top, int height, int gap);
// The 怎么用 card teaches the very first lookup: it folds away once one succeeded.
// Existing history or vocabulary entries count as a successful lookup too, so a
// profile created before the stored flag existed starts in the folded state.
bool showHowTo(bool lookedUp, size_t historyCount, size_t vocabCount);
// Headline of the card: 去任意英文页面选中一个词，按 {current shortcut}
std::wstring howToHeadline(const std::wstring& hotkey);

// ---- history list / detail ----
// Second list line: the first line of the explanation, never the sentence again.
std::wstring historySubtitle(const storage::HistoryEntry& entry);
// The 语境 block is hidden when it only repeats the title.
bool showHistoryContext(const storage::HistoryEntry& entry);

// ---- settings page ----
// Collapse state of the 高级 group (sampling temperature); collapsed until opened.
struct SettingsView {
    bool advancedOpen{false};
};
void toggleAdvanced(SettingsView& view);
// Only 空闲时释放显存 asks for the idle minutes.
bool showIdleMinutes(LifecycleMode mode);

// ---- 查词 page ----
// The text a lookup actually runs on: trimmed, inner blank runs collapsed to one space and
// pasted line breaks turned into spaces, so a word, a phrase and a whole sentence all reach
// classify() and the model as one clean line. Empty when nothing is left to look up.
std::wstring searchQuery(const std::wstring& input);
// The lookup mode of a query, the way classify() decides it: "word" / "phrase" / "sentence".
std::string searchModeKey(const std::wstring& query);
std::wstring searchModeLabel(const std::wstring& query);
// Only a word or a phrase is looked up in the offline 词典 books: a sentence has no headword
// (same rule the popup uses for its 词典 area).
bool searchLooksUpDictionary(const std::wstring& query);
// One labelled line of the answer, drawn like the popup draws a word / sentence answer:
// the 标签 in the left column, the value in the right one, and one row (本句义 / 译文) in body
// colour. `label` is empty for a plain paragraph, which is the whole answer.
struct AnswerRow {
    std::wstring label;
    std::wstring text;
    bool focus{};
};
// `chinese` selects the label set of a Chinese→English lookup (英文 / 释义 / 例句, 英文 focused).
std::vector<AnswerRow> answerRows(const std::wstring& body, Mode mode, bool chinese = false);
// 词典 card of a Chinese→English lookup: waiting for the 英文 row while `englishTerm` is still
// empty, otherwise the same "not in the offline dictionary" line for the English word.
std::wstring reverseDictionaryNote(const std::wstring& englishTerm);
// Phase line of the AI 详解 card: 查询中… / 正在加载模型… / 已停止 / the error text. Empty while
// an answer streams in, because the stream speaks for itself.
std::wstring answerStatusText(Phase phase, bool hasBody, const std::wstring& error);
// Timing / cache hint on the right of the 详解 card head ("1.23 s · 缓存命中").
std::wstring answerMetaText(long long totalMs, bool cacheHit);
// One line for the 词典 card when neither book knows the word.
std::wstring dictionaryEmptyNote(const std::wstring& query, Mode mode);
// 网页搜索 / 百科 URLs are built by the shared engine module (app/weblink.h): the page's two
// buttons, the popup "…" menu and 迷你查词 all go through it, so this file no longer carries a
// private copy of the percent encoder.

// ---- 网页搜索 card of the settings page ----
// Name of one engine group as the card heads its rows: 搜索 / 词典 / 百科.
const wchar_t* webGroupLabel(web::Group group);
// One-line status under the card title: which engines the two buttons open right now.
std::wstring webEngineSummary(const std::wstring& searchEngineKey,
                              const std::wstring& encyclopediaKey);

// ---- 启动与常规 card / overview switches ----
// Label of one switch. 开机自动启动的说明随状态变化（"登录后自动启动" / "登录后不会自动运行"），
// so the row always says what the switch currently does.
const wchar_t* startupLabel(StartupSwitch which);
std::wstring startupHint(StartupSwitch which, bool on);
} // namespace reader::app::home