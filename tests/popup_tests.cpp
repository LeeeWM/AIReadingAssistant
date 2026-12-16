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
constexpr int kPin = 12, kClose = 13, kManual = 14, kLoad = 17, kMore = 18;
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

    // The probe is inert until the test hook is enabled.
    Popup quiet(GetModuleHandleW(nullptr), nullptr);
    quiet.testInject(1);
    CHECK(quiet.testLayout().hits.empty());

    std::cout << checks << " popup checks passed\n";
    return 0;
}
