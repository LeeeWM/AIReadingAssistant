# 本地英语阅读助手

## 取词与纠错

打开 `build/Release/ReadingAssistant.exe`，选中文字或把指针放在英文图片上，按 `Ctrl+Alt+Q`。点浮窗左上角的词头即可改字，按 `Enter` 重查，按 `Esc` 取消。想另查一个词，可以直接按 `Ctrl+M`。快捷键以设置页为准。

[当前状态](docs/status.md) · [使用手册](docs/user-manual.md) · [实测记录](docs/progress.md) · [发布说明](docs/release.md)

维护时运行 `./scripts/build.ps1` 完成编译和 CTest（含 project / learning 等 14 组），再运行 `python -m unittest discover -s tests`。应用图标 `src/app/app.ico` 由 `scripts/make_icon.py` 生成。

Windows 原生小工具。在原阅读软件中选中英文，按快捷键查看与选中位置对应的中文释义。推理全部在本机，按次查询；默认不保存阅读历史或结果缓存，生词本只在主动收藏时写入。

- [产品需求与实施指南](docs/产品需求与实施指南.md)
- [当前状态与验收清单](docs/status.md) · [历次开发与验证记录](docs/progress.md)
- [使用手册](docs/user-manual.md) · [发布说明](docs/release.md) · [离线验收](docs/offline-acceptance.md)
- [兼容性矩阵](docs/compatibility.md) · [基准结果](docs/benchmark-results.md) · [实施决策](docs/decisions.md)
- [验收单（给需求设计方）](docs/验收单-给需求设计方.md) · [需求对照与剩余计划](docs/需求对照与剩余计划.md) · [扫描 PDF OCR 方案](docs/ocr-support-plan.md)
- [第三方许可说明](THIRD-PARTY-NOTICES.md) · [开发约定](AGENTS.md)

## 启动与快速验收

本机日常使用请打开 `build/Release/ReadingAssistant.exe`。更新后从托盘退出旧实例，再打开新版。分发时使用整个便携目录，模型配置见发布说明。

- 按 `Ctrl+M`，输入「新柏拉图主义」，检查英文结果和朗读对象。再查「他今天没来，因为下雨了。」，确认显示句子并返回整句译文。
- 回到英文阅读场景，按下文步骤检查选区和悬停取词。

## 构建与打包

```powershell
.\scripts\build.ps1                              # Release 编译 + CTest
.\build\Release\ReadingAssistant.exe             # 启动后驻留托盘并预热模型
.\scripts\package.ps1 -Zip                       # 生成便携包与校验清单（dist/，不入库）
```

完整操作、托盘与错误处理见[使用手册](docs/user-manual.md)；打包内容、模型/运行时校验与已知限制见[发布说明](docs/release.md)；断网验证步骤见[离线验收](docs/offline-acceptance.md)。

