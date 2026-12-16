# 扫描 PDF OCR 引擎对照（阶段 A）

- 日期：2026-12-16
- 结论：主路径采用 **Tesseract 5.4.0（Windows x64，UB Mannheim 构建）+ tessdata_fast `eng.traineddata`**。本机已解包到 `runtime\tesseract\`（不安装到系统，不提交仓库）；Windows 自带 OCR 在本机可用且更快，但依赖目标机器的系统 OCR 语言包，不满足便携包「到哪都一样」，只作为备选记录。
- 方案依据：[ocr-support-plan.md](ocr-support-plan.md) 第 3、6 节。

## 1. 本机实测（2026-12-16）

| 引擎 | 本机状态 | 构造扫描页（`tests/fixtures/compat/reading-scanned-page.png`，1275×1650，150 dpi） | 结论 |
|---|---|---|---|
| Tesseract 5.4.0.20240606（UB Mannheim，Windows x64） | 已解包到 `runtime\tesseract\`：`tesseract.exe` + 26 个依赖 DLL + `tessdata\eng.traineddata`（SHA-256 `7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2`，即 tessdata_fast 英文模型） | 命令行 `tesseract.exe <png> stdout --tessdata-dir <dir>\tessdata -l eng --psm 3 --oem 1`：识别出全部构造句子（`Words in context` / `She saw him duck as a duck flew past.` / `He took her silence for granted.` / `She found his attitude rather trying.` / 跨行提案整句 / `The reader closed the book.`），耗时约 340 ms（含进程启动与模型加载） | 主路径 |
| Windows 10/11 自带 OCR（`Windows.Media.Ocr`） | 本机 `AvailableRecognizerLanguages`：`en-US`、`zh-Hans-CN` | `OcrEngine.TryCreateFromLanguage("en-US")` 识别同一张图：48 ms，全部句子逐字正确 | 备选：零体积但与系统语言包绑定，便携包不能保证其他机器有 `en-US`；C++ 侧 WinRT 异步接入也更绕 |
| RapidOCR / PaddleOCR ONNX | 未引入 | 未测 | 以后若 Tesseract 准确率不够再评估（需多带 ONNX 运行时） |
| llama.cpp 视觉模型 | 不采用 | — | 违反不加载视觉/显存预算 |

运行时分发说明：`runtime\tesseract\` 总大小约 120 MB（`libtesseract-5.dll` 约 101 MB；其余为 leptonica/图像/压缩依赖），未入库，由 `scripts\package.ps1 -TesseractDir` 在打包时从本机复制；许可证见 `THIRD-PARTY-NOTICES.md`（Tesseract Apache-2.0，tessdata_fast Apache-2.0）。

## 2. 下一步集成口径（已开始实现）

- 统一取词热键在 UIA 选区与悬停都失败（扫描 PDF、图片、Drawboard 等）时触发：取指针周围约 900×220 物理像素截图 → 临时 BMP → Tesseract TSV → 按阅读顺序重建文本、选指针下的英文词 → `locate(surround)` 生成 Snapshot → 复用现有查询/浮窗/短语扩展链路。
- 引擎缺失、超时（8 秒）、黑屏、没识别到英文词：保持现有手动查询表单降级并给一行原因；OCR 进程用完即退，临时 BMP 立即删除，日志只记 issue/耗时/词数，不记识别文字。
- 20 张多字体/双栏/低分辨率样张的完整准确率对照表视为后续扩展项；当前决策依据为可移植性 + 构造扫描页冒烟结果（见上表），不把单张样张的 100% 外推为所有版式结论。

## 3. 未验证项

- 20 张样张（衬线/无衬线/斜体/小字/双栏/低分辨率/倾斜）的系统准确率与耗时分布：未跑，按需补。
- 真实扫描 PDF 在 Edge/Chrome 中的指针识别端到端：集成完成后按 `docs/offline-acceptance.md` 条目验证。
