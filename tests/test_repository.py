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

    def test_mini_window_stage2_wiring(self):
        # 阶段 2: 迷你查词窗口. The mini form, its five tool buttons, the input row, the
        # collapsible 原句 box, 最近查词 and the 划词带入 prefill job all have to be wired.
        popup_h = (ROOT / "src/app/popup.h").read_text(encoding="utf-8")
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf-8")
        controller_h = (ROOT / "src/app/controller.h").read_text(encoding="utf-8")
        automation = (ROOT / "src/capture/automation.cpp").read_text(encoding="utf-8")
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        config_h = (ROOT / "src/app/config.h").read_text(encoding="utf-8")
        self.assertIn("miniMode_", popup_h)
        self.assertIn("miniVisible", popup_h)
        self.assertIn("miniSubmitKey", popup_h)
        self.assertIn("CmdMiniSettings", popup_h)
        self.assertIn("CmdMiniPaste", popup_h)
        self.assertIn("CmdMiniSave", popup_h)
        self.assertIn("CmdRecent0", popup_h)
        self.assertIn("layoutMiniHead", popup)
        self.assertIn("drawMiniHead", popup)
        self.assertIn("迷你查词", popup)
        self.assertIn("输入单词、短语或句子", popup)
        self.assertIn("imeComposing", popup)
        self.assertIn("ImmGetCompositionStringW", popup)
        self.assertIn("kMiniRecents", popup)
        # The old two-field manual form is gone.
        self.assertNotIn("手动查询", popup)
        self.assertNotIn("Screen::Manual", popup)
        # 划词带入: the prefill job reads the selection only and never queries.
        self.assertIn("MiniPrefill", controller_h)
        self.assertIn("beginMiniPrefill", controller_h)
        self.assertIn("Job::Type::MiniPrefill", controller)
        self.assertIn("captureSelection", controller)
        self.assertIn("captureSelection", automation)
        self.assertIn("mini prefill issue=", controller)
        self.assertIn("beginMiniPrefill", main)
        self.assertIn("mini hotkey closed", main)
        self.assertIn("setSettingsOpener", main)
        # Mini size persistence keeps the popup pair untouched.
        self.assertIn("loadMiniSize", config)
        self.assertIn("saveMiniSize", config)
        self.assertIn("kMiniWidthMin = 340", config_h)
        self.assertIn("kMiniHeightMin = 380", config_h)
        self.assertIn("loadMiniSize(&otherSizeW_, &otherSizeH_)", popup)
        self.assertIn("saveMiniSize(sizeW_, sizeH_)", popup)

    def test_search_page_stage3_wiring(self):
        # 阶段 3: 共享词典渲染 + 主界面查词（欧路式）+ 主界面同屏流式 AI 详解.
        dict_view = (ROOT / "src/app/dict_view.h").read_text(encoding="utf-8")
        dict_view_cpp = (ROOT / "src/app/dict_view.cpp").read_text(encoding="utf-8")
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        popup_h = (ROOT / "src/app/popup.h").read_text(encoding="utf-8")
        home_h = (ROOT / "src/app/home_window.h").read_text(encoding="utf-8")
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        home_model = (ROOT / "src/app/home_model.cpp").read_text(encoding="utf-8")
        controller_h = (ROOT / "src/app/controller.h").read_text(encoding="utf-8")
        controller = (ROOT / "src/app/controller.cpp").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")

        # 共享词典渲染: one renderer for the 词源 / 综合 books, used by both windows.
        for needle in ["class DictView", "struct DictLine", "struct DictArea", "DictBlockRule",
                       "DictBlockTitle", "DictBlockLine", "drawLine", "drawTitle", "setWord",
                       "gapBefore"]:
            self.assertIn(needle, dict_view)
        for needle in ["parseRichBody", "wrapRich", "runColor", "RichTone::Pos"]:
            self.assertIn(needle, dict_view_cpp)
        self.assertIn("dictView_", popup_h)
        self.assertIn("DictView dictView_", (ROOT / "src/app/home_window.h").read_text(encoding="utf-8"))
        self.assertIn("dictView_.layout(", popup)
        self.assertIn("dictView_.drawLine(", popup)
        self.assertIn("dictView_.layout(", home)
        self.assertIn("dictView_.drawLine(", home)
        self.assertIn("dictView_.setWord(", home)
        # The one-off copies are gone from the popup: one wrapping/measuring code path only.
        for stale in ["layoutDictEntry", "dictGapBefore", "dictCache_", "dictBlocks_", "fontDict_"]:
            self.assertNotIn(stale, popup)
            self.assertNotIn(stale, popup_h)
        self.assertIn("src/app/dict_view.cpp", cmake)
        self.assertEqual(cmake.count("src/app/dict_view.cpp"), 2, "app + popup_tests")

        # Controller: a second observer, addressed per query.
        for needle in ["setHomeNotify", "beginHomeSnapshot"]:
            self.assertIn(needle, controller_h)
        self.assertIn("setHomeNotify", controller)
        self.assertIn("beginHomeSnapshot", controller)
        self.assertIn("homeNotify_", controller_h)
        self.assertIn("job.target", controller)
        self.assertIn("post(new Update(u), target)", controller)
        self.assertIn("post(new Update(u), job.target)", controller)

        # 查词 page in the hub window.
        self.assertIn("HomeSection { Overview = 0, Vocabulary = 1, History = 2, Settings = 3, Search = 4 }",
                      home_h)
        self.assertIn("{HomeSection::Search, CmdNavSearch", home)
        self.assertIn("case 4: { // 查词: magnifier", home)
        for needle in ["CmdNavSearch", "CmdSearchSubmit", "CmdSearchFocus", "CmdSearchSpeakUk",
                       "CmdSearchSave", "CmdSearchCopy", "CmdSearchWeb", "CmdSearchWiki",
                       "CmdSearchRetry", "CmdSearchStop", "CmdSearchLoad"]:
            self.assertIn(needle, home_h)
            self.assertIn(needle, home)
        # The command ids are what scripts/home_search_shots.ps1 posts: keep the enum order.
        self.assertIn("CmdNavSearch, CmdSearchSubmit, CmdSearchFocus,\n"
                      "        CmdSearchSpeakUk, CmdSearchSpeakUs,\n"
                      "        CmdSearchSave, CmdSearchCopy, CmdSearchWeb, CmdSearchWiki,\n"
                      "        CmdSearchRetry, CmdSearchStop, CmdSearchLoad", home_h)
        self.assertIn("kEditQuery = 309", home)
        self.assertIn("输入单词、短语或句子", home)
        self.assertIn("editQuery_", home_h)
        self.assertIn("void drawSearch(HDC dc, const RECT& area)", home_h)
        self.assertIn("void HomeWindow::drawSearch(HDC dc, const RECT& area)", home)
        self.assertIn("case HomeSection::Search: drawSearch(dc, content); break;", home)
        self.assertIn("case WM_APP_UPDATE:", home)
        self.assertIn("onUpdate(*update)", home)
        self.assertIn("void HomeWindow::onUpdate(const Update& update)", home)
        self.assertIn("controller_->setHomeNotify(hwnd_)", home)
        self.assertIn("setHomeNotify(nullptr)", home)
        # 收藏 / 朗读 / 复制 / 重新查询 go through the same store and speech backend.
        self.assertIn("addVocabulary", home)
        self.assertIn("speech_->speak(searchText_", home)
        self.assertIn("SetClipboardData", home)
        self.assertIn("beginHomeSnapshot(searchSnapshot_)", home)
        self.assertIn("manual(query, L\"\", {})", home)
        # The header search box is the only lookup input; the prompt only focuses it.
        self.assertIn("CmdSearchFocus", home)
        self.assertIn("SetFocus(editQuery_)", home)
        self.assertIn("drawSearchPrompt", home)
        # IME: an open composition owns Enter, exactly like 迷你查词.
        self.assertIn("imeComposing(h)", home)
        self.assertIn("ImmGetCompositionStringW", home)
        # 网页搜索 / 百科 open the default browser through the host hooks.
        for needle in ["openWebSearch", "openEncyclopedia"]:
            self.assertIn(needle, home_h)
            self.assertIn(needle, main)
        self.assertIn("home::webSearchUrl", main)
        self.assertIn("home::webEncyclopediaUrl", main)
        self.assertIn("ShellExecuteW", main)

        # Pure helpers of the page live in home_model (covered by home_tests).
        for needle in ["std::wstring searchQuery", "std::string searchModeKey",
                       "bool searchLooksUpDictionary", "std::vector<AnswerRow> answerRows",
                       "answerStatusText", "answerMetaText", "dictionaryEmptyNote",
                       "percentEncode", "webSearchUrl", "webEncyclopediaUrl"]:
            self.assertIn(needle, home_model)
        # Browser URLs never go online from the app itself: they are opened, not fetched.
        self.assertNotIn("WinHttp", home)
        self.assertNotIn("winhttp", home)

        # The test hook command path and the docs of this stage exist.
        self.assertIn("enableTestHook", home_h)
        self.assertIn("ReadingAssistant.HomeCmd", main)
        self.assertTrue((ROOT / "scripts/home_search_shots.ps1").exists())
        manual = (ROOT / "docs/user-manual.md").read_text(encoding="utf-8")
        self.assertIn("查词", manual)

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
