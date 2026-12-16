"""Print per-temperature diagnostic timings. Semantic grades require a separate review."""
import argparse
import json
import math
from pathlib import Path
import statistics


def percentiles(values):
    if not values:
        return None
    ordered = sorted(values)
    return [len(values), round(statistics.median(ordered), 2), ordered[math.ceil(.95*len(ordered))-1]]


def describe(rows):
    good = [r for r in rows if r["status"] == "ok"]
    result = {"requests": len(rows), "complete": len(good)}
    for field in ("uia_ms", "first_body_ms", "first_line_ms", "total_ms", "ttft_ms",
                  "prompt_ms", "prompt_tps", "input_tokens", "output_tokens", "tps"):
        values = [r[field] for r in good if r.get(field) is not None]
        if values:
            result[field] = percentiles(values)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--modes", action="store_true")
    args = parser.parse_args()
    for path in args.files:
        report = json.loads(path.read_text(encoding="utf-8"))
        for temp in sorted({r["temperature"] for r in report["rows"]}):
            rows = [r for r in report["rows"] if r["temperature"] == temp]
            print(path.name, report["prompt"], temp, json.dumps(describe(rows)))
            if args.modes:
                for mode in ("word", "phrase", "sentence"):
                    subset = [r for r in rows if r["mode"] == mode]
                    if subset:
                        print(mode, json.dumps(describe(subset)))
