#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <string_view>

namespace reader::http {
struct Response {
    bool ok{};        // request completed and status/body were read
    int status{};
    std::string body;
    std::string error; // transport-level failure description (ASCII)
};

// Blocking GET against 127.0.0.1:port. Sends the bearer token when non-empty.
Response get(int port, const std::wstring& path, const std::string& token, int timeoutMs = 1000);

struct StreamResult {
    bool responded{};     // an HTTP response status was received
    int status{};
    bool cancelled{};     // abort flag was observed while reading
    bool ended{};         // response body ended cleanly
    std::string error;    // transport-level failure description (ASCII)
};

// POST a JSON body and pass every complete SSE data payload to onEvent.
// onEvent may set abort to stop reading early.
StreamResult postSse(int port, const std::wstring& path, const std::string& body,
                     const std::string& token, std::atomic<bool>& abort,
                     const std::function<void(const std::string&)>& onEvent);
} // namespace reader::http
