#include "capture/automation.h"
#include <objbase.h>
#include <chrono>
#include <iostream>
#include <string_view>
#include <iomanip>

using namespace reader;
using namespace std::chrono;

// Only these public fixture sentences may be printed. Unknown text stays in memory.
bool fixture(View s) {
    if (s.size() < 3) return false;
    for (View sentence : {L"She saw him duck as a duck flew past.",
        L"She found his attitude rather trying.", L"He took her silence for granted.",
        L"The proposal that the reviewers had rejected was adopted after the evidence changed.",
        L"By validity we mean that the conclusion follows from the premises.",
        L"“How thoughtful,” she said, looking at the empty envelope.", L"charge",
        L"The inter-\nnational group met again.", L"The international group met again.",
        L"The reader closed the book."}) {
        if (sentence.find(s) != View::npos) return true;
    }
    return false;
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
    if (sample && s.aligned() && fixture(s.context) && s.context.find_first_of(L"\r\n\"\\") == Text::npos) {
        std::cout << ",\"selected\":\"" << utf8(s.selected) << "\",\"context\":\""
                  << utf8(s.context) << "\"";
    }
    std::cout << "}\n";
    CoUninitialize();
    return 0;
}
