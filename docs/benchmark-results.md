# 推理基准结果

2026-12-16 在本机 Windows 11 上用**构造样本**实测，不包含私人阅读材料。原始报告在 `output/`（被 `.gitignore` 忽略，仅本机留存），本文件记录可复核的结论。语义按 [测试集](../benchmarks/cases.json) 的 `must / allow / reject` 人工复核，不是自动打分。

## 运行条件

- 后端：自管 `llama-server.exe`（LM Studio 2.86.1 随附的 llama.cpp CUDA 12 后端，见 [实施决策](decisions.md)），`--offline --no-webui --no-slots --no-mmproj --reasoning off --flash-attn on -c 2048 --parallel 1 --log-disable`，绑定 127.0.0.1 随机端口与随机凭据。
- 模型：Qwen3.5-4B Q5_K_M（SHA-256 见 decisions.md），对照 Qwen3.5-9B Q4_K_M。一次只加载一个。
- 采样：temperature 0.2 / 0.4 / 0.7，`top_p=0.8 top_k=20 min_p=0`，`repeat_penalty=1.0`，0.7 时 `presence_penalty=1.5`，`seed=42`，`enable_thinking=false`。超时 30 s。
- 提示词版本 `c4d93f90b042`（当时 `benchmarks/run.py` 对 8 个 `prompts/*.txt` 计算的 SHA-256 前 12 位；Phase 4 起纳入 nuance/concept，共 10 个模板，版本为 `ce5e1cfe46f5`）。
- 每个请求都核对 `reasoning_events == 0`、`reasoning_tokens` 为空或 0，答案含中文；任何一项不满足记为 `invalid` 而非成功。本轮 `status` 全部为 `ok`。

## 耗时与显存（4B Q5_K_M，`output/4b-private-v8.json` 等）

单位为毫秒，`[n, P50, P95]`（P95 取排序后第 ceil(0.95n) 个值）。`first_body` 是首个非空正文片段到达，`total` 是整个流式响应结束。

| 报告 | 请求数 | first_body | total | 输出 tok/s (P50) | 输出 tokens 中位/最大 |
|---|---:|---|---|---:|---|
| dev 9 条 × temp 0.2 | 9 | 138 / 162 | 340 / 1267 | 78.7 | 15 / 90 |
| dev 9 条 × temp 0.4 | 9 | 136 / 145 | 295 / 1140 | 78.4 | 15 / 80 |
| dev 9 条 × temp 0.7 | 9 | 133 / 143 | 304 / 999 | 75.9 | 16 / 67 |
| dev 9 条 × temp 0.2 × 重复 3 次 | 27 | 132 / 148 | 317 / 1253 | 78.3 | 15 / 90 |
| holdout 6 条 × temp 0.2 | 6 | 115 / 182 | 299 / 1096 | 94.4 | 19 / 93 |
| 9B Q4_K_M · dev 9 条 × temp 0.2 | 9 | 169 / 243 | 442 / 930 | 56.0 | 17 / 43 |

- 慢样本全部是长难句 `proposal`（约 1.0–1.3 s，输出 67–93 tokens）；单词与短语的 total 中位约 0.25–0.35 s。
- 4B 加载 2.8–3.0 s，常驻显存 4611–4672 MiB，峰值 4626–4678 MiB，进程退出后回落到约 1250 MiB。9B 加载 4.2 s，常驻 6504 MiB。加载前桌面基础占用约 1250 MiB。
- `ttft_ms` 只有 LM Studio 原生接口的报告里有；自管 `llama-server` 路径用 `first_body_ms` 和 `prompt_ms`（提示词处理约 115–160 ms，约 1000–1300 tok/s）观察。

## 语义复核（4B，提示词 v8）

