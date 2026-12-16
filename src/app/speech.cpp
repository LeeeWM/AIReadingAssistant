#include "app/speech.h"
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <sapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace reader::app::speech {
namespace {
using Clock = std::chrono::steady_clock;

std::wstring lower(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(towlower(c));
    return text;
}
bool contains(const std::wstring& haystack, const wchar_t* needle) {
    return haystack.find(needle) != std::wstring::npos;
}
bool isFile(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}
bool isDirectory(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

// ---------- SAPI 5 (Windows local voices) ----------

// Higher is better. A voice the user named wins; then the voice whose advertised language
// matches the requested accent; then the offline English desktop voices of a stock Windows
// install; a Chinese voice is only used when nothing else is installed (a Chinese reading of
// an English word is worse than silence, but it still beats a dead button).
int scoreVoice(const std::wstring& description, const std::wstring& wanted, Accent accent) {
    const std::wstring text = lower(description);
    if (!wanted.empty() && contains(text, lower(wanted).c_str())) return 100;
    const bool british = contains(text, L"united kingdom") || contains(text, L"en-gb") ||
                         contains(text, L"english (uk)");
    const bool american = contains(text, L"united states") || contains(text, L"en-us") ||
                          contains(text, L"english (us)");
    int score = 0;
    if (accent == Accent::Uk) {
        if (british) score = 55;
        else if (american) score = 25;
        if (contains(text, L"hazel") || contains(text, L"george") || contains(text, L"susan") ||
            contains(text, L"ryan") || contains(text, L"sonia"))
            score += 10;
    } else {
        if (american) score = 55;
        else if (british) score = 25;
        if (contains(text, L"zira")) score += 10;
        else if (contains(text, L"david")) score += 8;
        else if (contains(text, L"mark")) score += 6;
    }
    if (score == 0 && (contains(text, L"english") || contains(text, L"en-us") ||
                       contains(text, L"en-gb")))
        score = 20;
    if (score == 0 && (contains(text, L"huihui") || contains(text, L"chinese") || contains(text, L"??")))
        score = 1;
    if (score == 0) score = 5;
    return score;
}

// The description of a SAPI voice token ("Microsoft Zira Desktop - English (United States)"),
// which is what SpGetDescription() reads out of the token's default value.
std::wstring tokenDescription(ISpObjectToken* token) {
    if (!token) return {};
    for (const wchar_t* key : {static_cast<const wchar_t*>(nullptr), L"Name"}) {
        WCHAR* value = nullptr;
        if (SUCCEEDED(token->GetStringValue(key, &value)) && value) {
            std::wstring text = value;
            CoTaskMemFree(value);
            if (!text.empty()) return text;
        }
    }
    return {};
}

bool selectVoice(ISpVoice* voice, const std::wstring& wanted, Accent accent) {
    if (!voice) return false;
    ISpObjectTokenCategory* category = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                IID_ISpObjectTokenCategory,
                                reinterpret_cast<void**>(&category))) ||
        !category)
        return false;
    bool ok = false;
    if (SUCCEEDED(category->SetId(SPCAT_VOICES, FALSE))) {
        IEnumSpObjectTokens* tokens = nullptr;
        // Enumerate every token (not only Language=409): a GB voice may be tagged with the
        // user's UI language, and the score below decides which one fits the accent.
        if (SUCCEEDED(category->EnumTokens(nullptr, nullptr, &tokens)) && tokens) {
            ULONG count = 0;
            tokens->GetCount(&count);
            ISpObjectToken* best = nullptr;
            int bestScore = 0;
            for (ULONG i = 0; i < count; ++i) {
                ISpObjectToken* token = nullptr;
                if (FAILED(tokens->Item(i, &token)) || !token) continue;
                const std::wstring text = tokenDescription(token);
                const int score = scoreVoice(text, wanted, accent);
                if (score > bestScore) {
                    if (best) best->Release();
                    best = token;
                    bestScore = score;
                } else {
                    token->Release();
                }
            }
            if (best) {
                ok = SUCCEEDED(voice->SetVoice(best));
                best->Release();
            }
            tokens->Release();
        }
    }
    category->Release();
    return ok;
}

