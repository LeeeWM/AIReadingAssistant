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
        popup += (ROOT / "src/app/popup_paint.cpp").read_text(encoding="utf8")
        # The two reading modes are "细读" / "概念" now and explain themselves on hover.
        for needle in ["细读", "概念", "分析语气、反讽和言外之意", "解释术语在本文中的含义",
                       "CmdNuance", "CmdConcept", "CmdSave", "CmdLearning", "已收藏到生词本",
                       "recordHistory", "dictionary.json", "formatBrief"]:
            self.assertIn(needle, popup)
        self.assertNotIn("文学细读", popup)
        self.assertNotIn("学术概念", popup)
        # Single-row footer: the saved state, the "…" menu and the primary button.
        for needle in ["已收藏 ✓", "查看原句", "迷你查词", "打开生词本", "CmdMore", "accentFill"]:
            self.assertIn(needle, popup)
        # Answer rows: the label column and the focus row (本句义 / 译文).
        for needle in ["parseRows", "resultLabels", "RowFocus", "fontFocus_", "labelIndent_"]:
            self.assertIn(needle, popup)

    def test_answer_templates_use_fixed_chinese_labels(self):
        common = (ROOT / "prompts/common.txt").read_text(encoding="utf8")
        word = (ROOT / "prompts/word.txt").read_text(encoding="utf8")
        sentence = (ROOT / "prompts/sentence.txt").read_text(encoding="utf8")
        repeated = (ROOT / "prompts/repeated.txt").read_text(encoding="utf8")
        for name, text in [("word", word), ("repeated", repeated)]:
            for label in ["词性：", "本句义：", "用法：", "整句："]:
                self.assertIn(label, text, name)
        for label in ["译文：", "主干：", "修饰：", "难点："]:
            self.assertIn(label, sentence)
        # Phonetics come from the offline dictionary only, never from the model, and the
        # English sentence is not echoed back.
        self.assertIn("音标", common)
        for name, text in [("word", word), ("sentence", sentence), ("repeated", repeated)]:
            self.assertIn("不要输出音标", text, name)
            self.assertIn("英文原文", text, name)
        self.assertIn("take ... for granted", word)
        # Object + object complement is pinned down, so a small model cannot read
        # "rather trying" as a modifier of "attitude".
        self.assertIn("主语 + 谓语 + 宾语", sentence)
        self.assertIn("宾语补足语", sentence)
        self.assertIn("不要列在这里", sentence)
        self.assertIn("绝不要放进「修饰」", sentence)
        # Two occurrences of one word are told apart by the words around 【】.
        self.assertIn("a / an / the", repeated)
        # The other modes keep their own wording and stay out of the label layout.
        for name in ["phrase", "nuance", "concept", "idiom", "dialogue", "ambiguous"]:
            text = (ROOT / f"prompts/{name}.txt").read_text(encoding="utf8")
            for label in ["词性：", "本句义：", "译文：", "主干："]:
                self.assertNotIn(label, text, name)
        prompts = (ROOT / "src/query/prompt.cpp").read_text(encoding="utf8")
        for needle in ["ResultLabels resultLabels(Mode mode)",
                       "bool templateHasLabels(std::string_view text, Mode mode)"]:
            self.assertIn(needle, prompts)
        # Changing any template changes the identity used by the result cache key.
        self.assertIn("h ^= 0xff; h *= 1099511628211ULL;", prompts)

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

    def test_round3_interface_fixes(self):
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf8")
        popup_h = (ROOT / "src/app/popup.h").read_text(encoding="utf8")
        # Manual query: themed fields (WM_CTLCOLOREDIT + a frame drawn by the popup), no
        # duplicated instruction block, primary 查询 button, Ctrl+Enter submits.
        for needle in ["WM_CTLCOLOREDIT", "manualPalette", "drawField", "manualSubmitKey",
                       "CmdRun", "markLookedUp"]:
            self.assertIn(needle, popup)
        self.assertNotIn("WS_EX_CLIENTEDGE", popup)
        self.assertNotIn("kManualHintDefault", popup)
        self.assertNotIn("在「原句」里用鼠标选中目标词", popup)
        self.assertIn("bool primary", popup_h)

    def test_round3_hub_and_docs(self):
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf8")
        for needle in ["overviewTiles", "showHowTo", "howToHeadline", "historySubtitle",
                       "showHistoryContext", "toggleAdvanced", "showIdleMinutes",
                       "CmdToggleAdvanced", "lifecycleModeLabel", "空闲卸载"]:
            self.assertIn(needle, home)
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf8")
        for label in ["始终就绪", "空闲时释放显存", "手动加载"]:
            self.assertIn(label, config)
        self.assertIn('hotkey{L"ctrl+alt+q"}', (ROOT / "src/app/config.h").read_text(encoding="utf8"))
        brief = (ROOT / "docs/design-brief/README.md").read_text(encoding="utf8")
        self.assertIn("默认 `Ctrl + Alt + Q`", brief)
        self.assertNotIn("默认 `Ctrl + Q`", brief)
        # Mode names are unified with the popup chips everywhere in the UI code.
        self.assertNotIn("文学细读", home)
        self.assertNotIn("学术概念", home)
        self.assertNotIn("文学细读", (ROOT / "src/app/home_model.cpp").read_text(encoding="utf8"))
        self.assertNotIn("学术概念", (ROOT / "src/app/home_model.cpp").read_text(encoding="utf8"))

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
