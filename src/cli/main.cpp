// ReaderAsk: console harness that runs the app's prompt + managed llama-server path on one
// bracketed sample, e.g.  ReaderAsk --text "She saw him [duck] as a duck flew past."
#include "core/selection.h"
#include "dictionary/lexicon.h"
#include "inference/runtime.h"
#include "inference/chat.h"
#include "query/prompt.h"
#include "query/request.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>

using namespace reader;

namespace {
std::string narrow(View text) {
    try { return utf8(text); } catch (...) { return {}; }
}
Text widen(const std::string& bytes) {
    try { return fromUtf8(bytes); } catch (...) { return {}; }
}
void out(const std::string& line) {
    const std::string data = line + "\n";
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), data.data(), DWORD(data.size()), &written, nullptr);
}
std::string exeDirectory() {
    wchar_t buffer[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    const Text path(buffer, n);
    const auto slash = path.find_last_of(L"\\/");
    return slash == Text::npos ? std::string() : narrow(path.substr(0, slash));
}
Text findPromptDir(const std::string& forced) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!forced.empty()) return widen(forced);
    std::vector<fs::path> candidates = {fs::path("prompts"), fs::current_path(ec) / "prompts"};
    const fs::path exe = widen(exeDirectory());
    candidates.push_back(exe / "prompts");
    candidates.push_back(exe / ".." / ".." / "prompts");
    for (const auto& c : candidates)
        if (fs::exists(c / L"common.txt", ec)) return c.wstring();
    return L"prompts";
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::wstring text, modeName, promptsDir, dictPath;
    std::string engine, vendor, model;
    double temperature = 0.2;
    bool payloadOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (a == L"--text") text = next();
        else if (a == L"--mode") modeName = next();
        else if (a == L"--temp") temperature = _wtof(next().c_str());
        else if (a == L"--prompts") promptsDir = next();
        else if (a == L"--dict") dictPath = next();
        else if (a == L"--engine") engine = narrow(next());
        else if (a == L"--vendor") vendor = narrow(next());
        else if (a == L"--model") model = narrow(next());
        else if (a == L"--payload-only") payloadOnly = true;
        else { out("unknown argument"); return 64; }
    }
    const auto open = text.find(L'[');
    const auto close = open == Text::npos ? Text::npos : text.find(L']', open + 1);
    if (open == Text::npos || close == Text::npos) { out("usage: ReaderAsk --text \"Sentence with [target].\""); return 64; }
    const Text left = text.substr(0, open), target = text.substr(open + 1, close - open - 1);
    const Text right = text.substr(close + 1);
    const Text context = left + target + right;
    auto selection = locate(target, context, {left.size(), left.size() + target.size()});
    if (!selection) { out("issue:" + narrow(describe(selection.issue))); return 65; }
    Snapshot snapshot = selection.snapshot;
    if (modeName == L"word") snapshot.mode = Mode::Word;
    else if (modeName == L"phrase") snapshot.mode = Mode::Phrase;
    else if (modeName == L"sentence") snapshot.mode = Mode::Sentence;
    else if (modeName == L"nuance") snapshot.mode = Mode::Nuance;
    else if (modeName == L"concept") snapshot.mode = Mode::Concept;
    dictionary::Lexicon lexicon;
    dictionary::Lookup dictLookup;
    if (!dictPath.empty()) {
        std::string dictError;
        if (!lexicon.loadFile(dictPath, &dictError)) { out("dictionary: " + dictError); return 66; }
        dictLookup = lexicon.lookup(snapshot.selected);
        out("dictionary: " + dictionary::formatBriefUtf8(dictLookup));
    }

    PromptSet prompts;
    std::string error;
    if (!loadPrompts(findPromptDir(narrow(promptsDir)), &prompts, &error)) {
        out("prompts:" + error);
        return 66;
    }
    const auto request = buildPayload(snapshot);
    out("template: " + request.templateName);
    out("payload: " + request.payload);
    if (payloadOnly) return 0;

    auto config = rt::defaultConfig();
    if (!engine.empty()) config.engine = widen(engine);
    if (!vendor.empty()) config.vendor = widen(vendor);
    if (!model.empty()) config.model = widen(model);
    rt::LlamaRuntime runtime(config);
    const auto loadStart = std::chrono::steady_clock::now();
    std::wstring rtError;
    if (!runtime.ensureReady(60000, &rtError)) { out("runtime: " + narrow(rtError)); return 67; }
    out("loaded_ms: " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - loadStart).count()));

    const auto body = buildChatRequest(request, prompts, {.temperature = temperature});
    std::atomic<bool> abort{false};
    std::string answer;
    long long firstMs = -1;
    const auto start = std::chrono::steady_clock::now();
    auto ms = [&]() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    };
    ChatCallbacks callbacks;
    callbacks.onFirstDelta = [&]() { firstMs = ms(); };
    callbacks.onDelta = [&](const std::string& piece) { answer += piece; };
    const auto outcome = chatStream(runtime.port(), runtime.token(), body, abort, callbacks);
    const long long totalMs = ms();
    const char* status = "ok";
    switch (outcome.status) {
    case ChatOutcome::Status::Ok: status = "ok"; break;
    case ChatOutcome::Status::Length: status = "length"; break;
    case ChatOutcome::Status::Cancelled: status = "cancelled"; break;
    case ChatOutcome::Status::HttpError: status = "http_error"; break;
    case ChatOutcome::Status::NetworkError: status = "network_error"; break;
    case ChatOutcome::Status::ServerError: status = "server_error"; break;
    }
    out(std::string("status: ") + status + " first_ms: " + std::to_string(firstMs) +
        " total_ms: " + std::to_string(totalMs) + " output_tokens: " + std::to_string(outcome.outputTokens) +
        " reasoning: " + (outcome.reasoningSeen ? "yes" : "no") +
        " finish: " + (outcome.finishReason.empty() ? "-" : outcome.finishReason) +
        (outcome.detail.empty() ? "" : " detail: " + outcome.detail));
    out("answer:\n" + answer);
    runtime.stop();
    return outcome.status == ChatOutcome::Status::Ok || outcome.status == ChatOutcome::Status::Length ? 0 : 68;
}
