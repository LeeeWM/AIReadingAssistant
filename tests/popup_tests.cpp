#include "check.h"
#include "app/ime.h"
#include "app/config.h"
#include "app/popup.h"
#include "dictionary/richtext.h"
#include <algorithm>
#include <string>
#include <vector>

using namespace reader;
using namespace reader::app;

// Popup::Cmd is private to the window; the layout probe reports the same numbers.
namespace cmd {
constexpr int kWord = 1, kPhrase = 2, kSentence = 3, kNuance = 4, kConcept = 5;
constexpr int kContext = 6, kCopy = 7, kStop = 8, kRetry = 9, kSave = 10, kLearning = 11;
constexpr int kPin = 12, kClose = 13, kManual = 14, kRun = 15;
constexpr int kLoad = 17, kMore = 18;
constexpr int kSpeakUk = 20, kSpeakUs = 21;
// 迷你查词: title row tools, the 原句 toggle, 最近查词 rows.
constexpr int kMiniSettings = 22, kMiniPaste = 23, kContextToggle = 24, kRecent0 = 25;
constexpr int kMiniSave = 30, kMiniPin = 31, kMiniClose = 32;
// 阶段 4: the two browser entries of the "…" menu.
constexpr int kWebSearch = 33, kWiki = 34, kRegion = 38;
} // namespace cmd

namespace {
// Records what the popup asked it to read instead of touching a sound card: 朗读 is asserted
// on the calls, never on audio.
class FakeSpeech : public speech::Backend {
public:
    bool speak(const std::wstring& text, const std::wstring& voice, speech::Accent accent) override {
        spoken.push_back(text);
        voiceAsked = voice;
        accents.push_back(accent);
        reading = true;
        return true;
    }
    void stop() override {
        ++stops;
        reading = false;
    }
    bool speaking() const override { return reading; }

