#pragma once
#include <atomic>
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
    // A cancelled load stops the managed child and returns false without marking a failure.
    bool ensureReady(int timeoutMs, std::wstring* error, const std::atomic<bool>* cancel = nullptr);
    // Cheap liveness check used before reusing a warm service and after sleep/resume.
    bool isProcessAlive() const;
    bool isHealthy(int timeoutMs = 700);
    void stop();
    State state() const { return state_.load(); }
    int port() const { return port_; }
    const std::string& token() const { return token_; }
    long long loadMs() const { return loadMs_; }
    // OS process id of the managed llama-server, or 0 when stopped.
    unsigned long processId() const { return processId_.load(); }

private:
    bool start(std::wstring* error);
    RuntimeConfig config_;
    std::atomic<State> state_{State::Stopped};
    int port_{};
    std::string token_;
    long long loadMs_{};
    unsigned long long beginTick_{};
    void* process_{};   // HANDLE
    void* job_{};       // HANDLE
    std::atomic<unsigned long> processId_{0};
};
} // namespace reader::rt
