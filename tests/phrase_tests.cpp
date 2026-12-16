#include "check.h"
#include "capture/hover.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include "dictionary/phrase.h"
#include <optional>
#include <string>
#include <vector>

using namespace reader;
using namespace reader::dictionary;

namespace {
bool holds(const std::vector<std::string>& items, const char* value) {
    for (const auto& item : items)
        if (item == value) return true;
    return false;
}
// The word under `offset`, the same span the hover hotkey would read. A missing word comes
// back as an empty span, which no window and no phrase can be built from.
Span wordAt(View text, size_t offset) {
    const auto span = hoverWordAt(text, offset);
    return span ? *span : Span{};
}
View sliceOf(View text, Span span) { return text.substr(span.start, span.end - span.start); }
} // namespace

int main() {
    Lexicon phrases;
    std::string error;
    CHECK(phrases.loadFile(L"tests/fixtures/dictionary-phrases.json", &error));
    CHECK(error.empty());
    PhraseProbe probe{&phrases, nullptr};

    // ---- the longest phrase wins: "take for granted" beats "for granted" ----
    {
        const Text sentence = L"We take for granted that the sun rises.";
        const auto word = hoverWordAt(sentence, sentence.find(L"granted"));
        CHECK(word.has_value());
        const auto span = phraseSpanAt(sentence, *word, probe);
        CHECK(span.has_value());
        CHECK(sliceOf(sentence, *span) == L"take for granted");
        CHECK(span->start == sentence.find(L"take"));
        CHECK(span->start <= word->start && word->end <= span->end);   // the hover stays inside
        // Hovering the middle word of the same phrase lands on the same span.
        const auto middle = phraseSpanAt(sentence, wordAt(sentence, sentence.find(L"for")), probe);
        CHECK(middle.has_value() && sliceOf(sentence, *middle) == L"take for granted");
    }
    // ---- without the longer entry only the two-word phrase is left ----
    {
        const Text sentence = L"He took her silence for granted.";
        const auto span = phraseSpanAt(sentence, wordAt(sentence, sentence.find(L"granted")), probe);
        CHECK(span.has_value());
        CHECK(sliceOf(sentence, *span) == L"for granted");
        CHECK(span->start == sentence.find(L"for"));
    }
    // ---- nothing known: no span at all, never a shortened or invented phrase ----
    {
        const Text sentence = L"She bought a red car.";
        CHECK(!phraseSpanAt(sentence, wordAt(sentence, sentence.find(L"car")), probe).has_value());
        // Neighbors that are known words do not make an unknown window a phrase.
        const Text partial = L"He took it for granted and left.";
        CHECK(!phraseSpanAt(partial, wordAt(partial, partial.find(L"took")), probe).has_value());
        CHECK(!phraseSpanAt(partial, wordAt(partial, partial.find(L"left")), probe).has_value());
    }
    // ---- repeated words keep their own alignment ----
    {
        const Text twice = L"He took it for granted. She takes it for granted too.";
        const size_t first = twice.find(L"granted");
        const size_t second = twice.find(L"granted", first + 1);
        const auto a = phraseSpanAt(twice, wordAt(twice, first), probe);
        const auto b = phraseSpanAt(twice, wordAt(twice, second), probe);
        CHECK(a.has_value() && b.has_value());
        CHECK(sliceOf(twice, *a) == L"for granted" && sliceOf(twice, *b) == L"for granted");
        CHECK(a->start == twice.find(L"for granted"));
        CHECK(b->start == twice.find(L"for granted", first));
        CHECK(a->start != b->start);
    }
    // ---- an inflected hovered word falls back to the headword it can reach ----
    {
        const Text sentence = L"She takes for granted that he agrees.";
        const auto span = phraseSpanAt(sentence, wordAt(sentence, sentence.find(L"takes")), probe);
        CHECK(span.has_value());
        // The answer is the text as written: the headword is never substituted into it.
        CHECK(sliceOf(sentence, *span) == L"takes for granted");
        CHECK(span->start == sentence.find(L"takes"));
    }
    // ---- an absent dictionary degrades to the word, silently ----
    {
        const Text sentence = L"He took her silence for granted.";
        const Span word = wordAt(sentence, sentence.find(L"granted"));
        CHECK(!phraseSpanAt(sentence, word, PhraseProbe{}).has_value());
        Lexicon never;
        PhraseProbe missing{&never, nullptr};
        CHECK(!phraseSpanAt(sentence, word, missing).has_value());
        EudicIndex closed;
        PhraseProbe closedIndex{nullptr, &closed};
        CHECK(!phraseSpanAt(sentence, word, closedIndex).has_value());
        CHECK(!closed.knows(L"granted"));
    }
    // ---- the 欧路 index answers through the same probe ----
    {
        EudicIndex index;
        std::string eudicError;
        CHECK(index.open(L"tests/fixtures/eudic-sample.db", &eudicError));
        PhraseProbe eudicOnly{nullptr, &index};
        const Text sentence = L"You must not take for granted what you have.";
        const auto span = phraseSpanAt(sentence, wordAt(sentence, sentence.find(L"granted")),
                                       eudicOnly);
        CHECK(span.has_value());
        CHECK(sliceOf(sentence, *span) == L"take for granted");
        // The same inflection fallback applies to the index.
        const Text inflected = L"She takes for granted what she has.";
        const auto fallback = phraseSpanAt(inflected, wordAt(inflected, inflected.find(L"takes")),
                                           eudicOnly);
        CHECK(fallback.has_value());
        CHECK(sliceOf(inflected, *fallback) == L"takes for granted");
        // The fixture carries no such phrase: the index never guesses.
        const Text nowhere = L"She bought a red car.";
        CHECK(!phraseSpanAt(nowhere, wordAt(nowhere, nowhere.find(L"car")), eudicOnly).has_value());
        index.close();
    }
    // ---- candidate keys: both dictionary spellings, case and blanks folded ----
    {
        const Text phrase = L"Take for Granted";
        const auto keys = phraseKeys(phrase, Span{0, phrase.size()});
        CHECK(holds(keys, "take for granted"));
        CHECK(holds(keys, "takeforgranted"));   // the form the 欧路 index is keyed by
        CHECK(keys.size() <= 16);
        CHECK(phraseKeys(L"granted", Span{0, 7}).empty());   // a single word is no phrase
    }
    // ---- windows: at most maxPhraseWords words, broken by punctuation and line breaks ----
    {
        const Text run = L"one two three four five six";
        const auto windows = phraseWindows(run, wordAt(run, 0));
        CHECK(windows.size() == 3);
        CHECK(windows[0] == (Span{0, 18}));   // one two three four
        CHECK(windows[1] == (Span{0, 13}));   // one two three
        CHECK(windows[2] == (Span{0, 7}));    // one two
        // A word in the middle of the run: longer windows first, then by start index.
        const auto middle = phraseWindows(run, wordAt(run, run.find(L"three")));
        CHECK(middle.size() == 8);
        CHECK(middle[0] == (Span{0, 18}));   // one two three four
        CHECK(middle[1] == (Span{4, 23}));   // two three four five
        CHECK(middle[2] == (Span{8, 27}));   // three four five six
        CHECK(phraseWindows(run, wordAt(run, 0), 1).empty());   // two words is the minimum
        CHECK(phraseWindows(run, wordAt(run, 0), 2).size() == 1);

        const Text commas = L"take, for granted";
        const auto afterComma = phraseWindows(commas, wordAt(commas, commas.find(L"granted")));
        CHECK(afterComma.size() == 1);
        CHECK(afterComma[0] == (Span{6, 17}));   // for granted, never across the comma

        const Text lines = L"take\nfor granted";
        const auto afterBreak = phraseWindows(lines, wordAt(lines, lines.find(L"granted")));
        CHECK(afterBreak.size() == 1);
        CHECK(afterBreak[0] == (Span{5, 16}));
    }
    // ---- tokens: hyphenated and apostrophe words are one word each ----
    {
        const Text hyphen = L"a self-aware reader";
        const auto tokens = phraseTokens(hyphen, Span{0, hyphen.size()});
        CHECK(tokens.size() == 3);
        CHECK(tokens[1] == L"self-aware");
        const auto windows = phraseWindows(hyphen, wordAt(hyphen, 5));
        CHECK(windows.size() == 3);
        CHECK(windows[0] == (Span{0, hyphen.size()}));
        CHECK(windows[1] == (Span{0, 12}));              // a self-aware
        CHECK(windows[2] == (Span{2, hyphen.size()}));   // self-aware reader

        const Text apostrophe = L"don't take";
        const auto words = phraseTokens(apostrophe, Span{0, apostrophe.size()});
        CHECK(words.size() == 2);
        CHECK(words[0] == L"don't");
    }
    // ---- out-of-range input is rejected instead of clamped ----
    {
        const Text run = L"one two three";
        CHECK(phraseWindows(run, Span{5, 3}).empty());
        CHECK(phraseWindows(run, Span{0, 999}).empty());
        CHECK(phraseWindows(run, Span{0, 0}).empty());
        CHECK(phraseWindows(L"   ", Span{0, 0}).empty());
        CHECK(phraseWindows(L"", Span{0, 0}).empty());
        CHECK(phraseTokens(run, Span{4, 999}).empty());
        CHECK(phraseTokens(run, Span{2, 2}).empty());
        CHECK(!phraseSpanAt(run, Span{0, 999}, probe).has_value());
        // The dictionaries know these words, but a span that is not a word is not expanded.
        const Text sentence = L"take for granted";
        CHECK(!phraseSpanAt(sentence, Span{2, 5}, probe).has_value());   // "ke fo"
    }

    std::cout << checks << " phrase checks passed\n";
    return 0;
}