    std::vector<std::wstring> spoken;
    std::vector<speech::Accent> accents;
    std::wstring voiceAsked;
    int stops{};
    bool reading{};
};

bool same(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
// Footer slots in layout order: pin, "…", copy, primary.
std::vector<Popup::ProbeHit> footerOf(const Popup::ProbeLayout& l) {
    std::vector<Popup::ProbeHit> out;
    for (const auto& hit : l.hits)
        if (hit.rect.top >= l.footer.top && hit.rect.bottom <= l.footer.bottom) out.push_back(hit);
    return out;
}
const Popup::ProbeHit* find(const Popup::ProbeLayout& l, int command) {
    for (const auto& hit : l.hits)
        if (hit.cmd == command) return &hit;
    return nullptr;
}
const Popup::ProbeHit* findLabel(const Popup::ProbeLayout& l, const std::wstring& label) {
    for (const auto& hit : l.hits)
        if (hit.label == label) return &hit;
    return nullptr;
}
// 最近查词 rows are hits CmdRecent0..CmdRecent0+4 (the next ids belong to other tools).
int countRecents(const Popup::ProbeLayout& l) {
    int n = 0;
    for (const auto& hit : l.hits)
        if (hit.cmd >= cmd::kRecent0 && hit.cmd < cmd::kRecent0 + 5) ++n;
    return n;
}
} // namespace

int main() {
    CHECK(!imeComposing(nullptr));
    const RECT work{0, 0, 1000, 800};
    CHECK(Popup::avoidAnchorX({120,300,200,320}, work, 120, 360, 8, 12) == 212);
    CHECK(Popup::avoidAnchorX({850,300,900,320}, work, 632, 360, 8, 12) == 478);
    CHECK(Popup::avoidAnchorX({20,300,980,320}, work, 20, 360, 8, 12) == 20);
    // The 词典 area must never depend on the books the machine running the tests happens to
    // have: point the reader at the synthetic fixture (tests/fixtures/eudic-sample.db).
    _wputenv_s(L"READING_ASSISTANT_EUDIC_DB", L"tests/fixtures/eudic-sample.db");
    Popup popup(GetModuleHandleW(nullptr), nullptr);
    popup.enableTestHook();
    auto speechFake = std::make_shared<FakeSpeech>();
    popup.setSpeechBackend(speechFake);

    // ---- mode chips were renamed: 单词 短语 句子 │ 细读 概念 ----
    popup.testInject(1);
    auto base = popup.testLayout();
    CHECK(base.width == 420);                       // logical px at 96 dpi
    const std::wstring chips[5] = {L"单词", L"短语", L"句子", L"细读", L"概念"};
    for (int i = 0; i < 5; ++i) {
        const Popup::ProbeHit* chip = find(base, cmd::kWord + i);
        CHECK(chip != nullptr);
        CHECK(chip->label == chips[i]);
        CHECK(chip->rect.bottom - chip->rect.top >= 32);
    }
    CHECK(findLabel(base, L"文学细读") == nullptr);
    CHECK(findLabel(base, L"学术概念") == nullptr);
    // The reading modes carry the one-line explanation shown on hover.
    CHECK(find(base, cmd::kNuance) != nullptr && find(base, cmd::kConcept) != nullptr);

    // ---- footer: four fixed slots, one row, at least 32px tall ----
    auto footerBase = footerOf(base);
    CHECK(footerBase.size() == 4);
    CHECK(footerBase[0].cmd == cmd::kPin && footerBase[0].label == L"固定");
    CHECK(footerBase[1].cmd == cmd::kMore && footerBase[1].label == L"⋯");
    CHECK(footerBase[2].cmd == cmd::kCopy && footerBase[2].label == L"复制");
    CHECK(footerBase[3].cmd == cmd::kSave && footerBase[3].label == L"收藏");
    for (const auto& hit : footerBase) {
        CHECK(hit.rect.bottom - hit.rect.top >= 32);
        CHECK(hit.rect.top == footerBase[0].rect.top);
        CHECK(hit.rect.bottom == footerBase[0].rect.bottom);
    }
    // pin + "…" on the left, copy + primary on the right, nothing overlapping
    CHECK(footerBase[0].rect.left == base.footer.left);
    CHECK(footerBase[1].rect.left > footerBase[0].rect.right);
    CHECK(footerBase[2].rect.left > footerBase[1].rect.right);
    CHECK(footerBase[3].rect.left > footerBase[2].rect.right);
    CHECK(footerBase[3].rect.right == base.footer.right);

    // ---- every phase keeps the footer at the same coordinates ----
    // 1 word, 2 sentence, 3 generating, 4 error, 5 saved, 6 model not loaded,
    // 7 truncated, 8 context preview + cache hit, 9 pinned + phrase.
    const std::wstring primaryLabel[10] = {{}, L"收藏", L"收藏", L"停止", L"重试", L"已收藏 ✓",
                                           L"加载模型", L"重试", L"收藏", L"收藏"};
    for (int scenario = 1; scenario <= 9; ++scenario) {
        popup.testInject(scenario);
        auto l = popup.testLayout();
        const auto footer = footerOf(l);
        CHECK(footer.size() == 4);
        CHECK(l.width == base.width);
        CHECK(l.height == base.height);              // no state changes the window height
        CHECK(same(l.footer, base.footer));
        CHECK(l.footer.top == base.footer.top);
        CHECK(l.footer.bottom == base.footer.bottom);
        for (size_t i = 0; i < 4; ++i) {
            CHECK(same(footer[i].rect, footerBase[i].rect));
            CHECK(footer[i].rect.bottom - footer[i].rect.top >= 32);
        }
        CHECK(footer[3].label == primaryLabel[scenario]);
        // Both right-hand slots keep their width whatever the label: no reflow, no wrap.
        CHECK(footer[3].rect.right == footerBase[3].rect.right);
        CHECK(footer[3].rect.left == footerBase[3].rect.left);
        CHECK(footer[2].rect.left == footerBase[2].rect.left);
    }

    // ---- 「已收藏 ✓」 is the saved state of the same primary button ----
    popup.testInject(5);
    auto saved = popup.testLayout();
    CHECK(find(saved, cmd::kSave) != nullptr);
    CHECK(find(saved, cmd::kSave)->label == L"已收藏 ✓");
    CHECK(same(find(saved, cmd::kSave)->rect, footerBase[3].rect));

    // ---- 固定 highlights to 已固定 without moving anything ----
    popup.testInject(9);
    auto pinned = popup.testLayout();
    CHECK(find(pinned, cmd::kPin)->label == L"已固定");
    CHECK(same(find(pinned, cmd::kPin)->rect, footerBase[0].rect));
    CHECK(find(pinned, cmd::kCopy) != nullptr);

    // ---- generating: primary slot shows 停止 and 复制 is greyed ----
    popup.testInject(3);
    auto generating = popup.testLayout();
    CHECK(find(generating, cmd::kStop)->label == L"停止");
    CHECK(find(generating, cmd::kCopy) != nullptr);
    CHECK(!find(generating, cmd::kCopy)->enabled);
    CHECK(find(generating, cmd::kStop)->enabled);

    // ---- error: primary slot shows 重试; model not loaded shows 加载模型 ----
    popup.testInject(4);
    auto failed = popup.testLayout();
    CHECK(find(failed, cmd::kRetry)->label == L"重试");
    CHECK(find(failed, cmd::kSave) == nullptr);
    popup.testInject(6);
    auto needsLoad = popup.testLayout();
    CHECK(find(needsLoad, cmd::kLoad)->label == L"加载模型");
    CHECK(same(find(needsLoad, cmd::kLoad)->rect, footerBase[3].rect));

    // ---- "…" menu holds 查看原句 / 迷你查词 / 打开生词本, 32px tall, no resize ----
    popup.testInject(1);
    popup.testOpenMenu(true);
    auto opened = popup.testLayout();
    popup.testOpenMenu(false);
    CHECK(opened.height == base.height);
    CHECK(same(opened.footer, base.footer));
    const wchar_t* items[3] = {L"查看原句", L"迷你查词", L"打开生词本"};
    const int itemCmds[3] = {cmd::kContext, cmd::kManual, cmd::kLearning};
    for (int i = 0; i < 3; ++i) {
        const Popup::ProbeHit* item = findLabel(opened, items[i]);
        CHECK(item != nullptr);
        CHECK(item->cmd == itemCmds[i]);
        CHECK(item->rect.bottom - item->rect.top >= 32);
        CHECK(item->rect.top >= 0 && item->rect.bottom <= opened.height);
        CHECK(item->enabled);
    }
    // The menu floats above the footer and never covers it.
    CHECK(findLabel(opened, L"查看原句")->rect.bottom <= opened.divider.top);
    for (const auto& hit : footerOf(opened)) {
        for (int i = 0; i < 3; ++i) {
            const RECT& a = hit.rect;
            const RECT& b = findLabel(opened, items[i])->rect;
            const bool overlap = a.left < b.right && b.left < a.right &&
                                 a.top < b.bottom && b.top < a.bottom;
            CHECK(!overlap);
        }
    }
    // 查看原句 is only offered when there is context beyond the selection.
    popup.testInject(2);                     // whole-sentence selection: no extra context
    popup.testOpenMenu(true);
    auto sentenceMenu = popup.testLayout();
    popup.testOpenMenu(false);
    CHECK(!findLabel(sentenceMenu, L"查看原句")->enabled);
    CHECK(findLabel(sentenceMenu, L"迷你查词")->enabled);

    // ---- 阶段 4: the "…" menu also offers 网页搜索 / 百科 (one per browser entry point) ----
    {
        popup.testInject(1);                   // a word answer: both entries have something to open
        popup.testOpenMenu(true);
        auto webMenu = popup.testLayout();
        popup.testOpenMenu(false);
        CHECK(webMenu.height == base.height);
        CHECK(same(webMenu.footer, base.footer));
        const wchar_t* names[2] = {L"网页搜索", L"百科"};
        const int cmds[2] = {cmd::kWebSearch, cmd::kWiki};
        for (int i = 0; i < 2; ++i) {
            const Popup::ProbeHit* item = findLabel(webMenu, names[i]);
            CHECK(item != nullptr);
            CHECK(item->cmd == cmds[i]);
            CHECK(item->enabled);
            CHECK(item->rect.bottom - item->rect.top >= 32);
            CHECK(item->rect.top >= 0 && item->rect.bottom <= webMenu.height);
            CHECK(item->rect.bottom <= webMenu.divider.top);
            // The panel stays one straight column: every entry shares the same left edge, and
            // the five entries never overlap each other.
            CHECK(item->rect.left == findLabel(webMenu, L"查看原句")->rect.left);
        }
        // 网页搜索 sits right under 迷你查词, 百科 right under it: the two browser entries stay
        // together and above 打开生词本.
        CHECK(findLabel(webMenu, L"网页搜索")->rect.top ==
              findLabel(webMenu, L"迷你查词")->rect.bottom);
        CHECK(findLabel(webMenu, L"百科")->rect.top == findLabel(webMenu, L"网页搜索")->rect.bottom);
        CHECK(findLabel(webMenu, L"百科")->rect.bottom <= findLabel(webMenu, L"打开生词本")->rect.top);
        // The footer is still fully clickable with the menu open (no menu entry covers it).
        for (const auto& hit : footerOf(webMenu)) {
            for (int i = 0; i < 2; ++i) {
                const RECT& a = hit.rect;
                const RECT& b = findLabel(webMenu, names[i])->rect;
                CHECK(!(a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom));
            }
        }
        // 迷你查词 input state has no "…" menu at all (the menu lives in the result footer),
        // so the two entries are reachable once a mini answer is on screen.
        popup.testOpenManual(L"", L"", L"");
        popup.testOpenMenu(true);
        auto emptyMenu = popup.testLayout();
        popup.testOpenMenu(false);
        CHECK(emptyMenu.mini);
        CHECK(findLabel(emptyMenu, L"网页搜索") == nullptr);
        CHECK(findLabel(emptyMenu, L"百科") == nullptr);
        // A 迷你查词 answer carries the word the entries search for.
        popup.testInject(1);
        popup.testOpenMenu(true);
        auto miniWeb = popup.testLayout();
        popup.testOpenMenu(false);
        CHECK(findLabel(miniWeb, L"网页搜索")->enabled);
        CHECK(findLabel(miniWeb, L"百科")->enabled);

        // Clicking an entry hands (encyclopedia, word) to the host — the popup itself never
        // builds a URL and never goes online.
        std::wstring openedQuery;
        bool openedEncyclopedia = true;
        int openedCount = 0;
        popup.setWebOpener([&](bool encyclopedia, const std::wstring& query) {
            openedEncyclopedia = encyclopedia;
            openedQuery = query;
            ++openedCount;
        });
        popup.testInject(1);                       // word answer: 单词 "trying"
        popup.testOpenMenu(true);
        popup.testCommand(cmd::kWebSearch);
        CHECK(openedCount == 1);
        CHECK(!openedEncyclopedia);                // 网页搜索 uses the 搜索 / 词典 engine
        CHECK(openedQuery == L"trying");
        popup.testInject(1);
        popup.testCommand(cmd::kWiki);
        CHECK(openedCount == 2);
        CHECK(openedEncyclopedia);                 // 百科 uses the 百科 engine
        CHECK(openedQuery == L"trying");
        // Nothing typed in the 迷你查词 input and no answer yet: the click does nothing at all.
        popup.testOpenManual(L"", L"", L"");
        popup.testCommand(cmd::kWebSearch);
        popup.testCommand(cmd::kWiki);
        CHECK(openedCount == 2);
        popup.setWebOpener({});
    }

    // ---- context preview opens inside the fixed viewport: still no resize ----
    popup.testInject(8);
    auto context = popup.testLayout();
    CHECK(context.height == base.height);
    CHECK(same(context.footer, base.footer));
    CHECK(context.divider.top == base.divider.top);

    // ---- word answer: 标签：内容 rows, 本句义 in body colour one size up ----
    {
        popup.testInject(1);                       // word mode snapshot
        popup.testSetAnswer(L"词性：adj.\n本句义：令人心烦的，难相处的\n"
                            L"用法：take ... for granted（把……当作理所当然）\n整句：他觉得她的沉默理所当然。");
        auto word = popup.testLayout();
        CHECK(word.rows.size() == 4);
        const std::wstring labels[4] = {L"词性：", L"本句义：", L"用法：", L"整句："};
        const std::wstring values[4] = {L"adj.", L"令人心烦的，难相处的",
                                        L"take ... for granted（把……当作理所当然）",
                                        L"他觉得她的沉默理所当然。"};
        for (size_t i = 0; i < word.rows.size() && i < 4; ++i) {
            CHECK(word.rows[i].label == labels[i]);
            CHECK(word.rows[i].text == values[i]);
            CHECK(word.rows[i].style == (i == 1 ? 2 : 1));   // 2 = focus row, 1 = grey row
        }
        // 6px between rows, one shared value column right of the label column.
        for (size_t i = 1; i < word.rows.size(); ++i)
            CHECK(word.rows[i].top - word.rows[i - 1].bottom == 6);
        for (const auto& row : word.rows) {
            CHECK(row.textLeft == word.rows[0].textLeft);
            CHECK(row.textLeft > 0);
            CHECK(row.labelRight <= row.textLeft);
            CHECK(row.labelRight > 0);
        }
        // No state change moves the footer while the answer grows.
        CHECK(word.height == base.height && same(word.footer, base.footer));

        popup.testSetAnswer(L"词性：adj.\n本句义：坚持不懈的\n用法：\n整句：她坚持不懈。");
        CHECK(popup.testLayout().rows.size() == 3);
        // Same text in the focus row and in a grey row: the focus row is one size up.
        popup.testSetAnswer(L"本句义：同样的文字\n整句：同样的文字");
        auto sized = popup.testLayout();
        CHECK(sized.rows.size() == 2);
        CHECK(sized.rows[0].text == sized.rows[1].text);
        CHECK(sized.rows[0].style == 2 && sized.rows[1].style == 1);
        CHECK(sized.rows[0].bottom - sized.rows[0].top > sized.rows[1].bottom - sized.rows[1].top);
    }

    // ---- sentence answer: 译文 is the focus row, 修饰 lists one bullet per line ----
    {
        popup.testInject(2);                       // sentence mode snapshot
        popup.testSetAnswer(L"译文：她觉得他的态度相当令人烦恼。\n"
                            L"主干：She found his attitude trying\n"
                            L"修饰：\n- rather 修饰 trying\n"
                            L"难点：trying 是宾语补足语，不是修饰语");
        auto sentence = popup.testLayout();
        CHECK(sentence.rows.size() == 5);
        CHECK(sentence.rows[0].label == L"译文：" && sentence.rows[0].style == 2);
        CHECK(sentence.rows[1].label == L"主干：" && sentence.rows[1].style == 1);
        CHECK(sentence.rows[2].label == L"修饰：" && sentence.rows[2].text.empty());
        CHECK(sentence.rows[3].label.empty() && sentence.rows[3].style == 1);
        CHECK(sentence.rows[3].text == L"- rather 修饰 trying");
        CHECK(sentence.rows[4].label == L"难点：" && sentence.rows[4].style == 1);
        // The bullet under 修饰 keeps the value column and stays grey.
        CHECK(sentence.rows[3].textLeft == sentence.rows[0].textLeft);
        CHECK(sentence.height == base.height && same(sentence.footer, base.footer));
    }

    // ---- the answers of the three review sentences (Qwen3.5-4B, verbatim) ----
    {
        popup.testInject(1);                       // word mode
        popup.testSetAnswer(L"词性：adj.\n本句义：被当作理所当然的\n"
                            L"用法：take ... for granted：把……当作理所当然\n"
                            L"整句：他把她的沉默当作理所当然。\n");
        auto granted = popup.testLayout();
        CHECK(granted.rows.size() == 4);           // trailing newline adds no row
        CHECK(granted.rows[1].label == L"本句义：" && granted.rows[1].style == 2);
        CHECK(granted.rows[1].text == L"被当作理所当然的");
        CHECK(granted.rows[2].text == L"take ... for granted：把……当作理所当然");
        CHECK(granted.rows[3].text == L"他把她的沉默当作理所当然。");

        popup.testInject(2);                       // sentence mode
        popup.testSetAnswer(L"译文：她觉得他的态度相当令人烦恼。\n"
                            L"主干：She found his attitude trying\n修饰：\n"
                            L"难点：trying 是宾语补足语，而非形容词作定语修饰 attitude。\n");
        auto whole = popup.testLayout();
        CHECK(whole.rows.size() == 4);
        CHECK(whole.rows[0].style == 2 && whole.rows[0].text == L"她觉得他的态度相当令人烦恼。");
        CHECK(whole.rows[1].text == L"She found his attitude trying");
        CHECK(whole.rows[2].label == L"修饰：" && whole.rows[2].text.empty());   // value omitted
        CHECK(whole.rows[3].label == L"难点：" && whole.rows[3].style == 1);

        popup.testInject(1);                       // repeated word, noun sense
        popup.testSetAnswer(L"词性：n.\n本句义：鸭子\n用法：无\n整句：我看见她低头，这时一只鸭子飞了过去。\n");
        auto duck = popup.testLayout();
        CHECK(duck.rows.size() == 4 && duck.rows[1].text == L"鸭子" && duck.rows[2].text == L"无");
    }

    // ---- an answer without the fixed labels is shown whole, nothing dropped ----
    {
        popup.testInject(1);
        const std::wstring prose =
            L"这里的 trying 不是“尝试”，而是形容人的态度让人受不了。\n比 annoying 更书面、更含蓄。";
        popup.testSetAnswer(prose);
        auto plain = popup.testLayout();
        CHECK(plain.rows.size() == 1);
        CHECK(plain.rows[0].style == 0);
        CHECK(plain.rows[0].text == prose);       // verbatim, both lines kept
        CHECK(plain.rows[0].label.empty() && plain.rows[0].textLeft == 0);
        // A label the mode does not use is not a label either.
        popup.testSetAnswer(L"译文：她慢慢地转动了门把手。\n主干：She turned the handle");
        auto mismatched = popup.testLayout();
        CHECK(mismatched.rows.size() == 1 && mismatched.rows[0].style == 0);
        CHECK(mismatched.rows[0].text.find(L"主干：") != std::wstring::npos);
    }

    // ---- other modes keep the plain paragraph even when the text looks labelled ----
    {
        popup.testInject(1);
        popup.testSetMode(Mode::Phrase);
        popup.testSetAnswer(L"译文：想当然地认为\n主干：He took her silence for granted");
        auto phrase = popup.testLayout();
        CHECK(phrase.rows.size() == 1 && phrase.rows[0].style == 0);
        CHECK(phrase.rows[0].text == L"译文：想当然地认为\n主干：He took her silence for granted");
        popup.testSetMode(Mode::Word);
    }

    // ---- a half-streamed answer renders row by row instead of jumping ----
    {
        popup.testInject(1);
        popup.testSetAnswer(L"词性");
        auto first = popup.testLayout();
        CHECK(first.rows.size() == 1 && first.rows[0].style == 0 && first.rows[0].text == L"词性");
        popup.testSetAnswer(L"词性：v.");
        auto label = popup.testLayout();
        CHECK(label.rows.size() == 1 && label.rows[0].label == L"词性：" && label.rows[0].text == L"v.");
        popup.testSetAnswer(L"词性：v.\n本句");
        auto partial = popup.testLayout();
        CHECK(partial.rows.size() == 2);
        CHECK(partial.rows[1].label.empty() && partial.rows[1].text == L"本句");
        popup.testSetAnswer(L"词性：v.\n本句义：低下头");
        auto ready = popup.testLayout();
        CHECK(ready.rows.size() == 2 && ready.rows[1].label == L"本句义：" && ready.rows[1].style == 2);
        // Every row keeps the same value column while the text streams in.
        CHECK(ready.rows[0].textLeft == label.rows[0].textLeft);
        CHECK(ready.height == base.height && same(ready.footer, base.footer));
        // An empty answer has no rows at all and does not crash.
        popup.testSetAnswer(L"");
        CHECK(popup.testLayout().rows.empty());
    }

    // The probe is inert until the test hook is enabled.
    Popup quiet(GetModuleHandleW(nullptr), nullptr);
    quiet.testInject(1);
    CHECK(quiet.testLayout().hits.empty());

    // ---- 迷你查词 input state replaces the old 手动查询 form ----
    {
        popup.testOpenManual(L"trying", L"", L"");
        auto mini = popup.testLayout();
        CHECK(mini.mini);                            // the window really is the mini form
        CHECK(mini.width == 470 && mini.height >= 132 && mini.height < 170);
        CHECK(mini.hint.empty());                    // nothing repeated under the input row
        // The head: 迷你查词 title row with the five tool buttons plus the 原句 toggle.
        CHECK(mini.miniRow.bottom > mini.miniRow.top);
        const Popup::ProbeHit* tools[5] = {find(mini, cmd::kMiniSettings),
                                           find(mini, cmd::kMiniPaste),
                                           find(mini, cmd::kMiniSave),
                                           find(mini, cmd::kMiniPin),
                                           find(mini, cmd::kMiniClose)};
        for (int i = 0; i < 5; ++i) {
            CHECK(tools[i] != nullptr);
            CHECK(tools[i]->rect.top >= mini.miniRow.top);
            CHECK(tools[i]->rect.bottom <= mini.miniRow.bottom);
            CHECK(tools[i]->rect.right <= mini.width - 14);
            CHECK(tools[i]->rect.bottom - tools[i]->rect.top >= 28);
            if (i) CHECK(tools[i]->rect.left >= tools[i - 1]->rect.right);   // left to right
        }
        // The star is greyed until there is an answer to save; the rest is always live.
        CHECK(!tools[2]->enabled);
        CHECK(tools[0]->enabled && tools[1]->enabled && tools[3]->enabled && tools[4]->enabled);
        CHECK(find(mini, cmd::kContextToggle) != nullptr);
        const auto* region = find(mini, cmd::kRegion);
        CHECK(region && region->enabled && region->label == L"框选识别");
        CHECK(region->rect.left > find(mini, cmd::kContextToggle)->rect.right);
        CHECK(region->rect.right == mini.width - 14);
        const RECT work{-1200, -50, 0, 750};
        CHECK(same(RegionPicker::bounds({-50,200}, {-450,80}, work), {-450,80,-50,200}));
        CHECK(same(RegionPicker::bounds({-1240,30}, {45,790}, work), {-1200,30,0,750}));
        CHECK(same(RegionPicker::bounds({-42,120}, {-42,120}, work), {-42,120,-42,120}));
        // The input row: the single-line field plus the magnifier that submits it.
        const Popup::ProbeHit* search = find(mini, cmd::kRun);
        CHECK(search != nullptr);
        CHECK(search->enabled && search->primary);
        CHECK(search->rect.bottom - search->rect.top >= 32);
        CHECK(search->rect.left >= mini.editTarget.right);
        CHECK(search->rect.right == mini.width - 14);
        CHECK(mini.editTarget.top >= mini.miniRow.bottom);
        CHECK(mini.miniSearch.bottom == mini.editTarget.bottom);
        // 原句 / 上下文 is collapsed: no second field until the toggle (or a sentence) opens it.
        CHECK(mini.editContext.right == mini.editContext.left);
        // Keyboard help fits beside the context toggle, without a spare row.
        CHECK(mini.prompt.empty());
        popup.testOpenManual(L"", L"", L"");
        auto blank = popup.testLayout();
        CHECK(blank.prompt == mini.prompt);
        CHECK(same(blank.editTarget, mini.editTarget));
        CHECK(same(blank.miniPrompt, mini.miniPrompt));

        // A real notice (capture issue / validation error) has its own line under the head and
        // pushes what follows down without moving the input row up.
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.",
                             L"原句里有多处匹配，请在原句中划选目标");
        auto noticed = popup.testLayout();
        CHECK(noticed.hint == L"原句里有多处匹配，请在原句中划选目标");
        CHECK(same(noticed.editTarget, mini.editTarget));
        CHECK(same(noticed.miniRow, mini.miniRow));
        CHECK(same(find(noticed, cmd::kRun)->rect, search->rect));
        CHECK(noticed.height > mini.height && noticed.height < kMiniHeightDefault);
        // A context that came with the lookup opens the box on its own.
        CHECK(noticed.editContext.bottom > noticed.editContext.top);
        CHECK(noticed.editContext.top >= noticed.editTarget.bottom);
    }

