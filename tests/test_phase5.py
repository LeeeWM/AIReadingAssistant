from pathlib import Path
import json
import unittest

ROOT = Path(__file__).resolve().parents[1]


class Phase5Tests(unittest.TestCase):
    def test_nuance_and_concept_templates_exist(self):
        for name, hints in {
            "nuance": ["字面意思", "语气", "可能", "剧透"],
            "concept": ["术语", "论点", "背景", "出处"],
        }.items():
            text = (ROOT / f"prompts/{name}.txt").read_text(encoding="utf8")
            for hint in hints:
                self.assertIn(hint, text)

    def test_popup_exposes_modes_learning_and_dictionary(self):
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf8")
        # The two reading modes are "细读" / "概念" now and explain themselves on hover.
        for needle in ["细读", "概念", "分析语气、反讽和言外之意", "解释术语在本文中的含义",
                       "CmdNuance", "CmdConcept", "CmdSave", "CmdLearning", "已收藏到生词本",
                       "recordHistory", "dictionary.json", "formatBrief"]:
            self.assertIn(needle, popup)
        self.assertNotIn("文学细读", popup)
        self.assertNotIn("学术概念", popup)
        # Single-row footer: the saved state, the "…" menu and the primary button.
        for needle in ["已收藏 ✓", "查看原句", "手动查询", "打开生词本", "CmdMore", "accentFill"]:
            self.assertIn(needle, popup)

    def test_learning_window_and_storage_integration(self):
        # The vocabulary/history UI now lives in the hub window (home_window.cpp).
        ui = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf8")
        for needle in ["开启历史记录", "查询历史", "保存原句", "导出 CSV", "保存备注",
                       "生词本", "历史记录说明", "GetSaveFileNameW"]:
            self.assertIn(needle, ui)
        storage = (ROOT / "src/storage/learning.cpp").read_text(encoding="utf8")
        self.assertIn("winsqlite3.dll", storage)
        self.assertIn("CREATE TABLE IF NOT EXISTS vocabulary", storage)
        self.assertIn("CREATE TABLE IF NOT EXISTS history", storage)
        self.assertIn("CREATE TABLE IF NOT EXISTS cache", storage)
        # No history or cache writes unless the user enabled them.
        self.assertIn("!settings_.historyEnabled", storage)
        self.assertIn("!settings_.cacheEnabled", storage)

    def test_result_cache_wired_into_query_path(self):
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf8")
        for needle in ["cacheLookup", "cachePut", "cache=hit", "cacheHit",
                       "setDictionaryVersion", "promptVersion_", "quantizationOf",
                       "ChatOutcome::Status::Ok"]:
            self.assertIn(needle, controller)
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf8")
        self.assertIn("controller_->store()", popup)
        self.assertIn("setDictionaryVersion", popup)
        self.assertIn("缓存命中", popup)
        prompts = (ROOT / "src/query/prompt.cpp").read_text(encoding="utf8")
        self.assertIn("std::string promptVersion(const PromptSet& set)", prompts)
        storage = (ROOT / "src/storage/learning.cpp").read_text(encoding="utf8")
        self.assertIn("add(f.generation)", storage)

    def test_dictionary_fixture_has_license_metadata(self):
        data = json.loads((ROOT / "tests/fixtures/dictionary-sample.json").read_text(encoding="utf8"))
        meta = data["meta"]
        for key in ["name", "version", "license", "source"]:
            self.assertTrue(meta[key])
        self.assertIn("not a real dictionary", meta["source"])
        # The repository must not silently ship a real bundled dictionary.
        self.assertFalse((ROOT / "config/dictionary.json").exists())
        self.assertIn("dictionary-format.md", (ROOT / "docs/progress.md").read_text(encoding="utf8"))


if __name__ == "__main__":
    unittest.main()
