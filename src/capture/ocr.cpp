#include "capture/ocr.h"
#include <algorithm>
#include <wincodec.h>
#include <wrl/client.h>
#include <fstream>
#include <chrono>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <thread>

namespace reader {
namespace {
using Clock = std::chrono::steady_clock;
// 我们自己浮窗的窗口类名（含受保护提示）。它显示的是本程序自己的输出，不参与 OCR。
constexpr wchar_t kOverlayClass[] = L"ReadingAssistantPopup";

long long elapsedMs(Clock::time_point from) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count();
}

bool isFile(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool isDirectory(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring dirOf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

std::wstring joinPath(const std::wstring& dir, const wchar_t* name) {
    if (dir.empty()) return {};
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

std::wstring modulePath() {
    wchar_t buffer[1024]{};
    const DWORD n = GetModuleFileNameW(nullptr, buffer, DWORD(std::size(buffer)));
    return (n && n < std::size(buffer)) ? std::wstring(buffer, n) : std::wstring{};
}

std::wstring cwdPath() {
    wchar_t buffer[1024]{};
    const DWORD n = GetCurrentDirectoryW(DWORD(std::size(buffer)), buffer);
    return (n && n < std::size(buffer)) ? std::wstring(buffer, n) : std::wstring{};
}

// 目录或 exe 路径都能接受；tessdata 目录必须存在，否则 Tesseract 什么都识别不了。
TesseractPaths acceptTesseract(std::wstring candidate) {
    while (candidate.size() >= 2 && candidate.front() == L'"' && candidate.back() == L'"')
        candidate = candidate.substr(1, candidate.size() - 2);
    if (candidate.empty()) return {};
    if (isDirectory(candidate)) {
        candidate = joinPath(candidate, L"tesseract.exe");
    }
    if (!isFile(candidate)) return {};
    const std::wstring tessdata = joinPath(dirOf(candidate), L"tessdata");
    if (!isFile(joinPath(tessdata, L"eng.traineddata")) ||
        !isFile(joinPath(tessdata, L"configs\\tsv"))) return {};
    return {candidate, tessdata};
}

// Windows 命令行规则：路径用引号包住，内部引号与结尾反斜杠要转义。
std::wstring quote(const std::wstring& text) {
    std::wstring out{L'"'};
    size_t backslashes = 0;
    for (wchar_t c : text) {
        if (c == L'\\') { ++backslashes; continue; }
        if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += c;
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}

// 识别结果里的坏字节不该让整段作废，这里先严格解码，失败再宽松解码。
Text decodeUtf8(std::string_view text) {
    if (text.empty()) return {};
    const int size = int(std::min<size_t>(text.size(), 1u << 20));
    const int strict = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (strict > 0) {
        Text out(size_t(strict), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, out.data(), strict);
        return out;
    }
    const int loose = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    if (loose <= 0) return {};
    Text out(size_t(loose), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), loose);
    return out;
}

int parseNumber(View text) {
    if (text.empty() || text.size() > 9) return -1;
    int value = 0;
    for (wchar_t c : text) {
        if (c < L'0' || c > L'9') return -1;
        value = value * 10 + int(c - L'0');
    }
    return value;
}

// conf 列是形如 "93.961380" / "-1" 的文本；本地化的数字解析器会把小数点弄坏，所以手写。
double parseConfidence(View text) {
    if (text.empty()) return -1.0;
    bool negative = false;
    size_t i = 0;
    if (text[0] == L'-') { negative = true; i = 1; }
    double value = 0;
    double scale = 0.1;
    bool dot = false, any = false;
    for (; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'.' && !dot) { dot = true; continue; }
        if (c < L'0' || c > L'9') return -1.0;
        any = true;
        if (dot) { value += double(c - L'0') * scale; scale *= 0.1; }
        else value = value * 10 + double(c - L'0');
    }
    if (!any) return -1.0;
    return negative ? -value : value;
}

// 与悬停取词同一套字符规则：字母数字算词，撇号/连字符算词内连接。
bool wordChar(wchar_t c) {
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
           (c >= L'0' && c <= L'9') || (c >= 0x80 && iswalpha(c));
}
bool wordConnector(wchar_t c) {
    return c == L'\'' || c == L'\u2019' || c == L'-' || c == L'\u2010' || c == L'\u2011';
}

// 指针到矩形的切比雪夫距离：落在矩形内（半开区间，与 PtInRect 一致）时为 0。
int edgeDistance(const RECT& rect, POINT point) {
    int dx = 0, dy = 0;
    if (point.x < rect.left) dx = rect.left - point.x;
    else if (point.x >= rect.right) dx = point.x - rect.right + 1;
    if (point.y < rect.top) dy = rect.top - point.y;
    else if (point.y >= rect.bottom) dy = point.y - rect.bottom + 1;
    return std::max(dx, dy);
}

long long pointDelta(int a, int b) {
    const long long delta = static_cast<long long>(a) - static_cast<long long>(b);
    return delta < 0 ? -delta : delta;
}

bool ownOverlay(HWND window) {
    wchar_t cls[64]{};
    const int n = GetClassNameW(window, cls, int(std::size(cls)));
    return n > 0 && View(cls, size_t(n)) == kOverlayClass;
}

// Bilinear 2x with pixel centres at quarter offsets, preserving BMP bottom-up order.
OcrFrame enlarge(const OcrFrame& src) {
    OcrFrame dst;
    dst.width = 2 * src.width;
    dst.height = 2 * src.height;
    dst.stride = bmpStride(dst.width);
    dst.bits.resize(dst.stride * dst.height);
    for (int y = 0; y < dst.height; ++y) {
        const int row = y / 2;
        const auto* a = src.bits.data() + row * src.stride;
        const auto* b = src.bits.data() + std::clamp(row + (y % 2 ? 1 : -1), 0, src.height - 1) * src.stride;
        auto* out = dst.bits.data() + y * dst.stride;
        for (int x = 0; x < dst.width; ++x) {
            const int i = (x / 2) * 3;
            const int j = std::clamp(x / 2 + (x % 2 ? 1 : -1), 0, src.width - 1) * 3;
            for (int c = 0; c < 3; ++c)
                *out++ = static_cast<unsigned char>((9*a[i+c] + 3*b[i+c] + 3*a[j+c] + b[j+c] + 8) / 16);
        }
    }
    return dst;
}

OcrFrame grabFrame(const RECT& rect) {
    OcrFrame frame;
    const int width = int(rect.right - rect.left);
    const int height = int(rect.bottom - rect.top);
    // 只抓 kOcrCropWidth × kOcrCropHeight 这一小块；异常尺寸直接放弃，别去分配几十兆。
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return frame;
    const HDC screen = GetDC(nullptr);
    if (!screen) return frame;
    const HDC memory = CreateCompatibleDC(screen);
    if (!memory) { ReleaseDC(nullptr, screen); return frame; }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = height; // 正数：bottom-up
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels{};
    const HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    bool copied = false;
    if (bitmap && pixels) {
        const HGDIOBJ previous = SelectObject(memory, bitmap);
        copied = BitBlt(memory, 0, 0, width, height, screen, rect.left, rect.top, SRCCOPY) != FALSE;
        GdiFlush();
        if (copied) {
            frame.width = width;
            frame.height = height;
            frame.stride = bmpStride(width);
            const auto* bytes = static_cast<const unsigned char*>(pixels);
            frame.bits.assign(bytes, bytes + frame.stride * size_t(height));
        }
        if (previous) SelectObject(memory, previous);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return frame;
}

bool writeAll(HANDLE file, const void* data, size_t size) {
    const auto* at = static_cast<const unsigned char*>(data);
    while (size) {
        DWORD written{};
        if (!WriteFile(file, at, DWORD(std::min<size_t>(size, 1u << 20)), &written, nullptr) || !written)
            return false;
        at += written;
        size -= written;
    }
    return true;
}

struct Handle {
    HANDLE value{};
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

struct ProcessResult {
    bool started{};
    bool timeout{};
    bool cancelled{};
    unsigned long exitCode{1};
    std::string output;
};

// Only the local engine receives this image. Do not create screenshot files even on
// failure. A separate writer keeps cancellation and timeout live when stdin is full.
ProcessResult runProcess(const std::wstring& exe, std::wstring command,
                         std::span<const unsigned char> png, const std::atomic<bool>* cancel) {
    ProcessResult result;
    if (cancel && cancel->load()) {
        result.cancelled = true;
        return result;
    }
    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle readEnd, writeEnd, input, sender, nul;
    if (!CreatePipe(&readEnd.value, &writeEnd.value, &inherit, 0) ||
        !SetHandleInformation(readEnd.value, HANDLE_FLAG_INHERIT, 0) ||
        !CreatePipe(&input.value, &sender.value, &inherit, 0) ||
        !SetHandleInformation(sender.value, HANDLE_FLAG_INHERIT, 0)) return result;
    nul.value = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            &inherit, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul.value == INVALID_HANDLE_VALUE) return result;

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = input.value;
    startup.hStdOutput = writeEnd.value;
    startup.hStdError = nul.value;
    PROCESS_INFORMATION process{};
    const std::wstring cwd = dirOf(exe);
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, cwd.empty() ? nullptr : cwd.c_str(), &startup, &process)) return result;
    Handle child;
    child.value = process.hProcess;
    CloseHandle(process.hThread);
    writeEnd.reset();
    input.reset();
    nul.reset();
    result.started = true;
    const auto start = Clock::now();
    bool sent = false;
    std::thread writer([&] {
        sent = writeAll(sender.value, png.data(), png.size());
        sender.reset(); // EOF lets Tesseract start decoding.
    });
    // Drain output during recognition and once more after exit, without blocking on
    // unrelated processes that might have inherited a duplicate pipe handle.
    const auto drain = [&] {
        char buffer[8192];
        DWORD waiting{}, got{};
        while (PeekNamedPipe(readEnd.value, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
            if (result.output.size() + waiting > (1u << 20)) return false;
            if (!ReadFile(readEnd.value, buffer, std::min<DWORD>(sizeof(buffer), waiting),
                          &got, nullptr) || !got) break;
            result.output.append(buffer, got);
        }
        return true;
    };
    for (;;) {
        const DWORD wait = WaitForSingleObject(child.value, 25);
        result.cancelled = cancel && cancel->load();
        result.timeout = wait == WAIT_TIMEOUT && elapsedMs(start) >= kOcrTimeoutMs;
        if (wait == WAIT_FAILED || result.timeout || result.cancelled || !drain()) {
            TerminateProcess(child.value, 1);
            WaitForSingleObject(child.value, 3000);
            break;
        }
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeProcess(child.value, &result.exitCode);
            break;
        }
    }
    if (result.cancelled || result.timeout || result.exitCode != 0)
        CancelSynchronousIo(writer.native_handle());
    writer.join();
    if (!sent) result.exitCode = 1;
    return result;
}

OcrScanResult recognizeImage(const TesseractPaths& engine, std::span<const unsigned char> png,
                             POINT cursor, POINT origin, OcrInfo* diagnostics, bool doubled,
                             const std::atomic<bool>* cancel, bool region = false) {
    const auto start = Clock::now();
    const std::wstring command = quote(engine.exe) + L" stdin stdout --tessdata-dir " +
        quote(engine.tessdata) + L" -l eng --psm " + (region ? L"6" : L"3") + L" --oem 1 tsv";
    const ProcessResult run = runProcess(engine.exe, command, png, cancel);
    if (diagnostics) {
        diagnostics->exitCode = run.exitCode;
        diagnostics->timedOut = run.timeout;
        diagnostics->cancelled = run.cancelled;
    }
    OcrScanResult scan;
    if (run.cancelled || !run.started || run.timeout || run.exitCode != 0) {
        scan.issue = run.cancelled ? Issue::Switched
                   : run.timeout ? Issue::Timeout : Issue::Unsupported;
        if (diagnostics) diagnostics->recognizeMs = elapsedMs(start);
        return scan;
    }
    scan = parseTsv(decodeUtf8(run.output), cursor, origin, doubled);
    if (diagnostics) {
        diagnostics->recognizeMs = elapsedMs(start);
        diagnostics->words = scan.words.size();
    }
    return scan;
}
} // namespace

TesseractPaths resolveTesseract() {
    // 1) 显式配置：目录或 exe 路径都可以。
    wchar_t buffer[1024]{};
    const DWORD n = GetEnvironmentVariableW(L"READING_ASSISTANT_TESSERACT", buffer,
                                            DWORD(std::size(buffer)));
    if (n && n < std::size(buffer)) {
        if (auto found = acceptTesseract(std::wstring(buffer, n)); found.found()) return found;
    }
    // 2) 程序旁边的 runtime（打包后的样子）；3) build\Release → 仓库根；4) 当前目录。
    const std::wstring beside = dirOf(modulePath());
    const std::wstring here = cwdPath();
    const std::wstring candidates[] = {
        joinPath(beside, L"runtime\\tesseract"),
        beside.empty() ? std::wstring{} : beside + L"\\..\\..\\runtime\\tesseract",
        joinPath(here, L"runtime\\tesseract"),
    };
    for (const std::wstring& candidate : candidates) {
        if (auto found = acceptTesseract(candidate); found.found()) return found;
    }
    return {};
}

size_t bmpStride(int width) {
    if (width <= 0) return 0;
    return (size_t(width) * 3 + 3) & ~size_t(3);
}

std::vector<unsigned char> encodeOcrPng(std::span<const unsigned char> bits, int width,
                                         int height, size_t stride) {
    if (width <= 0 || height <= 0 || stride != bmpStride(width) || stride > UINT_MAX ||
        size_t(height) > bits.size() / stride) return {};
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(UINT(width), UINT(height))) || FAILED(frame->SetResolution(72, 72)) ||
        FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR) return {};

    // The DIB is bottom-up. WIC consumes rows in display order.
    for (int y = height; y-- > 0;) {
        auto* row = const_cast<BYTE*>(bits.data() + size_t(y) * stride);
        if (FAILED(frame->WritePixels(1, UINT(stride), UINT(stride), row))) return {};
    }
    STATSTG stat{};
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit()) ||
        FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > (16u << 20) ||
        FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) return {};
    std::vector<unsigned char> png(stat.cbSize.LowPart);
    ULONG read{};
    if (FAILED(stream->Read(png.data(), ULONG(png.size()), &read)) || read != png.size()) return {};
    return png;
}

