"""Only the versioned, constructed fixtures may enter this benchmark."""
import argparse
import datetime as dt
import hashlib
import re
import http.client
import json
from pathlib import Path
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
MODES = {"word": 96, "phrase": 128, "sentence": 384, "nuance": 256, "concept": 384}
PROMPT_PARTS = [*MODES, "ambiguous", "dialogue", "idiom", "repeated"]


def load_cases(path=None):
    source = Path(path) if path else ROOT / "benchmarks/cases.json"
    data = json.loads(source.read_text(encoding="utf-8"))
    return data["cases"] if isinstance(data, dict) else data


CASES = load_cases()


def prompt(mode):
    return "\n".join((ROOT / f"prompts/{part}.txt").read_text(encoding="utf8").strip()
                     for part in ["common", mode])


def revision():
    raw = "\n".join(prompt(m) for m in PROMPT_PARTS)
    return hashlib.sha256(raw.encode()).hexdigest()[:12]


def units(text):
    return len(text.encode("utf-16-le")) // 2


def split_case(case):
    prefix, _, tail = case["text"].partition("[")
    word, _, suffix = tail.partition("]")
    if not word or "[" in tail or "]" in suffix:
        raise ValueError(case["id"])
    return prefix, word, suffix


def fixture(case, probe=None):
    left, word, right = split_case(case)
    mode = case["mode"]
    level = case.get("context", "sentence")
    offset = units(left)
    if probe is not None:
        # Never send unrecognized window content to any service, even in a local test.
        want = (left+word+right, word, offset, offset+units(word),
                int(level == "sentence"), list(MODES).index(mode))
        got = tuple(probe.get(k) for k in ("context", "selected", "start", "end", "level", "mode"))
        if got != want or probe["issue"] or not probe["focus"] or not probe["clipboard_unchanged"]:
            raise ValueError("The current selection does not exactly match the named test case")
        b = probe["context"].encode("utf-16-le")
        left = b[:probe["start"]*2].decode("utf-16-le")
        word = probe["selected"]
        right = b[probe["end"]*2:].decode("utf-16-le")
    def esc(t):
        return t.replace("【", "［").replace("】", "］").replace("<", "＜").replace(">", "＞")
    target = "【"+esc(word)+"】"
    template = mode
    if mode == "sentence" and not (left or right):
        data = "整句："+esc(word)
    elif level == "none":
        template = "ambiguous" if mode in ("word", "phrase") else mode
        data = "无语境，选中内容："+esc(word)
    else:
        data = "原句："+esc(left)+target+esc(right)
        if mode == "word" and re.search(r"\b"+re.escape(word)+r"\b", left+" "+right, re.I):
            template = "repeated"
            previous = left.split()[-1]+" " if left.split() else ""
            following = " "+right.split()[0] if right.split() else ""
            data += "\n局部片段："+esc(previous)+target+esc(following)
        elif mode == "word" and left.split() and left.split()[-1].lower() in {
                "at", "by", "in", "on", "with", "to", "for", "of", "from", "out", "into", "off"}:
            template = "idiom"
        elif mode == "phrase" and any(c in word for c in '“”"'):
            template = "dialogue"
    return data, [offset, offset+units(word)], template


def body(case, model, backend, temp, probe=None):
    payload, span, template = fixture(case, probe)
    mode = case["mode"]
    system = prompt(template)
    common = dict(model=model, temperature=temp, top_p=0.8, top_k=20,
                  min_p=0.0, repeat_penalty=1.0, stream=True)
    if backend == "lm":
        return dict(**common, input=payload, system_prompt=system, store=False, reasoning="off",
                    integrations=[], max_output_tokens=MODES[mode]), span
    messages = [{"role": "system", "content": system}, {"role": "user", "content": payload}]
    return dict(**common, messages=messages, max_tokens=MODES[mode], cache_prompt=True, seed=42,
                stream_options={"include_usage": True}, chat_template_kwargs={"enable_thinking": False},
                presence_penalty=1.5 if temp == 0.7 else 0.0), span


