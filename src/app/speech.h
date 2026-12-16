#pragma once
#include <memory>
#include <string>

namespace reader::app::speech {
// Text-to-speech behind one small interface, so the popup can assert "the word was read"
// in tests without a sound card, and the shipped backend stays replaceable.
class Backend {
public:
    virtual ~Backend() = default;
    // Starts reading `text`. `voice` is a name fragment ("Zira", "David"); empty picks the
    // best English voice. Returns false when nothing could be started.
    virtual bool speak(const std::wstring& text, const std::wstring& voice) = 0;
    virtual void stop() = 0;
    virtual bool speaking() const = 0;
};

// Windows local speech: SAPI 5 (ISpVoice), i.e. the offline desktop voices that are installed
// on the machine (Microsoft Zira / David). Runs on its own thread: speaking never blocks the
// UI, never steals focus and a missing voice or a muted device simply does nothing.
std::shared_ptr<Backend> systemBackend();
} // namespace reader::app::speech