bool bmpIsBlack(const void* bits, int width, int height, size_t stride) {
    if (!bits || width <= 0 || height <= 0 || stride < size_t(width) * 3) return true;
    const auto* data = static_cast<const unsigned char*>(bits);
    const long long total = static_cast<long long>(width) * height;
    const long long step = total > 400000 ? total / 400000 : 1;
    for (long long i = 0; i < total; i += step) {
        const long long y = i / width, x = i % width;
        const unsigned char* pixel = data + size_t(y) * stride + size_t(x) * 3;
        if (pixel[0] > 12 || pixel[1] > 12 || pixel[2] > 12) return false;
    }
    return true;
}

OcrCrop ocrCropAround(POINT point) {
    OcrCrop crop;
    RECT work{};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    if (monitor && GetMonitorInfoW(monitor, &info)) {
        work = info.rcWork;
    } else {
        work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const int availableWidth = int(work.right - work.left);
    const int availableHeight = int(work.bottom - work.top);
    if (availableWidth <= 0 || availableHeight <= 0) return crop;
    const int width = std::min(kOcrCropWidth, availableWidth);
    const int height = std::min(kOcrCropHeight, availableHeight);
    // 先按指针居中，再夹进工作区；工作区不小于裁剪图时指针必然落在裁剪图里。
    LONG left = std::clamp<LONG>(point.x - width / 2, work.left, work.right - width);
    LONG top = std::clamp<LONG>(point.y - height / 2, work.top, work.bottom - height);
    crop.rect = {left, top, left + width, top + height};
    crop.offsetX = int(point.x - left);
    crop.offsetY = int(point.y - top);
    return crop;
}

OcrScanResult parseTsv(View tsv, POINT cursor, POINT origin, bool doubled) {
    OcrScanResult result;
    std::vector<OcrWord> parsed;
    int order = 0;
    size_t at = 0;
    while (at <= tsv.size()) {
        const size_t newline = tsv.find(L'\n', at);
        View row = newline == View::npos ? tsv.substr(at) : tsv.substr(at, newline - at);
        at = newline == View::npos ? tsv.size() + 1 : newline + 1;
        if (!row.empty() && row.back() == L'\r') row.remove_suffix(1);
        if (row.empty()) continue;
        // 前 11 个 tab 切出 12 列；最后一列 text 可能含空格甚至 tab，所以不再切分。
        View column[12]{};
        size_t cursorAt = 0;
        bool complete = true;
        for (int i = 0; i < 11; ++i) {
            const size_t tab = row.find(L'\t', cursorAt);
            if (tab == View::npos) { complete = false; break; }
            column[i] = row.substr(cursorAt, tab - cursorAt);
            cursorAt = tab + 1;
        }
        if (!complete) continue;            // 坏行（列数不足）直接忽略
        column[11] = row.substr(cursorAt);
        if (parseNumber(column[0]) != 5) continue; // 只要词级记录，表头与 page/block/line 行都跳过
        const double confidence = parseConfidence(column[10]);
        if (confidence < 0) continue;       // conf<0 的行不是可用词
        OcrWord word;
        word.block = parseNumber(column[2]);
        word.paragraph = parseNumber(column[3]);
        word.line = parseNumber(column[4]);
        word.left = parseNumber(column[6]);
        word.top = parseNumber(column[7]);
        word.width = parseNumber(column[8]);
        word.height = parseNumber(column[9]);
        word.conf = confidence;
        word.order = order++;
        if (word.width <= 0 || word.height <= 0) continue; // 空矩形选不中，也不该污染上下文
        if (doubled) {
            // Round outwards before hit testing. Slop and anchors stay in screen pixels.
            word.width = (word.width + (word.left & 1) + 1) / 2;
            word.height = (word.height + (word.top & 1) + 1) / 2;
            word.left /= 2;
            word.top /= 2;
        }
        // 控制字符会让句子边界与预算判断出错，统一换成空格。
        word.text = Text(column[11]);
        for (wchar_t& c : word.text) if (c < 0x20) c = L' ';
        if (trim(word.text).empty()) continue;             // 空文本忽略
        parsed.push_back(std::move(word));
    }

    // 阅读顺序：按 (block, paragraph, line) 升序，同一行保持 TSV 里的词序。
    std::stable_sort(parsed.begin(), parsed.end(), [](const OcrWord& a, const OcrWord& b) {
        if (a.block != b.block) return a.block < b.block;
        if (a.paragraph != b.paragraph) return a.paragraph < b.paragraph;
        if (a.line != b.line) return a.line < b.line;
        return a.order < b.order;
    });

    // 拼 context：同一行词间单空格，换行处用 \n；同时记下每个词的 UTF-16 区间。
    std::vector<Span> spans(parsed.size());
    for (size_t i = 0; i < parsed.size(); ++i) {
        if (i) {
            const OcrWord& previous = parsed[i - 1];
            const bool sameLine = parsed[i].block == previous.block &&
                                  parsed[i].paragraph == previous.paragraph &&
                                  parsed[i].line == previous.line;
            result.context += sameLine ? L' ' : L'\n';
        }
        const size_t start = result.context.size();
        result.context += parsed[i].text;
        spans[i] = {start, result.context.size()};
    }
    double confidenceSum = 0;
    for (const OcrWord& word : parsed) confidenceSum += word.conf;
    result.avgConf = parsed.empty() ? 0.0 : confidenceSum / double(parsed.size());
    result.words = std::move(parsed);
    if (result.words.empty()) {
        result.issue = Issue::Empty;
        return result;
    }

    // 目标词候选：OCR 常把前后标点粘在词上（"granted."），纯标点的词不能当目标。
    struct Target {
        size_t index;
        Span span;
        RECT rect;
        long long centerDist2;
        int edge;
    };
    std::vector<Target> targets;
    for (size_t i = 0; i < result.words.size(); ++i) {
        Span span = spans[i];
        while (span.start < span.end &&
               !wordChar(result.context[span.start]) && !wordConnector(result.context[span.start]))
            ++span.start;
        while (span.end > span.start &&
               !wordChar(result.context[span.end - 1]) && !wordConnector(result.context[span.end - 1]))
            --span.end;
        if (span.start >= span.end) continue;
        const OcrWord& word = result.words[i];
        const RECT rect = word.screenRect(origin);
        const POINT center = word.center(origin);
        const long long dx = pointDelta(cursor.x, center.x), dy = pointDelta(cursor.y, center.y);
        targets.push_back({i, span, rect, dx * dx + dy * dy, edgeDistance(rect, cursor)});
    }
    if (targets.empty()) {
        result.issue = Issue::Empty;
        return result;
    }
    // 1) 指针落在词矩形里的词（有多个时取中心最近的）；2) 否则取矩形外 ±kOcrEdgeSlack
    //    或中心距离 ≤ kOcrCenterSlack 的最近词；都没有就算失败。
    const Target* best = nullptr;
    for (const Target& target : targets) {
        if (target.edge != 0) continue;
        if (!best || target.centerDist2 < best->centerDist2) best = &target;
    }
    if (!best) {
        const long long centerSlack = static_cast<long long>(kOcrCenterSlack) * kOcrCenterSlack;
        for (const Target& target : targets) {
            if (target.edge > kOcrEdgeSlack && target.centerDist2 > centerSlack) continue;
            if (!best || target.edge < best->edge ||
                (target.edge == best->edge && target.centerDist2 < best->centerDist2))
                best = &target;
        }
    }
    if (!best) {
        result.issue = Issue::Empty;
        return result;
    }
    const OcrWord& word = result.words[best->index];
    result.targetSpan = best->span;
    result.targetText = Text(View(result.context).substr(best->span.start,
                                                         best->span.end - best->span.start));
    result.targetRect = best->rect;
    result.targetConf = word.conf;
    result.ok = word.conf >= kOcrMinConfidence;
    result.issue = result.ok ? Issue::Ok : Issue::Empty;
    return result;
}

// Solid backgrounds need no temporary file or Tesseract process.
bool flatCrop(const void* bits, int width, int height, size_t stride) {
    if (!bits || width <= 0 || height <= 0 || stride < size_t(width) * 3) return true;
    const auto* first = static_cast<const unsigned char*>(bits);
    for (int y = 0; y < height; ++y) {
        const auto* pixel = first + size_t(y) * stride;
        for (int x = 0; x < width; ++x, pixel += 3)
            if (pixel[0] != first[0] || pixel[1] != first[1] || pixel[2] != first[2]) return false;
    }
    return true;
}

// Estimate the height of the nearest ink band. Only upscale small, distinct
// lines, never the whole desktop. Contrast works on light and dark pages.
bool smallPrint(const unsigned char* bits, int width, int height, size_t stride, POINT offset) {
    if (!bits || offset.x < 0 || offset.x >= width || offset.y < 0 || offset.y >= height ||
        stride < size_t(width) * 3) return false;
    const int left = std::max(0, int(offset.x) - 70);
    const int right = std::min(width, int(offset.x) + 71);
    const int top = std::max(0, int(offset.y) - 24);
    const int bottom = std::min(height, int(offset.y) + 25);
    int start = -1, nearest = 7, band = 0;
    for (int y = top; y <= bottom; ++y) {
        int low = 255, high = 0;
        if (y < bottom) {
            const auto* row = bits + size_t(height - 1 - y) * stride;
            for (int x = left; x < right; ++x) {
                low = std::min(low, int(row[3*x + 1]));
                high = std::max(high, int(row[3*x + 1]));
            }
        }
        if (high - low >= 48) {
            if (start < 0) start = y;
        } else if (start >= 0) {
            const int distance = std::max({0, start - int(offset.y), int(offset.y) - y + 1});
            if (distance < nearest && y - start >= 4) {
                nearest = distance;
                band = y - start;
            }
            start = -1;
        }
    }
    return band > 0 && band <= 13;
}

Selection ocrSelection(const OcrScanResult& scan) {
    if (!scan.ok) {
        Selection pending{scan.issue};
        if (scan.issue == Issue::Empty && !scan.targetText.empty() && bare(scan.targetText)) {
            pending.snapshot.selected = scan.targetText;
            // Keep an aligned occurrence for correction, while the issue still
            // prevents a model request. A lone word needs no context field.
            auto draft = locate(scan.targetText, scan.context, scan.targetSpan);
            if (draft && draft.snapshot.level != Level::None)
                pending.snapshot = std::move(draft.snapshot);
        }
        return pending;
    }
    // Standalone headings are valid even without a sentence.
    return locate(scan.targetText, scan.context, scan.targetSpan, false, false, true);
}

OcrScanResult recognizeOcrFrame(const TesseractPaths& engine, OcrFrame frame, POINT point, POINT origin,
                                OcrInfo* diagnostics, const std::atomic<bool>* cancel, bool region) {
    OcrScanResult scan;
    const auto start = Clock::now();
    if (!frame.valid() || !engine.found()) {
        scan.issue = Issue::Unsupported;
        return scan;
    }
    if (flatCrop(frame.bits.data(), frame.width, frame.height, frame.stride) ||
        bmpIsBlack(frame.bits.data(), frame.width, frame.height, frame.stride)) return scan;
    const bool doubled = (region && frame.height <= 26) ||
        smallPrint(frame.bits.data(), frame.width, frame.height, frame.stride,
                   {point.x - origin.x, point.y - origin.y});
    if (doubled) frame = enlarge(frame);
    const auto png = encodeOcrPng(frame.bits, frame.width, frame.height, frame.stride);
    if (png.empty()) {
        scan.issue = Issue::Unsupported;
        return scan;
    }
    if (diagnostics) {
        diagnostics->doubled = doubled;
        diagnostics->captureMs = std::max(0LL, diagnostics->captureMs) + elapsedMs(start);
    }
    return recognizeImage(engine, png, point, origin, diagnostics, doubled, cancel, region);
}

bool validOcrRegion(const RECT& region) {
    const auto width = int64_t(region.right) - region.left;
    const auto height = int64_t(region.bottom) - region.top;
    return width >= 8 && height >= 8 && width <= 2400 && height <= 600 && width * height <= 1200000;
}

Selection regionSelection(const OcrScanResult& scan) {
    // parseTsv can miss the centre of a selection (e.g. the space between two
    // words). For an explicit region every recognized word matters, not just one.
    if (scan.issue != Issue::Ok && scan.issue != Issue::Empty) return {scan.issue};
    Text line;
    bool spaced = false, letters = false;
    for (wchar_t c : scan.context) {
        if (iswspace(c)) { spaced = true; continue; }
        if (!line.empty() && spaced) line += L' ';
        spaced = false;
        line += c;
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) letters = true;
    }
    return letters ? bare(line) : Selection{Issue::Empty};
}