def events(response):
    data = []
    for raw in response:
        line = raw.decode("utf8").rstrip("\r\n")
        if not line:
            if data:
                yield "\n".join(data)
                data = []
        elif line.startswith("data:"):
            data.append(line[5:].lstrip(" "))
    if data:
        raise ValueError("unterminated SSE")


def run(case, model, backend, port, temp, probe=None, cancel=False, token=None):
    args, span = body(case, model, backend, temp, probe)
    content = json.dumps(args, ensure_ascii=False, separators=(",", ":")).encode()
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=30)
    result = dict(id=case["id"], mode=case["mode"], category=case.get("category", ""),
                  split=case.get("split", ""), span=span, temperature=temp,
                  input_bytes=len(content), status="interrupted", reasoning_events=0)
    if probe:
        result["uia_ms"] = probe["ms"]
    answer = ""
    stats = {}
    start = time.perf_counter()
    def ms():
        return round((time.perf_counter()-start)*1000, 2)
    try:
        url = "/api/v1/chat" if backend == "lm" else "/v1/chat/completions"
        headers = {"Content-Type": "application/json", "Connection": "close"}
        if token:
            headers["Authorization"] = "Bearer "+token
        conn.request("POST", url, content, headers)
        stream = conn.getresponse()
        if stream.status != 200:
            result["status"] = f"HTTP_{stream.status}"
            return result
        finish = None
        for raw in events(stream):
            at = ms()
            if raw == "[DONE]":
                if finish:
                    result["status"] = "ok" if finish == "stop" else finish
                break
            obj = json.loads(raw)
            if "error" in obj or obj.get("type") == "error":
                result["status"] = "server_error"
                break
            piece = ""
            if backend == "lm":
                kind = obj["type"]
                if kind.startswith("reasoning."):
                    result["reasoning_events"] += 1
                if kind.startswith("tool_call."):
                    raise ValueError("unexpected tool call")
                if kind in ("prompt_processing.start", "prompt_processing.end"):
                    result[kind.split(".")[1]+"_prompt_ms"] = at
                if kind == "message.delta":
                    piece = obj["content"]
                if kind == "chat.end":
                    full = obj["result"]
                    stats = full["stats"]
                    if "response_id" in full or "".join(v.get("content", "") for v in full["output"]
                                                         if v["type"] == "message") != answer:
                        raise ValueError("invalid final result")
                    result.update(input_tokens=stats["input_tokens"], output_tokens=stats["total_output_tokens"],
                                  reasoning_tokens=stats.get("reasoning_output_tokens"),
                                  ttft_ms=round(stats["time_to_first_token_seconds"]*1000, 2),
                                  tps=round(stats["tokens_per_second"], 2))
                    result["status"] = "ok" if result["output_tokens"] < MODES[case["mode"]] else "length"
                    break
            else:
                choices = obj.get("choices", [])
                if choices:
                    delta = choices[0].get("delta", {})
                    if delta.get("reasoning_content") or delta.get("reasoning"):
                        result["reasoning_events"] += 1
                    if delta.get("tool_calls"):
                        raise ValueError("unexpected tool call")
                    piece = delta.get("content") or ""
                    finish = choices[0].get("finish_reason") or finish
                if obj.get("usage"):
                    usage = obj["usage"]
                    result.update(input_tokens=usage["prompt_tokens"], output_tokens=usage["completion_tokens"],
                                  reasoning_tokens=(usage.get("completion_tokens_details") or {}).get("reasoning_tokens"))
                if obj.get("timings"):
                    t = obj["timings"]
                    result.update(prompt_ms=round(t["prompt_ms"], 2),
                                  prompt_tps=round(t["prompt_per_second"], 2),
                                  processed_tokens=t["prompt_n"], tps=round(t["predicted_per_second"], 2))
            if piece:
                if piece.strip():
                    result.setdefault("first_body_ms", at)
                answer += piece
                if "\n" in answer.lstrip():
                    result.setdefault("first_line_ms", at)
                if cancel and answer.strip():
                    stream.close()
                    conn.close()
                    result.update(status="cancelled", client_cancel_ms=round(ms()-at, 2))
                    break
        if result["status"] == "ok" and (not answer.strip() or result["reasoning_events"]
                or result.get("reasoning_tokens") or "<think>" in answer or not any("\u4e00" <= c <= "\u9fff" for c in answer)):
            result["status"] = "invalid"
    except (OSError, http.client.HTTPException, ValueError, KeyError, TypeError) as error:
        result["status"] = type(error).__name__
    finally:
        conn.close()
        result.update(total_ms=ms(), answer=answer)
        if answer.strip() and result["status"] == "ok":
            result.setdefault("first_line_ms", result["total_ms"])
    return result


