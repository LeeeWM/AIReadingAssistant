#include "check.h"
#include "capture/ocr.h"
#include "core/selection.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <thread>
#include <string>
#include <vector>

using namespace reader;

namespace {
// 一列 Tesseract TSV 的词记录：列顺序与 tesseract --psm 3 --oem 1 tsv 的输出一致。
std::wstring word(int block, int paragraph, int line, int index, int left, int top, int width,
                  int height, const wchar_t* conf, const std::wstring& text) {
    return L"5\t1\t" + std::to_wstring(block) + L"\t" + std::to_wstring(paragraph) + L"\t" +
           std::to_wstring(line) + L"\t" + std::to_wstring(index) + L"\t" + std::to_wstring(left) +
           L"\t" + std::to_wstring(top) + L"\t" + std::to_wstring(width) + L"\t" +
           std::to_wstring(height) + L"\t" + conf + L"\t" + text + L"\n";
}
// 非词行（page / block / paragraph / line 汇总），解析时必须被忽略。
std::wstring summary(int level, int block, int paragraph, int line) {
    return std::to_wstring(level) + L"\t1\t" + std::to_wstring(block) + L"\t" +
           std::to_wstring(paragraph) + L"\t" + std::to_wstring(line) +
           L"\t0\t10\t10\t400\t20\t-1\t\n";
}
const wchar_t* kHeader = L"level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n";

bool aligned(const OcrScanResult& scan) {
    return scan.targetSpan.start <= scan.targetSpan.end &&
           scan.targetSpan.end <= scan.context.size() &&
           View(scan.context).substr(scan.targetSpan.start,
                                     scan.targetSpan.end - scan.targetSpan.start) == scan.targetText;
}
bool isDirectory(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}
bool isFile(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}
} // namespace

int runOcrReview();

