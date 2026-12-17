from pathlib import Path
import re
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[1]


class RepositoryTests(unittest.TestCase):
    def test_agent_rules_and_baseline(self):
        rules = (ROOT / "AGENTS.md").read_text(encoding="utf-8")
        self.assertIn("每次改动完成后，都必须创建一个对应的Git commit", rules)
        self.assertIn("必须编写或更新相关测试", rules)
        baseline = (ROOT / "docs/产品需求与实施指南.md").read_text(encoding="utf-8")
        self.assertIn("### 11.1", baseline)
        self.assertIn("## 12.", baseline)

    def test_local_markdown_links(self):
        for md in [*ROOT.glob("*.md"), *ROOT.glob("docs/*.md")]:
            for target in re.findall(r"\]\(([^)]+)\)", md.read_text(encoding="utf-8")):
                if "://" not in target and not target.startswith("#"):
                    self.assertTrue((md.parent / target.split("#")[0]).exists(), (md, target))

    def test_settings_window_and_hotkey_entry(self):
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        settings = (ROOT / "src/app/settings.cpp").read_text(encoding="utf-8")
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        self.assertIn("HomeWindow", main)
        self.assertIn("kMenuHome", main)
        self.assertIn("kMenuSettings", main)
        self.assertIn("HomeSection::Settings", main)
        self.assertIn("RegisterHotKey", main)
        self.assertIn("UnregisterHotKey", main)
        self.assertIn("saveConfig(next)", main)
        self.assertIn("setTemperature", main)
        self.assertIn("validateSettings", settings)
        self.assertIn("validateSettings", home)
        self.assertIn("settings saved", main)
        self.assertIn("parseConfigJson", config)
        # Tray icon click/menu opens the hub window; popup library button routes to it.
        self.assertIn("WM_LBUTTONUP", main)
        self.assertIn("打开主界面", main)
        self.assertIn("setLibraryOpener", main)
        self.assertIn("HomeSection::Vocabulary", main)
        self.assertIn("setDataChanged", main)

    def test_mini_lookup_hotkey_wiring(self):
        # 阶段 1: 迷你查词热键 + 统一取词. The config keys, the hotkey registration and the
        # settings row all have to exist for the wiring to be real.
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        config_h = (ROOT / "src/app/config.h").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        settings = (ROOT / "src/app/settings.cpp").read_text(encoding="utf-8")
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf-8")
        self.assertIn('miniHotkey{L"ctrl+m"}', config_h)
        self.assertIn('"miniHotkey"', config)
        self.assertIn('"miniWidth"', config)
        self.assertIn('"miniHeight"', config)
        self.assertIn("kMiniHotkeyId", main)
        self.assertIn("restoreMiniHotkey", main)
        self.assertIn("applyMiniHotkey", main)
        self.assertIn("triggerMiniLookup", main)
        self.assertIn("hoverHotkeyMerged", main)
        self.assertIn("迷你查词…", main)
        self.assertNotIn("手动查询…", main)
        self.assertIn("openMini", popup)
        self.assertIn("miniHotkey", settings)
        self.assertIn("迷你查词快捷键", settings)
        self.assertIn("miniHotkeyLabel", home)
        self.assertIn("hoverHotkeyMergeNote", home)
        self.assertIn("editMini_", home)
        # The unified 取词 path logs which branch answered, so a real-machine check can tell
        # 单词 / 短语 / 句子 apart in app.log.
        self.assertIn("capture path=", controller)

    def test_popup_copy_feedback(self):
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        self.assertIn("已复制解释", popup)
        self.assertIn("复制失败", popup)
        self.assertIn("kNoticeTimer", popup)

    def test_resume_and_unload_wiring(self):
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf-8")
        runtime = (ROOT / "src/inference/runtime.cpp").read_text(encoding="utf-8")
        self.assertIn("case WM_POWERBROADCAST:", main)
        self.assertIn("PBT_APMRESUMEAUTOMATIC", main)
        self.assertIn("app.controller->onResume()", main)
        self.assertIn("app.hotkeyPaused", main)
        self.assertIn("registerStoredHotkey(app)", main)
        self.assertIn("manuallyUnloaded_", controller)
        self.assertIn("runtime_.isHealthy()", controller)
        self.assertIn("TerminateProcess", runtime)
        self.assertIn("isProcessAlive()", runtime)

    def test_lifecycle_modes_and_resource_monitor_wiring(self):
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        settings = (ROOT / "src/app/settings.cpp").read_text(encoding="utf-8")
        runtime = (ROOT / "src/inference/runtime.cpp").read_text(encoding="utf-8")
        resources = (ROOT / "src/app/resources.cpp").read_text(encoding="utf-8")
        self.assertIn("lifecycle", config)
        self.assertIn("idle_unload_minutes", config)
        self.assertIn("LifecycleMode::Eco", controller)
        self.assertIn("runtime idle unloaded", controller)
        self.assertIn("Phase::NeedsLoad", controller)
        self.assertIn("query needs_load", controller)
        self.assertIn("requestLoad", controller)
        self.assertIn("kMenuLoad", main)
        self.assertIn("kMenuModeEco", main)
        self.assertIn("kMenuModeManual", main)
        self.assertIn("formatResourceSummary", main)
        self.assertIn("CmdLoad", popup)
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        self.assertIn("空闲卸载", home)
        self.assertIn("READING_ASSISTANT_ENGINE", runtime)
        self.assertIn("QueryVideoMemoryInfo", resources)

    def test_compatibility_matrix_overview(self):
        matrix = (ROOT / "docs/compatibility.md").read_text(encoding="utf-8")
        self.assertIn("## 支持矩阵总览", matrix)
        for name in ["Edge 159.0.4402.55", "Chrome 159.0.8154.59", "Rodel Reader",
                     "Firefox 162.0", "Microsoft Word", "多显示器"]:
            self.assertIn(name, matrix)
        self.assertIn("未测试", matrix)
        self.assertIn("部分验证", matrix)

    def test_round1_review_recorded_and_readme_test_list_current(self):
        progress = (ROOT / "docs/progress.md").read_text(encoding="utf-8")
        self.assertIn("Round 1 交付复核（Foxtrot）", progress)
        self.assertIn("缓存未接入查询链路", progress)
        self.assertIn("三种生命周期模式", progress)
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn("project / learning", readme)

    def test_private_and_generated_files_ignored(self):
        if not (ROOT / ".git").exists():
            self.skipTest("Source archive without Git metadata")
        paths = ["models/weights.gguf", "runtime/tool.exe", "build/cache",
                 "sample.gguf.part", "config.local.json", ".env", "reading.db-wal",
                 "private/notes.md", "output/result.json", "query.log", "crash.dmp"]
        result = subprocess.run(["git", "check-ignore", "--no-index", "--", *paths],
                                capture_output=True,
                                cwd=ROOT, check=True, text=True)
        self.assertEqual(result.stdout.splitlines(), paths)
