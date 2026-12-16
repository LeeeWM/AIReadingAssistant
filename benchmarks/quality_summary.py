"""Summarize the public Phase 4 case set with the recorded manual semantic review."""
import argparse
import json
import math
from pathlib import Path
import statistics
import sys

ROOT = Path(__file__).resolve().parents[1]
CASES = ROOT / "benchmarks/cases_phase4.json"
REVIEW = ROOT / "benchmarks/phase4-review.json"
CATEGORIES = [
    ("普通词汇", 20, 0.95),
    ("熟词生义", 30, 0.90),
    ("固定搭配和习语", 20, 0.90),
    ("长难句", 20, 0.90),
    ("文学语气", 20, 0.85),
    ("哲学与学术", 20, 0.85),
]


def pct(values):
    if not values:
        return [0, 0, 0]
    ordered = sorted(values)
    return [len(values), round(statistics.median(ordered), 2),
            round(ordered[math.ceil(0.95 * len(ordered)) - 1], 2)]


def summarize(run_entry, base=ROOT):
    cases = json.loads(CASES.read_text(encoding="utf-8"))["cases"]
    by_id = {c["id"]: c for c in cases}
    rows = []
    for path in run_entry["reports"].values():
        report = json.loads((base / path).read_text(encoding="utf-8"))
        rows.extend(report["rows"])
    failures = set(run_entry["fails"])
    assert failures <= set(by_id), failures - set(by_id)
    out = {"id": run_entry["id"], "label": run_entry["label"],
           "requests": len(rows), "ok": sum(r["status"] == "ok" for r in rows),
           "categories": {}}
    for category, minimum, target in CATEGORIES:
        subset = [r for r in rows if r["category"] == category]
        failed = [r["id"] for r in subset if r["id"] in failures]
        passed = len(subset) - len(failed)
        out["categories"][category] = {
            "n": len(subset), "passed": passed,
            "rate": round(passed / len(subset), 4) if subset else None,
            "target": target, "minimum": minimum, "failed": failed}
    good = [r for r in rows if r["status"] == "ok"]
    for field in ("first_body_ms", "first_line_ms", "total_ms", "tps", "output_tokens"):
        values = [r[field] for r in good if r.get(field) is not None]
        out[field] = pct(values)
    out["modes"] = {}
    for mode in ("word", "phrase", "sentence", "nuance", "concept"):
        subset = [r for r in good if r["mode"] == mode]
        if subset:
            out["modes"][mode] = {
                "n": len(subset),
                "first_body_ms": pct([r["first_body_ms"] for r in subset]),
                "total_ms": pct([r["total_ms"] for r in subset])}
    return out


def safe_stdout():
    # Windows 默认控制台代码页（如 cp1252）无法输出中文类别名，统一改用 UTF-8。
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def main():
    safe_stdout()
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--review", type=Path, default=REVIEW)
    p.add_argument("--output", type=Path)
    a = p.parse_args()
    review = json.loads(a.review.read_text(encoding="utf-8"))
    results = [summarize(run) for run in review["runs"]]
    if a.output:
        a.output.write_text(json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    for res in results:
        passed = sum(c["passed"] for c in res["categories"].values())
        print(res["id"], f"{passed}/{res['requests']}", "P50/P95 total",
              res["total_ms"][1], res["total_ms"][2], "first_body", res["first_body_ms"][1])
        for category, stats in res["categories"].items():
            mark = "OK" if stats["rate"] >= stats["target"] else "MISS"
            print("  ", category, f"{stats['passed']}/{stats['n']}",
                  f"{stats['rate']*100:.1f}%", "target", f"{stats['target']*100:.0f}%", mark,
                  ",".join(stats["failed"]))


if __name__ == "__main__":
    main()
