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
    // The sentence starts with "She", so the previous sentence is pulled in as context.
    const Text expanded = L"A bird rose. She saw him duck as a duck flew past.";
    CHECK(first.snapshot.span == Span{25,29});
    CHECK(second.snapshot.span == Span{35,39});
    CHECK(first.snapshot.context == expanded && second.snapshot.context == expanded);
    CHECK(first.snapshot.level == Level::Full && second.snapshot.level == Level::Full);
    CHECK(sentenceView(first.snapshot) == ducks);
    CHECK(first.snapshot.sentence == Span{13,50});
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
    // Word documents return an Edit enclosing element for the whole text area; a Document
    // provider may still read sentence context. Real edit fields and non-document providers
    // stay selection-only.
    CHECK(!selectionOnlyRange(false, UIA_DocumentControlTypeId, UIA_EditControlTypeId));
    CHECK(selectionOnlyRange(false, UIA_DocumentControlTypeId, UIA_TextControlTypeId) == false);
    CHECK(selectionOnlyRange(true, UIA_DocumentControlTypeId, UIA_DocumentControlTypeId));
    CHECK(selectionOnlyRange(false, UIA_EditControlTypeId, UIA_EditControlTypeId));
    CHECK(selectionOnlyRange(false, UIA_CustomControlTypeId, UIA_EditControlTypeId));
    CHECK(manual(L"duck", Text(1300,L'x') + L" duck.").snapshot.level == Level::None);
    for (View sentence : {L"Mr. Smith saw 3.14 grams of gold.", L"She read e.g. gold or tin.",
                          L"“It is gold,” she said.", L"We saw... gold everywhere.",
                          L"He found gold in the inter-\nnational exhibit."}) {
        auto selection = manual(L"gold", L"Another clue. " + Text(sentence) + L" Next.");
        CHECK(sentenceView(selection.snapshot) == sentence);
        CHECK(selection.snapshot.aligned());
    }
    // Dynamic context (requirement 3.3): simple rules pull a neighbor only when it helps.
    {
        const Text passage = L"The door was locked. She turned the handle slowly. Nobody answered.";
        auto s = manual(L"handle", passage);
        CHECK(s.snapshot.level == Level::Full);
        CHECK(s.snapshot.context == L"The door was locked. She turned the handle slowly.");
        CHECK(sentenceView(s.snapshot) == L"She turned the handle slowly.");
        const size_t at = passage.find(L"handle");
        CHECK(s.snapshot.span == Span{at, at + 6});
        CHECK(s.snapshot.aligned());
        const Text plain = L"The door was locked. Nobody answered. The handle was cold.";
        auto p = manual(L"handle", plain);
        CHECK(p.snapshot.level == Level::Sentence);
        CHECK(p.snapshot.context == L"The handle was cold.");
        CHECK(p.snapshot.aligned());
        // A trailing colon asks for the sentence that explains it (paragraph break keeps them apart).
        const Text listing = L"Consider the following:\n\nShe gave him the book.";
        auto n = manual(L"following", listing);
        CHECK(n.snapshot.level == Level::Full);
        CHECK(n.snapshot.context == listing);
        CHECK(sentenceView(n.snapshot) == L"Consider the following:");
    }
    {
        // Budget: a far neighbor that does not fit is dropped; the current sentence is kept.
        const Text longPrev = Text(1260, L'a') + L". She looked at the bank.";
        auto s = manual(L"bank", longPrev);
        CHECK(s.snapshot.level == Level::Sentence);
        CHECK(s.snapshot.context == L"She looked at the bank.");
        CHECK(s.snapshot.aligned());
    }
    {
        // Long sentences gain the previous sentence when they lean on anaphora or connectives.
        const Text longSentence = L"Although the experiment had failed, it showed that the theory would hold.";
        CHECK(classify(longSentence) == Mode::Sentence);
        const Text lead = L"We kept the notes. ";
        auto s = locate(longSentence, lead + longSentence,
                        {lead.size(), lead.size() + longSentence.size()});
        CHECK(s.snapshot.level == Level::Full);
        CHECK(s.snapshot.context == lead + longSentence);
        CHECK(sentenceView(s.snapshot) == longSentence);
        const Text plainSentence = L"A fact changed.";
        auto plain = locate(plainSentence, lead + plainSentence,
                            {lead.size(), lead.size() + plainSentence.size()});
        CHECK(plain.snapshot.level == Level::Sentence);
        CHECK(plain.snapshot.context == plainSentence);
    }
    CHECK(manual(L"trying", L"She found his attitude rather trying.").snapshot.mode == Mode::Word);
    {
        // 悬停取词 P2: an explicit mode overrides the classification, never the alignment.
        const auto phrase = locate(L"as it is", L"as it is", Span{0, 8}, false, false, false,
                                   Mode::Phrase);
        CHECK(phrase && phrase.snapshot.mode == Mode::Phrase);
        CHECK(phrase.snapshot.aligned());
        CHECK(phrase.snapshot.selected == L"as it is");
        CHECK(phrase.snapshot.span == Span{0, 8});
        // Without the override nothing changes: "as it is" still reads as a sentence.
        CHECK(classify(L"as it is") == Mode::Sentence);
        CHECK(locate(L"as it is", L"as it is", Span{0, 8}).snapshot.mode == Mode::Sentence);
        // A phrase inside a sentence keeps its own span and the sentence around it.
        const Text sentence = L"He took it for granted.";
        const size_t at = sentence.find(L"for granted");
        const Span span{at, at + 11};
        const auto located = locate(sentence.substr(at, 11), sentence, span, false, false, true,
                                   Mode::Phrase);
        CHECK(located && located.snapshot.mode == Mode::Phrase);
        CHECK(located.snapshot.selected == L"for granted");
        CHECK(located.snapshot.span == span);
        CHECK(located.snapshot.context == sentence);
        CHECK(located.snapshot.level == Level::Sentence);
        CHECK(located.snapshot.aligned());
    }
    CHECK(classify(L"can't") == Mode::Word);
    CHECK(classify(L"self-aware") == Mode::Word);
    CHECK(classify(L"U.S.") == Mode::Word);
    CHECK(classify(L"新柏拉图主义") == Mode::Word);
    CHECK(classify(L"他今天没来，因为下雨了。") == Mode::Sentence);
    CHECK(classify(L"“真的？”") == Mode::Sentence);
    CHECK(classify(L"加油！") == Mode::Sentence);
    CHECK(classify(L"Really?") == Mode::Word);
    CHECK(classify(L"for granted") == Mode::Phrase);
    CHECK(classify(L"“How thoughtful,”") == Mode::Phrase);
    CHECK(classify(L"She saw him duck") == Mode::Sentence);
    CHECK(classify(L"The proposal that the reviewers had rejected was adopted") == Mode::Sentence);
    CHECK(classify(L"Wait here!") == Mode::Sentence);
    CHECK(classify(L"He came; she left") == Mode::Sentence);
    CHECK(manual(L"granted", L"He took her silence for granted.").snapshot.span == Span{24,31});
    const auto repeated = manual(L"form", L"A form came form here.", Span{12,16});
    const auto fixed = revise(repeated.snapshot, L"  from  ", true);
    CHECK(fixed && fixed.snapshot.aligned() && fixed.snapshot.context == L"A form came from here.");
    CHECK(revise(repeated.snapshot, L"come from", true).snapshot.mode == Mode::Phrase);
    CHECK(revise(repeated.snapshot, L"中文", true).snapshot.level == Level::None);
    CHECK(revise(repeated.snapshot, L"other", false).snapshot.context == L"other");
    CHECK(revise(repeated.snapshot, L"  ", true).issue == Issue::Empty);
    CHECK(revise(repeated.snapshot, Text(1025, L'x'), false).issue == Issue::TooLong);
    CHECK(unsafeDocument({50026, 50030}));
    CHECK(unsafeDocument({50030, 50030, 0, 1, true}));
    CHECK(!unsafeDocument({50030, 50030}));
    CHECK(!unsafeDocument({50004, 50004}));
    CHECK(describe(Issue::Unsupported).find(L"输入") != View::npos);
    CHECK(describe(Issue::UntrustedDocument).find(L"粘贴") != View::npos);
    std::cout << checks << " selection checks passed\n";
}