class SystemBackend : public Backend {
public:
    ~SystemBackend() override { shutdown(); }

    bool speak(const std::wstring& text, const std::wstring& voice, Accent accent) override {
        if (text.empty()) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (quit_) return false;
            pending_ = text;
            voice_ = voice;
            accent_ = accent;
            hasJob_ = true;
            stop_ = false;
            speaking_ = true;
        }
        if (!thread_.joinable()) thread_ = std::thread(&SystemBackend::worker, this);
        cv_.notify_one();
        return true;
    }

    void stop() override {
        stop_ = true;
        speaking_ = false;
    }

    bool speaking() const override { return speaking_.load(); }

private:
    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            quit_ = true;
            hasJob_ = false;
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    void worker() {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ISpVoice* voice = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                       reinterpret_cast<void**>(&voice))))
            selectVoice(voice, std::wstring(), Accent::Us);   // get a voice ready, first word quick
        for (;;) {
            std::wstring text, wanted;
            Accent accent{Accent::Us};
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return quit_ || hasJob_; });
                if (quit_ && !hasJob_) break;
                text = pending_;
                wanted = voice_;
                accent = accent_;
                hasJob_ = false;
            }
            if (voice) {
                selectVoice(voice, wanted, accent);
                // SPF_IS_NOT_XML: the popped-up text is a word or a phrase, never SSML, and a
                // word like "R&D" must not turn into a markup error.
                const HRESULT hr = voice->Speak(text.c_str(),
                                                SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML,
                                                nullptr);
                if (SUCCEEDED(hr)) {
                    while (voice->WaitUntilDone(80) == S_FALSE) {
                        if (stop_.load()) {
                            voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
                            break;
                        }
                    }
                }
            }
            stop_ = false;
            speaking_ = false;
        }
        if (voice) voice->Release();
        if (SUCCEEDED(com)) CoUninitialize();
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::wstring pending_, voice_;
    Accent accent_{Accent::Us};
    bool hasJob_{};
    bool quit_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> speaking_{false};
    std::thread thread_;
};

// ---------- Piper (offline neural voices) ----------

std::wstring pathJoin(const std::wstring& dir, const wchar_t* tail) {
    if (dir.empty()) return {};
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + tail;
    return dir + L"\\" + tail;
}

std::wstring exeDir() {
    wchar_t buffer[2048]{};
    const DWORD n = GetModuleFileNameW(nullptr, buffer, DWORD(std::size(buffer)));
    if (!n || n >= std::size(buffer)) return {};
    std::wstring path(buffer, n);
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

// One voice model of an accent: "<prefix>*.onnx" (with its .onnx.json next to it) under
// <dir>\voices or directly in <dir>. Lexicographically first keeps the choice deterministic.
std::wstring findVoiceModel(const std::wstring& dir, const wchar_t* prefix) {
    const std::wstring lowerPrefix = lower(prefix);
    for (const wchar_t* sub : {L"voices", L""}) {
        const std::wstring folder = sub[0] ? pathJoin(dir, sub) : dir;
        if (!isDirectory(folder)) continue;
        std::error_code ec;
        std::vector<std::wstring> names;
        for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
            const std::wstring name = entry.path().filename().wstring();
            const std::wstring lowered = lower(name);
            if (lowered.size() > lowerPrefix.size() + 5 &&
                lowered.rfind(lowerPrefix, 0) == 0 &&
                lowered.compare(lowered.size() - 5, 5, L".onnx") == 0)
                names.push_back(entry.path().wstring());
        }
        std::sort(names.begin(), names.end());
        for (const auto& model : names) {
            if (isFile(model + L".json")) return model;
        }
    }
    return {};
}

struct VoiceModels {
    std::wstring uk, us;
    bool complete() const { return !uk.empty() && !us.empty(); }
};

VoiceModels voiceModels(const std::wstring& dir) {
    return {findVoiceModel(dir, L"en_GB-"), findVoiceModel(dir, L"en_US-")};
}

