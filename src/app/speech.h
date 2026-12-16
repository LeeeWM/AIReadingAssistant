#pragma once
#include <memory>
#include <string>

namespace reader::app::speech {
// Which English the speaker should sound like: 英式 (en-GB) or 美式 (en-US).
enum class Accent { Uk = 0, Us = 1 };
const wchar_t* accentKey(Accent accent);                 // "uk" / "us"
bool parseAccent(const std::wstring& text, Accent* out); // accepts "uk"/"en-GB" etc.

// Text-to-speech behind one small interface, so the popup can assert "the word was read"
// in tests without a sound card, and the shipped backends stay replaceable.
class Backend {
public:
    virtual ~Backend() = default;
    // Starts reading `text` in the chosen accent. `voice` is a SAPI name fragment ("Zira",
    // "David") kept from the old config; empty lets the backend pick the best voice of
    // `accent`. Returns false when nothing could be started.
    virtual bool speak(const std::wstring& text, const std::wstring& voice, Accent accent) = 0;
    virtual void stop() = 0;
    virtual bool speaking() const = 0;
};

// Windows local speech: SAPI 5 (ISpVoice), i.e. the offline desktop voices that are installed
// on the machine (Microsoft Zira / David). Runs on its own thread: speaking never blocks the
// UI, never steals focus and a missing voice or a muted device simply does nothing. The
// fallback when the bundled Piper runtime is not installed:
std::shared_ptr<Backend> systemBackend();

// Folder of the bundled neural speech runtime: READING_ASSISTANT_PIPER_DIR, then
// <exe>\runtime\piper, <exe>\..\runtime\piper (and one level further for a build tree), then
// <cwd>\runtime\piper. Empty unless it holds piper.exe plus an en_GB and an en_US voice model.
std::wstring piperDir();

// Higher-quality offline neural speech (Piper, 22 kHz voices): natural 英式 / 美式 readings
// instead of the robotic SAPI desktop voices. `dir` is a folder laid out as piperDir()
// returns; a missing executable or voice answers nullptr. Results are cached as WAV files
// under %LOCALAPPDATA%\ReadingAssistant\tts so a repeated word is instant and survives restarts.
std::shared_ptr<Backend> piperBackend(const std::wstring& dir);

// Piper when present, otherwise the Windows SAPI voices.
std::shared_ptr<Backend> bestBackend();
} // namespace reader::app::speech
