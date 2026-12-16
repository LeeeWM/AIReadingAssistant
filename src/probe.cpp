#include "capture/automation.h"
#include <objbase.h>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <iomanip>

using namespace reader;
using namespace std::chrono;

// Only these public fixture sentences may be printed. Unknown text stays in memory.
bool fixture(View s) {
    if (s.size() < 3) return false;
    std::wstring norm;
    norm.reserve(s.size());
    bool gap = false;
    for (wchar_t c : s) {
        if (c == L'\n' || c == L'\r' || c == L'\t' || c == L' ' || c == 0x2028 || c == 0x2029) {
            gap = !norm.empty();
            continue;
        }
        if (gap) { norm.push_back(L' '); gap = false; }
        norm.push_back(c);
    }
    const View text(norm);
    for (View sentence : {L"She saw him duck as a duck flew past.",
        L"She found his attitude rather trying.", L"He took her silence for granted.",
        L"The proposal that the reviewers had rejected was adopted after the evidence changed.",
        L"By validity we mean that the conclusion follows from the premises.",
        L"“How thoughtful,” she said, looking at the empty envelope.", L"charge",
        L"The inter- national group met again.", L"The international group met again.",
        L"The reader closed the book.", L"The archive held several unrelated examples.",
        L"The group met at dawn.", L"A train left the station.", L"No one saw the signal.",
        L"A distant bell rang twice."}) {
        if (text.find(sentence) != View::npos) return true;
    }
    return false;
}

std::string jsonEscape(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
            else out += char(c);
        }
    }
    return out;
}

int wmain(int argc, wchar_t** argv) {
    bool sample = argc == 2 && View(argv[1]) == L"--fixture";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetConsoleOutputCP(CP_UTF8);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    HWND source = GetForegroundWindow();
    auto seq = GetClipboardSequenceNumber();
    auto t = steady_clock::now();
    CaptureInfo info;
    auto result = capture(source, &info);
    auto ms = duration<double, std::milli>(steady_clock::now()-t).count();
    const auto& s = result.selection.snapshot;
    std::cout << std::boolalpha << std::fixed << std::setprecision(2)
              << "{\"ms\":" << ms << ",\"issue\":" << int(result.selection.issue)
              << ",\"status\":\"" << utf8(describe(result.selection.issue))
              << "\",\"focus\":" << (GetForegroundWindow()==source)
              << ",\"clipboard_unchanged\":" << (seq==GetClipboardSequenceNumber())
              << ",\"rect\":" << result.hasRect() << ",\"verified\":" << result.verifiedRange
              << ",\"before\":" << result.before << ",\"after\":" << result.after
              << ",\"level\":" << int(s.level) << ",\"mode\":" << int(s.mode)
              << ",\"start\":" << s.span.start << ",\"end\":" << s.span.end;
    std::cout << ",\"controls\":[" << info.focused << "," << info.provider << ","
              << info.enclosing << "],\"ranges\":" << info.ranges << ",\"pdf\":" << info.pdf;
    if (sample && s.aligned() && fixture(s.context)) {
        std::cout << ",\"selected\":\"" << jsonEscape(utf8(s.selected)) << "\",\"context\":\""
                  << jsonEscape(utf8(s.context)) << "\"";
    }
    std::cout << "}\n";
    CoUninitialize();
    return 0;
}
