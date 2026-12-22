# 开发进度

## 2026-12-15 · Phase 0 环境检查

初始目录仅有需求基线，已按原路径建立本地 Git 仓库。第 11.1 节的真实取词、模型验证、汇合验证和原型验收分别记录，未执行的检查不计为成功。

- Windows 11 家庭版中文版 10.0.26300，i7-12700H，14 核 20 线程，可见内存约 15.80 GiB，接电。初测 D 盘约 58.2 GiB 可用。
- RTX 3070 Ti Laptop 8192 MiB，驱动 621.40，nvidia-smi 报告 CUDA UMD 13.5。初查总占用 981 MiB。实际 CUDA 推理另测。
- Git 2.56.1.windows.2，VS 2022 Build Tools，MSVC x64 19.44.35230，Windows SDK 10.0.26100.0，VS 随附 CMake / CTest 3.31.6-msvc6。Python 3.13.17 仅供开发。
- LM Studio 0.4.30+2，lms f2451dc，选定 llama.cpp-win-x86_64-nvidia-cuda12-avx2 2.86.1。运行时目录含 llama-server.exe，未做独立部署验证。lms ls 唤起本地服务后确认只监听 127.0.0.1:8121，未加载模型。初查已有 Qwen3.5-9B Q4_K_M，缺 4B Q5_K_M。
- 发现 Edge 159.0.4402.55、Chrome 159.0.8154.59、Firefox 162.0、Rodel Reader 2.2611.3.0、Word、Drawboard PDF。安装记录不代表已验证兼容。

## Phase 0 取词探针

本机根目录运行 `.\scripts\build.ps1` 完成 Release 编译与 CTest。已验证 [Edge 和 Chrome 的 16 个网页样本及 Edge PDF 降级](compatibility.md)。UIA 读取不调用复制。Edge 的 PDF 选区会偏移，自动路径已拦截。

未验证：Rodel Reader 的 EPUB 取词（`output/pdf/ReaderLab.epub` 已生成，尚未在阅读器里实测）、其他阅读器、多显示器。

## 2026-12-16 · Phase 0 推理基准

