# 离线使用验收

目标：在**外网断开**的条件下，从解压便携包/启动程序到完成查词、模式切换、取消、卸载与退出，全程只访问本机 `127.0.0.1`，不依赖云端账号、付费 API 或联网下载。首次获取模型与运行时是单独的准备工作；本页验证的是准备完成后的日常运行。

## 1. 验收前准备

1. 已获得 `dist\ReadingAssistant-<版本>-win-x64` 便携包（或从源码 `.\scripts\build.ps1` 构建），且本机已有：
   - 模型 `Qwen3.5-4B-Q5_K_M.gguf`（3,143,656,608 字节，SHA-256 `8814232b85594dcd46c50e5b8b29324a7efe9e746edbe8a3d1df3d3fce7aad39`）；或包内 `models\` 已包含该文件；
   - 包内 `runtime\llama-server.exe` + `runtime\vendor\*.dll`，或本机 LM Studio 的 CUDA 12 后端；
   - 对照 `manifest.json` 的 `ocrBundled`。验收图片查词需要 `runtime\tesseract\` 下的引擎和英文数据。
   - 朗读（可选）：包内 `runtime\piper\`（`piper.exe` + `voices\en_GB-*.onnx` / `en_US-*.onnx`，纯本地，不联网）；没有该目录时自动回落 Windows 本地 SAPI 语音。
2. 运行包内 `verify.ps1`，确认 `manifest.json` / `SHA256SUMS.txt` 校验通过。
3. 关闭或退出 LM Studio（验证独立运行，不借用其已加载模型和端口）；确认没有遗留 `llama-server.exe`。
4. 包内已带 `runtime\llama-server.exe`、`runtime\vendor`、`models\*.gguf` 时程序会自动优先发现，通常无需手改配置；如使用包外路径，按[使用手册](user-manual.md)运行 `configure.ps1 -ModelPath <GGUF路径>` 或手工确认 `%APPDATA%\ReadingAssistant\config.json` 的 `engine` / `vendor` / `model` / `prompts` 可用（`vendor` 必须是 CUDA 12 目录）。
5. 准备构造样本：`samples\reading.html`（在浏览器打开）以及命令行样本（不使用私人阅读材料）。

## 2. 断开外网

任选一种，确保不影响本机回环通信：

- 打开 Windows 飞行模式并关闭 Wi-Fi；或
- 在“网络和 Internet → 高级网络设置”中禁用所有联网适配器（保留 Loopback）；或
- 拔掉网线并断开 Wi-Fi。

确认断开：`Test-NetConnection 1.1.1.1 -Port 443` 应失败（或浏览器无法打开外部网页）。不要禁用 `127.0.0.1` 回环。

## 3. 验证步骤与通过标准

| # | 步骤 | 通过标准 | 记录 |
|---|---|---|---|
| 1 | 在断网状态启动包内 `ReadingAssistant.exe` | 托盘出现，模型加载完成（或首次查询时加载成功），无联网报错 | 待人工记录 |
| 2 | 打开 `samples\reading.html`，选中 `trying` / `granted` / 两个 `duck` 等，按 `Ctrl+Alt+Q` | 浮窗出现并流式显示中文解释；`granted` 识别 `took her silence for granted`；两个 `duck` 分别为低头躲避/鸭子；不抢焦点、不改变剪贴板 | 待人工记录 |
| 3 | 切换 短语 / 句子 / 细读 / 概念，展开原句/上下文，点击复制、停止、固定、关闭（Esc） | 均有对应结果或状态提示；旧请求不覆盖新结果；停止后标明状态 | 待人工记录 |
| 4 | 连续快速查询 A → B → C，中途点停止 | 只显示最新请求；旧片段/报错不覆盖；界面不卡死 | 待人工记录 |
| 5 | 托盘“卸载模型”与运行模式（始终就绪/空闲时释放显存/手动加载） | 卸载取消当前请求，`llama-server` 退出，显存回落，睡眠恢复或等待不会自动重载；空闲时释放显存达到空闲时长自动卸载、下次查询提示「加载模型」而不静默重启；手动加载模式下启动/查询/恢复不自动加载，须点托盘或浮窗「加载模型」；下一次明确查询/加载成功后续跑 | 待人工记录 |
| 6 | 托盘“退出” | 托盘图标消失，无残留 `llama-server.exe`，显存释放；用户自行启动的 LM Studio 不受影响 | 待人工记录 |
| 7 | 查看 `%LOCALAPPDATA%\ReadingAssistant\app.log` | 只有时间、耗时、状态、模板名、token 数等诊断字段，不含阅读正文/译文 | 待人工记录 |
| 8 | 观察连接：查询时运行 `Get-NetTCPConnection -State Established,Listen -OwningProcess (Get-Process llama-server).Id`（或 `netstat -ano`） | 仅 `127.0.0.1` 回环监听/连接；无外部地址 | 待人工记录 |
| 9 | 放置 `samples\dictionary-sample.json` 为 `%APPDATA%\ReadingAssistant\dictionary.json` 后再查询 | 浮窗出现 IPA/词性与基础释义；删除/改名后查询仍正常，仅省略这些字段 | 待人工记录 |
| 10 | 打开 `samples\reading-scanned.pdf` 放大到 125%，指向同一句中两处 duck 并分别取词，再点词头试改、按 Esc | 首处指低头躲避，第二处指鸭子。取消后原结果仍在 | 待人工记录 |
| 11 | 打开 `samples\reading-scanned-page.png`，在迷你查词点「框选识别」，拖过 for granted | 整个短语填回输入框并全选，核对后按回车才查询。第二次框选时右键取消，已有输入保留 | 待人工记录 |

### 命令行离线冒烟（可自动复核）

断网后也可用与主程序共用同一条推理链路的 `ReaderAsk.exe` 验证（不会打开界面，不读写历史/生词本）：

```powershell
.\ReaderAsk.exe --text "She found his attitude rather [trying]." --mode word
.\ReaderAsk.exe --text "He took her silence for [granted]." --mode word
.\ReaderAsk.exe --text "She saw him [duck] as a duck flew past." --mode word
.\ReaderAsk.exe --text "She saw him duck as a [duck] flew past." --mode word
```

通过标准：均输出对应中文解释（`trying` 为令人心烦/考验耐心的，`granted` 识别整体搭配，第一个 `duck` 为低头躲避、第二个为鸭子），进程正常退出且无外网连接。`--payload-only` 可只检查提示词载荷、不调用模型。

## 4. 已完成证据与未完成项

- **已验证（2026-12-16，本机有网环境下的本机链路）**：
  - 自管 `llama-server` 以 `--offline --no-webui --no-mmproj --reasoning off --log-disable`、随机端口与随机 Bearer 启动，只绑定 `127.0.0.1`；单元测试覆盖健康检查、取消加载、进程死亡与有限恢复。
  - Edge/Chrome 网页与 Rodel Reader EPUB 的取词、浮窗端到端与 `trying/granted/duck` 样例在[开发进度](progress.md)中记录（这些实测当时未物理断开外网）。
  - `scripts/package.ps1` 生成便携包并用 `-VerifyDir` / 包内 `verify.ps1` 校验 SHA-256 与大小通过（打包验证本身不联网）。
- **2026-12-16 晚便携包冷启动复测（未物理断网；退出 LM Studio、无 LM Studio 进程、临时空 `APPDATA`）**：用干净提交树 `scripts\package.ps1 -Zip` 新打 `dist\ReadingAssistant-0.1.0-win-x64`（47 文件、957.4 MB，含包内 CUDA12 运行时，模型不随包）；空 `APPDATA` 运行包内 `configure.ps1 -ModelPath <4B Q5_K_M>` 写入 `config.json`（engine/vendor/prompts 全指向包内），启动包内 `ReadingAssistant.exe`（`READING_ASSISTANT_TEST_HOOK=1`）到日志 `runtime ready` 共 **2738 ms**（`load_ms=2516`，版本 0.1、hotkey=ctrl+alt+q），进程保持存活；退出后无包内 `llama-server` 残留；同一沙盒下包内 `ReaderAsk.exe --text "She found his attitude rather [trying]." --mode word` 冷查询墙钟 **3630 ms**（加载 2554 ms + 查询 544 ms，29 tokens，status=ok，答案「令人烦恼的」）。加载模型后的空闲 `nvidia-smi` 采样与桌面基线见 `benchmark-results.md`。
- **2026-12-19，未断网**。在本机的 Chrome 125% 扫描 PDF 试过两个 duck、granted 和 trying。在构造图片上试过低置信度纠错和框选 for granted，结果见[兼容记录](compatibility.md)与[OCR 实测](ocr-benchmark.md)。
- **尚未完成（不计为已验证）**：
  - 在**物理断开外网**后由人工按上表第 1–11 项完成完整界面验收并留存日期、机器、版本与结果；上表“待人工记录”需逐项填写。
  - 真实实体键盘热键、设置窗口鼠标操作、睡眠恢复、生词本/历史窗口人工点击与导出。
  - 无 LM Studio 安装的全新机器上仅靠便携包运行时+模型的冷启动复测：2026-12-16 晚已在本机退出 LM Studio、空 `APPDATA` 下完成便携包冷启动与 `ReaderAsk` 冷查询（见上），但本机仍装有 LM Studio、模型在包外，且未物理断网；全新机器与物理断网页仍需负责人确认。

## 5. 记录模板

```text
日期 / 机器 / Windows 版本 / 显卡与驱动：
包路径与版本 / manifest 校验结果：
断网方式与确认结果：
模型路径与 SHA-256 复核：
1 启动：  2 网页取词：  3 模式与按钮：  4 快速切换：  5 卸载：
6 退出与残留：  7 日志脱敏：  8 仅回环连接：  9 词典降级：
10 图片取词与就地编辑，11 框选回填与取消
ReaderAsk 四例输出摘要：
失败项、复现步骤与下一步：
```
