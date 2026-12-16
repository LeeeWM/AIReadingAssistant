# 开发进度

## 2026-12-15 · Phase 0 环境检查

初始目录仅有需求基线，已按原路径建立本地 Git 仓库。第 11.1 节的真实取词、模型验证、汇合验证和原型验收分别记录，未执行的检查不计为成功。

- Windows 11 家庭版中文版 10.0.26300，i7-12700H，14 核 20 线程，可见内存约 15.80 GiB，接电。初测 D 盘约 58.2 GiB 可用。
- RTX 3070 Ti Laptop 8192 MiB，驱动 621.40，nvidia-smi 报告 CUDA UMD 13.5。初查总占用 981 MiB。实际 CUDA 推理另测。
- Git 2.56.1.windows.2，VS 2022 Build Tools，MSVC x64 19.44.35230，Windows SDK 10.0.26100.0，VS 随附 CMake / CTest 3.31.6-msvc6。Python 3.13.17 仅供开发。
- LM Studio 0.4.30+2，lms f2451dc，选定 llama.cpp-win-x86_64-nvidia-cuda12-avx2 2.86.1。运行时目录含 llama-server.exe，未做独立部署验证。lms ls 唤起本地服务后确认只监听 127.0.0.1:8121，未加载模型。初查已有 Qwen3.5-9B Q4_K_M，缺 4B Q5_K_M。
- 发现 Edge 159.0.4402.55、Chrome 159.0.8154.59、Firefox 162.0、Rodel Reader 2.2611.3.0、Word、Drawboard PDF。安装记录不代表已验证兼容。

## Phase 0 取词探针

本机根目录运行 `.\scripts\build.ps1` 完成 Release 编译与 CTest。已验证 [Edge 和 Chrome 的 16 个网页样本及 Edge PDF 降级](compatibility.md)。UIA 读取不调用复制。Edge 的 PDF 选区会偏移，自动路径已拦截。下一步验证电子书、推理和端到端定位。
