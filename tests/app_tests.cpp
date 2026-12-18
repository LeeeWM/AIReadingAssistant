#include "check.h"
#include "core/json.h"
#include "core/sse.h"
#include "query/prompt.h"

using namespace reader;

static std::string payloadOf(const Snapshot& s, const std::string& = {}) {
    const auto request = buildPayload(s);
    return request.templateName + "|" + request.payload;
}

int main() {
    // --- prompt building must equal benchmarks/run.py fixture() ---
    {
        auto s = manual(L"trying", L"She found his attitude rather trying.");
        CHECK(payloadOf(s.snapshot, "") == "word|原句：She found his attitude rather 【trying】.");
        CHECK(s.snapshot.span == Span{30, 36});

        s = manual(L"granted", L"He took her silence for granted.");
        CHECK(payloadOf(s.snapshot, "") == "word|原句：He took her silence for 【granted】.");
        CHECK(s.snapshot.span == Span{24, 31});

        const Text ducks = L"She saw him duck as a duck flew past.";
        s = manual(L"duck", ducks, Span{12, 16});
        CHECK(payloadOf(s.snapshot, "") ==
              "repeated|原句：She saw him 【duck】 as a duck flew past.\n局部片段：him 【duck】 as");
        CHECK(buildPayload(s.snapshot).start == 12 && buildPayload(s.snapshot).end == 16);
        s = manual(L"duck", ducks, Span{22, 26});
        CHECK(payloadOf(s.snapshot, "") ==
              "repeated|原句：She saw him duck as a 【duck】 flew past.\n局部片段：a 【duck】 flew");

        s = manual(L"for granted", L"He took her silence for granted.");
        CHECK(payloadOf(s.snapshot, "") == "phrase|原句：He took her silence 【for granted】.");

        const Text proposal = L"The proposal that the reviewers had rejected was adopted after the evidence changed.";
        s = manual(proposal, proposal);
        CHECK(s.issue == Issue::Ok);
        CHECK(payloadOf(s.snapshot, "") == "sentence|整句：The proposal that the reviewers had rejected was adopted after the evidence changed.");

        s = manual(L"“How thoughtful,”", L"“How thoughtful,” she said, looking at the empty envelope.");
        CHECK(payloadOf(s.snapshot, "") == "dialogue|原句：【“How thoughtful,”】 she said, looking at the empty envelope.");

        s = manual(L"validity", L"By validity we mean that the conclusion follows from the premises.");
        CHECK(payloadOf(s.snapshot, "") == "word|原句：By 【validity】 we mean that the conclusion follows from the premises.");

        // Ordinary words after "to"/"by"/"of" are not idioms: they stay in word mode.
        s = manual(L"pour", L"She began to pour milk into the cup.");
        CHECK(payloadOf(s.snapshot, "") == "word|原句：She began to 【pour】 milk into the cup.");

        s = manual(L"bank", L"She sat on the bank and watched the current.");
        CHECK(payloadOf(s.snapshot, "") == "word|原句：She sat on the 【bank】 and watched the current.");

        s = bare(L"charge");
        CHECK(payloadOf(s.snapshot, "") == "ambiguous|无语境，选中内容：charge");
        auto snap = s.snapshot;
        snap.mode = Mode::Sentence;
        CHECK(payloadOf(snap, "") == "sentence|整句：charge");

        // Markers inside the original text must be neutralised, including angle brackets.
        CHECK(escapePayload(L"a<b>【c】") == "a＜b＞［c］");
        CHECK(escapePayload(L"\uFFFC\nForeword\uFFFC") == "\nForeword");
        snap = bare(L"use <b> tags").snapshot;
        CHECK(buildPayload(snap).payload == "无语境，选中内容：use ＜b＞ tags");

        // Long words that merely contain the selection are not repeats.
        s = locate(L"duct", L"The conduct went.", {7, 11});
        CHECK(s.issue == Issue::Ok);
        CHECK(buildPayload(s.snapshot).templateName == "word");
        // "holds" must not count as a repeat of "hold".
        s = locate(L"hold", L"She holds it; they hold on.", {19, 23});
        CHECK(s.issue == Issue::Ok);
        CHECK(buildPayload(s.snapshot).templateName == "word");
        s = locate(L"duck", L"One duck met two duck.", {17, 21});
        CHECK(s.issue == Issue::Ok);
        CHECK(buildPayload(s.snapshot).templateName == "repeated");

        CHECK(maxTokens(Mode::Word) == 96 && maxTokens(Mode::Phrase) == 128 &&
              maxTokens(Mode::Sentence) == 384);
    }

    // --- dynamic context payloads (requirement 3.3) ---
    {
        auto s = manual(L"handle", L"The door was locked. She turned the handle slowly. Nobody answered.");
        CHECK(s.snapshot.level == Level::Full);
        CHECK(payloadOf(s.snapshot) ==
              "word|原句：She turned the 【handle】 slowly.\n前一句：The door was locked.");
        // Switching to whole-sentence analysis keeps the neighbor context.
        Snapshot whole = s.snapshot;
        whole.selected = Text(sentenceView(s.snapshot));
        whole.span = s.snapshot.sentence;
        whole.mode = Mode::Sentence;
        CHECK(payloadOf(whole) ==
              "sentence|整句：She turned the handle slowly.\n前一句：The door was locked.");

        auto n = manual(L"following", L"Consider the following:\n\nShe gave him the book.");
        CHECK(n.snapshot.level == Level::Full);
        CHECK(payloadOf(n.snapshot) ==
              "word|原句：Consider the 【following】:\n后一句：She gave him the book.");

        auto r = manual(L"duck", L"A bird rose. She saw him duck as a duck flew past.", Span{25, 29});
        CHECK(r.snapshot.level == Level::Full);
        CHECK(payloadOf(r.snapshot) ==
              "repeated|原句：She saw him 【duck】 as a duck flew past.\n局部片段：him 【duck】 as"
              "\n前一句：A bird rose.");

        // Neighbor text is escaped like the original sentence.
        auto e = manual(L"book", L"He wrote <x> and 【y】. She read the book.");
        CHECK(e.snapshot.level == Level::Full);
        CHECK(payloadOf(e.snapshot) ==
              "word|原句：She read the 【book】.\n前一句：He wrote ＜x＞ and ［y］.");
    }

    // --- prompt templates ---
    {
        PromptSet set;
        std::string error;
        CHECK(loadPrompts(L"prompts", &set, &error));
        CHECK(!set.common.empty() && !set.word.empty() && !set.repeated.empty());
        CHECK(systemPrompt(set, "word") == set.common + "\n" + set.word);
        CHECK(systemPrompt(set, "repeated") == set.common + "\n" + set.repeated);
        CHECK(systemPrompt(set, "nope").empty());
        PromptSet missing;
        CHECK(!loadPrompts(L"prompts-missing", &missing, &error) && error == "missing prompt template");

        // The word and sentence answers are fixed Chinese label lines and the popup renderer
        // looks for exactly those labels, so template text and code must not drift apart.
        CHECK(templateHasLabels(set.word, Mode::Word));
        CHECK(templateHasLabels(set.repeated, Mode::Word));
        CHECK(templateHasLabels(set.sentence, Mode::Sentence));
        CHECK(!templateHasLabels(set.phrase, Mode::Phrase));
        CHECK(resultLabels(Mode::Word).focus == L"本句义");
        CHECK(resultLabels(Mode::Sentence).focus == L"译文");
        CHECK(resultLabels(Mode::Phrase).labels.empty() && resultLabels(Mode::Phrase).focus.empty());
        CHECK(resultLabels(Mode::Nuance).labels.empty() && resultLabels(Mode::Concept).labels.empty());

        // Phonetics come from the offline dictionary only: no template ever asks the model for
        // IPA, and none of the reading answers may echo the English sentence back.
        for (const std::string* part : {&set.common, &set.word, &set.repeated, &set.sentence})
            CHECK(part->find("音标") != std::string::npos);
        for (const std::string* part : {&set.word, &set.repeated, &set.sentence}) {
            CHECK(part->find("不要输出音标") != std::string::npos);
            CHECK(part->find("英文原文") != std::string::npos);
        }
        CHECK(set.word.find("take ... for granted") != std::string::npos);
        // The object + object-complement structure is spelled out, so a small model cannot
        // read "rather trying" as a modifier of "attitude".
        CHECK(set.sentence.find("主语 + 谓语 + 宾语") != std::string::npos);
        CHECK(set.sentence.find("宾语补足语") != std::string::npos);
        CHECK(set.sentence.find("不要列在这里") != std::string::npos);
        CHECK(set.sentence.find("绝不要放进「修饰」") != std::string::npos);
        // Two occurrences of one word are told apart by the words around 【】.
        CHECK(set.repeated.find("a / an / the") != std::string::npos);

        // Rewriting a template changes the identity that keys the result cache, so answers
        // produced by an older template can never be served again.
        const std::string before = promptVersion(set);
        CHECK(before.size() == 12);
        CHECK(promptVersion(set) == before);
        PromptSet edited = set;
        edited.word += "（新增一行）";
        CHECK(promptVersion(edited) != before);
        edited = set;
        edited.sentence += "（新增一行）";
        CHECK(promptVersion(edited) != before);
        edited = set;
        edited.common += "（新增一行）";
        CHECK(promptVersion(edited) != before);
        edited = set;
        edited.chinese += "（新增一行）";
        CHECK(promptVersion(edited) != before);

        // 中文查外语 template: its own complete system prompt (not common + part — common.txt
        // is written for the English reading templates) and the three fixed labels.
        CHECK(!set.chinese.empty());
        CHECK(systemPrompt(set, "chinese") == set.chinese);
        CHECK(set.chinese.find("【】") != std::string::npos);
        for (const char* label : {"英文：", "释义：", "例句："})
            CHECK(set.chinese.find(label) != std::string::npos);
        CHECK(set.chinese.find("不要写音标") != std::string::npos);
    }

    // --- 中文查外语 (Chinese source -> English equivalent) ---
    {
        CHECK(containsHan(L"新柏拉图主义"));
        CHECK(containsHan(L"「漢」"));
        CHECK(!containsHan(L"trying"));
        CHECK(!containsHan(L"“quoted” — naïve café"));
        CHECK(!containsHan(L""));

        // A Chinese word / phrase / sentence takes the chinese template whatever the mode,
        // with or without context: it is never sent to the English reading templates.
        auto s = bare(L"新柏拉图主义");
        CHECK(s.issue == Issue::Ok);
        auto req = buildPayload(s.snapshot);
        CHECK(req.templateName == "chinese");
        CHECK(req.payload == "中文：【新柏拉图主义】");
        CHECK(req.start == 0 && req.end == 6);
        auto inContext = manual(L"新柏拉图主义", L"他研究新柏拉图主义。");
        CHECK(inContext.snapshot.level != Level::None);
        CHECK(payloadOf(inContext.snapshot) == "chinese|中文：【新柏拉图主义】");
        auto chineseSentence = bare(L"他今天没来，因为下雨了。");
        req = buildPayload(chineseSentence.snapshot);
        CHECK(req.templateName == "chinese" && req.payload == "中文：【他今天没来，因为下雨了。】");
        CHECK(req.mode == Mode::Sentence);      // the sentence-sized token budget
        CHECK(buildPayload(bare(L"新柏拉图主义").snapshot).mode == Mode::Sentence);
        // Angle brackets are neutralised like every other payload.
        req = buildPayload(bare(L"a<b> 中文").snapshot);
        CHECK(req.payload == "中文：【a＜b＞ 中文】");
        // Ordinary English / punctuation is not a Chinese lookup.
        CHECK(buildPayload(bare(L"trying").snapshot).templateName == "ambiguous");

        const ResultLabels cn = chineseResultLabels();
        CHECK(cn.labels == std::vector<std::wstring>({L"英文", L"释义", L"例句"}));
        CHECK(cn.focus == L"英文");

        // The 英文 row of a chinese answer: only a finished line while streaming, bracket notes
        // cut off, and nothing when there is no usable English word.
        CHECK(chineseAnswerEnglish(L"英文：Neoplatonism\n释义：新柏拉图主义", true) == L"Neoplatonism");
        CHECK(chineseAnswerEnglish(L"英文：Neoplatonism\n释义：新柏拉图主义", false) == L"Neoplatonism");
        CHECK(chineseAnswerEnglish(L"英文：Neoplato", false).empty());     // still being written
        CHECK(chineseAnswerEnglish(L"英文：Neoplato", true) == L"Neoplato");
        CHECK(chineseAnswerEnglish(L"英文：Neoplatonism（新柏拉图主义）\n释义：x", true) == L"Neoplatonism");
        CHECK(chineseAnswerEnglish(L"英文：**take ... for granted**\n", true) == L"take ... for granted");
        CHECK(chineseAnswerEnglish(L"英文: Neoplatonism.\r\n", true) == L"Neoplatonism");
        CHECK(chineseAnswerEnglish(L"英文：新柏拉图主义\n", true).empty());
        CHECK(chineseAnswerEnglish(L"释义：只有释义没有英文", true).empty());
        CHECK(chineseAnswerEnglish(L"", true).empty());
        Text echoed = L" 贡献：contribution";
        normalizeEnglishLabel(echoed, L"贡献");
        CHECK(chineseAnswerEnglish(echoed, false).empty());
        echoed += L"\n释义：贡献";
        CHECK(chineseAnswerEnglish(echoed, false) == L"contribution");
        Text unrelated = L"例句：This is a sentence.";
        normalizeEnglishLabel(unrelated, L"贡献");
        CHECK(chineseAnswerEnglish(unrelated, true).empty());
        auto cnWord = bare(L"贡献").snapshot;
        CHECK(vocabularyTarget(cnWord, L"").empty());
        CHECK(vocabularyTarget(cnWord, L"contribution") == L"contribution");
        CHECK(vocabularyTarget(bare(L"trying").snapshot, L"old") == L"trying");
        cnWord.mode = Mode::Sentence;
        CHECK(vocabularyTarget(cnWord, L"contribution") == L"贡献");
    }

    // --- SSE splitting ---
    {
        SseParser p;
        p.feed("event: message\ndata: {\"a\":1}\n\n: ping\ndata: x\r\ndata: y\r\n\r\ndata: [DONE]\n\n");
        auto events = p.take();
        CHECK(events.size() == 3);
        CHECK(events[0] == "{\"a\":1}" && events[1] == "x\ny" && events[2] == "[DONE]");
        p.feed("da");
        p.feed("ta: hi\n");
        p.feed("\n");
        events = p.take();
        CHECK(events.size() == 1 && events[0] == "hi");
        p.feed("data: unfinished\n");
        CHECK(p.take().empty());
        p.feed("\n");
        CHECK(p.take().size() == 1);
    }

    // --- JSON ---
    {
        auto v = json::parse(R"({"choices":[{"delta":{"content":"你好"},"finish_reason":null}],"usage":{"completion_tokens":12}})");
        CHECK(v && v->isObject());
        const auto* choices = v->find("choices");
        CHECK(choices && choices->isArray() && choices->at(0));
        const auto* delta = choices->at(0)->find("delta");
        CHECK(delta && delta->find("content")->string == "你好");
        CHECK(choices->at(0)->find("finish_reason")->isNull());
        CHECK(v->find("usage")->find("completion_tokens")->number == 12);

        auto esc = json::parse(R"({"s":"\u4f60\u597d\ud83e\udd86\n"})");
        CHECK(esc && esc->find("s")->string == "你好🦆\n");
        auto bad = json::parse(R"({"a":})");
        CHECK(!bad && !json::parse("{\"a\":1} x") && !json::parse("[1,]"));
        auto num = json::parse("[-1.5e2, true, false]");
        CHECK(num && num->at(0)->number == -150 && num->at(1)->boolean && !num->at(2)->boolean);

        CHECK(json::quote("a\"b\\c\n中") == "\"a\\\"b\\\\c\\n中\"");
        json::Value obj;
        obj.kind = json::Value::Kind::Object;
        json::Value s;
        s.kind = json::Value::Kind::String;
        s.string = "x";
        obj.object.emplace_back("k", s);
        json::Value n;
        n.kind = json::Value::Kind::Number;
        n.number = 20;
        obj.object.emplace_back("n", n);
        CHECK(json::serialize(obj) == "{\"k\":\"x\",\"n\":20}");
    }

    std::cout << checks << " app checks passed\n";
    return 0;
}