    // ---- 迷你查词: 空输入态 + 最近查词, submit keeps the input row and the result area ----
    {
        popup.testInject(13);                        // empty input state, five recent lookups
        auto empty = popup.testLayout();
        CHECK(empty.mini);
        CHECK(empty.width == 470 && empty.height < kMiniHeightMin);
        CHECK(IsRectEmpty(&empty.editContext));
        CHECK(empty.prompt == L"最近查词");
        CHECK(empty.miniPrompt.bottom > empty.miniRow.bottom);
        CHECK(empty.rows.empty());                   // no answer, no answer rows
        CHECK(!find(empty, cmd::kWord));             // …and no mode chips either
        CHECK(find(empty, cmd::kSave) == nullptr);
        // The head (title row + input row) is on top of the empty state, unchanged.
        CHECK(find(empty, cmd::kRun) != nullptr);
        CHECK(find(empty, cmd::kMiniSave) != nullptr);
        CHECK(!find(empty, cmd::kMiniSave)->enabled);
        const wchar_t* recents[5] = {L"trying", L"posthumous", L"for granted", L"contribution",
                                     L"granted"};
        for (int i = 0; i < 5; ++i) {
            const Popup::ProbeHit* row = find(empty, cmd::kRecent0 + i);
            CHECK(row != nullptr);
            CHECK(row->label == recents[i]);         // newest first
            CHECK(row->rect.top >= empty.miniPrompt.bottom);
            CHECK(row->rect.bottom - row->rect.top >= 28);
            if (i) CHECK(row->rect.top >= find(empty, cmd::kRecent0 + i - 1)->rect.bottom);
        }
        CHECK(countRecents(empty) == 5);
        CHECK(empty.height > find(empty, cmd::kRecent0 + 4)->rect.bottom);

        // 最近查词 keeps five: the sixth push drops the oldest, a repeat moves to the front.
        popup.testRememberLookup(L"duck");
        popup.testRememberLookup(L"trying");
        auto afterPush = popup.testLayout();
        CHECK(find(afterPush, cmd::kRecent0)->label == L"trying");      // the repeat came first
        CHECK(find(afterPush, cmd::kRecent0 + 1)->label == L"duck");    // the new word second
        CHECK(find(afterPush, cmd::kRecent0 + 4)->label == L"contribution");
        CHECK(countRecents(afterPush) == 5);

        // A result in the mini window: the input row stays on top and the very same result
        // area (chips, pronunciation row, footer) lives below it.
        popup.testInject(13);
        popup.testSetMode(Mode::Word);
        popup.testSetAnswer(L"词性：adj.\n本句义：令人心烦的");
        auto result = popup.testLayout();
        CHECK(result.mini && result.height == kMiniHeightDefault);
        CHECK(result.height > empty.height);
        CHECK(same(result.miniRow, empty.miniRow));
        CHECK(same(result.editTarget, empty.editTarget));
        CHECK(same(find(result, cmd::kRun)->rect, find(empty, cmd::kRun)->rect));
        CHECK(result.titleRow.top > result.editTarget.bottom);   // word title below the input
        for (int i = 0; i < 5; ++i) CHECK(find(result, cmd::kWord + i) != nullptr);
        auto miniFooter = footerOf(result);
        CHECK(miniFooter.size() == 4);
        CHECK(miniFooter[0].cmd == cmd::kPin && miniFooter[3].cmd == cmd::kSave);
        CHECK(miniFooter[3].rect.right == result.footer.right);
        // …and no second ✕ inside the word title row: the mini head already carries one.
        int closes = 0;
        for (const auto& hit : result.hits)
            if (hit.cmd == cmd::kClose) ++closes;
        CHECK(closes == 0);
        const Popup::ProbeHit* star = find(result, cmd::kMiniSave);
        CHECK(star != nullptr);
        CHECK(star->rect.bottom <= result.miniRow.bottom);       // still the head's star
    }

