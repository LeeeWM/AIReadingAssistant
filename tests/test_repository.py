import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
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

    def test_ocr_distribution(self):
        script = (ROOT / "scripts/package.ps1").read_text(encoding="utf-8")
        for required in (r"runtime\tesseract", "tesseract.exe", "LICENSE-tesseract.txt",
                         r"tessdata\eng.traineddata", r"tessdata\configs\tsv",
                         "reading-scanned.pdf", "reading-scanned-page.png",
                         "框选识别", "ocrBundled = $ocrBundled"):
            self.assertIn(required, script)

    @unittest.skipUnless(os.name == "nt", "Windows PowerShell configuration helper")
    def test_configure_preserves_lookup_preferences(self):
        package = (ROOT / "scripts/package.ps1").read_text(encoding="utf-8")
        body = package.split("$configureScript = @'\n", 1)[1].split("\n'@", 1)[0]
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "runtime/vendor").mkdir(parents=True)
            (root / "runtime/llama-server.exe").touch()
            (root / "prompts").mkdir()
            model = root / "示例.gguf"
            model.touch()
            helper = root / "configure.ps1"
            helper.write_text(body, encoding="utf-8-sig")
            cfg = root / "ReadingAssistant/config.json"
            cfg.parent.mkdir()
            original = {"miniHotkey": "", "hotkey": "ctrl+f10", "miniWidth": 410,
                        "readAloud": "click", "silentStart": False, "model": str(model),
                        "extra": {"settings": {"flags": ["a", "b"]}}}
            cfg.write_text(json.dumps(original, ensure_ascii=False), encoding="utf-8")

            def configure():
                return subprocess.run(
                    ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                     str(helper), "-ModelPath", str(model)], cwd=root,
                    env=dict(os.environ, APPDATA=temp, LOCALAPPDATA=temp),
                    creationflags=subprocess.CREATE_NO_WINDOW, capture_output=True, timeout=15)

            result = configure()
            self.assertEqual(result.returncode, 0, result.stderr)
            current = json.loads(cfg.read_text(encoding="utf-8-sig"))
            for key, value in original.items():
                self.assertEqual(current.get(key), value, key)
            self.assertEqual(current["engine"], str(root / "runtime/llama-server.exe"))
            cfg.write_text("{bad", encoding="utf-8")
            self.assertNotEqual(configure().returncode, 0)
            self.assertEqual(cfg.read_bytes(), b"{bad")

    @unittest.skipUnless(os.name == "nt", "Windows portable package")
    def test_offline_ocr_package_and_safe_replace(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in ("scripts/package.ps1", "CMakeLists.txt", "THIRD-PARTY-NOTICES.md",
                         "tests/fixtures/reading.html", "tests/fixtures/dictionary-sample.json",
                         "tests/fixtures/compat/reading-scanned.pdf",
                         "tests/fixtures/compat/reading-scanned-page.png"):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT / name, root / name)
            for name in ("docs", "prompts"):
                (root / name).mkdir()
                for item in (ROOT / name).glob("*"):
                    if item.is_file():
                        shutil.copyfile(item, root / name / item.name)
            for name in ("build/Release/ReadingAssistant.exe", "build/Release/ReaderAsk.exe",
                         "build/Release/ReaderProbe.exe", "runtime/tesseract/tesseract.exe",
                         "runtime/tesseract/LICENSE-tesseract.txt", "runtime/tesseract/required.dll",
                         "runtime/tesseract/tessdata/eng.traineddata",
                         "runtime/tesseract/tessdata/configs/tsv", "runtime/tesseract/ignore.png"):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(b"fixture")

            def package():
                return subprocess.run(
                    ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                     str(root / "scripts/package.ps1"), "-SkipBuild", "-SkipRuntime"],
                    cwd=root, creationflags=subprocess.CREATE_NO_WINDOW,
                    capture_output=True, timeout=40)

            result = package()
            self.assertEqual(result.returncode, 0, result.stderr)
            stage, = (root / "dist").iterdir()
            manifest = json.loads((stage / "manifest.json").read_text(encoding="utf-8-sig"))
            self.assertTrue(manifest["ocrBundled"])
            self.assertFalse(manifest["runtimeBundled"])
            self.assertIn("runtime/tesseract/required.dll", manifest["files"])
            self.assertIn("samples/reading-scanned-page.png", manifest["files"])
            self.assertIn("samples/reading-scanned.pdf", manifest["files"])
            self.assertFalse((stage / "runtime/tesseract/ignore.png").exists())
            extra = stage / "my-reading.txt"
            extra.write_bytes(b"keep")
            self.assertNotEqual(package().returncode, 0)
            self.assertEqual(extra.read_bytes(), b"keep")

    def test_handoff_navigation(self):
        for name in ("README.md", "AGENTS.md"):
            self.assertIn("](docs/status.md)", (ROOT / name).read_text(encoding="utf-8"))
        status = (ROOT / "docs/status.md").read_text(encoding="utf-8")
        for path in ("scripts/build.ps1", "scripts/package.ps1", "tests/fixtures/reading.html"):
            self.assertIn(path, status)
            self.assertTrue((ROOT / path).is_file())

    def test_readme_local_links_and_entry_points(self):
        import re
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn("https://github.com/LeeeWM/AIReadingAssistant/releases/latest", readme)
        version = re.search(r"project\(ReadingAssistant VERSION ([0-9.]+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")).group(1)
        self.assertIn(f"ReadingAssistant-{version}-win-x64.zip", readme)
        links = re.findall(r"\]\(([^)]+)\)", readme)
        for required in ("docs/user-manual.md", "docs/release.md", "tests/fixtures/reading.html"):
            self.assertIn(required, links)
        for link in links:
            if "://" not in link and not link.startswith("#"):
                self.assertTrue((ROOT / link.split("#")[0]).is_file(), link)

    def test_mini_screenshot_global_keys_are_opt_in(self):
        script = (ROOT / "scripts/mini_shots.ps1").read_text(encoding="utf-8")
        self.assertIn("[switch]$TestCtrlM,", script)
        before, guarded = script.split("if ($TestCtrlM -and $logNowOpen", 1)
        self.assertNotIn("[Mini]::keybd_event(0x4D", before)
        self.assertIn("$config.miniHotkey -eq 'ctrl+m'", guarded)
        self.assertNotIn("[Mini]::keybd_event(0x4D", guarded.split("} else {", 1)[1])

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
        paint = (ROOT / "src/app/popup_paint.cpp").read_text(encoding="utf-8")
        self.assertIn("drawMiniHead", paint)
        self.assertIn("迷你查词", popup)
        self.assertIn("输入单词、短语或句子", popup)
        self.assertIn("imeComposing", popup)
        ime = (ROOT / "src/app/ime.h").read_text(encoding="utf-8")
        self.assertIn("ImmGetCompositionStringW", ime)
        self.assertIn("ImmReleaseContext", ime)
        self.assertIn('#include "app/ime.h"', popup)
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
        paint = (ROOT / "src/app/popup_paint.cpp").read_text(encoding="utf-8")
        self.assertIn("dictView_.drawLine(", paint)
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
        self.assertIn("speech_->speak(word, settingsCurrent_.voice, accent)", home)
        self.assertIn("SetClipboardData", home)
        self.assertIn("beginHomeSnapshot(searchSnapshot_)", home)
        self.assertIn("manual(query, L\"\", {})", home)
        # The header search box is the only lookup input; the prompt only focuses it.
        self.assertIn("CmdSearchFocus", home)
        self.assertIn("SetFocus(editQuery_)", home)
        self.assertIn("drawSearchPrompt", home)
        # IME: an open composition owns Enter, exactly like 迷你查词.
        self.assertIn("imeComposing(h)", home)
        self.assertIn('#include "app/ime.h"', home)
        # 网页搜索 / 百科 open the default browser through the host hooks (the URL builder is
        # the shared engine module of stage 4, see test_web_search_stage4_wiring below).
        for needle in ["openWebSearch", "openEncyclopedia"]:
            self.assertIn(needle, home_h)
            self.assertIn(needle, main)
        self.assertIn("openWebLink", main)
        self.assertIn("ShellExecuteW", main)

        # Pure helpers of the page live in home_model (covered by home_tests).
        for needle in ["std::wstring searchQuery", "std::string searchModeKey",
                       "bool searchLooksUpDictionary", "std::vector<AnswerRow> answerRows",
                       "answerStatusText", "answerMetaText", "dictionaryEmptyNote"]:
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

    def test_web_search_stage4_wiring(self):
        # 阶段 4: 网页搜索 + 百科 (shared engine module, config keys, three entry points, 设置页).
        weblink_h = (ROOT / "src/app/weblink.h").read_text(encoding="utf-8")
        weblink = (ROOT / "src/app/weblink.cpp").read_text(encoding="utf-8")
        config_h = (ROOT / "src/app/config.h").read_text(encoding="utf-8")
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        settings_h = (ROOT / "src/app/settings.h").read_text(encoding="utf-8")
        settings = (ROOT / "src/app/settings.cpp").read_text(encoding="utf-8")
        home_h = (ROOT / "src/app/home_window.h").read_text(encoding="utf-8")
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        home_model_h = (ROOT / "src/app/home_model.h").read_text(encoding="utf-8")
        home_model = (ROOT / "src/app/home_model.cpp").read_text(encoding="utf-8")
        popup_h = (ROOT / "src/app/popup.h").read_text(encoding="utf-8")
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")

        # 纯函数: UTF-8 percent encoding + the engine table of the three groups.
        for needle in ["enum class Group", "struct Engine", "engines()", "findEngine",
                       "isSearchEngineKey", "isEncyclopediaKey", "engineLabel", "webQueryText",
                       "percentEncode", "validTemplate", "webSearchUrl", "searchUrl",
                       "encyclopediaUrl", "{q}"]:
            self.assertIn(needle, weblink_h)
        for key in ['L"bing"', 'L"google"', 'L"baidu"', 'L"custom"', 'L"youdao"',
                    'L"cambridge"', 'L"wiki_zh"', 'L"wiki_en"', 'L"baike"']:
            self.assertIn(key, weblink)
        for url in ["https://www.bing.com/search?q={q}", "https://www.google.com/search?q={q}",
                    "https://www.baidu.com/s?wd={q}", "https://dict.youdao.com/result?word={q}",
                    "https://dictionary.cambridge.org/dictionary/english/{q}",
                    "https://zh.wikipedia.org/w/index.php?search={q}",
                    "https://en.wikipedia.org/w/index.php?search={q}",
                    "https://baike.baidu.com/search/word?word={q}"]:
            self.assertIn(url, weblink)
        # 中文标签 of the chips in the settings page / the menus.
        for label in ["L\"必应\"", "L\"Google\"", "L\"百度\"", "L\"自定义\"", "L\"有道\"",
                      "L\"剑桥\"", "L\"维基中文\"", "L\"维基英文\"", "L\"百度百科\""]:
            self.assertIn(label, weblink)
        # The single copy of the encoder: home_model no longer carries its own (stage 3 placeholder).
        for stale in ["percentEncode", "webSearchUrl", "webEncyclopediaUrl"]:
            self.assertNotIn(stale, home_model)
            self.assertNotIn(stale, home_model_h)
        self.assertIn("web::webQueryText", home_model)

        # config.json keys with defaults and fallbacks.
        for needle in ["webSearchEngine{L\"bing\"}", "webEncyclopedia{L\"wiki_zh\"}",
                       "webSearchTemplate"]:
            self.assertIn(needle, config_h)
        for needle in ['parsed->find("webSearchEngine")', 'parsed->find("webEncyclopedia")',
                       'parsed->find("webSearchTemplate")', 'isSearchEngineKey(key)',
                       'isEncyclopediaKey(key)', 'validTemplate(templ)',
                       '\\"webSearchEngine\\": ', '\\"webEncyclopedia\\": ',
                       '\\"webSearchTemplate\\": ']:
            self.assertIn(needle, config)

        # SettingsValues / validateSettings / applySettings carry the engine choice.
        for needle in ["webSearchEngine", "webEncyclopedia", "webSearchTemplate",
                       "validateWebSettings", "StartupSwitch"]:
            self.assertIn(needle, settings_h)
        self.assertIn("bool validateWebSettings", settings)
        self.assertIn("isSearchEngineKey(engine)", settings)

        # Settings page: 网页搜索 card with the three groups + the 自定义 template EDIT.
        for needle in ["L\"网页搜索\"", "CmdPickWebEngine", "CmdPickWebEncyclopedia",
                       "home::webGroupLabel", "home::webEngineSummary", "editWebTemplate_",
                       "kEditWebTemplate = 310", "kWebTemplatePrompt", "showWebTemplate_",
                       "validateWebSettings(pendingWebEngine_", "pendingWebEngine_",
                       "pendingWebEncyclopedia_"]:
            self.assertIn(needle, home)
        for needle in ["CmdPickWebEngine", "CmdPickWebEncyclopedia", "editWebTemplate_",
                       "pendingWebEngine_", "pendingWebEncyclopedia_"]:
            self.assertIn(needle, home_h)
        self.assertIn("web::engines()", home)

        # 三个入口: 查词页按钮、浮窗「…」菜单 / 迷你查词、开户走同一份引擎表 + ShellExecute.
        self.assertIn("app.popup->setWebOpener", main)
        self.assertIn("web::searchUrl(app.config", main)
        self.assertIn("web::encyclopediaUrl(app.config", main)
        self.assertIn("ShellExecuteW(owner, L\"open\", url.c_str()", main)
        self.assertIn("web open kind=", main)
        for needle in ["CmdWebSearch = 33, CmdWiki = 34", "setWebOpener", "webQuery()"]:
            self.assertIn(needle, popup_h)
        for needle in ["{CmdWebSearch, L\"网页搜索\"}", "{CmdWiki, L\"百科\"}",
                       "case CmdWebSearch:", "case CmdWiki:", "std::wstring Popup::webQuery"]:
            self.assertIn(needle, popup)
        # No in-app networking: the two buttons only hand a finished URL to the shell.
        self.assertNotIn("WinHttp", home)
        self.assertNotIn("WinHttp", popup)
        self.assertNotIn("WinHttp", main)

        self.assertIn("src/app/weblink.cpp", cmake)
        self.assertIn("src/app/startup.cpp", cmake)

    def test_startup_settings_stage5_wiring(self):
        # 阶段 5: 启动与常规 (registry autostart, silent start, preload, close to tray).
        startup_h = (ROOT / "src/app/startup.h").read_text(encoding="utf-8")
        startup = (ROOT / "src/app/startup.cpp").read_text(encoding="utf-8")
        config_h = (ROOT / "src/app/config.h").read_text(encoding="utf-8")
        config = (ROOT / "src/app/config.cpp").read_text(encoding="utf-8")
        home_h = (ROOT / "src/app/home_window.h").read_text(encoding="utf-8")
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        home_model = (ROOT / "src/app/home_model.cpp").read_text(encoding="utf-8")
        main = (ROOT / "src/app/main.cpp").read_text(encoding="utf-8")
        settings_h = (ROOT / "src/app/settings.h").read_text(encoding="utf-8")

        # 开机自动启动: registry only — no config key, no bootstrapper, one quoted command line.
        for needle in ["kRunValueName", "autostartKeyPath", "autostartCommand", "isAutostartEnabled",
                       "setAutostart", "refreshAutostart", "READING_ASSISTANT_RUN_KEY"]:
            self.assertIn(needle, startup_h)
        self.assertIn("Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Run", startup)
        self.assertIn("RegSetValueExW", startup)
        self.assertIn("RegDeleteValueW", startup)
        self.assertIn('L"\\"" + exePath + L"\\" --autostart"', startup)
        self.assertNotIn("autostart", config_h.lower())
        self.assertNotIn("autostart", config.lower())

        # 三个 config 开关，默认全 true，旧配置缺键取默认.
        for needle in ["silentStart{true}", "preloadModel{true}", "closeToTray{true}"]:
            self.assertIn(needle, config_h)
        for needle in ['parsed->find("silentStart")', 'parsed->find("preloadModel")',
                       'parsed->find("closeToTray")', '\\"silentStart\\": ',
                       '\\"preloadModel\\": ', '\\"closeToTray\\": ']:
            self.assertIn(needle, config)
        for needle in ["bool silentStart{true}", "bool preloadModel{true}",
                       "bool closeToTray{true}"]:
            self.assertIn(needle, settings_h)

        # main.cpp: --autostart, the silent start, the preload switch, the ✕ path and the
        # autostart refresh of a moved portable folder.
        self.assertIn("--autostart", main)
        self.assertIn("autostartLaunch", main)
        self.assertIn("refreshAutostart()", main)
        self.assertIn("if (app.config.preloadModel)", main)
        self.assertIn("start warmup=off", main)
        self.assertIn("const bool showHub = !app.config.silentStart && !autostartLaunch && !testHook;",
                      main)
        self.assertIn("if (showHub) showHome(app, HomeSection::Overview);", main)
        self.assertIn("hooks.closeWindow", main)
        self.assertIn("DestroyWindow(app.host)", main)
        self.assertIn("hooks.applySwitch", main)
        self.assertIn("hooks.autostartEnabled", main)
        self.assertIn("bool applyStartupSwitch", main)
        self.assertIn("start silent=", main)

        # 设置页「启动与常规」卡片: four switches, applied on click (no 保存设置), plus the two
        # overview quick switches using the very same commands and handler.
        for needle in ["L\"启动与常规\"", "CmdToggleAutostart", "CmdToggleSilentStart",
                       "CmdTogglePreloadModel", "CmdToggleCloseToTray", "applyStartupSwitch",
                       "toggleSwitch(dc,"]:
            self.assertIn(needle, home)
        for needle in ["CmdToggleAutostart", "CmdToggleSilentStart", "CmdTogglePreloadModel",
                       "CmdToggleCloseToTray", "applyStartupSwitch", "closeWindow"]:
            self.assertIn(needle, home_h)
        self.assertIn("case CmdClose: if (hooks_.closeWindow)", home)
        self.assertIn("home::startupLabel", home)
        self.assertIn("home::startupHint", home)
        self.assertIn("L\"开机自启\"", home)
        self.assertIn("L\"静默启动\"", home)
        self.assertIn("autostartOn_ = hooks_.autostartEnabled", home)
        for needle in ["startupLabel", "startupHint"]:
            self.assertIn(needle, home_model)
        # A failed registry / config write never flips the switch: the hub re-reads both.
        self.assertIn("flash(error.empty()", home)
        self.assertIn("refreshData();", home)
        # The settings page states that the switches need no save button.
        self.assertIn("点一下立即生效并写入磁盘", home)

    def test_popup_copy_feedback(self):
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        self.assertIn("已复制解释", popup)
        self.assertIn("复制失败", popup)
        self.assertIn("kNoticeTimer", popup)

    def test_chinese_lookup_wiring(self):
        # 中文查外语: a Chinese selection asks the chinese template for its English equivalent,
        # reads/looks up the 英文 row instead of the Chinese text, and labels 英文 / 释义 / 例句.
        zh = (ROOT / "prompts/chinese.txt").read_text(encoding="utf-8")
        for label in ["英文：", "释义：", "例句：", "待查内容", "母语是中文"]:
            self.assertIn(label, zh)
        english_common = (ROOT / "prompts/common.txt").read_text(encoding="utf-8")
        self.assertNotIn("中文：", english_common)   # the reading prompts keep their hash
        prompts = (ROOT / "src/query/prompt.cpp").read_text(encoding="utf-8")
        for needle in ["containsHan(snapshot.selected)", 'out.templateName = "chinese"',
                       'out.payload = "中文：【" + escapePayload(snapshot.selected) + "】"',
                       "ResultLabels chineseResultLabels()",
                       'templateName == "chinese") return set.chinese',
                       "std::wstring chineseAnswerEnglish(View body, bool complete)",
                       "add(set.chinese)"]:
            self.assertIn(needle, prompts)
        selection_h = (ROOT / "src/core/selection.h").read_text(encoding="utf-8")
        selection = (ROOT / "src/core/selection.cpp").read_text(encoding="utf-8")
        self.assertIn("bool containsHan(View text)", selection_h)
        self.assertIn("bool containsHan(View text)", selection)
        popup = (ROOT / "src/app/popup.cpp").read_text(encoding="utf-8")
        for needle in ["bool Popup::chineseLookup() const", "void Popup::syncChineseTerm",
                       "chineseAnswerEnglish(body_, complete)", "labelsFor(snapshot_)",
                       "containsHan(snapshot_.selected) ? reverseTerm_ : trimBlanks(snapshot_.selected)"]:
            self.assertIn(needle, popup)
        home = (ROOT / "src/app/home_window.cpp").read_text(encoding="utf-8")
        for needle in ["bool HomeWindow::searchChineseLookup() const",
                       "void HomeWindow::syncReverseSearch()", "chineseAnswerEnglish(searchBody_",
                       "home::answerRows(searchBody_, searchSnapshot_.mode, chineseAnswer)",
                       "home::reverseDictionaryNote(searchReverseTerm_)"]:
            self.assertIn(needle, home)
        home_model = (ROOT / "src/app/home_model.cpp").read_text(encoding="utf-8")
        self.assertIn("std::vector<AnswerRow> answerRows(const std::wstring& body, Mode mode, bool chinese)",
                      home_model)
        self.assertIn("std::wstring reverseDictionaryNote(const std::wstring& englishTerm)", home_model)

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
