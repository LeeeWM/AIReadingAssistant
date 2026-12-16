#pragma once
#include <atomic>
#include <functional>
#include <string>

namespace reader {
struct ChatOutcome {
    enum class Status { Ok, Length, Cancelled, HttpError, NetworkError, ServerError } status{Status::NetworkError};
    int httpStatus{};
    std::string detail;
    long long outputTokens{-1};
    bool reasoningSeen{};
    std::string finishReason;
};

struct ChatCallbacks {
    std::function<void(const std::string&)> onDelta;
    std::function<void()> onFirstDelta;
};

// Streams one /v1/chat/completions response from the local llama-server.
// onDelta receives UTF-8 text fragments; abort may be set from any thread.
ChatOutcome chatStream(int port, const std::string& token, const std::string& body,
                       std::atomic<bool>& abort, const ChatCallbacks& callbacks);
} // namespace reader
