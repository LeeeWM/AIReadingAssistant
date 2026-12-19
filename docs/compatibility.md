# 真实应用取词矩阵

2026-12-15 在本机 Windows 11 上验证。数据见 [16 条网页探针实测](../benchmarks/web-capture.json)。每例调用一次 64 位 Release 探针，从创建 UIA 对象到核对焦点结束计时，排除进程启动和推理。下表为单次耗时，不代替长期统计。

## 普通网页

在 Edge 159.0.4402.55 和 Chrome 159.0.8154.59 的独立测试配置中打开[本地 HTML](../tests/fixtures/reading.html)。Edge 两个 duck、Chrome granted 通过鼠标双击选中，其余含网页数字键创建的真实浏览器选区。探针均通过 UIA TextPattern 读取，无扩展或页面脚本向探针传递答案或偏移。结果按 UTF-16 半开区间记录。

| 样本 | 实际选区与句内位置 | Edge ms | Chrome ms | 结果 |
|---|---|---:|---:|---|
| 第一个 duck | duck [12,16) | 36.61 | 35.14 | 原句匹配 |
| 第二个 duck | duck [22,26) | 36.02 | 36.99 | 原句匹配 |
| 单词 | granted [24,31) | 40.80 | 36.47 | 原句匹配 |
| 短语 | for granted [20,31) | 46.05 | 36.56 | 原句匹配 |
| 提案整句 | The proposal … changed. [0,84) | 36.04 | 34.63 | 换行后原句完整 |
| 空选区 | 无 | 30.69 | 28.12 | 提示先选中文字 |
| 表单 | charge [0,6) | 36.73 | 32.41 | 仅选区，显示无语境 |
| 密码框 | 不读取 | 24.27 | 24.10 | 读取前拦截 |

上述实测均未改变前台窗口和系统剪贴板序号。正常样本有选区屏幕矩形，前后邻文可获取，拼回后逐字核对。仅发当前句，未声称有完整语境。探针不读取剪贴板数据。快速重复选词可用，滚动、关闭和真实推理另行验收。

初测 Chrome 独立输入框曾把标签拼进原句（起点 5），已改为遇到 Edit 只取选区。Chrome 中文输入法组合态可能截获 P 键，改为直接双击测试密码框。Edge 有一次快捷选词未生效，截图确认原选区未移动，双击第二处并用新的独立测试配置复核。测试按真实高亮计数。

## 复现

1. 在项目根目录运行 `.\scripts\build.ps1`。打开试读页，用鼠标双击、拖选或按示例数字键。测试输入框只含构造数据。
2. 可在终端执行 `Start-Sleep -Seconds 5; .\build\Release\ReaderProbe.exe --fixture`，在五秒内回到测试页选中目标。无参数只输出诊断数值；`--fixture` 只回显预定义构造文本范围，不保存到磁盘。
3. 核对 issue、focus、clipboard_unchanged、rect、前后文长度、选区起止、模式和语境。不可将人工粘贴统计为自动取词。

## Edge 文本 PDF · 自动取词受阻

在同版本 Edge 内置 PDF 查看器中打开自制两页文本 PDF，鼠标双击或拖选并目视核对。由 [生成脚本](../tests/fixtures/make_documents.py) 生成 PDF 和 EPUB，开发环境使用 Python、ReportLab 4.4.10 和 pypdf 6.21.4。运行 `python tests/fixtures/make_documents.py` 后打开 `output/pdf/ReaderLab.pdf`。已用 Poppler 核对两页排版及文字可选性。

| 目视高亮 | 修复前 UIA 结果 | ms |
|---|---|---:|
| 前一个 duck | as a [17,21)，复测相同 | 49.54、44.03 |
| 后一个 duck | flew [27,31) | 44.57 |
| for granted | [24,35)，正确范围应为 [20,31) | 45.10 |
| 跨行提案整句 | 偏移到 [6,89)，多读了后文 | 40.52 |
| 左栏 inter- 换行 national | 返回 onal group met 加尾空格，起点 13 | 45.18 |
| 右栏 signal | 返回的起点为 3，和高亮不符 | 42.00 |
| 空选区 | 正确提示先选择 | 30.37 |

