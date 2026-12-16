#define _CRT_RAND_S
#include "inference/runtime.h"
#include "inference/http.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace reader::rt {
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

std::wstring envVar(const wchar_t* name) {
    wchar_t buffer[2048];
    const DWORD n = GetEnvironmentVariableW(name, buffer, 2048);
    return n && n < 2048 ? std::wstring(buffer, n) : std::wstring();
}

std::string hexToken() {
    static const wchar_t digits[] = L"0123456789abcdef";
    std::string out;
    for (int i = 0; i < 8; ++i) {
        unsigned int value = 0;
        rand_s(&value);
        for (int nibble = 28; nibble >= 0; nibble -= 4)
            out += char(digits[(value >> nibble) & 0xF]);
    }
    return out;
}

int freePort() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) return 0;
    int port = 0;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s != INVALID_SOCKET) {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0) {
            int len = sizeof addr;
            if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == 0)
                port = ntohs(addr.sin_port);
        }
        closesocket(s);
    }
    WSACleanup();
    return port;
}

enum class HealthProbe { Ready, NotReady, Cancelled };

// Winsock with short select slices lets model-load cancellation stop a stuck health request
// promptly; the synchronous WinHTTP helper can otherwise hold the worker for several seconds.
HealthProbe probeHealth(int port, const std::atomic<bool>* cancel, int timeoutMs) {
    const auto cancelled = [&] { return cancel && cancel->load(); };
    if (cancelled()) return HealthProbe::Cancelled;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) return HealthProbe::NotReady;
    SOCKET socketHandle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socketHandle == INVALID_SOCKET) {
        WSACleanup();
        return HealthProbe::NotReady;
    }
    const auto finish = [&](HealthProbe result) {
        closesocket(socketHandle);
        WSACleanup();
        return result;
    };
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<u_short>(port));
    u_long nonBlocking = 1;
    ioctlsocket(socketHandle, FIONBIO, &nonBlocking);
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    const auto wait = [&](bool forWrite) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socketHandle, &set);
        timeval slice{0, 20000};
        return select(0, forWrite ? nullptr : &set, forWrite ? &set : nullptr, nullptr, &slice);
    };

    int connected = connect(socketHandle, reinterpret_cast<sockaddr*>(&address), sizeof address);
    if (connected != 0) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) return finish(HealthProbe::NotReady);
        for (;;) {
            if (cancelled()) return finish(HealthProbe::Cancelled);
            if (Clock::now() >= deadline) return finish(HealthProbe::NotReady);
            const int ready = wait(true);
            if (ready > 0) {
                int error = 0;
                int length = sizeof error;
                getsockopt(socketHandle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);
                if (error != 0) return finish(HealthProbe::NotReady);
                break;
            }
            if (ready < 0) return finish(HealthProbe::NotReady);
        }
    }

    const char request[] = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    size_t sent = 0;
    while (sent < sizeof request - 1) {
        const int n = send(socketHandle, request + sent, int(sizeof request - 1 - sent), 0);
        if (n > 0) {
            sent += size_t(n);
            continue;
        }
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) {
            if (cancelled()) return finish(HealthProbe::Cancelled);
            if (Clock::now() >= deadline) return finish(HealthProbe::NotReady);
            if (wait(true) < 0) return finish(HealthProbe::NotReady);
            continue;
        }
        return finish(HealthProbe::NotReady);
    }

    std::string response;
    char buffer[512];
    while (response.find("\r\n\r\n") == std::string::npos) {
        if (cancelled()) return finish(HealthProbe::Cancelled);
        if (Clock::now() >= deadline) return finish(HealthProbe::NotReady);
        const int ready = wait(false);
        if (ready == 0) continue;
        if (ready < 0) return finish(HealthProbe::NotReady);
        const int n = recv(socketHandle, buffer, sizeof buffer, 0);
        if (n > 0) {
            response.append(buffer, size_t(n));
            if (response.size() > 8192) return finish(HealthProbe::NotReady);
            continue;
        }
        if (n == 0) break;
        if (WSAGetLastError() != WSAEWOULDBLOCK) return finish(HealthProbe::NotReady);
    }
    const size_t lineEnd = response.find("\r\n");
    const std::string statusLine = response.substr(0, lineEnd);
    const bool ok = lineEnd != std::string::npos &&
                    (statusLine.find(" 200 ") != std::string::npos || statusLine.ends_with(" 200"));
    return finish(ok ? HealthProbe::Ready : HealthProbe::NotReady);
}

