import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from benchmarks import run, quality_summary, stress  # noqa: E402


class Phase4Tests(unittest.TestCase):
    def setUp(self):
        self.cases = run.load_cases(ROOT / "benchmarks/cases_phase4.json")
        self.review = json.loads((ROOT / "benchmarks/phase4-review.json").read_text(encoding="utf-8"))

    def test_case_set_meets_category_minimums_and_fields(self):
        self.assertEqual(len(self.cases), 140)
        self.assertEqual(len({c["id"] for c in self.cases}), 140)
        counts = {}
        for case in self.cases:
            counts[case["category"]] = counts.get(case["category"], 0) + 1
            self.assertIn(case["split"], {"dev", "holdout"})
            self.assertIn(case["mode"], run.MODES)
            for field in ("reference", "must", "allow", "reject", "text"):
                self.assertTrue(case[field].strip(), (case["id"], field))
            self.assertEqual(case["text"].count("["), 1, case["id"])
            self.assertEqual(case["text"].count("]"), 1, case["id"])
            text, span, template = run.fixture(case)
            left, word, _ = run.split_case(case)
            self.assertEqual(span, [run.units(left), run.units(left + word)])
            if text.startswith("整句："):
                self.assertEqual(text, "整句：" + word)
            else:
                self.assertIn("【" + word + "】", text)
            self.assertTrue(run.prompt(template))
        for category, minimum, _target in quality_summary.CATEGORIES:
            self.assertGreaterEqual(counts.get(category, 0), minimum, category)
        self.assertEqual(sum(counts.values()), 140)
        self.assertTrue(any(c["split"] == "dev" for c in self.cases))
        self.assertTrue(any(c["split"] == "holdout" for c in self.cases))

    def test_prompt_revision_and_mode_limits(self):
        self.assertEqual(run.revision(), self.review["prompt"])
        self.assertEqual(run.MODES["nuance"], 256)
        self.assertEqual(run.MODES["concept"], 384)
        for mode in ("nuance", "concept"):
            self.assertTrue(run.prompt(mode))
        nuance = next(c for c in self.cases if c["mode"] == "nuance")
        concept = next(c for c in self.cases if c["mode"] == "concept")
        self.assertEqual(run.fixture(nuance)[2], "nuance")
        self.assertEqual(run.fixture(concept)[2], "concept")

    def test_review_records_valid_ids_and_targets(self):
        ids = {c["id"] for c in self.cases}
        self.assertEqual({r["id"] for r in self.review["runs"]},
                         {"4b-t02-all", "4b-t04-all", "4b-t07-all", "9b-t02-all"})
        for entry in self.review["runs"]:
            self.assertTrue(entry["reports"])
            for group in ("fails", "flaws"):
                self.assertTrue(set(entry[group]) <= ids, (entry["id"], group))
                for reason in entry[group].values():
                    self.assertTrue(reason.strip())
            self.assertFalse(set(entry["fails"]) & set(entry["flaws"]))

    def test_quality_report_documents_results_and_limits(self):
        report = (ROOT / "docs/quality-report.md").read_text(encoding="utf-8")
        for needle in ["140", "95 / 45", "137/140", "140/140", "P50", "P95",
                       "普通词汇", "熟词生义", "固定搭配", "长难句", "文学语气", "学术概念",
                       "Q6_K", "Q4_K_M", "未测", "temp 0.2", "benchmarks/stress.py"]:
            self.assertIn(needle, report)
        benchmark = (ROOT / "docs/benchmark-results.md").read_text(encoding="utf-8")
        self.assertIn("Phase 4", benchmark)
        self.assertIn("quality-report.md", benchmark)
        self.assertTrue(callable(stress.main))
        summary = (ROOT / "benchmarks/quality_summary.py").read_text(encoding="utf-8")
        self.assertIn("reconfigure(encoding=\"utf-8\"", summary)
        # 非 UTF-8 控制台（Windows cp1252）下打印中文类别也不应抛 UnicodeEncodeError。
        self.assertTrue(callable(quality_summary.safe_stdout))


if __name__ == "__main__":
    unittest.main()
