#include "check.h"
#include "core/selection.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include "query/prompt.h"
#include "query/request.h"
#include "storage/learning.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace reader;
using namespace reader::storage;
using namespace reader::dictionary;

int main() {
    // --- Nuance / Concept modes, templates and payloads ---
    {
        CHECK(classify(L"The proposal was adopted.") == Mode::Sentence);
        auto s = manual(L"trying", L"She found his attitude rather trying.");
        Snapshot nuance = s.snapshot;
        nuance.mode = Mode::Nuance;
        auto request = buildPayload(nuance);
        CHECK(request.templateName == "nuance");
        CHECK(request.mode == Mode::Nuance);
        CHECK(request.payload == "原句：She found his attitude rather 【trying】.");
        CHECK(maxTokens(Mode::Nuance) == 256 && maxTokens(Mode::Concept) == 384);
        Snapshot conceptSnap = s.snapshot;
        conceptSnap.mode = Mode::Concept;
        CHECK(buildPayload(conceptSnap).templateName == "concept");

        auto bareSelection = bare(L"validity");
        auto noContext = bareSelection.snapshot;
        noContext.mode = Mode::Nuance;
        CHECK(buildPayload(noContext).templateName == "nuance");
        CHECK(buildPayload(noContext).payload == "无语境，选中内容：validity");
        noContext.mode = Mode::Concept;
        CHECK(buildPayload(noContext).templateName == "concept");

        CHECK(label(Mode::Nuance) == L"细读");
        CHECK(label(Mode::Concept) == L"概念");

        PromptSet set;
        std::string error;
        CHECK(loadPrompts(L"prompts", &set, &error));
        CHECK(!set.nuance.empty() && !set.academic.empty());
        CHECK(systemPrompt(set, "nuance") == set.common + "\n" + set.nuance);
        CHECK(systemPrompt(set, "concept") == set.common + "\n" + set.academic);
        const std::string version = promptVersion(set);
        CHECK(version.size() == 12);
        PromptSet changed = set;
        changed.word += " ";
        CHECK(promptVersion(changed) != version);
        CHECK(systemPrompt(set, "nuance").find("剧透") != std::string::npos);
        CHECK(systemPrompt(set, "concept").find("背景") != std::string::npos);
        // Dynamic context: Nuance/Concept lean back on anaphora like Sentence mode.
        const Text lead = L"A bird rose. ";
        const Text sentence = L"She saw him duck as a duck flew past.";
        auto located = locate(sentence, lead + sentence, {lead.size(), lead.size() + sentence.size()});
        CHECK(located.snapshot.mode == Mode::Sentence && located.snapshot.level == Level::Full);

        PromptSet prompts;
        CHECK(loadPrompts(L"prompts", &prompts, &error));
        ChatOptions options;
        options.temperature = 0.2;
        const auto body = buildChatRequest(request, prompts, options);
        CHECK(body.find("\"max_tokens\":256") != std::string::npos);
        CHECK(body.find("剧透") != std::string::npos);
    }

    // --- Offline dictionary loading, lemma/forms and multi-reading behaviour ---
    {
        Lexicon lexicon;
        std::string error;
        CHECK(lexicon.loadFile(L"tests/fixtures/dictionary-sample.json", &error));
        CHECK(error.empty());
        CHECK(lexicon.size() == 4);
        CHECK(lexicon.metadata().name == "Constructed Lexicon Fixture");
        CHECK(lexicon.metadata().version == "test-1");
        CHECK(lexicon.metadata().license == "CC0-1.0");
        CHECK(!lexicon.metadata().source.empty());

        auto tryLookup = lexicon.lookup(L"Trying");
        CHECK(tryLookup.found && tryLookup.lemma == "try");
        CHECK(tryLookup.matchedForm == "Trying"); // preserve actual selected form
        CHECK(tryLookup.ipa.size() == 1 && tryLookup.ipa[0] == "traɪ");
        CHECK(tryLookup.senses.size() == 1 && tryLookup.senses[0].chinese == "尝试");
        CHECK(tryLookup.collocations.size() == 1 && tryLookup.collocations[0] == "try to do");

        auto bank = lexicon.lookup(L" bank ");
        CHECK(bank.found && bank.senses.size() == 2);
        CHECK(bank.senses[0].chinese == "河岸" && bank.senses[1].chinese == "银行");

        // Multiple pronunciations/parts of speech are all returned, never one arbitrary reading.
        auto read = lexicon.lookup(L"read");
        CHECK(read.found && read.ipa.size() == 2 && read.senses.size() == 2);
        CHECK(formatBriefUtf8(read).find("/riːd/") != std::string::npos);
        CHECK(formatBriefUtf8(read).find("/red/") != std::string::npos);
        auto trying = lexicon.lookup(L"trying");
        CHECK(formatBriefUtf8(trying).find("原形 try") != std::string::npos);

        // Missing dictionary / unknown word degrades to an empty hint, no false IPA.
        CHECK(!lexicon.lookup(L"unknown").found);
        CHECK(formatBriefUtf8(lexicon.lookup(L"unknown")).empty());
        Lexicon missing;
        CHECK(!missing.loadFile(L"tests/fixtures/no-such-dictionary.json", &error));
        CHECK(error == "dictionary file not found");
        CHECK(!missing.loadJson("{broken", &error) && error == "invalid dictionary JSON");
        CHECK(!missing.loadJson("{\"meta\":{}}", &error));
        CHECK(formatBrief(Lookup{}).empty());
    }

    // --- Existence probes used by 悬停取词 P2 (hash index here, 欧路 key there) ---
    {
        Lexicon lexicon;
        std::string error;
        CHECK(!lexicon.knows(L"try"));            // nothing loaded, nothing known
        CHECK(!lexicon.knows(L""));
        CHECK(lexicon.loadFile(L"tests/fixtures/dictionary-sample.json", &error));
        CHECK(lexicon.knows(L"try"));
        CHECK(lexicon.knows(L" bank "));          // trimmed and lowercased like lookup()
        CHECK(lexicon.knows(L"BANK"));
        CHECK(lexicon.knows(L"Trying"));          // a recorded form
        CHECK(lexicon.knows(L"tried"));
        CHECK(!lexicon.knows(L"unknown"));
        CHECK(!lexicon.knows(L"duck"));           // not in this fixture
    }
    {
        EudicIndex index;
        CHECK(!index.knows(L"trying"));           // a closed index answers nothing
        std::string error;
        CHECK(index.open(L"tests/fixtures/eudic-sample.db", &error));
        CHECK(index.loaded());
        CHECK(index.knows(L"trying"));
        CHECK(index.knows(L"Trying"));            // the key is normalised on both sides
        CHECK(index.knows(L"take for granted"));
        CHECK(index.knows(L"Take for Granted."));
        CHECK(!index.knows(L"posthumous"));
        CHECK(!index.knows(L""));
        // The probe leaves the full-entry cache of lookup() alone.
        CHECK(index.lookup(L"trying")[EudicSource::Comprehensive].found);
        CHECK(index.knows(L"trying"));
        index.close();
        CHECK(!index.knows(L"trying"));
    }

    // --- Cache key fields (requirement 5.2) ---
    {
        CacheFields fields;
        fields.selected = L"duck";
        fields.context = L"She saw him duck as a duck flew past.";
        fields.start = 12; fields.end = 16;
        fields.level = 1; fields.mode = 0;
        fields.model = "qwen3.5-4b";
        fields.quantization = "Q5_K_M";
        fields.dictionaryVersion = "dict-1";
        const auto key = cacheKey(fields);
        CHECK(key.size() == 32);
        CacheFields same = fields;
        CHECK(cacheKey(same) == key);
        auto differs = [&](auto mutate) {
            CacheFields next = fields;
            mutate(next);
            return cacheKey(next) != key;
        };
        CHECK(differs([](CacheFields& f) { f.selected = L"duck "; }));
        CHECK(differs([](CacheFields& f) { f.context += L" A bird rose."; }));
        CHECK(differs([](CacheFields& f) { f.start = 22; f.end = 26; }));
        CHECK(differs([](CacheFields& f) { f.level = 2; }));
        CHECK(differs([](CacheFields& f) { f.mode = 1; }));
        CHECK(differs([](CacheFields& f) { f.model = "qwen3.5-9b"; }));
        CHECK(differs([](CacheFields& f) { f.quantization = "Q6_K"; }));
        CHECK(differs([](CacheFields& f) { f.promptVersion = "new"; }));
        CHECK(differs([](CacheFields& f) { f.language = "en"; }));
        CHECK(differs([](CacheFields& f) { f.dictionaryVersion = "dict-2"; }));
        CHECK(differs([](CacheFields& f) { f.generation = "temperature=0.4"; }));
    }

    // --- Learning store: private defaults, history, vocabulary, cache, export ---
    {
        wchar_t tempRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::filesystem::path tempDir =
            std::filesystem::path(tempRoot) / (L"ReadingAssistantLearningTest-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        const auto dbPath = tempDir / L"learning.db";
        {
            LearningStore store(dbPath);
            CHECK(store.ready());
            auto settings = store.settings();
            CHECK(!settings.historyEnabled && !settings.cacheEnabled && settings.saveSentence);
            CHECK(store.history().empty() && store.vocabulary().empty());
            // Default off: no history / cache writes.
            HistoryEntry h;
            h.mode = "word"; h.selected = "duck"; h.answer = "鸭子";
            CHECK(!store.recordHistory(h));
            CHECK(store.history().empty());
            CacheFields fields;
            fields.selected = L"duck"; fields.context = L"She saw a duck.";
            fields.start = 9; fields.end = 13; fields.level = 1; fields.mode = 0;
            CHECK(!store.cachePut(fields, "鸭子", true));
            std::string answer;
            CHECK(!store.cacheLookup(fields, &answer));

            CHECK(store.setHistoryEnabled(true));
            CHECK(store.recordHistory(h));
            CHECK(store.recordHistory({.mode = "word", .selected = "charge", .answer = "收费"}));
            CHECK(store.recordHistory({.mode = "phrase", .selected = "for granted", .answer = "理所当然"}));
            CHECK(store.history().size() == 3);
            CHECK(store.history()[0].selected == "for granted");
            CHECK(!store.history()[0].id.empty() && !store.history()[0].created.empty());

            CHECK(store.addVocabulary({.mode = "word", .selected = "duck", .ipa = "dʌk",
                                       .partOfSpeech = "n.", .definition = "鸭子",
                                       .sentence = "She saw a duck.", .answer = "鸭子"}));
            // Same word with a different sense may coexist.
            CHECK(store.addVocabulary({.mode = "word", .selected = "duck", .ipaUk = "/dʌk/",
                                       .ipaUs = "/dʌk/", .sentence = "Duck!", .answer = "低头躲避"}));
            CHECK(store.vocabulary().size() == 2);
            const auto firstId = store.vocabulary()[0].id;
            const auto secondId = store.vocabulary()[1].id;
            CHECK(store.updateNote(firstId, "注意语气"));
            CHECK(store.vocabulary()[0].note == "注意语气");
            CHECK(!store.updateNote("missing-id", "x"));
            CHECK(store.updateSource(firstId, "《构造测试读本》第三章"));
            CHECK(store.vocabulary()[0].source == "《构造测试读本》第三章");
            CHECK(!store.updateSource("missing-id", "x"));
            CHECK(store.removeVocabulary(secondId));
            CHECK(store.vocabulary().size() == 1);
            CHECK(!store.removeVocabulary(secondId));

            // Opting out of saving the original sentence clears it on new saves.
            CHECK(store.setSaveSentence(false));
            CHECK(store.addVocabulary({.mode = "word", .selected = "bank", .sentence = "River bank.", .answer = "河岸"}));
            CHECK(store.vocabulary()[0].selected == "bank" && store.vocabulary()[0].sentence.empty());

            // Cache: only complete successes, and invalidation on any key field.
            CHECK(store.setCacheEnabled(true));
            CHECK(!store.cachePut(fields, "partial", false));
            CHECK(!store.cachePut(fields, "", true));
            CHECK(store.cachePut(fields, "完整释义", true));
            CHECK(store.cacheLookup(fields, &answer) && answer == "完整释义");
            CacheFields other = fields;
            other.mode = 1;
            CHECK(!store.cacheLookup(other, &answer));
            other = fields;
            other.promptVersion = "next";
            CHECK(!store.cacheLookup(other, &answer));
            other = fields;
            other.start = 22; other.end = 26;
            CHECK(!store.cacheLookup(other, &answer));

            // Capacity: defaults are 5000 entries / 50 MB; eviction removes the oldest entry.
            {
                const CacheUsage defaults = store.cacheUsage();
                CHECK(defaults.maxEntries == 5000);
                CHECK(defaults.maxBytes == 50u * 1024u * 1024u);
                CHECK(store.clearCache());
                CHECK(store.setCacheLimits(2, 1024u * 1024u));
                CacheFields f1 = fields; f1.selected = L"alpha";
                CacheFields f2 = fields; f2.selected = L"beta";
                CacheFields f3 = fields; f3.selected = L"gamma";
                CHECK(store.cachePut(f1, "A", true));
                CHECK(store.cachePut(f2, "B", true));
                CHECK(store.cachePut(f3, "C", true));
                CHECK(!store.cacheLookup(f1, &answer));   // oldest evicted by entry count
                CHECK(store.cacheLookup(f2, &answer) && answer == "B");
                CHECK(store.cacheLookup(f3, &answer) && answer == "C");
                CacheUsage usage = store.cacheUsage();
                CHECK(usage.entries == 2 && usage.bytes == 2);
                CHECK(usage.maxEntries == 2 && usage.maxBytes == 1024u * 1024u);

                // Byte budget: newest is kept, oldest entries are dropped until it fits.
                CHECK(store.setCacheLimits(10, 6));
                CacheFields f4 = fields; f4.selected = L"delta";
                CHECK(store.cachePut(f4, "12345", true));
                CHECK(store.cacheLookup(f4, &answer) && answer == "12345");
                CHECK(store.cacheLookup(f3, &answer) && answer == "C");
                CHECK(!store.cacheLookup(f2, &answer));   // 5 + 1 + 1 > 6: oldest dropped
                usage = store.cacheUsage();
                CHECK(usage.entries == 2 && usage.bytes == 6);

                // One answer larger than the whole cache is skipped, never written and evicted.
                CacheFields f5 = fields; f5.selected = L"epsilon";
                CHECK(!store.cachePut(f5, "1234567", true));
                CHECK(store.cacheUsage().entries == 2);

                // Shrinking the entry budget trims immediately to the newest entries.
                CHECK(store.setCacheLimits(1, 6));
                CHECK(store.cacheLookup(f4, &answer));
                CHECK(!store.cacheLookup(f3, &answer));
                CHECK(store.cacheUsage().entries == 1);
                // Degenerate limits clamp to 1 instead of disabling eviction.
                CHECK(store.setCacheLimits(0, 0));
                usage = store.cacheUsage();
                CHECK(usage.maxEntries == 1 && usage.maxBytes == 1);
                CHECK(store.setCacheLimits(5000, 50u * 1024u * 1024u));
            }

            // Clear cache does not erase history or vocabulary.
            CHECK(store.clearCache());
            CHECK(!store.cacheLookup(fields, &answer));
            CHECK(store.history().size() == 3 && store.vocabulary().size() == 2);

            // The 怎么用 flag lives in the meta table: one successful lookup sets it once.
            CHECK(!store.lookedUp());
            CHECK(store.markLookedUp());
            CHECK(store.lookedUp());
            CHECK(!store.markLookedUp());          // already set: no second write
        }
        {
            // Reopen from disk: entries and settings survive.
            LearningStore reopened(dbPath);
            CHECK(reopened.ready());
            CHECK(reopened.settings().historyEnabled && reopened.settings().cacheEnabled);
            CHECK(!reopened.settings().saveSentence);
            CHECK(reopened.lookedUp());
            CHECK(reopened.history().size() == 3);
            CHECK(reopened.history()[0].selected == "for granted");
            CHECK(reopened.vocabulary().size() == 2);
            CHECK(reopened.vocabulary()[0].selected == "bank");
            CHECK(reopened.vocabulary()[0].sentence.empty());
            CHECK(reopened.vocabulary()[1].note == "注意语气");
            CHECK(reopened.vocabulary()[1].source == "《构造测试读本》第三章");
            // 英式 / 美式 音标 survive the round trip; older rows simply leave them empty.
            CHECK(reopened.vocabulary()[1].ipaUk == "/dʌk/");
            CHECK(reopened.vocabulary()[1].ipaUs == "/dʌk/");
            CHECK(reopened.vocabulary()[0].ipaUk.empty() && reopened.vocabulary()[0].ipaUs.empty());

            // Export vocabulary and history as UTF-8 BOM CSV with quoting.
            reopened.addVocabulary({.mode = "word", .selected = "say \"hi\"",
                                    .answer = "说\"你好\"", .note = "a,b"});
            const auto vocabCsvPath = tempDir / L"vocab.csv";
            const auto histCsvPath = tempDir / L"history.csv";
            std::string error;
            CHECK(reopened.exportFile(true, vocabCsvPath.wstring(), &error));
            CHECK(reopened.exportFile(false, histCsvPath.wstring(), &error));
            auto readAll = [](const std::filesystem::path& path) {
                std::ifstream in(path, std::ios::binary);
                return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            };
            const std::string vocabCsv = readAll(vocabCsvPath);
            CHECK(vocabCsv.rfind("\xEF\xBB\xBF", 0) == 0);
            CHECK(vocabCsv.find("word,ipa,ipa_uk,ipa_us,part_of_speech,definition,sentence,contextual_meaning,note,source,saved_at,id") != std::string::npos);
            CHECK(vocabCsv.find("\"/dʌk/\",\"/dʌk/\"") != std::string::npos);
            CHECK(vocabCsv.find("\"say \"\"hi\"\"\"") != std::string::npos);
            CHECK(vocabCsv.find("\"a,b\"") != std::string::npos);
            CHECK(vocabCsv.find("《构造测试读本》第三章") != std::string::npos);
            const std::string histCsv = readAll(histCsvPath);
            CHECK(histCsv.rfind("\xEF\xBB\xBF", 0) == 0);
            CHECK(histCsv.find("selected,context,answer,mode,queried_at,id") != std::string::npos);
            CHECK(histCsv.find("for granted") != std::string::npos);

            // Independent clearing: clearing history keeps vocabulary, clearing vocab keeps history.
            CHECK(reopened.clearHistory());
            CHECK(reopened.history().empty() && reopened.vocabulary().size() == 3);
            reopened.recordHistory({.mode = "word", .selected = "new", .answer = "新"});
            CHECK(reopened.clearVocabulary());
            CHECK(reopened.vocabulary().empty() && reopened.history().size() == 1);
            CHECK(!reopened.exportFile(true, tempDir / L"missing" / L"nested" / L"x.csv", &error));
        }
        std::filesystem::remove_all(tempDir, ec);
    }
    std::cout << checks << " learning checks passed\n";
    return 0;
}
