#include "inference/http.h"
#include "core/sse.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <vector>

namespace reader::http {
namespace {
std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), n);
    return out;
}

struct Internet {
    HINTERNET session{};
    Internet() {
        session = WinHttpOpen(L"ReadingAssistant/0.1", WINHTTP_ACCESS_TYPE_NO_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    ~Internet() { if (session) WinHttpCloseHandle(session); }
    Internet(const Internet&) = delete;
    Internet& operator=(const Internet&) = delete;
};

DWORD statusOf(HINTERNET request) {
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    return status;
}

bool readBody(HINTERNET request, std::string& body, size_t limit) {
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) return false;
        if (!available) return true;
        std::vector<char> buffer(std::min<DWORD>(available, 16384));
        DWORD got = 0;
        if (!WinHttpReadData(request, buffer.data(), DWORD(buffer.size()), &got)) return false;
        if (!got) return true;
        if (body.size() + got <= limit) body.append(buffer.data(), got);
    }
}
} // namespace

Response get(int port, const std::wstring& path, const std::string& token, int timeoutMs) {
    Response out;
    Internet internet;
    if (!internet.session) { out.error = "winhttp open"; return out; }
    WinHttpSetTimeouts(internet.session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET connection = WinHttpConnect(internet.session, L"127.0.0.1", INTERNET_PORT(port), 0);
    if (!connection) { out.error = "connect"; return out; }
    HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request) { WinHttpCloseHandle(connection); out.error = "open request"; return out; }
    std::wstring headers;
    if (!token.empty()) headers = L"Authorization: Bearer " + widen(token) + L"\r\n";
    const bool sent = WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                         DWORD(headers.size()), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                      WinHttpReceiveResponse(request, nullptr);
    if (sent) {
        out.status = int(statusOf(request));
        if (readBody(request, out.body, 256 * 1024)) out.ok = true;
        else out.error = "read body";
    } else {
        out.error = "request failed";
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    return out;
}

StreamResult postSse(int port, const std::wstring& path, const std::string& body,
                     const std::string& token, std::atomic<bool>& abort,
                     const std::function<void(const std::string&)>& onEvent) {
    StreamResult out;
    Internet internet;
    if (!internet.session) { out.error = "winhttp open"; return out; }
    // Tokens arrive every ~15 ms locally; the abort flag is checked between reads.
    WinHttpSetTimeouts(internet.session, 3000, 3000, 5000, 5000);
    HINTERNET connection = WinHttpConnect(internet.session, L"127.0.0.1", INTERNET_PORT(port), 0);
    if (!connection) { out.error = "connect"; return out; }
    HINTERNET request = WinHttpOpenRequest(connection, L"POST", path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!request) { WinHttpCloseHandle(connection); out.error = "open request"; return out; }
    std::wstring headers = L"Content-Type: application/json\r\n";
    if (!token.empty()) headers += L"Authorization: Bearer " + widen(token) + L"\r\n";
    const BOOL sent = WinHttpSendRequest(request, headers.c_str(), DWORD(headers.size()),
                                         const_cast<char*>(body.data()), DWORD(body.size()),
                                         DWORD(body.size()), 0) &&
                      WinHttpReceiveResponse(request, nullptr);
    if (sent) {
        out.responded = true;
        out.status = int(statusOf(request));
        if (out.status == 200) {
            SseParser parser;
            char buffer[8192];
            for (;;) {
                if (abort.load()) { out.cancelled = true; break; }
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available)) {
                    if (abort.load()) out.cancelled = true;
                    else out.error = "query data";
                    break;
                }
                if (!available) { out.ended = true; break; }
                DWORD got = 0;
                if (!WinHttpReadData(request, buffer, DWORD(std::min<DWORD>(available, sizeof buffer)), &got)) {
                    if (abort.load()) out.cancelled = true;
                    else out.error = "read data";
                    break;
                }
                if (!got) { out.ended = true; break; }
                parser.feed(std::string_view(buffer, got));
                for (const auto& event : parser.take()) {
                    onEvent(event);
                    if (abort.load()) break;
                }
            }
        } else {
            readBody(request, out.error, 2048);
            out.ended = true;
        }
    } else {
        out.error = "request failed";
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    return out;
}
} // namespace reader::http
