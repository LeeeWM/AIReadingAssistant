#include "check.h"
#include <windows.h>
#include "app/speech.h"
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

using namespace reader::app;

// Uses Check.h's CHECK macro; check.h pulls in windows.h for the process working directory.
int main() {
    // ---- accent keys and parsing ----
    CHECK(std::wstring(speech::accentKey(speech::Accent::Uk)) == L"uk");
    CHECK(std::wstring(speech::accentKey(speech::Accent::Us)) == L"us");
    {
        speech::Accent accent = speech::Accent::Uk;
        CHECK(speech::parseAccent(L"us", &accent) && accent == speech::Accent::Us);
        CHECK(speech::parseAccent(L"en-GB", &accent) && accent == speech::Accent::Uk);
        CHECK(speech::parseAccent(L"British", &accent) && accent == speech::Accent::Uk);
        CHECK(!speech::parseAccent(L"klingon", &accent));
        CHECK(accent == speech::Accent::Uk);            // unchanged on a miss
    }

    // ---- the bundled Piper runtime (repository runtime\piper, ignored by git) ----
    _wputenv_s(L"READING_ASSISTANT_PIPER_DIR", L"runtime\\piper");
    const std::wstring dir = speech::piperDir();
    const bool bundled = !dir.empty();
    CHECK(bundled == std::filesystem::exists(L"runtime\\piper\\piper.exe"));
    if (bundled) {
        auto backend = speech::piperBackend(dir);
        CHECK(backend != nullptr);
        // Wrong folder: no piper.exe there, so no backend (the caller keeps SAPI).
        CHECK(speech::piperBackend(L"runtime\\definitely-not-piper") == nullptr);
        if (backend) {
            // A word in a private cache folder so the real user cache is never touched.
            wchar_t tempRoot[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tempRoot);
            const std::filesystem::path sandbox =
                std::filesystem::path(tempRoot) / L"ra-speech-test";
            std::error_code ec;
            std::filesystem::remove_all(sandbox, ec);
            std::filesystem::create_directories(sandbox / L"ReadingAssistant", ec);
            SetEnvironmentVariableW(L"LOCALAPPDATA", sandbox.wstring().c_str());
            // The cache folder is resolved when the backend is built.
            backend = speech::piperBackend(dir);
            CHECK(backend != nullptr);

            const auto started = std::chrono::steady_clock::now();
            CHECK(backend->speak(L"indelible", L"", speech::Accent::Uk));
            CHECK(backend->speaking());
            // First reading synthesizes (~1-3 s with a cold voice model), then plays the WAV.
            for (int i = 0; i < 600 && backend->speaking(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(25));
            CHECK(!backend->speaking());
            const auto coldMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - started).count();
            CHECK(coldMs >= 50);                       // it really ran (playing the word)

            // The cache now holds one 英式 WAV; the American accent gets its own file.
            int wavFiles = 0;
            const auto cache = sandbox / L"ReadingAssistant" / L"tts";
            for (const auto& entry : std::filesystem::directory_iterator(cache, ec)) {
                const auto name = entry.path().extension().wstring();
                if (name == L".wav") ++wavFiles;
            }
            CHECK(wavFiles == 1);

            CHECK(backend->speak(L"indelible", L"", speech::Accent::Us));
            CHECK(backend->speaking());
            for (int i = 0; i < 600 && backend->speaking(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(25));
            CHECK(!backend->speaking());
            wavFiles = 0;
            for (const auto& entry : std::filesystem::directory_iterator(cache, ec))
                if (entry.path().extension().wstring() == L".wav") ++wavFiles;
            CHECK(wavFiles == 2);                      // 英 and 美 are separate voices

            // A cached word comes back quickly (no synthesis) and stop() ends it at once.
            const auto cachedStart = std::chrono::steady_clock::now();
            CHECK(backend->speak(L"indelible", L"", speech::Accent::Us));
            backend->stop();
            CHECK(!backend->speaking());
            const auto stopMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - cachedStart).count();
            CHECK(stopMs < 400);

            std::filesystem::remove_all(sandbox, ec);
        }
    }
    // bestBackend always answers, with or without the Piper runtime (SAPI is the fallback).
    CHECK(speech::bestBackend() != nullptr);
    _wputenv_s(L"READING_ASSISTANT_PIPER_DIR", L"");

    std::cout << checks << " speech checks passed\n";
    return 0;
}
