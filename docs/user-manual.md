# 使用手册

面向日常使用，按“准备 → 启动 → 查询 → 学习 → 维护”的顺序说明。需求范围见[产品需求与实施指南](产品需求与实施指南.md)，实测支持范围见[兼容性矩阵](compatibility.md)，开发/打包发布流程见[发布说明](release.md)。

## 1. 运行要求与首次准备

- 系统：Windows 11 x64（Windows 10 1709+ 才自带 `winsqlite3.dll`，生词本/历史需要它）。当前只在 Windows 11 家庭版中文版、RTX 3070 Ti Laptop 上实测。
- 推理：需要本机 `llama-server.exe`（llama.cpp CUDA 12 构建，实测 LM Studio 后端的 2.86.1 / 2.87.0）及 NVIDIA CUDA 12 运行库，推荐模型 `Qwen3.5-4B-Q5_K_M.gguf`（3,143,656,608 字节，SHA-256 `8814232b85594dcd46c50e5b8b29324a7efe9e746edbe8a3d1df3d3fce7aad39`）。本机已有路径 `D:\LocalAI\LM-Studio-Models\unsloth\Qwen3.5-4B-GGUF\Qwen3.5-4B-Q5_K_M.gguf`。
- 磁盘/显存：模型约 3.1 GB；常驻显存实测约 4.3–4.6 GB；助手自身工作集约 16 MB。
- 首次获取依赖与日常运行分开：模型和运行时只需要预先放在本机一次，之后查词可全程断网（验证步骤见[离线验收](offline-acceptance.md)）。

### 便携包方式（推荐）

发布包由 `scripts\package.ps1` 生成在 `dist\ReadingAssistant-<版本>-win-x64`（详见[发布说明](release.md)）。把整个目录复制到本地磁盘后：

