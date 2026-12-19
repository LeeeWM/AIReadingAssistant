// Optional diagnostic, never samples the desktop. Uses the same DIB, adaptive
// enlargement, memory transport, OCR and hit testing as an actual pointer lookup.
#include "capture/ocr.h"
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace reader;
void require(bool ok) {
    if (!ok) throw std::runtime_error("Could not draw an OCR review sample");
}
struct Sample {
    const wchar_t* font;
    int pixels;
    bool italic{}, dark{}, columns{};
    int tilt{}; // tenths of a degree
};

OcrFrame sampleFrame(const Sample& sample) {
    OcrFrame frame{{}, kOcrCropWidth, kOcrCropHeight, bmpStride(kOcrCropWidth)};
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = frame.width;
    bmi.bmiHeader.biHeight = frame.height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 24;
    HDC dc = CreateCompatibleDC(nullptr);
    require(dc != nullptr);
    void* pixels{};
    HBITMAP bitmap = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &pixels, nullptr, 0);
    require(bitmap && pixels);
    auto oldBitmap = SelectObject(dc, bitmap);
    PatBlt(dc, 0, 0, frame.width, frame.height, sample.dark ? BLACKNESS : WHITENESS);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, sample.dark ? RGB(235,240,238) : RGB(22,24,23));
    HFONT font = CreateFontW(-sample.pixels, 0, sample.tilt, sample.tilt, FW_NORMAL,
                              DWORD(sample.italic), FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              DEFAULT_PITCH, sample.font);
    require(font != nullptr);
    auto oldFont = SelectObject(dc, font);
    const auto write = [&](const wchar_t* line, int x, int y) {
        require(TextOutW(dc, x, y, line, lstrlenW(line)));
    };
    const auto extent = [&](const wchar_t* line) {
        SIZE sz{};
        require(GetTextExtentPoint32W(dc, line, lstrlenW(line), &sz));
        return sz;
    };
    const auto target = extent(L"persistent");
    const int x = frame.width / 2 - extent(L"Her ").cx - target.cx / 2;
    const int y = (frame.height - target.cy) / 2;
    write(L"Her persistent efforts finally paid off.", x, y);
    if (sample.columns) {
        write(L"The reader turned the page.", 16, y);
        write(L"Before the clock struck six.", 16, y + target.cy + 10);
        write(L"She folded the last note.", x, y + target.cy + 10);
    }
    GdiFlush();
    const auto* bytes = static_cast<unsigned char*>(pixels);
    frame.bits.assign(bytes, bytes + frame.stride * frame.height);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBitmap);
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return frame;
}
} // namespace

int runOcrReview() {
    using namespace reader;
    const auto engine = resolveTesseract();
    if (!engine.found()) {
        std::cerr << "English OCR runtime missing\n";
        return 2;
    }
    const Sample samples[]{
        {L"Arial", 9}, {L"Arial", 11}, {L"Arial", 14}, {L"Arial", 24},
        {L"Times New Roman", 10}, {L"Times New Roman", 13}, {L"Times New Roman", 17},
        {L"Georgia", 12}, {L"Georgia", 20}, {L"Calibri", 10}, {L"Calibri", 16},
        {L"Consolas", 13}, {L"Segoe UI", 14, true}, {L"Times New Roman", 18, true},
        {L"Arial", 12, false, true}, {L"Segoe UI", 18, false, true},
        {L"Georgia", 12, false, false, true}, {L"Arial", 16, false, false, true},
        {L"Arial", 15, false, false, false, 16}, {L"Calibri", 19, false, false, false, -20}
    };
    int correct{}, review{};
    std::vector<long long> timings;
    using Clock = std::chrono::steady_clock;
    std::wcout << L"font\tpx\titalic\tdark\tcolumns\ttilt10x\tscale\tword\tconfidence\tms\n";
    for (const auto& sample : samples) {
        auto frame = sampleFrame(sample);
        const POINT point{frame.width / 2, frame.height / 2};
        OcrInfo info;
        const auto start = Clock::now();
        const auto scan = recognizeOcrFrame(engine, std::move(frame), point, {}, &info);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - start).count();
        const auto selection = ocrSelection(scan);
        if (selection && selection.snapshot.selected == L"persistent") ++correct;
        if (!selection) ++review;
        timings.push_back(elapsed);
        std::wcout << sample.font << L'\t' << sample.pixels << L'\t' << sample.italic << L'\t'
                   << sample.dark << L'\t' << sample.columns << L'\t' << sample.tilt << L'\t'
                   << (info.doubled ? 2 : 1) << L'\t' << scan.targetText << L'\t'
                   << scan.targetConf << L'\t' << elapsed << L'\n';
    }
    std::sort(timings.begin(), timings.end());
    const size_t n = timings.size();
    std::wcout << L"exact=" << correct << L"/" << n << L" review=" << review
               << L" median_ms=" << (timings[(n-1)/2] + timings[n/2]) / 2.0
               << L" p95_ms=" << timings[(n*95-1)/100] << L"\n";
    return 0; // A report to inspect, not a fixed accuracy threshold across machines.
}
