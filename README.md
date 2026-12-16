# 本地英语阅读助手

Windows 原生小工具。在原阅读软件中选中英文，按快捷键查看与选中位置对应的中文释义。推理全部在本机，按次查询，不建立阅读历史。

- [产品需求与实施指南](docs/产品需求与实施指南.md)
- [开发进度与验证入口](docs/progress.md)
- [兼容性矩阵](docs/compatibility.md) · [基准结果](docs/benchmark-results.md) · [实施决策](docs/decisions.md)
- [开发约定](AGENTS.md)

## 构建与测试

```powershell
.\scripts\build.ps1                     # Release 编译 + CTest（selection_tests + python unittest）
python -m unittest discover -s tests -v # 仅仓库测试
```

## 取词探针

`build\Release\ReaderProbe.exe` 读取当前前台窗口的 UIA 选区，输出 JSON 诊断（`--fixture` 才回显预定义构造文本）。用法与实测见 [兼容性矩阵](docs/compatibility.md)。

## 推理基准

```powershell
python benchmarks\runtime.py            # 启动参数、加载耗时与显存
python benchmarks\run.py --managed 4b --split dev --temperatures 0.2 0.4 0.7 --output output\4b-dev.json
python benchmarks\summarize.py output\4b-dev.json --modes
```

只用 `benchmarks/cases.json` 里的构造样本。复现步骤与结果见 [基准结果](docs/benchmark-results.md)。