焦点与剪贴板序号全部不变，但 UIA 自身的选区和邻文可自洽地指向错误文字，且偏差随位置变化。不能减去固定偏移量。当前保守拦截 PDF 特征及相同的页分组结构，普通分组文档也可能被降级。修复后再次选择第二个 duck，33.78 ms 提示手动复制粘贴，未读取正文或调用模型。空选区复测 34.16 ms。下一步需独立验证阅读器适配，不能用网页成绩替代 PDF 验收。

## Chrome 内置 PDF · 可选中文本实测（2026-12-16）

在同一份自制 `output/pdf/ReaderLab.pdf`（Chrome 159.0.8154.59，`build/chrome-pdf` 独立配置）中用鼠标双击选中正文和右栏文字，UIA 读取结果与高亮一致：

| 目视高亮 | UIA 结果 | 探针 ms | 浮窗与日志 |
|---|---|---:|---|
| 正文 `for`（`He took her silence for granted.`） | 选区 `for`，`verified=true`，原句完整，`rect=true` | 34.23 | 浮窗「for／仅原句」：「把她的沉默当作理所当然。」0.46 s；capture issue=0 32 ms，query tpl=word ok |
| 右栏 `signal`（`No one saw the signal.`） | 选区 `signal`，`verified=true`，原句完整，`rect=true` | 34.12 | 浮窗「signal／仅原句」：「信号：指传递信息或引起注意的标记或手势。」0.50 s；capture issue=0 20 ms |

两次读取焦点与剪贴板序号不变，未触发复制回退。Chrome 内置 PDF 的 UIA 选区在本次正文与右栏单词样本中正确；跨行整句与跨栏整段的 Chrome 样本未测，Edge 内置 PDF 的错位拦截仍保留（见上节）。PDF 阅读器自动取词仍受文档/版本差异影响：若返回错位或无法读取，程序继续按现有规则拦截并打开手动复制粘贴入口。

## Rodel Reader EPUB · 自动取词已适配（2026-12-16）

在 Rodel Reader 2.2611.3.0 打开 `output/pdf/ReaderLab.epub`，鼠标双击 `granted` 后目视有高亮。该阅读器用 WinUI + WebView2，页面窗口在子进程 `msedgewebview2.exe` 的顶层 `Chrome_WidgetWin_1` 中，桌面 UIA 焦点先落在 WinUI 桥接 Pane，旧实现会返回「无法读取选区」。现对与来源窗口进程存在父子关系的 WebView2 浏览器窗口，读取其中真正有键盘焦点的文档并提取 TextPattern 选区；读取前后仍核实来源窗口、焦点和同一选区，未加入剪贴板访问。

| 样本 | UIA 结果 | 探针 ms | 浮窗与日志 |
|---|---|---:|---|
| `granted`（`He took her silence for granted.`） | 选区 `granted`，`verified=true`，前后文来自同一文档，`rect=true` | 62.55 | 浮窗「granted／完整语境」：「他把她对他的沉默视为理所当然。 / He took her silence for granted.」0.83 s；capture issue=0 60 ms，query tpl=idiom ok 835 ms |

限制：目前只实测了 EPUB 与 Rodel Reader；WebView2 分支要求焦点元素带 TextPattern 且来源窗口仍在前台。没有 TextPattern 的 WinUI/原生阅读器仍走「无法读取选区」提示和手动复制粘贴入口。Rodel 的选区文字不含相邻标点（UIA 返回 `granted`），定位按实际选中文字核对。

## Chrome 网页回归（2026-12-16）

新独立配置 `build/chrome-ui` 打开 `tests/fixtures/reading.html`，用 DevTools 协议建立真实 DOM 选区，再用 UIA 聚焦文档后调用 `ReaderProbe.exe --fixture`。重点样本均 `issue=0/focus=true/clipboard_unchanged=true/verified=true`：

| 样本 | 选区与位置 | 探针 ms | 结果 |
|---|---|---:|---|
| 第一个 duck | duck [12,16) | 27.57 | 原句定位正确 |
| 第二个 duck | duck [22,26) | 30.27 | 与第一个 duck 不同选区，未串用 |
| granted | granted [24,31) | 28.60 | 原句定位正确 |
| for granted | for granted [20,31) | 26.02 | 模式 Phrase |
| 提案整句 | The proposal … changed. [0,84) | 26.90 | 跨行原句完整 |
| 空选区 | 无 | 20.48 | 提示「请先选中文字」 |
| 独立输入框 charge | charge [0,6) | 19.94 | 仅选区，无语境 |
| 密码框 | 不读取 | 15.04 | 读取前拦截 |

