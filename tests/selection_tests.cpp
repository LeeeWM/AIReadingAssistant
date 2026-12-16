#include "check.h"
#include "core/selection.h"
#include "capture/automation.h"

using namespace reader;
int main() {
    const Text ducks = L"She saw him duck as a duck flew past.";
    const Text surrounding = L"A bird rose. " + ducks + L" Another flew away.";
    auto first = manual(L"duck", surrounding, Span{25,29});
    auto second = manual(L"duck", surrounding, Span{35,39});
    CHECK(first && second);
    CHECK(first.snapshot.span == Span{12,16});
    CHECK(second.snapshot.span == Span{22,26});
    CHECK(first.snapshot.context == ducks && second.snapshot.context == ducks);
    CHECK(first.snapshot.aligned() && second.snapshot.aligned());
    CHECK(first.snapshot != second.snapshot);
    CHECK(manual(L"duck", ducks).issue == Issue::Ambiguous);
    CHECK(manual(L"ducks", ducks).issue == Issue::Mismatch);
    CHECK(locate(L"duck", ducks, {11,15}).issue == Issue::Mismatch);
    CHECK(locate(L"duck", ducks, {60,64}).issue == Issue::Mismatch);
    CHECK(!manual(L"", ducks, Span{55,20}));
    CHECK(manual(L"  ", L"").issue == Issue::Empty);
    CHECK(manual(L" charge ", L"").snapshot.level == Level::None);
    CHECK(manual(L"charge", L"charge").snapshot.level == Level::None);
    CHECK(manual(L" She left. ", L"").snapshot.mode == Mode::Sentence);
    const auto emoji = manual(L"here", L"Done. 🦆 here and now. Next.");
    CHECK(emoji.snapshot.span == Span{3,7} && emoji.snapshot.aligned());
    CHECK(fromUtf8(utf8(L"🦆 中文")) == L"🦆 中文");
    CHECK(bare(Text(1, 0xd800)).issue == Issue::InvalidText);
    CHECK(bare(Text(L"one\0two",7)).issue == Issue::InvalidText);
    CHECK(bare(Text(1025,L'a')).issue == Issue::TooLong);
    CHECK(bare(Text(350,L'字')).issue == Issue::TooLong);
    CHECK(locate(L"duck", ducks, {12,16}, true).snapshot.level == Level::None);
    CHECK(locate(L"duck", ducks, {12,16}, false, true).snapshot.level == Level::Sentence);
    CHECK(manual(L"duck", Text(1300,L'x') + L" duck.").snapshot.level == Level::None);
    for (View sentence : {L"Mr. Smith saw 3.14 grams of gold.", L"She read e.g. gold or tin.",
                          L"“It is gold,” she said.", L"We saw... gold everywhere.",
                          L"He found gold in the inter-\nnational exhibit."}) {
        auto selection = manual(L"gold", L"Another clue. " + Text(sentence) + L" Next.");
        CHECK(selection.snapshot.context == sentence);
        CHECK(selection.snapshot.aligned());
    }
    CHECK(manual(L"trying", L"She found his attitude rather trying.").snapshot.mode == Mode::Word);
    CHECK(classify(L"can't") == Mode::Word);
    CHECK(classify(L"self-aware") == Mode::Word);
    CHECK(classify(L"U.S.") == Mode::Word);
    CHECK(classify(L"for granted") == Mode::Phrase);
    CHECK(classify(L"“How thoughtful,”") == Mode::Phrase);
    CHECK(classify(L"She saw him duck") == Mode::Sentence);
    CHECK(classify(L"The proposal that the reviewers had rejected was adopted") == Mode::Sentence);
    CHECK(classify(L"Wait here!") == Mode::Sentence);
    CHECK(classify(L"He came; she left") == Mode::Sentence);
    CHECK(manual(L"granted", L"He took her silence for granted.").snapshot.span == Span{24,31});
    CHECK(unsafeDocument({50026, 50030}));
    CHECK(unsafeDocument({50030, 50030, 0, 1, true}));
    CHECK(!unsafeDocument({50030, 50030}));
    CHECK(!unsafeDocument({50004, 50004}));
    CHECK(describe(Issue::UntrustedDocument).find(L"粘贴") != View::npos);
    std::cout << checks << " selection checks passed\n";
}