    // ---- manual field palette: dark fields on the dark popup, a light pair for the light one ----
    {
        const Popup::ManualPalette dark = Popup::manualPalette(true);
        CHECK(dark.fill == RGB(0x0F, 0x16, 0x14));
        CHECK(dark.ink == RGB(0xE6, 0xEF, 0xEC));
        CHECK(dark.border == RGB(0x2C, 0x3A, 0x37));
        CHECK(dark.focus == RGB(0x7F, 0xD9, 0xBD));
        CHECK(dark.fill != RGB(0xFF, 0xFF, 0xFF));   // never the white system field
        const Popup::ManualPalette light = Popup::manualPalette(false);
        CHECK(light.fill == RGB(0xFF, 0xFF, 0xFF));
        CHECK(light.ink == RGB(0x14, 0x20, 0x1D));
        CHECK(light.border == RGB(0xCF, 0xDC, 0xD8));
        CHECK(light.focus == RGB(0x2F, 0x8F, 0x78));
        // The two themes really are separate palettes in both directions.
        CHECK(light.fill != dark.fill && light.ink != dark.ink);
        CHECK(light.border != dark.border && light.focus != dark.focus);
    }

    // ---- Ctrl+Enter submits from either field; plain Enter only from the one-line field ----
    {
        CHECK(Popup::manualSubmitKey(VK_RETURN, true, true));
        CHECK(Popup::manualSubmitKey(VK_RETURN, true, false));     // Ctrl+Enter in 原句
        CHECK(Popup::manualSubmitKey(VK_RETURN, false, true));     // plain Enter in 所选文字
        CHECK(!Popup::manualSubmitKey(VK_RETURN, false, false));   // newline in 原句 stays one
        CHECK(!Popup::manualSubmitKey('A', true, true));
        CHECK(!Popup::manualSubmitKey(VK_ESCAPE, true, true));
        // 迷你查词: the same keys, except that an input method composing a word owns Enter
        // (VK_PROCESSKEY never submits either, whatever the modifiers are).
        CHECK(Popup::miniSubmitKey(VK_RETURN, false, true, false));
        CHECK(Popup::miniSubmitKey(VK_RETURN, true, true, false));
        CHECK(Popup::miniSubmitKey(VK_RETURN, true, false, false));
        CHECK(!Popup::miniSubmitKey(VK_RETURN, false, false, false));   // newline in 原句
        CHECK(!Popup::miniSubmitKey(VK_RETURN, false, true, true));     // 组词中 → IME
        CHECK(!Popup::miniSubmitKey(VK_RETURN, true, true, true));      // Ctrl+Enter 也一样
        CHECK(!Popup::miniSubmitKey(VK_PROCESSKEY, false, true, false));
        CHECK(!Popup::miniSubmitKey(VK_PROCESSKEY, true, true, true));
        CHECK(!Popup::miniSubmitKey(VK_ESCAPE, false, true, false));
    }

