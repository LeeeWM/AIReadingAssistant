#pragma once
#include "core/selection.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include <optional>
#include <string>
#include <vector>

namespace reader::dictionary {
// 悬停取词 P2: grow a hovered word into the longest phrase the dictionaries know
// ("for granted" / "take for granted"), falling back to the word itself when nothing matches.
// Both sources are optional: a null pointer (or a dictionary that never loaded) simply does
// not answer, so the feature degrades to the plain word snapshot without any error.
struct PhraseProbe {
    const Lexicon* lexicon{};
    EudicIndex* eudic{};
    // Whether either dictionary holds an entry for this exact slice (in-memory first: it is a
    // hash lookup, the SQLite index answers through its own small cache).
    bool hit(View slice) const;
};

// Candidate keys of one window: ASCII-lowercase words joined by single spaces, the form
// Lexicon headwords use, plus the normalizeKey form the 欧路 index is keyed by. Inflections
// are only folded in for the last word (and, inside phraseSpanAt, for the hovered one), and a
// window never spends more than a handful of keys.
std::vector<std::string> phraseKeys(View context, Span window);

// Longest dictionary phrase that contains `word`, as a span of `context`, or nullopt.
// `maxWords` bounds the window length (see phraseWindows). Nothing is invented: every word of
// the answer is the text as written, never an ellipsis or a substituted lemma.
std::optional<Span> phraseSpanAt(View context, Span word, const PhraseProbe& probe,
                                int maxWords = maxPhraseWords);
} // namespace reader::dictionary