std::wstring cacheDir() {
    wchar_t buffer[2048]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, DWORD(std::size(buffer)));
    std::wstring base = (n && n < std::size(buffer)) ? std::wstring(buffer, n) : std::wstring();
    if (base.empty()) {
        wchar_t temp[MAX_PATH]{};
        const DWORD m = GetTempPathW(MAX_PATH, temp);
        if (m && m < MAX_PATH) base = std::wstring(temp, m);
    }
    if (base.empty()) return {};
    std::wstring dir = pathJoin(base, L"ReadingAssistant");
    dir = pathJoin(dir, L"tts");
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
    return dir;
}

std::string toUtf8Text(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0,
                                      nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// Stable 64-bit FNV-1a of accent + text: one cache file per word and accent, no injection
// through the word into the file name.
std::wstring cacheStem(Accent accent, const std::wstring& text) {
    std::uint64_t h = 1469598103934665603ULL;
    auto add = [&h](const std::wstring& value) {
        for (wchar_t c : value) {
            h ^= static_cast<std::uint64_t>(c & 0xff);
            h *= 1099511628211ULL;
            h ^= static_cast<std::uint64_t>((c >> 8) & 0xff);
            h *= 1099511628211ULL;
        }
        h ^= 0xff;
        h *= 1099511628211ULL;
    };
    add(accent == Accent::Uk ? L"gb" : L"us");
    add(text);
    wchar_t buf[32]{};
    swprintf_s(buf, L"%016llx", static_cast<unsigned long long>(h));
    return buf;
}

// Duration (ms) read from the WAV header; 0 when the file is not a readable WAV.
int wavDurationMs(const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) return 0;
    char header[12]{};
    if (!in.read(header, 12) || std::string(header, 4) != "RIFF" ||
        std::string(header + 8, 4) != "WAVE")
        return 0;
    std::uint32_t byteRate = 0;
    std::uint32_t dataSize = 0;
    for (;;) {
        char chunk[8]{};
        if (!in.read(chunk, 8)) break;
        std::uint32_t size = 0;
        std::memcpy(&size, chunk + 4, 4);
        const std::string id(chunk, 4);
        if (id == "fmt ") {
            char fmt[16]{};
            if (size < 16 || !in.read(fmt, 16)) break;
            std::memcpy(&byteRate, fmt + 8, 4);
            const std::uint32_t remaining = size - 16;
            if (remaining) in.seekg(remaining, std::ios::cur);
        } else if (id == "data") {
            dataSize = size;
            break;
        } else {
            in.seekg(size + (size & 1), std::ios::cur);
        }
        if (!in) break;
    }
    if (byteRate == 0 || dataSize == 0) return 0;
    const double seconds = double(dataSize) / double(byteRate);
    return int(seconds * 1000.0);
}

bool validWav(const std::wstring& path) {
    return isFile(path) && wavDurationMs(path) > 0;
}

void pruneCache(const std::wstring& dir) {
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::wstring name = lower(entry.path().filename().wstring());
        if (name.size() > 4 && name.compare(name.size() - 4, 4, L".wav") == 0)
            files.emplace_back(entry.last_write_time(ec), entry.path());
    }
    if (files.size() <= 400) return;
    std::sort(files.begin(), files.end());
    const size_t remove = files.size() - 300;
    for (size_t i = 0; i < remove; ++i) std::filesystem::remove(files[i].second, ec);
}

class PiperBackend : public Backend {
public:
    PiperBackend(std::wstring dir, VoiceModels models) : dir_(std::move(dir)) {
        models_[0] = std::move(models.uk);
        models_[1] = std::move(models.us);
        cacheDir_ = cacheDir();
    }
    ~PiperBackend() override { shutdown(); }

    bool speak(const std::wstring& text, const std::wstring& /*voice*/, Accent accent) override {
        if (text.empty()) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (quit_) return false;
            cancelCurrentLocked();          // a new request replaces the one in flight
            jobText_ = text;
            jobAccent_ = accent;
            hasJob_ = true;
            stop_ = false;
            speaking_ = true;
            ++generation_;
        }
        if (!thread_.joinable()) thread_ = std::thread(&PiperBackend::worker, this);
        cv_.notify_one();
        return true;
    }

    void stop() override {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        speaking_ = false;
        cancelCurrentLocked();
    }

    bool speaking() const override { return speaking_.load(); }