    // ---- resizing: only the body viewport follows the window, the chrome stays put ----
    {
        popup.testResize(0, 0);                    // start from the default 420x336 (96 dpi)
        popup.testInject(1);                       // word result
        auto def = popup.testLayout();
        CHECK(def.width == 420 && def.height == 336);
        CHECK(def.body.bottom - def.body.top == 124);

        // Dragged wider (720x336): the rows keep their heights, the body gets wider, the
        // footer stays on the bottom edge with the right-hand pair against the right padding.
        auto wide = popup.testLayout(720, 336);
        CHECK(wide.width == 720 && wide.height == 336);
        CHECK(wide.titleRow.left == def.titleRow.left && wide.titleRow.top == def.titleRow.top);
        CHECK(wide.titleRow.bottom == def.titleRow.bottom);
        CHECK(wide.titleRow.right == 720);              // the title row spans the wider window
        CHECK(wide.chipRow.top == def.chipRow.top && wide.chipRow.bottom == def.chipRow.bottom);
        CHECK(wide.chipRow.right == 720 - 14);
        CHECK(wide.body.left == 14 && wide.body.right == 720 - 14);
        CHECK(wide.body.bottom - wide.body.top == def.body.bottom - def.body.top);
        CHECK(wide.body.bottom <= wide.meta.top && wide.meta.bottom <= wide.divider.top);
        CHECK(wide.footer.bottom == 336 - 14);
        auto wideFooter = footerOf(wide);
        CHECK(wideFooter.size() == 4);
        CHECK(wideFooter[0].rect.left == 14);
        CHECK(wideFooter[3].rect.right == 720 - 14);
        CHECK(wideFooter[1].rect.right < wideFooter[2].rect.left);   // never collide
        for (const auto& hit : wideFooter) {
            CHECK(hit.rect.bottom - hit.rect.top >= 32);
            CHECK(hit.rect.top == wideFooter[0].rect.top);
            CHECK(hit.rect.bottom == wideFooter[0].rect.bottom);
        }

        // Dragged taller (420x520): the body viewport takes all the new height, everything
        // below it — meta line, footer rule, one-row footer — moves down with the bottom edge.
        auto tall = popup.testLayout(420, 520);
        CHECK(tall.width == 420 && tall.height == 520);
        CHECK(same(tall.titleRow, def.titleRow));
        CHECK(same(tall.chipRow, def.chipRow));        // same size: the top rows are identical
        CHECK(tall.body.top == def.body.top);
        CHECK(tall.body.bottom - tall.body.top == 124 + (520 - 336));
        CHECK(tall.meta.top == tall.body.bottom + 6);
        CHECK(tall.footer.bottom == 520 - 14);
        CHECK(tall.footer.bottom <= 520);
        auto tallFooter = footerOf(tall);
        CHECK(tallFooter.size() == 4);
        for (size_t i = 0; i < 4; ++i) {
            CHECK(tallFooter[i].rect.left == footerBase[i].rect.left);
            CHECK(tallFooter[i].rect.right == footerBase[i].rect.right);
            CHECK(tallFooter[i].rect.bottom - tallFooter[i].rect.top >= 32);
            CHECK(tallFooter[i].rect.top == tallFooter[0].rect.top);
        }

        // One size never leaks into another: the probe does not keep what it was asked for.
        CHECK(popup.testLayout().width == 420 && popup.testLayout().height == 336);
    }

    {
        popup.testInject(1);
        auto original = popup.testLayout(340, 336);
        CHECK(find(original, 35) && !find(original, 15));
        popup.testCommand(35);
        auto draft = popup.testLayout(340, 336);
        CHECK(!draft.mini && draft.editTarget.right > draft.editTarget.left);
        CHECK(find(draft, 15) && find(draft, 36) && find(draft, 37));
        CHECK(find(draft, 36)->label == L"单独查");
        CHECK(same(draft.titleRow, original.titleRow));
        CHECK(same(draft.footer, original.footer));
        popup.testCommand(36);
        CHECK(find(popup.testLayout(), 36)->label == L"保留原句");
        popup.testLeave(Popup::LeaveEnter);
        CHECK(popup.testLeave(Popup::LeaveLeave) != Popup::LeaveArmHide);
        popup.testCommand(37);
        CHECK(find(popup.testLayout(), 35) && !find(popup.testLayout(), 15));
    }
    // ---- minimum size: still a usable title row, mode row, viewport and footer ----
    {
        popup.testResize(100, 50);                 // far below the minimum
        auto tiny = popup.testLayout();
        CHECK(tiny.width == 340 && tiny.height == 252);
        CHECK(tiny.titleRow.top == 14);
        CHECK(tiny.titleRow.bottom <= tiny.chipRow.top);
        CHECK(tiny.chipRow.bottom <= tiny.body.top);
        CHECK(tiny.body.bottom <= tiny.meta.top);
        CHECK(tiny.meta.bottom <= tiny.divider.top);
        CHECK(tiny.footer.bottom == 252 - 14);
        CHECK(tiny.body.bottom - tiny.body.top >= 40);
        auto tinyFooter = footerOf(tiny);
        CHECK(tinyFooter.size() == 4);
        for (const auto& hit : tinyFooter) {
            CHECK(hit.rect.bottom - hit.rect.top >= 32);
            CHECK(hit.rect.top == tinyFooter[0].rect.top);
            CHECK(hit.rect.right <= 340 - 14);
        }
        CHECK(tinyFooter[1].rect.right < tinyFooter[2].rect.left);   // no overlap at 340
        // The close button and all five mode chips still fit inside the window.
        CHECK(find(tiny, cmd::kClose)->rect.right == 340 - 14);
        for (int i = 0; i < 5; ++i) {
            const Popup::ProbeHit* chip = find(tiny, cmd::kWord + i);
            CHECK(chip != nullptr);
            CHECK(chip->rect.right <= 340 - 14);
            CHECK(chip->rect.bottom - chip->rect.top >= 32);
        }
        // The answer rows wrap inside the narrower body instead of running out of the window.
        popup.testSetAnswer(L"词性：adj.\n本句义：令人心烦的，难相处的，让人受不了的\n整句：她发现他的态度相当令人心烦。");
        auto tinyRows = popup.testLayout();
        CHECK(tinyRows.rows.size() == 3);
        for (const auto& row : tinyRows.rows) CHECK(row.textLeft < 340 - 14);

        // The size the drag would store is the clamped one, and it is remembered.
        popup.testResize(3000, 2000);
        auto huge = popup.testLayout();
        CHECK(huge.width <= GetSystemMetrics(SM_CXSCREEN));
        CHECK(huge.height <= GetSystemMetrics(SM_CYSCREEN));
        CHECK(huge.width >= 340 && huge.height >= 252);
        // Whatever the clamp produced is a size config.json accepts: savePopupSize() only
        // stores values inside these limits, so a drag always survives a restart.
        CHECK(huge.width >= kPopupWidthMin && huge.width <= kPopupWidthMax);
        CHECK(huge.height >= kPopupHeightMin && huge.height <= kPopupHeightMax);
        CHECK(popup.testLayout().width == huge.width);      // kept, not probed
        popup.testResize(0, 0);
        CHECK(popup.testLayout().width == 420 && popup.testLayout().height == 336);
    }

    // ---- the "…" menu in a resized window, plus the entry that puts the size back ----
    {
        popup.testResize(600, 420);
        popup.testInject(1);
        popup.testOpenMenu(true);
        auto custom = popup.testLayout();
        popup.testOpenMenu(false);
        CHECK(custom.width == 600 && custom.height == 420);
        const Popup::ProbeHit* reset = findLabel(custom, L"重置窗口大小");
        CHECK(reset != nullptr);
        CHECK(reset->cmd == 19);                   // CmdResetSize
        CHECK(reset->enabled);
        CHECK(reset->rect.bottom - reset->rect.top >= 32);
        CHECK(reset->rect.bottom <= custom.divider.top);       // never covers the footer
        CHECK(reset->rect.top >= 0);
        const wchar_t* resizedItems[3] = {L"查看原句", L"迷你查词", L"打开生词本"};
        for (int i = 0; i < 3; ++i) {
            const Popup::ProbeHit* item = findLabel(custom, resizedItems[i]);
            CHECK(item != nullptr);
            CHECK(item->rect.bottom <= reset->rect.top);
            CHECK(item->rect.bottom - item->rect.top >= 32);
        }
        // At the default size there is nothing to reset, so the entry is not offered.
        popup.testResize(0, 0);
        popup.testOpenMenu(true);
        auto standard = popup.testLayout();
        popup.testOpenMenu(false);
        CHECK(findLabel(standard, L"重置窗口大小") == nullptr);
    }

