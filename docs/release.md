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
  .\scripts\package.ps1 -SkipRuntime                      # 只打包程序/文档，不复制运行时
  .\scripts\package.ps1 -RuntimeDir <后端目录> -VendorDir <CUDA12 vendor目录>
  .\scripts\package.ps1 -ModelPath <Qwen3.5-4B-Q5_K_M.gguf>   # 可选把模型复制进包内 models\
  .\scripts\package.ps1 -VerifyDir .\dist\ReadingAssistant-0.1.0-win-x64
  ```

  脚本不联网下载任何文件；`-SkipBuild` 可跳过编译/测试（需已有构建产物）。包内始终包含 `verify.ps1`、`configure.ps1`、`manifest.json`、`SHA256SUMS.txt`、`README.txt`。

## 2. 包内容

| 路径 | 说明 |
|---|---|
| `ReadingAssistant.exe` / `ReaderAsk.exe` / `ReaderProbe.exe` | MSVC Release x64 静态运行库构建 |
| `prompts\*.txt`（10 个） | Word/Phrase/Sentence/Nuance/Concept 等提示词模板，版本 `f8e8e678f2a5`，不要删除 |
| `runtime\llama-server.exe`、`runtime\vendor\` | 可选：llama.cpp CUDA12 `llama-server.exe` 及配套 DLL、NVIDIA CUDA12 运行库（仅在打包时从本机复制，不入库）；程序启动时优先自动发现包内该布局 |
| `models\` | 可选：仅在指定 `-ModelPath` 时复制 GGUF，不入库 |
| `docs\` | `user-manual.md`、`release.md`、`offline-acceptance.md`、`compatibility.md`、`dictionary-format.md`、`benchmark-results.md` |
| `README.md`、`README.txt`、`THIRD-PARTY-NOTICES.md`（及存在的 `LICENSE`） | 使用入口与许可说明 |
| `samples\` | 构造样本 `reading.html`、`dictionary-sample.json`（不含用户资料） |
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

校验方法：

- 包目录：`powershell -ExecutionPolicy Bypass -File .\verify.ps1` 或 `.\scripts\package.ps1 -VerifyDir <包目录>`，逐文件核对 `manifest.json` 与 `SHA256SUMS.txt` 的 SHA-256 与大小。
- zip：`Get-FileHash .\dist\ReadingAssistant-0.1.0-win-x64.zip -Algorithm SHA256` 对照同名 `.sha256`。
- 模型：`python benchmarks\inspect_gguf.py --hash <GGUF>` 或 `Get-FileHash <GGUF> -Algorithm SHA256`。

## 4. 当前测试报告（2026-12-16）

| 验证 | 结果 | 证据 |
|---|---|---|
| Release 构建 + CTest | 通过（13/13：selection / app / hover / settings / runtime / controller / project / learning / home / popup / eudic / phrase / ocr） | [开发进度](progress.md) 最新记录 |
| Python unittest | 65 条通过（`python -m unittest discover -s tests`） | [开发进度](progress.md) 最新记录 |
| 推理基准 | 4B Q5_K_M temp 0.2：dev 9/9、holdout 6/6；显存约 4.6 GiB、约 75–80 tok/s | [基准结果](benchmark-results.md)（15 条基础模式样本） |
| Phase 4 质量与性能 | 140 条六类构造样本，4B temp 0.2 通过 137/140；三组温度与 9B 对照；150 次连续查询/取消/空闲/重载压测完成 | [质量报告](quality-report.md) |
| 真实应用取词 | Edge/Chrome 网页、Chrome 内置 PDF 单词、Rodel Reader EPUB 通过；Edge 内置 PDF 自动路径拦截并回退手动 | [兼容性矩阵](compatibility.md) |
| 打包与校验 | `scripts/package.ps1` 生成目录包（47 个文件、约 957 MB，含本机 CUDA12 运行时与文档），`-VerifyDir` 与包内 `verify.ps1` 全部文件 SHA-256/大小校验通过；在临时空 `APPDATA` 下包内 `ReaderAsk.exe` 自动发现包内 `runtime\` 并用 `trying` 样本完成查询（tpl=word，约 3 s 加载 + 0.63 s 生成）；`configure.ps1` 写入路径后 `granted` 样例（tpl=idiom）也通过 | 本次交付（dist 不入库，可复现命令见上） |
| 离线断网验收 | 本机链路/回环/打包校验已验证；**物理断网后完整人工界面验收未完成** | [离线验收](offline-acceptance.md) 第 4 节 |
| 质量与性能完整验收 | 部分完成：140 条六类样本已人工复核（4B·0.2 137/140，提示词修订后 `2b7e50516bcc` 重跑 138/140）；4B Q4_K_M / Q6_K / Q8_0 量化对比已决定不做；最新提示词 `f8e8e678f2a5` 未整卷重跑，真实界面端到端耗时未重跑 | [质量报告](quality-report.md) 第 5 节 |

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

1. 结果缓存已接入查询链路（默认关闭；开启后完整成功回答自动写入、相同查询自动命中并标注「缓存命中」，改模板/模型/温度自动失效）；真实 `llama-server` 下的命中耗时未实测。
2. 生命周期（常驻/节能/手动）已实现并通过假服务/控制器单测，但尚未在退出 LM Studio、断开外网、独立目录真实 `llama-server` 条件下完成启动/查词/卸载/恢复及托盘/设置/浮窗人工操作复核。
3. 质量测试集已扩到 140 条（六类达标）；4B Q4_K_M / Q6_K / Q8_0 量化对比已决定不测（默认 Q5_K_M 够用），9B Q4_K_M 仅作对照；最新提示词 `f8e8e678f2a5`（固定中文标签输出）未整卷重跑 140 条；样本仍是构造语料，长期稳定性与真实界面端到端耗时仍需复测；悬停取词已在 Edge/Chrome 独立配置用探针验证（需无障碍文本树，冷启动首次可能落空），Rodel 悬停待人工验证。
4. 真实实体键盘热键、设置窗口鼠标操作、睡眠/S3/S4 恢复、生词本/历史窗口人工点击与导出、真实授权词典导入、重复卸载/加载压测仅单测/静态检查/假服务验证。
5. 取词范围：已验证 Edge/Chrome/Firefox 网页、Microsoft Word（DOCX）、Chrome 内置 PDF（含跨行整句与跨栏）、Rodel Reader EPUB；Firefox 与 Edge 内置 PDF 保守拦截并转手动粘贴，Drawboard PDF 自动取词不可用并直接弹手动表单；PDFgear 本机未安装、多显示器与混合 DPI 未测；不支持扫描件/OCR（OCR 阶段 A 预检见 `ocr-benchmark.md`，缺 Tesseract 待负责人提供）。
6. 生词本条目暂未保存选区范围；「阅读来源」只有数据库列与 CSV 列，还没有录入入口。
7. 源码自动发现默认按目录字典序挑 CUDA vendor，可能选到非 CUDA12 目录；便携包内 `runtime\vendor` 或 `configure.ps1` 会显式指向正确目录，若脱离包使用请确认 `config.json` 的 `vendor`。

维护清单：

- 每次发布前重跑 `.\scripts\build.ps1`、`.\scripts\package.ps1`、`.\scripts\package.ps1 -VerifyDir ...`，确认 `git status` 不含模型/运行时/构建产物/用户数据（`.gitignore` 已覆盖 `/dist/`、`/build*/`、`*.gguf*`、`*.db*`、`/runtime/`、`/models/`、`/output/`）。
- 更新版本时同步 `CMakeLists.txt` 的 `project(... VERSION)`、本页、`README.md` 与本说明的包路径；保留 `THIRD-PARTY-NOTICES.md`。
- 日志 `%LOCALAPPDATA%\ReadingAssistant\app.log` 不自动轮转，按需在退出后清理；用户数据 `%APPDATA%\ReadingAssistant\`（`config.json`、`dictionary.json`、`learning.db`）升级前可退出后备份。
- 回滚：保留上一版便携包目录与 `config.json` 备份，退出程序后替换目录即可；数据库结构如未来变更需在发布说明中注明迁移/备份步骤。
- 不把模型、第三方运行时、CUDA DLL、构建产物、用户数据库、私人语料或凭据提交到 Git。