private:
    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            quit_ = true;
            hasJob_ = false;
            stop_ = true;
            cancelCurrentLocked();
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    // Must be called with mutex_ held: silences the player and kills a synthesis in flight.
    void cancelCurrentLocked() {
        PlaySoundW(nullptr, nullptr, 0);
        std::lock_guard<std::mutex> lock(procMutex_);
        if (proc_) {
            TerminateProcess(proc_, 1);
            CloseHandle(proc_);
            proc_ = nullptr;
        }
    }

    bool cancelled(unsigned generation) {
        std::lock_guard<std::mutex> lock(mutex_);
        return quit_ || stop_ || generation_ != generation;
    }

    // Runs piper.exe for `text`/`accent`, writes the WAV into the cache (or reuses a cached
    // one). Returns the WAV path, empty on failure or cancellation.
    std::wstring synthesize(const std::wstring& text, Accent accent, unsigned generation) {
        const std::wstring& model = models_[int(accent)];
        if (model.empty() || cacheDir_.empty()) return {};
        const std::wstring cachePath = cacheDir_ + L"\\" + cacheStem(accent, text) + L".wav";
        if (validWav(cachePath)) return cachePath;
        const std::wstring tempPath = cachePath + L"." + std::to_wstring(GetCurrentProcessId()) +
                                      L".tmp.wav";
        DeleteFileW(tempPath.c_str());

        const std::wstring exe = pathJoin(dir_, L"piper.exe");
        std::wstring command = L"\"" + exe + L"\" --model \"" + model + L"\" --output_file \"" +
                               tempPath + L"\"";
        SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE stdinRead = nullptr, stdinWrite = nullptr;
        if (!CreatePipe(&stdinRead, &stdinWrite, &inheritable, 0)) return {};
        // The child gets the read end (its stdin); the write end stays ours alone, so closing
        // it after the text is written delivers EOF to piper.
        SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);
        HANDLE devNull = CreateFileW(L"NUL", GENERIC_WRITE | GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = stdinRead;
        si.hStdOutput = devNull;
        si.hStdError = devNull;
        PROCESS_INFORMATION pi{};
        const BOOL started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                                            CREATE_NO_WINDOW, nullptr, dir_.c_str(), &si, &pi);
        CloseHandle(stdinRead);
        if (devNull != INVALID_HANDLE_VALUE) CloseHandle(devNull);
        if (!started) {
            CloseHandle(stdinWrite);
            return {};
        }
        {
            std::lock_guard<std::mutex> lock(procMutex_);
            proc_ = pi.hProcess;            // cancelled by stop() through this handle
        }
        const std::string input = toUtf8Text(text) + "\n";
        DWORD written = 0;
        WriteFile(stdinWrite, input.data(), DWORD(input.size()), &written, nullptr);
        CloseHandle(stdinWrite);

        const DWORD wait = WaitForSingleObject(pi.hProcess, 15000);
        bool ok = false;
        if (wait == WAIT_OBJECT_0) {
            DWORD code = 1;
            ok = GetExitCodeProcess(pi.hProcess, &code) && code == 0;
        } else {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
        }
        {
            std::lock_guard<std::mutex> lock(procMutex_);
            if (proc_ == pi.hProcess) proc_ = nullptr;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (!ok || cancelled(generation)) {
            DeleteFileW(tempPath.c_str());
            return {};
        }
        if (!validWav(tempPath)) {
            DeleteFileW(tempPath.c_str());
            return {};
        }
        MoveFileExW(tempPath.c_str(), cachePath.c_str(), MOVEFILE_REPLACE_EXISTING);
        pruneCache(cacheDir_);
        return validWav(cachePath) ? cachePath : std::wstring();
    }

    void worker() {
        for (;;) {
            std::wstring text;
            Accent accent{Accent::Us};
            unsigned generation{};
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return quit_ || hasJob_; });
                if (quit_ && !hasJob_) break;
                text = jobText_;
                accent = jobAccent_;
                generation = generation_;
                hasJob_ = false;
            }
            const std::wstring wav = synthesize(text, accent, generation);
            if (!wav.empty() && !cancelled(generation)) {
                const int durationMs = wavDurationMs(wav);
                PlaySoundW(wav.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
                const auto deadline =
                    Clock::now() + std::chrono::milliseconds(durationMs > 0 ? durationMs + 80 : 1500);
                while (Clock::now() < deadline && !cancelled(generation)) Sleep(15);
                if (!cancelled(generation)) PlaySoundW(nullptr, nullptr, 0);
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (generation_ == generation) {
                stop_ = false;
                speaking_ = false;
            }
        }
    }

    std::wstring dir_;
    std::wstring models_[2];        // [Uk, Us]
    std::wstring cacheDir_;
    std::mutex mutex_;              // job slot, generation, speaking
    std::mutex procMutex_;          // piper.exe process handle
    HANDLE proc_{};
    std::condition_variable cv_;
    std::wstring jobText_;
    Accent jobAccent_{Accent::Us};
    bool hasJob_{};
    bool quit_{};
    bool stop_{};
    unsigned generation_{};
    std::atomic<bool> speaking_{false};
    std::thread thread_;
};
} // namespace