另用测试钩子走完整浮窗：Chrome 第二个 `duck` 显示「名词，鸭子，指代飞过的那只鸟而非动作」，0.57 s，日志 capture issue=0 13 ms、query tpl=repeated ok 574 ms；焦点与剪贴板未变。Chrome 的 UIA 仍是普通网页主路径，WebView2 子进程分支只在普通焦点链路无 TextPattern 时启用。

## Firefox 162.0.1 网页（2026-12-16）

独立临时配置（`--marionette`，未使用负责人日常配置），打开 `tests/fixtures/reading.html`，通过页面自带 `selectSample()` 在真实 DOM 建立选区后调用 `build\Release\ReaderProbe.exe --fixture`。构造样本，不含私人内容。

| 样本 | 选区与结果 | 探针 ms | Rect | 结果 |
|---|---|---:|---|---|
| 第一个 duck | `duck`，span [96,100)，verified=true，level=Full | 45.96 | true | 原句定位正确 |
| 第二个 duck | `duck`，span [106,110)，verified=true | 27.23 | true | 独立定位，不串用 |
| granted | `granted`，span [76,83)，verified=true | 53.50 | **false** | 定位正确，但 UIA 未返回选区矩形 |
| for granted | span [72,83)，mode=Phrase | 22.67 | true | 通过 |
| 提案整句 | 整句 span [121,205)，mode=Sentence | 27.63 | true | 跨行原句完整 |
| 引号短语 | `“How thoughtful,”`，mode=Phrase | 25.83 | true | 通过 |
| 独立输入框 charge | 仅选区 `charge`，level=None | 25.32 | true | 与 Chrome/Edge 一致 |
| 密码框 | issue=3 受保护区域，已停止读取 | 17.47 | false | 读取前拦截 |
| 空选区 | issue=1 请先选中文字 | 50.22 | false | 通过 |

所有样本 `focus=true`、`clipboard_unchanged=true`，正常样本 `issue=0`。限制：① 首次通过脚本建立的选区在 Firefox 刚获得前台时 UIA 返回 `ranges=0`（第二次起正常；Marionette 鼠标双击方式首击同样为空），真实鼠标操作需人工确认；② `granted` 一处选区定位正确但 `GetBoundingRectangles` 为空（`rect=false`），浮窗只能走无选区矩形的兜底定位，实际位置未截图核对；③ 测的是 DOM 脚本选区，不是物理鼠标拖动。

## Firefox 内置 PDF（pdf.js）：保守拦截（2026-12-16）

同一版本 Firefox 打开 `tests/fixtures/compat/reading-selectable.pdf`（pdf.js 查看器），通过查看器文本层建立 DOM 选区后运行探针：

| 样本 | 探针结果 |
|---|---|
| `duck` / `trying` | `issue=11`「此文档的选区位置可能偏移，请手动复制粘贴原句」，`pdf=true`、`ranges=1`、`rect=false`，约 22–25 ms |
| 首次 `granted` | `issue=1`（窗口刚获得焦点时的 harness 现象，同上） |

结论：Firefox 内置 PDF 与 Edge 内置 PDF 一样被 `unsafeDocument`（`pdf=true`）保守拦截并打开手动粘贴入口，不计为自动取词通过；保留手动路径。

## Microsoft Word 16.0.20326.20468（2026-12-16）

Office 2021（Word 16.0，`reading.docx` 只读打开，兼容模式），用 Word COM `Range.Select()` 建立真实文档选区，再运行探针；另用测试钩子走完整浮窗。

初测发现：`issue=0` 但 `verified=false`、`before=0/after=0`、`controls=[50030,50030,50004]`——Word 的 Document TextPattern 对选区返回的 enclosing element 是 Edit，被通用的「Edit 只取选区」规则误判（Chromium 表单需要这条规则防止拼入标签）。修复：`selectionOnlyRange(foundEdit, provider, enclosing)` 只在 `provider != Document` 或 focused 本身是 Edit 时按输入框处理；Document provider 继续读并核对前后文（新增 `selection_tests` 断言，CTest 11/11）。

修复后探针快照：