std::wstring quotedArg(const std::wstring& value) { return L"\"" + value + L"\""; }

// Sorted, NUL-separated Unicode environment block with vendor PATH and the API key.
std::vector<wchar_t> environmentBlock(const std::wstring& vendor, const std::string& token) {
    std::vector<std::pair<std::wstring, std::wstring>> vars;
    LPWCH block = GetEnvironmentStringsW();
    if (block) {
        for (LPWCH p = block; *p; p += wcslen(p) + 1) {
            std::wstring entry(p);
            const size_t eq = entry.find(L'=');
            if (eq == std::wstring::npos || eq == 0) continue; // skip "=C:" drive variables
            std::wstring name = entry.substr(0, eq), value = entry.substr(eq + 1);
            if (_wcsnicmp(name.c_str(), L"LLAMA_", 6) == 0 || _wcsnicmp(name.c_str(), L"GGML_", 5) == 0)
                continue;
            vars.emplace_back(std::move(name), std::move(value));
        }
        FreeEnvironmentStringsW(block);
    }
    bool hasPath = false;
    for (auto& [name, value] : vars) {
        if (_wcsicmp(name.c_str(), L"PATH") == 0) {
            value = vendor + L";" + value;
            hasPath = true;
        }
    }
    if (!hasPath) vars.emplace_back(L"PATH", vendor);
    vars.emplace_back(L"LLAMA_API_KEY", std::wstring(token.begin(), token.end()));
    std::sort(vars.begin(), vars.end(), [](const auto& a, const auto& b) {
        return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0;
    });
    std::vector<wchar_t> out;
    for (const auto& [name, value] : vars) {
        out.insert(out.end(), name.begin(), name.end());
        out.push_back(L'=');
        out.insert(out.end(), value.begin(), value.end());
        out.push_back(L'\0');
    }
    out.push_back(L'\0');
    return out;
}
} // namespace

