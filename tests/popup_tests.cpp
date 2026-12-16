#include "check.h"
#include "app/popup.h"
#include <string>
#include <vector>

using namespace reader;
using namespace reader::app;

// Popup::Cmd is private to the window; the layout probe reports the same numbers.
namespace cmd {
constexpr int kWord = 1, kPhrase = 2, kSentence = 3, kNuance = 4, kConcept = 5;
constexpr int kContext = 6, kCopy = 7, kStop = 8, kRetry = 9, kSave = 10, kLearning = 11;
constexpr int kPin = 12, kClose = 13, kManual = 14, kRun = 15, kManualClose = 16;
constexpr int kLoad = 17, kMore = 18;
} // namespace cmd

namespace {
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
} // namespace

int main() {
    Popup popup(GetModuleHandleW(nullptr), nullptr);
    popup.enableTestHook();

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

    // ---- "…" menu holds 查看原句 / 手动查询 / 打开生词本, 32px tall, no resize ----
    popup.testInject(1);
    popup.testOpenMenu(true);
    auto opened = popup.testLayout();
    popup.testOpenMenu(false);
    CHECK(opened.height == base.height);
    CHECK(same(opened.footer, base.footer));
    const wchar_t* items[3] = {L"查看原句", L"手动查询", L"打开生词本"};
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
    CHECK(findLabel(sentenceMenu, L"手动查询")->enabled);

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

    // ---- manual query form: dark fields, one primary button, no wall of instructions ----
    {
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.", L"");
        auto manual = popup.testLayout();
        CHECK(manual.width == 430);
        CHECK(manual.hint.empty());                 // nothing repeated under or above the fields
        const Popup::ProbeHit* run = find(manual, cmd::kRun);
        const Popup::ProbeHit* close = find(manual, cmd::kManualClose);
        CHECK(run != nullptr && close != nullptr);
        CHECK(run->label == L"查询" && close->label == L"关闭");
        CHECK(run->primary);                        // 查询 is the primary button
        CHECK(!close->primary);
        CHECK(run->enabled && close->enabled);
        CHECK(run->rect.bottom - run->rect.top >= 32);
        CHECK(run->rect.right <= close->rect.left);
        CHECK(close->rect.right == manual.width - 14);
        // Exactly the two buttons: no third control and no hint row collapsed under them.
        CHECK(manual.hits.size() == 2);

        // A real notice (capture issue / validation error) still has its own line above the
        // fields and pushes the form down without moving the buttons out of the window.
        popup.testOpenManual(L"trying", L"She found his attitude rather trying.",
                             L"原句里有多处匹配，请在原句中划选目标");
        auto noticed = popup.testLayout();
        CHECK(noticed.hint == L"原句里有多处匹配，请在原句中划选目标");
        CHECK(noticed.hits.size() == 2);
        CHECK(noticed.height > manual.height);
        CHECK(find(noticed, cmd::kRun)->primary);
        CHECK(find(noticed, cmd::kRun)->rect.top > find(manual, cmd::kRun)->rect.top);
        CHECK(find(noticed, cmd::kRun)->rect.right == find(manual, cmd::kRun)->rect.right);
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
    }

    std::cout << checks << " popup checks passed\n";
    return 0;
}
