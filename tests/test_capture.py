import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


class CaptureTests(unittest.TestCase):
    def test_web_matrix(self):
        rows = json.loads((ROOT / "benchmarks/web-capture.json").read_text(encoding="utf8"))
        expected = {"duck-verb": (12, 16), "duck-noun": (22, 26), "granted": (24, 31),
                    "phrase": (20, 31), "sentence": (0, 84), "charge": (0, 6),
                    "empty": (0, 0), "protected": (0, 0)}
        for app in ("Edge", "Chrome"):
            cases = {r["case"]: r for r in rows if r["app"] == app}
            self.assertEqual(cases.keys(), expected.keys())
            for key, row in cases.items():
                with self.subTest(app=app, case=key):
                    self.assertTrue(row["focus"] and row["clipboard_unchanged"])
                    self.assertEqual((row["start"], row["end"]), expected[key])
                    self.assertEqual(row["issue"], {"empty": 1, "protected": 3}.get(key, 0))
                    if row["issue"]:
                        self.assertNotIn("selected", row)
                        self.assertNotIn("context", row)
                    else:
                        self.assertTrue(row["rect"])
                        self.assertEqual(row["context"][row["start"]:row["end"]], row["selected"])
                        self.assertEqual(row["level"], int(key != "charge"))
                        self.assertEqual(row["verified"], key != "charge")

    def test_no_clipboard_fallback(self):
        code = (ROOT / "src/capture/automation.cpp").read_text(encoding="utf8")
        for api in ("OpenClipboard", "GetClipboardData", "SetClipboardData", "SendInput"):
            self.assertNotIn(api, code)

    def test_embedded_webview_requires_child_browser_process(self):
        code = (ROOT / "src/capture/automation.cpp").read_text(encoding="utf8")
        self.assertIn("relatedBrowserWindow", code)
        self.assertIn("parentProcess(pid) == hostPid", code)
        self.assertIn("Chrome_WidgetWin_1", code)
        self.assertIn("focusedIn(automation, browser, inner)", code)