| 样本 | 选区 | 结果 | 探针 ms |
|---|---|---|---:|
| granted | `granted`，verified=true，level=Full，before=62 / after=197 | 原句与邻句正确 | 69.81 |
| trying（100%） | `trying`，上下文 `He took her silence for granted.\rShe found his attitude rather trying.` | 定位正确 | 58.04 |
| 130% 缩放下的 trying | `trying`，verified=true，level=Full | 定位正确 | 73.38 |
| 提案整句（跨行） | `The proposal … changed.\r`，mode=Sentence，verified=true | 跨行整句完整（带段末 `\r`） | 59.22 |
| 第一个 duck | `duck`，span [12,16)，原句完整 | 独立定位 | 64.03 |
| 第二个 duck | `duck`，span [22,26) | 与第一个不串用 | 58.00 |

浮窗端到端（`READING_ASSISTANT_TEST_HOOK=1`，真实 `llama-server`）：`app.log` 记录 `capture issue=0 ms=85`、`query tpl=word status=ok total_ms=931 first_ms=562 tokens=35`；截图核对浮窗：`granted /ˈɡrɑːntɪd/`、词性 adj.、本句义「理所当然的」、用法 `take ... for granted: 把……视为理所当然`、整句「他把她的沉默当成了理所当然。」、0.93 s，词典区正常。焦点与剪贴板序号不变。限制：Word 返回的选区/上下文含段落标记 `\r`（已在探针 JSON 中转义输出，`locate()` 按空白处理）；页面缩放只测 100% 与 130%，未测打印布局/其他视图。

## Chrome 内置 PDF 跨行 / 跨栏（2026-12-16）

Chrome 159.0.8154.59，独立配置 `build\chrome-compat`，打开 `tests/fixtures/compat/reading-selectable.pdf`；用 CDP `Input.dispatchMouseEvent` 做真实双击/拖拽（坐标按 100% 缩放、视口 1234×855 校准）：

| 操作与目视目标 | 探针结果 | ms | 结果 |
|---|---|---:|---|
| 双击第一个 `duck` | `selected="duck"`，span [12,16)，原句完整 | 32.19 | 通过 |
| 双击第二个 `duck` | `selected="duck"`，span [22,26) | 31.90 | 通过，不串用 |
| 双击 `granted` | `selected="granted"`，level=Full，带前一句 | 57.84 | 通过 |
| 拖选跨行提案整句 | `selected="The proposal … adopted\r\nafter the evidence changed.\r"`，mode=Sentence | 32.52 | 跨行完整、未串栏 |
| 双击左栏 `group` | `selected="group"`，上下文 `LEFT COLUMN\r\nThe group met at dawn.` | 33.78 | 无右栏内容 |
| 双击右栏 `signal` | `selected="signal"`，上下文 `No one saw the signal.` | 30.93 | 无左栏内容 |
| 拖选右栏两行 | `A train left the station.\r\nNo one saw the signal.\r`，含右栏标题，不含左栏 | 32.37 | 通过 |
| 拖选左栏 `The inter- / national` | span [0,36)，mode=Sentence；拖拽终点少取了句末句号 | 33.41 | 记限制，不计通过 |

所有有效样本 `issue=0 / verified=true / rect=true / focus=true / clipboard_unchanged=true`。限制：PDF 选区与上下文里带 `\r\n` 行分隔和行尾 `\r`（整句选中时 mode 仍为 Sentence）；跨行单词的拖选取决于拖拽终点，漏句号时会按残句/短语处理；浏览器窗口无法模拟人工鼠标速度，仅为受控输入。

## 悬停取词（真实页面：Edge / Chrome，2026-12-16）

在独立测试配置打开 `tests/fixtures/reading.html`，用 CDP 取 `trying` 的页面坐标，再用 `SetCursorPos` 把系统指针移到单词中央（确认 `WindowFromPoint` 为 `Chrome_RenderWidgetHostHWND`、页面 `elementFromPoint` 为 `p#one`），清空选区后调用 `ReaderProbe.exe --fixture`：

- 新建浏览器进程、未启用完整无障碍时：第一次悬停探针返回 `issue=1`「请先选中文字」（Chrome/Edge 均如此）；Chrome 不重启连续再试，第 2、3 次起 `issue=0`、`verified=true`、`selected="trying"`、span [46,52)、上下文为「再按助手的快捷键查看中文释义。\nShe found his attitude rather trying.\nHe took her silence for granted.」（含前后句，符合悬停双语境设计）。
- 带 `--force-renderer-accessibility` 启动时首次即成功：Edge 37.97 ms、Chrome 49.31 ms，`rect=true / focus=true / clipboard_unchanged=true`。
- 结论：悬停在 Chromium 系浏览器依赖无障碍文本树（冷启动第一次可能落空，第二次起可用）；未测 Rodel Reader 悬停（当前环境未找到 Rodel Reader 安装），也未用真人鼠标做悬停回归。