1. 在 Edge / Chrome 里用鼠标选中英文（先用 `tests/fixtures/reading.html` 试）；也可不划选、把鼠标停在单词上直接按快捷键（悬停取词，见 [悬停取词](docs/hover-lookup.md)）。
2. 按 `Ctrl+Alt+Q`。选区旁出现浮窗，显示中文释义；模式行为 单词 / 短语 / 句子 │ 细读 / 概念（悬停有说明），底部固定单行工具栏：左侧「固定」「⋯」（查看原句 / 迷你查词 / 网页搜索 / 百科 / 打开生词本），右侧「复制」与唯一主按钮（收藏 / 已收藏 ✓ / 停止 / 重试 / 加载模型）；耗时与「缓存命中」显示在正文下方右侧。浮窗不抢焦点，获得焦点后 Esc 关闭、Ctrl+C 复制。「生词本」窗口可查看/编辑生词、开启或清空历史、设置是否保存原句、导出 CSV。
3. 右键托盘图标可「迷你查词…」「设置…」「暂停取词」「卸载模型」「退出」；迷你查词热键默认 `Ctrl+M`（独立于暂停取词）。`Ctrl+M` 打开迷你查词窗口：标题行五个图标（设置 / 粘贴 / 收藏 / 固定 / 关闭）+ 单行输入行 + 放大镜，结果画在同一个窗口下半部，输入行留在顶部可接着查下一个词；有选区时会把选区和整句带进输入框，按一次 `Enter` 即可。主窗口头部常驻一个搜索框（占位「输入单词、短语或句子」）：打字回车就切到「查词」分区，**同一页流式显示 AI 详解 + 离线词典**（大词头、英/美音标点击朗读、收藏、复制、网页搜索、百科、重新查询/停止/加载模型），切到别的分区再回来结果还在；概览页顶部的大搜索条和查词页空态里的搜索条都只负责聚焦这个输入框。「卸载模型」会取消当前查询并释放自管服务，睡眠恢复后也不会自动重载，下一次明确查询再按需加载；恢复时还会重新检查模型和快捷键。快捷键被占用时会有托盘气泡提示；在「设置…」里可修改快捷键（取词默认 `ctrl+alt+q`、悬停取词、迷你查词默认 `ctrl+m`）、运行模式（始终就绪 / 空闲时释放显存 / 手动加载）、收在「高级」里的温度（0–2）、**网页搜索 / 百科的引擎与自定义模板**，保存即生效。设置页最下面的「启动与常规」卡片有四个开关（开机自动启动、静默启动、启动时加载模型、关闭主窗口最小化到托盘），**点一下立即生效并写盘**；概览页有「开机自启 / 静默启动」两个快捷开关，与设置页同一状态。
4. **网页搜索 / 百科**：查词页的两个按钮与浮窗（含迷你查词）「⋯」菜单里的同名项，都只把拼好的网址交给默认浏览器（应用自身不联网）。引擎分三组可切换：搜索 必应（默认）/ Google / 百度 / 自定义模板，词典 有道 / 剑桥，百科 维基中文（默认）/ 维基英文 / 百度百科；开机自启动写注册表 `HKCU\…\Run` 的值 `ReadingAssistant`（不写 `config.json`），便携包挪目录后启动一次会自动修正路径。
5. 配置：`%APPDATA%\ReadingAssistant\config.json`（hotkey、temperature、engine、vendor、model、prompts、webSearchEngine / webEncyclopedia / webSearchTemplate、silentStart / preloadModel / closeToTray 等），也可直接编辑文件；离线词典放到 `%APPDATA%\ReadingAssistant\dictionary.json`（格式见 [离线词典格式](docs/dictionary-format.md)，未放置时省略 IPA/基础释义），学习数据保存在同目录 `learning.db`。
   日志：`%LOCALAPPDATA%\ReadingAssistant\app.log`（只有耗时、状态、模板名、token 数，不含阅读正文）。

常用入口：`build\Release\ReaderProbe.exe`（UIA 取词探针）、`build\Release\ReaderAsk.exe --text "He took her silence for [granted]." [--mode nuance|concept] [--dict tests\fixtures\dictionary-sample.json]`（命令行整条查询链路；`--payload-only` 只看载荷）。

## 欧路词典（词源 + 综合）与语音朗读

查词浮窗的 AI 中文解释下方（第二位）会显示「词典区」：本机欧路词典里已装的 **优词英语词源词典**（词根词缀/词源）与 **英汉大词典（第2版）**（综合释义）。浮窗标题行下面多了一行发音栏：**英 `/…/` 🔊** 与 **美 `/…/` 🔊** 并排，点哪一边就用哪种口音朗读（再点一下停止）；主界面「生词本」详情顶部也有同样的一行，点一下即可读。

```powershell
python tools\import_eudic_dicts.py --verify     # 从 %APPDATA%\Francochinois\eudic\Dicts 导入两本书 + 可选牛津高阶音标，生成 %APPDATA%\ReadingAssistant\eudic-dicts.db
```

