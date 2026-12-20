#include "check.h"
#include "dictionary/eudic.h"
#include "dictionary/richtext.h"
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
std::string joined(const std::vector<RichBlock>& blocks) {
    std::string out;
    for (const auto& block : blocks) {
        for (const auto& run : block.runs) out += utf8(run.text);
        out += "\n";
    }
    return out;
}
// A measuring function that needs no device context: one unit per character.
RichMeasure perChar(int unit) {
    return [unit](const RichRun&, std::wstring_view text) { return int(text.size()) * unit; };
}
std::wstring lineText(const RichLine& line) {
    std::wstring out;
    for (const auto& run : line.runs) out += run.text;
    return out;
}
const RichRun* firstRun(const RichBlock& block) {
    return block.runs.empty() ? nullptr : &block.runs.front();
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
    // ---- an index written by an older importer (schema 1, plain text bodies) is refused:
    //      the popup then shows no 词典 area and the log names the rebuild ----
    {
        EudicIndex legacy;
        std::string error;
        CHECK(!legacy.open(L"tests/fixtures/eudic-legacy-schema.db", &error));
        CHECK(!legacy.loaded());
        CHECK(contains(error, "schema"));
        CHECK(contains(error, "1"));
        CHECK(contains(error, "import_eudic_dicts.py"));
        CHECK(!legacy.lookup(L"trying").found());
        CHECK(legacy.entryCount(EudicSource::Comprehensive) == 0);
        // The same entries with schema 2 open: only the schema version decides.
        CHECK(legacy.open(L"tests/fixtures/eudic-sample.db", &error));
        CHECK(legacy.loaded());
        legacy.close();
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
        CHECK(contains(hit[EudicSource::Etymology].body, "测试释义一"));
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
    // ---- rich text: the book's own blocks become the popup's drawing model ----
    {
        const EudicLookup hit = index.lookup(L"trying");
        // 英汉大词典: headword + IPA, part of speech, sense, example, derivative.
        const auto blocks = parseRichBody(hit[EudicSource::Comprehensive].body);
        CHECK(blocks.size() == 5);
        CHECK(blocks[0].kind == RichKind::Head);
        CHECK(blocks[0].runs.size() == 3);                          // word, gap, IPA
        CHECK(blocks[0].runs[0].text == L"trying" && blocks[0].runs[0].bold);
        CHECK(blocks[0].runs[1].text == L" " && !blocks[0].runs[1].bold);
        CHECK(blocks[0].runs[2].text == L"/ˈtraɪɪŋ/" &&
              blocks[0].runs[2].tone == RichTone::Muted);
        CHECK(blocks[1].kind == RichKind::Pos);
        CHECK(blocks[1].runs.size() == 1 && blocks[1].runs[0].text == L"a.");
        CHECK(blocks[1].runs[0].tone == RichTone::Pos);
        CHECK(blocks[2].kind == RichKind::Sense && blocks[2].level == 0);
        CHECK(blocks[2].number.empty());
        CHECK(blocks[3].kind == RichKind::Example && blocks[3].level == 1);
        CHECK(blocks[3].runs.size() == 2);
        CHECK(blocks[3].runs[0].bold == false && blocks[3].runs[0].italic);
        CHECK(blocks[3].runs[0].tone == RichTone::Muted);          // the English example
        CHECK(blocks[3].runs[1].tone == RichTone::Ink);            // its translation
        CHECK(blocks[3].runs[1].italic == false);
        CHECK(blocks[4].kind == RichKind::Deriv);
        CHECK(blocks[4].runs.size() == 3);                         // lemma, gap, a.
        CHECK(blocks[4].runs[0].bold && blocks[4].runs[0].text == L"tryingness");
        CHECK(blocks[4].runs[2].tone == RichTone::Pos);

        // 优词: numbered senses and a bold root label, kept apart as blocks.
        const auto etymology = parseRichBody(hit[EudicSource::Etymology].body);
        CHECK(etymology.size() == 3);
        CHECK(etymology[0].kind == RichKind::Head);
        CHECK(etymology[1].kind == RichKind::Sense);
        CHECK(etymology[1].number == L"1");
        CHECK(richBlockText(etymology[1]) == L"1 测试释义一（自造）");
        CHECK(etymology[2].kind == RichKind::Etym);
        CHECK(etymology[2].runs[0].bold);
        CHECK(etymology[2].runs[0].text == L"词根词缀：");
        CHECK(etymology[2].runs[1].text.find(L"tri-") == 0);

        // duck: two parts of speech and a phrase whose definition is indented below it.
        const auto duck = parseRichBody(index.lookup(L"duck")[EudicSource::Comprehensive].body);
        int pos = 0, phrase = 0, nested = 0;
        RichKind previous = RichKind::Plain;
        for (const auto& block : duck) {
            if (block.kind == RichKind::Pos) ++pos;
            if (block.kind == RichKind::Phrase) { ++phrase; previous = block.kind; continue; }
            if (previous == RichKind::Phrase && block.level == 1) ++nested;
            previous = block.kind;
        }
        CHECK(pos == 2);          // n. and vi.
        CHECK(phrase == 1);       // duck out
        CHECK(nested == 1);       // its definition sits one level in
    }

    // ---- parsing never loses text: unknown tags, entities, plain text, stray markup ----
    {
        // Entities and an unknown element: the tag goes, the text stays.
        const auto blocks =
            parseRichBody("<div class=\"sense\">a &amp; b &lt;c&gt; <foo>d</foo> &nbsp;e</div>");
        CHECK(blocks.size() == 1 && blocks[0].kind == RichKind::Sense);
        CHECK(richBlockText(blocks[0]) == L"a & b <c> d e");

        // A body with no markup at all: one plain block per line, nothing dropped.
        const auto plain = parseRichBody("first line\nsecond line\n\nthird line");
        CHECK(plain.size() == 3);
        CHECK(plain[0].kind == RichKind::Plain);
        CHECK(plain[0].runs.size() == 1 && plain[0].runs[0].text == L"first line");
        CHECK(plain[1].runs[0].text == L"second line");
        CHECK(plain[2].runs[0].text == L"third line");

        // <br> ends a line, the block it is in continues, and a < in running text
        // ("出自<圣经>") is text, not a tag.
        const auto broken = parseRichBody("<div class=\"sense\">one<br>two</div>出自<圣经>的说法");
        CHECK(broken.size() == 3);
        CHECK(richBlockText(broken[0]) == L"one");
        CHECK(broken[1].kind == RichKind::Sense);          // the block goes on after the <br>
        CHECK(richBlockText(broken[1]) == L"two");
        CHECK(broken[2].kind == RichKind::Plain);
        CHECK(richBlockText(broken[2]) == L"出自<圣经>的说法");
        CHECK(parseRichBody("").empty());
        // Nesting and an unknown class degrade to the block's default style.
        const auto odd = parseRichBody("<div class=\"weird\"><b>bold <i>both</i></b></div>");
        CHECK(odd.size() == 1 && odd[0].kind == RichKind::Plain);
        CHECK(odd[0].runs.size() == 2);
        CHECK(firstRun(odd[0]) != nullptr && firstRun(odd[0])->bold);
        CHECK(odd[0].runs[1].bold && odd[0].runs[1].italic && odd[0].runs[1].text == L"both");
    }

    // ---- wrapping: indentation comes from the popup, the line breaks come from here ----
    {
        RichBlock block;
        block.kind = RichKind::Sense;
        block.runs.push_back({L"hello world foo", false, false, RichTone::Ink});
        // 10 px per character: 150 px fits exactly "hello world foo" (15 chars).
        auto lines = wrapRich(block, 150, perChar(10));
        CHECK(lines.size() == 1);
        CHECK(lineText(lines[0]) == L"hello world foo");
        // 100 px: "hello" + " world" = 11 chars (110) does not fit, so "hello" alone.
        lines = wrapRich(block, 100, perChar(10));
        CHECK(lines.size() >= 2);
        CHECK(lineText(lines[0]) == L"hello");
        CHECK(lineText(lines[1]) == L"world foo");
        for (const auto& line : lines) {
            CHECK(!line.runs.empty());
            CHECK(line.runs.front().text.front() != L' ');       // never starts with a blank
            CHECK(line.runs.back().text.back() != L' ');         // never ends with one
        }
        // Runs keep their own style on one line and across a line break.
        RichBlock styled;
        styled.kind = RichKind::Example;
        styled.runs.push_back({L"English example ", false, true, RichTone::Muted});
        styled.runs.push_back({L"中文译文", false, false, RichTone::Ink});
        const auto wide = wrapRich(styled, 200, perChar(10));
        CHECK(wide.size() == 1);
        CHECK(wide[0].runs.size() == 2);
        CHECK(wide[0].runs[0].tone == RichTone::Muted && wide[0].runs[0].italic);
        CHECK(wide[0].runs[1].tone == RichTone::Ink && !wide[0].runs[1].italic);
        CHECK(lineText(wide[0]) == L"English example 中文译文");
        const auto mixed = wrapRich(styled, 85, perChar(10));
        CHECK(mixed.size() == 3);
        CHECK(lineText(mixed[0]) == L"English");
        CHECK(lineText(mixed[1]) == L"example");
        CHECK(lineText(mixed[2]) == L"中文译文");
        CHECK(mixed[2].runs[0].tone == RichTone::Ink && !mixed[2].runs[0].italic);
        // Some records omit the space between the italic phrase and its translation.
        // Introduce one measured gap, or wrap the translation as a whole if it would split.
        styled.runs[0].text = L"for granted";
        styled.runs[1].text = L"理所当然";
        auto together = wrapRich(styled, 160, perChar(10));
        CHECK(together.size() == 1 && lineText(together.front()) == L"for granted 理所当然");
        auto separate = wrapRich(styled, 150, perChar(10));
        CHECK(separate.size() == 2 && lineText(separate.front()) == L"for granted");
        CHECK(lineText(separate.back()) == L"理所当然");
        CHECK(!separate.back().runs.front().italic && separate.back().runs.front().tone == RichTone::Ink);
        CHECK(styled.runs[0].text == L"for granted");  // source data is untouched
        // CJK breaks between characters, and never in front of closing punctuation.
        RichBlock cjk;
        cjk.kind = RichKind::Sense;
        cjk.runs.push_back({L"第一项，第二项。", false, false, RichTone::Ink});
        const auto cjkLines = wrapRich(cjk, 30, perChar(10));
        CHECK(cjkLines.size() == 3);
        std::wstring reflowed;
        for (const auto& line : cjkLines) {
            reflowed += lineText(line);
            const std::wstring text = lineText(line);
            CHECK(text.front() != L'，' && text.front() != L'。');   // no orphan punctuation
            CHECK(text.size() <= 3);                                // 30 px / 10 px per character
        }
        CHECK(reflowed == L"第一项，第二项。");                    // nothing lost, nothing added
        CHECK(wrapRich(cjk, 0, perChar(10)).size() > 1);         // a degenerate width never loops
        RichBlock empty;
        CHECK(wrapRich(empty, 100, perChar(10)).empty());
    }

    // ---- 英式 / 美式 音标: the phonetics table first, splitIpaPair as the fallback ----
    {
        const PhoneticPair trying = index.phonetics(L"trying");
        CHECK(trying.found && trying.uk == "/ˈtraɪɪŋ/" && trying.us == "/ˈtraɪɪŋ/");
        // Inflections reach the headword row (granted -> grant), as the entry lookup does.
        const PhoneticPair granted = index.phonetics(L"granted");
        CHECK(granted.found && granted.uk == "/ɡrɑːnt/" && granted.us == "/ɡrænt/");
        const PhoneticPair upper = index.phonetics(L"GRANT");
        CHECK(upper.found && upper.uk == "/ɡrɑːnt/");
        const PhoneticPair contribution = index.phonetics(L"contribution");
        CHECK(contribution.found && contribution.uk == "/ˌkɒntrɪˈbjuːʃən/" &&
              contribution.us == "/ˌkɑːntrɪˈbjuːʃən/");
        // A phrase without a phonetics row answers found=false: the caller falls back.
        CHECK(!index.phonetics(L"take for granted").found);
        CHECK(!index.phonetics(L"").found);

        // 英汉大词典's single field: British first, American after ';'; one reading = both.
        const PhoneticPair split = splitIpaPair("/ɡrɑːnt; ɡrænt/");
        CHECK(split.found && split.uk == "/ɡrɑːnt/" && split.us == "/ɡrænt/");
        const PhoneticPair variants =
            splitIpaPair("/ˈʃedjuːəl, -dʒjuːəl; ˈskedʒuːəl, -dʒʊəl/");
        CHECK(variants.found && variants.uk == "/ˈʃedjuːəl, -dʒjuːəl/" &&
              variants.us == "/ˈskedʒuːəl, -dʒʊəl/");
        const PhoneticPair same = splitIpaPair("/ˈtraɪɪŋ/");
        CHECK(same.found && same.uk == "/ˈtraɪɪŋ/" && same.us == "/ˈtraɪɪŋ/");
        const PhoneticPair bare = splitIpaPair("dʌk");
        CHECK(bare.found && bare.uk == "/dʌk/" && bare.us == "/dʌk/");
        // Old vocabulary rows joined two readings with spaces: only the first one is kept.
        const PhoneticPair legacy = splitIpaPair("/ɪnˈdeləbl/ /ɪnˌdelɪˈbɪlətɪ/");
        CHECK(legacy.found && legacy.uk == "/ɪnˈdeləbl/" && legacy.us == "/ɪnˈdeləbl/");
        const PhoneticPair empty = splitIpaPair("");
        CHECK(!empty.found && empty.uk.empty() && empty.us.empty());
    }

    index.close();
    CHECK(!index.loaded());
    CHECK(!index.lookup(L"trying").found());
    CHECK(!index.phonetics(L"trying").found);

    std::cout << checks << " eudic checks passed\n";
    return 0;
}