## Drawboard PDF 6.94.5.0 · 自动取词不可用，手动表单回退（2026-12-16，负责人手动实测）

在 Drawboard PDF 6.94.5.0（Appx）中打开文档、划词后按 `Ctrl+Alt+Q`：程序直接弹出「手动查询」表单，顶部提示「无法读取选区，请手动粘贴。暂不支持图片和扫描件。」，没有显示错误选区，也没有调用模型。结论：Drawboard 的 UIA 不提供可用的 TextPattern 选区，自动取词判为不可用，走现有 `Unsupported` → 手动粘贴降级路径；不属于选区错位，无需另加应用专属拦截规则，不计为自动取词通过。限制：未取到 Drawboard 的 UIA 诊断（`controls/ranges`）；手动表单粘贴查询未在本应用内单独记录耗时。


## 悬停取词边界与冷启动重试（2026-12-16 晚）

**冷启动第一次悬停失败已修**：独立测试配置、不带 `--force-renderer-accessibility` 的 Edge 冷启动后，第一次 `ReaderProbe.exe --fixture` 悬停在 `granted` 上返回 `issue=1`（74.82 ms），第二次起 `issue=0`（41.33 ms）。在悬停路径（`captureHoverAt`）对 Chromium 根窗口（`Chrome_WidgetWin_1`）的空/不支持/切换结果做**一次 150 ms 重试**，不常驻、不自动查询、指针未移动；其他应用不重试。修后全新配置复测：首次 `issue=0 / verified=true / rect=true / selected="granted" / span [62,69)`，269.93 ms（含 150 ms 重试等待），后续 44.57 ms、43.68 ms。新增 `shouldRetryHover` 单测 12 项（`hover_tests` 53→63 项）。

**边界场景实测**（Edge 159 与 Chrome 159 独立测试配置打开 `tests/fixtures/reading.html`；指针由 CDP 页面坐标 + `SetCursorPos` 真实移动，窗口置前；探针均 `focus=true / clipboard_unchanged=true`，不读取剪贴板）：

| 场景 | Edge 结果 | Chrome 结果 |
|---|---|---|
| 有选区 `for granted`，指针停在 `trying` 上 | 读选区 `for granted`，mode=Phrase，31.70 ms（选区优先，不误取指针词） | 同，35.09 ms |
| 无选区，指针停在 `granted` | `granted` span [62,69)，level=Full，前后句完整，38.07 ms | 同，48.32 ms |
| 无选区，指针停在页面空白边距 | `issue=1` 请先选中文字，不取词、不触发查询，224.64 ms（含 Chromium 150 ms 重试） | `issue=1`，250.46 ms |
| 独立输入框 `charge`（聚焦） | `charge`，level=None，mode=Word，25.26 ms | 同，30.79 ms |
| 密码框 | `issue=3` 受保护区域，读取前拦截，22.08 ms | `issue=3`，18.92 ms |
| 图片（`build/hover-image.html` 指向构造扫描图） | `issue=1`，不取词，195.30 ms | `issue=1`，198.05 ms |

**Microsoft Word 16.0**（`tests/fixtures/compat/reading.docx` 只读打开，COM `Range.Select()` 与 `Window.GetPoint` 定位真实指针）：无选区指针在 `granted` 上取到 `granted`（`verified=true / rect=true / clipboard_unchanged=true`，85.75 ms，前后句完整）；选中 `trying` 后指针移到 `granted` 仍读选区 `trying`（39.50 ms）；指针移到页面空白 `issue=1`（46.76 ms）。Word 文档无密码框/独立输入框/图片样本，这三类不适用。

**Firefox 162.0.1**（独立临时配置，真实鼠标双击建立选区）：无选区悬停在 `He took her silence for granted.` 上取到 `for`（指针略偏左，`issue=0 / verified=true / rect=true`，93.69 ms），但 UIA 返回的文档文本段落间没有换行/空格，`locate()` 把整页当成一个句子，`context` 含整页文字（限制，不计为语境正确）；双击选中 `granted` 后指针移到 `trying` 仍读选区 `granted`（31.77 ms）；独立输入框悬停返回 `issue=1`（Firefox 不提供该 Edit 的 RangeFromPoint 文本，不误触发，回落手动）；密码框 `issue=3` 读取前拦截（30.99 ms）；空白 `issue=1`（35.55 ms）。所有样本 `focus=true / clipboard_unchanged=true`。