| 样本 | 0.2 | 0.4 | 0.7 | 备注 |
|---|---|---|---|---|
| trying | 通过 | 通过 | 有瑕疵 | 0.7 给出「试人的；令人烦恼的」，前半是编造义项 |
| granted（只选 granted） | 通过 | 通过 | 通过 | 两行：译文 + `He took her silence for granted.`；0.4 误添「对她」 |
| duck-verb | 通过 | 通过 | 通过 | 「动词，低头，为了躲避飞过的鸭子」；不再出现「像鸭子一样」 |
| duck-noun | 通过 | 通过 | 通过 | 「名词，鸭子…」 |
| phrase（for granted） | 通过 | 通过 | 通过 | |
| proposal | 通过 | 通过 | 通过 | 主干 `The proposal was adopted` 与时间先后正确 |
| thoughtful | 通过 | 通过 | 通过 | 字面 + 「可能含讽刺」+ 原文依据 |
| validity | 通过 | 有瑕疵 | 通过 | 0.4 第二行把 `【validity】` 标记原样抄出 |
| charge（无语境） | 通过 | 通过 | 通过 | 「无语境，可能指收费，充电，指控」 |

- 4B v8 dev 9 条：temp 0.2 / 0.4 全部核心含义达标，0.4 有一处格式瑕疵；temp 0.7 有一处编造义项。**默认温度保持 0.2。**
- 4B v8 holdout 6 条（h01–h06，仅 temp 0.2、只跑一次）：6/6 达标。holdout 只在提示词定稿后使用，不参与调参。
- 9B Q4_K_M 对照（dev 9 条，temp 0.2）：`charge` 重复义项两次（「充电、收费、指控、充电、收费、指控」），`validity` 与 `thoughtful` 把 `【】` 标记带进答案，`duck-verb` 多加「避免被飞过的鸭子撞到」的目的；速度约慢 25%，显存多约 1.9 GB。这 9 条上没有看到 9B 的语义优势。
- 第二轮真实取词汇合：`output/edge-*-v6.json` 走的是旧版提示词，`edge-duck-verb-v6` 曾出现「动词，使低头」，v8 的 `repeated` 模板已改写为「最贴切的中文动词或名词…若是动作，说明做这个动作的目的」。**需要用 v8 提示词重跑一次真实 Edge 取词汇合**，目前未做。

## 局限

- 只有 15 条构造样本（9 dev + 6 holdout），离指南第 10.1 节的 130 条还差很远；holdout 只各跑了一次。
- 4B 的 Q6_K / Q4_K_M 没测，采样只测了三组，未测 4096 上下文、取消延迟、长稳和系统总占用。
- 语义结论是人工按要点复核，没有自动化判定；有争议的样例保留在上面。
- 早先经 LM Studio 原生 `/api/v1/chat` 的 `output/*-v1..v6.json` 与 `4b-lm-v6.json` 仅供历史对照：本机 LM Studio 开了敏感数据日志，不再用于日常路径（见 [实施决策](decisions.md)）。

## Phase 4 扩展评估（2026-12-16）

测试集从 15 条扩到 140 条（`benchmarks/cases_phase4.json`，六类各自达标），并补充三组温度、9B 对照、连续查询/取消/空闲/重载压力测试。完整分项成绩、人工语义复核与限制见 [Phase 4 质量与性能报告](quality-report.md)；人工复核记录在 `benchmarks/phase4-review.json`，汇总脚本为 `benchmarks/quality_summary.py`。要点：

- 4B Q5_K_M temp 0.2 通过 137/140（六类全部达到目标）；temp 0.4 同为 137/140 但把 `saw her through` 误解；temp 0.7 为 135/140，出现编造义项与 `epistemic` 概念错误。9B Q4_K_M temp 0.2 为 140/140，但常驻显存多约 1.8 GiB、输出约 62–66 tok/s（4B 约 85–89 tok/s）。默认保持 **4B Q5_K_M + temp 0.2**。
- 服务端 P50/P95：4B temp 0.2 全部 140 条 total 353/1000 ms、first_body 102/151 ms；Word 266/369 ms、Phrase 295/350 ms、Sentence 935/1401 ms、Nuance 619/774 ms、Concept 668/791 ms。
- 150 次连续查询全部成功，中位 315 ms；8 次取消在首个正文后 0.09–0.19 ms 断开且不计成功；20 秒空闲进程 CPU 仅增 0.046 s；3 轮重载加载 2.17–2.26 s、退出后显存回到约 858 MiB 且无残留进程。
- 未测 4B Q6_K / Q4_K_M（本机无文件，需确认下载数 GB）；真实界面端到端耗时未在本轮重测；缓存命中耗时见下节。

## 复现