Selection captureOcrRegion(HWND source, RECT region, OcrInfo* diagnostics,
                           const std::atomic<bool>* cancel) {
    if (diagnostics) { *diagnostics = OcrInfo{}; diagnostics->attempted = true; }
    if (!validOcrRegion(region)) return {Issue::TooLong};
    if (!source) return {Issue::Switched};
    // SetForegroundWindow queues activation on the other application's input
    // thread. Let it process that message, but never switch to a different source.
    if (GetForegroundWindow() != source) {
        DWORD_PTR ignored{};
        SendMessageTimeoutW(source, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 180, &ignored);
        if (GetForegroundWindow() != source) return {Issue::Switched};
    }
    DWORD pid{}, affinity{};
    GetWindowThreadProcessId(source, &pid);
    if (pid == GetCurrentProcessId() ||
        (GetWindowDisplayAffinity(source, &affinity) && affinity != WDA_NONE))
        return {Issue::Protected};
    const TesseractPaths engine = resolveTesseract();
    if (diagnostics) diagnostics->engineFound = engine.found();
    if (!engine.found()) return {Issue::Unsupported};
    const POINT center{region.left + (region.right - region.left) / 2,
                       region.top + (region.bottom - region.top) / 2};
    const auto visible = [&] {
        if ((cancel && cancel->load()) || GetForegroundWindow() != source) return false;
        for (LONG x : {region.left, center.x, region.right - 1}) {
            for (LONG y : {region.top, center.y, region.bottom - 1})
                if (GetAncestor(WindowFromPoint({x,y}), GA_ROOT) != source) return false;
        }
        return true;
    };
    if (!visible()) return {Issue::Switched};
    const Issue guard = checkRegionControls(source, region);
    if (guard != Issue::Ok) return {guard};
    if (!visible()) return {Issue::Switched};
    const auto start = Clock::now();
    OcrFrame frame = grabFrame(region);
    if (!frame.valid()) return {Issue::Unsupported};
    if (!visible()) return {Issue::Switched};
    if (diagnostics) diagnostics->captureMs = elapsedMs(start);
    auto scan = recognizeOcrFrame(engine, std::move(frame), center, {region.left,region.top},
                                  diagnostics, cancel, true);
    if (!visible()) return {Issue::Switched};
    return regionSelection(scan);
}