1. 若包内带有 `runtime\llama-server.exe` 和 `runtime\vendor\*.dll`，以及/或者 `models\*.gguf`，程序会自动优先使用包内 `runtime\`（也支持 `<包目录>\models\Qwen3.5-4B-Q5_K_M.gguf`）；也可以用配置助手把包内绝对路径写入用户配置：
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\configure.ps1 -ModelPath "D:\路径\Qwen3.5-4B-Q5_K_M.gguf"
   ```
   若模型已随包放在 `models\` 且原配置已有模型路径，可省略 `-ModelPath`。该脚本只写入 `%APPDATA%\ReadingAssistant\config.json`，不会修改程序目录以外其他文件。
2. 如果包内没有运行时/模型，且本机已装 LM Studio + 4B 模型，程序会按默认规则自动发现 `%USERPROFILE%\.lmstudio\extensions\backends` 下的 CUDA 运行时和 `D:\LocalAI\LM-Studio-Models` 下的 Qwen3.5-4B Q5_K_M；也可用环境变量 `READING_ASSISTANT_ENGINE` / `READING_ASSISTANT_VENDOR` / `READING_ASSISTANT_MODEL` 覆盖。换过磁盘位置时可手工编辑配置或运行 `configure.ps1`。
3. 校验包完整性：`powershell -ExecutionPolicy Bypass -File .\verify.ps1`，或对照包内 `SHA256SUMS.txt` / `manifest.json`。

### 从源码构建方式

```powershell
.\scripts\build.ps1          # Release 编译 + CTest
.\build\Release\ReadingAssistant.exe
```

需要 Visual Studio 2022 C++ x64 生成工具、Windows SDK 与 CMake ≥ 3.24。

### 配置文件

用户配置固定位于 `%APPDATA%\ReadingAssistant\config.json`（便携包不改变配置位置），首次启动自动生成：

```json
{
  "hotkey": "ctrl+alt+q",
  "temperature": 0.2,
  "engine": "C:\\...\\llama-server.exe",
  "vendor": "C:\\...\\vendor",
  "model": "D:\\...\\Qwen3.5-4B-Q5_K_M.gguf",
  "prompts": "D:\\AIReadingAssistant\\prompts",
  "lifecycle": "resident",
  "idle_unload_minutes": 10
}
```

- `engine`：`llama-server.exe` 完整路径；`vendor`：包含 `cublas64_12.dll` 等 CUDA 12 运行库的目录；`model`：GGUF 文件路径；`prompts`：含 10 个提示词模板的目录（便携包内指向包内 `prompts\`）。
- `lifecycle`：`resident` 常驻（默认，留在显存）/ `eco` 节能 / `manual` 手动；`idle_unload_minutes`：节能模式下无查询多久后卸载（1–1440，默认 10）。
- 文件损坏、字段为空或温度越界时程序回退默认值并重写规范化配置；`hotkey` 需至少含一个修饰键（如 `ctrl+alt+q`、`ctrl+shift+f5`、`win+space`）。
- **注意**：源码默认自动发现逻辑按目录名字典序选择 CUDA 运行库，可能与 CUDA 12 后端不匹配；若启动后报找不到 CUDA DLL 或健康检查失败，请直接用 `configure.ps1` 或把 `vendor` 指向 `...\backends\vendor\win-llama-cuda12-vendor-v2`。

## 2. 启动与托盘

双击 `ReadingAssistant.exe` 后不弹主窗口，常驻系统托盘并在后台预热模型（加载约 2–3 秒，期间可看到托盘提示或浮窗加载状态）。托盘右键菜单：

| 菜单项 | 作用 |
|---|---|
| 顶部状态行 | 显示模型状态（未加载/加载中/就绪/已停止等）、资源占用行（助手工作集、推理服务工作集/专用内存、主显卡本机显存占用/预算）与当前运行模式 |
| 手动查询… | 打开手动查询表单，可粘贴所选文字与原句；取词失败时也会自动打开并带原因 |
| 设置… | 修改全局快捷键、采样温度（0–2）、运行模式与节能空闲分钟数。改键被占用时窗口内报错并恢复旧热键；暂停取词时只保存待用值 |
| 暂停取词 / 启用取词 | 暂停或恢复全局快捷键取词，不卸载模型 |
| 加载模型 | 按需启动自管 `llama-server`；手动模式下启动/查询不会自动加载，需用此项或浮窗「加载模型」显式加载，加载成功后续跑待处理查询 |
| 卸载模型 | 取消当前查询、废止旧请求并停止自管的 `llama-server`、释放显存；之后不会自动重载，下一次明确查询（或重试）才按需加载 |
| 运行模式 | 常驻（留在显存）/ 节能（空闲达到配置分钟数且无活动请求时自动卸载，下次查询显示「加载模型」提示而非静默重启）/ 手动（由读者决定加载和卸载）；选择后写入配置 |
| 退出 | 注销快捷键、关闭托盘图标并回收本程序启动的 `llama-server`；不动用户自行启动的 LM Studio |

启动时若快捷键被占用或无效，托盘气泡会提示并指向“设置…”，程序不会卡住。

## 3. 日常查词流程

1. 在 Edge / Chrome 普通网页或 Chrome 内置 PDF、Rodel Reader EPUB 等已验证环境中用鼠标选中英文词、短语或整句（可打开 `samples\reading.html` 试用）。
2. 按全局快捷键（默认 `Ctrl+Alt+Q`）。只在此时由 Windows UI Automation 读取当前选区和有限邻文；读取期间浮窗先显示，不抢焦点。不模拟复制、不读取剪贴板。
3. 浮窗出现在选区旁，标题为所选文字和语境标签（完整语境 / 仅原句 / 无语境），正文流式显示中文解释；单词/短语/句子模式由轻量规则自动判断。
4. 浮窗按钮：
   - 模式标签：单词 / 短语 / 句子 / 文学细读 / 学术概念，可手动切换并沿用当前选区快照重新查询（不重复取词）。
   - 分析整句：把当前选区扩成所在整句再分析（有邻句语境时保留）。
   - 查看原句 / 上下文：展开原文并高亮目标位置。
   - 复制：复制当前解释到剪贴板，状态行短暂提示“已复制解释”或“复制失败”。
   - 收藏：把当前词/短语、解释、可选原句写入生词本（仅在主动点击时写入）。
   - 生词本：打开“生词本与历史”窗口。
   - 停止：取消当前加载或流式生成；已停止/截断的回答会标明状态且不写入缓存/历史。
   - 重试、固定、关闭：固定后不随继续阅读自动收起，下一次查询更新其内容；未固定时失焦、前台切到别的窗口或继续阅读会自动收起。浮窗获得焦点后按 Esc 关闭；未激活时不吞阅读软件的 Esc。
5. 新选区再次触发即为新查询：旧请求立即失去显示权限并被取消，单并发只保留最新请求，旧片段/报错不会覆盖新结果。
6. 空选区时鼠标旁轻提示“请先选中文字”，不调用模型；无法读取选区（如 Edge 内置 PDF 选区错位、无 TextPattern 的阅读器）时打开手动查询并说明原因。
7. 悬停取词（可选）：不划选文字，把鼠标停在英文单词上按同一快捷键，助手读取指针下的单词及前后完整邻句；只在按键触发时读取一次，不跟踪鼠标、不读剪贴板。仅支持有 UIA TextPattern 的界面（详见 [悬停取词](hover-lookup.md)），真实页面悬停仍待人工验证。

### 手动查询与回退

托盘“手动查询…”，或取词失败时自动打开：上方填所选文字，下方填原句（可只填一处）。若同一句里出现多次目标词，在原句框中重新划选目标词即可精确定位；不选则仅按所选文字解释并标记无语境。密码框、受保护内容不会读取或复制。当前不支持扫描件、图片和 OCR。

### 查询模式说明

| 模式 | 适用 | 输出重点 |
|---|---|---|
| 单词（Word） | 默认选中单词 | 此处义项与有把握的词性；若属于习语/短语动词会先解释整个表达 |
| 短语（Phrase） | 词组或手动切换 | 整体含义与原句表达 |
| 句子（Sentence） | 完整句、跨分句选区或“分析整句” | 一句话核心句意，再给主干/修饰/指代与自然译文 |
| 文学细读（Nuance） | 读者主动切换 | 字面含义与可观察语气线索，分开陈述文本证据与可能解读，避免剧透 |
| 学术概念（Concept） | 读者主动切换 | 术语在本段中的含义、作者论点与概念关系，区分原文与背景知识 |

## 4. 离线词典（可选）

仓库和发布包不内置真实词典。把符合[离线词典格式](dictionary-format.md)的 JSON 放到 `%APPDATA%\ReadingAssistant\dictionary.json`（或用环境变量 `READING_ASSISTANT_DICTIONARY` 指定）即可显示可信 IPA、词性、词形、基础释义与常见搭配；文件缺失或无效时不报错，只是省略这些字段。可先用 `samples\dictionary-sample.json` 验证格式。真实词典的来源/版本/许可证请如实填写到 `meta`。

## 5. 生词本、历史与结果缓存

从浮窗“生词本”按钮或列表进入“生词本与历史”窗口，数据存于 `%APPDATA%\ReadingAssistant\learning.db`（使用系统 `winsqlite3.dll`，不随包分发 SQLite）：

- **生词本**：仅点击“收藏”时写入；同一词的不同义项可并存；可搜索、查看详情、编辑备注、删除、清空、导出 UTF-8 CSV；可关闭“保存原句到生词本”，不保存原句也可收藏。
- **查询历史**：默认关闭。开启前窗口会说明会保存的内容（选中文字、语境、解释、时间、可选原句等）；开启后只记录完整成功的查询，停止/截断/出错不写入；可单独清空，不影响生词本。
- **结果缓存**：默认关闭；存储层支持缓存键（选中内容、实际上下文、起止位置、语境级别、模式、模型、量化、提示词版本、解释语言、词典版本）和只写入完整成功结果，但**当前版本查询链路尚未接入自动命中/写入**，界面勾选暂不会改变查询行为，计入已知限制。

隐私：默认每次查询彼此独立，正文只在内存中用于本次查询；默认日志不记正文。所有推理只访问本机 `127.0.0.1` 上的自管 `llama-server`（随机端口 + 随机 Bearer + `--offline --log-disable`），无云端账号、无联网回退。

## 6. 日志与诊断

- 应用日志：`%LOCALAPPDATA%\ReadingAssistant\app.log`，只写时间、耗时、状态/issue 码、模板名、token 数，不写原文、译文、窗口标题、文件路径或凭据。
- 日志不会自动轮转；长期使用后可先退出程序，再删除或改名该文件（下一次查询会重新创建）。清理日志不影响配置、生词本与历史。
- 配置：`%APPDATA%\ReadingAssistant\config.json`；词典：同目录 `dictionary.json`；学习数据：同目录 `learning.db`（如需备份，退出程序后复制该文件）。

## 7. 常见错误与处理

| 现象 | 原因与处理 |
|---|---|
| 托盘提示“快捷键被占用/格式无效” | 在托盘“设置…”换一个带修饰键的组合，或直接改 `config.json` 的 `hotkey` |
| 浮窗报找不到 `llama-server.exe` / CUDA 运行库目录 | 检查 `config.json` 的 `engine`/`vendor`，或用 `configure.ps1` 指向包内 `runtime\llama-server.exe` 与 `runtime\vendor`（必须是 CUDA 12 目录） |
| 找不到模型文件 | 检查 `model` 路径与文件是否完整（对照 SHA-256）；或启动时在手动/设置中重新指定 |
| 显存不足、模型加载失败 | 关闭占用显存的程序；确认驱动与 CUDA 运行库匹配；托盘“重试”或再次查询最多自动启动一次，不会反复重启 |
| 模型加载/生成中卡住 | 点浮窗“停止”可打断加载或流式生成；半截结果不会被当作成功 |
| 服务失联、超时、流中断 | 程序保持可用并显示错误；服务不健康时回收自管进程，下一次明确查询/重试再启动一次。不会静默联网下载 |
| 睡眠唤醒后 | 自动隐藏旧浮窗、丢弃过期请求、检查模型并重新注册快捷键；主动卸载状态和暂停取词状态保持 |
| Edge 内置 PDF 选词后要求手动粘贴 | Edge PDF 的 UIA 选区实测错位，程序保守拦截；把文字复制到手动查询表单即可，Chrome 内置 PDF 单词可自动取词 |
| 缺少 IPA/基础释义 | 未放置有效 `dictionary.json`，属于正常降级；按[离线词典格式](dictionary-format.md)放置后重启查询 |

## 8. 卸载与清理

退出程序后删除便携包目录即可；程序不写注册表、不安装服务。用户数据在 `%APPDATA%\ReadingAssistant`（配置、词典、学习数据库，含生词与历史）和 `%LOCALAPPDATA%\ReadingAssistant\app.log`；确认不再需要后手动删除这两个目录。模型与 LM Studio 运行时位于包外/用户目录，按需自行保留或删除。

## 9. 当前已知限制

- 真实实体键盘热键、设置窗口鼠标操作、睡眠恢复、生词本/历史窗口点击、真实授权词典导入尚未做人工端到端复核（已有单元/静态测试与假服务测试）。
- 三种模型生命周期模式（常驻/节能/手动）已实现，但仅用假服务和控制器测试验证；真实 `llama-server` 在独立目录、退出 LM Studio 并断网条件下的启动/查词/卸载/恢复，以及设置窗口/托盘/浮窗「加载模型」的人工操作仍待补测。
- 质量测试集已扩到 140 条六类样本并完成人工复核与压力测试（见[质量报告](quality-report.md)）；4B Q6_K/Q4_K_M 量化未测，真实界面端到端耗时未重跑。
- 结果缓存的自动命中尚未接入查询链路（见第 5 节）。
- 取词支持范围有限：已验证 Edge/Chrome 网页、Chrome 内置 PDF 单词、Rodel Reader EPUB；Firefox、Word、Drawboard/PDFgear、多显示器、混合 DPI 等未测试。详细证据见[兼容性矩阵](compatibility.md)。
- 结果缓存/历史可能含阅读片段，开启前请确认本机为个人可信环境；哈希不能消除已保存答案片段的隐私风险。
