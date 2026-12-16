#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

namespace {
std::wstring env(const wchar_t* name) {
    wchar_t buffer[256];
    const DWORD n = GetEnvironmentVariableW(name, buffer, 256);
    return n && n < 256 ? std::wstring(buffer, n) : std::wstring();
}

void sendAll(SOCKET socket, const std::string& data) {
    size_t offset = 0;
    while (offset < data.size()) {
        const int n = send(socket, data.data() + offset, int(data.size() - offset), 0);
        if (n <= 0) return;
        offset += size_t(n);
    }
}

void respond(SOCKET socket, int status, const char* reason, const std::string& body) {
    const std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reason +
                             "\r\nContent-Type: application/json\r\nContent-Length: " +
                             std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
    sendAll(socket, head + body);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return value;
}

std::string asciiFromWide(const std::wstring& text) {
    std::string out;
    for (wchar_t c : text) {
        if (c < 128) out += char(c);
    }
    return out;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    int port = 0;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::wstring(argv[i]) == L"--port") port = _wtoi(argv[i + 1]);
    }
    if (port <= 0) return 2;

    const long long healthDelayMs = _wtoi64(env(L"FAKE_LLAMA_HEALTH_DELAY_MS").c_str());
    const long long exitAfterMs = _wtoi64(env(L"FAKE_LLAMA_EXIT_AFTER_MS").c_str());
    const bool lengthFinish = !env(L"FAKE_LLAMA_FINISH_LENGTH").empty();
    const std::wstring tokenWide = env(L"LLAMA_API_KEY");
    const std::string token = lower(asciiFromWide(tokenWide));
    const ULONGLONG started = GetTickCount64();

    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) return 3;
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return 4;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<u_short>(port));
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0 ||
        listen(listener, 8) != 0) {
        closesocket(listener);
        return 5;
    }

    for (;;) {
        if (exitAfterMs > 0 && static_cast<long long>(GetTickCount64() - started) >= exitAfterMs) break;
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listener, &readSet);
        timeval timeout{0, 50000};
        if (select(0, &readSet, nullptr, nullptr, &timeout) <= 0) continue;
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;

        std::string request;
        char buffer[4096];
        while (request.find("\r\n\r\n") == std::string::npos) {
            const int got = recv(client, buffer, sizeof buffer, 0);
            if (got <= 0) break;
            request.append(buffer, size_t(got));
        }
        if (request.empty()) {
            closesocket(client);
            continue;
        }
        const size_t lineEnd = request.find("\r\n");
        const std::string firstLine = request.substr(0, lineEnd);
        const size_t firstSpace = firstLine.find(' ');
        const size_t secondSpace = firstSpace == std::string::npos ? std::string::npos
                                                                   : firstLine.find(' ', firstSpace + 1);
        const std::string path = firstSpace == std::string::npos || secondSpace == std::string::npos
                                     ? std::string()
                                     : firstLine.substr(firstSpace + 1, secondSpace - firstSpace - 1);
        const size_t headerEnd = request.find("\r\n\r\n");
        const std::string headers = lower(request.substr(0, headerEnd));
        const bool authenticated = !token.empty() &&
            headers.find("\r\nauthorization: bearer " + token) != std::string::npos;
        size_t contentLength = 0;
        const size_t lengthPos = headers.find("content-length:");
        if (lengthPos != std::string::npos) {
            contentLength = static_cast<size_t>(std::strtoull(headers.c_str() + lengthPos + 15, nullptr, 10));
        }
        const size_t bodyStart = headerEnd + 4;
        while (request.size() < bodyStart + contentLength) {
            const int got = recv(client, buffer, sizeof buffer, 0);
            if (got <= 0) break;
            request.append(buffer, size_t(got));
        }

        if (path == "/health") {
            if (healthDelayMs > 0) Sleep(static_cast<DWORD>(healthDelayMs));
            respond(client, 200, "OK", "{\"status\":\"ok\"}");
        } else if (path == "/v1/models") {
            if (authenticated) respond(client, 200, "OK", "{\"data\":[{\"id\":\"reader-local\"}]}");
            else respond(client, 401, "Unauthorized", "{\"error\":\"unauthorized\"}");
        } else if (path == "/v1/chat/completions") {
            if (!authenticated) {
                respond(client, 401, "Unauthorized", "{\"error\":\"unauthorized\"}");
            } else {
                const char* finish = lengthFinish ? "length" : "stop";
                const std::string sse =
                    "data: {\"choices\":[{\"delta\":{\"content\":\"fake answer\"}}]}\n\n"
                    "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"" + std::string(finish) + "\"}],"
                    "\"usage\":{\"completion_tokens\":2}}\n\n"
                    "data: [DONE]\n\n";
                const std::string head =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                    "Content-Length: " + std::to_string(sse.size()) + "\r\nConnection: close\r\n\r\n";
                sendAll(client, head + sse);
            }
        } else {
            respond(client, 404, "Not Found", "{\"error\":\"not found\"}");
        }
        shutdown(client, SD_BOTH);
        closesocket(client);
    }
    closesocket(listener);
    WSACleanup();
    return 0;
}
