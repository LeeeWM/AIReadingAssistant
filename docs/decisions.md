# 实施决策

## 选区与回退

使用 C++20、MSVC、Win32 和 Windows UI Automation。捕获时以操作系统返回的选区两端为基准，向前后各取最多 640 个字符单位，再用同一范围的全文复核。仅在能核实局部边界时采用原句。使用 UTF-16 半开区间。表单 Edit 控件只取选区，避免跨入其他字段。由于[实测 PDF 错位](compatibility.md)，当前对 PDF 文档和有相同特征的分组文档保守降级。首版不模拟复制。空选区、密码框、来源切换和多选区都直接终止。

## 为何单独启动本机推理进程

2026-12-15 先实测 LM Studio 0.4.30+2，原生接口按[官方请求说明](https://lmstudio.ai/docs/developer/rest/chat)设置 `store=false`、`integrations=[]`、`reasoning=off`，无历史 ID。该机外部服务启用了 `logSensitiveData` 和详细日志。在 `server-logs` 中确认一条构造的测试原句及请求体被写入 DEBUG 记录。会话存储和诊断日志是两个开关。未修改外部服务配置，也未清理用户日志。此通道仅供显式执行的构造样本基准。

2026-12-16 实测复用 LM Studio 已装的 llama.cpp CUDA 12 后端 2.86.1 和同一份 GGUF。原型使用专属子进程，绑定 127.0.0.1、临时端口和随机凭据，关闭文件日志、工具、网页界面、视觉投影和外网下载。私有运行参数见 [运行时验证](../benchmarks/runtime.py)。服务内 KV 前缀复用与应用答案缓存分开：应用答案缓存（SQLite `learning.db`）后来已接入查询链路，默认关闭，开启后完整成功回答自动写入、相同查询自动命中并标注「缓存命中」，改模板/模型/温度自动失效。代价是重新加载模型和跟随已安装版本的目录变动。程序不停止外部 LM Studio 或借用已加载实例。此决策针对正文日志暴露；完整的 Phase 3 独立发行、运行模式与恢复策略见下文对应段落。

## 外部资源

| 组件 | 版本、来源与许可 | SHA-256 |
|---|---|---|
| 4B 首选模型 | [Unsloth Qwen3.5-4B Q5_K_M](https://huggingface.co/unsloth/Qwen3.5-4B-GGUF/blob/e87f176479d0855a907a41277aca2f8ee7a09523/Qwen3.5-4B-Q5_K_M.gguf)，Apache-2.0，3,143,656,608 B | `8814232b85594dcd46c50e5b8b29324a7efe9e746edbe8a3d1df3d3fce7aad39` |
| 9B 现有对照 | [Unsloth Qwen3.5-9B Q4_K_M](https://huggingface.co/unsloth/Qwen3.5-9B-GGUF/blob/3885219b6810b007914f3a7950a8d1b469d598a5/Qwen3.5-9B-Q4_K_M.gguf)，Apache-2.0，5,680,522,464 B | `03b74727a860a56338e042c4420bb3f04b2fec5734175f4cb9fa853daf52b7e8` |
| 运行时 | [LM Studio](https://lmstudio.ai/) 本机已有的 Windows x64 后端 2.86.1，llama-server 1.1.0-dev b1-59b7165。上游 [llama.cpp](https://github.com/ggml-org/llama.cpp) MIT，LM Studio 构建及 NVIDIA 运行库按各自提供方条款使用，不随仓库分发 | exe `a004d0e8adab4f610cdabb39c3efd19f9c46579a6d47d12bbcc4c34e79de5a15`，实现 DLL `3797ea98c232813d8ff213ad322d08f4e4b7f56e5dd20cc7b28e0064acf6cab6` |

两份 GGUF 均经本机 SHA-256 与发布文件 LFS 元数据比对。模型架构 qwen35、32 个块、量化格式版本 2，内置模板都有 `enable_thinking` 和思考标记，模板 SHA-256 同为 `7f0e529032c25183bcd66c7f238da2d377f43be754a94e2725a58c4e16d2ed67`。可用 `python benchmarks/inspect_gguf.py --hash 文件名` 复核。提示词和模型文件均采用 UTF-8 相关接口处理，Windows 选区和窗口内使用 UTF-16。

## 动态语境（2026-12-16）

- **断句沿用** `core/selection.cpp` 的 `boundary()`，不为动态语境新增推理调用；`locate()` 在定位当前句后按简单文本规则决定是否带入相邻句：
  - 当前句以指代或连接词开头（he/she/it/they/them/this/that/these/those/such/but/however/therefore/thus 等，或 `in contrast`、`for example`、`on the other hand` 等多词短语）→ 带入前一句。
  - 长句模式（`Mode::Sentence`）句内出现指代或逻辑连接词（含 which/who/because/although 等）→ 带入前一句。
  - 当前句以冒号、破折号或省略号收尾（多为段落/列表/对话被换行断开）→ 带入后一句；其余情况不带后文，文学文本避免剧透。
  - 只有两侧都完整（未被 640 字窗口截断）的邻句才采用。
- **预算**：采用上下文总 UTF-8 仍 ≤ `maxContextBytes`（1280）。先保留当前句；超限时先丢后一句、再丢前一句；当前句自身超限仍降级为无语境。
- **数据与载荷**：`Snapshot` 新增 `sentence`（`Level::Full` 时当前句在 `context` 中的 UTF-16 区间，`sentenceView()` 取切片）；`span` 仍是目标在 `context` 中的位置。模型输入为 `原句：…【目标】…` 后依次追加 `前一句：…` / `后一句：…`（仅 Full 时，邻居原文同样做标记转义）；`repeated/idiom/dialogue` 的判定只看当前句。当时提示词模板未改，版本为 `c4d93f90b042`（后续模板修订后的当前版本为 `f8e8e678f2a5`）；含邻句样本尚未做基准与语义复核。
- **界面**：级别标签按实际语境显示「完整语境」；Full 时原句按钮显示为「上下文」（预览 `context` 并标出目标）；「分析整句」保留邻句语境；手动查询预填当前句。
- **验证**：`.\scripts\build.ps1` 3/3 通过（selection / app / project）；`ReaderAsk.exe --text "A book…" --payload-only` 核对两组展开载荷。未验证：真实阅读软件里的取词展开（Edge 端到端未重跑）、多句语境下的模型答案质量。

## Phase 1 原型（2026-12-16）

- **进程内结构**：单 exe + 隐藏宿主窗口（托盘、`WM_HOTKEY`、前台事件挂钩）+ 自绘浮窗；一个工作线程独占取词、模型进程与流式请求，通过 `PostMessage` 的 `Update` 结构把 generation `id` 带回 UI；UI 只接受 `id == currentId()` 的更新，新请求、取消、失焦都会递增 generation 让旧流退出。
- **提示词与基准同源**：App 与 `ReaderAsk` 共用 `src/query/prompt.cpp` 的 `buildPayload`，与 `benchmarks/run.py` 的 `fixture()` 逐条对照（`tests/app_tests.cpp` 45 项），运行时读同一份 `prompts/*.txt`。
- **运行时自动发现**：`rt::defaultConfig()` 选 `%USERPROFILE%\.lmstudio\extensions\backends` 下最新的 `llama.cpp-*cuda*` 后端（当前 2.87.0；基准记录用 2.86.1，两者都实测通过）和 `D:/LocalAI/.../Qwen3.5-4B-Q5_K_M.gguf`；生效值写入 `%APPDATA%\ReadingAssistant\config.json`，可手工修改。
- **默认快捷键改为 `ctrl+alt+q`**：本机 `ctrl+alt+d` 已被其他程序占用（`RegisterHotKey` 返回 1409），曾让启动卡在模态提示上；现在注册失败只弹托盘气泡并写日志，不阻塞启动。
- **测试钩子**：本机 `SendInput`/`keybd_event`/`mouse_event` 合成的输入不进入前台窗口，所以 App 在环境变量 `READING_ASSISTANT_TEST_HOOK=1` 时才响应 `RegisterWindowMessage("ReadingAssistant.TestHook")`（等价于按热键，前台窗口为来源）与浮窗 `WM_APP+30` 命令号（等价于点按钮）。未设置时两者都不响应；真实键盘仍需人工确认。
## Phase 2 取词适配（2026-12-16）

- **WinUI + WebView2 阅读器**：Rodel Reader 的文档由子进程 `msedgewebview2.exe` 承载，桌面 UIA 焦点落在 WinUI 桥接 Pane，无法直接拿到 TextPattern。取词在普通链路失败后，只接受父进程等于来源窗口进程的 `Chrome_WidgetWin_1` 窗口，并在该窗口内查找带键盘焦点的 UIA 元素；读取前后仍核对前台来源、焦点、同一选区和剪贴板序号。此路径不扩宽到任意浏览器窗口，避免混入其他应用内容。
- **WebView2 文本范围尾部截断**：Chromium/WebView2 的合并 TextRange 在跨尾部阅读器 UI 节点时可能比分段拼接短数个字符。只有合并结果仍包含原选区的完整前缀才采信，并按合并范围校正上下文与选区偏移；否则退回仅选区。
- **内置 PDF**：Chrome 内置 PDF 的 UIA 在测试样本上返回正确选区，按普通文档读取；Edge PDF 因实测选区错位继续保守拦截并打开手动入口。不同版本或 PDF 查看器的 UIA 行为不同，不基于一处成功放宽 Edge 的拦截规则。


## 设置窗口与热键改绑（2026-12-16）

- 基本设置使用独立原生窗口（`src/app/settings.cpp`），不做复杂的模态表单：快捷键文本 + 温度两个 EDIT，保存/取消两个按钮，Esc 取消、Enter 保存。快捷键格式与现有 `config.json` 相同，解析后以 `formatHotkey()` 规范化写回。
- 改键采用「先注销旧热键 → 尝试注册新热键 → 失败则恢复旧热键并留在窗口显示错误 → 成功才写配置」的顺序，避免冲突时静默失效或配置与运行态不一致。暂停取词时只更新待用值，不抢注热键。
- 温度通过原子值传给控制器下一次查询，不重启进程、不重新加载模型；配置保存失败也回滚热键注册。浮窗复制反馈使用状态行临时提示而非 Toast，避免复制后结果被隐藏。

## 生命周期、卸载与恢复（2026-12-16）

- **加载取消与流取消分开**：`abort_` 取消当前流式查询，`loadAbort_` 只由停止、卸载、退出和恢复设置，避免普通新查询打断正在进行的共享模型预热。本机 `/health` 探测用短 `select` 时间片轮询，二者都在停止/卸载后的秒级内生效。
- **有限恢复而非循环重启**：每个明确查询或一次睡眠恢复最多启动一次自管服务；失败后停在 `Failed`，等待用户重试。流式报错时只有 `/health` 确认服务不健康才回收进程，服务仍健康时保留进程供重试，半截文本不作为成功结果。
- **主动卸载优先于恢复**：手动卸载会记录 `manuallyUnloaded_`，睡眠恢复不自动重载；后续 Phase 3 已增加独立的 `resident` / `eco` / `manual` 三种运行模式（见下文「Phase 3 独立运行与生命周期模式」），手动模式下显式卸载后下一次明确查询仍按需加载。卸载同时废止当前 generation 并取消活动流，关闭只清理本程序的自管 Job，不触碰用户自行启动的 LM Studio。
- **睡眠恢复**：宿主窗口收到 `WM_POWERBROADCAST` 恢复事件后去重处理：隐藏旧浮窗、废止旧请求、检查 `/health` 并在原先就绪但进程消失时尝试一次重启；未主动暂停时重新注册配置中的全局快捷键，失败只提示不退出。真实 S3/S4 与实体键盘回归仍需在目标机补测。

## Phase 5 深读与学习（2026-12-16）

- **模板与模式**：Nuance/Concept 是用户主动切换的深读模式，不参与自动分类；沿用同一选区快照，只在切换时发送一次推理。Nuance 模板要求先字面意思、再可观察语气线索与“可能”解读并禁止剧透；Concept 模板要求本段含义、论点与概念关系、区分原文与背景且不编造出处。两者沿用 `【】` 目标标记和安全转义。
- **离线词典**：仓库不打包未授权词典。采用用户提供的 JSON 词典 + `meta` 来源/许可/版本字段；同词头支持数组形式提供多读音、多词性与多义项，全部返回而不是提前选唯一读音。缺词典是正常降级路径，不影响查询。默认路径 `%APPDATA%\ReadingAssistant\dictionary.json`，可用 `READING_ASSISTANT_DICTIONARY` 覆盖。
- **存储**：历史、生词本和可选缓存放在 `%APPDATA%\ReadingAssistant\learning.db`，通过系统 `winsqlite3.dll` 动态加载 SQLite API（无需随包分发 SQLite 二进制）；数据库只保存用户主动保存的内容或明确开启的历史/缓存，设置默认关闭历史与缓存。缓存键对影响答案的全部字段做长度前缀稳定编码后哈希，只写入完整成功结果。缓存此后已接入查询链路（控制器自动命中/写入，测试覆盖自动命中、位置不同不串用、模板/模型/温度/词典版本变化失效，卸载后命中不重启模型）；真实词典在浮窗的显示见「浮窗第二位显示欧路词典」记录。

## 鼠标悬停取词（2026-12-16）

- **触发与边界**：新增的悬停取词只在用户按全局快捷键时运行，作为 `capture()` 在「无可用选区 / 焦点元素无 TextPattern」时的回退；不安装鼠标钩子、不自动查询、不读取剪贴板。有选区时原路径优先且行为不变；空白、标点或明显偏离单词矩形时仍返回空选区提示或手动入口。
- **读取方式**：用 UIA `ElementFromPoint` 与 `TextPattern::RangeFromPoint` 取指针下字符偏移，再用纯函数 `hoverWordAt` 判定英文单词边界（支持内部撇号与连字符），在前后各 640 UTF-16 字符的已核实范围内用 `locate()` 建立 `Snapshot`。前台窗口、焦点元素、指针位置及单词矩形都做前后核对；Edit 控件只取单词本身；密码/敏感区、PDF/Edge 分组文档沿用原有拦截。
- **前后句语境**：`locate()` 增加默认关闭的 `surround` 参数，悬停路径开启，优先带入完整的前一句与后一句，仍受 1280 UTF-8 预算和残句丢弃规则约束；普通选区保持原来的按规则动态扩展，不改变既有载荷与基准。
- **测试与限制**：新增 `tests/hover_tests.cpp` 覆盖单词边界、重复词对齐、双侧邻句、截断窗口与预算（42 项，直接以 MSVC 编译运行通过）；`reading`/`ReaderProbe` 目标编译通过。真实浏览器悬停端到端、Rodel WebView2 悬停及多显示器坐标仍未实测，记录于 [悬停取词说明](hover-lookup.md)。


## Phase 3 独立运行与生命周期模式（2026-12-16）

- **运行模式**：配置新增 `lifecycle`（`resident` / `eco` / `manual`）与 `idle_unload_minutes`（1–1440，默认 10）。`resident` 启动后预热常驻；`eco` 启动仍预热，但在无活动请求且达到可配置空闲时长后自动卸载（记录 `runtime idle unloaded`），下次查询不静默重启而是显示可点击的「加载模型」提示；`manual` 启动、查询和睡眠恢复都不自动加载，只能由读者在托盘菜单「加载模型」或浮窗按钮显式加载。显式加载后若存在待处理的查询快照会继续完成该次查询。
- **托盘入口与资源**：托盘菜单显示模式、空闲时长和状态行，并提供「加载模型」「卸载模型」与「运行模式」子菜单；新增资源行显示助手工作集、自管推理服务工作集/专用内存和 DXGI 报告的主显卡本机显存占用/预算（`resources.cpp`，只读查询，不驻留轮询）。设置窗口增加运行模式下拉框与空闲分钟输入，保存时校验并写入配置；托盘运行模式切换也写入配置。
- **独立运行组件发现**：`defaultConfig()` 优先使用 `<exe>\runtime\llama-server.exe`（及同目录或 `vendor\` 运行库），其次环境变量 `READING_ASSISTANT_ENGINE/VENDOR/MODEL` 覆盖，再回退到开发机 LM Studio 后端与外部模型路径；模型也可放在 `<exe>\models\Qwen3.5-4B-Q5_K_M.gguf`。自管进程仍只绑定 `127.0.0.1` 临时端口、随机 Bearer 和 Job 清理。
- **验证与限制**：假服务控制器测试覆盖手动不自动加载/显式加载续跑、节能空闲卸载与提示加载、常驻不空闲卸载、手动恢复不重载；运行时测试覆盖进程号与独立路径环境覆盖；设置测试覆盖模式/空闲配置校验和资源快照格式化。真实 `llama-server` 在独立目录、退出 LM Studio 并断网条件下的启动/查词/卸载/恢复、真实托盘菜单与设置窗口交互、实体睡眠恢复仍待人工实测。

## 主界面（2026-12-16）

- **为什么自绘**：需求第 12 节限定原生 Win32，不引入 Electron/内嵌 Chromium 或常驻 Python。主窗口用 GDI 双缓冲自绘（与浮窗同一套思路），深浅色沿用系统 `AppsUseLightTheme`，无边框 + `WS_THICKFRAME` 保留系统阴影/贴靠/缩放，`DWMWA_WINDOW_CORNER_PREFERENCE` 圆角；文字输入仍用真实 EDIT 子控件，保证输入法、选区与剪贴板行为原生。
- **窗口结构**：`HomeWindow`（`home_window.*`）只做绘制、命中与数据展示，设置应用、热键切换、打开手动查询都经 `HomeHooks` 回调交回 `main.cpp`，校验仍用 `settings.cpp` 的纯函数 `validateSettings`；可单测的文案/筛选逻辑放在 `home_model.*`（`home_tests`）。原来的 `SettingsWindow` 与 `LearningWindow` 由这一窗口取代，`Popup` 用 `setLibraryOpener` / `setDataChanged` 两个回调对接。
- **托盘行为**：`WM_LBUTTONUP` / `WM_LBUTTONDBLCLK` 打开主界面；菜单首项「打开主界面」设为默认项；「设置…」打开主界面设置分区。关窗只隐藏到托盘，Esc 同效。
- **不做的**：不引入 WebView2/Direct2D 迁移、不加动画；主窗口不常驻内存，首次打开时才创建。

## 网页搜索与启动设置（2026-12-17）

- **一张引擎表，三个入口**：`src/app/weblink.h` 是唯一一份 URL 构造（UTF-8 百分号编码 + `{q}` 模板替换），查词页按钮、浮窗「⋯」菜单、迷你查词结果态共用它；`home_model` 不再留自己的编码/URL 副本。未知引擎、放错组的键与不可用的自定义模板一律回落默认（必应 / 维基中文），保证按钮不会变成死键；`webSearchEngine` 可以选搜索组或词典组，`webEncyclopedia` 只能选百科组。
- **应用不联网**：三个入口只把拼好的 URL 交给 `ShellExecuteW(L"open", …)`，不内嵌 WebView、不加网络依赖。日志先记 `web open kind=… engine=… url=…`、再记 shell 的返回值（>32 为被接受），自动跑用 `READING_ASSISTANT_NO_BROWSER=1` 关掉真实启动，真实点击只做人工确认。
- **开机自启只认注册表**：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 的值 `ReadingAssistant` 是唯一来源，`config.json` 里不存这个开关（存了就会和 Windows 实际启动的东西不一致）。命令行总是 `"<exe 完整路径>" --autostart`（带引号，路径含空格仍是一个参数），便携包挪目录后由正常启动时的 `refreshAutostart()` 自动修正。子键路径可用 `READING_ASSISTANT_RUN_KEY` 覆盖，自动测试因此不碰用户真正的自启项。
- **启动类开关即点即存**：静默启动 / 预加载 / 关闭到托盘三项取代「保存设置」流程，点一下立刻写 `config.json` 并生效（写盘失败就在窗口底部报错、开关不翻转，并重新读真实状态），因为它们是「立刻能验证效果」的开关，留在保存按钮后面只会让人点了没反应。`--autostart` 一律静默：登录时没人看得到窗口。
- **测试实例不自己弹窗**：`READING_ASSISTANT_TEST_HOOK=1` 的实例即使 `silentStart=false` 也不在启动时打开主界面，其它阶段的截图脚本仍从空桌面开始；静默启动这一项因此只能用一次非 test hook 的正常启动来核对（脚本里就是这么做的）。

## 2026-12-18 直接在词头改字

- 取词浮窗复用迷你查词的原生输入控件。只有点词头或按 F2 才进入编辑，保留原结果以便核对和取消。标题剩余区域仍可拖动。已在迷你窗口时聚焦现有搜索框，避免出现两个输入点。
- 对齐到原句的 OCR 词默认只修改原位置，保证连续两个 duck 不会一起被替换。普通查词默认单独查，跨中英文方向时去掉旧语境。收起原句时隐藏的选区也不参与下一次查询。
- 先检查前台来源和保护状态，再对按键时的坐标识别。整块纯色提前返回，小字号按需放大 2 倍，词框映射回屏幕坐标。低于 40 分的候选须确认，独立词不要求额外原句。
- 迷你窗口空闲时根据内容定高，查询后恢复用户保存的高度。流式输出只请求重绘，避免每一段文字都重排输入框和调整窗口大小。
- 中文词条统一使用完整英文行作为查词、朗读和收藏对象。允许模型把原查询完整复述为首行标签。没有可靠译词时不从例句猜词。已有收藏不回写。

## 2026-12-19 OCR 截图在内存中传递

- Windows 图像组件将屏幕像素无损编码为 PNG，经匿名管道交给本地 Tesseract。保留子进程隔离和八秒超时，不落地临时截图。直接传输原始 BMP 的小样本单次约 260 ms，传同一张 PNG 约 165 ms，因此选择先压缩。
- 旧请求被替代或取消时终止本次识别。浏览器在同一窗口内刚完成 OCR 时，八秒内再次取词仍先检查选区、悬停与保护状态，空结果可跳过重复的 150 ms 冷启动等待。只记窗口和时间，不缓存截图或识别文字。

## 2026-12-19 框选识别入口

- 保留取词键优先获取选区、悬停、OCR 的顺序。想查整个短语时从迷你窗口进入框选，避免再占用全局快捷键。选择层只画遮罩和边框，不复制整屏图片。松开后仅截取所选区域，按单一文本块识别。
- 指针取词仍以单词为主，框选则回填整个片段并等待确认，不会把区域中心的空格当作失败。密码框、跨窗口、空白和取消保留原草稿。超过 260 ms 才显示可取消的进度提示，避免瞬间闪烁。

## 2026-12-19 便携版与本机使用同一套识别组件

- 打包只复制 Tesseract 运行程序、依赖库、英文数据、TSV 配置和许可，附带构造扫描页。运行时、备选设置和个人内容分开。由清单记录是否带有英文引擎，模型与私人词典不随默认包分发。
- 配置助手只更新运行路径，保留原有快捷键、零值和开关。旧包有模型、额外文件或清单校验失败时停止覆盖，新版先生成并校验后再替换正常的旧包。
