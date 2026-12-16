# 鼠标悬停取词（按键触发）

本项目新增一条**只在用户按快捷键时触发**的取词路径：不划选文字，把鼠标停在英文单词上按热键，助手读取指针下的单词及其前后句语境。它不监听鼠标、不自动推理，也不读取剪贴板。

## 行为

1. 按快捷键时先走原有 UIA 选区路径；有可用选区时行为完全不变。
2. 原选区为空（或焦点元素拿不到 TextPattern）时，才尝试悬停路径：用 `IUIAutomationTextPattern::RangeFromPoint` 读取指针所在文字，取指针下的英文单词。单词可包含字母、数字、内部撇号（`can't`、`don’t`）和内部连字符（`self-aware`）；指针落在标点、空白或文档边距时不猜词，原路径的「请先选中文字」或手动入口保持不变。
3. 语境与普通选区共用 `Snapshot` 与动态语境逻辑：以当前句为主体，同时尝试带入**完整的前一句和后一句**；总上下文仍受 UTF-8 `maxContextBytes`（1280）预算限制，按「当前句 → 前一句 → 后一句」优先保留，截断窗口边界的残句不采用。当前句单独够用时级别为「仅原句」，带入邻句后为「完整语境」。
4. 浮窗定位使用指针下单词的 UIA 屏幕矩形；浮窗内容、模式判断、载荷标记与普通查词一致。
5. 在表单 Edit 控件上悬停只取单词本身，不扩展到其他字段（与原选区路径一致）。

## 安全与保护

- 触发前后核对前台来源窗口、UIA 焦点元素、指针位置未变化；读完后指针若已离开该单词的矩形范围则放弃本次读取。
- 密码框、验证码/银行卡等敏感元数据、PDF 特征及 Edge PDF 分组文档仍按原有规则拦截；不会把敏感内容送去推理。
- 不调用 `OpenClipboard`/`GetClipboardData`/`SetClipboardData`/`SendInput`，不保存原文，不写正文日志。
- 仅调用一次 UIA，不新增常驻线程或鼠标钩子。

## 代码位置

- `src/capture/hover.h`：`hoverWordAt` / `hoverLocate` 纯函数，以及 `captureHover` / `captureHoverAt` UIA 入口。
- `src/capture/automation.cpp`：UIA `RangeFromPoint` 实现与 `capture()` 的无选区回退；沿用 WebView2 子进程窗口查找。
- `src/core/selection.cpp`：`locate(..., surround)` 新增可选参数，默认 `false` 保持原有动态语境行为；悬停路径传 `true` 取前后邻句。
- `tests/hover_tests.cpp`：42 项单元检查（单词边界/撇号/连字符、双侧邻句、重复词各自对齐、截断窗口、UTF-8 预算、非单词拒绝、空来源降级）。

## 验证记录

- 2026-12-16：`tests/hover_tests.cpp` 已加入 `CMakeLists.txt` 与 CTest（测试名 `hover`），`scripts/build.ps1` 全量构建与 CTest 11/11 通过。
- 2026-12-16（探针）：Edge 159 / Chrome 159 独立配置打开 `tests/fixtures/reading.html`，用 `SetCursorPos` 把指针移到 `trying` 上、无选区时调用 `ReaderProbe.exe --fixture`：新建浏览器未启用完整无障碍时第一次返回「请先选中文字」，Chrome 不重启第 2 次起成功；带 `--force-renderer-accessibility` 首次即成功（Edge 37.97 ms、Chrome 49.31 ms），取到 `trying` 与前后句语境。
- 尚未完成：真人鼠标悬停后按热键的端到端；Rodel Reader WebView2 悬停（当前环境未找到安装）；多显示器/混合 DPI 下的指针坐标与浮窗锚点；无 TextPattern 的阅读器仍走手动粘贴。

## 接入位置

- 主程序取词路径 `capture()` 在选区为空或该元素不支持 TextPattern 时自动回退到指针悬停路径；有可用选区时行为完全不变。

## 使用与限制

- 当前仅在支持 UIA TextPattern 的界面可用（Edge/Chrome 网页、Chrome 内置 PDF、已适配的 Rodel WebView2 文档）；扫描件、图片、无 TextPattern 的阅读器仍提示手动复制或粘贴。
- 本功能要求按键触发；程序不会因为鼠标移动或停留而自动查询。
- 如果光标停在两个单词之间，取词结果取决于 UIA 返回的字符偏移；落在空白或明显在单词矩形外时不会强行选词。
