#pragma once
#include <string>

namespace reader::rt {
struct RuntimeConfig {
    std::wstring engine;  // llama-server.exe
    std::wstring vendor;  // directory holding the CUDA runtime DLLs
    std::wstring model;   // GGUF file
};

// Detects the tested LM Studio backend + 4B Q5_K_M model on this machine.
// Missing pieces stay empty; ensureReady() then reports which path is wrong.
RuntimeConfig defaultConfig();

// Owns one private llama-server child process (loopback only, no logs, no web UI).
class LlamaRuntime {
public:
    enum class State { Stopped, Starting, Ready, Failed };
    explicit LlamaRuntime(RuntimeConfig config);
    ~LlamaRuntime();
    LlamaRuntime(const LlamaRuntime&) = delete;
    LlamaRuntime& operator=(const LlamaRuntime&) = delete;

    // Starts the process if needed and waits for /health == 200. Blocking; call from a worker.
    bool ensureReady(int timeoutMs, std::wstring* error);
    void stop();
    State state() const { return state_; }
    int port() const { return port_; }
    const std::string& token() const { return token_; }
    long long loadMs() const { return loadMs_; }

private:
    bool start(std::wstring* error);
    RuntimeConfig config_;
    State state_{State::Stopped};
    int port_{};
    std::string token_;
    long long loadMs_{};
    unsigned long long beginTick_{};
    void* process_{};   // HANDLE
    void* job_{};       // HANDLE
};
} // namespace reader::rt
