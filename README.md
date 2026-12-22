# AIReadingAssistant · 本地 AI 阅读助手

在 Windows 上读英文网页、论文或技术文档时，选中一个词，按 **Ctrl + Alt + Q**，在原文旁查看它在这句话里的意思。也可以把鼠标停在生词上，直接用鼠标侧键查词。

[下载 Windows x64 版](https://github.com/LeeeWM/AIReadingAssistant/releases/latest) · [首次配置](docs/user-manual.md) · [阅读器兼容性](docs/compatibility.md) · [版本与打包说明](docs/release.md)

## 同一句话，两个 duck

> She saw him **duck** as a **duck** flew past.

第一个 **duck** 是动词，指他低头躲闪。第二个 **duck** 是名词，指飞过去的鸭子。遇到这种一词多义的情况，助手会尽量读取选区附近的原文，让本机模型结合上下文解释你指的那一处。

想自己试试？用浏览器打开解压目录里的 `samples/reading.html`，按数字键 `3` 选中第一个词，再按取词快捷键。换成数字键 `4`，比较第二次的解释。源码中的[同一份测试页](tests/fixtures/reading.html)也可以下载到本地打开。

| 原文旁查词 | 随时输入或粘贴 |
| --- | --- |
| ![取词浮窗，可点词头纠错](docs/design-brief/images/round6/result-after.png) | ![迷你窗口及最近查词](docs/design-brief/images/round6/mini-after.png) |

## 阅读时怎么用

| 你想做什么 | 操作 |
| --- | --- |
| 看懂一段话 | 选中短语或整句按 `Ctrl+Alt+Q`。需要分析语气或理解术语时，切换到「细读」或「概念」 |
| 查扫描件里的英文 | 指向单词按取词键。查多个词时按 `Ctrl+M`，点「框选识别」，圈出文字，核对后回车 |
| 修正识别结果 | 点击浮窗左上角的词或按 `F2`，修改后按 `Enter` 重查，按 `Esc` 撤销编辑 |
| 查中文的英文说法 | 按 `Ctrl+M`，输入「新柏拉图主义」并回车。朗读、词典和收藏使用译出的英文词条 |
| 继续对照原文 | 拖动浮窗顶部留白让开原文，点「固定」保留结果。值得复习的词可以收藏，之后从生词本导出 CSV |

习惯用鼠标？打开「设置 → 全局快捷键」，点取词快捷键输入框，按侧键 4 或 5 并保存。绑定后，该键原有的浏览器前进或后退操作会被拦截。

## 第一次运行

**运行环境**　已在 Windows 11 x64 和 NVIDIA 显卡上实测。推荐模型约 3.1 GB，常驻显存实测约 4.3–4.6 GB。

1. 在 [Releases](https://github.com/LeeeWM/AIReadingAssistant/releases/latest) 的 Assets 中下载 `ReadingAssistant-0.1.0-win-x64.zip`，完整解压。在解压目录打开 PowerShell，运行 `.\verify.ps1` 校验文件。
2. **GitHub v0.1.0 包含英文 OCR，需自备 AI 运行环境。** 准备 llama.cpp CUDA 12 后端的 `llama-server.exe`、配套 CUDA 运行库和 `Qwen3.5-4B-Q5_K_M.gguf`。已有 LM Studio 环境可先试自动发现。路径不匹配时，按[使用手册](docs/user-manual.md)设置 `engine`、`vendor` 和 `model`。包内的 `configure.ps1` 仅适用于已把运行库放入包内的情况。
3. 双击 `ReadingAssistant.exe`。默认静默启动，单击系统托盘图标可打开主界面，查看模型状态和快捷键。升级前请先从托盘退出旧版。

## 离线使用与隐私

准备好本机模型和运行库后，可以[断网查词](docs/offline-acceptance.md)。图片识别目前只支持英文。部分阅读器无法提供完整上下文，遇到歧义时可在迷你窗口补充原句。

- 查询历史默认关闭。配置和学习数据保存在 `%APPDATA%\ReadingAssistant\`。需要基础释义和音标时，可自行添加[离线词典](docs/dictionary-format.md)。
- 主动点击网页搜索或百科时，浏览器会把查询内容发送到所选网站。AI 解释可能有误，重要术语建议对照原文核实。

## 从源码构建

安装 Visual Studio 2022 C++ x64 生成工具、Windows SDK、CMake 3.24+ 和 Python 3。在项目根目录运行以下命令。构建脚本会执行 CTest（含 project / learning）。

```powershell
.\scripts\build.ps1
python -m unittest discover -s tests
.\build\Release\ReadingAssistant.exe
```

应用图标 `src/app/app.ico` 由 `scripts/make_icon.py` 生成。源码不包含模型和第三方运行库。

[当前状态](docs/status.md) · [开发约定](AGENTS.md) · [协作规范](docs/agent-workflow.md) · [实测记录](docs/progress.md) · [决策记录](docs/decisions.md) · [语义质量报告](docs/quality-report.md) · [第三方许可](THIRD-PARTY-NOTICES.md)