**未验证/限制**：实体键盘在以上窗口按主热键（本测试用探针/测试钩子等价路径）；多显示器与 125%/150% 缩放；Firefox 图片悬停（空白已测，图片未单独测）；Word 的输入框/密码框/图片（文档无此类对象）；Firefox 悬停语境整页问题未改（只影响 Firefox 悬停语境粒度，不影响取词，不扩大改动面）。

## 本轮未测试项（需负责人手动）

- **PDFgear**：本机未找到安装（卸载注册表项、Appx、Program Files、开始菜单均无），未测试。
- **多显示器 / 混合 DPI**：本机当前仅一台 1920×1080、100% 缩放显示器；修改系统缩放属于改动系统设置，本轮未做。100%/125%/150% 与外接屏需负责人手动。
- **Rodel Reader**：本轮未找到安装，EPUB 选区按上一节 2026-12-16 早期记录。

## 支持矩阵总览（2026-12-16）

状态只覆盖本机已实测的版本与文档样本；未实际跑过的环境明确标为「未测试」，不计为成功。同一应用的网页与内置 PDF 分开记录，HTML 构造页见 [tests/fixtures/reading.html](../tests/fixtures/reading.html)，PDF/EPUB 见 `output/pdf/ReaderLab.*`。

| 应用与版本 | 文档类型 / 样本 | 取词方式 | 结果 | 已知限制与证据 |
|---|---|---|---|---|
| Edge 159.0.4402.55 | 普通网页：duck×2、granted、for granted、跨行整句、空选区、表单、密码框 | UIA TextPattern | 已验证（16 例网页探针；浮窗端到端） | 焦点与剪贴板序号不变；见「普通网页」「真实 Edge 网页端到端」 |
| Chrome 159.0.8154.59 | 普通网页：同类 8 类样本 | UIA TextPattern | 已验证（网页探针 + 浮窗回归） | 表单只取选区、密码框拦截；见「Chrome 网页回归」 |
| Edge 159.0.4402.55 | 内置 PDF（ReaderLab.pdf 两页） | UIA TextPattern | 部分验证：自动路径受阻，手动回退可用 | UIA 选区错位，已保守拦截并打开手动复制粘贴；见「Edge 文本 PDF」 |
| Chrome 159.0.8154.59 | 内置 PDF（reading-selectable.pdf：duck×2、granted、跨行整句、左/右栏、右栏两行） | UIA TextPattern | 已验证（探针；跨行整句与跨栏取词不串栏） | PDF 选区带 `\r\n`；跨行连字符拖选漏句号；见「Chrome 内置 PDF 跨行 / 跨栏」 |
| Rodel Reader 2.2611.3.0 | EPUB（ReaderLab.epub，granted） | WinUI + WebView2 子进程 UIA | 部分验证：EPUB 单词/完整语境通过 | 仅实测一个 EPUB 样本；当前环境未找到安装，悬停未测；无 TextPattern 的 WinUI 阅读器退回手动；见「Rodel Reader EPUB」 |
| Firefox 162.0.1 | 网页 reading.html：duck×2、granted、for granted、跨行整句、引号短语、输入框、密码框、空选区 | UIA TextPattern | 已验证（探针，DOM 脚本选区） | 首次焦点后的选区 ranges=0（第二次起正常）；granted 处 rect=false；见「Firefox 162.0.1 网页」 |
| Firefox 162.0.1 | 内置 PDF（pdf.js，reading-selectable.pdf） | UIA TextPattern | 保守拦截：`pdf=true` → 手动粘贴入口 | issue=11，不计为自动取词通过；见「Firefox 内置 PDF」 |
| Microsoft Word 16.0.20326.20468 | DOCX（reading.docx：duck×2、granted、trying、跨行整句），100% 与 130% 缩放 | 文档 TextPattern | 已验证（探针 + 浮窗端到端 granted 0.93 s） | 修复 enclosing=Edit 误判后取得完整语境；上下文含 `\r`；见「Microsoft Word」 |
| Drawboard PDF 6.94.5.0（Appx） | PDF | UIA TextPattern | 部分验证：自动取词不可用，手动查询表单正常弹出 | 负责人手动实测 2026-12-16：划词按热键直接弹「手动查询」，提示无法读取选区；见「Drawboard PDF」 |
| PDFgear | PDF | — | 未测试（本机未安装） | 卸载注册表、Appx、Program Files、开始菜单均未找到 |
| 其他文本编辑器 / 原生阅读器 | TXT / 其他 | — | 未测试 | 无 TextPattern 时走「无法读取选区」与手动入口 |
| 悬停取词（Edge 159 / Chrome 159 网页） | 指针停在单词 / 空白 / 输入框 / 密码框 / 图片；有选区时指针在别处 | UIA RangeFromPoint（无选区回退） | 已验证：冷启动首次由 150 ms 重试兜底；有选区优先；密码框拦截；空白/图片不取词 | 独立测试配置 2026-12-16 晚：Edge/Chrome 6 场景全过；Rodel 未测；见「悬停取词边界与冷启动重试」 |
| 悬停取词（Word 16.0 / Firefox 162 网页） | 指针停在 granted / 选区 trying 指针 granted / 空白；Firefox 另测输入框/密码框 | UIA RangeFromPoint | 部分验证：Word 正常；Firefox 单词悬停可取但语境为整页文本 | Word 未选区取 granted（85.75 ms，verified=true）、选区优先、空白空；Firefox 输入框悬停返回 issue=1（不取词）、密码框 issue=3、整页上下文为限制；见「悬停取词边界与冷启动重试」 |
| 扫描 PDF（reading-scanned.pdf） | 整页图片 PDF | 本地英文 OCR | Chrome 125% 已测 | 两处 duck、granted、trying 命中，见 2026-12-19 记录 |
| 多显示器 / 混合 DPI | 任意 | — | 未测试（需负责人手动） | 本机仅单屏 1920×1080 100%；不改系统缩放；浮窗定位夹取逻辑未做真实多屏回归 |
| 真实键盘热键 | 全局 `Ctrl+Alt+Q` 及设置窗口改键 | RegisterHotKey | 未验证（设置窗口单元测试通过） | 本机合成键事件不进入前台窗口，真实按键需人工确认；见 decisions.md |