Capture captureOcrAt(HWND source, POINT point, OcrInfo* diagnostics, const std::atomic<bool>* cancel) {
    if (diagnostics) *diagnostics = OcrInfo{};
    if (diagnostics) diagnostics->attempted = true;
    if (!source || GetForegroundWindow() != source) return {{Issue::Switched}};
    // 自己的浮窗（含受保护提示）显示的是本程序的输出，不能当来源。
    if (ownOverlay(source)) return {{Issue::Protected}};
    const TesseractPaths engine = resolveTesseract();
    if (diagnostics) diagnostics->engineFound = engine.found();
    if (!engine.found()) return {{Issue::Unsupported}};
    const OcrCrop crop = ocrCropAround(point);
    if (!crop.valid()) return {{Issue::Unsupported}};

    const auto visible = [&] {
        return GetForegroundWindow() == source && GetAncestor(WindowFromPoint(point), GA_ROOT) == source;
    };
    if (!visible()) return {{Issue::Switched}};
    const auto captureStart = Clock::now();
    const RECT target{point.x, point.y, point.x + 1, point.y + 1};
    const auto guard = checkRegionControls(source, target);
    if (guard != Issue::Ok) return {{guard}};
    if (!visible()) return {{Issue::Switched}};
    OcrFrame frame = grabFrame(crop.rect);
    if (!frame.valid()) return {{Issue::Unsupported}};
    if (!visible()) return {{Issue::Switched}};
    if (diagnostics) diagnostics->captureMs = elapsedMs(captureStart);
    const OcrScanResult scan = recognizeOcrFrame(engine, std::move(frame), point,
                                                 {crop.rect.left, crop.rect.top}, diagnostics, cancel);
    if (GetForegroundWindow() != source) return {{Issue::Switched}};
    const Selection located = ocrSelection(scan);
    if (!located) return {located};

    Capture result{located};
    result.rect = scan.targetRect;
    result.before = located.snapshot.span.start;
    result.after = located.snapshot.context.size() - located.snapshot.span.end;
    // 和悬停取词同样的标记：controller 随后会对它做词典短语扩展。
    result.hover = true;
    result.leftClipped = false;
    result.rightClipped = false;
    return result;
}

OcrScanResult recognizeImageBytes(std::span<const unsigned char> image, POINT cursor, POINT origin,
                                 OcrInfo* diagnostics, const std::atomic<bool>* cancel) {
    if (diagnostics) *diagnostics = OcrInfo{};
    if (diagnostics) diagnostics->attempted = true;
    const TesseractPaths engine = resolveTesseract();
    if (diagnostics) diagnostics->engineFound = engine.found();
    if (engine.found() && !image.empty())
        return recognizeImage(engine, image, cursor, origin, diagnostics, false, cancel);
    OcrScanResult failed;
    failed.issue = Issue::Unsupported;
    return failed;
}

OcrScanResult recognizeFile(const std::wstring& image, POINT cursor, POINT origin,
                            OcrInfo* diagnostics) {
    std::ifstream file(std::filesystem::path(image), std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    std::vector<unsigned char> bytes;
    if (length > 0 && length <= (16 << 20)) {
        bytes.resize(size_t(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), length)) bytes.clear();
    }
    return recognizeImageBytes(bytes, cursor, origin, diagnostics);
}
} // namespace reader
