# 第三方组件与许可说明

本项目源代码仓库不包含任何模型权重、推理运行时二进制、CUDA 运行库或真实离线词典数据。以下组件在运行或自行打包时需要单独准备，其许可由各自提供方决定；发布包（`dist/`，不入库）只在你指定或本机已安装时复制它们。

## 模型

| 组件 | 版本与来源 | 许可 | 大小 / SHA-256 |
|---|---|---|---|
| Qwen3.5-4B Q5_K_M（推荐首选） | [Unsloth Qwen3.5-4B-GGUF](https://huggingface.co/unsloth/Qwen3.5-4B-GGUF)（提交 `e87f1764`），模型卡 [Qwen3.5-4B](https://huggingface.co/Qwen/Qwen3.5-4B) | Apache-2.0 | 3,143,656,608 B；`8814232b85594dcd46c50e5b8b29324a7efe9e746edbe8a3d1df3d3fce7aad39` |
| Qwen3.5-9B Q4_K_M（对照，可用但不作默认） | [Unsloth Qwen3.5-9B-GGUF](https://huggingface.co/unsloth/Qwen3.5-9B-GGUF)（提交 `3885219b`） | Apache-2.0 | 5,680,522,464 B；`03b74727a860a56338e042c4420bb3f04b2fec5734175f4cb9fa853daf52b7e8` |

使用模型即表示同时遵守模型卡中的 Apache-2.0 条款；发布包如打包模型，应保留本说明与相应许可文本。可用 `python benchmarks/inspect_gguf.py --hash <文件>` 复核文件元数据与 SHA-256。

## 推理运行时与 CUDA 库

| 组件 | 版本与来源 | 许可 | 说明 |
|---|---|---|---|
| llama.cpp / `llama-server.exe` 及同目录运行库 | 上游 [llama.cpp](https://github.com/ggml-org/llama.cpp)；本机实测 LM Studio 后端的 CUDA 12 构建 2.86.1 / 2.87.0，`llama-server` 1.1.0-dev b1-59b7165 | 上游 MIT；LM Studio 构建与其捆绑的运行库按 LM Studio / 提供方条款使用 | exe `llama-server.exe` 2.86.1 SHA-256 `a004d0e8adab4f610cdabb39c3efd19f9c46579a6d47d12bbcc4c34e79de5a15`；实测 2.87.0 亦可运行。发布包如复制 LM Studio 附带的文件，请自行确认其再分发条款。 |
| NVIDIA CUDA 12 运行库（`cublas64_12.dll`、`cublasLt64_12.dll`、`cudart64_12.dll`） | 本机 `%USERPROFILE%\.lmstudio\extensions\backends\vendor\win-llama-cuda12-vendor-v2` | NVIDIA CUDA Toolkit / 运行库许可协议（NVIDIA EULA） | 仅由 `scripts/package.ps1` 复制到本地 `dist/`，不进入 Git 仓库；如需对外分发，请先核对 NVIDIA 的再分发条款。 |
| MSVC 运行库（`MSVCP140.dll`、`VCRUNTIME140*.dll`、`VCOMP140.dll`、`libomp.dll` 等） | 随后端目录或 Visual Studio 提供 | Microsoft Visual C++ 可再分发组件许可 | 主程序本身使用静态运行库（`MultiThreaded`），不依赖额外 VC 运行库 DLL。 |
| LM Studio | 0.4.30+2 | LM Studio 自身条款 | 本项目不修改、不终止用户自行启动的 LM Studio；仅可选复用其已下载的本机运行时。 |

## OCR 引擎（可选组件）

| 组件 | 版本与来源 | 许可 | 说明 |
|---|---|---|---|
| Tesseract OCR（Windows x64） | [UB Mannheim Tesseract](https://github.com/UB-Mannheim/tesseract/wiki) 5.4.0.20240606 构建（上游 [tesseract-ocr](https://github.com/tesseract-ocr/tesseract)） | Apache-2.0 | 仅在本地 `runtime\tesseract\` 放置（`tesseract.exe`、同目录依赖 DLL、`tessdata\eng.traineddata`），不进入 Git 仓库；随包分发时保留本说明与 `LICENSE-tesseract.txt`。 |
| tessdata_fast 英文模型（`eng.traineddata`） | [tesseract-ocr/tessdata_fast](https://github.com/tesseract-ocr/tessdata_fast) `eng.traineddata` | Apache-2.0 | 4,113,088 B；SHA-256 `7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2`。只用英文模型，不装中文包。 |

按取词键且 UI Automation 取不到文字，或用户主动框选英文时，助手按需启动本地 OCR 子进程。图像通过内存传递，不写临时截图，日志不记录识别文字。

## 语音合成引擎（可选组件，默认随便携包）

| 组件 | 版本与来源 | 许可 | 说明 |
|---|---|---|---|
| Piper（Windows x64） | [rhasspy/piper](https://github.com/rhasspy/piper) 发布 `2023.11.14-2` 的 `piper_windows_amd64.zip` | MIT | 仅在本地 `runtime\piper\` 放置（`piper.exe`、`onnxruntime.dll`、`espeak-ng.dll`、`piper_phonemize.dll`、`espeak-ng-data\` 等），不进入 Git 仓库；`piper.exe` 509,952 B，SHA-256 `96f3da3811151580073e40bb4dd20eb0fb8115f5f5f76e2fb54282b3edfa5c1f`。 |
| espeak-ng（随 Piper 捆绑） | `espeak-ng.dll` + `espeak-ng-data\`（Piper 发布包自带）；上游 [espeak-ng](https://github.com/espeak-ng/espeak-ng) | GPL-3.0 | 只作为 Piper 的音素化库被调用，本项目未修改它；随包分发时请连同本说明保留，并遵守 GPL-3.0 的源码获取要求（上游仓库）。 |
| ONNX Runtime（随 Piper 捆绑） | `onnxruntime.dll` 等（Piper 发布包自带）；上游 [onnxruntime](https://github.com/microsoft/onnxruntime) | MIT | 同上。 |
| 英式音色 `en_GB-cori-high` | [rhasspy/piper-voices](https://huggingface.co/rhasspy/piper-voices) `en/en_GB/cori/high/`（22,050 Hz，high） | 模型卡：数据集 LibriVox，public domain | `en_GB-cori-high.onnx` 114,219,352 B，SHA-256 `470b4dd634c98f8a4850d7626ffc3dfc90774628eeef6605a6dd8f88f30a5903`；同目录 `.onnx.json` 为推理配置。 |
| 美式音色 `en_US-lessac-high` | [rhasspy/piper-voices](https://huggingface.co/rhasspy/piper-voices) `en/en_US/lessac/high/`（22,050 Hz，high） | 模型卡：数据集 [Blizzard 2013 Lessac](https://www.cstr.ed.ac.uk/projects/blizzard/2013/lessac_blizzard2013/license.html)，以该数据集许可为准 | `en_US-lessac-high.onnx` 113,895,201 B，SHA-256 `4cabf7c3a638017137f34a1516522032d4fe3f38228a843cc9b764ddcbcd9e09`。 |

朗读为纯本地推理：`runtime\piper\` 存在时程序启动 `piper.exe` 把词合成 WAV 并缓存在 `%LOCALAPPDATA%\ReadingAssistant\tts\`；目录缺失时回落到 Windows 自带的 SAPI 语音，不联网。第三方组件的许可不因本项目未声明许可而改变。

## 系统组件与数据库

| 组件 | 说明 |
|---|---|
| Windows UI Automation / WinHTTP / Winsock / ComCtl32 / GDI32 | Windows 操作系统组件，随 Windows 提供。 |
| `winsqlite3.dll`（SQLite） | Windows 10 1709+ 系统自带；程序按需动态加载，不随包分发 SQLite 二进制。SQLite 本身属于公有领域。 |
| 离线词典数据 | 仓库不内置任何真实词典，仅含构造样本 `tests/fixtures/dictionary-sample.json`（CC0-1.0）。导入真实词典时请自行确认其许可，并在 `meta` 中保留来源、版本与许可证。 |

## 本项目代码

本项目源代码不附带公开再分发许可；如需对外发布，请先在仓库中补充你选择的项目许可。上述第三方组件的许可不因本项目未声明许可而改变。
