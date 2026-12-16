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
- `python -m unittest discover -s tests -v`：12 项全部通过（AGENTS.md 的 `Git commit` 写法与测试同步）。`build\Release\selection_tests.exe` 50 项通过。

## 下一步

- Phase 1 原型：全局快捷键 → UIA 取词 → 提示词构建 → 流式浮窗；手动输入/粘贴回退；模式切换与取消。
- 用 v8 提示词重跑一次 Edge 真实取词汇合（`run.py --capture`）。
- Rodel Reader EPUB 取词；把测试集扩到 130 条并分工 dev / holdout。
