#include "check.h"
#include "inference/runtime.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace reader;
using Clock = std::chrono::steady_clock;

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    namespace fs = std::filesystem;
    wchar_t tempRoot[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempRoot);
    const fs::path dir = fs::path(tempRoot) /
        (L"ReadingAssistantRuntimeTest-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / L"vendor", ec);
    const fs::path model = dir / L"model.gguf";
    {
        std::ofstream file(model, std::ios::binary);
        file << "fake";
    }
    rt::RuntimeConfig config;
    config.engine = argv[1];
    config.vendor = (dir / L"vendor").wstring();
    config.model = model.wstring();
    auto clearEnv = [] {
        SetEnvironmentVariableW(L"FAKE_LLAMA_HEALTH_DELAY_MS", nullptr);
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", nullptr);
    };
    clearEnv();

    {
        rt::LlamaRuntime runtime(config);
        std::wstring error;
        CHECK(runtime.ensureReady(5000, &error));
        CHECK(runtime.state() == rt::LlamaRuntime::State::Ready);
        CHECK(runtime.isProcessAlive());
        CHECK(runtime.isHealthy());
        CHECK(runtime.port() > 0 && runtime.token().size() == 64);
        CHECK(runtime.processId() != 0);
        runtime.stop();
        CHECK(runtime.state() == rt::LlamaRuntime::State::Stopped);
        CHECK(!runtime.isProcessAlive() && !runtime.isHealthy());
        CHECK(runtime.port() == 0 && runtime.token().empty());
        CHECK(runtime.processId() == 0);
    }

    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_HEALTH_DELAY_MS", L"5000");
        rt::LlamaRuntime runtime(config);
        std::atomic<bool> cancel{false};
        std::thread canceller([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            cancel.store(true);
        });
        const auto started = Clock::now();
        std::wstring error;
        CHECK(!runtime.ensureReady(10000, &error, &cancel));
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
        canceller.join();
        CHECK(elapsed < 2500);
        CHECK(runtime.state() == rt::LlamaRuntime::State::Stopped);
        CHECK(runtime.port() == 0);
        clearEnv();
    }

    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", L"350");
        rt::LlamaRuntime runtime(config);
        std::wstring error;
        CHECK(runtime.ensureReady(5000, &error));
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        CHECK(!runtime.isProcessAlive());
        CHECK(!runtime.isHealthy());
        runtime.stop();
        clearEnv();
        CHECK(runtime.ensureReady(5000, &error));
        CHECK(runtime.isHealthy());
        runtime.stop();
    }

    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", L"10");
        rt::LlamaRuntime runtime(config);
        std::wstring error;
        CHECK(!runtime.ensureReady(5000, &error));
        CHECK(runtime.state() == rt::LlamaRuntime::State::Failed);
        CHECK(error.find(L"错误码 0") != std::wstring::npos);
        clearEnv();
    }

    {
        rt::RuntimeConfig missing = config;
        missing.engine = (dir / L"missing.exe").wstring();
        rt::LlamaRuntime runtime(missing);
        std::wstring error;
        CHECK(!runtime.ensureReady(1000, &error));
        CHECK(runtime.state() == rt::LlamaRuntime::State::Failed);
        CHECK(!error.empty());
        runtime.stop();
        CHECK(runtime.state() == rt::LlamaRuntime::State::Stopped);
    }

    // Environment overrides let a standalone package point at its own runtime/model.
    {
        SetEnvironmentVariableW(L"READING_ASSISTANT_ENGINE", config.engine.c_str());
        SetEnvironmentVariableW(L"READING_ASSISTANT_VENDOR", config.vendor.c_str());
        SetEnvironmentVariableW(L"READING_ASSISTANT_MODEL", config.model.c_str());
        const rt::RuntimeConfig discovered = rt::defaultConfig();
        CHECK(discovered.engine == config.engine);
        CHECK(discovered.vendor == config.vendor);
        CHECK(discovered.model == config.model);
        SetEnvironmentVariableW(L"READING_ASSISTANT_ENGINE", nullptr);
        SetEnvironmentVariableW(L"READING_ASSISTANT_VENDOR", nullptr);
        SetEnvironmentVariableW(L"READING_ASSISTANT_MODEL", nullptr);
    }

    fs::remove_all(dir, ec);
    std::cout << checks << " runtime checks passed\n";
    return 0;
}