int main(int argc, char** argv) {
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    if (argc == 2 && std::string_view(argv[1]) == "--review") {
        const int result = runOcrReview();
        CoUninitialize();
        return result;
    }
    // --- TSV 解析：阅读顺序、词间空格、行间换行 ---
    // 故意把 block 2 写在 block 1 前面，解析结果必须按 (block, paragraph, line) 排序。
    const std::wstring outOfOrder = std::wstring(kHeader) + summary(1, 0, 0, 0) +
        summary(4, 2, 1, 1) +
        word(2, 1, 1, 1, 400, 10, 90, 20, L"94.0", L"Right") +
        word(2, 1, 1, 2, 500, 10, 60, 20, L"94.0", L"column.") +
        word(1, 1, 1, 1, 10, 10, 40, 20, L"95.0", L"Left") +
        word(1, 1, 1, 2, 60, 10, 60, 20, L"96.0", L"column") +
        word(1, 1, 2, 1, 10, 40, 50, 20, L"97.0", L"second") +
        word(1, 1, 2, 2, 70, 40, 50, 20, L"97.0", L"line");
    {
        const OcrScanResult scan = parseTsv(outOfOrder, {20, 15}, {0, 0});
        CHECK(scan.words.size() == 6);
        CHECK(scan.context == L"Left column\nsecond line\nRight column.");
        CHECK(scan.words[0].text == L"Left" && scan.words[5].text == L"column.");
        // 词按阅读顺序排在 words 里，矩形保持裁剪图坐标。
        CHECK(scan.words[0].left == 10 && scan.words[0].top == 10);
        CHECK(scan.words[5].left == 500 && scan.words[5].top == 10);
        // 置信度均值覆盖所有词。
        CHECK(scan.avgConf > 95.0 && scan.avgConf < 96.0);
    }

    // Explicit selection keeps the whole phrase even when the pointer is in a gap.
    {
        CHECK(validOcrRegion({-450,-30,-300,20}));
        CHECK(validOcrRegion({0,0,8,8}));
        CHECK(!validOcrRegion({1,2,8,30}));
        CHECK(!validOcrRegion({1,2,30,7}));
        CHECK(!validOcrRegion({0,0,2400,600}));
        CHECK(!validOcrRegion({0,0,200,601}));
        CHECK(!validOcrRegion({100,100,20,20}));
        CHECK(captureOcrRegion(nullptr, {0,0,10,10}, nullptr).issue == Issue::Switched);
        CHECK(checkRegionControls(nullptr, {0,0,100,20}) == Issue::Switched);
        const auto snippet = regionSelection(parseTsv(outOfOrder, {300,100}, {}));
        CHECK(snippet && snippet.snapshot.selected == L"Left column second line Right column.");
        CHECK(snippet.snapshot.aligned());
        OcrScanResult raw;
        raw.context = L"  for\n   granted ";
        CHECK(regionSelection(raw).snapshot.selected == L"for granted");
        raw.context = L"/// _ 94";
        CHECK(regionSelection(raw).issue == Issue::Empty);
        raw.context = L"word"; raw.issue = Issue::Timeout;
        CHECK(regionSelection(raw).issue == Issue::Timeout);
        raw.issue = Issue::Protected;
        CHECK(regionSelection(raw).issue == Issue::Protected);
    }

    // --- 目标词：指针落在词内 + 去掉 OCR 粘上的标点 ---
    {
        const OcrScanResult scan = parseTsv(outOfOrder, {510, 15}, {0, 0}); // 落在 "column." 里
        CHECK(scan.ok && scan.issue == Issue::Ok);
        CHECK(scan.targetText == L"column");   // 句点被剥掉，和悬停取词一个口径
        CHECK(scan.targetSpan.start == 30 && scan.targetSpan.end == 36);
        CHECK(aligned(scan));
        CHECK(scan.targetConf == 94.0);
        CHECK(scan.targetRect.left == 500 && scan.targetRect.right == 560);
        CHECK(scan.targetRect.top == 10 && scan.targetRect.bottom == 30);
    }

    // --- origin 把裁剪图坐标抬成屏幕坐标 ---
    {
        const OcrScanResult scan = parseTsv(word(1, 1, 1, 1, 20, 30, 40, 20, L"90.0", L"text"),
                                            {320, 420}, {280, 380});
        CHECK(scan.ok && scan.targetText == L"text");
        CHECK(scan.targetRect.left == 300 && scan.targetRect.top == 410);
        CHECK(scan.targetRect.right == 340 && scan.targetRect.bottom == 430);
    }

    // --- 坏行、空行、表头、非词行、负置信度、空文本、空矩形都要忽略 ---
    {
        const std::wstring noisy = std::wstring(kHeader) + L"\n" + L"5\t1\t1\t1\t1\n" +
            summary(2, 1, 0, 0) + summary(3, 1, 1, 0) + summary(4, 1, 1, 1) +
            word(1, 1, 1, 1, 10, 10, 40, 20, L"-1", L"junk") +
            word(1, 1, 1, 2, 60, 10, 40, 20, L"90.0", L"   ") +
            word(1, 1, 1, 3, 110, 10, 0, 20, L"90.0", L"flat") +
            word(1, 1, 1, 4, 10, 50, 60, 20, L"88.0", L"kept") + L"\n\n";
        const OcrScanResult scan = parseTsv(noisy, {20, 55}, {0, 0});
        CHECK(scan.words.size() == 1);
        CHECK(scan.context == L"kept");
        CHECK(scan.ok && scan.targetText == L"kept");
    }

    // --- 文本里本来就带空格的词保持原样 ---
    {
        const OcrScanResult scan = parseTsv(word(1, 1, 1, 1, 10, 10, 200, 20, L"90.0", L"for granted"),
                                            {50, 15}, {0, 0});
        CHECK(scan.context == L"for granted");
        CHECK(scan.targetText == L"for granted" && aligned(scan));
    }

    // --- 空输入与纯非词输入 ---
    {
        const OcrScanResult empty = parseTsv(L"", {0, 0}, {0, 0});
        CHECK(!empty.ok && empty.issue == Issue::Empty && empty.words.empty());
        const OcrScanResult header = parseTsv(kHeader, {0, 0}, {0, 0});
        CHECK(!header.ok && header.words.empty());
        // 纯标点的词不能当目标。
        const OcrScanResult punctuation =
            parseTsv(word(1, 1, 1, 1, 10, 10, 20, 20, L"70.0", L"—"), {15, 15}, {0, 0});
        CHECK(!punctuation.ok && punctuation.issue == Issue::Empty);
    }

    // --- 目标词选取：词内 / 边界 / 最近 / 距离太远 ---
    {
        const std::wstring line = word(1, 1, 1, 1, 10, 10, 50, 20, L"90.0", L"alpha") +
                                  word(1, 1, 1, 2, 64, 10, 50, 20, L"90.0", L"beta");
        // 词内。
        CHECK(parseTsv(line, {35, 20}, {0, 0}).targetText == L"alpha");
        CHECK(parseTsv(line, {100, 20}, {0, 0}).targetText == L"beta");
        // 边界：矩形右/下边界的 1 像素外仍在 ±6px 容差内。
        CHECK(parseTsv(line, {113, 20}, {0, 0}).targetText == L"beta");  // 词内最后一列
        CHECK(parseTsv(line, {115, 20}, {0, 0}).targetText == L"beta");  // 右边 1px
        CHECK(parseTsv(line, {62, 20}, {0, 0}).targetText == L"beta");   // 距 beta 2px，距 alpha 3px
        CHECK(parseTsv(line, {61, 20}, {0, 0}).targetText == L"alpha");  // 距 alpha 2px，距 beta 3px
        CHECK(parseTsv(line, {60, 20}, {0, 0}).targetText == L"alpha");  // 正好贴 alpha 右边
        CHECK(parseTsv(line, {9, 20}, {0, 0}).targetText == L"alpha");   // 贴 alpha 左边 1px
        // 垂直方向 7px 已在矩形外，但中心距离 16px ≤ 20px，仍算命中 alpha。
        CHECK(parseTsv(line, {35, 36}, {0, 0}).targetText == L"alpha");
        // 距离太远：失败而不是硬凑一个词。
        const OcrScanResult distant = parseTsv(line, {600, 400}, {0, 0});
        CHECK(!distant.ok && distant.issue == Issue::Empty);
        CHECK(distant.words.size() == 2 && distant.context == L"alpha beta"); // 失败时仍保留诊断信息
        const OcrScanResult below = parseTsv(line, {35, 90}, {0, 0});  // 垂直 71px
        CHECK(!below.ok && below.issue == Issue::Empty);
    }

    {
        // Nonzero origin and odd pixel boundaries must survive 2x conversion.
        auto scan = parseTsv(word(1, 1, 1, 1, 21, 41, 80, 20, L"92", L"tiny"),
                             {-85, 227}, {-100, 200}, true);
        CHECK(scan.ok && scan.targetText == L"tiny");
        CHECK(scan.targetRect.left == -90 && scan.targetRect.right == -49);
        CHECK(scan.targetRect.top == 220 && scan.targetRect.bottom == 231);
        std::vector<unsigned char> paper(48 * 60, 255);
        CHECK(!smallPrint(paper.data(), 16, 60, 48, {4,10}));
        for (int y = 5; y < 14; ++y) paper[(59-y)*48 + 13] = 0;
        CHECK(smallPrint(paper.data(), 16, 60, 48, {4,10}));
        CHECK(!smallPrint(paper.data(), 16, 60, 48, {4,50}));
        for (int y = 14; y < 28; ++y) paper[(59-y)*48 + 13] = 0;
        CHECK(!smallPrint(paper.data(), 16, 60, 48, {4,10}));
    }
    // --- 低置信度的目标词不算成功，但置信度要带回来 ---
    {
        const OcrScanResult low =
            parseTsv(word(1, 1, 1, 1, 10, 10, 50, 20, L"31.5", L"wor1d"), {20, 15}, {0, 0});
        CHECK(!low.ok && low.issue == Issue::Empty);
        CHECK(low.targetConf == 31.5);
        CHECK(!ocrSelection(low) && ocrSelection(low).snapshot.selected == L"wor1d");
        CHECK(ocrSelection(low).snapshot.context.empty());
        // A weak match still has an exact position. Don't run the model until
        // confirmed, and don't accidentally replace a different copy of the word.
        const auto pair = parseTsv(
            word(1, 1, 1, 1, 1, 2, 38, 20, L"98", L"duck") +
            word(1, 1, 1, 2, 45, 2, 26, 20, L"98", L"as") +
            word(1, 1, 1, 3, 77, 2, 11, 20, L"98", L"a") +
            word(1, 1, 1, 4, 96, 2, 39, 20, L"14", L"ducl."), {110, 10}, {});
        const auto draft = ocrSelection(pair);
        CHECK(!draft && draft.issue == Issue::Empty && draft.snapshot.aligned());
        CHECK(draft.snapshot.context == L"duck as a ducl.");
        CHECK(draft.snapshot.level != Level::None && draft.snapshot.span.start == 10);
        const auto corrected = revise(draft.snapshot, L"duck", true);
        CHECK(corrected && corrected.snapshot.context == L"duck as a duck.");
        CHECK(corrected.snapshot.span.start == 10 && corrected.snapshot.aligned());
        unsigned char pixels[8]{255,255,255,0,255,255,255,0};
        CHECK(flatCrop(pixels, 1, 2, 4));
        pixels[6] = 0;
        CHECK(!flatCrop(pixels, 1, 2, 4));
        CHECK(low.targetText == L"wor1d" && aligned(low));
        const OcrScanResult passing =
            parseTsv(word(1, 1, 1, 1, 10, 10, 50, 20, L"40.0", L"world"), {20, 15}, {0, 0});
        CHECK(ocrSelection(passing) && ocrSelection(passing).snapshot.level == Level::None);
        CHECK(ocrSelection(passing).snapshot.selected == L"world");
        CHECK(passing.ok && passing.issue == Issue::Ok && passing.targetConf == 40.0);
    }

    // --- 两个词矩形重叠时，选中心最近的那个 ---
    {
        const std::wstring overlap = word(1, 1, 1, 1, 10, 10, 100, 20, L"90.0", L"overlap") +
                                     word(1, 1, 1, 2, 60, 10, 100, 20, L"90.0", L"inner");
        CHECK(parseTsv(overlap, {70, 20}, {0, 0}).targetText == L"overlap"); // 中心 60 vs 110
        CHECK(parseTsv(overlap, {120, 20}, {0, 0}).targetText == L"inner");  // 只有 inner 覆盖到这里
    }

    // --- DIB 行对齐与内存 PNG 编解码 ---
    CHECK(bmpStride(1) == 4);
    CHECK(bmpStride(3) == 12);
    CHECK(bmpStride(4) == 12);
    CHECK(bmpStride(5) == 16);
    CHECK(bmpStride(900) == 2700);
    CHECK(bmpStride(0) == 0 && bmpStride(-1) == 0);
    {
        // Use an odd width and three distinct rows. A vertically inverted screenshot
        // would pick the wrong line even if Tesseract decoded every letter correctly.
        using Microsoft::WRL::ComPtr;
        const int width = 5, height = 3;
        const size_t stride = bmpStride(width);
        std::vector<unsigned char> pixels(stride * height, 0);
        pixels[0] = 200;
        pixels[stride + 1] = 150;
        pixels[2*stride + 2] = 90;
        auto png = encodeOcrPng(pixels, width, height, stride);
        const unsigned char signature[]{137,80,78,71,13,10,26,10};
        CHECK(png.size() > 20 && std::equal(std::begin(signature), std::end(signature), png.begin()));
        CHECK(encodeOcrPng(pixels, width, height, stride + 4).empty());
        CHECK(encodeOcrPng(pixels, 0, height, stride).empty());
        CHECK(encodeOcrPng(pixels, width, height + 1, stride).empty());
        CHECK(encodeOcrPng({}, width, height, stride).empty());
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(&factory))));
        CHECK(SUCCEEDED(factory->CreateStream(&stream)));
        CHECK(SUCCEEDED(stream->InitializeFromMemory(png.data(), DWORD(png.size()))));
        CHECK(SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                         WICDecodeMetadataCacheOnLoad, &decoder)));
        CHECK(SUCCEEDED(decoder->GetFrame(0, &frame)));
        UINT w{}, h{};
        CHECK(SUCCEEDED(frame->GetSize(&w, &h)) && w == width && h == height);
        std::vector<unsigned char> decoded(pixels.size());
        CHECK(SUCCEEDED(frame->CopyPixels(nullptr, UINT(stride), UINT(decoded.size()), decoded.data())));
        CHECK(decoded[2] == 90 && decoded[stride + 1] == 150 && decoded[2*stride] == 200);
        CHECK(decoded[0] == 0 && decoded[2*stride + 2] == 0);
    }

    // --- 全黑检测 ---
    {
        const int width = 8, height = 4;
        const size_t stride = bmpStride(width); // 24
        std::vector<unsigned char> black(stride * size_t(height), 0);
        CHECK(bmpIsBlack(black.data(), width, height, stride));
        // 一个亮像素就能把整块判断翻过来。
        std::vector<unsigned char> one = black;
        one[size_t(2) * stride + 3 * 3] = 40;
        CHECK(!bmpIsBlack(one.data(), width, height, stride));
        // 很暗但不是全黑（压缩噪声）仍算黑。
        std::vector<unsigned char> dim = black;
        dim[0] = 5;
        CHECK(bmpIsBlack(dim.data(), width, height, stride));
        // 参数不成立时按“没有内容”处理。
        CHECK(bmpIsBlack(nullptr, width, height, stride));
        CHECK(bmpIsBlack(black.data(), 0, height, stride));
        CHECK(bmpIsBlack(black.data(), width, height, 4)); // 步长小于一行像素
    }

    // --- 裁剪矩形：夹在工作区里，指针落在裁剪图内 ---
    {
        const POINT point{600, 400};
        const OcrCrop crop = ocrCropAround(point);
        CHECK(crop.valid());
        CHECK(crop.rect.right - crop.rect.left == kOcrCropWidth);
        CHECK(crop.rect.bottom - crop.rect.top == kOcrCropHeight);
        CHECK(crop.offsetX == point.x - crop.rect.left);
        CHECK(crop.offsetY == point.y - crop.rect.top);
        CHECK(crop.offsetX >= 0 && crop.offsetX < kOcrCropWidth);
        CHECK(crop.offsetY >= 0 && crop.offsetY < kOcrCropHeight);
        // 屏幕左上角的指针：裁剪图被夹进工作区，指针仍在图内。
        const OcrCrop corner = ocrCropAround({0, 0});
        CHECK(corner.valid());
        CHECK(corner.rect.left >= 0 && corner.rect.top >= 0);
        CHECK(corner.offsetX >= 0 && corner.offsetX < kOcrCropWidth);
        CHECK(corner.offsetY >= 0 && corner.offsetY < kOcrCropHeight);
    }

    // --- Tesseract 路径与运行时 ---
    {
        OcrFrame incomplete{{1,2,3}, 2, 1, 8};
        CHECK(!incomplete.valid());
        const TesseractPaths sentinel{L"missing.exe", L"missing"};
        CHECK(recognizeOcrFrame(sentinel, incomplete, {}, {}).issue == Issue::Unsupported);
        OcrFrame blank{{255,255,255,0,255,255,255,0}, 1, 2, 4};
        CHECK(blank.valid());
        CHECK(recognizeOcrFrame(sentinel, blank, {}, {}).issue == Issue::Empty);
        // 没有前台窗口时直接切换窗口失败，不去截屏。
        CHECK(captureOcrAt(nullptr, {0, 0}).selection.issue == Issue::Switched);
        const TesseractPaths paths = resolveTesseract();
        if (paths.found()) {
            CHECK(isFile(paths.exe) && isDirectory(paths.tessdata));
            CHECK(paths.exe.ends_with(L"tesseract.exe"));
            // 环境变量接受 exe 路径，也接受目录；找不到时继续按默认位置找。
            SetEnvironmentVariableW(L"READING_ASSISTANT_TESSERACT", paths.exe.c_str());
            CHECK(resolveTesseract().exe == paths.exe);
            const std::wstring dir = paths.exe.substr(0, paths.exe.find_last_of(L'\\'));
            SetEnvironmentVariableW(L"READING_ASSISTANT_TESSERACT", dir.c_str());
            CHECK(resolveTesseract().exe == paths.exe);
            SetEnvironmentVariableW(L"READING_ASSISTANT_TESSERACT", L"Z:\\no\\such\\tesseract.exe");
            CHECK(resolveTesseract().found()); // 坏的环境变量不该挡住默认位置
            SetEnvironmentVariableW(L"READING_ASSISTANT_TESSERACT", nullptr);
        }
        // 不认识的文件名同样只是 Unsupported，不崩不抛。
        const OcrScanResult missing = recognizeFile(L"tests\\fixtures\\no-such.png", {0, 0}, {0, 0});
        CHECK(!missing.ok && missing.issue == Issue::Unsupported);
    }

    // --- 真实 Tesseract 冒烟（装了 runtime 才跑；没有就跳过）---
    {
        const TesseractPaths paths = resolveTesseract();
        if (!paths.found()) {
            std::cout << "tesseract runtime not found: engine smoke test skipped\n";
        } else {
            const std::wstring page = L"tests/fixtures/compat/reading-scanned-page.png";
            CHECK(isFile(page));
            // 先用一个空指针位置跑一遍，拿回词表再定位 "granted." 的中心。
            OcrInfo info;
            const OcrScanResult probe = recognizeFile(page, {0, 0}, {0, 0}, &info);
            CHECK(info.attempted && info.engineFound && !info.timedOut);
            CHECK(info.words > 20);
            CHECK(!probe.ok && probe.issue == Issue::Empty); // 左上角没有词
            CHECK(probe.context.find(L"He took her silence for") != Text::npos);
            POINT center{};
            bool found = false;
            for (const OcrWord& word : probe.words) {
                if (word.text == L"granted.") {
                    center = word.center({0, 0});
                    found = true;
                    break;
                }
            }
            CHECK(found);
            const OcrScanResult scan = recognizeFile(page, center, {0, 0}, &info);
            CHECK(scan.ok && scan.issue == Issue::Ok);
            CHECK(scan.targetText == L"granted");
            CHECK(scan.targetConf >= kOcrMinConfidence);
            CHECK(aligned(scan));
            // 识别出来的上下文里能拼出完整的句子，前后句也在。
            CHECK(scan.context.find(L"He took her silence for granted.") != Text::npos);
            // 与 captureOcrAt 相同的收尾：目标词落进句子里，成为可查询的快照。
            const Selection located = locate(scan.targetText, scan.context, scan.targetSpan,
                                             false, false, true);
            CHECK(located.issue == Issue::Ok);
            CHECK(located.snapshot.selected == L"granted");
            CHECK(located.snapshot.aligned());
            CHECK(located.snapshot.level != Level::None);
            CHECK(located.snapshot.context.find(L"He took her silence for granted.") != Text::npos);
            CHECK(located.snapshot.mode == Mode::Word);
            // A previous request can be superseded before launch or mid-transfer.
            std::vector<unsigned char> bytes(3 * 1024 * 1024, 7);
            std::atomic<bool> cancel{true};
            CHECK(recognizeImageBytes(bytes, center, {}, &info, &cancel).issue == Issue::Switched);
            CHECK(info.cancelled && !info.timedOut && info.words == 0);
            cancel = false;
            std::thread next([&] { Sleep(25); cancel = true; });
            const auto interrupted = recognizeImageBytes(bytes, center, {}, &info, &cancel);
            next.join();
            CHECK(!interrupted.ok && interrupted.issue == Issue::Switched);
            CHECK(info.cancelled && !info.timedOut && info.recognizeMs < kOcrTimeoutMs);
            CHECK(!recognizeImageBytes({}, center, {}, &info).ok);
            CHECK(!info.cancelled);
            CHECK(!recognizeImageBytes(std::span(bytes).first(16), center, {}, &info).ok);
            CHECK(!info.timedOut);
        }
    }

    CoUninitialize();
    std::cout << checks << " ocr checks passed\n";
    return 0;
}
