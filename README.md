# 本地英语阅读助手

Windows 原生小工具。在原阅读软件中选中英文，按快捷键查看与选中位置对应的中文释义。推理全部在本机，按次查询，不建立阅读历史。

- [产品需求与实施指南](docs/产品需求与实施指南.md)
- [开发进度与验证入口](docs/progress.md)
- [兼容性矩阵](docs/compatibility.md) · [基准结果](docs/benchmark-results.md) · [实施决策](docs/decisions.md)
- [开发约定](AGENTS.md)

## 试用（Phase 1 原型）

```powershell
.\scripts\build.ps1                              # Release 编译 + CTest
.\build\Release\ReadingAssistant.exe             # 启动后驻留托盘并预热模型
```

1. 在 Edge / Chrome 里用鼠标选中英文（先用 `tests/fixtures/reading.html` 试）。
2. 按 `Ctrl+Alt+Q`。选区旁出现浮窗，显示中文释义；可切换 单词 / 短语 / 句子，查看原句、复制、固定、停止、关闭（Esc）。
3. 右键托盘图标可「手动查询…」「设置…」「暂停取词」「卸载模型」「退出」。「卸载模型」会取消当前查询并释放自管服务，睡眠恢复后也不会自动重载，下一次明确查询再按需加载；恢复时还会重新检查模型和快捷键。快捷键被占用时会有托盘气泡提示；在「设置…」里可修改快捷键（如 `ctrl+alt+q`）和温度（0–2），保存即生效。
4. 配置：`%APPDATA%\ReadingAssistant\config.json`（hotkey、temperature、engine、vendor、model、prompts），也可直接编辑文件。
   日志：`%LOCALAPPDATA%\ReadingAssistant\app.log`（只有耗时、状态、模板名、token 数，不含阅读正文）。

常用入口：`build\Release\ReaderProbe.exe`（UIA 取词探针）、`build\Release\ReaderAsk.exe --text "He took her silence for [granted]."`（命令行整条查询链路）。

## 构建与测试

```powershell
.\scripts\build.ps1                     # Release 编译 + CTest（selection / app / settings / runtime / controller / project）
python -m unittest discover -s tests -v # 仅仓库测试
```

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
