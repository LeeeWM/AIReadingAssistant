#include "check.h"
#include "app/home_model.h"
#include <string>

using namespace reader;
using namespace reader::app;
using namespace reader::app::home;

int main() {
    // --- hotkey formatting ---
    CHECK(hotkeyDisplay(L"ctrl+alt+q") == L"Ctrl + Alt + Q");
    CHECK(hotkeyDisplay(L"ctrl+shift+f5") == L"Ctrl + Shift + F5");
    CHECK(hotkeyDisplay(L"win+space") == L"Win + Space");
    CHECK(hotkeyDisplay(L"xbutton1") == L"鼠标侧键 4");
    CHECK(hotkeyDisplay(L"alt+xbutton2") == L"Alt + 鼠标侧键 5");
    CHECK(hotkeyDisplay(L"ctrl+mbutton") == L"Ctrl + 鼠标中键");
    CHECK(hotkeyDisplay(L"ctrl+alt+middle") == L"Ctrl + Alt + 鼠标中键");
    CHECK(hotkeyDisplay(L"") == L"");

    // --- mode labels (unified with the popup's 细读 / 概念 chips) ---
    CHECK(modeLabel("word") == L"单词");
    CHECK(modeLabel("phrase") == L"短语");
    CHECK(modeLabel("sentence") == L"句子");
    CHECK(modeLabel("nuance") == L"细读");
    CHECK(modeLabel("concept") == L"概念");
    CHECK(modeLabel("other") == L"other");

    // --- short date / first line ---
    CHECK(shortDate("2026-12-16 13:44:05") == L"12-16 13:44");
    CHECK(shortDate("2026-12-16T13:44:05") == L"12-16 13:44");
    CHECK(shortDate("short") == L"short");
    CHECK(shortDate("") == L"");
    CHECK(firstLine("\r\n  first real line  \nsecond") == L"first real line");
    CHECK(firstLine("only one") == L"only one");
    CHECK(firstLine("").empty());

    // --- service status descriptions ---
    {
        const auto ready = describeService(ModelState::Ready, 2800, LifecycleMode::Resident,
                                           L"ctrl+alt+q", true, L"");
        CHECK(ready.tone == Tone::Ok);
        CHECK(ready.title.find(L"就绪") != std::wstring::npos);
        CHECK(ready.detail.find(L"2.8 秒") != std::wstring::npos);
        CHECK(ready.detail.find(L"Ctrl + Alt + Q") != std::wstring::npos);
        CHECK(ready.detail.find(L"暂停") == std::wstring::npos);

        const auto paused = describeService(ModelState::Ready, 2800, LifecycleMode::Eco,
                                            L"ctrl+alt+q", false, L"");
        CHECK(paused.detail.find(L"取词已暂停") != std::wstring::npos);
        CHECK(paused.detail.find(L"空闲时释放显存") != std::wstring::npos);

        const auto loading = describeService(ModelState::Loading, -1, LifecycleMode::Resident,
                                             L"ctrl+alt+q", true, L"");
        CHECK(loading.tone == Tone::Busy);
        CHECK(loading.title.find(L"正在加载") != std::wstring::npos);

        const auto stoppedResident = describeService(ModelState::Stopped, -1, LifecycleMode::Resident,
                                                     L"ctrl+alt+q", true, L"");
        CHECK(stoppedResident.tone == Tone::Idle);
        CHECK(stoppedResident.title == L"模型未加载");
        CHECK(stoppedResident.detail.find(L"自动加载") != std::wstring::npos);

        const auto stoppedManual = describeService(ModelState::Stopped, -1, LifecycleMode::Manual,
                                                   L"ctrl+alt+q", true, L"");
        CHECK(stoppedManual.detail.find(L"手动") != std::wstring::npos);

        const auto stoppedPaused = describeService(ModelState::Stopped, -1, LifecycleMode::Resident,
                                                   L"ctrl+alt+q", false, L"");
        CHECK(stoppedPaused.detail.find(L"暂停") != std::wstring::npos);

        const auto failed = describeService(ModelState::Failed, -1, LifecycleMode::Resident,
                                            L"ctrl+alt+q", true, L"missing model file");
        CHECK(failed.tone == Tone::Error);
        CHECK(failed.detail == L"missing model file");
        const auto failedEmpty = describeService(ModelState::Failed, -1, LifecycleMode::Resident,
                                                 L"ctrl+alt+q", true, L"");
        CHECK(!failedEmpty.detail.empty());
    }

    // --- vocabulary filtering ---
    {
        std::vector<storage::VocabEntry> items(3);
        items[0].selected = "duck";
        items[0].answer = "名词，鸭子";
        items[0].sentence = "She saw him duck as a duck flew past.";
        items[1].selected = "granted";
        items[1].answer = "理所当然";
        items[1].definition = "承认；同意";
        items[1].note = "take for granted";
        items[1].source = "自测阅读来源";
        items[2].selected = "Try";
        items[2].partOfSpeech = "v.";

        CHECK(filterVocabulary(items, L"").size() == 3);
        const auto byWord = filterVocabulary(items, L"DUCK");
        CHECK(byWord.size() == 1 && byWord[0] == 0);
        const auto byNote = filterVocabulary(items, L"take for");
        CHECK(byNote.size() == 1 && byNote[0] == 1);
        const auto byDef = filterVocabulary(items, L"同意");
        CHECK(byDef.size() == 1 && byDef[0] == 1);
        const auto bySentence = filterVocabulary(items, L" FLEW ");
        CHECK(bySentence.size() == 1 && bySentence[0] == 0);
        const auto bySource = filterVocabulary(items, L"自测阅读来源");
        CHECK(bySource.size() == 1 && bySource[0] == 1);
        const auto none = filterVocabulary(items, L"zzz-not-there");
        CHECK(none.empty());
    }

    // --- dictionary status line ---
    {
        dictionary::Lexicon empty;
        std::wstring detail;
        CHECK(dictionaryStatus(empty, &detail) == L"未加载");
        CHECK(detail.find(L"dictionary.json") != std::wstring::npos);

        dictionary::Lexicon loaded;
        std::string error;
        CHECK(loaded.loadFile(L"tests/fixtures/dictionary-sample.json", &error));
        CHECK(dictionaryStatus(loaded, &detail) != L"未加载");
        CHECK(detail.find(L"条") != std::wstring::npos);
    }

    // --- lifecycle hints and vocabulary meta ---
    CHECK(lifecycleHint(LifecycleMode::Resident).find(L"始终就绪") != std::wstring::npos);
    CHECK(lifecycleHint(LifecycleMode::Eco).find(L"空闲") != std::wstring::npos);
    CHECK(lifecycleHint(LifecycleMode::Manual).find(L"手动") == std::wstring::npos);
    storage::VocabEntry entry;
    entry.mode = "phrase";
    entry.created = "2026-12-16 13:44:05";
    const std::wstring meta = vocabMeta(entry);
    CHECK(meta.find(L"短语") != std::wstring::npos);
    CHECK(meta.find(L"2026-12-16 13:44:05") != std::wstring::npos);

    // --- result cache occupancy line ---
    CHECK(cacheUsageText(0, 0, 5000, 50u * 1024u * 1024u).find(L"0 条") != std::wstring::npos);
    CHECK(cacheUsageText(0, 0, 5000, 50u * 1024u * 1024u).find(L"0 B") != std::wstring::npos);
    const std::wstring usage = cacheUsageText(12, 1536, 5000, 50u * 1024u * 1024u);
    CHECK(usage.find(L"12 条") != std::wstring::npos);
    CHECK(usage.find(L"1.5 KB") != std::wstring::npos);
    CHECK(usage.find(L"5000 条") != std::wstring::npos);
    CHECK(usage.find(L"50.0 MB") != std::wstring::npos);

    // --- overview stat tiles: equal widths, exactly 12 px apart ---
    {
        // 796 logical px is the overview content width at 1060 px / 96 dpi (not divisible
        // by three), so this is the case that used to give the last tile an extra pixel.
        const TileRow row = overviewTiles(238, 1034, 100, 88, 12);
        CHECK(row.width == 257);
        CHECK(row.gap == 12);
        for (int i = 0; i < 3; ++i) {
            CHECK(row.tiles[i].right - row.tiles[i].left == row.width);
            CHECK(row.tiles[i].top == 100 && row.tiles[i].bottom == 188);
        }
        CHECK(row.tiles[1].left - row.tiles[0].right == 12);
        CHECK(row.tiles[2].left - row.tiles[1].right == 12);
        CHECK(row.tiles[0].left == 238);
        // The row never overflows the content width; the leftover pixel stays in the margin.
        CHECK(row.tiles[2].right <= 1034 && 1034 - row.tiles[2].right < 3);
        // A width divisible by three fills the row exactly.
        const TileRow exact = overviewTiles(0, 3 * 200 + 2 * 12, 0, 88, 12);
        CHECK(exact.width == 200 && exact.tiles[2].right == 624);
        // Degenerate input never produces negative widths.
        const TileRow tiny = overviewTiles(0, 10, 0, 88, 12);
        CHECK(tiny.width == 1);
    }

    // --- 怎么用 folds away after the first successful lookup ---
    {
        CHECK(showHowTo(false, 0, 0));           // never looked up: the card teaches
        CHECK(!showHowTo(true, 0, 0));           // stored flag from a lookup
        CHECK(!showHowTo(false, 1, 0));          // existing history (older profile)
        CHECK(!showHowTo(false, 0, 1));          // existing vocabulary (older profile)
        CHECK(!showHowTo(true, 5, 5));
        // The headline names the current shortcut, so a rebound key shows up here.
        CHECK(howToHeadline(L"ctrl+alt+q") == L"去任意英文页面选中一个词，按 Ctrl + Alt + Q");
        CHECK(howToHeadline(L"ctrl+shift+f5") == L"去任意英文页面选中一个词，按 Ctrl + Shift + F5");
        CHECK(howToHeadline(L"") == L"去任意英文页面选中一个词");
    }

    // --- history list second line: first line of the explanation, not the sentence ---
    {
        storage::HistoryEntry h;
        h.selected = "trying";
        h.context = "She found his attitude rather trying.";
        h.answer = "词性：adj.\n本句义：令人心烦的，难相处的\n整句：她觉得他的态度相当令人烦恼。";
        CHECK(historySubtitle(h) == L"词性：adj.");        // never the original sentence
        CHECK(historySubtitle(h) != L"She found his attitude rather trying.");
        h.answer = "\n\n  第一行解释  \n第二行";
        CHECK(historySubtitle(h) == L"第一行解释");
        h.answer = "";                                     // empty answer falls back to context
        CHECK(historySubtitle(h) == L"She found his attitude rather trying.");
        h.answer = "\n \n";
        h.context = "";
        CHECK(historySubtitle(h).empty());

        // 语境 is hidden when it only repeats the title.
        h.context = "She found his attitude rather trying.";
        h.selected = "She found his attitude rather trying.";
        CHECK(!showHistoryContext(h));
        h.context = "  She found his attitude rather trying.  ";   // surrounding blanks ignored
        CHECK(!showHistoryContext(h));
        h.context = "She found his attitude rather trying.";
        h.selected = "trying";
        CHECK(showHistoryContext(h));
        h.context = "";
        CHECK(!showHistoryContext(h));
        h.context = "   ";
        CHECK(!showHistoryContext(h));
    }

    // --- settings: 高级 group starts collapsed, 运行模式 labels, idle minutes only for Eco ---
    {
        SettingsView view;                                 // default state
        CHECK(!view.advancedOpen);
        toggleAdvanced(view);
        CHECK(view.advancedOpen);
        toggleAdvanced(view);
        CHECK(!view.advancedOpen);

        CHECK(showIdleMinutes(LifecycleMode::Eco));
        CHECK(!showIdleMinutes(LifecycleMode::Resident));
        CHECK(!showIdleMinutes(LifecycleMode::Manual));

        // New names, unchanged storage keys.
        CHECK(lifecycleModeLabel(LifecycleMode::Resident) == L"始终就绪");
        CHECK(lifecycleModeLabel(LifecycleMode::Eco) == L"空闲时释放显存");
        CHECK(lifecycleModeLabel(LifecycleMode::Manual) == L"手动加载");
        CHECK(std::wstring(lifecycleModeKey(LifecycleMode::Resident)) == L"resident");
        CHECK(std::wstring(lifecycleModeKey(LifecycleMode::Eco)) == L"eco");
        CHECK(std::wstring(lifecycleModeKey(LifecycleMode::Manual)) == L"manual");
        LifecycleMode parsed{};
        CHECK(parseLifecycleMode(L"eco", &parsed) && parsed == LifecycleMode::Eco);
        CHECK(parseLifecycleMode(L"manual", &parsed) && parsed == LifecycleMode::Manual);
    }

    // --- default shortcut Ctrl+Alt+Q, an existing user's config is kept ---
    {
        const Config defaults;
        CHECK(defaults.hotkey == L"ctrl+alt+q");
        // A config written by an older build (or one the user changed by hand) survives.
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+q\",\"temperature\":0.4}", defaults);
        CHECK(legacy.hotkey == L"ctrl+q");
        CHECK(legacy.temperature == 0.4);
        const Config own = parseConfigJson("{\"hotkey\":\"ctrl+alt+d\"}", defaults);
        CHECK(own.hotkey == L"ctrl+alt+d");
        // Nothing stored yet: the new default applies.
        CHECK(parseConfigJson("{}", defaults).hotkey == L"ctrl+alt+q");
        CHECK(parseConfigJson("{broken", defaults).hotkey == L"ctrl+alt+q");
    }

    // --- 悬停取词: the settings row the user can edit, and its default ---
    {
        // 悬停取词 shares the main shortcut by default (no extra global hotkey).
        CHECK(Config{}.hoverHotkey.empty());
        CHECK(Config{}.hotkey == L"ctrl+alt+q");
        CHECK(parseConfigJson("{}", Config{}).hoverHotkey.empty());
        // A stored shortcut adds a separate hover key.
        CHECK(parseConfigJson("{\"hoverHotkey\":\"ctrl+alt+h\"}", Config{}).hoverHotkey == L"ctrl+alt+h");

        // The settings page shows a label and a hint that names the current shortcut.
        CHECK(std::wstring(hoverHotkeyLabel()) == L"悬停取词快捷键");
        CHECK(hoverHotkeyHint(L"ctrl+alt+h") == L"鼠标停在词上时按 Ctrl + Alt + H 取词；留空则与主取词快捷键共用。");
        CHECK(hoverHotkeyHint(L"ctrl+shift+f5").find(L"Ctrl + Shift + F5") != std::wstring::npos);
        // Cleared field: the hint explains that the main shortcut is shared.
        CHECK(hoverHotkeyHint(L"").find(L"主取词快捷键") != std::wstring::npos);
        CHECK(hoverHotkeyHint(L"   ").find(L"主取词快捷键") != std::wstring::npos);
        CHECK(hoverHotkeyHint(L"") != hoverHotkeyHint(L"ctrl+alt+h"));

        // 悬停取词 repeating the 取词 shortcut is one key: the row says so instead of hinting.
        CHECK(hoverHotkeyMergeNote(L"ctrl+mbutton", L"ctrl+mbutton") == L"与取词键相同，已合并");
        CHECK(hoverHotkeyMergeNote(L" Ctrl + Middle ", L"ctrl+mbutton") == L"与取词键相同，已合并");
        CHECK(hoverHotkeyMergeNote(L"ctrl+alt+q", L"ctrl+alt+q").find(L"已合并") != std::wstring::npos);
        // Different shortcuts, a blank hover field or a blank main one show the regular hint.
        CHECK(hoverHotkeyMergeNote(L"ctrl+alt+h", L"ctrl+alt+q").empty());
        CHECK(hoverHotkeyMergeNote(L"", L"ctrl+alt+q").empty());
        CHECK(hoverHotkeyMergeNote(L"   ", L"ctrl+alt+q").empty());
        CHECK(hoverHotkeyMergeNote(L"ctrl+alt+q", L"").empty());
        CHECK(hoverHotkeyMergeNote(L"ctrl+alt", L"ctrl+alt").empty());   // unusable text
    }

    // --- 迷你查词: the new settings row and its config defaults ---
    {
        CHECK(Config{}.miniHotkey == L"ctrl+m");
        CHECK(Config{}.miniWidth == 470 && Config{}.miniHeight == 460);
        CHECK(parseConfigJson("{}", Config{}).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\"\"}", Config{}).miniHotkey.empty());

        // The settings page shows a label and a hint that names the current shortcut.
        CHECK(std::wstring(miniHotkeyLabel()) == L"迷你查词快捷键");
        CHECK(miniHotkeyHint(L"ctrl+m") == L"按 Ctrl + M 呼出迷你查词窗口；留空则关闭这个热键。");
        CHECK(miniHotkeyHint(L"ctrl+shift+m").find(L"Ctrl + Shift + M") != std::wstring::npos);
        // Blank field: the hint explains that only the shortcut is off.
        CHECK(miniHotkeyHint(L"").find(L"关闭") != std::wstring::npos);
        CHECK(miniHotkeyHint(L"   ").find(L"关闭") != std::wstring::npos);
        CHECK(miniHotkeyHint(L"") != miniHotkeyHint(L"ctrl+m"));
    }

    // --- 朗读 settings: 点击朗读 / 一查词就朗读, and the 欧路词典 index status line ---
    {
        CHECK(readAloudLabel(ReadAloud::Click) == L"点击朗读");
        CHECK(readAloudLabel(ReadAloud::Auto) == L"一查词就朗读");
        CHECK(readAloudHint(ReadAloud::Click).find(L"喇叭") != std::wstring::npos);
        CHECK(readAloudHint(ReadAloud::Auto).find(L"自动朗读") != std::wstring::npos);
        CHECK(readAloudHint(ReadAloud::Auto).find(L"句子") != std::wstring::npos);
        CHECK(readAloudHint(ReadAloud::Click) != readAloudHint(ReadAloud::Auto));

        // No index: the card tells the user how to build one.
        const std::wstring none = eudicStatus(0, 0);
        CHECK(none.find(L"未索引") != std::wstring::npos);
        CHECK(none.find(L"import_eudic_dicts.py") != std::wstring::npos);
        // Both books indexed: both counts are shown.
        const std::wstring both = eudicStatus(26557, 223792);
        CHECK(both.find(L"优词词源 26557 条") != std::wstring::npos);
        CHECK(both.find(L"英汉大词典 223792 条") != std::wstring::npos);
        // Only one book: no dangling separator.
        const std::wstring one = eudicStatus(100, 0);
        CHECK(one.find(L"优词词源 100 条") != std::wstring::npos);
        CHECK(one.find(L"·") == std::wstring::npos);
        const std::wstring other = eudicStatus(0, 50);
        CHECK(other.find(L"英汉大词典 50 条") != std::wstring::npos);
        CHECK(other.find(L"优词") == std::wstring::npos);
    }

    // --- 查词 page: the query it runs on, its mode, and how the answer is laid out ---
    {
        // Pasted blanks and line breaks collapse: the model, classify() and the dictionaries all
        // see one clean line.
        CHECK(searchQuery(L"  trying  ") == L"trying");
        CHECK(searchQuery(L"take\t\tfor\n granted ") == L"take for granted");
        CHECK(searchQuery(L"   ") == L"");
        CHECK(searchQuery(L"") == L"");
        CHECK(searchQuery(L"\r\n\t") == L"");

        // The mode is classify()'s, only named for the chip: 单词 / 短语 / 句子.
        CHECK(searchModeKey(L"trying") == "word");
        CHECK(searchModeKey(L"For granted") == "phrase");
        CHECK(searchModeKey(L"She found his attitude rather trying.") == "sentence");
        CHECK(searchModeLabel(L"trying") == L"单词");
        CHECK(searchModeLabel(L"他今天没来，因为下雨了。") == L"句子");
        CHECK(searchModeLabel(L"新柏拉图主义") == L"单词");
        CHECK(searchModeLabel(L"for granted") == L"短语");
        CHECK(searchModeLabel(L"She found his attitude rather trying.") == L"句子");

        // The 词典 card belongs to a word or a phrase; a sentence has no headword.
        CHECK(searchLooksUpDictionary(L"trying"));
        CHECK(searchLooksUpDictionary(L"for granted"));
        CHECK(!searchLooksUpDictionary(L"She found his attitude rather trying."));
        CHECK(!searchLooksUpDictionary(L"   "));
        CHECK(!searchLooksUpDictionary(L""));
    }

    // --- 查词 page: the answer rows (标签 column + value column, one focus row) ---
    {
        // A mode without labels (短语 / 细读 / 概念) keeps the answer as one paragraph.
        const auto plain = answerRows(L"想当然地认为，把……视为理所当然。", Mode::Phrase);
        CHECK(plain.size() == 1);
        CHECK(plain[0].label.empty());
        CHECK(!plain[0].focus);
        CHECK(plain[0].text == L"想当然地认为，把……视为理所当然。");

        const auto word = answerRows(
            L"词性：adj.\n本句义：令人心烦的，难相处的\n整句：她觉得他的态度相当令人心烦。\n", Mode::Word);
        CHECK(word.size() == 3);
        CHECK(word[0].label == L"词性：" && word[0].text == L"adj." && !word[0].focus);
        CHECK(word[1].label == L"本句义：" && word[1].focus);          // the focus row
        CHECK(word[1].text == L"令人心烦的，难相处的");
        CHECK(word[2].label == L"整句：" && !word[2].focus);

        const auto sentence = answerRows(
            L"译文：她慢慢地转动了门把手。\n主干：She turned the handle\n修饰：- slowly 修饰 turned",
            Mode::Sentence);
        CHECK(sentence.size() == 3);
        CHECK(sentence[0].label == L"译文：" && sentence[0].focus);
        CHECK(sentence[1].label == L"主干：" && !sentence[1].focus);
        CHECK(sentence[2].text == L"- slowly 修饰 turned");

        // A streamed answer that has only just started keeps the rows it already has; the
        // label of a half-written line is shown with an empty value.
        const auto partial = answerRows(L"译文：她慢慢地转动了门把手。\n修饰：", Mode::Sentence);
        CHECK(partial.size() == 2);
        CHECK(partial[1].label == L"修饰：" && partial[1].text.empty());
        // Blank lines separate, they are not content; an answer with no recognised label at all
        // stays one verbatim paragraph.
        CHECK(answerRows(L"\n\n词性：adj.\n\n", Mode::Word).size() == 1);
        CHECK(answerRows(L"", Mode::Word).empty());
        const auto unlabelled = answerRows(L"第一行\n第二行", Mode::Word);
        CHECK(unlabelled.size() == 1 && unlabelled[0].text == L"第一行\n第二行");
        // A colon that is not one of the mode's labels never eats the line.
        const auto colon = answerRows(L"注意：这不是标签", Mode::Word);
        CHECK(colon.size() == 1 && colon[0].label.empty());

        // 中文查外语: 英文 / 释义 / 例句 whatever the query mode says, with 英文 as the focus.
        const auto reversed = answerRows(
            L"英文：Neoplatonism\n释义：新柏拉图主义\n"
            L"例句：Plotinus founded Neoplatonism.（普罗提诺创立了新柏拉图主义。）",
            Mode::Word, true);
        CHECK(reversed.size() == 3);
        CHECK(reversed[0].label == L"英文：" && reversed[0].text == L"Neoplatonism" && reversed[0].focus);
        CHECK(reversed[1].label == L"释义：" && !reversed[1].focus);
        CHECK(reversed[2].label == L"例句：" && !reversed[2].focus);
        // Without the flag the same text is not parsed with these labels.
        const auto notReversed = answerRows(L"英文：Neoplatonism\n释义：x", Mode::Word);
        CHECK(notReversed.size() == 1 && notReversed[0].label.empty());
    }

    // --- 查词 page: the phase line and the timing hint of the 详解 card ---
    {
        CHECK(answerStatusText(Phase::LoadingModel, false, L"") == L"正在加载模型…");
        CHECK(answerStatusText(Phase::Querying, false, L"") == L"查询中…");
        // Once text streams in the stream speaks for itself.
        CHECK(answerStatusText(Phase::Querying, true, L"").empty());
        CHECK(answerStatusText(Phase::Done, true, L"").empty());
        CHECK(answerStatusText(Phase::Cancelled, true, L"") == L"已停止");
        CHECK(answerStatusText(Phase::Truncated, true, L"") == L"已截断（达到长度上限）");
        CHECK(answerStatusText(Phase::Error, false, L"推理服务报错，请重试") == L"推理服务报错，请重试");
        CHECK(answerStatusText(Phase::Error, false, L"") == L"出错了，请重试");
        CHECK(answerStatusText(Phase::NeedsLoad, false, L"").find(L"加载模型") != std::wstring::npos);
        CHECK(answerStatusText(Phase::NeedsLoad, false, L"手动模式：模型未加载") == L"手动模式：模型未加载");

        CHECK(answerMetaText(1234, false) == L"1.23 s");
        CHECK(answerMetaText(-1, false).empty());
        CHECK(answerMetaText(900, true) == L"0.90 s · 缓存命中");
        CHECK(answerMetaText(-1, true) == L"缓存命中");
    }

    // --- 查词 page: the 词典 card's one-line empty state ---
    {
        CHECK(dictionaryEmptyNote(L"", Mode::Word).find(L"输入") != std::wstring::npos);
        const std::wstring miss = dictionaryEmptyNote(L"trying", Mode::Word);
        CHECK(miss.find(L"trying") != std::wstring::npos);
        CHECK(miss.find(L"AI 详解") != std::wstring::npos);
        // A sentence is not a headword: the note says so instead of "not found".
        const std::wstring sentence = dictionaryEmptyNote(L"She found his attitude rather trying.", Mode::Sentence);
        CHECK(sentence.find(L"整句不查词典") != std::wstring::npos);
        CHECK(sentence != miss);
        CHECK(dictionaryEmptyNote(L"for granted", Mode::Phrase) != sentence);
        // 中文查外语: wait for the 英文 row first, then the same miss line names the English word.
        CHECK(reverseDictionaryNote(L"").find(L"英文") != std::wstring::npos);
        const std::wstring reverseMiss = reverseDictionaryNote(L"Neoplatonism");
        CHECK(reverseMiss.find(L"Neoplatonism") != std::wstring::npos);
        CHECK(reverseMiss.find(L"离线词典里没有") != std::wstring::npos);
    }

    // --- 查词 page: 网页搜索 / 百科 URLs. Stage 4 moved the URL builder into app/weblink.h
    // (its engines, percent encoding and the custom template are covered by settings_tests);
    // what stays here are the 网页搜索 card's own texts. ---
    {
        CHECK(webGroupLabel(web::Group::Search) == std::wstring(L"搜索"));
        CHECK(webGroupLabel(web::Group::Dictionary) == std::wstring(L"词典"));
        CHECK(webGroupLabel(web::Group::Encyclopedia) == std::wstring(L"百科"));
        // The card's summary names both engines of the moment.
        CHECK(webEngineSummary(L"bing", L"wiki_zh") == L"网页搜索用「必应」，百科用「维基中文」");
        CHECK(webEngineSummary(L"youdao", L"baike") == L"网页搜索用「有道」，百科用「百度百科」");
        CHECK(webEngineSummary(L"custom", L"wiki_en") == L"网页搜索用「自定义」，百科用「维基英文」");
        CHECK(webEngineSummary(L"nope", L"nope") == L"网页搜索用「nope」，百科用「nope」");
    }

    // --- 启动与常规 card + 概览 shortcuts: labels and the state-dependent hints ---
    {
        CHECK(startupLabel(StartupSwitch::Autostart) == std::wstring(L"开机自动启动"));
        CHECK(startupLabel(StartupSwitch::SilentStart) == std::wstring(L"静默启动"));
        CHECK(startupLabel(StartupSwitch::PreloadModel) == std::wstring(L"启动时加载模型"));
        CHECK(startupLabel(StartupSwitch::CloseToTray) == std::wstring(L"关闭主窗口最小化到托盘"));
        // Every switch says what it does right now, and on / off never read the same.
        const StartupSwitch all[4] = {StartupSwitch::Autostart, StartupSwitch::SilentStart,
                                      StartupSwitch::PreloadModel, StartupSwitch::CloseToTray};
        for (StartupSwitch which : all) {
            const std::wstring on = startupHint(which, true);
            const std::wstring off = startupHint(which, false);
            CHECK(!on.empty() && !off.empty());
            CHECK(on != off);
            CHECK(on.find(L'✕') == std::wstring::npos || which == StartupSwitch::CloseToTray);
        }
        CHECK(startupHint(StartupSwitch::SilentStart, true).find(L"托盘") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::SilentStart, false).find(L"主界面") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::PreloadModel, false).find(L"第一次查词") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::CloseToTray, false).find(L"退出") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::CloseToTray, true).find(L"托盘") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::Autostart, true).find(L"自动运行") != std::wstring::npos);
        CHECK(startupHint(StartupSwitch::Autostart, false).find(L"不会自动") != std::wstring::npos);
    }

    std::cout << checks << " home checks passed\n";
    return 0;
}