const wchar_t* accentKey(Accent accent) { return accent == Accent::Uk ? L"uk" : L"us"; }

bool parseAccent(const std::wstring& text, Accent* out) {
    const std::wstring value = lower(text);
    if (value == L"uk" || value == L"gb" || value == L"en-gb" || value == L"british") {
        if (out) *out = Accent::Uk;
        return true;
    }
    if (value == L"us" || value == L"en-us" || value == L"american") {
        if (out) *out = Accent::Us;
        return true;
    }
    return false;
}

std::shared_ptr<Backend> systemBackend() { return std::make_shared<SystemBackend>(); }

std::wstring piperDir() {
    std::vector<std::wstring> candidates;
    wchar_t env[2048]{};
    const DWORD n = GetEnvironmentVariableW(L"READING_ASSISTANT_PIPER_DIR", env, DWORD(std::size(env)));
    if (n && n < std::size(env)) candidates.emplace_back(env);
    const std::wstring exe = exeDir();
    if (!exe.empty()) {
        std::filesystem::path dir(exe);
        for (int up = 0; up < 4; ++up) {
            candidates.push_back((dir / L"runtime" / L"piper").wstring());
            dir = dir.parent_path();
            if (dir.empty()) break;
        }
    }
    wchar_t cwd[2048]{};
    const DWORD m = GetCurrentDirectoryW(DWORD(std::size(cwd)), cwd);
    if (m && m < std::size(cwd)) candidates.push_back(pathJoin(cwd, L"runtime\\piper"));
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        std::error_code ec;
        if (!isFile(std::filesystem::path(candidate) / L"piper.exe")) continue;
        if (!voiceModels(candidate).complete()) continue;
        return candidate;
    }
    return {};
}

std::shared_ptr<Backend> piperBackend(const std::wstring& dir) {
    if (dir.empty() || !isFile(pathJoin(dir, L"piper.exe"))) return nullptr;
    VoiceModels models = voiceModels(dir);
    if (!models.complete()) return nullptr;
    // Absolute paths: piper.exe runs with <dir> as its working directory, so a relative
    // --model / --output_file written from the caller's cwd would resolve against that.
    std::error_code ec;
    const std::wstring absoluteDir = std::filesystem::absolute(dir, ec).wstring();
    const std::wstring absoluteUk = std::filesystem::absolute(models.uk, ec).wstring();
    const std::wstring absoluteUs = std::filesystem::absolute(models.us, ec).wstring();
    if (ec) return nullptr;
    return std::make_shared<PiperBackend>(absoluteDir, VoiceModels{absoluteUk, absoluteUs});
}

std::shared_ptr<Backend> bestBackend() {
    const std::wstring dir = piperDir();
    if (!dir.empty()) {
        if (auto backend = piperBackend(dir)) return backend;
    }
    return systemBackend();
}
} // namespace reader::app::speech
