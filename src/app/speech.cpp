#include "app/speech.h"
#include <windows.h>
#include <objbase.h>
#include <sapi.h>
#include <atomic>
#include <condition_variable>
#include <cwctype>
#include <mutex>
#include <thread>

namespace reader::app::speech {
namespace {
std::wstring lower(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(towlower(c));
    return text;
}
bool contains(const std::wstring& haystack, const wchar_t* needle) {
    return haystack.find(needle) != std::wstring::npos;
}

// Higher is better. A voice the user named wins; then the two offline English desktop voices
// of a stock Windows install; then any English token; a Chinese voice is only used when
// nothing else is installed (a Chinese reading of an English word is worse than silence, but
// it still beats a dead button).
int scoreVoice(const std::wstring& description, const std::wstring& wanted) {
    const std::wstring text = lower(description);
    if (!wanted.empty() && contains(text, lower(wanted).c_str())) return 100;
    if (contains(text, L"zira")) return 60;
    if (contains(text, L"david")) return 50;
    if (contains(text, L"mark")) return 45;
    if (contains(text, L"english") || contains(text, L"en-us") || contains(text, L"en-gb")) return 20;
    if (contains(text, L"huihui") || contains(text, L"chinese") || contains(text, L"中文")) return 1;
    return 5;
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

bool selectVoice(ISpVoice* voice, const std::wstring& wanted) {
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
        // An explicit name may live on a non-English token; otherwise only English (409).
        const wchar_t* filter = wanted.empty() ? L"Language=409" : nullptr;
        if (SUCCEEDED(category->EnumTokens(filter, nullptr, &tokens)) && tokens) {
            ULONG count = 0;
            tokens->GetCount(&count);
            ISpObjectToken* best = nullptr;
            int bestScore = 0;
            for (ULONG i = 0; i < count; ++i) {
                ISpObjectToken* token = nullptr;
                if (FAILED(tokens->Item(i, &token)) || !token) continue;
                const std::wstring text = tokenDescription(token);
                const int score = scoreVoice(text, wanted);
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

    bool speak(const std::wstring& text, const std::wstring& voice) override {
        if (text.empty()) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (quit_) return false;
            pending_ = text;
            voice_ = voice;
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
            selectVoice(voice, std::wstring());   // get a voice ready, so the first word is quick
        for (;;) {
            std::wstring text, wanted;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return quit_ || hasJob_; });
                if (quit_ && !hasJob_) break;
                text = pending_;
                wanted = voice_;
                hasJob_ = false;
            }
            if (voice) {
                selectVoice(voice, wanted);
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
    bool hasJob_{};
    bool quit_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> speaking_{false};
    std::thread thread_;
};
} // namespace

std::shared_ptr<Backend> systemBackend() { return std::make_shared<SystemBackend>(); }
} // namespace reader::app::speech
