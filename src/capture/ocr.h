#pragma once
#include "capture/automation.h"
#include "core/selection.h"
#include <windows.h>
#include <cstddef>
#include <string>
#include <vector>

namespace reader {
// OCR 兜底：UIA 选区与悬停都取不到文字时（扫描 PDF / 图片 / Drawboard 等），
// 截取鼠标周围的一小块屏幕，用本地 Tesseract 识别指针下的单词与上下文，再走同一条查询链路。
// 所有坐标都是物理像素：进程是 Per-Monitor DPI aware，屏幕坐标即物理像素。
inline constexpr int kOcrCropWidth = 900;
inline constexpr int kOcrCropHeight = 220;
inline constexpr int kOcrEdgeSlack = 6;      // 目标词矩形外的容差（像素）
inline constexpr int kOcrCenterSlack = 20;   // 目标词中心距离的容差（像素）
inline constexpr double kOcrMinConfidence = 40.0; // 低于它的目标词不查询，退回手动输入
inline constexpr int kOcrTimeoutMs = 8000;   // 识别子进程的总超时
inline constexpr int kOcrBmpHeaderBytes = 54; // BITMAPFILEHEADER(14) + BITMAPINFOHEADER(40)

// Tesseract 运行时位置；找不到时两者都是空字符串。
struct TesseractPaths {
    std::wstring exe;
    std::wstring tessdata;
    bool found() const { return !exe.empty() && !tessdata.empty(); }
};
// 依次查找 READING_ASSISTANT_TESSERACT（目录或 exe 路径）、<exe>\runtime\tesseract、
// <exe>\..\..\runtime\tesseract（build\Release → 仓库根）、<cwd>\runtime\tesseract。
TesseractPaths resolveTesseract();

// 截屏裁剪：以 point 为中心的 kOcrCropWidth × kOcrCropHeight，夹在所在显示器的工作区内。
// offsetX / offsetY 是指针在裁剪图内的坐标（point - 裁剪原点），用于把指针映射到图上。
struct OcrCrop {
    RECT rect{};
    int offsetX{};
    int offsetY{};
    bool valid() const { return rect.right > rect.left && rect.bottom > rect.top; }
};
OcrCrop ocrCropAround(POINT point);

// --- 24 位 BMP 读写（纯函数便于单测；位图按 BMP 的 bottom-up 顺序存放）---
// 每行字节数：像素数据后补零到 4 字节对齐。
size_t bmpStride(int width);
// 写 54 字节的 BMP 文件头 + 信息头；height 为正数表示 bottom-up。
void bmpHeader(unsigned char* header, int width, int height, size_t stride);
// 把一段 24 位 BGR 位图写成标准 BMP 文件；失败不留半截文件。
bool writeBmp(const std::wstring& path, const void* bits, int width, int height, size_t stride);
// 抽样检查“全黑/无内容”：找得到任何一个亮像素就返回 false。
bool bmpIsBlack(const void* bits, int width, int height, size_t stride);

// --- Tesseract TSV 解析 ---
// 一个 level==5 的词：裁剪图内的像素矩形 + 置信度 + 文本，block/paragraph/line 决定阅读顺序。
struct OcrWord {
    int left{}, top{}, width{}, height{}; // 裁剪图坐标（像素）
    double conf{-1.0};
    Text text;
    int block{}, paragraph{}, line{};
    int order{}; // TSV 的行序，也就是同一行里的词序
    RECT screenRect(POINT origin) const {
        return {origin.x + left, origin.y + top, origin.x + left + width, origin.y + top + height};
    }
    POINT center(POINT origin) const {
        return {origin.x + left + width / 2, origin.y + top + height / 2};
    }
};

struct OcrScanResult {
    bool ok{};                  // 选到了目标词，并且它的置信度达标
    Issue issue{Issue::Empty};  // 失败原因，上层据此降级
    std::vector<OcrWord> words; // 按阅读顺序排列的全部词
    Text context;               // 整段识别文本：同一行单空格、换行用 \n
    Text targetText;            // 目标词（已去掉 OCR 粘在前后标点上的字符）
    Span targetSpan{};          // 目标词在 context 中的 UTF-16 区间，和 targetText 严丝合缝
    RECT targetRect{};          // 目标词的屏幕矩形
    double avgConf{};           // 所有词的置信度均值
    double targetConf{-1.0};    // 目标词置信度
};
// 解析 TSV 并选出指针下的目标词。origin 是裁剪图左上角的屏幕坐标；cursor 用屏幕坐标。
// 纯函数：不碰桌面、不启进程，测试直接喂 TSV 文本即可。
OcrScanResult parseTsv(View tsv, POINT cursor, POINT origin, bool doubled = false);
bool smallPrint(const unsigned char* bits, int width, int height, size_t stride, POINT offset);
Selection ocrSelection(const OcrScanResult& scan);
bool flatCrop(const void* bits, int width, int height, size_t stride);

// 一次 OCR 兜底的关键诊断（不含任何识别文字），调用方据此写日志。
struct OcrInfo {
    bool attempted{};
    bool engineFound{};
    bool timedOut{};
    bool doubled{};
    unsigned long exitCode{};
    size_t words{};
    long long captureMs{-1};   // 截屏 + 写临时 BMP
    long long recognizeMs{-1}; // 子进程 + 解析
};

// 在指针处截屏并识别指针下的单词，构造与悬停取词同样的 Capture（hover = true，让 controller
// 现有的短语扩展也能作用在 OCR 结果上）。任何失败都返回带 issue 的 Capture；临时文件与子进程
// 在所有路径上都会被清理。找不到 Tesseract 时直接返回 Unsupported。
Capture captureOcrAt(HWND source, POINT point, OcrInfo* diagnostics = nullptr);

// 对一张现成的图片跑同一遍识别（不截屏）：给冒烟测试和“已经拿到图”的场景用。
// 找不到 Tesseract 时 ok = false、issue = Unsupported。
OcrScanResult recognizeFile(const std::wstring& image, POINT cursor, POINT origin,
                            OcrInfo* diagnostics = nullptr);
} // namespace reader
