#pragma once
#include "core/selection.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace reader::dictionary {
// The two 欧路词典 (Eudic) books this app shows as its second answer area. Everything is
// read from an offline SQLite index that tools/import_eudic_dicts.py builds out of the books
// the user already installed; nothing is bundled with the repository and nothing goes online.
enum class EudicSource { Etymology = 0, Comprehensive = 1 };
constexpr int kEudicSourceCount = 2;

// Name the popup prints above a book's text (also stored in the index).
const char* eudicSourceKey(EudicSource source);          // "etymology" / "comprehensive"
std::wstring eudicSourceLabel(EudicSource source);       // 优词英语词源词典 / 英汉大词典（第2版）

struct EudicEntry {
    bool found{};
    std::string title;      // book name, e.g. 英汉大词典（第2版）
    std::string headword;   // as printed in the book (differs from the query for an inflection)
    std::string ipa;        // "/ˌkɒntrɪˈbjuːʃən/" or empty
    std::string body;       // rich text markup, cleaned by the import tool (see richtext.h)
};

struct EudicLookup {
    EudicEntry entry[kEudicSourceCount];
    bool found() const {
        for (const auto& e : entry)
            if (e.found) return true;
        return false;
    }
    const EudicEntry& operator[](EudicSource source) const { return entry[int(source)]; }
    EudicEntry& operator[](EudicSource source) { return entry[int(source)]; }
    // Every distinct IPA of the two books, for the popup title row.
    std::vector<std::string> ipa() const;
};

// 英式 / 美式 音标 of a headword. Both strings keep the slashes the book prints
// ("/ɡrɑːnt/"); a side the book does not distinguish stays empty.
struct PhoneticPair {
    bool found{};
    std::string uk, us;
};
// Fallback when the phonetics book has no row: 英汉大词典 prints one transcription per
// headword and writes the American reading after ';' ("/ɡrɑːnt; ɡrænt/"); a single reading
// applies to both accents. Slashes are normalised back around each side.
PhoneticPair splitIpaPair(const std::string& ipa);

// Lookup key: lowercase ASCII, blanks and punctuation removed. tools/import_eudic_dicts.py's
// normalize_headword() is the same rule on the writing side, so both can never disagree.
std::string normalizeKey(View word);
// Keys tried for a selected word, most specific first: the word itself, then the inflections
// an English text throws at a dictionary (granted -> grant, tries -> try, ducks -> duck).
std::vector<std::string> lookupCandidates(View word);

// Read-only reader over `%APPDATA%\ReadingAssistant\eudic-dicts.db` (or the file named by
// READING_ASSISTANT_EUDIC_DB). A missing file, an unreadable file, an index written by an
// older schema (bodies without the book's layout) or a query on a closed index degrades to
// "not found": the popup simply shows no dictionary area.
class EudicIndex {
public:
    EudicIndex();
    ~EudicIndex();
    EudicIndex(const EudicIndex&) = delete;
    EudicIndex& operator=(const EudicIndex&) = delete;

    static Text defaultPath();
    bool open(const Text& path, std::string* error = nullptr);
    void close();
    bool loaded() const;
    const Text& path() const { return path_; }
    // Number of indexed entries of one book (0 when the index is closed).
    int entryCount(EudicSource source) const;
    // Cached lookup (the popup asks again every time the answer grows).
    EudicLookup lookup(View word);
    // Whether the index holds any entry for this key (phrase probing only asks for existence,
    // so it never reads a body). Own small cache; false while the index is closed.
    bool knows(View word);
    // 英式 / 美式 音标 pairs from the optional `phonetics` table (OALD-style book); tries the
    // same inflection candidates as lookup(). An index built before that table existed or a
    // headword the book lacks answers found=false and the caller falls back to splitIpaPair.
    PhoneticPair phonetics(View word);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Text path_;
};
} // namespace reader::dictionary
