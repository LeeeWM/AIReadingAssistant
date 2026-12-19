# 发布说明与维护

本页给发布者/维护者：如何生成便携包、包里有什么、需要哪些外部资源、如何校验、当前测试报告与已知限制。日常使用见[使用手册](user-manual.md)，断网验收见[离线验收](offline-acceptance.md)，需求基线见[产品需求与实施指南](产品需求与实施指南.md)。

## 1. 发布物与可运行入口

- 便携包目录：`dist\ReadingAssistant-0.1.0-win-x64\`（由 `scripts\package.ps1` 生成，`dist/` 已被 `.gitignore` 忽略，不提交仓库）。
- 压缩包（带 `-Zip` 时）：`dist\ReadingAssistant-0.1.0-win-x64.zip` 及同名 `.sha256`。
- 可运行入口：包内 `ReadingAssistant.exe`（托盘常驻主程序）；附带 `ReaderAsk.exe`（命令行整条查询链路）、`ReaderProbe.exe`（UIA 取词探针）。
- 源码入口：`.\scripts\build.ps1` 编译并运行 CTest，产物在 `build\Release\`。
- 生成命令（默认编译+测试，然后自动发现本机 LM Studio CUDA12 运行时并打包）：

  ```powershell
  .\scripts\package.ps1                                  # 目录包，含运行时（若本机可发现）
  .\scripts\package.ps1 -Zip                              # 另生成 zip 与 .sha256
  .\scripts\package.ps1 -SkipRuntime                      # 不复制 llama.cpp 与 CUDA，仍可带语音和 OCR
  .\scripts\package.ps1 -RuntimeDir <后端目录> -VendorDir <CUDA12 vendor目录>
  .\scripts\package.ps1 -ModelPath <Qwen3.5-4B-Q5_K_M.gguf>   # 可选把模型复制进包内 models\
  .\scripts\package.ps1 -VerifyDir .\dist\ReadingAssistant-0.1.0-win-x64
  ```

  脚本不联网下载任何文件；`-SkipBuild` 可跳过编译/测试（需已有构建产物）。包内始终包含 `verify.ps1`、`configure.ps1`、`manifest.json`、`SHA256SUMS.txt`、`README.txt`。 重新打包前请退出旧版程序。若原包中有额外文件、链接、GGUF 或已修改的程序文件，脚本保留原目录。用 `-OutDir` 选择另一个目录即可。

## 2. 包内容

| 路径 | 说明 |
|---|---|
| `ReadingAssistant.exe` / `ReaderAsk.exe` / `ReaderProbe.exe` | MSVC Release x64 静态运行库构建 |
| `prompts\*.txt`（11 个） | Word/Phrase/Sentence/Nuance/Concept 等英文阅读提示词模板（10 个，benchmark 修订号 `f8e8e678f2a5` 未变）+ `chinese.txt` 中文查外语模板（独立 system prompt），不要删除 |
| `runtime\llama-server.exe`、`runtime\vendor\` | 可选：llama.cpp CUDA12 `llama-server.exe` 及配套 DLL、NVIDIA CUDA12 运行库（仅在打包时从本机复制，不入库）；程序启动时优先自动发现包内该布局 |
| `runtime\piper\` | 可选（默认随包）：Piper 离线神经网络语音 `piper.exe` + 依赖 DLL + `espeak-ng-data\` + `voices\en_GB-cori-high.onnx`（英式）/ `voices\en_US-lessac-high.onnx`（美式）及各自 `.onnx.json`（本机 `runtime\piper\` 存在时复制，不入库）；缺失时朗读回落到 Windows SAPI |
| `runtime\tesseract\` | 本地英文 OCR。打包时如有该引擎，一并复制可执行文件、依赖 DLL、许可、英文数据和 TSV 配置。用 `manifest.json` 的 `ocrBundled` 确认 |
| `models\` | 可选：仅在指定 `-ModelPath` 时复制 GGUF，不入库 |
| `docs\` | 用户手册、发布与验收、兼容性、词典格式、悬停取词、OCR 方案与实测、质量与基准记录、需求基线。开发日志和测试源码见仓库 |
| `README.md`、`README.txt`、`THIRD-PARTY-NOTICES.md`（及存在的 `LICENSE`） | 使用入口与许可说明 |
| `samples\` | 构造样本 `reading.html`、`reading-scanned.pdf`、`reading-scanned-page.png`、`dictionary-sample.json` |
| `configure.ps1`、`verify.ps1`、`manifest.json`、`SHA256SUMS.txt` | 包内路径配置助手、完整性与 SHA-256 校验 |

## 3. 外部依赖、模型与校验

仓库与包不包含未授权数据。需要自备（或由打包脚本从本机复制）的外部资源：

| 资源 | 版本/来源 | 许可 | 校验 |
|---|---|---|---|
| Qwen3.5-4B Q5_K_M | [Unsloth Qwen3.5-4B-GGUF](https://huggingface.co/unsloth/Qwen3.5-4B-GGUF) | Apache-2.0 | 3,143,656,608 B；SHA-256 `8814232b85594dcd46c50e5b8b29324a7efe9e746edbe8a3d1df3d3fce7aad39`；`python benchmarks\inspect_gguf.py --hash <文件>` 复核 |
| 9B 对照 Q4_K_M（非默认） | [Unsloth Qwen3.5-9B-GGUF](https://huggingface.co/unsloth/Qwen3.5-9B-GGUF) | Apache-2.0 | 5,680,522,464 B；SHA-256 `03b74727a860a56338e042c4420bb3f04b2fec5734175f4cb9fa853daf52b7e8` |
| llama.cpp CUDA12 后端 | 上游 llama.cpp（MIT），本机 LM Studio 2.86.1 / 2.87.0 构建 | MIT + LM Studio 提供方条款 | exe 2.86.1 SHA-256 `a004d0e8adab4f610cdabb39c3efd19f9c46579a6d47d12bbcc4c34e79de5a15`；包内 `manifest.json` 记录实际复制文件哈希 |
| NVIDIA CUDA 12 运行库 | 本机 LM Studio `vendor\win-llama-cuda12-vendor-v2` | NVIDIA EULA | 包内 `manifest.json` 记录哈希；对外分发前核对再分发条款 |
| 离线词典 | 用户自备 | 由用户确认并保留 `meta` | 仓库仅含构造样本 `tests/fixtures/dictionary-sample.json`（CC0-1.0） |
| Piper 语音运行时 + 英/美音色 | [rhasspy/piper](https://github.com/rhasspy/piper) `2023.11.14-2`；[rhasspy/piper-voices](https://huggingface.co/rhasspy/piper-voices) `en_GB/cori/high`、`en_US/lessac/high` | Piper/ONNX Runtime MIT，espeak-ng GPL-3.0，音色按各自模型卡 | 见 `THIRD-PARTY-NOTICES.md` 的哈希；包内 `manifest.json` 记录实际复制文件 |

校验方法：

- 包目录：`powershell -ExecutionPolicy Bypass -File .\verify.ps1` 或 `.\scripts\package.ps1 -VerifyDir <包目录>`，逐文件核对 `manifest.json` 与 `SHA256SUMS.txt` 的 SHA-256 与大小。
- zip：`Get-FileHash .\dist\ReadingAssistant-0.1.0-win-x64.zip -Algorithm SHA256` 对照同名 `.sha256`。
- 模型：`python benchmarks\inspect_gguf.py --hash <GGUF>` 或 `Get-FileHash <GGUF> -Algorithm SHA256`。

## 4. 当前测试报告（2026-12-19）

| 验证 | 结果 | 证据 |
|---|---|---|
| Release 构建 + CTest | 通过（14/14：selection / app / hover / settings / runtime / controller / project / learning / home / popup / eudic / speech / phrase / ocr） | [开发进度](progress.md) 最新记录 |
| Python unittest | 81 条通过（`python -m unittest discover -s tests`） | [开发进度](progress.md) 最新记录 |
| 推理基准 | 4B Q5_K_M temp 0.2：dev 9/9、holdout 6/6；显存约 4.6 GiB、约 75–80 tok/s | [基准结果](benchmark-results.md)（15 条基础模式样本） |
| Phase 4 质量与性能 | 140 条六类构造样本；4B temp 0.2 原复核 137/140；当前提示词 `f8e8e678f2a5` 整卷重跑 140/140 条 `ok`，助手逐条复核 138/140（失败 `s03`、`l01`，见质量报告新增小节）；三组温度与 9B 对照；150 次连续查询/取消/空闲/重载压测完成 | [质量报告](quality-report.md)、[基准结果](benchmark-results.md) |
| 真实应用取词 | Chrome 网页、原生输入框、图片与 Chrome 125% 扫描 PDF 已测。相同一句的两个 duck 均返回相应词义，框选短语先核对再查询 | [兼容性矩阵](compatibility.md)、[OCR 实测](ocr-benchmark.md) |
| 打包与校验 | `scripts/package.ps1 -SkipBuild -Zip` 生成便携包。用 `-VerifyDir` 和解压后的 `verify.ps1` 核对，实际文件及哈希见同版 `manifest.json` 和 `.zip.sha256` | [离线验收](offline-acceptance.md) 第 4 节 |
| 离线断网验收 | 本机链路/回环/打包校验已验证；**物理断网后完整人工界面验收未完成** | [离线验收](offline-acceptance.md) 第 4 节 |
| 质量与性能完整验收 | 部分完成：140 条六类样本已复核（4B·0.2 原 137/140）；当前提示词 `f8e8e678f2a5` 整卷重跑 140/140 条 `ok`，助手逐条复核 138/140（失败 `s03`、`l01`，待负责人抽查）；4B 其他量化已决定不做；真实界面端到端耗时未重跑；缓存命中真实模型实测 0 ms（≤50 ms 目标）、空闲 GPU 采样见基准结果 | [质量报告](quality-report.md) 第 5 节 |

复现步骤：

```powershell
.\scripts\build.ps1
.\scripts\package.ps1 -SkipBuild -Zip
.\scripts\package.ps1 -VerifyDir .\dist\ReadingAssistant-0.1.0-win-x64
python -m unittest discover -s tests -v
python benchmarks\runtime.py
.\build\Release\ReaderAsk.exe --text "He took her silence for [granted]." --mode word
```

## 5. 已知限制与维护事项

已知限制（与使用手册、进度记录一致）：

1. 结果缓存已接入查询链路（默认关闭；开启后完整成功回答自动写入、相同查询自动命中并标注「缓存命中」，改模板/模型/温度自动失效）；真实 `llama-server` 下命中实测 0 ms（日志毫秒精度 <1 ms，≤50 ms 目标达成）。缓存默认上限 5000 条 / 50 MB，可在 `config.json` 用 `cacheMaxEntries` / `cacheMaxBytes` 调整（重启生效），写入超限淘汰最旧，主界面历史页显示当前占用。
2. 生命周期（常驻/节能/手动）已实现并通过假服务/控制器单测；便携包在临时空 `APPDATA`、无 LM Studio 进程条件下的冷启动/查询已验证（2738 ms 到 runtime ready、ReaderAsk 冷查询 3630 ms）；完整离线验收中的卸载/恢复及托盘/设置/浮窗人工操作复核仍未完成。
3. 质量测试集已扩到 140 条（六类达标）；4B Q4_K_M / Q6_K / Q8_0 量化对比已决定不测（默认 Q5_K_M 够用），9B Q4_K_M 仅作对照；当前提示词 `f8e8e678f2a5` 整卷重跑 140 条后由助手逐条复核为 138/140（失败 `s03`、`l01`，待负责人抽查）；样本仍是构造语料，长期稳定性与真实界面端到端耗时仍需复测；悬停取词已在 Edge/Chrome 独立配置验证（Chromium 冷启动首次自动重试一次 150 ms 后首次即成功），Word/Firefox 悬停边界已补测，Rodel 悬停待人工验证。
4. 真实实体键盘热键、设置窗口鼠标操作、睡眠/S3/S4 恢复、生词本/历史窗口人工点击与导出、真实授权词典导入、重复卸载/加载压测仅单测/静态检查/假服务验证。
5. 选中或指向英文优先使用可读文本。扫描页可用本地英文 OCR 或迷你窗口的框选识别。受保护的控件和不可靠的来源会停止取词。主要支持印刷体英文，复杂排版、斜体、低对比度图片仍可能出错。详见[兼容性矩阵](compatibility.md)和[OCR 实测](ocr-benchmark.md)。
6. 生词本条目暂未保存选区范围；「阅读来源」已在主界面生词本详情提供手工输入框（不自动记录窗口标题），保存/展示/搜索/CSV 导出均带上。
7. 源码自动发现默认按目录字典序挑 CUDA vendor，可能选到非 CUDA12 目录；便携包内 `runtime\vendor` 或 `configure.ps1` 会显式指向正确目录，若脱离包使用请确认 `config.json` 的 `vendor`。
8. 托盘/窗口图标已处理 `WM_DPICHANGED` / 显示设置变化并按 `app.ico` 九档重载（LoadImageW），但本机仅单屏 1920×1080 100%，真实多显示器/125%/150% 缩放未实测；隐藏宿主窗口若与托盘不在同一 DPI 屏幕，WM_DPICHANGED 可能不投递。
9. `app.log` 超过 1 MB 自动轮转为 `app.log.1` 并保留 1 份（旧备份被覆盖），内容与隐私口径不变。

维护清单：

- 每次发布前重跑 `.\scripts\build.ps1`、`.\scripts\package.ps1`、`.\scripts\package.ps1 -VerifyDir ...`，确认 `git status` 不含模型/运行时/构建产物/用户数据（`.gitignore` 已覆盖 `/dist/`、`/build*/`、`*.gguf*`、`*.db*`、`/runtime/`、`/models/`、`/output/`）。
- 更新版本时同步 `CMakeLists.txt` 的 `project(... VERSION)`、本页、`README.md` 与本说明的包路径；保留 `THIRD-PARTY-NOTICES.md`。
- 日志 `%LOCALAPPDATA%\ReadingAssistant\app.log` 超过 1 MB 自动轮转为 `app.log.1`（保留 1 份，不累积）；用户数据 `%APPDATA%\ReadingAssistant\`（`config.json`、`dictionary.json`、`learning.db`）升级前可退出后备份。
- 回滚：保留上一版便携包目录与 `config.json` 备份，退出程序后替换目录即可；数据库结构如未来变更需在发布说明中注明迁移/备份步骤。
- 不把模型、第三方运行时、CUDA DLL、构建产物、用户数据库、私人语料或凭据提交到 Git。