```powershell
.\scripts\build.ps1
python benchmarks\inspect_gguf.py --hash "D:\LocalAI\LM-Studio-Models\unsloth\Qwen3.5-4B-GGUF\Qwen3.5-4B-Q5_K_M.gguf"
python benchmarks\runtime.py                                   # 启动参数、加载耗时、显存
python benchmarks\run.py --managed 4b --split dev --temperatures 0.2 0.4 0.7 --output output\4b-private.json
python benchmarks\run.py --managed 4b --split dev --temperatures 0.2 --repeat 3 --output output\4b-repeat.json
python benchmarks\run.py --managed 4b --split holdout --temperatures 0.2 --output output\4b-held.json
python benchmarks\run.py --managed 9b --split dev --temperatures 0.2 --output output\9b-private.json
python benchmarks\summarize.py output\4b-private.json --modes
```

`run.py --capture <case-id>` 会调用 `build\Release\ReaderProbe.exe --fixture` 从真实前台窗口取词并要求选区与命名的测试样例完全一致，否则拒绝发送。

## 真实 llama-server 下的结果缓存命中耗时（2026-12-16 晚）

- **方式**：沙盒 `APPDATA`/`LOCALAPPDATA` 启动 `build\Release\ReadingAssistant.exe`（真实 `llama-server.exe` 2.87.0 CUDA12 + Qwen3.5-4B Q5_K_M，`READING_ASSISTANT_DICTIONARY=tests/fixtures/dictionary-phrases.json`），在沙盒 `learning.db` 的 `meta` 预置 `cacheEnabled=1`；Edge 独立测试配置打开 `tests/fixtures/reading.html`，真实指针停在第二段 `granted` 上，用测试钩子触发与主热键相同的 `triggerCapture` 两次（同一短语 `for granted`）。
- **日志**：首次 `hotkey fired` → `capture issue=0 ms=46` → `query cache=put` → `query tpl=phrase status=ok total_ms=408 first_ms=234 tokens=16`；第二次 `hotkey fired` → `capture issue=0 ms=19` → `query cache=hit total_ms=0`（整数毫秒，不启动/不请求模型）。
- **结论**：真实模型下缓存命中 **0 ms**（日志毫秒精度下 <1 ms），远低于 ≤ 50 ms 目标；缓存命中路径只做 SQLite 查找与浮窗回显，模型进程保持已加载但无新请求。

## 空闲 GPU 计算占用采样（2026-12-16 晚）

- **方式**：`nvidia-smi --query-gpu=utilization.gpu,memory.used --format=csv,noheader,nounits`，每 2 秒采样 1 次共 6 次（RTX 3070 Ti Laptop 8 GiB，单屏 1920×1080；采样期间无查询请求）。
- **便携包内主程序加载模型后空闲**：`2, 4428` / `2, 4428` / `12, 4428` / `14, 4428` / `13, 4428` / `20, 4428`（util%, 显存 MiB）。
- **无助手/无 llama-server 的桌面基线（同一会话随后采样）**：`12, 1083` / `19, 1082` / `19, 1083` / `13, 1083` / `14, 1083` / `16, 1082`。
- **结论**：整卡 GPU 计算利用率在助手空闲时（2–20%）与桌面其他程序基线（12–19%）重叠，不能单独归因于助手；模型常驻显存约 4.4 GiB，无查询时助手不产生新的推理请求（压力测试中 `llama-server` 进程 CPU 20 秒仅增 0.046 s 可作进程侧证据）。混合其他桌面/浏览器负载的整卡口径不能替代干净机器的独占采样，作为本轮记录保留。

## 当前提示词整卷重跑（2026-12-16 晚）

`python benchmarks\run.py --managed 4b --cases benchmarks\cases_phase4.json --split all --temperatures 0.2 --output output\phase4-4b-t02-rerun.json`：提示词 `f8e8e678f2a5`，140/140 条 `status=ok`；运行期间本机另有 `llama-server` 共存（峰值显存 7801 MiB），本轮 total P50 575 ms / P95 1208 ms、first_body P50 99 ms / P95 197 ms 仅作该环境记录。助手逐条按 `must/allow/reject` 复核为 138/140（失败 `s03`、`l01`），详见 [质量报告](quality-report.md) 与 `benchmarks/phase4-review.json`。