    // ---- 迷你查词 keeps its own size, whatever the floating window was dragged to ----
    {
        popup.testResize(700, 500);
        popup.testInject(13);                        // floating window: 700x500
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.", L"");
        auto resized = popup.testLayout();
        popup.testResize(0, 0);
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.", L"");
        auto plain = popup.testLayout();
        CHECK(resized.width == 470 && resized.height < kMiniHeightDefault);
        CHECK(plain.width == resized.width && plain.height == resized.height);
        // The two EDIT children are laid out in the same place: syncEditVisibility() moves
        // them from these very rectangles on every refresh.
        CHECK(same(resized.editTarget, plain.editTarget));
        CHECK(same(resized.editContext, plain.editContext));
        CHECK(resized.editTarget.right == resized.miniSearch.left - 6);
        CHECK(resized.editContext.bottom < resized.height);
        CHECK(find(resized, cmd::kRun)->rect.bottom == resized.editTarget.bottom);
        // A size dragged in the mini window never leaks into the floating result window.
        popup.testResize(640, 560);
        popup.testInject(1);
        CHECK(popup.testLayout().width == 700 && popup.testLayout().height == 500);
        // …and the other way round: the floating window size never shrinks the mini one.
        popup.testOpenManual(L"", L"", L"");
        CHECK(popup.testLayout().width == 640 && popup.testLayout().height < 560);
        popup.testSetAnswer(L"尝试");
        CHECK(popup.testLayout().width == 640 && popup.testLayout().height == 560);
        popup.testResize(0, 0);
        CHECK(popup.testLayout().width == kMiniWidthDefault && popup.testLayout().height == kMiniHeightDefault);
        popup.testInject(1);
        popup.testResize(0, 0);
    }

    // ---- 迷你查词 minimum size: the input row plus the rows of a result still fit ----
    {
        popup.testInject(13);
        popup.testResize(100, 50);                   // far below the mini minimum
        auto tiny = popup.testLayout();
        CHECK(tiny.width == kMiniWidthMin && tiny.height < kMiniHeightMin);
        // The head still fits: five tool buttons, the input row and the magnifier.
        const int toolCmds[5] = {cmd::kMiniSettings, cmd::kMiniPaste, cmd::kMiniSave,
                                 cmd::kMiniPin, cmd::kMiniClose};
        for (int i = 0; i < 5; ++i) {
            const Popup::ProbeHit* tool = find(tiny, toolCmds[i]);
            CHECK(tool != nullptr);
            CHECK(tool->rect.right <= kMiniWidthMin - 14);
            CHECK(tool->rect.left >= tiny.miniRow.left);
        }
        CHECK(find(tiny, cmd::kRun) != nullptr);
        CHECK(find(tiny, cmd::kRegion)->rect.left > find(tiny, cmd::kContextToggle)->rect.right);
        CHECK(tiny.editTarget.right > tiny.editTarget.left);
        // A word result laid out at the minimum height never overflows the window.
        popup.testOpenManual(L"trying", L"", L"");
        popup.testSetMode(Mode::Word);
        popup.testSetAnswer(L"词性：adj.\n本句义：令人心烦的");
        auto atMin = popup.testLayout(kMiniWidthMin, kMiniHeightMin);
        CHECK(atMin.mini);
        CHECK(atMin.height <= kMiniHeightMin);
        CHECK(atMin.footer.bottom == atMin.height - 14);
        CHECK(atMin.body.bottom > atMin.body.top);
        popup.testResize(5000, 5000);                // a size larger than the screen is clamped
        auto huge = popup.testLayout();
        CHECK(huge.width <= GetSystemMetrics(SM_CXSCREEN));
        CHECK(huge.height <= GetSystemMetrics(SM_CYSCREEN));
        CHECK(huge.width >= kMiniWidthMin && huge.height >= kMiniHeightMin);
        CHECK(huge.width >= kMiniWidthMin && huge.width <= kMiniWidthMax);
        popup.testResize(0, 0);
        popup.testInject(1);
        popup.testResize(0, 0);
    }

    // ---- resize bands: right edge, bottom edge and the bottom-right corner only ----
    {
        const RECT rc{0, 0, 420, 304};
        const int grip = 6;
        CHECK(Popup::resizeEdgeFor(POINT{200, 100}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{417, 100}, rc, grip) == Popup::EdgeRight);
        CHECK(Popup::resizeEdgeFor(POINT{413, 100}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{414, 100}, rc, grip) == Popup::EdgeRight);  // band starts here
        CHECK(Popup::resizeEdgeFor(POINT{413, 100}, rc, 10) == Popup::EdgeRight);
        CHECK(Popup::resizeEdgeFor(POINT{200, 302}, rc, grip) == Popup::EdgeBottom);
        CHECK(Popup::resizeEdgeFor(POINT{418, 303}, rc, grip) ==
              (Popup::EdgeRight | Popup::EdgeBottom));
        // Left and top never resize: the window only grows away from the selection.
        CHECK(Popup::resizeEdgeFor(POINT{1, 1}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{0, 100}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{-5, 100}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{420, 100}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{200, 304}, rc, grip) == Popup::EdgeNone);
        CHECK(Popup::resizeEdgeFor(POINT{200, 100}, rc, 0) == Popup::EdgeNone);
        // No button of the footer sits in a grab band, so a press never turns into a drag.
        popup.testInject(1);
        auto l = popup.testLayout();
        const RECT client{0, 0, l.width, l.height};
        for (const auto& hit : footerOf(l)) {
            const POINT center{(hit.rect.left + hit.rect.right) / 2,
                               (hit.rect.top + hit.rect.bottom) / 2};
            const POINT rightEdge{hit.rect.right - 1, center.y};
            const POINT bottomEdge{center.x, hit.rect.bottom - 1};
            CHECK(Popup::resizeEdgeFor(center, client, grip) == Popup::EdgeNone);
            CHECK(Popup::resizeEdgeFor(rightEdge, client, grip) == Popup::EdgeNone);
            CHECK(Popup::resizeEdgeFor(bottomEdge, client, grip) == Popup::EdgeNone);
        }
        // The bottom-right corner of the window itself is a grab area (and empty).
        CHECK(Popup::resizeEdgeFor(POINT{l.width - 2, l.height - 2}, client, grip) ==
              (Popup::EdgeRight | Popup::EdgeBottom));
    }

    // ---- mouse leave state machine (pure): the cursor must have been inside first ----
    {
        using E = Popup::LeaveEvent;
        Popup::LeaveState s{};
        // Shown while the cursor is still over the selected text: leaving changes nothing.
        CHECK(Popup::leaveEvent(&s, E::LeaveShown, false, true) == Popup::LeaveIdle);
        CHECK(!s.entered && !s.armed);
        CHECK(Popup::leaveEvent(&s, E::LeaveLeave, false, true) == Popup::LeaveIdle);
        CHECK(!s.armed);
        // The cursor comes in: from now on leaving arms the grace timer.
        CHECK(Popup::leaveEvent(&s, E::LeaveEnter, false, true) == Popup::LeaveIdle);
        CHECK(s.entered);
        CHECK(Popup::leaveEvent(&s, E::LeaveLeave, false, true) == Popup::LeaveArmHide);
        CHECK(s.armed);
        // Coming back before the timer fires cancels the hide.
        CHECK(Popup::leaveEvent(&s, E::LeaveEnter, false, true) == Popup::LeaveCancelHide);
        CHECK(!s.armed && s.entered);
        // Leaving again and letting the timer fire closes the window.
        CHECK(Popup::leaveEvent(&s, E::LeaveLeave, false, true) == Popup::LeaveArmHide);
        CHECK(Popup::leaveEvent(&s, E::LeaveGrace, false, true) == Popup::LeaveHide);
        CHECK(!s.armed);
        // A grace tick that was not armed never closes anything.
        CHECK(Popup::leaveEvent(&s, E::LeaveGrace, false, true) == Popup::LeaveIdle);
        // With the cursor back inside, another leave arms again.
        CHECK(Popup::leaveEvent(&s, E::LeaveEnter, false, true) == Popup::LeaveIdle);
        CHECK(Popup::leaveEvent(&s, E::LeaveLeave, false, true) == Popup::LeaveArmHide);

        // 固定: neither the leave nor an already armed timer closes the window.
        Popup::LeaveState pinnedState{};
        Popup::leaveEvent(&pinnedState, E::LeaveShown, true, true);
        Popup::leaveEvent(&pinnedState, E::LeaveEnter, true, true);
        CHECK(Popup::leaveEvent(&pinnedState, E::LeaveLeave, true, true) == Popup::LeaveIdle);
        CHECK(!pinnedState.armed);
        pinnedState.armed = true;                  // armed, then 固定 was pressed
        CHECK(Popup::leaveEvent(&pinnedState, E::LeaveGrace, true, true) == Popup::LeaveIdle);
        CHECK(!pinnedState.armed);

        // A resize drag suppresses the hide and is re-evaluated when the button is released.
        Popup::LeaveState drag{};
        Popup::leaveEvent(&drag, E::LeaveShown, false, true);
        Popup::leaveEvent(&drag, E::LeaveEnter, false, true);
        CHECK(Popup::leaveEvent(&drag, E::LeaveDragBegin, false, true) == Popup::LeaveCancelHide);
        CHECK(drag.dragging && !drag.armed);
        CHECK(Popup::leaveEvent(&drag, E::LeaveLeave, false, true) == Popup::LeaveIdle);
        drag.armed = true;                         // even an armed timer is ignored while dragging
        CHECK(Popup::leaveEvent(&drag, E::LeaveGrace, false, true) == Popup::LeaveIdle);
        CHECK(drag.dragging && !drag.armed);
        CHECK(Popup::leaveEvent(&drag, E::LeaveDragEnd, false, true) == Popup::LeaveIdle);
        CHECK(!drag.dragging);
        // Releasing outside the window is a leave again.
        CHECK(Popup::leaveEvent(&drag, E::LeaveLeave, false, true) == Popup::LeaveArmHide);
        CHECK(Popup::leaveEvent(&drag, E::LeaveGrace, false, true) == Popup::LeaveHide);

        // The manual form and toasts are never closed by the mouse.
        Popup::LeaveState manual{};
        Popup::leaveEvent(&manual, E::LeaveShown, false, false);
        Popup::leaveEvent(&manual, E::LeaveEnter, false, false);
        CHECK(Popup::leaveEvent(&manual, E::LeaveLeave, false, false) == Popup::LeaveIdle);
        manual.armed = true;
        CHECK(Popup::leaveEvent(&manual, E::LeaveGrace, false, false) == Popup::LeaveIdle);
        // A fresh show forgets everything the cursor did before it.
        Popup::leaveEvent(&manual, E::LeaveShown, false, true);
        CHECK(!manual.entered && !manual.armed && !manual.dragging);
    }

