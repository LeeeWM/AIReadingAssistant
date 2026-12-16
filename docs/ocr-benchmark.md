# 扫描 PDF OCR 引擎对照（阶段 A）

- 日期：2026-12-16
- 状态：**阻塞 / 未实测** —— 本机没有 Tesseract 5，Windows 自带 OCR 对照也未取得结果；按约定未联网下载大文件，需负责人提供引擎后补跑。
- 方案依据：[ocr-support-plan.md](ocr-support-plan.md) 第 3、6 节。

## 1. 本机预检结果（2026-12-16 实测）

| 检查项 | 结果 |
|---|---|
| `Get-Command tesseract` | 无 |
| `C:\Program Files\Tesseract-OCR` | 不存在 |
| `C:\Program Files` / `Program Files (x86)` / `%LOCALAPPDATA%\Programs` / `D:\` 下名称含 `tesseract` 的目录或文件 | 无 |
| PowerShell 7 直接加载 `Windows.Media.Ocr.OcrEngine` WinRT 类型 | 类型加载失败（`Unable to find type`），未取得可用语言列表；需要在 C++/WinRT 或 C# 小工具里再试 |

结论：阶段 A 的两条对照都还没有数据；在引擎就位前不把任何 OCR 准确率/耗时写成结论。

## 2. 需要负责人提供的文件（不自动下载）

按方案首选 **Tesseract 5.x（Windows x64）** + **tessdata_fast 英文模型**：

1. Tesseract 5 Windows 发行版（Apache-2.0）：Ubuntu/UB Mannheim 维护的 Windows 安装包或免安装压缩包，任选其一，例如 <https://github.com/UB-Mannheim/tesseract/wiki> 页面里的 5.x x64 安装包；安装时只勾英文（English）语言数据即可。
2. `eng.traineddata`（Apache-2.0，fast 版，约 4 MB）：<https://github.com/tesseract-ocr/tessdata_fast> 仓库的 `eng.traineddata`。
3. 放置方式（二选一，均不提交仓库）：
   - 便携形态：在项目根目录建 `runtime\tesseract\`，放入 `tesseract.exe` 及其同目录 DLL，再把 `eng.traineddata` 放到 `runtime\tesseract\tessdata\eng.traineddata`；
   - 或告诉负责人本机安装目录，阶段 C/D 的 `package.ps1 -TesseractDir <目录>` 从该目录复制进包。
4. 版本、文件大小与 SHA-256 记录进 `manifest.json` 与 `THIRD-PARTY-NOTICES.md`（阶段 D）。

> 只识别英文原文，不装中文语言包；不引入 llama.cpp 视觉模型、不引入 onnxruntime。

## 3. 待补跑的对照方案（引擎就位后执行）

- **20 张构造样张**（自造英文句子，不含私人材料），覆盖：
  1. 衬线体（Times/Georgia）常规字号 ×2；
  2. 无衬线体（Arial/Segoe）常规字号 ×2；
  3. 斜体 ×2；
  4. 小字（约 9–10 pt 逻辑尺寸对应 150 dpi 栅格）×2；
  5. 双栏页 ×2（检查是否串栏）；
  6. 低分辨率（96/110 dpi）×2；
  7. 跨行长句 ×2；
  8. 带页眉页脚 ×2；
  9. 轻微倾斜/纸张纹理 ×2；
  10. 与 `tests/fixtures/compat/reading-scanned.pdf` 同源的整页样张 ×2。
- **每组指标**：字符错误率（CER，编辑距离 / 参考字符数）、词错误率（WER）、目标词（`trying` / `granted` / 两个 `duck`）命中数、单张耗时（中位数/P90，含进程启动）、内存峰值近似。
- **两条引擎**：
  - Tesseract 5：`tesseract.exe <png> stdout -l eng --psm 3 --oem 1 tsv`（与阶段 C 实际调用一致，`--psm 3` + TSV）；
  - Windows.Media.Ocr：C#/C++/WinRT 小工具调用 `OcrEngine::TryCreateFromLanguage("en-US")`，逐张输出纯文本与耗时。
- **判定**：若 Tesseract 达到常规印刷体可用且耗时满足「1500×300 区域 ≤ 0.6 s、总首字 ≤ 1.5 s」目标，按原方案进入阶段 B/C；若 Windows OCR 明显更准且更稳，再评估是否改主路径（接口不变）。

## 4. 当前未验证项

- Tesseract 5 准确率与耗时：未验证（缺引擎）。
- Windows.Media.Ocr 准确率与耗时：未验证（缺可调用方式/语言包确认）。
- 阶段 B/C/D 的代码与打包项：本轮未开始，见 `docs/需求对照与剩余计划.md` 的状态更新。