RuntimeConfig defaultConfig() {
    RuntimeConfig config;
    std::error_code ec;
    wchar_t exeBuffer[MAX_PATH]{};
    const DWORD exeLength = GetModuleFileNameW(nullptr, exeBuffer, MAX_PATH);
    const fs::path exeDir = exeLength ? fs::path(std::wstring(exeBuffer, exeLength)).parent_path() : fs::path();
    // Standalone package layout: <exe>\runtime\llama-server.exe (+ vendor\ next to it).
    // This is preferred over the developer-machine LM Studio backend so a copied package
    // does not depend on LM Studio being installed.
    if (!exeDir.empty()) {
        const fs::path localEngine = exeDir / L"runtime" / L"llama-server.exe";
        const fs::path localVendor = exeDir / L"runtime" / L"vendor";
        if (fs::is_regular_file(localEngine, ec)) {
            config.engine = localEngine.wstring();
            config.vendor = (fs::is_directory(localVendor, ec) ? localVendor : exeDir / L"runtime").wstring();
        }
    }
    const std::wstring envEngine = envVar(L"READING_ASSISTANT_ENGINE");
    const std::wstring envVendor = envVar(L"READING_ASSISTANT_VENDOR");
    const std::wstring envModel = envVar(L"READING_ASSISTANT_MODEL");
    if (!envEngine.empty()) config.engine = envEngine;
    if (!envVendor.empty()) config.vendor = envVendor;
    const fs::path backends = fs::path(envVar(L"USERPROFILE")) / L".lmstudio" / L"extensions" / L"backends";
    if (fs::is_directory(backends, ec)) {
        std::vector<fs::path> engines, vendors;
        for (const auto& entry : fs::directory_iterator(backends, ec)) {
            const std::wstring name = entry.path().filename().wstring();
            if (!entry.is_directory(ec)) continue;
            if (name.rfind(L"llama.cpp-", 0) == 0 && name.find(L"cuda") != std::wstring::npos &&
                fs::exists(entry.path() / L"llama-server.exe", ec))
                engines.push_back(entry.path() / L"llama-server.exe");
        }
        const fs::path vendorRoot = backends / L"vendor";
        if (fs::is_directory(vendorRoot, ec)) {
            for (const auto& entry : fs::directory_iterator(vendorRoot, ec)) {
                if (entry.is_directory(ec) &&
                    entry.path().filename().wstring().find(L"cuda") != std::wstring::npos)
                    vendors.push_back(entry.path());
            }
        }
        std::sort(engines.begin(), engines.end());
        std::sort(vendors.begin(), vendors.end());
        if (config.engine.empty() && !engines.empty()) config.engine = engines.back().wstring();
        if (config.vendor.empty() && !vendors.empty()) config.vendor = vendors.back().wstring();
    }
    const fs::path preference = fs::path(L"D:/LocalAI/LM-Studio-Models/unsloth/Qwen3.5-4B-GGUF/Qwen3.5-4B-Q5_K_M.gguf");
    if (!envModel.empty()) {
        config.model = envModel;
    } else if (!exeDir.empty() && fs::is_regular_file(exeDir / L"models" / L"Qwen3.5-4B-Q5_K_M.gguf", ec)) {
        config.model = (exeDir / L"models" / L"Qwen3.5-4B-Q5_K_M.gguf").wstring();
    } else if (fs::exists(preference, ec)) config.model = preference.wstring();
    else {
        const fs::path root = L"D:/LocalAI/LM-Studio-Models";
        if (fs::is_directory(root, ec)) {
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (it->path().filename() == L"Qwen3.5-4B-Q5_K_M.gguf") { config.model = it->path().wstring(); break; }
            }
        }
    }
    return config;
}

LlamaRuntime::LlamaRuntime(RuntimeConfig config) : config_(std::move(config)) {}
LlamaRuntime::~LlamaRuntime() { stop(); }

bool LlamaRuntime::start(std::wstring* error) {
    std::error_code ec;
    if (config_.engine.empty() || !fs::is_regular_file(config_.engine, ec)) {
        if (error) *error = L"找不到 llama-server.exe：" + (config_.engine.empty() ? L"(未配置)" : config_.engine);
        state_.store(State::Failed);
        return false;
    }
    if (config_.vendor.empty() || !fs::is_directory(config_.vendor, ec)) {
        if (error) *error = L"找不到 CUDA 运行库目录：" + (config_.vendor.empty() ? L"(未配置)" : config_.vendor);
        state_.store(State::Failed);
        return false;
    }
    if (config_.model.empty() || !fs::is_regular_file(config_.model, ec)) {
        if (error) *error = L"找不到模型文件：" + (config_.model.empty() ? L"(未配置)" : config_.model);
        state_.store(State::Failed);
        return false;
    }
    port_ = freePort();
    if (!port_) {
        if (error) *error = L"无法分配本地端口";
        state_.store(State::Failed);
        return false;
    }
    token_ = hexToken();
    std::wstring cmd = quotedArg(config_.engine) + L" -m " + quotedArg(config_.model) +
        L" --alias reader-local --host 127.0.0.1 --port " + std::to_wstring(port_) +
        L" --offline --no-webui --no-slots --no-mmproj --no-context-shift"
        L" --cors-origins localhost --cache-ram 0 --reasoning off --device CUDA0"
        L" --gpu-layers all --flash-attn on -c 2048 --parallel 1 --log-disable";
    auto env = environmentBlock(config_.vendor, token_);

    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{sizeof(STARTUPINFOW)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = si.hStdOutput = si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    beginTick_ = GetTickCount64();
    loadMs_ = 0;
    const std::wstring cwd = fs::path(config_.engine).parent_path().wstring();
    const BOOL created = CreateProcessW(config_.engine.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, env.data(),
                                        cwd.c_str(), &si, &pi);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!created) {
        if (error) *error = L"启动 llama-server 失败（错误码 " + std::to_wstring(GetLastError()) + L"）";
        state_.store(State::Failed);
        return false;
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    processId_.store(pi.dwProcessId);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    }
    if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
        CloseHandle(job);
        job = nullptr;
    }
    job_ = job;
    state_.store(State::Starting);
    return true;
}

