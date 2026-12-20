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

运行时分发说明：`runtime\tesseract\` 总大小约 120 MB（`libtesseract-5.dll` 约 101 MB；其余为 leptonica/图像/压缩依赖），未入库，由 `scripts\package.ps1` 打包时从项目的 `runtime\tesseract` 复制；许可证见 `THIRD-PARTY-NOTICES.md`（Tesseract Apache-2.0，tessdata_fast Apache-2.0）。

## 2. 当前集成方式

- 统一取词热键在 UIA 选区与悬停都失败（扫描 PDF、图片、Drawboard 等）时触发：取指针周围约 900×220 物理像素截图 → 内存 PNG → Tesseract 标准输入 → TSV → 按阅读顺序重建文本、选指针下的英文词 → `locate(surround)` 生成 Snapshot → 复用现有查询/浮窗/短语扩展链路。
- 引擎缺失、超时（8 秒）、黑屏、没识别到英文词：打开迷你查词并说明原因。低置信度候选会全选并等待确认；OCR 进程用完即退，不写临时截图，日志只记 issue、耗时、词数和缩放倍数，不记识别文字。

## 3. 2026-12-19 同一词的 20 张构造图复测

运行 `build/Release/ocr_tests.exe --review`。该命令只绘制构造样张，使用和屏幕取词相同的缩放、内存编码、子进程和命中判断，全程不抓桌面。每张图各跑一次，指针在 `Her persistent efforts finally paid off.` 中的 persistent。记录从得到像素至解析出命中词的时间，不包含 UIA 或推理。

| 样张 | 目标词完全一致 | 需确认 |
| --- | --- | --- |
| Arial 9、11、14、24 px | 4/4 | 0 |
| Times New Roman 10、13、17 px | 3/3 | 0 |
| Georgia 12、20 px | 2/2 | 0 |
| Calibri 10、16 px，Consolas 13 px | 2/3 | 1 |
| Segoe UI 与 Times New Roman 斜体 | 2/2 | 0 |
| Arial 与 Segoe UI 深底浅字 | 2/2 | 0 |
| Georgia 与 Arial 双栏 | 2/2 | 0 |
| Arial 倾斜 1.6°，Calibri 倾斜 −2° | 2/2 | 0 |

本机首次复测共 19/20 完全一致，耗时中位数 234 ms，第 95 百分位 283 ms。Calibri 10 px 的候选拼错，得分约 30.48，进入确认态。这个结果仅说明该词在这些字形下的表现，不能推断任意文档的准确率。未覆盖手写体、其他文字识别语言、复杂表格与混合 DPI 双屏。

## 4. 浏览器扫描页

Chrome 使用单独测试配置，在 125% 缩放下打开 `tests/fixtures/compat/reading-scanned.pdf`。两个 duck、granted 和 trying 都走 OCR，结果见[兼容记录](compatibility.md)。未将此结果外推到其他 PDF 阅读器。

## 5. 低分单词的原句纠错

在构造的 `Her persistent efforts finally paid off.` 图片上给 persistent 加干扰线。Tesseract 输出 `persist@nt`，约 19.4 分，低于 40 分确认阈值。旧版只填候选，改正后给出无语境释义。新版保留识别到的原句和位置，改正后再回车，实际请求一次。模型返回「坚持不懈的」和「她坚持不懈的努力终于见效了」。另测 `She saw him duck as a ducl flew past.`，把第二处修成 duck 后仍定位第二处。