    // ---- the same rules through the popup itself (test hook, no window needed) ----
    {
        using E = Popup::LeaveEvent;
        popup.testInject(1);                       // word result, not pinned
        CHECK(popup.visible());
        // The cursor has not been inside yet: the popup never closes by itself.
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveIdle);
        CHECK(popup.visible());
        // After the first enter it closes on leave, once the grace period has passed.
        CHECK(popup.testLeave(E::LeaveEnter) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveArmHide);
        CHECK(popup.visible());
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveHide);
        CHECK(!popup.visible());

        // 固定 keeps it on screen until it is unpinned again.
        popup.testInject(1);
        popup.testSetPinned(true);
        CHECK(popup.testLeave(E::LeaveEnter) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveIdle);
        CHECK(popup.visible());
        popup.testSetPinned(false);
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveArmHide);
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveHide);
        CHECK(!popup.visible());

        // The manual form and toasts are never closed by the mouse.
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.", L"");
        CHECK(popup.testLeave(E::LeaveEnter) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveIdle);
        CHECK(popup.visible());
        // 迷你查词 with a result in the window is not closed by the mouse either: only Esc, ✕
        // and the hotkey close it.
        CHECK(popup.miniVisible());
        popup.testSetAnswer(L"词性：adj.\n本句义：令人心烦的");
        CHECK(popup.testLeave(E::LeaveEnter) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveLeave) == Popup::LeaveIdle);
        CHECK(popup.testLeave(E::LeaveGrace) == Popup::LeaveIdle);
        CHECK(popup.visible() && popup.miniVisible());
        popup.hide();
        CHECK(!popup.visible());
        popup.testResize(0, 0);
        popup.testInject(1);
        popup.testResize(0, 0);
    }

    // ---- 词典 area: second place of the answer, right below the AI explanation ----
    // Driven by tests/fixtures/eudic-sample.db (invented entries): 词源 + 综合, each entry
    // drawn as the blocks of its rich text (词头 / 词性 / 义项 / 例句 / 词根词缀), not as one
    // plain-text paragraph.
    {
        popup.testInject(1);                       // word "trying"
        auto l = popup.testLayout();
        std::vector<Popup::ProbeDict> titles, lines;
        for (const auto& item : l.dict) (item.kind == 0 ? titles : lines).push_back(item);
        CHECK(titles.size() == 2);
        CHECK(titles[0].text == L"优词英语词源词典");            // 词源 first
        CHECK(titles[1].text == L"英汉大词典（第2版）");           // 综合 second
        CHECK(!l.rows.empty());
        // Below the answer, never above it: the AI explanation stays the first place.
        CHECK(titles[0].top > l.rows.back().bottom);
        CHECK(titles[0].bottom <= titles[1].top);
        CHECK(titles[1].top > l.rows.back().bottom);
        // Two books' worth of display lines: neither is a single paragraph any more.
        std::vector<Popup::ProbeDict> etymology, comprehensive;
        for (const auto& line : lines)
            (line.top < titles[1].top ? etymology : comprehensive).push_back(line);
        CHECK(etymology.size() >= 3);              // head, numbered sense, 词根词缀
        CHECK(comprehensive.size() >= 5);          // head, pos, sense, example, derivative

        const auto ofKind = [](const std::vector<Popup::ProbeDict>& rows, int kind) {
            for (const auto& row : rows)
                if (row.lineKind == kind) return row;
            return Popup::ProbeDict{};
        };
        const auto containsText = [](const std::vector<Popup::ProbeDict>& rows,
                                     const std::wstring& needle) {
            for (const auto& row : rows)
                if (row.text.find(needle) != std::wstring::npos) return row;
            return Popup::ProbeDict{};
        };
        // 优词: a bold headword, a numbered sense, and the 词根词缀 line.
        const auto etymHead = ofKind(etymology, int(dictionary::RichKind::Head));
        CHECK(etymHead.kind == 1 && etymHead.text == L"trying");
        CHECK(etymHead.bold == 1);
        const auto etymSense = ofKind(etymology, int(dictionary::RichKind::Sense));
        CHECK(etymSense.kind == 1 && etymSense.text.find(L"1. 测试释义一") == 0);
        CHECK(etymSense.left > etymHead.left);     // the number column pushes the text right
        const auto etymRoot = ofKind(etymology, int(dictionary::RichKind::Etym));
        CHECK(etymRoot.kind == 1 && etymRoot.text.find(L"词根词缀") == 0);
        CHECK(etymRoot.bold == 1);                 // the label is set in bold

        // 英汉大词典: headword with gray IPA, coloured 词性, sense, indented example, derivative.
        const auto compHead = ofKind(comprehensive, int(dictionary::RichKind::Head));
        CHECK(compHead.kind == 1 && compHead.bold == 1);
        CHECK(compHead.text.find(L"trying") == 0);
        CHECK(compHead.text.find(L"/ˈtraɪɪŋ/") != std::wstring::npos);
        const auto pos = ofKind(comprehensive, int(dictionary::RichKind::Pos));
        CHECK(pos.kind == 1 && pos.text == L"a.");
        CHECK(pos.tone == int(dictionary::RichTone::Pos));       // 词性 has its own colour
        const auto sense = ofKind(comprehensive, int(dictionary::RichKind::Sense));
        CHECK(sense.kind == 1 && sense.text == L"测试释义一：令人心烦的（自造）");
        CHECK(sense.tone == int(dictionary::RichTone::Ink));
        const auto example = ofKind(comprehensive, int(dictionary::RichKind::Example));
        CHECK(example.kind == 1 && example.level == 1);
        CHECK(example.left > sense.left);                        // examples are indented
        CHECK(example.tone == int(dictionary::RichTone::Muted));  // English example in gray + italic
        CHECK(example.text.find(L"她觉得等待很烦人") != std::wstring::npos);
        const auto deriv = ofKind(comprehensive, int(dictionary::RichKind::Deriv));
        CHECK(deriv.kind == 1 && deriv.text == L"tryingness n.");

        // Every line sits inside the content column, in reading order, and no two overlap.
        for (size_t i = 0; i < l.dict.size(); ++i) {
            const auto& item = l.dict[i];
            CHECK(item.bottom > item.top);
            CHECK(item.left >= 0 && item.left < l.body.right - l.body.left);
            if (i) CHECK(item.top >= l.dict[i - 1].bottom);
        }
        // A wider window re-wraps the entry (never more lines than before) and keeps the
        // fixed rows where they were.
        auto wide = popup.testLayout(620);
        const auto lineCount = [](const Popup::ProbeLayout& layout) {
            return std::count_if(layout.dict.begin(), layout.dict.end(),
                                 [](const Popup::ProbeDict& d) { return d.kind == 1; });
        };
        CHECK(lineCount(wide) <= lineCount(l));
        CHECK(lineCount(wide) > 0);
        CHECK(wide.height == l.height);
        // Nothing about the fixed rows moved: this is the same window as without a dictionary.
        CHECK(l.height == base.height);
        CHECK(same(l.footer, base.footer));
        CHECK(same(l.chipRow, base.chipRow));
        CHECK(l.titleRow.bottom - l.titleRow.top == base.titleRow.bottom - base.titleRow.top);

        // 英 / 美 pronunciation row below the title: two accent chips, each with its IPA and
        // a speaker glyph inside one click rect. The old single speaker in the title row is
        // gone: the title offers editing and a close button.
        const Popup::ProbeHit* uk = find(l, cmd::kSpeakUk);
        const Popup::ProbeHit* us = find(l, cmd::kSpeakUs);
        CHECK(uk != nullptr && us != nullptr);
        CHECK(l.phonRow.bottom > l.titleRow.bottom);
        CHECK(uk->rect.top >= l.phonRow.top && uk->rect.bottom <= l.phonRow.bottom);
        CHECK(us->rect.top >= l.phonRow.top && us->rect.bottom <= l.phonRow.bottom);
        CHECK(uk->rect.right <= us->rect.left);
        CHECK(uk->rect.bottom <= l.chipRow.top);          // never overlaps the mode row
        CHECK(l.ipa[0].right > l.ipa[0].left);            // 英 /ˈtraɪɪŋ/
        CHECK(l.ipa[1].right > l.ipa[1].left);            // 美 /ˈtraɪɪŋ/
        CHECK(l.ipa[0].left >= uk->rect.left && l.ipa[0].right <= uk->rect.right);
        CHECK(l.ipa[1].left >= us->rect.left && l.ipa[1].right <= us->rect.right);
        CHECK(l.ipa[0].top >= l.phonRow.top && l.ipa[0].bottom <= l.phonRow.bottom);
        CHECK(uk->label == L"英式发音" && us->label == L"美式发音");
        int titleHits = 0;
        for (const auto& hit : l.hits)
            if (hit.rect.top >= l.titleRow.top && hit.rect.bottom <= l.titleRow.bottom &&
                hit.cmd != cmd::kClose) ++titleHits;
        CHECK(titleHits == 1);
        CHECK(find(l, 35) != nullptr);
        // A long word ellipsizes in the title; the accent chips keep their own space at 340.
        auto narrow = popup.testLayout(340);
        CHECK(narrow.ipa[0].right > narrow.ipa[0].left && narrow.ipa[0].left >= narrow.phonRow.left);
        CHECK(find(narrow, cmd::kSpeakUk) != nullptr && find(narrow, cmd::kSpeakUs) != nullptr);
        CHECK(narrow.title.right - narrow.title.left >
              (narrow.titleRow.right - narrow.titleRow.left) / 2);
    }

    // ---- no dictionary for a word no book knows, and none for a whole sentence ----
    {
        popup.testInject(4);                       // "bank", not in the eudic fixture
        auto miss = popup.testLayout();
        CHECK(miss.dict.empty());
        CHECK(find(miss, cmd::kSpeakUk) != nullptr);   // 单词 mode always offers both accents
        CHECK(find(miss, cmd::kSpeakUs) != nullptr);
        CHECK(miss.ipa[0].right == miss.ipa[0].left);  // no IPA to show on either chip
        CHECK(miss.ipa[1].right == miss.ipa[1].left);
        CHECK(same(miss.footer, base.footer));

        popup.testInject(2);                       // sentence mode
        auto sentence = popup.testLayout();
        CHECK(sentence.dict.empty());
        CHECK(find(sentence, cmd::kSpeakUk) == nullptr);   // a passage is never read out
        CHECK(find(sentence, cmd::kSpeakUs) == nullptr);
        CHECK(sentence.ipa[0].right == sentence.ipa[0].left);
        CHECK(sentence.phonRow.bottom == sentence.phonRow.top);

        popup.testInject(9);                       // phrase "for granted"
        auto phrase = popup.testLayout();
        CHECK(find(phrase, cmd::kSpeakUk) != nullptr && find(phrase, cmd::kSpeakUs) != nullptr);
        CHECK(popup.spokenText() == L"for granted");
        // A phrase no book transcribes still gets both accent chips (just without IPA text).
        CHECK(phrase.ipa[0].right == phrase.ipa[0].left);
        CHECK(phrase.ipa[1].right == phrase.ipa[1].left);
    }

    // ---- 朗读: 英/美 chips, click mode only answers them, auto mode speaks the accent ----
    {
        popup.testInject(1);                       // "trying"
        CHECK(popup.spokenText() == L"trying");
        speechFake->spoken.clear();
        speechFake->accents.clear();
        speechFake->stops = 0;

        popup.setReadAloud(ReadAloud::Click, L"Zira");
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.empty());         // 点击朗读 never speaks by itself

        popup.testCommand(cmd::kSpeakUs);          // 美 chip
        CHECK(speechFake->spoken.size() == 1 && speechFake->spoken[0] == L"trying");
        CHECK(speechFake->voiceAsked == L"Zira");  // the chosen SAPI voice is passed through
        CHECK(speechFake->accents[0] == speech::Accent::Us);
        CHECK(popup.speaking());

        popup.testCommand(cmd::kSpeakUs);          // clicking the reading accent stops it
        CHECK(speechFake->spoken.size() == 1);
        CHECK(speechFake->stops == 1);
        CHECK(!popup.speaking());

        popup.testCommand(cmd::kSpeakUk);          // 英 chip reads British English
        CHECK(speechFake->spoken.size() == 2 && speechFake->accents[1] == speech::Accent::Uk);
        CHECK(popup.speaking());
        popup.testCommand(cmd::kSpeakUk);          // its own click stops it again
        CHECK(speechFake->stops == 2 && !popup.speaking());
        popup.testCommand(cmd::kSpeakUk);          // and a third click reads it once more
        CHECK(speechFake->spoken.size() == 3 && speechFake->accents[2] == speech::Accent::Uk);

        // 一查词就朗读 speaks the accent configured for it (uk here), not the last chip.
        popup.setReadAloud(ReadAloud::Auto, L"", speech::Accent::Uk);
        speechFake->reading = false;
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.size() == 4 && speechFake->accents[3] == speech::Accent::Uk);

        // A sentence, 细读 or 概念 answer is never read out automatically.
        popup.testInject(2);
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.size() == 4);
        popup.testSetMode(Mode::Nuance);
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.size() == 4);
        popup.testInject(1);                       // back to a single word
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.size() == 5 && speechFake->spoken[4] == L"trying");

        // Closing the window stops the reading instead of talking on.
        CHECK(popup.speaking());                    // the automatic read is still running
        const int stopsBefore = speechFake->stops;
        popup.hide();
        CHECK(speechFake->stops == stopsBefore + 1);
        CHECK(!popup.speaking());
        popup.setReadAloud(ReadAloud::Click, L"");
    }

    // ---- 中文查外语: 英文 / 释义 / 例句 rows; IPA, 词典 and 朗读 follow the English word ----
    {
        popup.testInject(14);                      // 贡献 -> contribution (in the eudic fixture)
        auto l = popup.testLayout();
        CHECK(l.rows.size() == 3);
        CHECK(l.rows[0].label == L"英文：" && l.rows[0].text == L"contribution" &&
              l.rows[0].style == 2);               // the focus row
        CHECK(l.rows[1].label == L"释义：" && l.rows[1].style == 1);
        CHECK(l.rows[2].label == L"例句：" && l.rows[2].style == 1);
        CHECK(!l.dict.empty());                    // the English word's entry, not 贡献's
        CHECK(l.ipa[0].right > l.ipa[0].left);     // /ˌkɒntrɪˈbjuːʃən/ from the English word
        CHECK(find(l, cmd::kSpeakUk) != nullptr && find(l, cmd::kSpeakUs) != nullptr);
        CHECK(popup.spokenText() == L"contribution");   // never the Chinese text
        auto compact = popup.testLayout(340, 336);
        CHECK(compact.accent[1].right <= compact.width - 14);
        popup.testSetAnswer(L"贡献：contribution\n释义：贡献");
        CHECK(popup.spokenText() == L"contribution");
        CHECK(popup.testLayout().rows[0].label == L"英文：");
        speechFake->spoken.clear();
        speechFake->reading = false;
        popup.testCommand(cmd::kSpeakUs);
        CHECK(speechFake->spoken.size() == 1 && speechFake->spoken[0] == L"contribution");
        popup.hide();
        popup.setReadAloud(ReadAloud::Click, L"");

        // Until the answer has a 英文 row there is nothing to read, look up or pronounce —
        // and the Chinese text itself is never handed to the English voices.
        popup.testInject(14);
        popup.testSetAnswer(L"释义：贡献；捐款");
        auto pending = popup.testLayout();
        CHECK(pending.rows.size() == 1 && pending.rows[0].label == L"释义：");
        CHECK(find(pending, cmd::kSpeakUk) == nullptr);
        CHECK(pending.phonRow.bottom == pending.phonRow.top);
        CHECK(pending.dict.empty());
        CHECK(popup.spokenText().empty());
        speechFake->spoken.clear();
        popup.setReadAloud(ReadAloud::Auto, L"");
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.empty());

        // Once the word is there, 一查词就朗读 reads the English word, not the Chinese query.
        popup.testInject(14);
        popup.testAutoSpeak();
        CHECK(speechFake->spoken.size() == 1 && speechFake->spoken[0] == L"contribution");
        popup.hide();
        popup.setReadAloud(ReadAloud::Click, L"");

        // Bracket notes after the word are cut off before the word is looked up.
        popup.testInject(14);
        popup.testSetAnswer(L"英文：contribution（贡献）\n释义：贡献");
        CHECK(popup.spokenText() == L"contribution");
        auto again = popup.testLayout();
        CHECK(again.rows.size() == 2 && again.rows[0].text == L"contribution（贡献）");
        CHECK(!again.dict.empty());
    }

    std::cout << checks << " popup checks passed\n";
    return 0;
}