## 2026-12-18 取词与就地改字复测

以下为当前程序的自动取词结果。上面早期 UIA 探针的空选区结果只覆盖文本读取阶段。

| 实际来源 | 构造输入 | 所见结果 |
|---|---|---|
| Chrome 独立测试配置，启用无障碍树 | `reading.html` 按 1 选中 trying | 选区耗时 16 ms，本句义为「令人厌烦的」。鼠标点词头后可编辑，Esc 恢复 |
| Windows 原生 EDIT | 选中「新柏拉图主义」 | 选区耗时 88 ms，译为 Neoplatonism，词典与发音跟随英文 |
| Chrome 密码输入框 | 同页按 P | 拦截，无 OCR、无模型调用 |
| 无文本层的位图窗口 | 26 px 英文句、独立 Persistent、9 px 小字、纯白 | 前三项命中目标，小字按需放大，空图给出输入入口 |
| 带干扰线的位图 | persistent | 识别为 persist@nt，先停在确认态，改词后才查询 |

使用助手测试实例向真实前台窗口发起和取词键相同的请求。网页、原生选区读取前后剪贴板序号一致。表内耗时是本机单次取词，不含推理。

## 2026-12-19 Chrome 扫描 PDF

用 Chrome 独立测试配置、启用无障碍树打开 `tests/fixtures/compat/reading-scanned.pdf#zoom=125`。确认指针处属于测试窗口后，用测试消息走同一取词入口。四次剪贴板序号都不变。真实本地模型得到以下结果。

| 目标 | 预期与实际 | 首轮 OCR 耗时 |
| --- | --- | --- |
| She saw him **duck** as a duck flew past. | 第一处为动词「低头」，命中 | 344 ms |
| She saw him duck as a **duck** flew past. | 第二处为名词「鸭子」，命中 | 636 ms |
| He took her silence for **granted**. | 「视为理所当然」，命中 | 388 ms |
| She found his attitude rather **trying**. | 「令人厌烦的」，命中 | 325 ms |

本轮刻意不装词典，核对实际指向的单词。装有匹配的短语词典时 granted 可能扩成 for granted。各次 OCR 计时独立于 UIA 与模型首字。