- 下载并校验 Qwen3.5-4B Q5_K_M（3,143,656,608 字节）到 `D:\LocalAI\LM-Studio-Models\unsloth\Qwen3.5-4B-GGUF\`。`python benchmarks/inspect_gguf.py --hash <文件>` 复核元数据与 SHA-256。
- 发现本机 LM Studio 外部服务开启 `logSensitiveData`，构造原句即使 `store=false` 也会写入其 DEBUG 日志，因此原型改用自管 `llama-server.exe` 子进程（127.0.0.1 随机端口、随机 Bearer、`--log-disable --offline --no-webui --no-mmproj --reasoning off`），记录见 [实施决策](decisions.md)。
- 基准工具：`benchmarks/run.py`（dev / holdout、三组温度、重复、取消、`--capture` 真实取词守卫）、`runtime.py`（子进程与显存采样）、`summarize.py`、`inspect_gguf.py`。`prompts/` 为 8 个提示词模板，当前版本 `c4d93f90b042`。
- 测试集 `benchmarks/cases.json` 共 15 条：9 条 dev、6 条 holdout。结果与语义复核见 [基准结果](benchmark-results.md)。4B 在 temp 0.2 下 dev 9/9、holdout 6/6 达标，常驻显存约 4.6 GiB，加载约 2.8 s，约 75–80 tok/s，首字节约 110–180 ms。

## 2026-12-16 · Phase 1 原型（可试用）

代码（commit 见 git log，`src/` 下）：

- `src/core/json.*`（最小 JSON 解析/转义）、`src/core/sse.*`（SSE 事件切分）。
- `src/query/prompt.*`：`buildPayload()` 逐条移植 `benchmarks/run.py` 的 `fixture()`（【】目标标记、转义、repeated / idiom / dialogue / ambiguous 模板选择、`整句：` / `无语境，选中内容：` 数据格式）；提示词从 `prompts/*.txt` 运行时加载（默认 `<exe>\..\..\prompts`）。
- `src/query/request.*`：`buildChatRequest()` 与基准脚本同一组参数（`enable_thinking=false`、`cache_prompt=true`、`seed=42`、`presence_penalty` 仅 0.7 时 1.5、`max_tokens` 96/128/384）。
- `src/inference/http.*`（WinHTTP GET 与 SSE 流式 POST，可中断）、`src/inference/runtime.*`（自管 `llama-server.exe` 子进程：Job 对象随进程退出清理、随机端口与 64 位十六进制 Bearer、`--log-disable --offline --no-webui --no-slots --no-mmproj --no-context-shift --cache-ram 0 --reasoning off -c 2048 --parallel 1 --flash-attn on`、NUL 标准句柄、/health + 鉴权检查）、`src/inference/chat.*`（SSE → 增量文本、finish_reason、usage、reasoning 统计）。
- `src/app/`：`main.cpp`（托盘图标 + 菜单：服务状态 / 手动查询 / 暂停取词 / 卸载模型 / 退出；全局快捷键 `ctrl+alt+q`，占用时托盘气泡提示）、`controller.*`（单 worker：取词 → 提示词 → 流式；generation 编号丢弃旧请求；新请求或停止时 abort 旧流；启动时后台预热模型）、`popup.*`（自绘浮窗：标题 + 语境标签、单词/短语/句子切换、“分析整句”把选区扩成整句、原句预览展开、流式正文滚动、状态行与耗时、复制/停止/重试/原句/手动/固定/关闭；未激活显示，点击正文才激活；Esc 关闭；失焦自动收起并取消；未固定时前台切到别的窗口也收起；切换深色/浅色主题、DPI 缩放）、手动查询表单（所选文字 + 原句两个 EDIT，支持在原句里划选目标词定位重复词；取词失败时自动打开并带原因）、`config.*`（`%APPDATA%\ReadingAssistant\config.json`：hotkey、temperature、engine、vendor、model、prompts）、`log.*`（`%LOCALAPPDATA%\ReadingAssistant\app.log` 只写时间、耗时、issue 码、模板名、token 数，不写原文/译文/窗口标题/路径）。
- `src/cli/main.cpp`：`ReaderAsk.exe --text "…[word]…" [--mode word|phrase|sentence] [--temp] [--payload-only]`，与 App 共用同一套提示词、请求、自管服务与流解析，便于脚本验收。

### 真实 Edge 网页端到端（2026-12-16 13:44–13:46）

`build\edge-ui` 独立配置的 Edge 打开 `tests/fixtures/reading.html`，用 DevTools 协议在页面内建立真实 DOM 选区（等价于页面数字键），UIA 把文档设为焦点后用测试钩子走与 `WM_HOTKEY` 相同的路径（本机 `SendInput`/`keybd_event` 合成的键鼠事件不进入前台窗口，无法用脚本按键；见 decisions.md）。观察到的结果（截图为本地 `build\e2e-*.png`，不入库）：

| 样本 | 浮窗结果 | 日志（capture / query） |
|---|---|---|
| 第一个 duck（`[12,16)`） | 「动词，低头，为了躲避飞过的鸭子。」仅原句 | issue=0 16 ms；tpl=repeated 576 ms，首片段 459 ms，11 tok |
| 第二个 duck（`[22,26)`） | 「名词，鸭子，指代飞行中的鸟类」仅原句 | issue=0 12 ms；tpl=repeated 392 ms，首片段 284 ms，10 tok |
| granted（`[24,31)`） | 「他把她沉默当作理所当然。 / He took her silence for granted.」tpl=idiom | issue=0 12 ms；563 ms，首片段 400 ms，15 tok |
| 切到「句子」 | 整句标题 + 中文译文 + Core / Modifiers，0.91 s | tpl=sentence 907 ms，首片段 413 ms，45 tok |
| 查看原句 | 展开 `【…】` 高亮原句预览（仅当选区小于原句时出现开关） | — |
| 空选区 | 鼠标旁短暂提示「请先选中文字」，不调用模型 | issue=1 15 ms |
| 未聚焦文档时触发 | 打开「手动查询」表单并显示「无法读取选区，请手动粘贴。暂不支持图片和扫描件。」 | issue=2 47 ms |

- 进程占用：助手本身工作集约 16 MB；`llama-server` 约占 3.5 GB 工作集、显存常驻约 4.3–4.6 GB；退出助手后无残留 `llama-server`。
- 该环境里每次查询的首片段 190–460 ms（比基准脚本的 110–180 ms 慢），推测与查询间隔后 GPU 降频/提示缓存冷启动有关，未单独定位；单词总耗时 0.35–0.58 s，整句约 0.9–1.3 s。

### 尚未验证 / 未做

- 真实键盘热键（`Ctrl+Alt+Q`）需要用户在实体键盘上确认一次：本机 `SendInput` 无效，脚本只能走测试钩子。
- 托盘菜单、手动表单打字提交、复制按钮、取消按钮、固定/失焦收起、切到别的窗口自动收起：代码已实现，未做真实交互回归（仅靠同一套命令与消息路径单测/截图间接覆盖）。
- 其余 Phase 2 项中，设置界面与快捷键修改入口已实现（见下文设置窗口一节）；生命周期与恢复见下文生命周期一节。
- 测试集仍 15 条，未扩到 130 条；Q6_K 等量化未测。


## 2026-12-16 · Phase 5 深读与学习（Nuance / Concept、历史、生词本、离线词典）

- **模式与模板**：`Mode` 新增 `Nuance`（文学细读，256 tokens）和 `Concept`（学术概念，384 tokens）；新增 `prompts/nuance.txt`、`prompts/concept.txt`，提示词加载改为 10 个模板。`buildPayload` 对这两个模式保持自身模板与无语境提示（不再回落为 ambiguous）；`Popup` 模式栏增加两个可点击标签，`ReaderAsk --mode nuance|concept` 可直接运行；`locate` 对这两种深读模式也按指代/连接词规则尝试带入前一句，默认不带后文以避免剧透。
- **离线词典**：新增 `src/dictionary/lexicon.*`，从 `%APPDATA%\ReadingAssistant\dictionary.json`（或环境变量 `READING_ASSISTANT_DICTIONARY`）读取用户提供、带 `name/version/license/source` 元数据的 JSON 词典；保留实际选中词形并返回原形、词形变化、多个 IPA/词性/义项及常见搭配。缺少词典或文件无效时浮窗省略 IPA/基础释义并继续查询。格式与许可要求见 [离线词典格式](dictionary-format.md)。仓库不内置真实词典，仅含构造测试样本 `tests/fixtures/dictionary-sample.json`。
- **历史与生词本**：新增 `src/storage/learning.*`，用 Windows 自带的 `winsqlite3.dll` 按需打开本机 SQLite 数据库 `%APPDATA%\ReadingAssistant\learning.db`（不随仓库打包第三方运行时）。默认关闭查询历史与结果缓存；生词本仅在用户点“收藏”时写入，同一词的不同义项可并存，可关闭保存原句；缓存键覆盖选中内容、实际上下文、起止位置、语境级别、查询模式、模型、量化、提示词版本、解释语言与词典版本，只接受完整成功回答。支持备注编辑、删除、清空、按生词本/历史分别清空与导出 UTF-8 CSV。
- **界面入口**：浮窗新增“收藏”“生词本”按钮；`src/app/learning_ui.*` 原生窗口提供生词本/历史切换、搜索、详情、备注、删除/清空、CSV 导出、历史/保存原句/缓存开关及开启历史前的保存内容说明。开启历史后，完整成功的查询在 `Done` 时记录；停止/截断/出错的回答不写入。
- **验证**：新增 `tests/learning_tests.cpp`（模式/模板/载荷、词典加载与多读音多义项/缺词典降级、缓存键字段、SQLite 持久化与清理、生词本/历史独立、CSV 导出、取消/截断不入缓存）；`.\scripts\build.ps1` 全部 CTest 通过（含新增 learning 与 project 的 Phase 5 静态检查）。
- **未验证 / 限制**：真实模型对 Nuance/Concept 的语义质量与基准复测未做（基准集仍为 15 条基础模式）；真实阅读软件中点击新按钮的界面交互仅靠单测/静态检查，未做人工端到端；真实授权词典尚未导入，当前只用构造样本验证；结果缓存的 SQLite 存取与键已实现并测试，但查询路径（controller）尚未接入自动命中；PostgreSQL/其他存储未涉及。历史与生词按“缓存与历史”一节采用本机 SQLite，使用系统 `winsqlite3.dll`，Windows 版本低于 10 1709 不在支持范围。

## 2026-12-16 · 结果缓存接入查询路径（线程 #19）

- **查询链路**：`Controller` 现在持有 `LearningStore` 并在 `runQuery` 中按第 5.2 节字段组装缓存键（选中内容、实际上下文、选区起止、语境级别、查询模式、模型文件与量化标记、提示词内容哈希、解释语言、词典标识/版本、采样温度），命中时直接回显完整答案并标注「缓存命中」，不加载模型；仅在 `ChatOutcome::Status::Ok` 且请求仍未被取消时调用 `cachePut`，截断/取消/出错不入缓存。缓存关闭时 `cacheLookup`/`cachePut` 立即返回，不命中也不写入。
- **字段来源**：`query/prompt.*` 新增 `promptVersion()` 对 10 个已加载模板做稳定哈希；模型文件名解析量化标记；`Popup` 把离线词典元数据版本交给 `Controller`，并复用控制器持有的同一个 `LearningStore`（不再各自打开数据库，生词本/历史/缓存设置即时共享）。
- **测试**：`tests/learning_tests.cpp` 增补提示词版本变化与生成参数字段的键测试；`tests/controller_tests.cpp` 新增假服务 SSE 完整回答场景，端到端验证默认关闭、成功写入、卸载后自动命中且不重启模型、同句两个 `duck` 不同位置不串用、词典版本/温度/模型文件变化失效、截断不缓存、关闭开关立即生效；`tests/test_phase5.py` 增补接线静态检查。`scripts\build.ps1` 8/8 CTest 通过。
- **未验证 / 限制**：真实界面点击「启用结果缓存」后的命中显示与真实 `llama-server` 缓存命中耗时（目标 ≤50 ms）仅由控制器+假服务与 SQLite 路径验证，尚未在真实模型/真实阅读软件中做端到端复核；缓存命中仍会按历史开关记录一条历史（与普通完整成功查询一致）。

## 下一步

- 请用户实际试用一次的路径：运行 `build\Release\ReadingAssistant.exe`（或重新 `.\scripts\build.ps1`），在 Edge/Chrome 里划词后按 `Ctrl+Alt+Q`；配置在 `%APPDATA%\ReadingAssistant\config.json`，日志在 `%LOCALAPPDATA%\ReadingAssistant\app.log`。
- 根据反馈修交互问题；补托盘/手动/取消/固定的真实交互验证；再扩兼容性矩阵与 130 条测试集。

## 2026-12-16 · Phase 2 动态语境：按需取前后邻句（已实现，待实测）

- `core/selection.cpp` 的 `locate()` 在定位当前句后按规则带入相邻句：句首为指代/连接词（he/she/it/this/that/but/however/in contrast 等）或长句含指代与逻辑连接词 → 前一句；句尾为冒号/破折号/省略号 → 后一句；被截断的邻句不用。上下文总 UTF-8 仍 ≤1280，先保留当前句，再依次尝试前一句、后一句，超出即舍弃。
- `Snapshot` 新增 `sentence` 区间与 `Level::Full`（标签「完整语境」）；载荷在 `原句：` 后追加 `前一句：` / `后一句：`，不增加推理调用，提示词模板未改。
- 浮窗：Full 时展示「上下文」按钮预览展开后的语境，「分析整句」保留邻句，手动查询预填当前句。
- 验证：`.\scripts\build.ps1` 3/3（selection / app / project）；`ReaderAsk --payload-only` 核对 `A bird rose. She saw him [duck] as a duck flew past.`（repeated + 前一句）与 `The door was locked. She turned the [handle] slowly.`（word + 前一句）。
- 未验证：真实 Edge 取词下的展开、多句语境下的模型答案质量（基准案例均为单句，未复测）。详见 [实施决策](decisions.md)「动态语境」。这一步由 Alma 在对话中直接完成，未走看板卡片。


## 2026-12-16 · Phase 2 PDF、Rodel Reader EPUB 与 Chrome 回归

- **代码**：`src/capture/automation.cpp` 增加 WinUI WebView2 子进程窗口适配。仅当普通桌面焦点链拿不到 TextPattern 时，查找与来源窗口同一进程树、父进程为来源进程的 `Chrome_WidgetWin_1` 浏览器窗口，读取其中真正有键盘焦点的文档；前后仍核实前台来源、焦点未变、同一选区和剪贴板序号未变。对 WebView2 合并范围返回尾部略短于分段拼接的情况，只接受仍完整覆盖选区的原文前缀，否则退回仅选区。未新增剪贴板访问。
- **Rodel Reader EPUB**：`output/pdf/ReaderLab.epub` 双击 `granted`，探针 `issue=0/verified=true/rect=true/clipboard_unchanged=true` 62.55 ms；测试钩子端到端浮窗「granted／完整语境／他把她对他的沉默视为理所当然。 / He took her silence for granted.」0.83 s，日志 capture issue=0 60 ms、query tpl=idiom ok 835 ms。
- **可选文本 PDF**：Chrome 内置 PDF 打开自制 `output/pdf/ReaderLab.pdf`，正文 `for`（`He took her silence for granted.`）与右栏 `signal`（`No one saw the signal.`）均 `issue=0/verified=true`、原句正确、34 ms；测试钩子分别得到「把她的沉默当作理所当然。」0.46 s 与「信号：指传递信息或引起注意的标记或手势。」0.50 s。Edge 内置 PDF 的错位拦截与手动入口保留。跨行整句、跨栏整段在 Chrome PDF 未单独复测。
- **Chrome 网页回归**：独立配置 `build/chrome-ui`，8 类样本探针全部符合预期（两个 duck 选区各自准确、granted、for granted、跨行整句、空选区提示、独立输入框仅选区、密码框拦截），焦点和剪贴板序号不变；端到端第二个 duck 浮窗 0.57 s，日志 capture 13 ms、tpl=repeated 574 ms。
- **测试**：`tests/test_capture.py` 增加嵌入式 WebView2 子进程约束的静态回归；`.\scriptsuild.ps1` 3/3 通过。
- **未验证**：其他 PDF 阅读器（Drawboard/PDFgear 未用构造文档复核）、非 WebView2 的 WinUI 阅读器、Firefox PDF、Chrome PDF 跨行与跨栏整段、多显示器下的 Rodel 浮窗位置。详见 [兼容性矩阵](compatibility.md) 与 [实施决策](decisions.md)。

## 2026-12-16 · 设置窗口、浮窗复制反馈与兼容性矩阵总览

- **设置窗口**：新增 `src/app/settings.h/.cpp`（Win32 原生窗口），从托盘菜单「设置…」打开。可修改全局快捷键（`ctrl+alt+q`、`ctrl+shift+f5`、`win+space` 等，至少一个修饰键）和采样温度（0–2）。校验逻辑为纯函数 `validateSettings()`；保存时先尝试重新注册新热键，被占用则在窗口内显示原因、不覆盖旧配置并恢复旧热键，暂停取词状态下只保存不注册。温度通过 `Controller::setTemperature()` 在下一查询生效，不重启 worker、不重载模型。
- **配置读写**：`config.cpp` 拆出可单测的 `parseConfigJson()` / `serializeConfig()` / `saveConfig()` / `formatHotkey()`；`parseHotkey()` 忽略空白。文件损坏、字段为空或温度越界时回退默认值并重写规范化配置；`loadConfig()` 行为保持不变。启动时的快捷键冲突/格式无效气泡提示改为指引用户到托盘「设置…」。
- **浮窗更新**：点击「复制」后在状态行显示 1.5 s 的「已复制解释」/「复制失败」提示，不切换或隐藏当前结果；新查询、停止、重试、切换模式或关闭时清除提示。
- **测试**：新增 `tests/settings_tests.cpp`（65 项：热键解析/格式化、设置校验、配置解析/序列化、临时 `APPDATA` 下保存与加载、损坏文件回退）；`app_tests` 扩到 54 项。`scripts/build.ps1` 4/4（selection / app / settings / project），其中 `project` 新增设置入口、浮窗复制提示与兼容性矩阵总览的静态回归。
- **兼容性矩阵**：`docs/compatibility.md` 增加「支持矩阵总览」表，按应用/文档类型汇总已验证、部分验证与未测试项（Edge/Chrome 网页、Edge/Chrome 内置 PDF、Rodel Reader EPUB；Firefox、Word、Drawboard/PDFgear、多显示器、真实键盘热键标为未测试或未验证）。
- **未验证 / 限制**：设置窗口与托盘菜单的真实鼠标键盘交互、改键后真实按下新热键、温度修改后的模型输出对比尚未做真实界面复核（仅单元/静态测试与编译通过）；睡眠恢复见下一节；实时快捷键录入仍为文本输入框而非按键捕获控件。

## 2026-12-16 · Phase 2 生命周期、卸载、睡眠与故障恢复

- **运行时清理与可取消加载**：`LlamaRuntime::ensureReady()` 增加加载取消标记，停止或卸载时通过短时间片的本机健康探测及时打断等待并回收子进程；Job 对象分配或绑定失败时，`stop()` 退回 `TerminateProcess`，避免留下自管 `llama-server`。进程提前退出时改为读取真实 `GetExitCodeProcess`，停止后清空端口、令牌和加载耗时。
- **有限故障恢复**：运行时状态改为原子值，新增 `isProcessAlive()`（每次查询前的轻量进程存活检查）和 `isHealthy()`（恢复时检查 `/health`）。查询前发现进程已退出、或流式调用报错后确认服务不健康时，控制器只把服务标为停止，不循环重启；下一次明确查询或重试最多启动一次。流中断仍显示错误，不把半截结果标为成功。
- **卸载与睡眠恢复**：托盘「卸载模型」立即取消当前请求、废止旧 generation、停止自管服务并显示已停止；主动卸载状态跨睡眠保持，恢复时不会自动重新加载。`Controller::requestUnload()` 不再让浮窗停在加载/查询中；模型加载期间按「停止」可中断加载。`WM_POWERBROADCAST` 处理自动/挂起恢复事件（1.5 秒去重）：隐藏浮窗、丢弃过期请求、重新检查模型，必要时仅重启一次；未主动暂停时重新注册全局快捷键，失败给出托盘提示，主动暂停状态保持暂停。
- **热键设置回归**：设置保存补上“启动时热键冲突、当前未注册但未暂停”时仍尝试注册新热键；注册失败或配置写入失败均恢复旧热键，暂停取词时仍只保存待用值。
- **自动化验证**：新增 `tests/fake_llama_server.cpp`（仅测试用本机假服务）、`tests/runtime_tests.cpp`（启动/健康/停止、取消加载、进程死亡检测与重启、提前退出错误码、缺失引擎）和 `tests/controller_tests.cpp`（卸载不随恢复重载、明确查询再加载、恢复重启、空闲失联后查询重启、加载中取消），并在仓库测试中检查电源恢复与热键重注册接线。`.\scripts\build.ps1` 6/6 通过（selection / app / settings / runtime / controller / project）。
- **未验证 / 限制**：以上恢复用假服务与直接调用控制器验证，未在实体键盘上触发真实休眠/S3/S4 后检查窗口消息、热键重注册和 GPU 显存回落；也未进行真实 `llama-server` 的重复卸载/加载压测。当前仍是默认常驻形态，下一次明确查询会在需要时加载；节能/手动生命周期模式与可配置空闲卸载属于 Phase 3。

## 2026-12-16 · Round 1 交付复核（Foxtrot）

- **构建与测试**：在 `main` 工作区重新运行 `.\scripts\build.ps1`（Release，MSVC 19.44 / Windows SDK 10.0.26100），配置、编译通过，CTest 7/7 通过（selection / app / settings / runtime / controller / project / learning），总计约 5.2 秒。`git status` 干净，无构建产物或私有数据入库。
- **已核对交付**：e11bf15 编辑设置窗口/配置单测/浮窗复制提示/兼容性矩阵总览；53cea4a 卸载与恢复、可取消加载、假服务/控制器测试；e248860 Nuance/Concept 模板与模式、离线词典加载与降级、SQLite 生词本/历史/缓存存储与 UI 入口。代码审查未发现会导致崩溃、越权写盘或取消请求被当作成功的主要缺陷；配置/热键回滚、默认关闭历史与缓存、缓存只收完整成功结果、卸载后恢复不自动重载均有测试覆盖。
- **复核发现的验收缺口（按优先级）**：
  1. **结果缓存未接入查询链路**：`LearningStore::cacheLookup/cachePut` 与缓存键已有单测，但 `Controller`/`Popup` 从未调用；界面「启用结果缓存」勾选后实际不命中也不写入，未满足第 5.2 节“支持自动命中”。需要把 `LearningStore` 交给查询控制器并汇总模型/量化/提示词版本/词典版本字段，再补端到端测试。
  2. **Phase 3 三种生命周期模式缺失**：只有默认常驻 + 手动卸载；节能模式的“可配置空闲时长自动卸载”、手动模式的“仅读者决定加载”（现有行为是下一次查询自动加载）均未实现，托盘也无生命周期模式入口与显存/资源占用显示。
  3. **Phase 4 质量与性能未完成**：测试集仍为 15 条（目标至少 130 条，六类各自达标），Nuance/Concept 无真实模型语义复核，未做量化复测与长时稳定性/快速切换压测。
  4. **Phase 6 发布未开始**：没有便携包或安装包、离线使用验证文档、第三方/模型许可清单与发布版使用说明。
  5. **真实交互仍待人工验证**：实体键盘热键、设置窗口鼠标操作、睡眠恢复、生词本/历史窗口点击与导出、真实授权词典导入、真实 `llama-server` 重复卸载/加载均只有单测/静态检查或假服务证据。
  6. **次要数据项**：生词本条目暂未保存选区范围与可选阅读来源（第 5.3 节），需在 UI/存储中补字段；README 测试列表与当前 CTest 项已同步补上 `learning`。
- **结论**：Round 1 交付可编译、测试全绿，可作为继续开发基线；上述缺口不影响已有常驻查词链路试用，但缓存自动命中、三种生命周期模式和 Phase 4/6 验收项仍需在后续线程补齐。



## 2026-12-16 · Phase 3 独立运行与三种生命周期模式

- **运行模式**：`config.json` 新增 `lifecycle`（`resident` 常驻 / `eco` 节能 / `manual` 手动）和 `idle_unload_minutes`（1–1440，默认 10）。常驻启动预热并留在显存，可一键卸载，下一次明确查询仍按需加载；节能启动预热，达到可配置无查询时长且无活动请求时自动卸载并记录 `runtime idle unloaded`，下次查询显示「加载模型」提示而不静默重启；手动模式下启动、查询和睡眠恢复都不自动加载，只能由托盘「加载模型」或浮窗按钮显式加载，加载成功后自动续跑待处理查询。
- **托盘、设置与资源监控**：托盘菜单新增「加载模型」、运行模式子菜单（常驻/节能/手动）和资源行，显示助手工作集、自管推理服务工作集/专用内存、主显卡本机显存占用/预算（`src/app/resources.cpp`，DXGI + `GetProcessMemoryInfo`，只在打开菜单时查询）。设置窗口新增运行模式下拉框和空闲分钟输入，保存时校验并写入配置；托盘切换模式也会持久化。
- **独立运行组件发现**：`rt::defaultConfig()` 优先发现 `<exe>\runtime\llama-server.exe`（运行库在同目录或 `runtime\vendor\`），支持 `READING_ASSISTANT_ENGINE/VENDOR/MODEL` 覆盖，再回退到开发机 LM Studio 后端与模型路径；支持 `<exe>\models\Qwen3.5-4B-Q5_K_M.gguf`。自管服务仍只绑定 `127.0.0.1` 随机端口、随机 Bearer、Job 清理，不触碰外部服务。
- **自动化验证**：`.\scriptsuild.ps1` 7/7 通过（selection / app / settings / runtime / controller / project / learning）。`settings_tests` 新增模式/空闲时长校验、配置读写与资源快照检查；`controller_tests` 新增手动不自动加载/显式加载续跑、节能空闲卸载与提示加载、常驻不空闲卸载、手动恢复不重载；`runtime_tests` 新增进程号与环境覆盖发现；`project` 新增生命周期与资源监控接线静态检查。
- **未验证 / 限制**：以上生命周期用本机假服务和控制器直接调用验证；尚未在退出 LM Studio、断开外网、把运行时与模型放入独立目录的真实 `llama-server` 环境中做启动/查词/取消/卸载/恢复/退出实测，也未用鼠标操作真实托盘菜单、设置窗口、浮窗「加载模型」按钮或做真实休眠恢复。资源行中的显存为 DXGI 报告的全机本地显存占用/预算，不是单进程精确显存。

## 2026-12-16 · 鼠标悬停取词（按键触发）

- **行为**：主程序 `capture()` 在选区为空或元素不支持 TextPattern 时，按键触发回退到 `RangeFromPoint` 读取指针下英文单词（支持内部撇号/连字符），并把完整前一句、后一句纳入同一 `Snapshot` 语境（仍受 1280 字节 UTF-8 预算限制，先当前句再前句后句）；有可用选区时行为不变。核对前台窗口、焦点元素与指针位置，密码/敏感元数据、PDF 拦截规则沿用原路径，不读剪贴板、不监听鼠标、不新增常驻线程。详见 [悬停取词](hover-lookup.md)。
- **验证**：`tests/hover_tests.cpp` 42 项检查已接入 CTest（`hover`）；`.\scripts\build.ps1` 8/8 通过。
- **未验证**：真实 Edge/Chrome/Rodel 页面不划选仅悬停后按热键的端到端；多显示器/混合 DPI 指针坐标。

## 2026-12-16 · Phase 4 扩展质量集与压力测试

- **测试集与报告**：`benchmarks/cases_phase4.json` 扩到 140 条构造样本（普通词汇 24 / 熟词生义 30 / 固定搭配 22 / 长难句 22 / 文学语气 22 / 学术概念 20，dev 95 / holdout 45），覆盖 Word/Phrase/Sentence/Nuance/Concept；人工按 `must/allow/reject` 逐条复核记录在 `benchmarks/phase4-review.json`，汇总脚本 `benchmarks/quality_summary.py`，报告 [质量报告](quality-report.md)。
- **结果**：4B Q5_K_M temp 0.2 通过 137/140（六类均达标），temp 0.4 137/140（`saw her through` 误解），temp 0.7 135/140；9B Q4_K_M temp 0.2 140/140 但显存多约 1.8 GiB、速度约 62–66 tok/s。默认保持 4B Q5_K_M + temp 0.2。服务端 P50/P95（4B temp 0.2）：total 353/1000 ms、first_body 102/151 ms。
- **压力测试**：`benchmarks/stress.py` 150 次连续查询全部成功、8 次取消在首个正文后 0.09–0.19 ms 断开且不计完成、20 秒空闲 CPU 仅增 0.046 s、3 轮重载无残留进程。`tests/test_phase4.py` 检查样本数量/字段/类别达标、提示词版本与报告关键结论。
- **未验证**：4B Q6_K/Q4_K_M 量化（本机无文件）；真实界面端到端耗时；缓存命中耗时。

## 2026-12-16 · Phase 6 便携打包与文档

- **打包脚本**：`scripts/package.ps1` 生成 `dist/ReadingAssistant-<版本>-win-x64`，包含三个 exe、10 个提示词模板、文档、构造样本、`configure.ps1`、`verify.ps1`、`manifest.json`、`SHA256SUMS.txt`；可选复制本机 llama.cpp CUDA12 运行时/模型或 `-Zip`，`-VerifyDir` 逐文件校验 SHA-256 与大小。不联网下载，`dist/` 不入库。
- **文档**：新增 [使用手册](user-manual.md)、[发布说明](release.md)、[离线验收](offline-acceptance.md)、[第三方许可说明](../THIRD-PARTY-NOTICES.md)。
- **验证**：已用 `-VerifyDir` 复核现有 `dist/ReadingAssistant-0.1.0-win-x64`（47 个文件校验通过）；`scripts/package.ps1` 的实际打包/包内 `ReaderAsk` 查询记录见发布说明。
- **未验证**：物理断网后按离线验收表第 1–9 项完成完整人工界面验收。

## 2026-12-16 · Round 2 交付复核（Foxtrot）

- **构建与测试**：`main` 工作区重新运行 `.\scripts\build.ps1`（Release，MSVC 19.44 / Windows SDK 10.0.26100），CTest 8/8 通过（selection / app / hover / settings / runtime / controller / project / learning）；`python -m unittest discover -s tests -v` 27 项通过；`python benchmarks\quality_summary.py` 复算结果与质量报告一致。
- **复核修复**：
  1. `tests/hover_tests.cpp` 原先未加入 `CMakeLists.txt`/CTest，已注册为 `hover` 测试（42 checks），README 与验证文档同步。
  2. `benchmarks/quality_summary.py` 在 Windows 非 UTF-8 控制台（cp1252）打印中文类别名时抛 `UnicodeEncodeError`，已改用 UTF-8 输出并在 `test_phase4.py` 增加回归断言。
  3. 更新发布说明/使用手册/悬停文档中过期的 Phase 4 质量结论与测试清单，补充 Round 2 进度记录。
- **代码审查**：核对悬停取词的来源/焦点/指针校验与敏感区拦截，未发现越权读取、读取剪贴板或自动推理路径；生命周期 modes、资源监控、独立运行时发现与假服务控制器测试一致；打包脚本仅复制本机文件、不联网、`dist/`/`output/` 仍被忽略。
- **仍存在的验收缺口**：
  1. 结果缓存仍未接入 `Controller` 查询链路（界面勾选不命中/不写入）。
  2. 真实实体键盘热键、悬停取词、设置窗口/托盘/生词本鼠标操作、睡眠恢复、真实授权词典导入与重复卸载/加载仅有单测/静态检查/假服务证据。
  3. 物理断网后的完整离线人工验收（离线验收表 1–9）与真实界面端到端耗时未完成；4B Q6_K/Q4_K_M 量化未测。
- **结论**：Round 2 交付可编译、8 项 CTest 与 27 项 Python 测试全绿，Phase 3/4/6 与悬停取词的主要实现和文档已就位，剩余缺口已明确记录，可继续交付试用。

## 2026-12-16 · 主界面（概览 / 生词本 / 历史 / 设置）

- **入口**：托盘图标左键单击或双击、托盘菜单首项「打开主界面」（默认项）都会打开主窗口；托盘「设置…」与浮窗「生词本」按钮直达对应分区。托盘提示改为「本地阅读助手 · 点击打开主界面」。
- **界面**：新增 `src/app/home_window.*`（Win32 自绘 GDI、双缓冲、DPI 感知、深浅色跟随系统、圆角无边框 + 自绘最小化/关闭、标题栏拖动、边缘缩放、最大化）。左侧导航与底部快捷键/服务状态；四个分区：
  - 概览：推理服务状态卡（手动查询、加载/卸载模型）、生词本/历史/离线词典三块统计（可点击跳转）、三步用法、最近收藏。
  - 生词本：搜索框与自绘占位符（真实 EDIT 子控件，支持输入法与剪贴板）、列表与详情（音标、词典释义、语境释义、原句、备注）、保存备注/删除/清空/导出 CSV、滚轮与可拖动滚动条。
  - 历史：记录查询历史/保存原句/结果缓存三个开关（开启历史仍先弹出「历史记录说明」确认）、列表与详情、导出 CSV/清空。
  - 设置：全局快捷键、采样温度（0.2/0.4/0.7 快捷值）、运行模式三选一（常驻/节能/手动）与空闲卸载分钟、离线词典状态与「打开配置文件夹」、保存与错误提示；校验复用 `validateSettings`。
- **纯逻辑层**：新增 `src/app/home_model.*`（`hotkeyDisplay`、`modeLabel`、`shortDate`、`firstLine`、`describeService`、`filterVocabulary`、`dictionaryStatus`、`lifecycleHint`、`vocabMeta`），不建窗口即可单测；新增 `home_tests`（CTest 第 9 项）。
- **替换**：旧 `SettingsWindow`（`settings.cpp` 只保留 `validateSettings`/`SettingsValues`）与 `learning_ui.*` 由主窗口取代；`Popup` 改为经 `setLibraryOpener`/`setDataChanged` 回调打开生词本并刷新数据。
- **验证**：`.\scripts\build.ps1` 9/9 CTest 通过（新增 home），`python -m unittest discover -s tests` 28 条通过。测试钩子 `READING_ASSISTANT_TEST_HOOK=1` 下以 `RegisterWindowMessage("ReadingAssistant.Home")`（wParam 为分区号）配合 `build\home_profile_test.ps1` 与独立 APPDATA 样例库截图核对：四个分区、点击选行、搜索筛选（1/6 条）、无效输入的错误提示与样例数据下的长文本换行（本地 `build\hub-*.png`，不入库）。
- **未验证 / 限制**：真实鼠标键盘下的拖动、边缘缩放、滚动条拖拽与托盘单击焦点切换（自动化用 PostMessage 点击 + 截图核对）；浅色主题与高 DPI 缩放下的截图核对；主窗口内「加载模型/卸载模型」按钮未在真实 `llama-server` 上点击验证（走与托盘相同的 `Controller::requestLoad/requestUnload`）。

## 2026-12-16 · 修复悬停查词回复复述邻句与格式混乱

- **复现**：Edge 页面悬停 `posthumous`（完整语境带入「后一句」与 `Foreword` 标题前缀）时，4B 在旧英文 `word.txt` 下原样复述「后一句：It is not a history…」，耗时约 1.18 s；`history` 记录与缓存均可见同答案。另发现单字前出现 `to/by/of` 等介词就被改派 `idiom` 模板，导致 `pour`、`axe` 等普通动词返回整句翻译夹带英文原句。
- **修复**：重写 `prompts/common.txt`（只处理「原句/整句」，禁止复述邻句、输出标签或保留【】）、`prompts/word.txt`（中文单行“中文释义，指……”，强调按语境取熟词生义与固定搭配）与 `prompts/sentence.txt`（固定三行：完整译文 / 主干 / 修饰）；移除 `src/query/prompt.cpp` 与 `benchmarks/run.py` 中 Word 模式按前置介词改派 `idiom` 的规则；`escapePayload` 忽略 UIA 的 U+FFFC 占位符。
- **实测**：`ReaderAsk` 与 `benchmarks/run.py --managed 4b` 复测同句与 140 条质量集：同一载荷由复述邻句变为“死后产生的，指马克思思想在作者去世后继续产生的影响。”；140/140 `ok`，人工复核 138/140（`s03`、`l02` 仍失败），提示词版本 `2b7e50516bcc`，记录更新在 `benchmarks/phase4-review.json` 与 `docs/quality-report.md`。
- **测试**：`tests/app_tests.cpp` 更新 `granted`/`validity` 改回 `word` 模板、新增 `pour` 与 U+FFFC 转义断言；`scripts/build.ps1` 9/9 CTest 通过，`python -m unittest discover -s tests` 28 条通过。
- **未验证**：真实 Edge/Chrome 页面再次悬停点击热键复测（本轮以相同载荷直连本机 llama-server 复现与验证）；9B 与其他温度未用新提示词重跑。

## 2026-12-16 · 查词浮窗界面改造（Round 2 设计评审）

- **布局**（`src/app/popup.cpp|h`，仍为 Win32 GDI 自绘、宽 420 px、不抢焦点）：标题行（所选文字单行省略 + 语境标签 + 「×」关闭）→ 模式行（单词 短语 句子 │ 细读 概念，两组之间 1px 竖分隔线）→ 固定高度正文区（`sc(124)`，长文滚动）→ 正文下方右侧最弱灰小字（耗时 / 缓存命中）→ 1px 分隔线 → 固定单行底部工具栏。窗口高度在所有模式与状态下都是 `sc(304)`，正文区高度固定，所以流式生成、展开原句、出错、收藏都不会让工具栏移动。
- **底部工具栏**：左侧「固定」（激活显示「已固定」并高亮）+「⋯」，右侧「复制」+ 唯一主按钮；四个槽位坐标恒定（逻辑 x=14/86/264/322，高 32 px，任意模式与状态一致）。主按钮在「收藏 / 已收藏 ✓ / 停止 / 重试 / 加载模型」之间切换，均为同一槽位（`CmdSave|CmdStop|CmdRetry|CmdLoad`），槽宽按最长标签固定，文案变化不引起整行抖动或换行。生成中「复制」置灰；「已收藏 ✓」为同一按钮的完成态（悬停底色 + 强调色描边/文字 + 手绘对勾）。
- **「⋯」菜单**：浮窗内自绘小面板（不新建窗口、不改变浮窗尺寸），含「查看原句」（切换正文区顶部的原句预览并调整滚动内容，目标词用【】标出）、「手动查询」（`CmdManual`）、「打开生词本」（`CmdLearning`/`openLibrary_`）；点外部、Esc、执行后收起。原来的「上下文/收起」「手动」「生词本」「关闭」四个文字按钮位置取消，关闭改为标题行「×」。
- **模式说明**：鼠标在「细读」「概念」上停留约 300 ms 后，在模式行下方浮出单行提示（分析语气、反讽和言外之意 / 解释术语在本文中的含义）；离开即收起。
- **交互**：所有按钮命中区 ≥ 32 px，有 hover 与按下两种底色（`hoverCmd_` / `pressedCmd_`，按下态在 `WM_LBUTTONUP` 清除）；「固定」激活高亮；浮窗获得焦点后 Esc 关闭（菜单展开时先收菜单）、Ctrl+C 复制正文（`WM_KEYDOWN`/`WM_CHAR`），未主动 `SetFocus`；原有流式正文、滚动、模式切换同快照重查、收藏写生词本、复制、固定、上下文展开、手动查询表单（两个原生 EDIT 未改配色）、取词失败自动开手动表单、鼠标旁 toast、失焦自动收起、浅/深色主题、DPI 缩放（`sc()`）均保留。
- **顺带修复**：正文绘制矩形的左边未加内边距，导致每行首字符被裁掉（`BuildText` 块坐标是相对正文区的，绘制时补 `body.left`）；模型输出的单 `\n` 在 `DrawText` 下会被吞掉换行后的首字符，绘制/测量前统一转成 `\r\n`。
- **测试**：新增 `tests/popup_tests.cpp`（CTest 第 10 项 `popup`，253 项检查），用不建窗口的布局探针（`Popup::testInject/testOpenMenu/testLayout`，仅在 `READING_ASSISTANT_TEST_HOOK` 下生效）核对：模式标签为「细读」「概念」且旧长标签已删除；底部四个槽位在 9 种状态（单词/句子/生成中/出错/已收藏/未加载/截断/原句展开+缓存命中/已固定+短语）下坐标与窗口高度完全一致、且每个按钮命中区 ≥ 32 px 单行；主按钮文案随状态切换且槽位不变；「已收藏 ✓」「已固定」；生成中「复制」置灰；「⋯」菜单三项、32 px 高、不遮挡底部栏、「查看原句」在整句选区下置灰。`tests/test_phase5.py` 断言改为新标签并检查「已收藏 ✓」「查看原句」「手动查询」「打开生词本」等。`.\\scripts\\build.ps1` CTest 10/10 通过（selection / app / hover / settings / runtime / controller / learning / home / popup / project），`python -m unittest discover -s tests` 28 条通过。
- **截图**：新增 `scripts/popup_shots.ps1`（仅测试钩子：`WM_APP+31` 注入代表状态，不取词、不加载模型，沙盒 `%APPDATA%` + `lifecycle=manual`）生成 `docs/design-brief/images/round2/` 下的 `popup-word.png`、`popup-sentence.png`、`popup-generating.png`、`popup-error.png`、`popup-saved.png`，另有 `popup-menu.png`（⋯ 菜单）与 `popup-hint.png`（模式悬停说明）作为补充证据。五张图均 420×304，实测底部工具栏分隔线 y=249、按钮带 y=258–289 完全一致（`round2/footer-measurements.json`）；浅色主题下同样核对过同一批状态（临时切换 `AppsUseLightTheme` 后已还原）。
- **未验证 / 限制**：截图由测试钩子注入状态（未走真实 UIA 取词与本机 llama-server 流式生成）；hover / 按下底色只在 ⋯ 菜单与模式说明提示上做了截图核对，其余按钮的 hover/按下、Esc/Ctrl+C 键盘路径、拖动标题行与失焦收起仅有代码与单测覆盖，未做真实鼠标键盘回归；高 DPI（>100%）与多显示器未重新截图核对；主窗口/历史/质量报告中的模式名称仍为「文学细读 / 学术概念」，本轮只改浮窗模式行（另一任务可统一）。为释放单实例互斥量，截图期间关闭了先前遗留运行的 `dist\\ReadingAssistant-0.1.0-win-x64` 实例。

## 2026-12-16 · 答案改为固定中文标签输出并按标签渲染（设计评审第 3 轮）

- **模板**（`prompts/word.txt`、`prompts/repeated.txt`、`prompts/sentence.txt`、`prompts/common.txt`）：单词模式固定输出「词性 / 本句义 / 用法 / 整句」，句子模式固定输出「译文 / 主干 / 修饰 / 难点」；每行中文标签 + 全角冒号，禁止编号/Markdown/空行，明确「不要输出音标」（音标只来自离线词典，仍显示在词典行）与「不要把整句英文原文照抄一遍」（`用法` / `主干` 里的英文成分除外）。句子模板把宾语+宾补结构写死：主干只留主谓宾与必要补语，`find / consider / think / make + 宾语 + 形容词` 里形容词是宾语补足语、必须进「主干」，「修饰」只列真正的修饰成分并显式写明宾语补足语不是修饰成分。`repeated.txt`（同句同形词）额外给出「【】前面是 a / an / the 时为名词、前面是 her / him 且后接 as / to / 从句时为动词」的判定规则与 bow 的两行小示例，解决第二个 duck 被答成动词的问题。`common.txt` 只补一句「按要求的格式与中文标签输出」，其余模式（phrase / nuance / concept / idiom / dialogue / ambiguous）模板未动。
- **模板与渲染的契约**：`src/query/prompt.h|cpp` 新增 `resultLabels(Mode)`（返回该模式的标签与 focus 标签：本句义 / 译文；其余模式为空）与 `templateHasLabels(text, mode)`，渲染与测试都从这一处取标签，避免模板文案和代码漂移。`promptVersion()` 本来就是模板内容的哈希，改模板即改缓存键，旧缓存自动失效（`controller_tests` 新增：换模板后同一选区不再命中旧缓存，且新模板自己的答案照常命中）。
- **浮窗渲染**（`src/app/popup.cpp|h`）：`parseRows()` 把 `body_` 拆成「标签：内容」行；只有一个标签列宽（该模式最宽标签），值列统一从同一 x 开始，行间距 6 px；「本句义」「译文」用 `theme_.ink` + 新建 `fontFocus_`（17 px，正文 15 px），标签与其他内容用 `theme_.muted`；标签纵向对齐到该行第一行文字。`修饰` 下的「- …」续行保持值列缩进并仍为灰色。识别不到任何规定标签（含空值行、其它模式的答案）时整段原文按以前的方式显示（`theme_.ink`、正文号、逐字保留），不丢内容；其它模式（短语/细读/概念）一律不进入标签布局。流式过程中按当前已有文本逐行重排，标签列宽度由模板固定，不随 token 跳动；滚动、复制（复制的是原始 `body_`）、缓存命中显示、耗时、底部栏坐标均未改动。
- **真实模型核对**（本机 LM Studio `Qwen3.5-4B-Q5_K_M`，`ReaderAsk.exe --text … --mode …`，temp 0.2）：`He took her silence for [granted].` → 词性 adj. / 本句义「被当作理所当然的」/ 用法「take ... for granted：把……当作理所当然」/ 整句通顺；`[She found his attitude rather trying.]`（句子模式）→ 主干 `She found his attitude trying`（attitude 为宾语中心词、trying 为宾语补足语，都在主干里）、修饰为空、难点「trying 是宾语补足语，而非形容词作定语修饰 attitude」；`I saw her [duck] as a duck flew past.` → v. 低头、用法 duck down；`I saw her duck as a [duck] flew past.` → n. 鸭子，整句同时译出「低头躲闪」与「鸭子」。四例各跑 2–3 遍，结果一致。
- **测试**：`tests/app_tests.cpp`（85 项）断言三个模板含全部规定标签、`不要输出音标`/`英文原文` 禁令、宾语补足语约束、`resultLabels`/`templateHasLabels`，以及改任一模板都会改变 `promptVersion`；`tests/popup_tests.cpp`（326 项，原 253）用布局探针 `testSetAnswer/testSetMode/testLayout().rows` 核对：四行单词答案与四行句子答案的标签、focus 行（本句义 / 译文）、6 px 行距、统一值列、同文本下 focus 行更高（大一号）、无标签原文回退、短语模式不套标签、半截流式（`词性` → `词性：v.` → 多行）逐行渲染且底部栏不动、真实模型四份原始输出逐行解析；`tests/controller_tests.cpp`（104 项）加缓存随模板失效用例；`tests/test_phase5.py` 加 1 条模板/渲染契约断言（共 29 条）。`.\\scripts\\build.ps1` CTest 10/10 通过，`python -m unittest discover -s tests` 29 条通过。`benchmarks/phase4-review.json` 的 `prompt` 修订号更新为 `f8e8e678f2a5`。
- **未验证 / 限制**：本机 `%APPDATA%\\ReadingAssistant\\dictionary.json` 不存在（只有 `tests/fixtures/dictionary-sample.json`），所以「词典行显示音标、模型不给音标」只用样例词典验证到 `/traɪ/` 这一行，真实词典未跑；本轮没有截真机浮窗截图（`scripts/popup_shots.ps1` 在本机会话里抓到的窗口是空白帧，且它按深色主题的 #3A4B46 找分隔线，浅色主题下会误判），渲染只由布局探针（真实字体测量）与真实模型输出解析覆盖，像素级观感待人工核对；`用法` 无有效搭配时模板要求整行省略，小模型偶尔仍写成「用法：无」或留空的值，渲染按原样显示为一行标签；`难点` 一行的措辞仍偶尔把小词形写错（如把 found 写成 finding）；140 条基准集未整卷重跑。

## 2026-12-16 · 概览 / 历史 / 设置 / 手动查询界面修复（Round 3 设计评审）

- **概览统计卡**（`src/app/home_window.cpp`、`src/app/home_model.cpp|h`）：三张卡改用 `home::overviewTiles()` 定位——三张等宽（逻辑宽 `(内容宽 − 2×12) / 3`，1060 px 窗口下 257 px），间距严格 12 px；除不尽的那 1 px 留在右边距，不再让第三张卡多出 1 px（旧算法 `tiles[2]` 用 `right` 收尾）。服务卡与统计卡行之间同样取 12 px。实机量测 `home-overview.png` 第 y=250 行的卡片边框：238/494、507/763、776/1032 → 三张各 257 px、两处间距各 12 px。
- **「怎么用」一次查词后收起**：新增持久化标记 `lookedUp`，存在 `learning.db` 的 `meta` 表（键 `lookedUp`），不改 `config.json` 结构。`Popup::onUpdate` 在 `Phase::Done` 且正文非空时调用新增的 `LearningStore::markLookedUp()`（首次写入才返回 true 并触发主窗口刷新），与历史/缓存开关无关。`home::showHowTo(lookedUp, history, vocab)` 在标记已置、或历史/生词本已非空（升级前的老用户）时返回 false：概览不再画这张卡，`最近收藏` 上移。未查过词时卡片多一行主提示 `home::howToHeadline()`：「去任意英文页面选中一个词，按 {当前快捷键}」（快捷键为空时退化为不带后半句）。收起只改概览内容，不删任何数据。
- **历史列表与详情**：列表第二行改用 `home::historySubtitle()`（解释首行；解释为空才回退到语境），不再重复原句；详情页「语境」块由 `home::showHistoryContext()` 控制，语境与所选词（去首尾空白后）相同或为空时隐藏。
- **设置页**（`drawSettings`）：「采样温度」整块收进新增的「高级」卡，状态在 `home::SettingsView::advancedOpen`，默认折叠；折叠时只显示「采样温度 0.2」摘要与「展开 ›」按钮（`CmdToggleAdvanced`），展开后是原来的 0.2/0.4/0.7 胶囊 + 自定义 `editTemp_`（`showTemp_` 随折叠状态同步；隐藏时编辑框保留数值，保存设置仍走 `validateSettings` 校验）。运行模式改名：`lifecycleModeLabel()` → 「始终就绪 / 空闲时释放显存 / 手动加载」，存储键 `resident/eco/manual` 不变、旧配置照旧读取，托盘菜单文案同步；分段控件加宽到 420 逻辑 px。只有「空闲时释放显存」才显示「空闲卸载 __ 分钟」行（`home::showIdleMinutes()`），其余两种模式卡片变矮、`editIdle_` 隐藏。
- **手动查询表单**（`src/app/popup.cpp|h`）：两个 EDIT 子控件去掉 `WS_EX_CLIENTEDGE` 与 `WS_VSCROLL`，背景由新增的 `WM_CTLCOLOREDIT` 画刷填充（并 `EM_SETMARGINS` 左右各 8 px）；边框改由浮窗自绘 `drawField()`（1 px 圆角外框，`GetFocus() == edit` 用聚焦色，`editProc` 在 `WM_SETFOCUS/WM_KILLFOCUS` 让父窗口重绘）。取色函数 `Popup::manualPalette(dark)`：深色 底 `#0f1614` / 字 `#e6efec` / 边框 `#2c3a37` / 聚焦 `#7fd9bd`；浅色 底 `#ffffff` / 字 `#14201d` / 边框 `#cfdcd8` / 聚焦 `#2f8f78`。删掉 `kManualHintDefault` 与表单底部重复的说明行，只在真有原因（取词失败说明或校验错误 `manualError_`）时在字段上方画一行；「查询」改为主按钮（`drawPill(..., primary)` + `Hit::primary`，与浮窗主按钮同一套 `accentFill/onAccent`），按钮高 34 px。`Popup::manualSubmitKey()` 统一键盘：`Ctrl+Enter` 两个输入框都能提交，「所选文字」里普通回车照旧提交，「原句」里普通回车仍是换行。
- **快捷键与模式名统一**：默认快捷键本来就是 `ctrl+alt+q`（`Config::hotkey`），本轮补测「已有配置不被覆盖」——`loadConfig()` 读到 `"hotkey":"ctrl+q"` 时保持 `ctrl+q`，只有缺字段才落到 `Ctrl+Alt+Q`。主窗口/历史/生词本的模式名跟浮窗统一为「细读」「概念」（`home::modeLabel`、`src/core/selection.cpp` 的 `label(Mode)`）。文档：`docs/design-brief/README.md` 的「默认 `Ctrl + Q`」改为 `Ctrl + Alt + Q`，并同步模式名与 round2 截图清单；`docs/user-manual.md`、`docs/offline-acceptance.md`、`README.md` 同步运行模式新名、温度收进「高级」与手动表单的键盘/配色说明。流程图（`diagram/` 与已提交的 `docs/design-brief/images/diagram-*.png`）本来就是 `Ctrl+Alt+Q`，未改。
- **测试**：`tests/home_tests.cpp`（102 项）新增统计卡等宽同距、怎么用收起与主提示、历史第二行与语境隐藏、高级折叠默认与展开、运行模式新标签与旧 key、仅空闲模式显示分钟、默认快捷键与旧配置兼容；`tests/popup_tests.cpp`（360 项，原 326）新增手动表单探针（`testOpenManual/testLayout`：只有两个按钮、「查询」为主按钮、无底部说明、有原因时多一行）、深浅色取色、`manualSubmitKey` 组合；`tests/settings_tests.cpp`（104 项）新增新标签与旧 `config.json` 保留用户快捷键；`tests/learning_tests.cpp`（126 项）新增 `lookedUp` 写入/幂等/重开仍在；`tests/test_phase5.py` 加 2 条源码级断言（共 31 条）。`.\scripts\build.ps1` CTest 10/10 通过，`python -m unittest discover -s tests` 31 条通过。
- **截图**（`docs/design-brief/images/round2/`，新增 `scripts/home_shots.ps1`：`RegisterWindowMessage("ReadingAssistant.Home")` 打开分区 + `PrintWindow` + 沙盒 `%APPDATA%`，`lifecycle=manual` 不启动推理）：`home-overview.png`（未查词：主提示 + 怎么用）、`home-overview-returning.png`（已查词：怎么用收起）、`home-history.png`（第二行解释首行；选中整句记录后详情不显示语境）、`home-settings.png`（高级折叠）、`home-settings-advanced.png`（展开温度 + 空闲时释放显存 + 分钟数）、`popup-manual.png`（深色输入框 + 主按钮 查询）。已查词态与历史样例由脚本往沙盒 `learning.db` 写演示记录（`meta.lookedUp=1` + 3 条历史 + 2 条生词），不是界面内造数据。像素核对：`home-settings-advanced.png` 的「空闲时释放显存」段为 `#7FD9BD`、`popup-manual.png` 输入框内部为 `#0F1614`。
- **未验证 / 限制**：截图由测试钩子驱动（`WM_APP+31` 注入浮窗状态、跨进程 `PostMessage` 点击按钮），未走真实 UIA 取词、真实键盘 `Ctrl+Enter` 与真实模型流式生成；浅色主题只由单测覆盖取色（本机系统为深色主题），未实机截图；高 DPI、多显示器与真实 `llama-server` 未复测。截图期间为释放单实例互斥量，关闭了先前遗留的 `dist\ReadingAssistant-0.1.0-win-x64\ReadingAssistant.exe` 及其 `llama-server`。

## 2026-12-16 · 应用图标重做（exe 资源图标 + 窗口图标 + 托盘图标）

- **设计**（`scripts/make_icon.py`）：圆角方形底（内缩 2.4%、圆角 22.5%），斜向渐变 `#1E8468 → #0C3B2E`（左上受光、右下压暗）加一道极细的内描边高光（alpha 0.30，向下衰减，不做外发光）；主体是手绘矢量「打开的书 + 放大镜」——两页向书脊收光（外缘亮、书脊暗的横向渐变）、外缘向下微微外扩做出透视、书脊是凹谷、页面上下轮廓用二次贝塞尔微弓，书下有 34% 的接触投影；放大镜是从书里「挖」出来的圆（内圈透出底色渐变），外圈与手柄走 `#F4FEFA → #C6F0E2` 的金属渐变，手柄 45° 向右下、两端圆头。全部用超采样（≤64 px 用 8×，更大用 4×）+ Lanczos 降采样，边缘抗锯齿。
- **小尺寸光学变体**（同一份几何 + `STYLES` 表）：16/20/24 px 去掉书、放大镜放大加粗（环 0.098、柄 0.112），因为 16 px 上「书 + 镜」会糊成一团，单放大镜在任务栏一排图标里更清楚；32/40 px 保留书但加粗环与柄（0.078/0.088）且不加描边/投影；48 px 以上才是完整细节。
- **资源与加载**：新增 `src/app/app.ico`（16/20/24/32/40/48/64/128/256，≤128 为 32bpp DIB，256 为 PNG，手写 ico 容器，`--preview-only` 可只刷预览）、`src/app/app.rc`（纯 ASCII，只写 `IDI_APP_ICON ICON "app.ico"`，中文字符串仍全在 C++ 里）、`src/app/app_icon.h`（`#define IDI_APP_ICON 101`，rc 与 C++ 共用）。`CMakeLists.txt` 加 `enable_language(RC)`、把 `app.rc` 挂进 `ReadingAssistant`、并用 `$<$<COMPILE_LANGUAGE:CXX>:...>` 把 `/utf-8 /W4 ...` 限定到 C++（rc.exe 不认这些开关），同时给 `.rc` 设了 `INCLUDE_DIRECTORIES` 让它能在源目录找到 `app.ico`。`main.cpp` 删掉旧的 `makeTrayIcon()`（32px DIB 填 `#0B6B54` + Segoe UI Bold 的「A」），改为 `loadAppIcon(instance, size, owned)`：`LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, size, size, ...)`，托盘取 `GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem())`、窗口/任务栏取 `SM_CXICON`，失败回退 `LoadIconW(nullptr, IDI_APPLICATION)`；另把 `wc.hIcon/hIconSm` 也设上，并且只对 `LoadImage` 成功（`owned`）的图标调 `DestroyIcon`，共享的备用图标不释放。
- **验证**：`[System.Drawing.Icon]::ExtractAssociatedIcon("build\Release\ReadingAssistant.exe")` 取出的 32px 图标已是新图案（不再是绿底白 A），说明 exe 资源图标生效；预览图 `docs/design-brief/images/round2/icon-preview.png` 用 16/24/32/48/128/256 的真实像素画在深色 `#202020` 与浅色 `#f3f3f3` 两个底色上（2× 导出便于核对，小尺寸是真实像素而不是放大 256）。
- **测试**：新增 `tests/test_icon.py`（7 条）：ico 目录能解析、九个尺寸齐全且顺序正确、≤128 是 32bpp DIB(40 字节头)/256 是 PNG、`.rc` 纯 ASCII 且引用 `app.ico`、id 头文件与 C++ 的 `MAKEINTRESOURCEW` 对得上、CMake 挂了 rc 且把 `/utf-8` 限定在 CXX、`main.cpp` 走资源加载且小/大图标分流 + 保留 `IDI_APPLICATION` 兜底 + 旧 GDI 画法已删除、生成脚本与预览图存在、文档提到资源与脚本。`python -m unittest discover -s tests` 38 条通过（原 31 + 新增 7），CTest 的 `project` 用例同样全绿。
- **未验证 / 限制**：托盘图标在启动时按 `GetDpiForSystem()` 选尺寸，运行中把任务栏移到不同 DPI 的显示器不会重新加载（`app.ico` 已备齐 16–256 各档，补一次 `WM_DPICHANGED`/`WM_SETTINGSCHANGE` 重载即可）；本机只有深色主题，浅色任务栏与高 DPI 托盘是合成预览（预览图里是真实像素，但没在实机浅色任务栏上截屏）；未对 exe 做签名，也未重新跑 `scripts/package.ps1`（打包脚本按文件复制 exe，图标随 exe 一起走，不需要额外文件）；本次构建里 CTest 的 `popup` 用例失败（`tests/popup_tests.cpp:545` `resizeEdgeFor`），来自并行任务正在改的 `popup.cpp/popup_tests.cpp` 工作副本，与图标改动无关（未触碰这些文件）。

## 2026-12-16 · 浮窗可调大小 + 固定 / 鼠标离开自动收起（Round 3 设计评审，参考欧路词典悬浮查词窗）

- **需求**：「查词跳出来的界面要能调大小和能选择固定或者鼠标离开界面消失，可以参考欧陆词典这个鼠标查词的界面」——浮窗（`Screen::Result`）右/下/右下角可拖动改大小，未固定时鼠标离开约 0.4 秒自动收起，固定按钮决定是否收起。
- **可调大小（`src/app/popup.h|cpp`）**：只对结果浮窗生效。右边缘 / 下边缘 / 右下角各 6 逻辑 px（`kResizeGrip`，随 DPI 缩放）是拖拽带，`Popup::resizeEdgeFor()` 是纯函数（返回 `EdgeNone` / `EdgeRight` / `EdgeBottom` / 两者按位或，客户端坐标越界也返回 0），左/上边缘不参与——窗口只从选区那一侧往外长。拖拽**不走** `WS_THICKFRAME` + `WM_NCHITTEST`：那条路需要非客户区与 `WM_NCLBUTTONDOWN`，会让窗口被激活，破坏「浮窗显示和操作都不抢焦点」的契约。改为客户区命中拖拽带后 `SetCapture()` 自己跟指针：`beginResize()` 记起始指针与窗口矩形，`updateResize()` 只按指针位移改右/下边（`GetCursorPos`，捕获期间指针跑到窗口外也照跟），`endResize()` 释放捕获、落盘、再按当前指针位置复查一次「离开即收起」（捕获吞掉了拖拽过程中的 `WM_MOUSELEAVE`）。`WM_MOUSEACTIVATE` 对拖拽带同样回 `MA_NOACTIVATE`，`WM_SETCURSOR` 在拖拽带显示 `IDC_SIZEWE / IDC_SIZENS / IDC_SIZENWSE`。右下角画三道 1px 斜线把柄（`drawResizeGrip()`，画在内边距里，不压任何按钮）。`WM_CAPTURECHANGED` 兜底丢捕获。
- **尺寸规则与布局**：尺寸以逻辑像素（96dpi）存储，`applySize()` 是唯一入口——最小 340×220（标题行、模式行、底栏都还放得下），最大取当前显示器工作区并封顶到 `kPopupWidthMax/kPopupHeightMax`（4000×3000，即 config 能接受的上限，所以屏幕上拖得出来的尺寸一定存得下），默认仍是 420×304。`fitToWorkArea()` 在贴选区（`placeBeside()`）和每次 `clampIntoWorkArea()` 时把「在更大显示器上拖出来的尺寸」收进当前显示器并记住收缩后的值。`computeLayout()` 里只有正文视口高度浮动（`viewportH = 窗口高 − 标题行 − 模式行 − meta 行 − 分隔线 − 底栏 − 内边距`，下限 40）：标题行 / 模式行留在顶部，meta 行与底栏贴着下边缘单行不动，换行宽度跟随窗口宽度，`scrollY_` 在新高度下重新钳制。手动查询表单按自己的固定宽度（430）重排，两个 EDIT 子控件照常由 `syncEditVisibility()` 从布局矩形搬过去，关掉表单回到结果页仍用用户尺寸。
- **固定 / 鼠标离开状态机**：保留 `pinned_`（固定 / 已固定）。未固定时由 `Popup::leaveEvent()` 这张纯状态转移表驱动：`LeaveShown`（每次显示 / 隐藏重置）清空 entered/armed/dragging；`LeaveEnter` 置位 entered，若正在计时则取消（`LeaveCancelHide`）；`LeaveLeave` 只有在「结果浮窗 + 未固定 + 不在拖拽 + 鼠标进来过 + 未在计时」时才启动 400ms 宽限计时器（`kLeaveDelayMs`，落在 350–500ms 区间）；`LeaveGrace`（`WM_TIMER` 到期）真正收起，收起前再取一次真实光标位置，光标已经在窗口内就不收；`LeaveDragBegin/End` 在拖拽期间抑制并在松开后复查。收起走 `hideFromLeave()`：与失焦同一条路径，正在生成 / 加载模型时 `controller_->cancel()`。**鼠标从未进入过的浮窗不会秒消失**——浮窗是快捷键在选区旁弹出来的，此时指针还停在选区文字上，所以「第一次进入」之后才具备「离开即收」；从未进入时仍按原来的失焦 / 前台切换 / 点击外部 / Esc 收起（`WM_ACTIVATE` 与 `onForegroundChanged` 逻辑未改）。`⋯` 菜单、模式悬停说明、滚轮都在客户区内，不产生 `WM_MOUSELEAVE`，不会误收；手动查询表单与 toast 不走这条规则（`resultScreen == false`）。`⋯` 菜单在窗口被改过尺寸后多一项「重置窗口大小」（`CmdResetSize`，回默认 420×304 并写回配置），默认尺寸下不显示这一项。
- **配置（`src/app/config.h|cpp`）**：新增 `kPopupWidth/HeightDefault`（420/304）、`kPopupWidth/HeightMin`（340/220）、`kPopupWidth/HeightMax`（4000/3000）与 `Config::popupWidth/popupHeight`。`serializeConfig()` 写出这两个字段；`parseConfigJson()` 只在「是数字 + 是整数 + 落在 [min,max]」时采用，越界 / 小数 / 字符串一律回落默认，手改文件也不可能把窗口压到比自己那几行还小；旧配置没有这两个键 → 默认 420×304。落盘时机：只在 `endResize()` 松手且尺寸真的变了才 `savePopupSize()`（误点一下边缘不写盘），以及「重置窗口大小」。`loadPopupSize()/savePopupSize()` 内部共用 `mergeStoredConfig()` 从磁盘合并，只改这两个数字，不动用户在设置窗口配的快捷键 / 温度 / 运行模式 / 空闲分钟数。
- **接手审查后补的（前一棒留下的洞）**：① `main.cpp` 的设置页保存与托盘「运行模式」保存都是从启动时读的 `app.config` 出发 `saveConfig()`，会把浮窗刚拖好的尺寸用旧值写回磁盘（next 里 popupWidth 还是启动时的 420）——新增 config 层的 `adoptPopupSize(Config*)`，两处保存前先从磁盘取这两个数字；② `applySize()/fitToWorkArea()` 原来在设备像素上乘 96 再除 dpi，可能比 config 的硬上限大 1px，出现「屏幕上拖得出来但存不进配置」，改为全程逻辑像素运算并封顶到 `kPopupWidth/HeightMax`；③ 拖拽带按一下就松手也会写一次 config，改成只在与拖拽起始窗口尺寸不同时才写。
- **测试**：`tests/popup_tests.cpp`（565 项，原 360）用布局探针覆盖 720×304 宽 / 420×520 高 / 最小钳制 340×220 三种尺寸（标题行仍在顶、正文视口高度 = 基准 + 增量、底栏贴底且四个按钮同高单行不重叠、最小尺寸下五个模式标签与关闭按钮仍放得下、答案行在窄正文里换行）、`resizeEdgeFor()` 拖拽带边界与「底栏按钮 / 关闭按钮都不落在拖拽带里」、改尺寸后 `⋯` 菜单的「重置窗口大小」与默认尺寸下不出现、手动表单在改尺寸后的 EDIT 矩形保持一致、鼠标离开状态机（从未进入→进入→离开→宽限→回来取消→再离开→隐藏；固定不隐藏；拖拽中不隐藏；手动表单不隐藏）以及同一套规则再从 `Popup::testLeave()` 走一遍，并断言钳制结果落在 config 能接受的范围。`tests/settings_tests.cpp`（145 项，原 104）覆盖 `popupWidth/popupHeight` 的读 / 写 / 越界 / 小数 / 错类型 / 旧配置兼容、只改这两个字段不动其它字段、`adoptPopupSize()`。`.\scripts\build.ps1` CTest 10/10 通过（`ReadingAssistant` + `popup_tests` + `settings_tests` 全量重建 0 告警 0 错误），`python -m unittest discover -s tests` 38 条通过。
- **实机验证**（`.\scripts\popup_shots.ps1 -ResizeOnly`：`READING_ASSISTANT_TEST_HOOK=1`、`WM_APP+31` 注入状态、`WM_APP+32` 走同一套钳制改尺寸、沙盒 `%APPDATA%`、`lifecycle=manual` 不启动推理）：`docs/design-brief/images/round2/` 新增 `popup-resized-wide.png`（680×304）、`popup-resized-tall.png`（420×560，正文视口变高、底栏贴底）、`popup-resized-min.png`（340×220，最小钳制）、`popup-pinned.png`（420×304，「已固定」高亮，且指针已移出窗口仍在）。脚本同时打印真实行为：`staysWhenUntouched=True unpinned hidden=True pinned still visible=True`（从未进入不消失 / 未固定离开即收 / 固定态离开不隐藏），以及一次真实鼠标拖右下角 `drag: 420x304 -> 560x374; saved popupWidth=560 popupHeight=374`（SetCapture 拖拽路径与松手落盘都生效）。已有五张状态截图与 `footer-measurements.json` 未覆盖。
- **未验证 / 限制**：全程 96dpi 单显示器验证；高 DPI 与跨显示器换屏时 `fitToWorkArea()` 的收缩只有代码与单测，未实机截图；真机只拖了右下角，单独的右边缘 / 下边缘拖拽由 `resizeEdgeFor()` 单测覆盖；「离开即收起」在实机上用 `SetCursorPos` 造进出，未做真人慢速移动回归；`⋯` 菜单打开时把鼠标移出窗口仍会收起（菜单在客户区内不会误收，但移出去就收）；本轮未跑完整 e2e（真实 UIA 取词 + 本机 llama-server 流式）。



## 2026-12-16 · 浮窗第二位显示欧路词典（词源 + 综合）+ 音标 + 语音朗读（自动/点击）

- **需求**（用户原话）：「把我欧陆词典已安装词库的词源相关的和一个综合的词典放上去第二位显示 / 要有语音朗读和音标，可以让我选择一查词就朗读或者自主点击朗读，发音库我的词典里面有」——浮窗 AI 中文解释下方（第二位）显示词典区，词头旁显示音标与喇叭按钮，设置页可选点击朗读 / 一查词就朗读。
- **本机欧路现状（勘查结论）**：`D:\Eudict\eudic\eudic.exe`，用户数据在 `%APPDATA%\Francochinois\eudic\`（不是 eudic 目录名），`Dicts\<40位hash>\*.mdx` 共 44 个。锁定的两本：`优词英语词源词典.mdx`（3.6 MB，`C1CD0552...`）、`英汉大词典（第2版）.mdx`（27.7 MB，`63F531CB...`）。**发音库实情**：`%APPDATA%\Francochinois\eudic` 与 `D:\Eudict` 下没有本地音频文件（只有运行期临时 wav/mp3），词库 HTML 里也没有 `<audio>`/`.mp3`/`.wav`/`sound://` 引用（grep 全库正文确认，`audio` 只出现在 audience 之类的词里），欧路自己的 config.ini 用的是在线语音（edge/bing）与 Windows 本地 SAPI（`TTS_MS_EN-US_ZIRA_11.0`）。所以朗读改用 **Windows 本地 SAPI 桌面语音**（本机 `HKLM\SOFTWARE\Microsoft\Speech\Voices\Tokens` 有 David/Zira，离线可用）。
- **导入工具（`tools/import_eudic_dicts.py`，纯 stdlib：zlib + sqlite3）**：自己实现 MDX 2.0 读取——`uint32` 头长 + UTF-16LE `<Dictionary/>` + adler32 + 5 个 uint64（key 块数、条目数、key_block_info 解压/压缩大小、词块总字节）+ 跳读 key_block_info + key block（每块 4 字节类型(2=zlib) + adler32 + zlib 流，解压后是「uint64 记录偏移 + 键 + NUL」）+ 记录区 4 个 uint64 + 未压缩的 record block info（每块「压缩大小(含 8 字节块头), 解压大小」）+ record block；每条记录是「HTML 正文 + NUL」（词头只在 key block 里，不在正文里——第一版按 readmdict 式「正文前有词头」解析得到空正文，实测后改对）。校验 key 条数 == num_entries、文件长度 == 记录区起点 + 记录块总字节（两本书都对得上：3,601,066 / 27,715,853 字节），记录块逐块解压（英汉大词典解压约 170 MB）不整本读内存。写 `%APPDATA%\ReadingAssistant\eudic-dicts.db`（`entries(source,title,headword,norm,ipa,body)` + `norm,source` 索引 + `meta` 带 `schema=1`）。本机实跑：优词 26557 条、英汉大词典 223792 条，索引 69 MB，约 15 秒。抽样验证：`contribution` → 优词「词根词缀： con-加强意义 + -tribut-交给 + -ion名词词尾」（与用户截图一致）+ 英汉大词典 `n.` 多义项与例句、IPA `/ˌkɒntrɪˈbjuːʃən/`；`trying`、`duck` 两本都命中；`granted` 两本书都没有独立词头（靠 C++ 侧屈折回落命中 `grant`）；`Grundrisse` 两本书都没有（不显示词典区，如实记录）。
- **HTML → 纯文本**：去 `<link>/<script>/<style>/<img>`，去欧路的 `回到顶部`/`n.|` 跳转链接（`<a href="#...">`），去 `<div class="hg">` 词头块与重复的 `syllabified` 连字符词头，块级标签换行、解实体、压空白；头部第一行若等于词头（优词用 `<font>` 重复一遍）则删掉；单条上限 1200/2600 字符按行截断加 `…`。**音标**取 `<span class="pr">`，第一版用非贪婪正则被嵌套的 `<span class="i">ə</span>` 截断成 `/ˌkɒntrɪˈbjuːʃə/`，改成按 span 深度配对后得到完整的 `/ˌkɒntrɪˈbjuːʃən/`。
- **C++ 索引读取（`src/dictionary/eudic.h|cpp`）**：与 `storage/learning.cpp` 同一套做法，动态 `LoadLibrary("winsqlite3.dll")`，只读打开并校验 `meta.schema == '1'`；`normalizeKey()` 与 Python 侧规则逐字节一致（ASCII 小写、丢标点空白、保留非 ASCII）；`lookupCandidates()` 生成屈折候选（`-ies/-ied → -y`、`-es`、`-s`、`-ing`、`-ed`、`-d`、`-ly` 各带一次补 `e`）；同 norm 下优先大小写一致词头、其次正文最长；结果按词缓存 64 条；索引缺失 / 打开失败 / schema 不符都只是"查不到"，词典区不显示。`READING_ASSISTANT_EUDIC_DB` 可覆盖路径（测试指向 fixture）。
- **浮窗（`src/app/popup.h|cpp`）**：新增 `BlockDictTitle`/`BlockDictBody`/`BlockDictRule` 三种块，在 `appendDictBlocks()` 里追加到正文视口内容坐标中、排在 AI 回答行之后（词源在前、综合在后；书名为主题绿小字，命中屈折时书名后带书里真正的词头如 `英汉大词典（第2版） · grant`）。标题行里：单词右侧是灰色小字音标（`L.ipa`），再右边是 28px 的自绘喇叭按钮（`drawSpeaker()`，朗读中显示停止方块），两者占固定宽度，所以长单词被省略号截断的是词本身，音标与喇叭不会被挤掉；标题行/模式行/底栏行高一律不变，底栏坐标与 resize 行为完全不变。字典块不改变窗口高度，只改变正文视口内的内容高度（照常滚动，滚动条已在小窗口截图里出现）。音标来源：欧路两本书 → 回落 `dictionary.json` 的 `ipa` → 都没有就不显示。
- **朗读（`src/app/speech.h|cpp`）**：`speech::Backend` 一个最小接口（`speak/stop/speaking`），`systemBackend()` 是 SAPI 5 实现：自己的线程 `CoInitializeEx(STA)` + `CoCreateInstance(CLSID_SpVoice, IID_ISpVoice)`，`ISpObjectTokenCategory::SetId(SPCAT_VOICES)` + `EnumTokens(L"Language=409")` 选语音（用户指定的名字 100 分 > Zira 60 > David 50 > Mark 45 > 任意英语 20 > 中文 1），`Speak(..., SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML)` 后 `WaitUntilDone(80ms)` 轮询以支持停止（`Speak(nullptr, SPF_PURGEBEFORESPEAK)`）；不阻塞 UI、不抢焦点，`hide()` 立即停读。`SDK` 的 `sapi.h`/`sapi.lib` 随 MSVC 已在本机（10.0.26100），CMake 给 `ReadingAssistant` 与 `popup_tests` 加 `sapi`。
- **设置项与配置**：`config.json` 新增 `"readAloud": "click" | "auto"`（默认 `click`）与 `"voice": ""`（空=自动挑英语语音，可写 `"Microsoft David Desktop"` 之类）。`parseConfigJson()` 容忍缺失 / 未知值 / 错类型（回落默认），`serializeConfig()` 写出两个键；`loadReadAloud()` 供浮窗启动时自读。`main.cpp` 的 `hooks.loadSettings/applySettings` 带上两个字段并写盘，保存后 `popup->setReadAloud()` 立即生效（无需重启）。`Popup::maybeAutoSpeak()` 在 `UpdateKind::Begin` 末尾调用：只有 `auto` 且当前是单词/短语模式才读，句子/细读/概念不读；切到非单词模式会 `stopSpeaking()`。
- **设置页（`src/app/home_window.h|cpp`、`home_model.*`）**：新增「朗读」卡片（点击朗读 / 一查词就朗读 分段控件 + 说明 + 语音说明），「离线词典」卡片加一行 `home::eudicStatus()`（已索引时显示两本书条数，未索引时提示 `tools/import_eudic_dicts.py`）。因为多了一张卡，卡片区改成**可滚动**：新增 `ScrollSettings`，`drawSettings()` 先 `SaveDC + IntersectClipRect` 到标题行与底栏之间，`y` 带滚动偏移（命中矩形仍是客户坐标），结束后 `drawScrollbar()` 并把滚出可视区的命中删掉（不可见按钮点不到），滚轮在设置页滚动它；窗口小时或展开「高级」时不再挤压底栏。
- **测试**：新增 `tests/eudic_tests.cpp`（105 项：规范化、候选、书名枚举、fixture 查询/大小写/最长正文优先/屈折回落/短语、缓存、缺失与关闭后降级）；`tests/fixtures/eudic-sample.db` 由 `tools/make_eudic_fixture.py` 生成的**自造词条**（schema 与工具输出一致，`.gitignore` 只放行这一个 db）；`tests/test_eudic_import.py`（17 条：规范化、候选、HTML 清理、嵌套 span 音标、截断、书名识别、**在临时目录现场合成的 MDX 2.0** 读取、索引写入与重复导入）；`tests/popup_tests.cpp`（新增词典区两本书顺序与位置、IPA/喇叭几何与窄窗口、句子模式无词典无喇叭、短语朗读词、点击朗读不放自动、自动朗读只在单词/短语、关闭停读；原 565 项断言全部保持通过）、`tests/settings_tests.cpp`（readAloud/voice 默认值、读写往返、旧配置兼容、未知值回落）、`tests/home_tests.cpp`（朗读文案、索引状态行三种状态）。`.\scripts\build.ps1` CTest **11/11** 通过（新增 `eudic` 用例；`popup` 用例加了 WORKING_DIRECTORY），`python -m unittest discover -s tests` **55 条**通过（原 38 + 新增 17）。
- **实机截图**（`docs/design-brief/images/round2/`，均不覆盖已有文件）：`popup-dict-word.png`（420×580，真实本机索引：`trying` 的 AI 解释 + 优词「trying：令人厌烦的，头疼的 / 比喻用法。」+ 英汉大词典 `a.` 多义项与例句，标题行 `/ˈtraɪɪŋ/` 与喇叭）、`popup-dict-sentence.png`（句子模式：无词典区、无喇叭）、`popup-dict-word-context.png`（原句预览 + 词典区）、`home-settings-readaloud.png`（设置页「朗读」卡片与「离线词典」卡片，索引未生成态的提示，右下滚动条可见）。脚本：`scripts/popup_shots.ps1` 与 `scripts/home_shots.ps1` 输出到 `build\shots-*` 后再挑选拷贝；浮窗加高截图用 `scripts\dict_shots.ps1`（同一套测试钩子 WM_APP+31/32，可独立运行：自己准备沙盒与索引副本）。
- **未验证 / 限制**：SAPI 朗读只做了"不发声的假后端"单测，**没有用真机扬声器听读过**（本机有 Zira/David，代码路径未实测出声）；`speech.cpp` 的语音枚举、`WaitUntilDone` 停止轮询、以及"朗读中按钮变停止方块"只在代码与探针层验证；设置页点选「一查词就朗读」→ 保存 → 真实查词自动朗读的端到端（UIA 取词 + 模型）本轮未跑（`popup` 侧 `maybeAutoSpeak()` 由 `testAutoSpeak()` 覆盖）；设置页滚动只有截图证据（滚轮/拖动滚动条未实机操作）；`Grundrisse` 这类两本书都没有的词不显示词典区；索引不做增量更新，词库变动需重跑导入工具；未对 `mp3/wav` 本地发音库做优先播放（本机没有这样的库，读到的事实是"没有"）。


## 2026-12-16 · 词典区按书本层次重绘（mdx 富文本）+ 去掉标题行语境标签

- **需求**（用户原话）：「显示的两本词典没有引入格式只是纯文本加换行，观感不好。我记得这两本词典是 .mdx 格式的，这种格式好像在像欧陆词典这种软件里面，只要导入格式会自动出现，把这个复刻一下。」「右上角那个『完整语境』完全没必要出现，阻挡了左边所查的单词。」用户截图：`posthu… /postjumas… 🔊 [完整语境] ×`，词源区是 `1 posthumous: 死后` 这类被剥平的行。
- **根因**：导入工具用 `html_to_text()` 把词条压成纯文本再入库，书里 `div.se2/span.df/div.eg/span.ex/span.pos/span.pr` 与优词的 `span.number/span.shorthead/span.explanation` 的层次全丢了；浮窗只有一个 `BlockDictBody`（`DrawTextW` 一整段）；标题行右上是 `levelText()` 画的语境标签。
- **导入端（`tools/import_eudic_dicts.py`，schema 2）**：新增用 `html.parser` 建树再遍历的「Rich text」段，输出**规范富文本**：一行一个块 `<div class="KIND" lv="N"><span class="num">1</span>…</div>`，KIND ∈ head/pos/sense/eg/etym/note/phrase/deriv/text，行内用 `<b>`/`<i>`/`<span class="ipa|pos|lab|dim">`。英汉大词典：`div.hg`→head（`span.hw` 加粗 + `span.pr` 转成 `/…/` 灰 IPA，跳过重复的 `syllabified`）、`div.posg`→pos、`div.se2`→sense、`div.eg`→例句（`span.ex` 斜体灰英文 + 中文译文）、`span.sj/reg/ge`→lab 用法标签（相邻加空格）、`span.gg`→灰注、`div.phrase`/`div.derivative`→词组/派生（其内层定义 `lv=1` 缩进）、`div.etym`/`div.note`→词源/补充。优词：开头 `<font size=+1>`→head、`span.number`+`span.shorthead`→编号 sense（去掉重复的 `headword：` 前缀，保留 `（…）` 括注）、`span.explanation`→etym（`词根词缀：`/`词源：` 等短标签自动加粗，`span.Yinbiao`→灰 IPA）。丢噪声：`link/script/style/img/hr`、`<a href="#...">` 跳转链接与 `回到顶部`、`id=topAnchor`。**不丢字**：未知标签只丢标签留文本，`<圣经>` 这类非 ASCII 假标签按文本保留（HTMLParser 要求标签名以 ASCII 字母开头），`</span hw>` 之类的坏闭合照常吞掉，数字在块内（`span.table/span.num`，老式条目）也能对上编号；认不出结构的记录退回 `html_to_text()` 一行一块。上限仍是 1200/2600 **可见字符**，截断落在块边界并加一条 `note「…（本词条过长，已截断）」`。`meta.schema` 升到 `'2'`；`--verify` 现在打印 schema 与每块标记。
- **C++ 解析/排版层（新增 `src/dictionary/richtext.h|cpp`）**：`parseRichBody()` 把 body 解析成 `RichBlock{kind, level, number, runs}`，`RichRun{text, bold, italic, tone(Ink/Muted/Pos)}`；`<div>`/`<br>`/换行都是块边界（`<br>` 后不换块类型，续同类型块），`</div>` 结束块；实体解码（`&amp/&lt/&gt/quot/apos/nbsp` 与 `&#NN;/&#xHH;`）；未知标签与未知 class 只丢标签、保留文本、按 Plain 块渲染（HTML 兜底不丢字）；`<` 后不是 ASCII 字母时当文本。`wrapRich(block, width, measure)` 做贪心折行：词间断、CJK 逐字断、闭合标点（，。；：）」】等）不落行首，行首不加空格、行尾不留空格，run 的样式跨行保留。`EudicIndex::open()` 现在只认 `schema == "2"`，旧索引被拒绝并在 `error` 里说明要重建；浮窗构造时把这条原因写进 `app.log`（词典区照旧不显示）。
- **浮窗（`src/app/popup.h|cpp`）**：`refreshDictionary()` 每次查询只解析一次富文本（`dictBlocks_[2]`），`layoutDictEntry()` 按当前内容宽度折行并缓存（`dictCache_[2]`，`dictStamp_` 换词即失效），`computeLayout()` 只拼装几何——**不会每帧重解析整条词条**。绘制用 `BlockDictLine`：词头/词根标签加粗（`fontDictBold_`）、英文例句斜体灰（`fontDictItalic_` + `Muted`）、词性与编号用新主题色 `Theme::dictPos`（浅色 `#8A532A` / 深色 `#D9A86A`）、音标灰；编号义项统一编号列宽 + 悬挂缩进，`lv=1/2` 每级缩进 12px，例句额外缩进 8px；块间距按类型（词性/词组 8px、例句 2px、其余 3–5px）。词典区仍在 AI 回答下方、同一个滚动视口内，标题行/模式行/底栏坐标与 resize 行为完全不变。
- **去掉语境标签**：`levelText()`（只是显示文案）从浮窗删除，`Layout::tag` 不再计算，标题行右上只剩 `×`，`单词`从左边一直排到音标（`title.right == ipa.left - 6`）；`snapshot_.level`、`hasContextExtra()`、`contextOpen_`、含「查看原句」的菜单全部保留。`docs/design-brief/README.md`、`docs/user-manual.md` 同步改写（需求基线 `docs/产品需求与实施指南.md` 未动）。
- **测试**：`tests/test_eudic_import.py` 新增 `RichTextTest`（6 条：英汉大词典整条块序与样式、优词编号义项与词根加粗、块边界截断与提示、未知/坏标签不丢字且只剩规范标记、纯文本回退一行一块、例句译文游离到 `</div>` 之外仍归到该例句），`BuildIndexTest` 改为断言 schema `'2'` 与逐块相等，并修掉临时目录清理时 sqlite 未关连接导致的 WinError 32；`python -m unittest discover -s tests` **61 条**通过（原 55）。`tests/eudic_tests.cpp`（160 项，原 105）新增：旧 schema 索引被拒（错误文案含 `schema`/`1`/`import_eudic_dicts.py`）且同文件 schema 2 能开、fixture 富文本的块类型/run 粗体与 tone/level/number、未知标签与实体、`<br>` 续块与 `<圣经>` 文本、`wrapRich` 的词断/CJK 断/标点不落行首/run 样式跨行/退化宽度不死循环。`tests/fixtures/eudic-sample.db` 用 `tools/make_eudic_fixture.py` 重新生成成 schema 2 的富文本合成条目，并新增同脚本生成的 `tests/fixtures/eudic-legacy-schema.db`（同样条目、schema 1 纯文本）供降级测试。`tests/popup_tests.cpp`（666 项）重写词典区断言：两本书顺序、优词 head/sense/etym 三块、`1.` 编号与悬挂缩进（sense.left > head.left）、词性 tone、例句 level/缩进/灰色、派生块、所有行在内容列内且按阅读顺序不重叠、加宽窗口折行数不增、标题行里只剩喇叭与关闭两个命中且 `ipa.left - title.right == 6`。`.\scripts\build.ps1` CTest **11/11** 通过。
- **本机重导与实测**（`python tools/import_eudic_dicts.py --verify posthumous contribution trying duck granted`，106 秒）：优词 26557 条 + 英汉大词典 223804 条，索引 **129 MB**（原 69 MB，富文本标记所致），`meta.schema = 2`。抽查：`posthumous` 优词 7 块（`1 死后` / 拉丁语说明 / `**词根词缀：** post-后 + -hum-地下→埋葬 + -ous形容词词尾` / `2 …` / `3 …`）+ 英汉 11 块（`a.` + 3 个义项 3 个例句）；`contribution` 英汉 12 块含 `lay under contribution` 词组与 `contributional a.` 派生；`trying`/`duck`/`granted`（回落 `grant`）两本都命中。另抽样 6000 条做过一次「纯文本 tokens 是否都还在富文本里」的比对：仅剩 10 条差异，逐条看过都是**故意**的变化（去掉重复词头、编号移进 `num` 字段、`<圣经>` 假标签改为保留文本），没有真丢字。
- **实机截图**（`scripts/dict_shots.ps1 -ToDesignBrief`，沙盒 `%APPDATA%` + 真实索引；脚本改为每次都刷新沙盒索引副本；新增 `-Pages` 参数用 WM_KEYDOWN/VK_NEXT 翻页）：`docs/design-brief/images/round2/` 新增 `popup-dict-rich-word.png`(trying)、`popup-dict-rich-posthumous.png`（优词三个编号义项 + 词根词缀加粗，标题行完整显示 `posthumous`）、`popup-dict-rich-etymology.png` / `popup-dict-rich-comprehensive.png`（翻页后的英汉大词典块：词头 + 灰音标 + `a.` 着色 + 斜体灰例句 + 译文）、`popup-dict-rich-contribution.png` / `-2.png`。为拍这些图，`Popup::testInject()` 增加场景 11（contribution）与 12（posthumous）。已存在的 `popup-dict-sentence.png` / `popup-dict-word-context.png` 被脚本重拍后已 `git checkout` 还原，未覆盖历史图。
- **未验证 / 限制**：只在本机 96dpi、浅/深色各一套主题下截图（截图为系统深色主题）；富文本只有 GDI 自绘，未做超链接跳转（原书 `entry://` 交叉引用只保留文字）、未渲染 `<ruby>`（这两本书没有 ruby）、真表格（`<table>` 标签）在两本书里只以 `span.table` 形式出现，真表格退回按行文本；`fontDictItalic_` 用 YaHei UI 斜体合成，字形与正文同宽但基线略偏，未逐像素核对；`MAX_BODY_CHARS` 沿用旧值，`duck` 这类长词条仍会截断（保留提示）；性能只在 3 个词上肉眼确认，未测 2 万字符词条首次折行耗时；`--verify` 只抽样 5 词，未做全库重导前后的内容等价回归。

## 2026-12-16 · 文档同步（释放说明 / 决策记录 / README 索引）

- **release.md**：`prompts` 版本 `c4d93f90b042` → `f8e8e678f2a5`；测试表 Release+CTest 8/8 → 11/11（补 `home/popup/eudic`），新增一行 Python unittest 61 条；质量与性能行注明 4B Q4_K_M / Q6_K / Q8_0「已决定不做」、最新提示词 `f8e8e678f2a5` 未整卷重跑；已知限制第 1 条「缓存未接入」改为已接入查询链路（默认关闭、命中/写入/失效规则）且真实命中耗时未实测；第 3 条量化「未测」改为「已决定不测」；第 6 条「阅读来源」改为已有列但无录入入口。
- **decisions.md**：早期段落中与现状冲突的说法加了当时/现在区分——答案缓存「未启用」→ 已接入查询链路；「提示词模板未改，版本仍为 c4d93f90b042」→ 当时值 + 当前 `f8e8e678f2a5`；「当前原型没有独立的手动/节能模式」→ 已由 Phase 3 的 resident/eco/manual 补充；Phase 5「缓存接入语义验证留待后续」→ 已接入；「此决策未包含 Phase 3」→ 指向下文。
- **README.md**：文档索引新增 `验收单-给需求设计方.md`、`需求对照与剩余计划.md`、`ocr-support-plan.md`。
- 未动 `AGENTS.md`（外部未提交修改）与未跟踪的 `diagram/`。本次只改文档，无代码/测试变更；`git diff --check` 通过。

## 2026-12-16 · 兼容性矩阵补测（Firefox / Word / Chrome PDF / 悬停）+ 夹具

- **夹具**：新增 `tools/make_compat_fixtures.py`（PyMuPDF + python-docx + Pillow；本机当前没有 reportlab/pypdf，原 `make_documents.py` 未改）与 `tests/fixtures/compat/`：`reading.docx`、`reading-selectable.pdf`（可选文本、跨行整句、双栏）、`reading-scanned.pdf`（纯图片、无文本层，供 OCR 用）、`reading-scanned-page.png`。新增 `tests/test_compat_fixtures.py`（4 条）。
- **Word 取词修复**：初测 Word 16.0.20326.20468 能取到选区但 `verified=false`、before/after=0——Word Document TextPattern 的 enclosing element 是 Edit，被通用 Edit 规则当成输入框只取选区。`src/capture/automation.h` 新增 `selectionOnlyRange(foundEdit, provider, enclosing)`：仅 provider 非 Document 的 Edit（或 focused 本身是 Edit）按选区模式读；`automation.cpp` 的选区与悬停分支共用它。`tests/selection_tests.cpp` 增加 5 条断言（Document 的 Edit 外层放行、真 Edit / 非 Document provider 仍只取选区）。
- **探针**：`src/probe.cpp` 增加 `jsonEscape()`，选区/上下文输出改为 JSON 转义（含换行/引号），`fixture()` 先折叠换行空白再白名单匹配；仍只打印公开构造句子。截图/探针脚本放在被忽略的 `output/compat/`。
- **实测（`build\Release\ReaderProbe.exe --fixture`，全部 `focus=true`、`clipboard_unchanged=true`）**：
  - **Word**（COM `Range.Select()`，只读打开 `reading.docx`）：granted 69.81 ms（Full，before=62/after=197）、trying 58.04 ms、130% 缩放 trying 73.38 ms、跨行长句 59.22 ms（Sentence，选中带段末 `\r`）、两个 duck 64.03 / 58.00 ms（span 12..16 / 22..26），全部 issue=0、verified=true、rect=true。浮窗端到端（TEST_HOOK + 真实 llama-server）：`capture issue=0 ms=85`、`query tpl=word status=ok total_ms=931 first_ms=562 tokens=35`，浮窗显示 granted 四行（本句义「理所当然的」、用法、整句翻译）0.93 s + 词典区。
  - **Firefox 162.0.1 网页**（Marionette 独立配置，`selectSample()` DOM 选区）：duck×2、granted、for granted、跨行整句、引号短语、输入框 `charge`（仅选区）、密码框拦截（issue=3）、空选区（issue=1）均正常，22–69 ms；限制：窗口刚获焦点后的首次选区 UIA 返回 0 ranges（第二次起正常），`granted` 处 `rect=false`（UIA 不返回边界矩形）。
  - **Firefox 内置 PDF（pdf.js）**：`pdf=true` → `issue=11` 保守拦截，打开手动粘贴入口（与 Edge PDF 同规则），不计自动通过。
  - **Chrome 159 内置 PDF（CDP 真实双击/拖拽）**：duck×2、granted、跨行提案整句（mode=Sentence，含 `\r\n`）、左栏 `group`、右栏 `signal`、右栏两行拖选全部 issue=0 / verified=true / rect=true，30–58 ms，未串栏；跨行连字符拖拽少取句末句号，记限制。
  - **悬停取词（Edge 159 / Chrome 159 独立配置）**：新建浏览器未启用完整无障碍时第一次悬停返回「请先选中文字」，Chrome 不重启第 2 次起成功；带 `--force-renderer-accessibility` 首次即成功（Edge 37.97 ms、Chrome 49.31 ms），取到 `trying` 与前后句。
- **未测试/需负责人手动**：Drawboard PDF 6.94.5.0（启动时恢复了负责人私人文档标签页，未操作）、PDFgear（本机未安装）、多显示器 / 100/125/150% 缩放（本站仅单屏 100%，不改系统设置）、Rodel Reader（未找到安装）、实体键盘热键。
- **验证**：`.\scripts\build.ps1` CTest 11/11；`python -m unittest discover -s tests` 65 条通过（61 + 夹具 4）。
- **提交**：`4d77c96`（夹具）、本提交（Word 语境修复 + 探针 + 兼容性文档）。

## 2026-12-16 · OCR 阶段 A 预检（阻塞，未改代码）

- 本机检查：`Get-Command tesseract` 无、`C:\Program Files\Tesseract-OCR` 不存在、常见安装目录与 `D:\` 下无 `tesseract` 目录；未联网下载。
- 新增 `docs/ocr-benchmark.md`：记录预检结果、需负责人提供的 Tesseract 5.x x64 发行版 + `tessdata_fast/eng.traineddata` 及放置方式（`runtime\tesseract\`）、20 张构造样张对照方案与判定标准。阶段 A 的准确率/耗时均标为未实测；阶段 B/C/D 未开始。
- PowerShell 7 直接加载 `Windows.Media.Ocr.OcrEngine` WinRT 类型失败（`Unable to find type`），Windows OCR 对照待用 C#/C++/WinRT 小工具补做。
- `docs/需求对照与剩余计划.md` 顶部补充 2026-12-16 晚状态；本轮无代码/测试变更。

## 2026-12-16 · Drawboard PDF 手动补测（负责人操作）

- 负责人手动实测 Drawboard PDF 6.94.5.0：打开文档划词按快捷键后直接弹出「手动查询」表单，提示「无法读取选区，请手动粘贴。暂不支持图片和扫描件。」——自动取词不可用，现有 `Unsupported` 降级路径正常打开手动粘贴入口，未见错位选区、未调模型。已更新 `docs/compatibility.md` 的「Drawboard PDF」小节与支持矩阵行；不另加应用专属拦截规则。
- 版本说明：本轮探针与 Word 浮窗端到端均使用 `build\Release\`（`ReadingAssistant.exe` 19:43、`ReaderProbe.exe` 19:50 重建）；会话末尾误把旧 `dist\ReadingAssistant-0.1.0-win-x64\ReadingAssistant.exe`（17:27）拉起来当托盘实例，已确认当前运行的是 `build\Release\ReadingAssistant.exe`（20:02 启动），后续测试与托盘实例统一用 `build\Release\`，不碰 dist 旧包。

## 2026-12-16 晚 · 项目文件结构清理

- **删除的旧版本/生成物（共约 1.87 GB）**：`dist\`（17:27 构建的旧便携包 957 MB、zip 约 749 MB 与 sha256，早于当日 Word 语境修复等改动，需要时用 `scripts\package.ps1 -Zip` 重新生成）；`build\chrome-compat`、`build\edge-compat`（本轮浏览器测试配置）、`build\popup-shots-appdata`（截图脚本沙盒）、`output\`（本轮兼容性探针日志与截图）、各 `__pycache__` 目录。
- **删除的过时文档（git rm）**：`docs/新会话-后续开发提示词.md`（指向 `dc662e1` 的上一轮开工提示词，任务 1–2 已完成，内容与现状冲突；历史提交 `d0af690` 仍可查）。
- **同步的过时表述**：`docs/user-manual.md`（缓存已接入、量化不做、取词范围）、`docs/release.md`（已知限制 3/5）、`docs/hover-lookup.md`（悬停探针结果与 CTest 11/11）、`docs/验收单-给需求设计方.md`（提交号、Python 65 条、旧 dist 已清理、兼容性/OCR/文档漂移条目）、`docs/需求对照与剩余计划.md`（现状依据改为 CTest 11/11、Python 65 条）。
- **保留**：`build\` 的 CMake/MSVC 增量构建产物与 `Release\`（当前运行版本）、`docs\design-brief\` 与 `docs\design-brief.zip`（设计评审材料）、`diagram\`（未跟踪，负责人内容）、`.alma-snapshots\`、全部源码/测试/夹具/脚本。
- 验证：`python -m unittest discover -s tests` 65 条通过；无代码改动。

## 2026-12-16 晚 · AGENTS.md 增加同步与清理约定

- `AGENTS.md` 新增「同步与清理」两条：文档/配置/可运行产物随时与最新代码同步，过时包、临时产物、冲突旧文档直接清理或更新；本项目以纯 Agent 开发为主、人工只做最终体验审核，Git 可回滚，清理不必保守。

## 2026-12-16 晚 · 悬停取词热键（P1：鼠标停在词上按 hotkey 确认查词）

- **交互决定**：不做停顿自动弹窗；新增独立全局热键 `hoverHotkey`（默认 `ctrl+alt+h`，可改、留空禁用），鼠标停在任意英文文字上按该键才确认取词，避免自动弹窗打扰。
- **采集与控制器**：`Controller::beginHoverCapture(HWND source, POINT point)`；`Job::Type::HoverCapture` 在 worker 里只走 `captureHoverAt(source, point)`（UIA `RangeFromPoint`，即使页面有选区也不读选区），日志只记 `hover capture issue=<n> ms=<ms>`；失败投递现有 `UpdateKind::Capture` 走提示/手动降级，成功投递 `Begin`（带单词矩形锚点）并 `runQuery`。
- **配置与界面**：`Config::hoverHotkey`（旧配置缺省回落 `ctrl+alt+h`，空串禁用，非法值回落，解析时规范化）；`SettingsValues::hoverHotkey` + `validateSettings` 校验（留空禁用、非法报错、不能与主快捷键相同）；设置页快捷键卡片新增「悬停取词快捷键」输入行（留空即关闭）；`main.cpp` 注册第二个热键 `kHoverHotkeyId=2`，启动/恢复/暂停/设置保存/退出统一处理，注册失败只写日志与托盘提示，不影响主热键与启动；托盘菜单加提示行。
- **测试**：`settings_tests` 增补悬停热键校验与配置读写（默认、旧配置回落、空串禁用、非法回落、规范化、与主键冲突拒绝、loadConfig 回写不丢键）；`home_tests` 补文案；`.\scripts\build.ps1` CTest **11/11** 通过，Python 65 条通过。
- **实测（端到端）**：Chrome 独立配置打开 `tests/fixtures/reading.html`，点击页面取得焦点后把指针移到 `trying` 上，向宿主窗口投递 `WM_HOTKEY (id=2)` 模拟悬停热键：`app.log` 记录 `hover hotkey fired`、`hover capture issue=0 ms=19`、`query tpl=word status=ok total_ms=898 first_ms=581 tokens=29`；浮窗可见（343×544），显示 `trying /ˈtraɪɪŋ/`、本句义「令人烦恼的」、整句译文、优词/英汉词典区，0.53 s。再次触发同词命中缓存/快速返回。注意：测试需先真实点击页面让焦点进入文档（未点击时 UIA 焦点在浏览器外壳，悬停返回 issue=5）。
- **未验证**：真实实体键盘按 `Ctrl+Alt+H`（本机合成键不进前台窗口，需负责人手动按一次）；设置页新输入行的像素级布局未实机截图；OCR 兜底未开始。

## 2026-12-16 晚 · 悬停短语识别（P2：词典命中则扩为最长短语）

- **纯文本候选窗口（reading）**：`core/selection.*` 新增 `maxPhraseWords=4`、`phraseWindows()`、`phraseTokens()`（以被悬停词为锚，词数 4→2 降序，同长度按下标升序；只跨空格/制表符，遇标点/换行即断；连字符与撇号词算一个词）；`locate()` 增加可选 `modeOverride`（短语命中后强制 `Mode::Phrase`，避免 `as it is` 被判成 Sentence 丢词典区/朗读）。`Capture` 增加 `hover/leftClipped/rightClipped`（仅悬停路径置位，位置在 `fromPointRange`）。
- **词典命中（learning）**：`Lexicon::knows()`（加载时建键/词形哈希索引）、`EudicIndex::knows()`（normalizeKey + `SELECT 1 ... LIMIT 1` + 128 条小缓存，不动正文缓存）；新增 `src/dictionary/phrase.h|cpp`：`PhraseProbe{lexicon,eudic,hit}`、`phraseKeys()`、`phraseSpanAt()`——逐窗口生成候选键（原窗、被悬停词/末词有限屈折回落，每窗上限 8 键），先 lexicon 后 eudic，首个命中即返回，不编造省略号短语。
- **控制器接入**：`Controller` 延迟加载词典（`READING_ASSISTANT_DICTIONARY` 或 `%APPDATA%\ReadingAssistant\dictionary.json` + 欧路默认索引），仅当 `hover && mode==Word && level!=None` 才做短语探测；命中用 `locate(..., true, Mode::Phrase)` 重建 Selection，失败/未命中保留原单词快照；词典由 worker 线程独占，日志仍只有 issue/耗时。
- **测试**：新增 `tests/fixtures/dictionary-phrases.json` 与 `tests/phrase_tests.cpp`（67 项：最长优先、未命中回落、重复词对齐、`takes for granted` 屈折回落、词典缺席降级、窗口边界等）；`hover_tests` 42→53 项；`selection_tests` 补 `modeOverride=Phrase`；`learning_tests` 补 `knows`。`.\scripts\build.ps1` CTest **12/12**（新增 `phrase`），Python 65 条通过。
- **实测**：带 `READING_ASSISTANT_DICTIONARY=tests/fixtures/dictionary-phrases.json` 走悬停热键端到端，词典加载正常，`trying` 未命中短语回落单词：`hover capture issue=0 ms=31`、`query tpl=word ok 737 ms`。短语命中的界面端到端未单独跑（`reading.html` 的 `for granted` 所在第二段在自动化鼠标定位下悬停返回 issue=5，短语规则由 `phrase_tests` 覆盖）。
- **限制**：超过 4 词的短语不扩；逗号/换行处不跨；每窗最多 8 键，极端屈折组合可能漏命中；`Level::None`（Edit/截断窗口）不扩展；首次悬停需加载词典（一次 JSON 解析 + SQLite open，worker 线程）。

## 2026-12-16 晚 · 统一取词热键（悬停并入主快捷键）

- **决定**：默认不再占用第二个全局热键。`Config::hoverHotkey` 默认改为空（与主 `hotkey` 共用）；主热键流程：有选区先读选区 → 没有选区就悬停读取指针下单词及前后句（含词典短语扩展）→ 仍读不到走现有提示/手动表单，后续接 OCR 兜底。
- **兼容**：`hoverHotkey` 仍可在配置文件/设置页单独设置（只读指针、不读选区，不能与主键相同）；留空提示文案改为「与主取词快捷键共用」；`main.cpp` 空值时日志 `hover=disabled` 且不注册第二热键。当前本机配置 `%APPDATA%\ReadingAssistant\config.json` 的 `hoverHotkey` 已置空（`hotkey` 保持 `ctrl+q`）。
- **测试**：`settings_tests` / `home_tests` 更新默认值与提示文案断言；`.\scripts\build.ps1` CTest **12/12** 通过。已同步 `docs/hover-lookup.md`、`docs/user-manual.md`。

## 2026-12-16 晚 · OCR 兜底接入（Tesseract 5.4，主热键自动降级）

- **引擎决定与获取**：实测 Windows 自带 OCR 在本机（en-US）对构造扫描页 48 ms、逐字正确，但依赖系统语言包，不适合便携包「到哪都一样」；改为下载 UB Mannheim Tesseract 5.4.0.20240606 Windows x64 安装包（约 50 MB）并用 7-Zip 解包，不安装系统组件；最小运行时放到 `runtime\tesseract\`（`tesseract.exe` + 26 个依赖 DLL + `tessdata\eng.traineddata`，约 120 MB，`.gitignore` 已忽略）；`eng.traineddata` 为 tessdata_fast，SHA-256 `7d4322bd…`。构造扫描页命令行识别约 340 ms，文本全部正确。详见 `docs/ocr-benchmark.md` 与 `THIRD-PARTY-NOTICES.md`。
- **OCR 采集模块**：新增 `src/capture/ocr.h|cpp`：Tesseract 路径发现（环境变量 `READING_ASSISTANT_TESSERACT` → exe 旁 runtime → 仓库根 runtime → cwd）；以指针为中心裁约 900×220 物理像素并夹在工作区；BitBlt 抓屏 + 24 位 BMP（写 `%LOCALAPPDATA%\ReadingAssistant\tmp\ocr-*.bmp`，识别后必删）；CreateProcess 无窗口启动 tesseract（`stdout --tessdata-dir ... -l eng --psm 3 --oem 1 tsv`，8 秒超时强杀）；TSV 解析（level=5、conf 过滤、block/par/line/word 阅读顺序、词间单空格/行间 `\n`）；按指针位置选目标词（±6px 边界、最近词 ≤20px、低置信 <40 判失败）；`captureOcrAt` 用 `locate(..., surround=true)` 生成 Snapshot 并返回目标词屏幕矩形作锚点。
- **控制器接线**：`Controller::ocrFallback` 只在 Capture/HoverCapture 的 issue 为 Empty/Unsupported（不对 Protected/Switched 等）时尝试；日志 `ocr issue=<n> ms=<ms> words=<n>`，不写识别文字；成功则替换 Capture 并继续现有 `runQuery`（OCR 结果同样标记 `hover=true`，可走词典短语扩展）；失败保留原 issue 走手动查询。
- **测试**：新增 `tests/ocr_tests.cpp`（117 项：TSV 解析/阅读顺序/目标词选取/±容差/低置信/空值坏行、BMP 头与 4 字节对齐写盘、全黑检测、坐标对齐、真实 Tesseract 对 `reading-scanned-page.png` 冒烟）；CMake 新增 `ocr` 测试（CTest 13/13）。`.\scripts\build.ps1` 全绿。
- **端到端实测**：Chrome 独立配置打开含 `reading-scanned-page.png`（纯图片、无文本层）的页面，指针停在 `granted` 上，向宿主投递主热键 `WM_HOTKEY (id=1)`：日志 `capture issue=1 ms=217` → `ocr issue=0 ms=208 words=21`，浮窗弹出，标题识别为 `granted /ˈɡrɑːntɪd/`，音标/欧路词源词典/英汉大词典区正常显示。该次后续模型生成返回 `status=network`（并行环境服务波动），OCR 识别与查询触发已验证，模型成句待复测。
- **未完成**：`scripts/package.ps1` 的 `-TesseractDir` 打包选项与 `-VerifyDir` 校验、`docs/offline-acceptance.md` 扫描 PDF 条目、`docs/user-manual.md` OCR 使用说明待补；OCR 超时/黑屏/引擎缺失降级路径有单测，真实扫描 PDF 在 Edge/Chrome 内的 `granted`/双 `duck`/整句验收未跑。

## 2026-12-16 晚 · 悬停短语扩展端到端确认（Edge 真实页面 + 真实 llama-server）

- **自动化方法**：独立测试配置 `build\edge-hover-test` 启动 Edge（`--force-renderer-accessibility --remote-debugging-port=9344`）打开 `tests/fixtures/reading.html`；CDP 取第二段 `He took her silence for granted.` 中 `granted` 的页面坐标，把窗口移到固定位置后重新取 `screenX/screenY + getBoundingClientRect` 并 `SetCursorPos` 到词中央（确认前台为 Edge）；主程序用沙盒 `APPDATA/LOCALAPPDATA` + `READING_ASSISTANT_DICTIONARY=tests/fixtures/dictionary-phrases.json` + 真实 `llama-server` 启动，`READING_ASSISTANT_TEST_HOOK=1` 的 `ReadingAssistant.TestHook` 消息触发与主热键相同的 `triggerCapture` 路径（等价于无选区按 `Ctrl+Q`）。
- **探针**：`build\Release\ReaderProbe.exe --fixture` 返回 `issue=0 / verified=true / rect=true / focus=true / clipboard_unchanged=true`，`selected="granted"`，span [62,69)，`level=Full`，context 为前/本/后三句（`She found his attitude rather trying.\nHe took her silence for granted.\nShe saw him duck as a duck flew past.`），35.79 ms。
- **主程序端到端日志**：`hotkey fired` → `capture issue=0 ms=31` → `query tpl=phrase status=ok total_ms=361 first_ms=184 tokens=16`（第二次复跑 capture 30 ms / 358 ms）；截图核对浮窗标题为 `for granted`、模式选中「短语」、词典区显示 `phr.（认为是）理所当然`、整句 `He took her silence for granted.`、耗时 0.36 s。
- **结论**：此前 P2 报告的 issue=5 是自动化窗口未完成前台/焦点切换时的竞态，不是短语扩展逻辑问题；真实 Edge + 真实模型下最长短语命中、强制短语模式、词典区与语境均正常。朗读听读结果仍需负责人人工确认（本机未做听读验收）。

## 2026-12-16 晚 · 悬停取词边界加固（Chromium 冷启动重试 + 兼容矩阵补测）

- **修复**：`src/capture/automation.cpp` 的 `captureHoverAt` 在 Chromium 根窗口（`Chrome_WidgetWin_1`）上遇到 `Issue::Empty / Unsupported / Switched` 时 Sleep 150 ms 后重试一次 `inspectHover`（不常驻、不自动查询、不移动指针）；新增纯函数 `shouldRetryHover(issue, chromiumSource)`，非 Chromium 不重试，`Ok/Protected/UntrustedDocument/Multiple` 不重试。
- **复现与修后实测**：全新 Edge 测试配置不带 `--force-renderer-accessibility` 冷启动，第一次悬停 `granted` 修前 `issue=1` 74.82 ms、第二次 `issue=0` 41.33 ms；修后同条件第一次即 `issue=0 / verified=true / rect=true / selected="granted" / span [62,69)`，269.93 ms（含 150 ms 等待），后续 44.57/43.68 ms。
- **边界矩阵**（探针均 `focus=true / clipboard_unchanged=true`）：Edge/Chrome 有选区 `for granted` + 指针在 `trying` → 读选区（31.70/35.09 ms）；无选区悬停 `granted` → issue=0 前后句完整；空白 → issue=1（224.64/250.46 ms 含重试）；独立输入框 `charge` → 仅 `charge` level=None（25.26/30.79 ms）；密码框 → issue=3 拦截（22.08/18.92 ms）；图片页 → issue=1（195.30/198.05 ms）。Word 16.0：无选区悬停 `granted` issue=0 verified=true（85.75 ms），选区 `trying` 优先（39.50 ms），空白 issue=1（46.76 ms）。Firefox 162：悬停可取词但 UIA 文本无段落换行导致语境含整页（记限制）；选区优先（31.77 ms）；输入框悬停 issue=1 不取词；密码框 issue=3；空白 issue=1。
- **测试**：`hover_tests` 新增 12 项重试判定断言（53→63 项）；`.\scripts\build.ps1` CTest **12/12** 通过；Python unittest 65 条通过。
- **未验证**：实体键盘按主热键、多显示器/125%/150% 缩放、Firefox 图片悬停、Word 输入框/密码框/图片（文档无此类对象）；Firefox 整页语境未改。

## 2026-12-16 晚 · 结果缓存最大容量（config.json 上限 + 写入淘汰 + 主界面占用）

- **配置**：`Config` 新增 `cacheMaxEntries`（默认 5000 条）与 `cacheMaxBytes`（默认 50 MB = 52428800 字节），`parseConfigJson` 校验范围（条目 1..10000000 整数、字节 1024..1073741824 整数，非法回落默认），`serializeConfig` 写回；`Controller` 构造时把上限传给 `LearningStore::setCacheLimits`。
- **存储**：`LearningStore` 维护 `cacheMaxEntries_/cacheMaxBytes_`（默认 5000/50 MB）；`cachePut` 新答案超过整个字节上限时直接跳过（不写后立刻淘汰），写入后按最旧优先（向量尾部）同时按条数与答案 UTF-8 字节数淘汰；`setCacheLimits` 调小上限时立即裁剪；新增 `CacheUsage cacheUsage()` 返回条数/字节/上限；缓存键、命中/写入语义不变。
- **界面**：历史页顶部开关卡下方显示 `结果缓存：已存 N 条 · X KB（上限 M 条 · Y MB）`（`home::cacheUsageText`），刷新数据时更新。
- **测试**：`learning_tests` 新增容量/字节淘汰/单条超限/缩容/0 值钳制断言；`controller_tests` 验证 config 上限传入 store 且写入淘汰最旧；`settings_tests` 验证默认值/序列化/反序列化/非法值回落；`home_tests` 验证占用文案。`.\scripts\build.ps1` CTest **12/12** 通过，Python unittest 65 条通过。
- **未验证/限制**：主界面占用行未截图核对（布局无新增交互）；修改上限需重启程序生效（设置页不提供编辑，改 config.json）；按答案文本字节计占用，不含 SQLite 页开销。

## 2026-12-16 晚 · 生词本「阅读来源」手工输入

- **存储**：`LearningStore::updateSource(id, source)` 更新 `vocabulary.source` 并同步内存条目；`addVocabulary` 原有 source 字段与 CSV `source` 列不变；不自动读取窗口标题/剪贴板。
- **主界面**：生词本详情底部新增「来源」单行输入框（占位提示「可选，例如书名、文章或课程名」），与备注共用「保存备注」按钮一起保存；详情正文显示 `来源：…`；刷新/切换条目时同步加载；搜索过滤 `filterVocabulary` 同时匹配 source。
- **测试**：`learning_tests` 覆盖 updateSource 成功/缺失 id/重新打开后保留/CSV 含来源；`home_tests` 覆盖按来源搜索；`.\scripts\build.ps1` CTest **12/12** 通过，Python unittest 65 条通过。
- **未验证**：主界面来源输入框未截图核对（布局与备注框同高 30px，改动限于详情底部）；仅手工输入，不做自动来源识别。

## 2026-12-16 晚 · app.log 按大小轮转（1 MB / 保留 1 份）

- **实现**：`src/app/log.h|cpp` 新增 `rotateLogIfNeeded(path, maxBytes = 1 MB, keepBackups = 1)`：文件大小达到上限时，先删除最旧备份，再依次把 `.1` 往后挪（多份时），最后把当前文件改名为 `<path>.1`；`logEvent` 在追加前调用（默认 1 MB、保留 1 份 `app.log.1`）。日志格式与隐私内容不变。
- **测试**：`settings_tests` 新增轮转用例（不存在/未达阈值不动、达到阈值轮转、单份覆盖不累积、两份时顺延丢弃最旧、0 参数不动文件、`logEvent` 通过 `LOCALAPPDATA` 实际触发 1 MB 轮转）；`settings_tests` 目标补链接 `src/app/log.cpp`。`.\scripts\build.ps1` CTest **12/12** 通过，Python unittest 65 条通过。
- **未验证/限制**：真实长期运行到 1 MB 的轮转由测试临时目录覆盖，未在负责人实际日志上等待触发；并发写入仅主程序/测试单线程使用，未加文件锁。

## 2026-12-16 晚 · 托盘/窗口图标随 DPI 重载

- **实现**：`resources.*` 新增 `appIconSizeForDpi(dpi, smallIcon)`（`GetSystemMetricsForDpi(SM_CXSMICON/SM_CXICON)`，0 时回落 96 dpi 缩放）与 `nearestIconFrame(pixels)`（贴到 app.ico 九档 16/20/24/32/40/48/64/128/256，平局取小）；`main.cpp` 记录图标所有权与当前 `iconDpi`，新增 `reloadIconsForDpi(app, dpi)`：用 `LoadImageW(app.ico)` 按新尺寸重载，销毁旧的自有图标（不销毁 `IDI_APPLICATION` 共享图标），更新 `NOTIFYICONDATA.hIcon` 并 `NIM_MODIFY`，同步宿主窗口/主窗口的 `WM_SETICON` 与 `GCLP_HICON/GCLP_HICONSM`。宿主窗口处理 `WM_DPICHANGED`（HIWORD DPI）以及 `WM_DISPLAYCHANGE`/`WM_SETTINGCHANGE` 时按 `GetDpiForWindow` 检查重载（DPI 未变则无操作）。
- **测试**：`settings_tests` 覆盖九档最近帧、平局取小、96/120/144/192 dpi 的小图标/大图标尺寸与无效 DPI 回落；`tests/test_icon.py` 更新为断言 `appIconSizeForDpi`、`reloadIconsForDpi`、`WM_DPICHANGED/WM_DISPLAYCHANGE` 与新所有权字段；`.\scripts\build.ps1` CTest **12/12** 通过，Python unittest 65 条通过。
- **未验证**：本机仅单屏 1920×1080 100% 缩放，真实多显示器/125%/150% 缩放下托盘重载未实测（需负责人手动拖动托盘至另一屏或切换缩放后观察图标清晰度）；隐藏宿主窗口通常只停在主屏坐标 (0,0)，若托盘位于副屏且 DPI 不同，WM_DPICHANGED 可能不投递给宿主窗口，需后续按托盘所在屏幕/Shell 通知调整。

## 2026-12-16 深夜 · 真实环境收尾补测与文档同步

- **提交对应**：悬停短语扩展端到端记录 `2784e36`；悬停边界加固 `ac427eb`；缓存最大容量 `2d16b70`；生词本阅读来源 `b17c088`；app.log 轮转 `f7bd4ea`；托盘图标 DPI 重载 `458f07f`；本条文档同步为本次提交（`git log -1`）。
- **真实 llama-server 缓存命中**：沙盒 `APPDATA/LOCALAPPDATA` + `learning.db` 预置 `cacheEnabled=1` + Edge `reading.html` 悬停 `granted`（词典短语 `for granted`）两次触发：首次 `capture issue=0 ms=46` → `query cache=put` → `query tpl=phrase status=ok total_ms=408 first_ms=234 tokens=16`；第二次 `capture issue=0 ms=19` → `query cache=hit total_ms=0`（毫秒精度 <1 ms，≤50 ms 目标达成）。
- **当前提示词 140 条整卷重跑**：`python benchmarks\run.py --managed 4b --cases benchmarks\cases_phase4.json --split all --temperatures 0.2 --output output\phase4-4b-t02-rerun.json`，提示词 `f8e8e678f2a5`，140/140 条 `status=ok`（运行时 load 2728 ms）。运行期间本机另有 `llama-server` 共存，峰值显存 7801 MiB，本轮 total P50 575 / P95 1208 ms、first_body P50 99 / P95 197 ms 仅作该环境记录。助手按同一 must/allow/reject 逐条复核为 **138/140**：失败 `s03`（until 时间关系仍译反）与 `l01`（How thoughtful 对着空信封漏掉反讽，读成意外/惊讶）；上一版 `l02` 本次通过；其余六类全部达标。已更新 `benchmarks/phase4-review.json`（`4b-t02-all` 指向重跑报告）与 `docs/quality-report.md` 新增小节；标注为助手逐条复核、待负责人抽查，不冒称人工复核。
- **便携包冷启动复测**：用干净提交树 `scripts\package.ps1 -Zip` 重新生成 `dist\ReadingAssistant-0.1.0-win-x64`（47 文件约 957.4 MB，含包内 CUDA12 运行时，不含模型）；退出 LM Studio（无 lmstudio/无遗留 llama-server）后在临时空 `APPDATA`/`LOCALAPPDATA` 运行包内 `configure.ps1 -ModelPath <Qwen3.5-4B-Q5_K_M.gguf>`，启动包内 `ReadingAssistant.exe`：进程启动→日志 `runtime ready` **2738 ms**（`load_ms=2516`，`start version=0.1 hotkey=ctrl+alt+q`），进程存活；退出后无包内 `llama-server` 残留；同一沙盒包内 `ReaderAsk.exe --text "She found his attitude rather [trying]." --mode word` 冷查询墙钟 **3630 ms**（加载 2554 ms + 查询 544 ms，29 tokens，status=ok）。未物理断网、模型仍在包外、本机仍装有 LM Studio，已在 `offline-acceptance.md` 明确。
- **空闲 GPU 采样**：`nvidia-smi --query-gpu=utilization.gpu,memory.used --format=csv,noheader,nounits`，2 s × 6 次；包内主程序加载模型后空闲：`2/4428, 2/4428, 12/4428, 14/4428, 13/4428, 20/4428`；随后桌面基线（无助手/无 llama-server）：`12/1083, 19/1082, 19/1083, 13/1083, 14/1083, 16/1082`；整卡利用率与桌面其他程序重叠，不能单独归因，已记录方式与数值到 `benchmark-results.md`。
- **文档同步**：`docs/benchmark-results.md`、`docs/quality-report.md`、`docs/release.md`、`docs/user-manual.md`、`docs/offline-acceptance.md`、`docs/验收单-给需求设计方.md`、`docs/需求对照与剩余计划.md`、`README.md`（测试清单补 `ocr`）、`benchmarks/phase4-review.json`、`docs/progress.md`；保留 OCR 聊天提交的 `docs/ocr-benchmark.md` 与 `docs/progress.md` OCR 记录，未改动其源码。合并后主树 `.\scripts\build.ps1` CTest **13/13**（含 OCR 项），`python -m unittest discover -s tests` **65 条**全绿。
- **待负责人手动**：实体键盘按 `Ctrl+Q`；多显示器与 125%/150% 缩放（含托盘图标重载）；PDFgear；Rodel Reader 悬停；物理断网完整验收表；朗读听读（点击朗读 + 一查词就朗读）；负责人抽查本轮 140 条重跑复核记录（`output/phase4-4b-t02-rerun.json`）。
- **最终便携包**：最新主树（含 OCR 提交）在干净工作树重新构建打包并 `-VerifyDir` 校验通过：`dist\ReadingAssistant-0.1.0-win-x64`（47 个文件，957.5 MB）与 `dist\ReadingAssistant-0.1.0-win-x64.zip`（749,149,115 字节，SHA-256 `8f7cd095b4f22b76f047a31d69922431effc7f84bd8520625a9ea657a66b84da`）；工作树复验 CTest **13/13**、Python unittest **65 条**全绿。

## 2026-12-16 深夜 · 英式/美式音标 + 高质量离线语音（Piper）+ 生词本可点读

- **需求**（用户原话）：「音标和读音要有英式和美式 / 现在的语音太差了，找个质量高一点的 / 还有在图形界面中也要能读」，附生词本 detail 截图（旧音标是两本书合并的一条 `/ɪnˈdeləbl/ /ɪnˌdelɪˈbɪlətɪ/`，只有标题行一个 SAPI 喇叭）。
- **导入工具（英/美音标）**：`tools/import_eudic_dicts.py` 新增可选第三本 `phonetic`（文件名含 `oaldpe` / `牛津高阶`，本机为 112.9 MB 的 OALDPE），`extract_phonetic_pair()` 从 `<div class="phons_br">` / `<div class="phons_n_am">`（兼容 `phons_am`）各取**第一个**块的 `<span class="phon">`（忽略词条后半段动词变位表的读音）；`import_phonetics()` 每个 `norm` 取第一条，同形词只补空缺侧；索引 schema 2 新增可选 `phonetics(norm, headword, uk, us, title)` 表，不升 schema 版本，旧索引照常可读。本机重建：etymology 26,557 / comprehensive 223,804 / phonetic **59,105** 条（`schedule` 英 `/ˈʃedjuːl/` 美 `/ˈskedʒuːl/`，`grant` 英 `/ɡrɑːnt/` 美 `/ɡrænt/`，`indelible` 两侧 `/ɪnˈdeləbl/`）。
- **C++ 词典层**：`dictionary/eudic.h|cpp` 新增 `PhoneticPair`、`EudicIndex::phonetics()`（沿用屈折候选 + 64 条缓存；没有 `phonetics` 表或已关闭时返回未命中）与 `splitIpaPair()`（英汉大词典用 `;` 分英/美，单条两侧相同；旧生词本里 `/a/ /b/` 这类合并串只取第一组）。
- **浮窗**：标题行只留所选文字 + 关闭；下面新增固定高度的发音行（仅单词/短语模式）：`英 /…/ 🔊` 与 `美 /…/ 🔊` 两个整块可点 chip（音标先省略号，`英/美` 与喇叭不挤掉；朗读中标签变主题绿、喇叭变停止方块）；点同一口音停、点另一口音直接换。`CmdSpeak` 拆成 `CmdSpeakUk/CmdSpeakUs`；默认高度 420×304→**420×336**、最小 340×220→**340×252**（`config.h` 与 popup 注释、截图脚本同步）。`refreshDictionary()` 按 牛津高阶 `phonetics` → 英汉大词典 IPA（`splitIpaPair`）→ `dictionary.json` 的顺序拿英/美音标。
- **语音引擎**：`app/speech.h|cpp` 新增 `Accent{Uk,Us}`，`Backend::speak(text, voice, accent)`。`bestBackend()` 优先 `piperBackend()`：`piperDir()` 顺序为 `READING_ASSISTANT_PIPER_DIR` → exe 旁 `runtime\piper`（向上找 4 级，兼容 build\Release）→ cwd\runtime\piper，要求 `piper.exe` + `en_GB-*.onnx` + `en_US-*.onnx`；`PiperBackend` 在自带线程上建管道喂 UTF-8 文本给 `piper.exe --model … --output_file …`（15 s 超时、stop() 可 TerminateProcess），WAV 存 `%LOCALAPPDATA%\ReadingAssistant\tts\<hash>.wav` 复用（>400 个清最旧），`PlaySoundW` 异步播放并按 WAV 头时长等待；缺失时回落 SAPI（按口音评分选音，仍可写 `voice` 指定语音名）。`config.json` 新增 `"accent": "us" | "uk"`（默认 us，`loadReadAloud` 一并读出，给「一查词就朗读」）。
- **主界面生词本**：`HomeWindow` 创建 `speech::bestBackend()`，详情顶部把旧音标行换成 `英 /…/ 🔊  美 /…/ 🔊` 两个可点 chip（`CmdSpeakVocabUk/Us`）；切换/删除条目、隐藏窗口即停读；旧条目只有 `ipa` 列时按 `splitIpaPair` 拆分显示。`learning.db` 的 `vocabulary` 表新增 `ipaUk/ipaUs` 列（`openDatabase` 用 `PRAGMA table_info` 检测后原地 `ALTER TABLE` 迁移旧库），CSV 新增 `ipa_uk,ipa_us` 两列（`ipa` 保留）。`Popup::saveVocabulary()` 同时写入英/美音标。
- **运行时与打包**：`runtime\piper\` 从 rhasspy/piper `2023.11.14-2` Windows 包安装 + `en_GB-cori-high`（108.9 MB）/ `en_US-lessac-high`（108.6 MB）两个 22 kHz 高音质音色（共 254.6 MB，`.gitignore` 已忽略 `runtime/`）；`scripts/package.ps1` 新增随包复制 `runtime\piper\` 并在 README.txt/manifest 写 `piperBundled`；`THIRD-PARTY-NOTICES.md` 新增语音组件段（Piper MIT / espeak-ng GPL-3.0 / ONNX Runtime MIT / 两个音色模型卡与 SHA-256）。
- **测试**：`tests/speech_tests.cpp` 新增 CTest `speech`（口音解析、piperDir 发现、真实 Piper 合成英式/美式各一 WAV 到沙盒缓存并校验文件数、缓存命中后 stop<400 ms）；`eudic_tests` 新增 `phonetics()`（含屈折 `granted`、缺失词、关闭后）与 `splitIpaPair()`（`;` 拆分、单条、无斜杠、旧合并串）；`popup_tests` 改测 英/美双 chip 几何、句子模式无发音行、无词典仍可读、两 accent 点击/停止/切换、自动朗读口音；`learning_tests` 测 ipaUk/ipaUs 往返与 CSV；`settings_tests` 测 `accent` 解析/序列化与新旧默认尺寸；`test_eudic_import.py` 新增 4 条（音标对抽取、变位表忽略、phonetics 表导入）。`.\\scripts\\build.ps1` CTest **14/14** 全绿；Python unittest **70 条**全绿。
- **实机验证**（沙盒 `APPDATA` 拷贝真实 `learning.db` 旧 schema + 新索引 + `READING_ASSISTANT_TEST_HOOK=1`）：浮窗 `contribution` 截图显示 `英 /ˌkɒntrɪˈbjuːʃn/ 🔊 美 /ˌkɑːntrɪˈbjuːʃn/ 🔊`（证据图 `docs/design-brief/images/round2/popup-pronunciation-uk-us.png`）；生词本旧库自动迁移后 `indelible` 显示 `英 /ɪnˈdeləbl/ 🔊 美 /ɪnˈdeləbl/ 🔊`（`home-vocabulary-pronunciation.png`）；向生词本 英 chip 发 `WM_LBUTTONDOWN/UP` 后沙盒 `tts\4e99dd8dad9879bc.wav` 出现（英式 indelible 哈希，与 speech 用例一致），对 `dist\...\ReadingAssistant.exe` 重跑同样生成 WAV，证明打包版也能发现包内 `runtime\piper`。新索引已替换 `%APPDATA%\ReadingAssistant\eudic-dicts.db`（136.6 MB）。
- **便携包**：`scripts\package.ps1 -SkipBuild -Zip` 重打 `dist\ReadingAssistant-0.1.0-win-x64`（412 个文件，1212.2 MB，piperBundled=true）与 zip（982,902,317 字节，SHA-256 `b179a67f361df8e3dac67484d1ee4e69fc8606870b03e3f89c1dfd0bc396024d`），`-VerifyDir` 通过。
- **未验证 / 限制**：真实扬声器听感与音量待负责人戴耳机确认（自动化只验证 WAV 生成、缓存与播放调用）；SAPI 回落没有英式专用音色；音标表只覆盖牛津高阶 59,105 个词头，词形靠屈折候选回落，未命中用英汉大词典单音标拆英/美；TTS 缓存以文件数（400）自动清理，没有显式大小上限与 UI 开关；英/美音标未对整表逐条人工核对（抽查 schedule/grant/indelible/either/contribution/trying/unbelievable）。

## 2026-12-16 晚 · 快捷键支持鼠标中键（ctrl+mbutton）

- **需求**（用户原话）：「我要绑ctrl+鼠标中键」，附设置页截图（取词快捷键当时为 ctrl+q）。
- **解析与格式化**：`parseHotkey`/`formatHotkey` 新增 `mbutton`（备用别名 `middle`）→ `VK_MBUTTON`，规范形式 `ctrl+mbutton`；仍要求至少一个修饰键，`mbutton` 单键被拒绝。设置页示例提示增加 `ctrl+mbutton`，`hotkeyDisplay` 显示为 `Ctrl + 鼠标中键`，格式无效提示同步给出示例。
- **全局注册**：`RegisterHotKey` 不支持鼠标键，`main.cpp` 新增 `WH_MOUSE_LL` 低级鼠标钩子（`App::mouseHook`）：仅在取词/悬停取词配置了 `VK_MBUTTON` 时安装，两者都改用键盘快捷键后立即 `UnhookWindowsHookEx`；钩子在 `WM_MBUTTONDOWN` 时用 `GetAsyncKeyState` 取修饰键状态并与配置精确比较（多按或少按修饰键都不触发），命中后 `PostMessage(WM_APP+12)` 到宿主窗口，走与 `WM_HOTKEY` 相同的 `triggerCapture`/`triggerHoverCapture` 路径，并吞掉这次中键事件，避免底层程序同时响应（新标签打开、自动滚动等）。取词与悬停取词均可填鼠标组合；退出/暂停/恢复/改键路径按 `isMouseHotkeyVk` 区分 `RegisterHotKey` 与钩子。测试实例隔离：`READING_ASSISTANT_TEST_HOOK=1` 使用独立单实例互斥体（`Local\ReadingAssistant.SingleInstance.Test`），可与正式实例并行做自动化验证。
- **测试**：`settings_tests` 新增 `ctrl+mbutton`/`Ctrl + Middle`/`ctrl+alt+mbutton` 解析、无修饰键与未知键拒绝、`formatHotkey` 往返、`validateSettings` 两字段接受与同组合冲突（含中键与 `Middle` 混写）、`config.json` 主/悬停往返；`home_tests` 新增 `hotkeyDisplay` 鼠标中键显示。`.\scripts\build.ps1 -BuildDir build-hotkey` CTest **14/14** 全绿；Python unittest **70 条**全绿。
- **实机验证**：沙盒 `APPDATA` + `READING_ASSISTANT_TEST_HOOK=1` 启动新编译的 `ReadingAssistant.exe`，配置 `hotkey=ctrl+mbutton` / `hoverHotkey=ctrl+mbutton`（分两次），用 `keybd_event`+`mouse_event` 注入 Ctrl+中键：日志依次出现 `mouse hook=installed`、`start version=0.1 hotkey=ctrl+mbutton`、`hotkey fired`（以及悬停组合的 `start hover=active ctrl+mbutton`、`hover hotkey fired`），随后进入正常取词流程（测试桌面无选区，`capture issue=1`）。已把 `%APPDATA%\ReadingAssistant\config.json` 的 `hotkey` 设为 `ctrl+mbutton` 并重启实例。
- **未验证 / 限制**：真实鼠标硬件按 Ctrl+中键与在 Edge/Word 里实际划词取词的完整链路需负责人实机确认（自动化注入事件经过的是同一条钩子路径）；中键被吞掉只针对配置的组合，其它中键操作原样放行；仅支持中键，不支持左右键/侧键；若其它程序也装低级鼠标钩子，钩子链顺延由 `CallNextHookEx` 处理。

## 2026-12-17 · 阶段 1：迷你查词热键 + 统一取词 + 新配置字段

- **需求**：`docs/迷你查词与查词计划.md` 已确认，计划分 6 阶段；本轮只做阶段 1（热键与统一取词 + 配置字段），迷你查词窗口本体留给阶段 2。
- **config.json 新字段**（`src/app/config.h|cpp`）：`miniHotkey`（默认 `ctrl+m`；缺键回落默认值，空串/纯空白视为关闭并保持为空，非法值回落默认，`parseHotkey` 校验 + `formatHotkey` 规范化，支持 `ctrl+mbutton`）、`miniWidth`（默认 470，范围 320–4000）、`miniHeight`（默认 460，范围 200–3000）；`parseConfigJson` / `serializeConfig` 全覆盖，本轮只读写、不参与布局。
- **统一取词热键语义**：取词快捷键（默认 `ctrl+alt+q`，本机当前配置 `ctrl+mbutton`）一条键三段落 —— ① 前台窗口有非空选区 → 划词（`classify` 出 单词 / 短语 / 句子）；② 无选区 → 指针悬停取词（含 `expandHoverPhrase` 词典短语扩展）；③ 都取不到 → OCR 兜底。`Controller` 的 Capture job 新增日志 `capture path=selection|hover|ocr mode=word|phrase|sentence`（`src/capture/automation.h` 的 `Capture` 新增 `ocr` 标记，OCR 兜底时置位），便于真机按 单词/短语/句子 核对。
- **悬停热键与主热键相同 = 一个键**：`validateSettings` 不再拒绝 `hoverHotkey == hotkey`；`main.cpp` 新增 `hoverHotkeyMerged()`，相同组合时 `restoreHoverHotkey` 只记 `hover=merged`、不再注册第二个热键（`mouseHookProc` 里主热键分支先命中，第二个分支永远不会单独触发），托盘菜单提示行显示「（与取词键相同）」；设置页悬停行右侧显示「与取词键相同，已合并」（`home::hoverHotkeyMergeNote`）；`hoverHotkey` 与主键不同的配置维持原有独立悬停热键。
- **迷你查词热键**：`kMiniHotkeyId=3`，`registerMiniHotkeyVk` / `applyMiniHotkey` / `restoreMiniHotkey`，键盘走 `RegisterHotKey`，鼠标组合复用 `isMouseHotkeyVk` + `WH_MOUSE_LL`（`maybeReleaseMouseHook` 的 needed 判断已含 mini）；`WM_HOTKEY`/`kMouseHotkeyMessage` 命中后 `triggerMiniLookup` → `Popup::openMini()`（当前壳子转 `openManual`，已留 `TODO(stage 2)` 注释）；启动注册失败只弹一次托盘气泡，不影响主热键；「暂停取词」不释放迷你热键（取消暂停、`WM_POWERBROADCAST` 恢复 `refreshAfterResume` 的暂停与非暂停两条分支都会重注册）；托盘菜单「手动查询…」→「迷你查词…」（概览页同名按钮同步），冲突提示文案一并改名。
- **设置页**：`SettingsValues` 新增 `miniHotkey`，`validateSettings` 新重载校验并规范化（留空=关闭；与取词键重复报「迷你查词快捷键与取词快捷键重复…」，与悬停键重复点名悬停键）；`applySettings` 先注册迷你热键再写盘，被占用时回滚主热键与旧迷你热键并返回「…已被其他程序占用，未保存」，写盘失败同样回滚。快捷键卡片新增第三行「迷你查词快捷键」（`kEditMini`/`editMini_`/`rMini_`/`showMini_`，占位「默认 ctrl+m，留空关闭」），卡片高度 168→210，示例文案改为 `ctrl+alt+q、win+space、ctrl+m、ctrl+mbutton`（单行不换行）。
- **测试**：`settings_tests` 新增迷你热键块（默认/规范化/留空/非法/与主键及悬停键冲突/三键并存；两个旧重载把 mini 视为关闭）、`miniHotkey`+`miniWidth`+`miniHeight` 的 config 块（缺键默认、空串关闭、非法回落、边界值、往返、与 popup 尺寸键互不影响）与 `saveConfig/loadConfig` 回写块；原「悬停==主」冲突断言改为接受并规范化；`home_tests` 新增 `hoverHotkeyMergeNote`、`miniHotkeyLabel/miniHotkeyHint`；`test_repository.py` 新增 `test_mini_lookup_hotkey_wiring`（配置键、`kMiniHotkeyId`、`openMini`、`capture path=`、托盘文案已改名、「手动查询…」不再出现）。`.\scripts\build.ps1` CTest **14/14** 全绿（selection / app / hover / settings / runtime / controller / project / learning / home / popup / eudic / speech / phrase / ocr），Python unittest **71 条**全绿。
- **沙盒实测**（沙盒 `APPDATA` + `READING_ASSISTANT_TEST_HOOK=1`，`lifecycle=manual`）：配置 `hotkey=ctrl+mbutton`、`hoverHotkey=ctrl+mbutton`、`miniHotkey=ctrl+m` → 日志 `mouse hook=installed` / `start hover=merged ctrl+mbutton` / `start mini=active ctrl+m` / `start version=0.1 hotkey=ctrl+mbutton mini=ctrl+m`，注入 Ctrl+中键得到 `hotkey fired`，注入 Ctrl+M 得到 `mini hotkey fired`；记事本里 Ctrl+A 选整句再按 Ctrl+中键得到 `capture issue=0` + `capture path=selection mode=sentence`（一句话确认 单词/短语/句子 分类经统一热键可达）；换成 `hoverHotkey=ctrl+alt+h`、`miniHotkey=""` 后日志为 `start hover=active ctrl+alt+h` / `start mini=disabled` / 启动行 `mini=off`，Ctrl+M 不再触发；设置页截图（`scripts\home_shots.ps1` 与合并态沙盒）确认三行热键卡片不裁切、合并提示以主题绿显示、示例文案单行。
- **未验证 / 限制**：记事本 11 里按合成坐标的悬停取词仍返回 `capture issue=1`（同一位置改用独立悬停热键 `ctrl+alt+h` 复现同样结果，OCR 也是 `issue=1 words=19`，属既有环境/坐标限制，非本轮回归）；Edge / Chrome / PDFgear / Word 里划词 单词·短语·句子 + `ctrl+mbutton` 的完整真机链路待负责人手测；迷你查词窗口本体（单行输入 + 结果同窗、呼出时带入选区）仍是阶段 2，`openMini()` 目前打开旧的手动查询表单；`miniWidth/miniHeight` 只做读写，位置/大小逻辑在阶段 2；`scripts\home_shots.ps1` 里「展开高级 / 切运行模式」的点击坐标在卡片加高后偏差 42px（改动前就已与实际布局不符），留待重新出图时统一校正。

## 2026-12-17 · 阶段 2：迷你查词窗口（输入/结果同窗，替换旧手动查询表单）

- **需求**：`docs/迷你查词与查词计划.md` A 节 + 已确认决策；用户给的欧路截图（标题行「迷你查词」+ ⚙ ✎ ☆ 固定 ✕，下一行输入框 + 放大镜）作为布局参照。
- **`Popup` 改为迷你形态（`src/app/popup.h|cpp`）**：新增 `miniMode_`（窗口当前是迷你形态）、`Screen::Mini`（输入态，取代原 `Screen::Manual`）与 `miniContextOpen_`（原句框展开）；浮窗结果态与迷你结果态共用同一套 `computeLayout` / `paintResult`，迷你形态只是在最上面多画一段「头部」（新 `layoutMiniHead` / `drawMiniHead`）。
  - 标题行：左「迷你查词」（`fontHeading_`），右侧五个自绘图标按钮（`drawGear/drawPencil/drawStar/drawPin/drawSearch/drawCaret`，全 GDI 手绘，不依赖字形回退）→ 新命令 `CmdMiniSettings(22)` / `CmdMiniPaste(23)` / `CmdMiniSave(30)` / `CmdMiniPin(31)` / `CmdMiniClose(32)`，hover / pressed 有底色反馈，命中矩形都进 `Layout::hits`（probe 可见）；收藏星在没有结果时置灰、存进生词本后填充变色；固定复用 `pinned_`。
  - 输入行：单行 `editTarget_` + 放大镜（`CmdRun`）；下面「▸ 原句 / 上下文」折叠成一个 28px 小按钮（`CmdContextToggle(24)`），默认收起，`fillInput()` 收到整句时自动展开，复用 `editContext_`。
  - 提交：Enter / 放大镜 → `runManual()`（原来的 `manual()` 校验逻辑，空/过长照旧在输入行下方提示）→ `controller_->beginSnapshot()` → **同一个窗口**下半部切成现有结果区（发音行、模式 chips、AI 正文 + 词典区、meta、底栏 固定/⋯/复制/收藏）；输入行留在顶部，改字再 Enter 就查下一个词，窗口不关不重开（迷你结果态的字标题行不再画第二个 ✕，关闭只在头部）。
  - 空输入态：一行「输入单词、短语或句子」+ 本次运行内最近查词（`recent_`，最多 5 条，`CmdRecent0(25)..+4` 命中，点一下 `fillInput` + `runManual` 再查；只存内存）。输入行有字时这行提示隐藏（位置保留，不跳动）。
  - 输入法安全：`editProc` 里 `imeComposing(h)`（`GetKeyState(VK_PROCESSKEY)` 或 `ImmGetCompositionStringW(GCS_COMPSTR)` 非空）→ 纯函数 `Popup::miniSubmitKey(vk, ctrl, oneLine, composing)` 直接放行给 IME，组词时按 Enter 只选候选词；`WM_CHAR 13` 在单行输入行被吞掉（避免响声）。`Esc` 在输入态（EDIT 子类 + 窗口 `WM_KEYDOWN`）与结果态都关窗。
  - 窗口行为：迷你窗口 `WM_MOUSEACTIVATE` 返回 `MA_ACTIVATE`、`SetForegroundWindow` + `SetFocus(editTarget_)`，拿键盘焦点；`feedLeave()` 只在「非迷你结果态」启用鼠标离开自动收起，`onForegroundChanged` 与 `WM_ACTIVATE(WA_INACTIVE)` 对迷你形态直接返回 → 迷你窗口只有 `Esc` / `✕` / 再按一次热键才关。
- **划词带入（`MiniPrefill`）**：`Controller` 新增 `Job::Type::MiniPrefill` + `UpdateKind::MiniPrefill` + `beginMiniPrefill(HWND)`；worker 用新 `captureSelection()`（`src/capture/automation.{h,cpp}`，与 `capture()` 同一实现，`hoverFallback=false`：只读选区，不回落指针、不 OCR）读选区，只回传 `selected/context`+`issue`，**不发起查询**，日志 `mini prefill issue=<n> ms=<ms>`（不写正文）。`main.cpp` 的 `triggerMiniLookup`：迷你可见时再按一次 = 关闭（toggle）；否则 `popup->openMini(prefill)` + `beginMiniPrefill(前台窗口)`。**关键顺序**：写权限/焦点必须在读取之后 —— `openMini(true)` 先用 `SW_SHOWNOACTIVATE` 显示窗口、不抢键盘，收到 `MiniPrefill`（或 300 ms 兜底定时器 `kMiniFocusTimer`）再 `takeMiniFocus()`，否则窗口一抢焦点 `GetFocusedElement()` 就变成自己的 EDIT、读不到选区（实测复现：先开窗再读 → `issue=1`；改为延迟取焦点 → `issue=0`）。Popup 只在输入行为空且 `issue==Ok` 时填入，并只在 context 确实比选区长时展开原句框；读不到选区就静默保持空输入态。
- **尺寸与位置**：迷你窗口用 `miniWidth/miniHeight`（默认 470×460，下限改为 `kMiniWidthMin=340` / `kMiniHeightMin=380` ——380 = 头部 + 单词结果全部固定行的最小值，实测该布局需要 369 逻辑像素），`Popup` 用 `sizeW_/sizeH_` 存「当前形态」的尺寸、另一形态的尺寸停在 `otherSizeW_/otherSizeH_`，`setMiniMode()` 交换 → 拖迷你窗口只写 `miniWidth/miniHeight`，拖浮窗只写 `popupWidth/popupHeight`，互不覆盖（`saveCurrentSize()` / `new saveMiniSize/loadMiniSize` / `adoptPopupSize` 现在同时采纳两对键，设置页保存也不会把拖过的迷你尺寸冲掉）。`applySize`/`fitToWorkArea`/`resizeEdgeAt`/`drawResizeGrip` 都按形态取上下限；位置仍 `placeNearCursor()` 靠鼠标、夹进工作区、不记位置。
- **入口与文案**：`openManual` 保留为入口、行为等同 `openMini`（带 hint），`Issue::Unsupported` / `UntrustedDocument` 自动弹出的就是这个输入态；`openMini` / 托盘「迷你查词…」/ 概览页按钮 / `hooks.openManual` / `ⓘ WM_HOTKEY(3)` 全部走迷你窗口；头部 ⚙ 走新回调 `setSettingsOpener`（`main.cpp` 接 `showHome(app, HomeSection::Settings)`）；浮窗 ⋯ 菜单里的「手动查询」改名「迷你查词」。
- **两个真机里发现并修掉的界面问题**：（1）`fillInput` 若在 EDIT 还是创建时的 10×10 尺寸时写入文字并置光标，单行框会把自己滚到光标处，控件长大之后这个左偏移保留，文字被滚到字段左边看不见（截图里只剩闪烁的光标）——改成 `fillInput` 先跑一次布局 + `syncEditVisibility` 再写文字，并在 `syncEditVisibility` 里补 `EM_SCROLLCARET`；（2）父窗口用整幅内存位图 BitBlt，创建样式补上 `WS_CLIPCHILDREN`，避免把子 EDIT 的画面盖掉。
- **测试**：`tests/popup_tests.cpp`（**816 项**，原 666+）：旧手动表单断言全部改写为迷你查词探针 —— 标题行 5 个工具按钮的命中/顺序/底部对齐/收藏置灰、输入行与放大镜几何、原句框默认收起与自动展开、提示行把内容下推但不移动输入行、`testInject(13)` 空输入态（提示行 + 5 条最近查词 + 无结果行/无 chips）、`testRememberLookup` 去重与最多 5 条、`testSetAnswer` 后仍是迷你形态且输入行/放大镜矩形不变、结果区 5 个 chips 与 4 个底栏槽仍在、字标题行没有第二个 ✕、迷你最小尺寸（五个图标都装得下、340×380 下单词结果不溢出）、超屏尺寸夹回、迷你尺寸与浮窗尺寸互不串、鼠标离开对迷你结果态无效、`miniSubmitKey` 全组合（含 `VK_PROCESSKEY`/组词中）。`tests/settings_tests.cpp`：`kMiniWidthMin==340 && kMiniHeightMin==380` 边界、`loadMiniSize/saveMiniSize` 与 `popupWidth/popupHeight` 双向互不覆盖、越界拒绝、`adoptPopupSize` 采纳两对键、旧配置无键回落。`tests/controller_tests.cpp`：`beginMiniPrefill(nullptr)` 只写 `mini prefill issue=`、不产生 `query tpl=`、不加载模型。`tests/test_repository.py` 新增 `test_mini_window_stage2_wiring`（`miniMode_`/`CmdMiniSettings`/`layoutMiniHead`/`imeComposing`/`MiniPrefill`/`captureSelection`/「手动查询」不再出现等）；`tests/test_phase5.py` 的菜单文案断言改名。`.\scripts\build.ps1` CTest **14/14** 全绿，`python -m unittest discover -s tests` **72 条**全绿（原 71 + `test_mini_window_stage2_wiring`）。
- **真机 E2E**（新 `scripts/mini_shots.ps1`，`pwsh -STA -File scripts\mini_shots.ps1 [-NoModel] [-Prefill]`；沙盒 `APPDATA`+`LOCALAPPDATA`、`READING_ASSISTANT_TEST_HOOK=1`、真实 `llama-server` + Qwen3.5-4B Q5_K_M）：① 投递 `WM_HOTKEY(id=3)` → 日志 `mini hotkey fired`，窗口 470×460 出现在指针 (720,420) 旁的 (734,438)，输入行 EDIT 402×34；② `WM_SETTEXT trying` + `WM_KEYDOWN VK_RETURN` → `mini lookup mode=word` → `query tpl=ambiguous status=ok total_ms=237 first_ms=174 tokens=6`，截图见结果区在同一窗口；③ 同一窗口再输入 `granted` + Enter → `query tpl=ambiguous status=ok total_ms=249`，**输入行仍在、没有重开窗**；④ 再投 `WM_HOTKEY(3)` → `mini hotkey closed`，窗口隐藏（toggle）；⑤ 再次热键重开 → 空输入态显示最近查词 `granted` / `trying`；⑥ **真实按键冒烟**：`keybd_event` 合成 Ctrl+M（走 `RegisterHotKey`）→ `mini hotkey fired` + `mini hotkey closed`，窗口随之关闭；⑦ `-Prefill`：WinForms 文本框选中 `trying` 并置前台，投 `WM_HOTKEY(3)` → `mini prefill issue=0 ms=35`，输入行 `WM_GETTEXT` 得 `trying`（窗口延迟到读取完成后才拿焦点）；⑧ 沙盒 `config.json` 同时含 `miniWidth/miniHeight` 与 `popupWidth/popupHeight`。截图（新文件，未覆盖旧图）：`docs/design-brief/images/round2/mini-empty.png`（空输入态）、`mini-result.png`（输入行 + 结果同窗）、`mini-result-2.png`（同窗查第二个词）、`mini-recent.png`（最近查词）、`mini-prefill.png`（划词带入）。`scripts\popup_shots.ps1` 的场景 10 同步改成迷你输入态（像素判据只看输入框底色 `#0f1614`），实跑确认浮窗五态 / 拖拽存 `popupWidth=560 popupHeight=406` / 鼠标离开规则都没被改坏。
- **未验证 / 限制**：真实中文输入法里组词按 Enter 未在真机按过（`imeComposing` + `miniSubmitKey` 只有纯函数与代码层验证，测试机没有驱动微软拼音候选框）；鼠标拖动迷你窗口右/下边缘改大小并写回 `miniWidth/miniHeight` 只做了 `testResize` + `saveMiniSize` 单测与代码路径核对，没有真机拖拽（`popup_shots.ps1` 的真鼠标拖拽只覆盖了浮窗）；头部图标 hover 底色只在代码层（`hoverCmd_` 同一路径）；⚙ 打开主界面设置页的回调只断言已接线，未在真机点击；打字查词走的是既有 `manual()` → `query tpl=ambiguous` 模板（没有语境），与旧手动表单一致，未在本轮调整；迷你窗口「收藏」在沙盒 E2E 里没有真实落库（无结果态置灰有断言）；单屏 100% DPI，多显示器 / 缩放未测；`scripts\mini_shots.ps1` 读日志用 `LOCALAPPDATA` 沙盒，若外部已有一个 `--test-hook` 实例在跑会读到旧日志（单实例互斥只对同一 env 名生效）。

## 2026-12-17 · 阶段 3：词典渲染抽出 + 主界面查词（欧路式）+ 主界面同屏流式 AI 详解

- **需求**：`docs/迷你查词与查词计划.md` C 节 + 已确认决策（「主界面同屏流式显示」「把界面完善成学习 app」「在主页面加一个类似欧陆词典这样的设计可以自己打字搜索」）。参照用户给的主界面截图（四分区毛坯概览）与欧路词典截图（顶部一行搜索框 + 大词头/音标/保存/生词 + 正文区）。
- **共享词典渲染 `src/app/dict_view.{h,cpp}`**：把 `popup.cpp` 里词典区的换行/测宽/样式/绘制整套逻辑搬出来成一个组件 —— `DictLine`（一行的 runs + 每个 run 的 x 偏移 + 编号列/缩进/行高）、`DictArea`（`height` + 全部 `lines` + 按阅读顺序的 `blocks`：`DictBlockRule/Title/Line`）、`DictView`（自带 `dictionary::EudicIndex`，`setWord()` 查词 + 解析富文本，`layout(dc, contentWidth)` 按「词 + 宽度」缓存整块排版，`drawLine/drawTitle` 按当前主题配色绘制，`font(run)` / `runColor(run,…)` 保留词头粗体、例句斜体、词性配色）。`gapBefore` / 编号列 / 例额外缩进 / 书名的 12 px 字号都与原实现逐像素一致（书名的行高改由组件自己的 12 px 字体测量，所以 `popup_tests` 的 816 项探针结果一个没变）。`Popup` 只剩「把 `DictArea::blocks` 翻译成自己的 `Layout::blocks`」这一步，`dictFont/dictColor/dictGapBefore/layoutDictEntry/DictCache/dictBlocks_/dictLines_/four dict fonts/eudic_` 全部删除；`refreshDictionary()` 改为 `dictView_.setWord()`，`eudicLookup_.ipa()` / `eudic_.phonetics()` 走 `dictView_.entries()` / `dictView_.index()`。`DictView::open()` 保留启动时那一句 `eudic index not used: …` 日志。
- **Controller 支持第二个观察者（按发起者投递）**：新增 `setHomeNotify(HWND)` 与 `beginHomeSnapshot(const Snapshot&)`；`Job` 新增 `target`，`post(Update*, HWND target = nullptr)` 投向指定窗口（空 = 浮窗），`runQuery(id, snapshot, target)` 全程带着它。查词（`beginHomeSnapshot`）投主界面，取词/悬停/迷你查词/划词带入仍投浮窗；`requestLoad()` 记住「等加载的那个查询属于谁」（`pendingLoadTarget_`），加载完成后续跑的查询回到同一个窗口；`requestUnload()` 的 `Cancelled` 投给 `currentTarget_`（最后一个查询的发起窗口）。generation 语义不变：主界面发起查询同样 bump generation，浮窗自己那条旧流靠 `u.id != currentId()` 丢弃，两边收到的永远只有自己的更新（`Update` 仍由 Controller 堆分配、接收方 `delete`）。
- **主界面「查词」视图（`home_window.{h,cpp}` + `home_model.{h,cpp}`）**：
  - `HomeSection::Search = 4`（追加值，`ReadingAssistant.Home` 测试钩子原来开 0..3 的语义不变，`main.cpp` 把 `w & 3` 改成 `w & 7` 并夹到 4）；侧栏导航新增「查词」（`drawNavIcon` 新增 `kind 4` 手绘放大镜），排在「概览」与「生词本」之间。
  - 头部（`drawHeader`）常驻真实 `EDIT` 子控件 `editQuery_`（`kEditQuery = 309`，`makeEdit` + `editSubclass` 占位「输入单词、短语或句子」，放大镜画在字段右端并可点）；`Enter` 提交、`Esc` 先清空、空了再按才关窗；`imeComposing()`（`GetKeyState(VK_PROCESSKEY)` / `ImmGetCompositionStringW(GCS_COMPSTR)`）保证输入法组词时 Enter 只选候选词。在任意分区输入回车都会切到查词视图。头部原来的「瞬时提示」改成临时顶替副标题，不再和搜索框抢位置。
  - 查词页（`drawSearch`，独立滚动区 `ScrollSearch`，`Filter` 掉滚出可见带的命中矩形）：大词头（主题绿，长句折行）+ 右上模式 chip；`英 /…/ 🔊` `美 /…/ 🔊` chips（点击朗读，朗读中喇叭变停止方块，再点停止；**整句不给发音 chips**，与浮窗「一段话不朗读」一致）+ `收藏 / 复制 / 网页搜索 / 百科`（窄窗口自动折成两行；`收藏` 在已有正文且未收藏时是主按钮，收藏后变灰显示「已收藏」）；`AI 详解` 卡片（标签列对齐：单词「词性/本句义/用法/整句」、句子「译文/主干/修饰/难点」，`本句义/译文` 为主题色并大一号 `fontLead_`，无标签模式整段原文用正文色；右上角耗时 + 「缓存命中」；状态行 `answerStatusText`；主按钮随状态变 `停止 / 加载模型 / 重试 / 重新查询`）；`词典` 卡片（`DictView` 渲染欧路两本，整句/查不到给一行空态 `dictionaryEmptyNote`）。页面随内容增长可滚动（滚轮 + 滚动条）。
  - 纯函数进 `home_model`（供 `home_tests`）：`searchQuery`（去首尾空白、内部空白与换行压成单空格）、`searchModeKey/searchModeLabel`（`classify` 决定）、`searchLooksUpDictionary`（只有单词/短语查词典）、`AnswerRow` + `answerRows`（与浮窗 `parseRows` 同一规则，流式中半截标签保留空值）、`answerStatusText`、`answerMetaText`、`dictionaryEmptyNote`、`percentEncode`（UTF-8 百分号编码）、`webSearchUrl`（必应）/ `webEncyclopediaUrl`（中文维基）—— 后两个是阶段 4 `weblink.h` 可切换引擎列表的占位，`main.cpp` 通过 `HomeHooks::openWebSearch/openEncyclopedia` 用 `ShellExecuteW` 打开默认浏览器（应用自身仍不联网、无新依赖）。
  - 状态保持：`searchText_/searchSnapshot_/searchPhase_/searchBody_/searchTotalMs_/searchIpa_[]/searchSaved_` 都在 `HomeWindow` 成员里，`goTo()` 与 `refreshData()` 都不清；失焦、最小化、切分区、隐藏窗口都不丢（`WM_APP_UPDATE` 照常入 `onUpdate`，只是不重绘）。被别人的新查询顶掉时 `searchPhaseNow()` 把还在「查询中/加载模型」的页面降级成「已停止」并给「重试」，不会永远转圈。
  - 交互细节：查词不写迷你窗口的 `recent_` 列表（那是迷你窗口本次运行内的最近查词）；`CmdSearchFocus`（概览大搜索入口 / 查词空态入口）只做 `SetFocus(editQuery_)` + 全选，全窗口只有一个输入框；`testCommand` + `ReadingAssistant.HomeCmd` 测试钩子让 E2E 不用猜像素坐标就能按收藏 / 音标 / 重新查询。
- **主界面往学习 App 完善**：概览页顶部加同一条大搜索入口（`drawSearchPrompt`，悬停描主题色边 + 「回车查词」提示）；「最近收藏」卡片高度改成内容自适应（不再是一大块空盒子）、行间加 1 px 细线、「查看全部 ›」入口、最多 5 行，空态文案改成「查词时点『收藏』」；生词本统计卡空态副标题改「查词或划词后收藏」。查词页空态是「大搜索入口 + 一句引导」。遵守去 AI 味规则：0 emoji、按钮全部 2–4 字动词、每屏最多一句辅助说明、空态 ≤3 行，没有新依赖/网络资源/动效。
- **测试**：`tests/home_tests.cpp`（**219 项**，原 153）：`searchQuery` 规范化（首尾空白、`\t`/`\n` 压成单空格、全空白）；`searchModeKey/Label`（trying→word、for granted→phrase、整句→sentence）；`searchLooksUpDictionary`；`answerRows`（无标签模式整段、单词三行 + `本句义` focus、句子 `译文` focus、流式半截标签空值、空行跳过、未识别标签不吞行、全空）；`answerStatusText` 全枚举 + 有正文时 Querying 为空；`answerMetaText`（`1.23 s` / `缓存命中` / 无数据为空串）；`dictionaryEmptyNote` 三种场景；`percentEncode`（空格、中文、`%`、unreserved 原样）与两个 URL。`tests/controller_tests.cpp`（**144 项**）：新增「两个观察者各收各的」—— 用两个隐藏窗口收集 `WM_APP_UPDATE` 并按接收方 `delete`，验证 `beginHomeSnapshot` 只投主界面（`begins=1/deltas≥1/Done` 且浮窗计数为 0）、`beginSnapshot` 只投浮窗（主界面计数不动）、`requestUnload` 的 `Cancelled` 投给最后一个查询的发起窗口（分别验证浮窗与主界面两种情形），以及 `setHomeNotify(nullptr)` 时查询照常完成（更新被丢弃而不是堆积）。`tests/popup_tests.cpp` 保持 **816 项**不变（`dict_view` 抽出后词典区探针逐项一致：书名顺序/字号、粗体词头、编号义项列、词性配色、例句缩进与灰色斜体、换行不增不减、固定行不位移）；另外用 `git worktree` 把本轮改动前的 HEAD 单独编译一份，与当前构建各跑一遍 `scripts\dict_shots.ps1`（8 张）和 `scripts\popup_shots.ps1`（12 张），**20 张截图逐像素完全一致**，浮窗观感没变（`docs/design-brief/images/round2/` 里原有的浮窗图是更早构建的产物（默认高度 304 / 最小 220，现为 336 / 252），本轮没有重拍以免与本阶段改动混在一起，只把可复现的重拍结果留在 `build\shots-*`）。`tests/test_repository.py` 新增 `test_search_page_stage3_wiring`（`DictView` 接口面 / 两个窗口都走 `dictView_.layout+drawLine` / popup 里旧的 `layoutDictEntry/dictGapBefore/dictCache_/dictBlocks_/fontDict_` 已不存在 / `setHomeNotify`+`beginHomeSnapshot`+`post(..., target)` / `HomeSection::Search=4` / `kEditQuery=309` / `drawSearch` / `WM_APP_UPDATE` / `Cmd` 枚举顺序被锁定（E2E 脚本按号投递）/ `ShellExecuteW` + 两个 URL / `home_model` 纯函数 / 主界面代码里不出现 winhttp）。`.\scripts\build.ps1` CTest **14/14** 全绿，`python -m unittest discover -s tests` **73 条**全绿（原 72 + 新增 1）。
- **真机 E2E**（新 `scripts/home_search_shots.ps1`，`pwsh -File scripts\home_search_shots.ps1 [-NoModel] [-Query] [-Sentence]`；沙盒 `APPDATA`+`LOCALAPPDATA` + `READING_ASSISTANT_TEST_HOOK=1` + 真 `llama-server` 与 Qwen3.5-4B Q5_K_M + 沙盒内一份欧路索引拷贝，每次运行先清掉沙盒的 `learning.db` 与 `tts`）：
  ① 打开 `ReadingAssistant.Home(4)` → 查词空态，头部搜索框 `editQuery_`（ctrl id 309）实测 250×23；
  ② `WM_SETTEXT trying` + `WM_KEYDOWN VK_RETURN` → 日志 `home lookup mode=word` → `query tpl=ambiguous status=ok total_ms=273 first_ms=210 tokens=6`，词典卡出现「优词英语词源词典 / 英汉大词典（第2版）」两本逐块渲染；
  ③ 点英音 chip（`CmdSearchSpeakUk` 经 `ReadingAssistant.HomeCmd`）→ `%LOCALAPPDATA%` 沙盒 `tts\2ba8f3d30fa291e1.wav` 新出现（Piper 真合成）；
  ④ 点收藏（`CmdSearchSave`）→ `learning.db` 的 `vocabulary` 由 0 变 1：`('trying', '/ˈtraɪɪŋ/ · /ˈtraɪɪŋ/', '/ˈtraɪɪŋ/', '/ˈtraɪɪŋ/')`（英/美音标都落库）；
  ⑤ 输入整句 `She found his attitude rather trying.` + 回车 → `home lookup mode=sentence` → `query tpl=sentence status=ok total_ms=839 first_ms=396 tokens=39`；提交后 620 ms 抓到的**流式中间帧**（`search-streaming.png`）里译文/主干已出、`修饰：` 还是空值、主按钮是「停止」；结束后标签列对齐、耗时 `0.84 s`、词典卡给整句空态；
  ⑥ 切到概览再切回查词 → 结果仍在；点「重新查询」→ 再跑一次 `query tpl=sentence status=ok total_ms=693`；
  ⑦ `WM_GETTEXT` 确认搜索框保留原文（有一次首跑拍到空框是 `WM_SETTEXT` 后立刻抓帧的时机问题，加 `WM_GETTEXT` 取证据后复跑稳定复现为有字，已连续 2 次复跑通过）。
  截图（新目录 `docs/design-brief/images/round3/`）：`search-empty.png`、`search-typed.png`、`search-streaming.png`、`search-word.png`、`search-speaking.png`、`search-saved.png`、`search-sentence.png`、`search-back.png`、`search-retry.png`、`overview-search-prompt.png`；另用 `scripts\home_shots.ps1 -OutDir …round3` 重出 `home-overview.png` / `home-overview-returning.png` / `home-history.png` / `home-settings.png` / `home-settings-advanced.png`（该脚本的「展开高级」「空闲时释放显存」「采样温度预设」三处点击/取色坐标已按当前卡片高度（84 / 210 / 60→132 / 116）重算，实跑像素判据 eco 段 `#7FD9BD`、选中预设 `#7FD9BD`）。
- **未验证 / 限制**：真实中文输入法组词按 Enter 仍只有纯函数与代码层验证（与阶段 2 同一限制，测试机没驱动微软拼音候选框）；`网页搜索` / `百科` 只在代码层接了 `ShellExecuteW` + 纯函数 URL 断言，没有真机点开浏览器（阶段 4 统一改造时会手测一次），引擎写死必应 / 中文维基；滚轮与滚动条只在窄高度下肉眼核对，没做像素级探针；主界面查词的 hover 反馈（按钮/入口底色）只在代码层（与其它分区同一路径）；100% DPI 单显示器，未测 125%/150% 与多显示器；整句很长的词头折行后与模式 chip 的相对位置没有专门用例；`RefreshData()` 每次进入分区会重查一遍欧路索引条目数（内存查询，毫秒级）；E2E 里「被新查询打断 → 已停止」这条只有代码路径与 `searchPhaseNow()`，没有自动化断言（`controller_tests` 覆盖了投递路由，但主界面自己的降级显示没有 UI 探针）。


## 2026-12-17 · 阶段 4 + 5：网页搜索 / 百科引擎可切换 + 启动与常规设置

- **需求**：`docs/迷你查词与查词计划.md` D、E 节 + 已确认决策（「网页搜索引擎可切换（必应 / Google / 百度 / 有道 / 剑桥 / 自定义）+ 另加百科（维基中文 / 英文 / 百度百科）」「开机自启、静默启动、预加载模型、关闭主窗口行为」）。
- **新 `src/app/weblink.{h,cpp}`（纯函数，唯一一份 URL 构造）**：`engines()` 一张表给出 key / 中文标签 / 分组，`findEngine` / `isSearchEngineKey` / `isEncyclopediaKey` / `engineLabel` 查表；`webQueryText`（去首尾空白、内部空白与换行压成单空格，`home::searchQuery` 现在直接调它，两条路径不再各写一遍）、`percentEncode`（UTF-8 百分号编码，空格 `%20`）、`validTemplate`（必须 `http://` 或 `https://` 开头、有主机、不含空白与控制字符、≤512 字）、`webSearchUrl(engineKey, query, customTemplate)`（`{q}` 全部替换；模板里没有 `{q}` 就把编码后的词追加到末尾；未知引擎或不可用的自定义模板回落必应，不让按钮失效）、`searchUrl(config, q)` / `encyclopediaUrl(config, q)` 两个入口读配置。引擎表：搜索 `bing` 必应（默认，`https://www.bing.com/search?q={q}`）/ `google` / `baidu`（`?wd=`）/ `custom` 自定义；词典 `youdao`（`https://dict.youdao.com/result?word={q}&lang=en`）/ `cambridge`（`https://dictionary.cambridge.org/dictionary/english/{q}`）；百科 `wiki_zh` 维基中文（默认，`https://zh.wikipedia.org/w/index.php?search={q}`）/ `wiki_en` / `baike`（`https://baike.baidu.com/search/word?word={q}`）。**`home_model` 里阶段 3 的 `percentEncode` / `webSearchUrl` / `webEncyclopediaUrl` 三个占位函数全部删除**（`test_repository.py` 的对应断言同步改）。
- **config.json 新字段（`config.{h,cpp}`）**：`webSearchEngine`（默认 `bing`，必须属于搜索 / 词典组或 `custom`，放错组 / 未知 / 非字符串回落 `bing`）、`webEncyclopedia`（默认 `wiki_zh`，只接受百科组）、`webSearchTemplate`（默认空串，非法值丢弃回落空串）、`silentStart` / `preloadModel` / `closeToTray`（默认全 `true`，缺键 / 错类型保持 `true`）；`parseConfigJson` / `serializeConfig` 全覆盖。**开机自启不写 config.json**（见下）。
- **三个入口都只把网址交给默认浏览器**：`main.cpp` 新增 `openWebLink(app, encyclopedia, query)` —— 按当前 `app.config` 拼 URL、先写日志 `web open kind=search|encyclopedia engine=<key> url=<url>`，再 `ShellExecuteW(owner, L"open", …)` 并记下 shell 的返回值（`web open result=<n>`，>32 即被接受）；`READING_ASSISTANT_NO_BROWSER=1` 时只写日志不开浏览器（自动跑用）。① 主界面查词页「网页搜索 / 百科」（`hooks.openWebSearch/openEncyclopedia`）；② 浮窗「⋯」菜单新增 `CmdWebSearch(33)` / `CmdWiki(34)` 两项（`setWebOpener` 回调，查询文本 = 答案的词 `snapshot_.selected`，迷你形态下取不到时用迷你输入框文字，两者都空则菜单项置灰）；③ 迷你查词的结果态用的是同一个 ⋯ 菜单（迷你输入态没有菜单，这一点写进了测试与手册）。应用自身不联网（`test_repository` 继续断言 home/popup/main 里没有 winhttp）。
- **设置页「网页搜索」卡片**（`home_window.{h,cpp}`，接在「朗读」卡片之后，之前的卡片位置不变）：三行 chips —— 搜索（必应 / Google / 百度 / 自定义）、词典（有道 / 剑桥）、百科（维基中文 / 维基英文 / 百度百科），选中项为主题绿实心；卡片副标题一句 `网页搜索用「必应」，百科用「维基中文」`（`home::webEngineSummary`）。选「自定义」时下面多出模板行 + 真实 EDIT 子控件 `editWebTemplate_`（`kEditWebTemplate = 310`，占位 `https://example.com/search?q={q}`），其余时间隐藏且 `syncEdits` 不给它焦点；chips 用 `CmdPickWebEngine` / `CmdPickWebEncyclopedia`（`data` = 引擎表下标，`testCommand(cmd, data)` 让 E2E 不用猜坐标）。保存仍走「保存设置」：新增纯函数 `validateWebSettings(searchEngineKey, encyclopediaKey, templateText, &values, &error)`（引擎必须在各自分组；选 `custom` 时模板必须合法，否则报「自定义模板需以 http:// 或 https:// 开头、不含空格，并用 {q} 表示关键词」；选内置引擎时不校验模板、非法值直接丢掉而不是写回），`applySettings` 把三个值写进 config 后立刻生效，不用重启。
- **启动与常规（新 `src/app/startup.{h,cpp}` + 配置 + UI）**：
  - 注册表为准：`autostartCommand(exePath)` = `"<exe 完整路径>" --autostart`（总是带引号，路径含空格仍是一个参数）、`isAutostartEnabled()` / `autostartStoredCommand()` / `setAutostart(bool)` / `refreshAutostart()`，键为 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 值名 `ReadingAssistant`；**键路径可用环境变量 `READING_ASSISTANT_RUN_KEY` 覆盖**（也容忍带 `HKCU\` 前缀的写法），沙盒 E2E 因此完全不碰真实自启项，值名不变。关闭 = 删除该值（重复关不报错）。
  - `main.cpp`：`wWinMain` 改用命令行参数，识别 `--autostart`（语义同静默启动，不报错）；**正常启动（非 test hook）时若自启已开着就 `refreshAutostart()` 刷新一次命令行**（便携包挪目录自动修正，日志 `autostart refreshed`）；`preloadModel=false` 时不调 `controller->warmup()`（日志 `start warmup=off`，运行模式为手动加载时行为不变）；`silentStart=false` 且非 `--autostart`（且非 test hook —— 测试实例一律不自己弹主界面，其它截图脚本仍从空桌面开始）时启动即 `showHome(Overview)`；启动日志新增一行 `start silent=… autostart_arg=… preload=… close_to_tray=…`。
  - **关闭主窗口**：`HomeHooks::closeWindow` —— `closeToTray` 开时 `home->hide()`（日志 `home close action=tray`），关时 `DestroyWindow(app.host)`（与托盘「退出」同一条路径，`home close action=exit`）；`Esc` 始终只隐藏。设置页 `CmdClose` 改走这个回调。
  - **设置页「启动与常规」卡片**（4 个 `toggleSwitch`）：开机自动启动 / 静默启动 / 启动时加载模型 / 关闭主窗口最小化到托盘，副标题写明「点一下立即生效并写入磁盘，不用点「保存设置」」；每行左侧开关 + 标签、右侧随状态变化的一句说明（`home::startupHint`）。点一下走 `HomeHooks::applySwitch(StartupSwitch, on, &error)`：自启写注册表（失败报「无法写入开机启动项，注册表访问被拒绝。」且开关不翻转）、其余三个 `adoptPopupSize` 后写 config.json（失败报「无法写入 config.json…」）；失败后 `refreshData()` 重新读真实状态，绝不假装成功。`SettingsValues` 也带上这三个布尔值（`保存设置` 时原样带回，不会被旧值覆盖）。
  - **概览页两个快捷开关**（开机自启 / 静默启动）：服务卡片下面一条 48 px 的窄卡，与设置页共用同一个 `CmdToggleAutostart` / `CmdToggleSilentStart` 与同一个 `applyStartupSwitch`；自启状态在 `refreshData()` 里从注册表读（`autostartEnabled` 回调），所以两个页面永远一致。
- **顺手修掉一个既有滚动 bug**：设置页与查词页的 `drawScrollbar` 把「已经减去滚动偏移的 y」当成内容高度传进去，导致 `maxScroll` 每次缩水同等像素 —— 内容超过一屏时滚不到底、还会在 `maxScroll` 与 `maxScroll - 2×scroll` 之间来回抖（日志里可见 `contentEnd` 在 930/920 之间跳）。现在两处都传 `contentEnd + scroll - bandTop`，设置页能一次滚到「启动与常规」卡片，长 AI 详解也能滚到底。
- **测试**：`settings_tests`（**634 项**）：weblink 引擎表（三组数量 4/2/3、key 与标签、分组判定、未知 key）、8 个内置引擎的完整 URL、中文 / 多空格编码、`webQueryText`、自定义模板（多个 `{q}`、没有 `{q}` 追加、非法模板回落必应）、`searchUrl/encyclopediaUrl` 读配置与放错组回落；`webSearchEngine/webEncyclopedia/webSearchTemplate` 六个字段的默认 / 缺键 / 合法 / 错组 / 错类型 / 往返；`silentStart/preloadModel/closeToTray` 默认全 true、缺键、单项关闭、错类型、以及「config 里没有 autostart 键」；`validateWebSettings` 全组合；`startup` 的 `autostartCommand` 引号、`READING_ASSISTANT_RUN_KEY` 覆盖、`HKCU\` 前缀、开 → 值正确 → 手工改脏 → `refreshAutostart` 修正 → 关 → 值消失 → 重复关不报错（用完删掉临时键，全程不碰真实 Run 键）。`home_tests`（**238 项**，原 219）：`webGroupLabel` / `webEngineSummary` / `startupLabel` / `startupHint`（开与关文案必须不同、静默提托盘 / 主界面、预加载提第一次查词、关闭提退出），旧的 `percentEncode` / `webSearchUrl` 断言删除。`popup_tests`（**855 项**，原 816）：五条菜单项的顺序 / 几何 / 底部不遮挡底栏 / 迷你输入态没有菜单 / 点 `CmdWebSearch` 与 `CmdWiki` 把 `(encyclopedia, query)` 交给宿主（浮窗查词用答案的词、空输入不触发）。`test_repository.py` 新增 `test_web_search_stage4_wiring` 与 `test_startup_settings_stage5_wiring`，阶段 3 的断言改成「URL 构造已迁到 weblink」。`.\scripts\build.ps1` CTest **14/14** 全绿，`python -m unittest discover -s tests` **75 条**全绿（原 73 + 新增 2）。
- **沙盒实测**（新 `scripts/stage45_shots.ps1`，`pwsh -File scripts\stage45_shots.ps1 [-NoModel]`；沙盒 `APPDATA`/`LOCALAPPDATA` + `READING_ASSISTANT_TEST_HOOK=1` + `READING_ASSISTANT_NO_BROWSER=1` + `READING_ASSISTANT_RUN_KEY=Software\ReadingAssistantTest\Run` + 真实 `llama-server` 与 Qwen3.5-4B Q5_K_M）：① 设置页滚到底截图确认两张新卡片（`settings-web-startup.png`）；② 选 Google + 保存 → 沙盒 config `webSearchEngine=google`；再选「自定义」→ 模板 EDIT 可见（`settings-web-custom.png`）且 `webSearchEngine=custom` / `webEncyclopedia=wiki_en`；③ 自启开 → 沙盒注册表值 `"D:\AIReadingAssistant\build\Release\ReadingAssistant.exe" --autostart`，关 → 值消失；④ 另外三个开关点一下 → config `silentStart/preloadModel/closeToTray=false`（`settings-switches-off.png`），概览页两个快捷开关再点回来 → 三个值回到 `true`（`overview-quick-switches.png`）；⑤ 查词页输入 `trying` 点「网页搜索」「百科」→ 日志 `web open kind=search engine=custom url=https://example.com/s?q=trying` / `web open kind=encyclopedia engine=wiki_en url=https://en.wikipedia.org/w/index.php?search=trying`；⑥ `closeToTray=false` 后发 `CmdClose`（✕ 的同一条命令）→ 日志 `home close action=exit` + `exit`，进程退出；⑦ **非 test hook 的正常启动**（沙盒 B，`silentStart=false`、`preloadModel=false`、`lifecycle=resident`）：日志 `start silent=off autostart_arg=0 preload=off close_to_tray=off` + `start warmup=off`，无 `runtime ready`，主界面窗口确实自己出现了（按进程号找到 `ReadingAssistantHome` 且可见，顺手重拍 `overview-quick-switches.png`）；⑧ 同沙盒带 `--autostart` 启动（先把沙盒 Run 值改成 `"D:\old\ReadingAssistant.exe" --autostart`）：`autostart_arg=1`、日志 `autostart refreshed`、值被刷成当前 exe 路径、**即使 `silentStart=false` 也不弹主界面**；⑨ 另用 `-NoModel` 之外的默认跑法确认预加载那一侧：日志 `runtime ready load_ms=2922`（preloadModel 默认 true 时确实启动就加载）；⑩ **真开一次浏览器**（不设 `READING_ASSISTANT_NO_BROWSER`，单次点击）→ `web open kind=search engine=bing url=https://www.bing.com/search?q=trying` + `web open result=42`（ShellExecuteW 返回 >32 = 被接受，Edge 打开了这个 tab），进程存活。
  截图（新目录 `docs/design-brief/images/round4/`）：`settings-top.png`、`settings-web-startup.png`、`settings-web-custom.png`、`settings-autostart-on.png`、`settings-switches-off.png`、`overview-quick-switches.png`；同目录另有本轮重拍的 `home-overview.png` / `home-overview-returning.png` / `home-history.png` / `home-settings.png` / `home-settings-advanced.png`（`scripts\home_shots.ps1`，像素判据 eco 段 `#7FD9BD`、选中预设 `#7FD9BD` 仍通过）与 `scripts\popup_shots.ps1` 的 12 张浮窗图（其中 `popup-menu.png` 现在能看到五条菜单项）。**顺带修了 `scripts\popup_shots.ps1` 里 ⋯ 按钮的点击坐标**（274 → 305）：旧坐标属于「加发音行之前」的布局，点下去根本没开菜单，所以之前的 `popup-menu.png` 其实一直是没开菜单的画面；修好后浮窗 5 态、拖拽存 `popupWidth=560 popupHeight=406`、鼠标离开规则都没被改坏。
- **未验证 / 限制**：真实鼠标点设置页 chips / 开关的命中只在 E2E 里用 `ReadingAssistant.HomeCmd` + `lParam` 数据走同一段 `execute()`，没有用真鼠标点过像素（chips 与开关都用现成的 `button()` / `toggleSwitch()`，与其它卡片同一代码路径）；`READING_ASSISTANT_NO_BROWSER` 只用于自动跑，真实点击只做了 1 次（`result=42`），各引擎网址是按公开地址写死的，网站改版后可能失效（用户可用自定义模板）；写注册表失败的分支（开关不翻转 + 报错）只有代码路径与 `setAutostart` 失败返回值，没有真机制造拒绝访问；概览页第一次打开时（「怎么用」卡片还在）多了一条 48 px 开关条，「最近收藏」卡片要等「怎么用」折叠后才显示（与更矮窗口时的既有行为一致，已用 `home-overview.png` / `home-overview-returning.png` 两张对照）；设置页/查词页滚动修正只做了滚动到底与截图核对，没有像素级滚动条探针；100% DPI 单显示器，未测 125%/150%；`settings_tests` 的注册表用例会在 `HKCU\Software\ReadingAssistantTest\` 下建临时键并删掉，若被中断可能残留该键（无害，可手工删除）；沙盒跑真实的 `--autostart` / 静默启动时占用的是「非 test hook」那条单实例互斥名，所以用户自己的托盘实例在跑时这两步会跳过（脚本开头有告警）；跑过一次真浏览器点击后 `build\real-browser-click`（沙盒 LOCALAPPDATA）里被浏览器留着锁文件，删不掉但 `build/` 本来就在 `.gitignore` 里。


## 2026-12-17 收尾 — 新需求 5 项全部落地并重打便携包

- **本轮 4 个提交**（main）：`f365bc5` 阶段 1（热键与统一取词：miniHotkey 默认 ctrl+m、主热键与悬停热键相同合并、miniWidth/miniHeight 配置）→ `7ffcbcb` 阶段 2（迷你查词窗口：输入/结果同窗、工具图标、划词带入、独立尺寸存取）→ `65e9b8a` 阶段 3（共享 dict_view + 主界面「查词」页 + 同屏流式 AI 详解 + 概览/查词学习 App 化）→ `882fc72` 阶段 4+5（weblink 网页搜索/百科引擎可切换 + startup 开机自启/静默启动/预加载模型/关闭到托盘）。计划文档：`docs/迷你查词与查词计划.md`（已确认决策 + 分阶段）。
- **交付前复验**：`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1` → CTest **14/14 全绿**（real 18.7 s）；`python -m unittest discover -s tests` **75 条全绿**；工作区干净（仅原有未跟踪 `diagram/` 未动）。
- **便携包**：`scripts\package.ps1 -Config Release -SkipBuild -Zip` 重打 `dist\ReadingAssistant-0.1.0-win-x64`（412 个文件，1212.5 MB，piperBundled=True，manifest SHA-256 校验 OK）与 `dist\ReadingAssistant-0.1.0-win-x64.zip`，zip SHA-256 `d6456897cefa693134946ce6be3215852962c334236f4db766ecaa9b07cd6290`。
- **仍待真机手测**：Edge/Chrome/PDFgear/Word 划选 单词·短语·句子 + `ctrl+mbutton`；真实中文输入法下迷你查词/主界面搜索按 Enter；鼠标真拖迷你窗口改大小；设置页 chips/开关真鼠标点击；125%/150% DPI 与多显示器；网页搜索真实打开浏览器只做过 1 次手工点击。

## 2026-12-17 · 中文查外语（母语中文 → 英文对应）

- **问题**（负责人反馈 + 截图）：母语是中文，有时要查对应的外语。迷你查词输入「新柏拉图主义」只返回「无语境，可能指：古希腊哲学流派、哲学体系、哲学概念。」——没用；语音还反复念 "Chinese letter"。
- **根因**：① `buildPayload()` 把无语境的中文输入当英文阅读的普通词，套 `ambiguous` 模板（「无语境，可能指…」）；② 朗读 `spokenText()` 直接拿选区原文（中文）交给英文 Piper / SAPI，Piper 的 espeak 把每个汉字读成 "Chinese letter"。
- **新增 `containsHan(View)`（`core/selection.{h,cpp}`）**：选区/输入里含汉字（CJK 统一表意文字、扩展 A、兼容表意文字及补充平面代理对）即走中文查外语路线；划词浮窗、迷你查词、主界面查词三个入口共用这一判定。
- **新模板 `prompts/chinese.txt`（第 11 个模板，独立 system prompt，不拼 `common.txt`）**：固定三行「英文：/ 释义：/ 例句：」——英文给最常对应的英文单词或短语（整句中文则给整句英文翻译），释义用简体中文一句话，例句带中文括号译文。英文阅读 10 个模板与 `common.txt` 一字未改，`benchmarks/run.py` 修订号仍是 `f8e8e678f2a5`，`benchmarks/phase4-review.json` 无需重跑。`PromptSet` 加 `chinese` 并计入 `promptVersion()` 哈希（旧结果缓存自动失效）。
- **`query/prompt.cpp`**：`buildPayload()` 在 `containsHan(selected)` 时直接返回 `templateName="chinese"`、`payload="中文：【…】"`（【】标出目标，尖括号等照常转义），不套语境规则；token 预算固定为句子档（384）——中文句子没有空格，`classify()` 会把整句判成一个词（96 token），不够「英文 + 释义 + 例句」。新增 `chineseResultLabels()`（英文 / 释义 / 例句，英文为放大聚焦行）与 `chineseAnswerEnglish(body, complete)`：从答案的「英文：」行提取英文词；流式未完成时只认已换行的完整行（半截词不查词典、不朗读）；去掉括号/中文注释、Markdown 星号与结尾标点，只保留英文字母/数字/空格/连字符/撇号/点；提不出英文返回空。
- **浮窗 / 迷你查词（`popup.{h,cpp}`）**：`labelsFor(snapshot)` 决定标签列（中文查词 → 英文 / 释义 / 例句）；新增 `reverseTerm_`：`refreshDictionary()` 改用答案里的英文词（而不是中文）查词典、音标与 IPA 回落；`canSpeak()` / `spokenText()` 只在英文词已知时为真——发音行、词典区、点读、自动朗读全部跟着 `Neoplatonism` 走，**不再把中文交给英文语音**；`syncChineseTerm()` 在 Begin / Delta / Phase 同步英文词，变化时刷新词典区与音标；「一查词就朗读」在英文行完整时自动读这个英文词。新增 `testInject(14)`（中文「贡献」→ 英文行 `contribution`，复用夹具词典）。
- **主界面查词（`home_window.{h,cpp}`、`home_model.{h,cpp}`）**：`answerRows(body, mode, chinese)` 支持中文标签集；新增 `reverseDictionaryNote(english)`（等英文行时一句提示，有词后与普通查词典同款空态）；`HomeWindow` 新增 `searchChineseLookup / searchEnglishTerm / syncReverseSearch / searchReverseTerm_`，Delta / Phase 时同步英文词并刷新主界面音标、词典卡与 `DictView`；发音 chips、`speakSearchWord()`、收藏时查 `lexicon` / IPA 都用英文词（收藏记录是中文词头 + 英文词音标/释义）。
- **测试**：`app_tests` 114→**121**（containsHan、中文词/句 payload 与 token 档、chinese 模板与其 systemPrompt、chineseResultLabels、chineseAnswerEnglish 流式/括号/星号/无英文行）；`home_tests` 238→**246**（中文标签 answerRows、reverseDictionaryNote）；`popup_tests` 855→**874**（用例 14：标签与聚焦行、英文词典区/IPA、spokenText=英文词、点读读英文、英文行未到时无发音行不朗读、自动朗读读英文、括号截断）；`test_repository.test_chinese_lookup_wiring` 新增（chinese.txt、common.txt 未改、prompt / popup / home 接线）；`.\scripts\build.ps1` CTest **14/14 全绿**，`python -m unittest discover -s tests` **76 条全绿**。
- **真实模型 + 沙盒实测**（Qwen3.5-4B Q5_K_M，`READING_ASSISTANT_TEST_HOOK=1`，沙盒 APPDATA 放 config + 欧路索引）：
  - 迷你查词输入「新柏拉图主义」→ 日志 `query tpl=chinese status=ok total_ms=690 first_ms=207 tokens=44`；截图 `docs\design-brief\images\round5\mini-zh-result.png`：发音行 `英 /ˌniːəʊˈpleɪtənɪzəm/` `美 /ˌniːəʊˈpleɪtənɪzəm/`（美音朗读中）、「英文：Neoplatonism」「释义：一种融合柏拉图哲学的宗教思想体系」「例句：Neoplatonism influenced many medieval thinkers (新柏拉图主义影响了许多中世纪思想家)」、词典区「英汉大词典（第2版）」；沙盒 TTS 缓存新文件 `a7a527c0af3607ce.wav` = FNV 缓存名(us + "Neoplatonism")，**没有**中文原文或 "Chinese letter" 的 WAV。
  - 迷你查词输入整句「他今天没来，因为下雨了。」→ `query tpl=chinese status=ok total_ms=745 tokens=47`；截图 `docs\design-brief\images\round5\mini-zh-sentence.png`：「英文：He didn't come today because it rained.」+ 释义 + 例句，自动朗读读的是这句英文译文（发音行无音标，词典无该句条目）。
  - 主界面查词输入「新柏拉图主义」→ `query tpl=chinese status=ok total_ms=668 tokens=44`；截图 `docs\design-brief\images\round5\home-search-zh.png`：大词头 + 英/美音标 + AI 详解三行 + 词典卡显示英汉大词典 Neoplatonism 条目；点英音 chip 生成 `c2e337aae56f9605.wav`（= gb + "Neoplatonism"）；收藏写入 `新柏拉图主义`，`ipa/ipaUk/ipaUs = /ˌniːəʊˈpleɪtənɪzəm/`；随后同页查英文整句回归 `query tpl=sentence status=ok`，英文路径未变。
- **已知限制 / 未验证**：真实中文输入法下的候选框与 Enter 行为仍是纯函数 + 代码层验证（与之前相同，测试机没驱动微软拼音）；词典区里 Neoplatonism 的英/美两条音标相同，因为牛津音标表没收录该词、回落英汉大词典单条 IPA；中文句子的模式标签仍显示「单词」（`classify()` 按空格分词，中文整句没有空格），只影响标签文字，模板与 token 预算不受影响；划词浮窗里直接选中中文走同一代码路径，但本轮只实测了迷你查词与主界面查词；`build\zh-*` 沙盒目录与一次性调试脚本不入库。
- **提交与便携包**：代码 + 测试 + 文档提交 `cf421d7`；`scripts\package.ps1 -Config Release -SkipBuild -Zip` 重打 `dist\ReadingAssistant-0.1.0-win-x64`（413 个文件，1212.5 MB，已含 `prompts\chinese.txt`，manifest SHA-256 校验 OK）与 `dist\ReadingAssistant-0.1.0-win-x64.zip`（zip SHA-256 `90749ea1221c95af876c0a153806431b4c4f4c41f7798af8a4e373ac9dad6f29`）。

## 2026-12-17 · 中文整句模式回归

- 原先按空格计词时先返回单词。现在先检查含汉字且以 。！？!? 结尾的输入。无标点暂不猜测，明确选择的模式仍优先。
- 用 scripts/mini_shots.ps1 的 -Query 在隔离配置运行真实模型，查看结果截图与日志。「他今天没来，因为下雨了。」高亮句子，译为 He didn't come today because it rained.（962 ms），因果与时态正确。「新柏拉图主义」仍高亮单词，返回 Neoplatonism（1427 ms）。两次后续英文请求均成功。
- 本轮未重测真实阅读器选区、输入法候选、音质或全量语义集。模板未改。

### 迷你窗口截图脚本

- 已有实例占用热键，沙盒日志 mini=inactive，首次空窗截图无效。原脚本依然发送了 Ctrl+M，不能据此判定热键成功。修改后实测默认输出 skipped，仍可通过编辑框提交并核对结果。
- 仅在独立桌面确认快捷键可用时用 -TestCtrlM 显式启用注入，仍要求沙盒已响应打开且配置为 Ctrl+M。此分支本轮未实测。初版测试误含 -Prefill 的 Alt 键，已缩小至 M 键检查。

### 接手与发布

- README 和 AGENTS 共用当前状态页，旧计划标注历史范围。首轮链接检查发现状态页尚未创建，补齐后 Release CTest 14/14、Python 78/78 通过。
- 便携包 413 个文件校验通过，主程序与 Release 哈希一致。ZIP SHA-256 为 1a6acbe314179a8c19772ecf79effe6398b4c526bf0796800ad64086b1261b58，模型需单独配置。

## 2026-12-18 查词浮窗、迷你窗口和 OCR 纠错

- 输入与期望。迷你窗口使用相同的五条构造记录和 trying 原句，收起多余空白，输入框居中且边框完整。点浮窗词头全选，空格不能提交，Esc 撤销，换成 Persistent 后原位重查一次。[同输入前后截图与复现步骤](design-brief/round6.md)。
- 复现与处理。旧版已识别独立 Persistent 却因缺原句放弃。小号英文初测把 persistent 读成 pasatant，2 倍放大后正确。新版保留独立词并按指针附近字高决定是否放大。第一轮位图被上层窗口覆盖，丢弃该轮数据，并在程序中加入截图前后来源检查。原生输入框漏角、长音标侵入右侧按钮及空的用法行也已修复。
- 浏览器与原生文本。Chrome 独立配置打开 `tests/fixtures/reading.html`，按 1 选中 trying，实际本句义为「令人厌烦的」，点击词头可编辑。按 P 进密码框，拦截且未启动 OCR。原生 EDIT 选中「新柏拉图主义」得到 Neoplatonism。选区读取前后剪贴板序号不变。接入真实模型，用测试消息走与热键相同的入口。
- 图片。构造 `Her persistent efforts finally paid off.`、单独 `Persistent`、同句 9 px 小字与白图。初轮优化后 OCR 分别为 118、106、139、6 ms。白图旧版单次 107 ms，新版直接跳过引擎。这里只记录各次 OCR，不含 UIA 和推理，不能当作整体加速比例。点 OCR 词头改成 consistent，收藏中原句为 `Her consistent efforts finally paid off.`。干扰图读成 persist@nt 时输入框已全选，确认前没有请求，改正后只查询一次。
- 三入口。浮窗「贡献 → Persistent」、迷你「新柏拉图主义 → trying」、主界面「坚持 → charge」。模型出现「贡献：contribution」的首行，旧逻辑漏掉词典和读音，现只接受与查询完全相同的首行标签作为补充。复测 SQLite 中六个收藏依次为 contribution、Persistent、Neoplatonism、trying、persist、charge，均带音标。按词和口音核对六个实际生成的 WAV，时长 0.76 至 1.30 秒。未进行真人听感评价。无语境的 trying 只作多义词查询，语境义单独用网页复核。
- 验证。Release 构建和 CTest 14/14，通过 `python -m unittest discover -s tests` 79 项与 `python scripts/lookup_smoke.py --shots build/lookup-review`。一度遇到测试场景共用上次展开状态、窗口创建早于其输入控件以及输入框先隐藏后才收到结果的时序、README 另有改写使三项导航检查失败。已隔离场景、等待真实请求、补充入口和维护说明。未覆盖实体键盘与微软拼音的组合输入、混合 DPI 双屏。

## 2026-12-19 内存 OCR、连续取词和扫描 PDF

- 本机同一张构造图上，Tesseract 直接从标准输入接收 BMP 的两组四次中位数为 261 和 259 ms，同时写好的 BMP 文件为 182.5 和 167.5 ms。改传内存 PNG 后四次中位数 165 ms，读取相同 PNG 文件为 167 ms。这是传图与子进程的小样本对照，不包括编码，不能推算整个应用加速幅度。
- 真实位图窗口再次跑 26 px 句、独立词、9 px 小字和纯白，OCR 分别为 133、125、152、6 ms。前三项命中，纯白转到手动输入。未生成临时截图目录，取消前和传图中的进程中断均有回归用例。见[识别、修改和收藏后原句](design-brief/round6.md)。
- Chrome 125% 扫描 PDF 逐次指向两处 duck、granted、trying，词头和语境义均已复核。最初测试窗口被其他窗口遮挡，检查未通过便停止，没有读取覆盖窗口上的内容。重新核实测试进程、前台和指针位置并等待 PDF 渲染后再测。[输入和实际结果](compatibility.md)。
- 在同一页上复测连续取词。首轮 UIA 分别为 482、372、369、319 ms。为刚命中过 OCR 的同一窗口减少额外等待后，UIA 为 423、43、103、65 ms，OCR 另计 298、240、303、310 ms。两轮各四次，不将差值外推到其他浏览器和机器。
- `build/Release/ocr_tests.exe --review` 绘制 20 张不同样式的 persistent。19 次正确，1 次低分误读停在确认态，详见[OCR 实测](ocr-benchmark.md)。完整 Release 和 CTest 14/14 通过。未验证其他真实扫描件或 Edge 扫描 PDF。

## 2026-12-19 框选短语与纠错复核

- 在测试图片上打开迷你查词，输入 draft 后点「框选识别」。Esc、右键、过小选区、空白和取消慢任务都保留 draft。框选空白 141 ms，测试密码框被拦截 46 ms，跨两个测试窗口的选区立即停止。反向拖动覆盖 for granted，225 ms 后整段回填并全选，确认之前没有模型请求，回车后按短语查询。[真实框选和回填截图](design-brief/round6.md)。
- 回归命令为 `python scripts/lookup_smoke.py --region --focus-fixture --shots build/lookup-review`。默认测试不发送全局输入。本次显式允许在确认属于构造画布的空白处点一次获得焦点。除该点击外，拖动和按键用测试进程的窗口消息重现。
- 发现并修正阅读窗口已经收到激活请求但尚未处理的时序，以及鼠标捕获时额外移动消息导致边框偏移。测试还遇到遮挡、测试窗口尚未获得焦点、等待期间测试程序没有及时响应 Windows 的辅助功能查询，已补充归属检查、前台测试选项和消息处理。对两端的边框像素做了核对。
- 在最终迷你布局重跑低分干扰图，候选 persist@nt 选中后等待，改成 persistent 才调用本地模型一次。白底无字图 5 ms 后进入手动输入态。

## 2026-12-19 便携包的英文识别

- 用 `.\scripts\package.ps1 -SkipBuild -Zip` 打包并用 `-VerifyDir` 检查，在临时目录解开 ZIP，再用包内 `verify.ps1` 校验。450 个清单文件通过，解压版程序与 Release 一致，包含 Tesseract 英文数据、Piper、CUDA 运行时和两种扫描示例，不包含 GGUF 与个人词典。
- 用临时用户目录和包内配置助手复测。旧配置助手把已禁用的迷你快捷键和窗口设置漏掉了。先用临时文件复现，再改为保留原配置并更新运行路径。新增测试覆盖空快捷键、布尔开关、嵌套属性、配置损坏、目录中另有文件时保留原文件。
- 运行解压版，使用包内引擎、提示词和本机 GGUF。框选 for granted 在 302 ms 后回填两个词。核对前没有查询。按回车后只发送一次，短语模式下模型返回「视为理所当然，习以为常，不加珍惜」，查询用时 717 ms。空白、密码框、跨窗口、取消与原位重查也在解压版通过。未物理断网。
- 完整 Release 和 CTest 14/14 通过，`python -X utf8 -m unittest discover -s tests` 81/81 通过。

## 2026-12-20 复核低分原句与词典布局

- 用相同的干扰图片复现 `persist@nt` 纠正后丢掉原句的问题。新回归测试先在旧逻辑上失败。修复后在本地图片窗口实测，六词耗时 215 ms，确认前没有查询。改成 persistent 回车后走 word 模板，仅查询一次，耗时 776 ms，得到「坚持不懈的」和整句译文。无字图 5 ms 回落手动输入。
- 用 `She saw him duck as a ducl flew past.` 核对相同单词的定位、收起原句单独查、跨语言和手动编辑。最初测试脚本读了选区却没有选中整句，导致插入而非替换。已修正为先设置全选并验证范围，再输入新句子。确认手改原句不被后续改词覆盖。
- 用构造词典中的 trying 复现 `trying.她觉得等待很烦人` 粘连和译文断行。新增断言复现失败后，调整共用词典排版，再用 340×542 的浮窗对照。英文例句与完整中文译文各占一行。[相同输入前后对照](design-brief/round6.md)。

### 2026-12-20 最终版验收

- `./scripts/build.ps1` 构建 Release 并通过 CTest 14/14，`python -X utf8 -m unittest discover -s tests` 81/81 通过。前后对照页 19 张截图链接均可用。`build/Release/ocr_tests.exe --review` 在相同单词的 20 张构造图上复跑，19 次正确，1 次低分待确认，中位数 217.5 ms，P95 为 270 ms。此结果不等于通用识别率。
- `./scripts/package.ps1 -SkipBuild -Zip` 生成 1,023,361,089 字节便携包。ZIP 的 SHA-256 为 `f2c0e570d999e2eb7be2d603864b4322beb116d553365935918fd3575bf98bea`。目录和解压副本各校验 450 个文件，三个可执行文件和用户手册与本地版本一致。
- `scripts/lookup_smoke.py --region --focus-fixture` 在本机 Release 和解压包均通过。解压版另用临时配置和包内运行时连接本机 GGUF 复查语义。第一次测试检测到按键占用，保护逻辑停止了点击，输入空闲后重测。框选 for granted 270 ms 回填，确认后按短语查一次，514 ms 得到「视为理所当然」。干扰图 153 ms 返回候选，核对前后原句分别为 `Her persist@nt efforts finally paid off.` 和 `Her persistent efforts finally paid off.`，提交后一次请求 736 ms，得到「坚持不懈的」与正确整句。空白图 5 ms，未多发请求。
- 已从 `build/Release/ReadingAssistant.exe` 恢复静默托盘运行，日志显示本机模型加载完成。没有注入全局取词热键，未做实体键盘、微软拼音候选、混合 DPI 双屏与物理断网验收。发音仅核对了目标和生成音频，没有人工听音。

## Issue #1 取词与迷你窗口拖动

- 旧版在迷你窗口顶部距上沿 8 个逻辑像素处按下并移动，左上角停在 (8, 8)，预期 (20, 14)。迷你结果布局还会用词头行覆盖顶部拖动区。现在分别保留两行，使用鼠标捕获，沿用离开隐藏的拖动保护，按钮与缩放优先。
- 在标准 Release 入口运行 python scripts/lookup_smoke.py 连续三次通过。迷你输入、带 trying 结果的迷你标题与取词窗口均分两步移动，每步右移 12、下移 6 像素，松手后继续悬停位置不变。词头编辑、选中、撤销、提交与语言切换通过。CTest 14/14，Python 82/82。
- 嵌套构建目录启动超时，回到标准目录通过。一次复测受悬停消息干扰，已限制为左键按住时移动并补测。编译期间配置脚本测试一次超时，编译结束后全套重跑通过。
- 使用隔离实例与构造消息。未人工评估实体鼠标流畅度、跨屏缩放、剪贴板复制或真实阅读器取词。未改模型与提示词，未重测语义。

## 2026-12-20 Chrome 快速滚动与连续悬停取词

在独立 Chrome 配置中生成 200 行网页，Arial 24px、行高 60px，交替显示 approval is important for our team. 和 progress is important for our team. 分组版使用带 tabindex、autofocus 和 aria-label 的 role=group 容器，普通版去掉这些属性。没有选中文字。旧版分组页 ReaderProbe 连续三次返回 11，控件 50026 / 50030、pdf=false；实际程序打开迷你窗口。首次放开 OCR 后，上一条结果展开盖住指针，浏览器仍在前台，下一次返回 ocr issue=5 ms=0。调整自动摆放并在重新取词时收起未固定的普通浮窗。

复测用 Windows 模拟滚轮上下 9 格（页面每次滚动 900px），分别在 10、60、350ms 后发送 Ctrl + 鼠标中键。分组页在 scrollY 6100 和 7000 间来回，6/6 走 OCR，识别用时 153–272ms，不含滚轮等待；普通页在 0 和 900 间来回，3/3 走 UIA。核对屏幕与浮窗词头，均为交替的 progress、approval，模型日志成功。另在滚动后触发取词，55ms 后主动切换到第二个 Chrome 窗口，得到 capture issue=5 ms=0、capture switch=foreground selection，没有截图查询。旧日志没有原因字段，不能由耗时反推当时一定是切窗。

Release CTest 14/14，lookup_smoke.py --region 通过迷你窗口、语言切换、OCR 改词、保护区域和图片短语。未在原 GitHub 页面、实体滚轮、超长惯性滚动或跨屏复现，未改变主界面查询和模型提示词。

## 2026-12-20 鼠标侧键录入与全局取词

- 旧版运行新增设置测试，在解析单键 xbutton1 时失败。新版允许 xbutton1 / xbutton2 单按或搭配修饰键，键盘和中键沿用旧限制。
- Release 构建、CTest 14/14、Python 82/82 通过。运行 `python scripts/lookup_smoke.py --side-buttons`，在临时配置的设置窗口将取词和悬停分别设为侧键 4 和 5，保存后读回一致。三个输入框均能录入，重新录入时无取词，移出输入框后构造两次按下与松开，均被拦截，普通与悬停各触发一次。初版测试遇到窗口未绘制，已改成等待输入框可见。
- Windows mouse_event 和 SendInput 模拟侧键均阻塞，已终止测试实例。上述验证通过测试消息调用同一鼠标钩子，未覆盖硬件、驱动、实际浏览器导航或取词结果。实体复核可在浏览器打开 tests/fixtures/reading.html，将悬停快捷键留空，侧键 4 绑定取词，指向英文单词按一次，应出现取词浮窗且不后退。
- 便携包 450 项清单和 ZIP SHA-256 通过，包内程序通过相同窗口测试，已重新启动本机 Release。

## 2026-12-22 浮窗绘制与输入法代码整理

- 从 7b464d8 提取文字测量、换行处理及绘制，逐段比对这三段内容与原文件一致。移除主窗口未调用的剪贴板读取副本。共用组词判断，保留各入口提交逻辑。
- 首轮编译遗漏共用的 modeChipHint，改为 Popup 私有静态方法。原先只读 popup.cpp 的迷你标题、词典绘制、模式提示断言已随实现迁移。重新执行 ./scripts/build.ps1 -BuildDir build/maintenance 通过 14/14，python -m unittest discover -s tests 通过 82/82。
- 首次独立目录窗口测试超时。脚本以临时目录为工作目录，额外一层构建路径导致默认搜索找不到 prompts。将 prompts 复制到独立目录的 Release 下后通过。同步已验证的主程序到 build/Release，原有实例继续运行。
- python scripts/lookup_smoke.py 在常规入口与便携包均通过。用 duck 和 I saw a duck. 检查手改原句不被覆盖，重复词定位、中英文切换、标题选择、Esc 和单次提交符合预期。发布包 450 个文件和 ZIP 哈希校验通过。
- 未改取词算法、提示词或模型。未实测真实阅读器、微软拼音候选、跨屏缩放或模型语义。临时构建目录和旧程序备份的清理命令被环境策略拦截。

## 2026-12-22 GitHub v0.1.0 发布准备

首页用 samples/reading.html 的 3、4 键说明同句两个 duck 的期望词义，未新增模型语义实测。新增下载入口和版本文件名检查，首轮因 Windows 默认编码读取 CMakeLists.txt 失败，已指定 UTF-8。协作规范移到 docs/agent-workflow.md。

在隔离目录使用 Release 构建，仅放入 runtime/tesseract，以 scripts/package.ps1 -SkipBuild -SkipRuntime -Zip 生成 GitHub 包。64 个清单文件通过校验，lookup_smoke.py 验证窗口、提交和纠错通过。与本机完整版分开保存，未随附 LM Studio、CUDA、Piper、GGUF 或个人词典。未在全新 Windows 环境验证外部依赖安装。
