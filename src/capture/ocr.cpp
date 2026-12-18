#include "capture/ocr.h"
#include <algorithm>
#include <atomic>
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

std::wstring absolutePath(const std::wstring& path) {
    wchar_t buffer[1024]{};
    const DWORD n = GetFullPathNameW(path.c_str(), DWORD(std::size(buffer)), buffer, nullptr);
    return (n && n < std::size(buffer)) ? std::wstring(buffer, n) : std::wstring{};
}

// 目录或 exe 路径都能接受；tessdata 目录必须存在，否则 Tesseract 什么都识别不了。
TesseractPaths acceptTesseract(std::wstring candidate) {
    while (candidate.size() >= 2 && candidate.front() == L'"' && candidate.back() == L'"')
        candidate = candidate.substr(1, candidate.size() - 2);
    if (candidate.empty()) return {};
    if (isDirectory(candidate)) {
        candidate = joinPath(candidate, L"tesseract.exe");
    } else if (!isFile(candidate)) {
        return {};
    }
    const std::wstring tessdata = joinPath(dirOf(candidate), L"tessdata");
    if (!isDirectory(tessdata)) return {};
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

struct Frame {
    std::vector<unsigned char> bits; // 24 位 BGR，bottom-up（正是 BMP 的存放顺序）
    int width{}, height{};
    size_t stride{};
    bool valid() const { return width > 0 && height > 0 && !bits.empty(); }
};

// Bilinear 2x with pixel centres at quarter offsets, preserving BMP bottom-up order.
Frame enlarge(const Frame& src) {
    Frame dst;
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

Frame grabFrame(const RECT& rect) {
    Frame frame;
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

// %LOCALAPPDATA%\ReadingAssistant\tmp\ocr-<pid>-<counter>.bmp，目录不存在则创建。
std::wstring tempBmpPath() {
    wchar_t buffer[1024]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, DWORD(std::size(buffer)));
    std::wstring base = (n && n < std::size(buffer)) ? std::wstring(buffer, n) : std::wstring{};
    if (base.empty()) {
        wchar_t temp[MAX_PATH]{};
        const DWORD m = GetTempPathW(MAX_PATH, temp);
        if (m && m < std::size(temp)) base.assign(temp, m);
    }
    if (base.empty()) return {};
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    const std::wstring dir = base + L"\\ReadingAssistant\\tmp";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
    if (!isDirectory(dir)) return {};
    static std::atomic<unsigned> counter{0};
    const unsigned seq = ++counter;
    return dir + L"\\ocr-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
           std::to_wstring(seq) + L".bmp";
}

// 临时文件无论成功、失败还是超时都要删掉。
struct TempFile {
    std::wstring path;
    TempFile() = default;
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    ~TempFile() { reset(); }
    void reset() {
        if (!path.empty()) DeleteFileW(path.c_str());
        path.clear();
    }
};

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

struct ProcessResult {
    bool started{};
    bool timeout{};
    unsigned long exitCode{};
    std::string output;
};

// 启动 tesseract：CREATE_NO_WINDOW，stdout 走管道单独读，stderr/stdin 指向 NUL。
// 总超时后 TerminateProcess 并等待退出，不留下孤儿进程；不经过 shell。
ProcessResult runProcess(const std::wstring& exe, std::wstring command, const std::wstring& cwd,
                         int timeoutMs) {
    ProcessResult result;
    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd{}, writeEnd{};
    if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) return result;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    const HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE) {
        CloseHandle(readEnd);
        CloseHandle(writeEnd);
        return result;
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nul;
    startup.hStdOutput = writeEnd;
    startup.hStdError = nul;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, cwd.empty() ? nullptr : cwd.c_str(),
                                        &startup, &process);
    CloseHandle(writeEnd);
    CloseHandle(nul);
    if (!created) {
        CloseHandle(readEnd);
        return result;
    }
    result.started = true;

    // stdout 由独立线程读空：子进程写满管道也不会卡在写调用上。
    std::thread reader([&] {
        char buffer[8192];
        DWORD got{};
        while (result.output.size() < (1u << 20) &&
               ReadFile(readEnd, buffer, DWORD(std::size(buffer)), &got, nullptr) && got)
            result.output.append(buffer, got);
    });
    const DWORD wait = WaitForSingleObject(process.hProcess,
                                           DWORD(timeoutMs < 0 ? 0 : timeoutMs));
    if (wait == WAIT_TIMEOUT) {
        result.timeout = true;
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 3000);
    }
    // 子进程已退出或被终止：管道写端没有别的持有者，读线程读到 EOF 后自己结束。
    reader.join();
    if (result.timeout) result.exitCode = 1;
    else if (!GetExitCodeProcess(process.hProcess, &result.exitCode)) result.exitCode = 1;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(readEnd);
    return result;
}

