#include "check.h"
#include "app/home_model.h"
#include <string>

using namespace reader;
using namespace reader::app;
using namespace reader::app::home;

int main() {
    // --- hotkey formatting ---
    CHECK(hotkeyDisplay(L"ctrl+alt+q") == L"Ctrl + Alt + Q");
    CHECK(hotkeyDisplay(L"ctrl+shift+f5") == L"Ctrl + Shift + F5");
    CHECK(hotkeyDisplay(L"win+space") == L"Win + Space");
    CHECK(hotkeyDisplay(L"") == L"");

    // --- mode labels ---
    CHECK(modeLabel("word") == L"单词");
    CHECK(modeLabel("phrase") == L"短语");
    CHECK(modeLabel("sentence") == L"句子");
    CHECK(modeLabel("nuance") == L"文学细读");
    CHECK(modeLabel("concept") == L"学术概念");
    CHECK(modeLabel("other") == L"other");

    // --- short date / first line ---
    CHECK(shortDate("2026-12-16 13:44:05") == L"12-16 13:44");
    CHECK(shortDate("2026-12-16T13:44:05") == L"12-16 13:44");
    CHECK(shortDate("short") == L"short");
    CHECK(shortDate("") == L"");
    CHECK(firstLine("\r\n  first real line  \nsecond") == L"first real line");
    CHECK(firstLine("only one") == L"only one");
    CHECK(firstLine("").empty());

    // --- service status descriptions ---
    {
        const auto ready = describeService(ModelState::Ready, 2800, LifecycleMode::Resident,
                                           L"ctrl+alt+q", true, L"");
        CHECK(ready.tone == Tone::Ok);
        CHECK(ready.title.find(L"就绪") != std::wstring::npos);
        CHECK(ready.detail.find(L"2.8 秒") != std::wstring::npos);
        CHECK(ready.detail.find(L"Ctrl + Alt + Q") != std::wstring::npos);
        CHECK(ready.detail.find(L"暂停") == std::wstring::npos);

        const auto paused = describeService(ModelState::Ready, 2800, LifecycleMode::Eco,
                                            L"ctrl+alt+q", false, L"");
        CHECK(paused.detail.find(L"取词已暂停") != std::wstring::npos);
        CHECK(paused.detail.find(L"节能") != std::wstring::npos);

        const auto loading = describeService(ModelState::Loading, -1, LifecycleMode::Resident,
                                             L"ctrl+alt+q", true, L"");
        CHECK(loading.tone == Tone::Busy);
        CHECK(loading.title.find(L"正在加载") != std::wstring::npos);

        const auto stoppedResident = describeService(ModelState::Stopped, -1, LifecycleMode::Resident,
                                                     L"ctrl+alt+q", true, L"");
        CHECK(stoppedResident.tone == Tone::Idle);
        CHECK(stoppedResident.title == L"模型未加载");
        CHECK(stoppedResident.detail.find(L"自动加载") != std::wstring::npos);

        const auto stoppedManual = describeService(ModelState::Stopped, -1, LifecycleMode::Manual,
                                                   L"ctrl+alt+q", true, L"");
        CHECK(stoppedManual.detail.find(L"手动") != std::wstring::npos);

        const auto stoppedPaused = describeService(ModelState::Stopped, -1, LifecycleMode::Resident,
                                                   L"ctrl+alt+q", false, L"");
        CHECK(stoppedPaused.detail.find(L"暂停") != std::wstring::npos);

        const auto failed = describeService(ModelState::Failed, -1, LifecycleMode::Resident,
                                            L"ctrl+alt+q", true, L"missing model file");
        CHECK(failed.tone == Tone::Error);
        CHECK(failed.detail == L"missing model file");
        const auto failedEmpty = describeService(ModelState::Failed, -1, LifecycleMode::Resident,
                                                 L"ctrl+alt+q", true, L"");
        CHECK(!failedEmpty.detail.empty());
    }

    // --- vocabulary filtering ---
    {
        std::vector<storage::VocabEntry> items(3);
        items[0].selected = "duck";
        items[0].answer = "名词，鸭子";
        items[0].sentence = "She saw him duck as a duck flew past.";
        items[1].selected = "granted";
        items[1].answer = "理所当然";
        items[1].definition = "承认；同意";
        items[1].note = "take for granted";
        items[2].selected = "Try";
        items[2].partOfSpeech = "v.";

        CHECK(filterVocabulary(items, L"").size() == 3);
        const auto byWord = filterVocabulary(items, L"DUCK");
        CHECK(byWord.size() == 1 && byWord[0] == 0);
        const auto byNote = filterVocabulary(items, L"take for");
        CHECK(byNote.size() == 1 && byNote[0] == 1);
        const auto byDef = filterVocabulary(items, L"同意");
        CHECK(byDef.size() == 1 && byDef[0] == 1);
        const auto bySentence = filterVocabulary(items, L" FLEW ");
        CHECK(bySentence.size() == 1 && bySentence[0] == 0);
        const auto none = filterVocabulary(items, L"zzz-not-there");
        CHECK(none.empty());
    }

    // --- dictionary status line ---
    {
        dictionary::Lexicon empty;
        std::wstring detail;
        CHECK(dictionaryStatus(empty, &detail) == L"未加载");
        CHECK(detail.find(L"dictionary.json") != std::wstring::npos);

        dictionary::Lexicon loaded;
        std::string error;
        CHECK(loaded.loadFile(L"tests/fixtures/dictionary-sample.json", &error));
        CHECK(dictionaryStatus(loaded, &detail) != L"未加载");
        CHECK(detail.find(L"条") != std::wstring::npos);
    }

    // --- lifecycle hints and vocabulary meta ---
    CHECK(lifecycleHint(LifecycleMode::Resident).find(L"常驻") != std::wstring::npos);
    CHECK(lifecycleHint(LifecycleMode::Eco).find(L"空闲") != std::wstring::npos);
    CHECK(lifecycleHint(LifecycleMode::Manual).find(L"手动") == std::wstring::npos);
    storage::VocabEntry entry;
    entry.mode = "phrase";
    entry.created = "2026-12-16 13:44:05";
    const std::wstring meta = vocabMeta(entry);
    CHECK(meta.find(L"短语") != std::wstring::npos);
    CHECK(meta.find(L"2026-12-16 13:44:05") != std::wstring::npos);

    std::cout << checks << " home checks passed\n";
    return 0;
}