- 只需要跑一次（词库更新后再跑）；索引不放进仓库，几本书本身留在欧路词典目录里。
- 音标优先取牛津高阶（OALD，`oaldpe.mdx`）的英式/美式音标表；这本没装或没有该词时回落到英汉大词典的单条音标（按 `;` 拆成英/美，单条时两边相同），再回落 `dictionary.json` 的 `ipa`。
- 没有索引时词典区不显示，发音栏仍能朗读、其余功能照常；设置页「离线词典」卡片会显示索引条数或导入提示。
- 朗读优先用随附的离线神经网络语音 **Piper**（`runtime\piper\`：英式 `en_GB-cori-high`、美式 `en_US-lessac-high`，22 kHz，首次合成后会缓存到 `%LOCALAPPDATA%\ReadingAssistant\tts`）；没有 `runtime\piper` 时回落到 Windows 本地 SAPI 语音。
- 设置 → 朗读 里可选「点击朗读」（默认）或「一查词就朗读」，保存后立即生效；自动朗读的口音在 `config.json` 的 `"accent": "us" | "uk"`（默认 `us`）。
- 详情：[离线词典格式](docs/dictionary-format.md) · [使用手册第 10 节](docs/user-manual.md) · 第三方组件与许可见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)。

## 构建与测试

```powershell
.\scripts\build.ps1                     # Release 编译 + CTest（selection / app / hover / settings / runtime / controller / home / popup / eudic / speech / phrase / ocr / project / learning）
python -m unittest discover -s tests -v # 仅仓库测试（含 tools/import_eudic_dicts.py 的合成 MDX 测试）
.\scripts\popup_shots.ps1               # 浮窗五态 + 迷你查词输入态截图到 docs\design-brief\images\round2（仅测试钩子，不取词不加载模型）
pwsh -STA -File .\scripts\mini_shots.ps1 # 迷你查词 E2E：Ctrl+M 开窗、输入提交、出结果、最近查词、真实热键与划词带入（-NoModel 不加载模型）
pwsh -File .\scripts\home_search_shots.ps1 # 主界面查词 E2E：头部搜索框输入回车、流式 AI 详解 + 词典、发音 WAV、收藏落库、切分区保留结果（截图到 docs\design-brief\images\round3）
pwsh -File .\scripts\stage45_shots.ps1  # 阶段 4+5 E2E：设置页「网页搜索 / 启动与常规」卡片、四个开关与自启注册表键、网页搜索 URL、静默启动 / 不预加载 / 关闭即退出（截图到 docs\design-brief\images\round4）
.\scripts\home_shots.ps1                # 主窗口概览/历史/设置截图到同目录（首次使用与已查词两态，沙盒 APPDATA）
```

## 应用图标

`src/app/app.ico` 是 16/20/24/32/40/48/64/128/256 的多尺寸图标，由 `src/app/app.rc`（只含图标资源、纯 ASCII）编进 `src/app/app_icon.h` 里的 `IDI_APP_ICON`。运行时 `main.cpp` 用 `LoadImageW` 按尺寸取：托盘用系统小图标尺寸（`SM_CXSMICON`，100%–200% DPI 分别落到 16/20/24/32 帧），窗口与任务栏用大图标尺寸（`SM_CXICON`），资源缺失时回退 `LoadIconW(nullptr, IDI_APPLICATION)`；资源管理器/任务栏里的 exe 图标直接来自资源，无需额外文件。

设计稿与栅格化都在 `scripts/make_icon.py`（Pillow + numpy，矢量几何 + 超采样，16/20/24 与 32/40 各有更粗的光学变体）。改配色改形状后重跑即可：

```powershell
python scripts\make_icon.py                    # 重新生成 src\app\app.ico 与预览图
python scripts\make_icon.py --preview-only     # 只刷新预览图，不动 .ico
```

预览图在 `docs/design-brief/images/round2/icon-preview.png`：16/24/32/48/128/256 的真实像素，分别放在深色（`#202020`）与浅色（`#f3f3f3`）任务栏底色上。

## 推理基准

```powershell
python benchmarks\runtime.py            # 启动参数、加载耗时与显存
python benchmarks\run.py --managed 4b --split dev --temperatures 0.2 0.4 0.7 --output output\4b-dev.json
python benchmarks\summarize.py output\4b-dev.json --modes
```

只用 `benchmarks/cases.json` 里的构造样本。复现步骤与结果见 [基准结果](docs/benchmark-results.md)。

## 端到端冒烟（需要 Edge + 已构建）

```powershell
$env:READING_ASSISTANT_TEST_HOOK = '1'
Start-Process .\build\Release\ReadingAssistant.exe
pwsh -File scripts\e2e.ps1 -Start -Sample 3 -Shot build\e2e.png
```

脚本用 Edge DevTools 协议（端口 9333，独立配置 `build\edge-ui`）在 `tests/fixtures/reading.html` 里建立真实选区，再通过测试钩子消息走与热键相同的取词路径并截屏。测试钩子只在环境变量 `READING_ASSISTANT_TEST_HOOK=1` 时生效。