bool LlamaRuntime::ensureReady(int timeoutMs, std::wstring* error, const std::atomic<bool>* cancel) {
    const auto cancelled = [&] { return cancel && cancel->load(); };
    if (state_.load() == State::Ready && process_) return true;
    if (state_.load() == State::Starting && process_) {
        // A previous call is still waiting elsewhere; treat as not ready yet.
        if (error) *error = L"模型正在加载";
        return false;
    }
    if (cancelled()) {
        if (error) *error = L"模型加载已取消";
        state_.store(State::Stopped);
        return false;
    }
    state_.store(State::Stopped);
    if (!start(error)) return false;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (Clock::now() < deadline) {
        if (cancelled()) {
            stop();
            if (error) *error = L"模型加载已取消";
            return false;
        }
        if (WaitForSingleObject(static_cast<HANDLE>(process_), 0) != WAIT_TIMEOUT) {
            DWORD code = 0;
            GetExitCodeProcess(static_cast<HANDLE>(process_), &code);
            stop();
            if (error) *error = L"推理程序启动后退出（错误码 " + std::to_wstring(code) + L"）";
            state_.store(State::Failed);
            return false;
        }
        const auto health = probeHealth(port_, cancel, 150);
        if (health == HealthProbe::Cancelled) {
            stop();
            if (error) *error = L"模型加载已取消";
            return false;
        }
        if (health == HealthProbe::Ready) {
            const auto authed = http::get(port_, L"/v1/models", token_, 1000);
            const auto anonymous = http::get(port_, L"/v1/models", {}, 1000);
            if (authed.ok && authed.status == 200 && anonymous.ok && anonymous.status == 401) {
                if (cancelled()) {
                    stop();
                    if (error) *error = L"模型加载已取消";
                    return false;
                }
                loadMs_ = static_cast<long long>(GetTickCount64() - beginTick_);
                state_.store(State::Ready);
                return true;
            }
            stop();
            if (error) *error = L"本地推理服务认证检查失败";
            state_.store(State::Failed);
            return false;
        }
        Sleep(20);
    }
    stop();
    if (error) *error = L"模型加载超时（" + std::to_wstring(timeoutMs / 1000) + L" 秒）";
    state_.store(State::Failed);
    return false;
}

bool LlamaRuntime::isProcessAlive() const {
    return state_.load() == State::Ready && process_ &&
           WaitForSingleObject(static_cast<HANDLE>(process_), 0) == WAIT_TIMEOUT;
}

bool LlamaRuntime::isHealthy(int timeoutMs) {
    if (!isProcessAlive() || port_ == 0) return false;
    return probeHealth(port_, nullptr, timeoutMs) == HealthProbe::Ready;
}

void LlamaRuntime::stop() {
    if (job_) {
        // KILL_ON_JOB_CLOSE terminates the child and anything it spawned.
        CloseHandle(static_cast<HANDLE>(job_));
        job_ = nullptr;
    }
    if (process_) {
        if (WaitForSingleObject(static_cast<HANDLE>(process_), 250) == WAIT_TIMEOUT) {
            // Fallback when the Job object could not be created or assigned.
            TerminateProcess(static_cast<HANDLE>(process_), 1);
            WaitForSingleObject(static_cast<HANDLE>(process_), 5000);
        }
        CloseHandle(static_cast<HANDLE>(process_));
        process_ = nullptr;
    }
    state_.store(State::Stopped);
    processId_.store(0);
    port_ = 0;
    token_.clear();
    loadMs_ = 0;
}
} // namespace reader::rt
