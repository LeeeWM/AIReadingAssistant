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

## 支持矩阵总览（2026-12-16）

状态只覆盖本机已实测的版本与文档样本；未实际跑过的环境明确标为「未测试」，不计为成功。同一应用的网页与内置 PDF 分开记录，HTML 构造页见 [tests/fixtures/reading.html](../tests/fixtures/reading.html)，PDF/EPUB 见 `output/pdf/ReaderLab.*`。

| 应用与版本 | 文档类型 / 样本 | 取词方式 | 结果 | 已知限制与证据 |
|---|---|---|---|---|
| Edge 159.0.4402.55 | 普通网页：duck×2、granted、for granted、跨行整句、空选区、表单、密码框 | UIA TextPattern | 已验证（16 例网页探针；浮窗端到端） | 焦点与剪贴板序号不变；见「普通网页」「真实 Edge 网页端到端」 |
| Chrome 159.0.8154.59 | 普通网页：同类 8 类样本 | UIA TextPattern | 已验证（网页探针 + 浮窗回归） | 表单只取选区、密码框拦截；见「Chrome 网页回归」 |
| Edge 159.0.4402.55 | 内置 PDF（ReaderLab.pdf 两页） | UIA TextPattern | 部分验证：自动路径受阻，手动回退可用 | UIA 选区错位，已保守拦截并打开手动复制粘贴；见「Edge 文本 PDF」 |
| Chrome 159.0.8154.59 | 内置 PDF（ReaderLab.pdf 正文与右栏） | UIA TextPattern | 部分验证：单词可自动取词 | 跨行整句、跨栏整段未测；见「Chrome 内置 PDF」 |
| Rodel Reader 2.2611.3.0 | EPUB（ReaderLab.epub，granted） | WinUI + WebView2 子进程 UIA | 部分验证：EPUB 单词/完整语境通过 | 仅实测一个 EPUB 样本；无 TextPattern 的 WinUI 阅读器退回手动；见「Rodel Reader EPUB」 |
| Firefox 162.0 | 网页 / PDF | — | 未测试 | 已安装但未做取词实测 |
| Microsoft Word | DOCX | — | 未测试 | 已安装但未做取词实测 |
| Drawboard PDF / PDFgear | PDF | — | 未测试 | 已安装但未做构造文档复核 |
| 其他文本编辑器 / 原生阅读器 | TXT / 其他 | — | 未测试 | 无 TextPattern 时走「无法读取选区」与手动入口 |
| 多显示器 / 混合 DPI | 任意 | — | 未测试 | 浮窗定位代码按选区所在显示器工作区夹取，未做真实多屏回归 |
| 真实键盘热键 | 全局 `Ctrl+Alt+Q` 及设置窗口改键 | RegisterHotKey | 未验证（设置窗口单元测试通过） | 本机合成键事件不进入前台窗口，真实按键需人工确认；见 decisions.md |
