#include "check.h"
#include "dictionary/eudic.h"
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
bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}
} // namespace

// The fixture (tests/fixtures/eudic-sample.db, built by tools/make_eudic_fixture.py) carries
// invented entries with the schema tools/import_eudic_dicts.py writes. No real dictionary text
// is ever needed by the tests.
int main() {
    // ---- lookup key: the same rule the importer applies ----
    CHECK(normalizeKey(L"contribution") == "contribution");
    CHECK(normalizeKey(L"Contribution") == "contribution");
    CHECK(normalizeKey(L"  Take for Granted. ") == "takeforgranted");
    CHECK(normalizeKey(L"grant-aided") == "grantaided");
    CHECK(normalizeKey(L"Grundrisse") == "grundrisse");
    CHECK(normalizeKey(L"O'Brien") == "obrien");
    CHECK(normalizeKey(L"") == "");
    CHECK(normalizeKey(L"   ") == "");

    // ---- candidates: inflections an English text throws at a dictionary ----
    CHECK(holds(lookupCandidates(L"granted"), "grant"));
    CHECK(holds(lookupCandidates(L"granted"), "granted"));      // the word itself comes first
    CHECK(lookupCandidates(L"granted").front() == "granted");
    CHECK(holds(lookupCandidates(L"trying"), "try"));
    CHECK(holds(lookupCandidates(L"ducks"), "duck"));
    CHECK(holds(lookupCandidates(L"tries"), "try"));
    CHECK(holds(lookupCandidates(L"carried"), "carry"));
    CHECK(holds(lookupCandidates(L"running"), "runn"));
    CHECK(holds(lookupCandidates(L"running"), "runn"));         // doubled consonant kept
    CHECK(holds(lookupCandidates(L"quickly"), "quick"));
    CHECK(lookupCandidates(L"duck").size() == 1);               // nothing to strip
    CHECK(lookupCandidates(L"").empty());

    // ---- book identity ----
    CHECK(std::string(eudicSourceKey(EudicSource::Etymology)) == "etymology");
    CHECK(std::string(eudicSourceKey(EudicSource::Comprehensive)) == "comprehensive");
    CHECK(eudicSourceLabel(EudicSource::Etymology) == L"优词英语词源词典");
    CHECK(eudicSourceLabel(EudicSource::Comprehensive) == L"英汉大词典（第2版）");

    // ---- a missing index degrades to "not found" instead of failing ----
    {
        EudicIndex index;
        CHECK(!index.loaded());
        CHECK(index.entryCount(EudicSource::Etymology) == 0);
        CHECK(!index.lookup(L"trying").found());
        std::string error;
        CHECK(!index.open(L"tests/fixtures/definitely-not-there.db", &error));
        CHECK(!error.empty());
        CHECK(!index.loaded());
        CHECK(!index.lookup(L"trying").found());
    }

    // ---- the fixture index ----
    EudicIndex index;
    std::string error;
    CHECK(index.open(L"tests/fixtures/eudic-sample.db", &error));
    CHECK(index.loaded());
    CHECK(index.entryCount(EudicSource::Etymology) == 4);
    CHECK(index.entryCount(EudicSource::Comprehensive) == 6);

    {
        // Both books answer, and the IPA comes from the comprehensive one.
        const EudicLookup hit = index.lookup(L"trying");
        CHECK(hit.found());
        CHECK(hit[EudicSource::Etymology].found);
        CHECK(hit[EudicSource::Etymology].title == "优词英语词源词典");
        CHECK(contains(hit[EudicSource::Etymology].body, "词根词缀"));
        CHECK(contains(hit[EudicSource::Etymology].body, "测试用"));
        CHECK(hit[EudicSource::Comprehensive].found);
        CHECK(hit[EudicSource::Comprehensive].title == "英汉大词典（第2版）");
        CHECK(hit[EudicSource::Comprehensive].headword == "trying");
        CHECK(hit[EudicSource::Comprehensive].ipa == "/ˈtraɪɪŋ/");
        CHECK(contains(hit[EudicSource::Comprehensive].body, "测试释义一"));
        const std::vector<std::string> ipa = hit.ipa();
        CHECK(ipa.size() == 1 && ipa[0] == "/ˈtraɪɪŋ/");
        CHECK(hit[EudicSource::Etymology].ipa.empty());   // 优词 词源 has no transcription
    }
    {
        // Case does not matter: the lookup key is normalised on both sides.
        const EudicLookup upper = index.lookup(L"Trying");
        CHECK(upper.found() && upper[EudicSource::Comprehensive].ipa == "/ˈtraɪɪŋ/");
        // "Duck" is also a headword; the exact spelling wins over the all-lowercase one, and
        // the longest body wins among equals.
        const EudicLookup duck = index.lookup(L"duck");
        CHECK(duck[EudicSource::Comprehensive].found);
        CHECK(duck[EudicSource::Comprehensive].headword == "duck");
        CHECK(contains(duck[EudicSource::Comprehensive].body, "鸭子"));
        const EudicLookup duckUpper = index.lookup(L"Duck");
        CHECK(duckUpper[EudicSource::Comprehensive].headword == "Duck");
        CHECK(contains(duckUpper[EudicSource::Comprehensive].body, "专有名词"));
    }
    {
        // An inflected form falls back to its headword and keeps the book's own spelling.
        const EudicLookup granted = index.lookup(L"granted");
        CHECK(granted[EudicSource::Comprehensive].found);
        CHECK(granted[EudicSource::Comprehensive].headword == "grant");
        CHECK(granted[EudicSource::Etymology].headword == "grant");
        CHECK(granted[EudicSource::Comprehensive].ipa == "/ɡrɑːnt/");
        const EudicLookup plural = index.lookup(L"ducks");
        CHECK(plural[EudicSource::Comprehensive].headword == "duck");
        const EudicLookup phrase = index.lookup(L"take for granted");
        CHECK(phrase[EudicSource::Comprehensive].headword == "take for granted");
        CHECK(contains(phrase[EudicSource::Comprehensive].body, "视为理所当然"));
        const EudicLookup phrasePunct = index.lookup(L"Take for Granted.");
        CHECK(phrasePunct[EudicSource::Comprehensive].headword == "take for granted");
    }
    {
        // Nothing known: an empty answer, never an exception, and the cache keeps it empty.
        const EudicLookup miss = index.lookup(L"posthumous");
        CHECK(!miss.found());
        CHECK(miss.ipa().empty());
        CHECK(!miss[EudicSource::Etymology].found);
        CHECK(!miss[EudicSource::Comprehensive].found);
        CHECK(!index.lookup(L"").found());
        // The same question twice comes from the cache and still answers the same.
        CHECK(index.lookup(L"trying")[EudicSource::Comprehensive].ipa == "/ˈtraɪɪŋ/");
    }
    index.close();
    CHECK(!index.loaded());
    CHECK(!index.lookup(L"trying").found());

    std::cout << checks << " eudic checks passed\n";
    return 0;
}