// 让 Tesseract 读一张图片并解析 TSV：命令行固定 tsv / eng / psm 3 / oem 1。
// 子进程起不来、超时、非零退出都折算成 issue，识别出来的文字不写进任何日志。
OcrScanResult recognizeImage(const TesseractPaths& engine, const std::wstring& image,
                             POINT cursor, POINT origin, OcrInfo* diagnostics, bool doubled = false) {
    const auto start = Clock::now();
    const std::wstring command = quote(engine.exe) + L" " + quote(image) +
        L" stdout --tessdata-dir " + quote(engine.tessdata) + L" -l eng --psm 3 --oem 1 tsv";
    const ProcessResult run = runProcess(engine.exe, command, dirOf(engine.exe), kOcrTimeoutMs);
    if (diagnostics) {
        diagnostics->exitCode = run.exitCode;
        diagnostics->timedOut = run.timeout;
    }
    OcrScanResult scan;
    if (!run.started || run.timeout || run.exitCode != 0) {
        scan.issue = !run.started ? Issue::Unsupported
                   : run.timeout   ? Issue::Timeout
                                   : Issue::Unsupported;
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

void bmpHeader(unsigned char* header, int width, int height, size_t stride) {
    if (!header) return;
    const size_t body = stride * size_t(height > 0 ? height : 0);
    const auto put = [&](size_t at, uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            header[at + size_t(i)] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    };
    put(0, 'B', 1);                       // "BM"
    put(1, 'M', 1);
    put(2, uint32_t(kOcrBmpHeaderBytes + body), 4); // 文件长度
    put(6, 0, 4);                         // 保留
    put(10, uint32_t(kOcrBmpHeaderBytes), 4); // 像素数据偏移
    put(14, 40, 4);                       // BITMAPINFOHEADER 长度
    put(18, uint32_t(width), 4);
    put(22, uint32_t(height), 4);         // 正数：bottom-up
    put(26, 1, 2);                        // 平面数
    put(28, 24, 2);                       // 位深
    put(30, 0, 4);                        // BI_RGB，不压缩
    put(34, uint32_t(body), 4);           // 图像数据长度
    put(38, 2835, 4);                     // 约 72 DPI
    put(42, 2835, 4);
    put(46, 0, 4);                        // 调色板颜色数
    put(50, 0, 4);                        // 重要颜色数
}

bool writeBmp(const std::wstring& path, const void* bits, int width, int height, size_t stride) {
    if (path.empty() || !bits || width <= 0 || height <= 0) return false;
    if (stride != bmpStride(width)) return false;
    if (stride > SIZE_MAX / size_t(height)) return false;
    unsigned char header[kOcrBmpHeaderBytes]{};
    bmpHeader(header, width, height, stride);
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = writeAll(file, header, sizeof(header)) &&
                    writeAll(file, bits, stride * size_t(height));
    CloseHandle(file);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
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
        if (scan.issue == Issue::Empty && !scan.targetText.empty() && bare(scan.targetText))
            pending.snapshot.selected = scan.targetText;
        return pending;
    }
    // Standalone headings are valid even without a sentence.
    return locate(scan.targetText, scan.context, scan.targetSpan, false, false, true);
}

Capture captureOcrAt(HWND source, POINT point, OcrInfo* diagnostics) {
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
    Frame frame = grabFrame(crop.rect);
    if (!frame.valid()) return {{Issue::Unsupported}};
    if (!visible()) return {{Issue::Switched}};
    if (flatCrop(frame.bits.data(), frame.width, frame.height, frame.stride)) return {{Issue::Empty}};
    // 全黑通常意味着抓到了受保护内容或抓屏失败，没有可识别的文字。
    if (bmpIsBlack(frame.bits.data(), frame.width, frame.height, frame.stride))
        return {{Issue::Empty}};
    const bool doubled = smallPrint(frame.bits.data(), frame.width, frame.height, frame.stride,
                                    {crop.offsetX, crop.offsetY});
    if (doubled) frame = enlarge(frame);
    if (diagnostics) diagnostics->doubled = doubled;
    TempFile temp;
    temp.path = tempBmpPath();
    if (temp.path.empty() ||
        !writeBmp(temp.path, frame.bits.data(), frame.width, frame.height, frame.stride))
        return {{Issue::Unsupported}};
    if (diagnostics) diagnostics->captureMs = elapsedMs(captureStart);

    const OcrScanResult scan = recognizeImage(engine, temp.path, point,
                                              {crop.rect.left, crop.rect.top}, diagnostics, doubled);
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

OcrScanResult recognizeFile(const std::wstring& image, POINT cursor, POINT origin,
                            OcrInfo* diagnostics) {
    if (diagnostics) *diagnostics = OcrInfo{};
    if (diagnostics) diagnostics->attempted = true;
    const TesseractPaths engine = resolveTesseract();
    if (diagnostics) diagnostics->engineFound = engine.found();
    OcrScanResult failed;
    failed.issue = Issue::Unsupported;
    if (!engine.found() || image.empty()) return failed;
    // tesseract 的工作目录是它自己的目录，输入的图片必须给绝对路径。
    const std::wstring full = absolutePath(image);
    if (full.empty() || !isFile(full)) return failed;
    return recognizeImage(engine, full, cursor, origin, diagnostics);
}
} // namespace reader
