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
    const fs::path backends = fs::path(envVar(L"USERPROFILE")) / L".lmstudio" / L"extensions" / L"backends";
    std::error_code ec;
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
        if (!engines.empty()) config.engine = engines.back().wstring();
        if (!vendors.empty()) config.vendor = vendors.back().wstring();
    }
    const fs::path preference = fs::path(L"D:/LocalAI/LM-Studio-Models/unsloth/Qwen3.5-4B-GGUF/Qwen3.5-4B-Q5_K_M.gguf");
    if (fs::exists(preference, ec)) config.model = preference.wstring();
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
        state_ = State::Failed;
        return false;
    }
    if (config_.vendor.empty() || !fs::is_directory(config_.vendor, ec)) {
        if (error) *error = L"找不到 CUDA 运行库目录：" + (config_.vendor.empty() ? L"(未配置)" : config_.vendor);
        state_ = State::Failed;
        return false;
    }
    if (config_.model.empty() || !fs::is_regular_file(config_.model, ec)) {
        if (error) *error = L"找不到模型文件：" + (config_.model.empty() ? L"(未配置)" : config_.model);
        state_ = State::Failed;
        return false;
    }
    port_ = freePort();
    if (!port_) {
        if (error) *error = L"无法分配本地端口";
        state_ = State::Failed;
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
    const std::wstring cwd = fs::path(config_.engine).parent_path().wstring();
    const BOOL created = CreateProcessW(config_.engine.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, env.data(),
                                        cwd.c_str(), &si, &pi);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!created) {
        if (error) *error = L"启动 llama-server 失败（错误码 " + std::to_wstring(GetLastError()) + L"）";
        state_ = State::Failed;
        return false;
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        AssignProcessToJobObject(job, pi.hProcess);
    }
    job_ = job;
    state_ = State::Starting;
    return true;
}

bool LlamaRuntime::ensureReady(int timeoutMs, std::wstring* error) {
    if (state_ == State::Ready && process_) return true;
    if (state_ == State::Starting && process_) {
        // A previous call is still waiting elsewhere; treat as not ready yet.
        if (error) *error = L"模型正在加载";
        return false;
    }
    state_ = State::Stopped;
    if (!start(error)) return false;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (Clock::now() < deadline) {
        if (WaitForSingleObject(static_cast<HANDLE>(process_), 0) != WAIT_TIMEOUT) {
            const DWORD code = GetLastError();
            stop();
            if (error) *error = L"推理程序启动后退出（错误码 " + std::to_wstring(code) + L"）";
            state_ = State::Failed;
            return false;
        }
        const auto health = http::get(port_, L"/health", {}, 400);
        if (health.ok && health.status == 200) {
            const auto authed = http::get(port_, L"/v1/models", token_, 1000);
            const auto anonymous = http::get(port_, L"/v1/models", {}, 1000);
            if (authed.ok && authed.status == 200 && anonymous.ok && anonymous.status == 401) {
                loadMs_ = static_cast<long long>(GetTickCount64() - beginTick_);
                state_ = State::Ready;
                return true;
            }
            stop();
            if (error) *error = L"本地推理服务认证检查失败";
            state_ = State::Failed;
            return false;
        }
        Sleep(60);
    }
    stop();
    if (error) *error = L"模型加载超时（" + std::to_wstring(timeoutMs / 1000) + L" 秒）";
    state_ = State::Failed;
    return false;
}

void LlamaRuntime::stop() {
    if (job_) {
        // KILL_ON_JOB_CLOSE terminates the child and anything it spawned.
        CloseHandle(static_cast<HANDLE>(job_));
        job_ = nullptr;
    }
    if (process_) {
        WaitForSingleObject(static_cast<HANDLE>(process_), 8000);
        CloseHandle(static_cast<HANDLE>(process_));
        process_ = nullptr;
    }
    if (state_ != State::Failed) state_ = State::Stopped;
    port_ = 0;
}
} // namespace reader::rt
