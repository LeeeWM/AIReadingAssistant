#include "check.h"
#include "capture/hover.h"
#include "core/selection.h"
#include <string>

using namespace reader;

static std::wstring_view word(View text, size_t offset) {
    auto span = hoverWordAt(text, offset);
    if (!span) return {};
    return text.substr(span->start, span->end - span->start);
}

int main() {
    const Text ducks = L"She saw him duck as a duck flew past.";
    CHECK(hoverWordAt(ducks, 0) == Span{0, 3});       // She
    CHECK(hoverWordAt(ducks, 12) == Span{12, 16});    // first duck
    CHECK(hoverWordAt(ducks, 22) == Span{22, 26});    // second duck
    CHECK(hoverWordAt(ducks, 16) == Span{12, 16});    // boundary after word
    CHECK(hoverWordAt(ducks, 11) == Span{8, 11});     // boundary after 'him'
    CHECK(hoverWordAt(ducks, 12) == Span{12, 16});    // start of word
    CHECK(!hoverWordAt(L"a  b", 2));                 // inner whitespace is not a word
    CHECK(!hoverWordAt(L"  duck", 0));               // leading whitespace is not a word
    CHECK(!hoverWordAt(L"duck", 99));                 // past end without a preceding word char
    CHECK(hoverWordAt(L"can't stop", 3) == Span{0, 5});
    CHECK(hoverWordAt(L"don’t stop", 4) == Span{0, 5});
    CHECK(hoverWordAt(L"self-aware reader", 7) == Span{0, 10});
    CHECK(!hoverWordAt(L"-- 'word' --", 0));          // standalone punctuation is not a word
    CHECK(word(L"(granted).", 2) == L"granted");
    CHECK(word(L"‘quoted’", 2) == L"quoted");

    // Hover pulls both complete neighboring sentences, keeping the hovered word aligned.
    const Text passage = L"A bird rose. She saw him duck as a duck flew past. Another flew away.";
    const size_t first = passage.find(L"duck");
    const size_t second = passage.find(L"duck", first + 1);
    auto a = hoverLocate(passage, first);
    auto b = hoverLocate(passage, second);
    CHECK(a && b);
    CHECK(a.issue == Issue::Ok && b.issue == Issue::Ok);
    CHECK(a.snapshot.selected == L"duck" && b.snapshot.selected == L"duck");
    CHECK(a.snapshot.level == Level::Full && b.snapshot.level == Level::Full);
    CHECK(a.snapshot.context == passage && b.snapshot.context == passage);
    CHECK(a.snapshot.span == Span{first, first + 4});
    CHECK(b.snapshot.span == Span{second, second + 4});
    CHECK(a.snapshot.sentence == Span{13, 50});
    CHECK(a.snapshot.aligned() && b.snapshot.aligned());
    CHECK(a.snapshot != b.snapshot);

    // A single sentence has no neighbors to add.
    auto single = hoverLocate(ducks, first);
    CHECK(single && single.snapshot.level == Level::Sentence);
    CHECK(single.snapshot.context == ducks);

    // Clipped windows never invent an incomplete neighbor.
    const Text clippedWindow = L"ird rose. She saw him duck as a duck flew past. Another fle";
    const size_t clippedDuck = clippedWindow.find(L"duck");
    auto clipped = hoverLocate(clippedWindow, clippedDuck, true, true);
    CHECK(clipped && clipped.issue == Issue::Ok);
    CHECK(clipped.snapshot.level == Level::Sentence);
    CHECK(clipped.snapshot.context == L"She saw him duck as a duck flew past.");

    // Surrounding context respects the existing UTF-8 budget: prior sentence wins, next is dropped.
    const Text huge = Text(1200, L'x') + L". She looked at the bank. " + Text(80, L'y') + L".";
    const size_t bank = huge.find(L"bank");
    auto fallback = hoverLocate(huge, bank);
    CHECK(fallback && fallback.issue == Issue::Ok);
    CHECK(fallback.snapshot.aligned());
    CHECK(fallback.snapshot.level == Level::Full);
    CHECK(fallback.snapshot.context.find(L"yyyy") == Text::npos);
    CHECK(fallback.snapshot.context.starts_with(L"xxxx"));

    // Non-word and empty contexts are rejected, not turned into a fake context.
    CHECK(hoverLocate(L"a  b", 2).issue == Issue::Empty);
    CHECK(hoverLocate(L"   ", 1).issue == Issue::Empty);
    CHECK(hoverLocate(L"", 0).issue == Issue::Empty);

    // Existing selection behavior is unchanged when surround is not requested.
    auto stillDynamic = locate(passage.substr(first, 4), passage, Span{first, first + 4});
    CHECK(stillDynamic && stillDynamic.snapshot.level == Level::Full);
    CHECK(stillDynamic.snapshot.context.find(L"Another flew away.") == Text::npos);

    // 悬停取词 P2: phrase windows and their tokens are pure functions of the context.
    {
        const Text phrase = L"take for granted";
        const auto opening = hoverWordAt(phrase, 0);
        CHECK(opening.has_value());
        const auto windows = phraseWindows(phrase, *opening);
        CHECK(windows.size() == 2);
        CHECK(windows[0] == (Span{0, phrase.size()}));   // longest first
        CHECK(windows[1] == (Span{0, 8}));               // take for
        const auto tokens = phraseTokens(phrase, windows[0]);
        CHECK(tokens.size() == 3);
        CHECK(tokens[0] == L"take" && tokens[1] == L"for" && tokens[2] == L"granted");
        // Punctuation ends a window; a hyphenated word stays one word.
        const Text broken = L"take, for granted";
        const auto tail = phraseWindows(broken, *hoverWordAt(broken, broken.find(L"granted")));
        CHECK(tail.size() == 1 && tail[0] == (Span{6, 17}));
        const Text hyphen = L"a self-aware reader";
        CHECK(phraseTokens(hyphen, Span{0, hyphen.size()}).size() == 3);
        // A window needs two words, and an invalid span is rejected rather than clamped.
        CHECK(phraseWindows(phrase, *opening, 1).empty());
        CHECK(phraseWindows(phrase, Span{4, 2}).empty());
        CHECK(phraseTokens(phrase, Span{0, 999}).empty());
    }

    // UIA entry points degrade without a foreground source window.
    CHECK(captureHover(nullptr).selection.issue == Issue::Switched);
    CHECK(captureHoverAt(nullptr, POINT{0, 0}).selection.issue == Issue::Switched);

    // 悬停取词边界: only a Chromium cold start gets one short retry; every other app keeps
    // its first result, and usable/blocked results are never retried.
    CHECK(!shouldRetryHover(Issue::Empty, true, true));
    CHECK(!shouldRetryHover(Issue::Unsupported, true, true));
    CHECK(!shouldRetryHover(Issue::Protected, true, true));
    CHECK(shouldRetryHover(Issue::Switched, true, true));
    CHECK(shouldRetryHover(Issue::Empty, true));
    CHECK(shouldRetryHover(Issue::Unsupported, true));
    CHECK(shouldRetryHover(Issue::Switched, true));
    CHECK(!shouldRetryHover(Issue::Ok, true));
    CHECK(!shouldRetryHover(Issue::Protected, true));
    CHECK(!shouldRetryHover(Issue::UntrustedDocument, true));
    CaptureInfo page{50026, 50030};
    CHECK(unsafeDocument(page));
    CHECK(!allowPointerOcr(Issue::UntrustedDocument, page));
    page.hoverAttempt = true;
    CHECK(allowPointerOcr(Issue::UntrustedDocument, page));
    CHECK(!allowPointerOcr(Issue::Switched, page));
    page.cause = SwitchCause::Focus;
    CHECK(allowPointerOcr(Issue::Switched, page));
    CHECK(!allowPointerOcr(Issue::Protected, page));
    page.cause = SwitchCause::Owner;
    CHECK(!allowPointerOcr(Issue::Switched, page));
    CHECK(allowPointerOcr(Issue::Empty, page));
    CHECK(allowPointerOcr(Issue::Unsupported, page));
    CHECK(!shouldRetryHover(Issue::Multiple, true));
    CHECK(!shouldRetryHover(Issue::Empty, false));
    CHECK(!shouldRetryHover(Issue::Unsupported, false));
    CHECK(!shouldRetryHover(Issue::Switched, false));

    std::cout << checks << " hover checks passed\n";
}