def evaluate(a, token=None):
    selected = [c for c in CASES if (a.split == "all" or c["split"] == a.split)
                and (not a.capture or c["id"] == a.capture)]
    if not selected:
        raise ValueError("No cases to evaluate")
    if a.backend == "lm":
        connection = http.client.HTTPConnection("127.0.0.1", a.port, timeout=3)
        connection.request("GET", "/api/v1/models")
        data = json.load(connection.getresponse())
        instances = [i["id"] for m in data["models"] for i in m["loaded_instances"]]
        connection.close()
        if a.model not in instances:
            raise ValueError("Load the named model first")
    report = dict(date=dt.datetime.now().astimezone().isoformat(timespec="seconds"), backend=a.backend,
                  model=a.model, prompt=revision(), split=a.split,
                  cases=str(a.cases_path) if getattr(a, "cases_path", None) else None, rows=[])
    if a.cancel:
        test = next(c for c in CASES if c["id"] == "proposal")
        report["cancel"] = run(test, a.model, a.backend, a.port, a.temperatures[0], cancel=True, token=token)
        print("cancel", report["cancel"], flush=True)
    for temp in a.temperatures:
        for iteration in range(1, a.repeat+1):
            for case in selected:
                probe = None
                if a.capture:
                    probe = json.loads(subprocess.check_output(
                        [ROOT / "build/Release/ReaderProbe.exe", "--fixture"], timeout=8))
                row = run(case, a.model, a.backend, a.port, temp, probe, token=token)
                row["iteration"] = iteration
                report["rows"].append(row)
                print(temp, row["id"], row["status"], row["total_ms"], row["answer"].replace("\n", " / "), flush=True)
    return report


def main():
    global CASES
    argv = sys.argv[1:]
    if "--cases" in argv:
        CASES = load_cases(argv[argv.index("--cases")+1])
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--backend", choices=["lm", "llama"], default="lm")
    p.add_argument("--port", type=int, default=8121)
    p.add_argument("--model", default="reader-local")
    p.add_argument("--managed", choices=["4b", "9b"])
    p.add_argument("--temperatures", type=float, nargs="+", default=[0.2, 0.4, 0.7])
    p.add_argument("--split", choices=["dev", "holdout", "all"], default="dev")
    p.add_argument("--cases", dest="cases_path", type=Path)
    p.add_argument("--repeat", type=int, default=1)
    p.add_argument("--capture")
    p.add_argument("--cancel", action="store_true")
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    if a.managed:
        import runtime
        a.backend, a.model = "llama", "reader-local"
        with runtime.launch(runtime.FOUR if a.managed == "4b" else runtime.NINE) as (port, token, info):
            a.port = port
            report = evaluate(a, token)
        report["runtime"] = info
        print(info)
    else:
        report = evaluate(a)
    a.output.parent.mkdir(parents=True, exist_ok=True)
    a.output.write_text(json.dumps(report, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
    if any(r["status"] != "ok" for r in report["rows"]):
        sys.exit(1)
    print("Median ms:", statistics.median(r["total_ms"] for r in report["rows"]))


if __name__ == "__main__":
    main()
