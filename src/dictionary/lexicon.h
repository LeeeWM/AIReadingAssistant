#pragma once
#include "core/selection.h"
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace reader::dictionary {
// Offline dictionary data is user-supplied so the repository never bundles an
// unlicensed lexicon. Metadata records where the file came from and its license.
struct Metadata {
    std::string name, version, license, source;
};
struct Sense {
    std::string partOfSpeech, definition, chinese;
};
struct Lookup {
    bool found{};
    std::string lemma, matchedForm;
    std::vector<std::string> ipa;
    std::vector<Sense> senses;
    std::vector<std::string> collocations;
};

// JSON schema (UTF-8):
// { "meta": { "name","version","license","source" },
//   "entries": { "try": { "pos":"v.", "zh":"尝试", "definition":"...", "ipa":["traɪ"],
//                        "forms":["tried","tries","trying"], "collocations":["try to do"] },
//                "bank": [ { ...sense 1... }, { ...sense 2... } ] } }
// A headword value may be one object or an array of senses. All matching senses and
// pronunciations are returned; callers must not present an arbitrary single reading.
class Lexicon {
public:
    bool loadFile(const Text& path, std::string* error = nullptr);
    bool loadJson(std::string_view json, std::string* error = nullptr);
    Lookup lookup(View text) const;
    // Whether `text` is a headword or one of the recorded forms. O(1) through the hash index
    // built while loading; a dictionary that never loaded simply knows nothing.
    bool knows(View text) const;
    const Metadata& metadata() const { return meta_; }
    size_t size() const; // number of distinct headwords
private:
    struct Record {
        std::string key, partOfSpeech, definition, chinese;
        std::vector<std::string> ipa, forms, collocations;
    };
    Metadata meta_;
    std::vector<Record> entries_;
    std::unordered_set<std::string> known_; // lowercased headwords and forms of entries_
};

// One-line dictionary hint for the popup. Empty when !found (no-dictionary degradation).
std::string formatBriefUtf8(const Lookup& lookup);
Text formatBrief(const Lookup& lookup);
} // namespace reader::dictionary
