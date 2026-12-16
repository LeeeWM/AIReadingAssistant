"""Checks for the application icon: the committed .ico, the resource script that
compiles it into the exe, and the runtime loading in main.cpp.

Pure standard library on purpose: the generator needs Pillow, the tests do not.
"""

from pathlib import Path
import re
import struct
import unittest


ROOT = Path(__file__).resolve().parents[1]
ICO = ROOT / "src/app/app.ico"
RC = ROOT / "src/app/app.rc"
HEADER = ROOT / "src/app/app_icon.h"
MAIN = ROOT / "src/app/main.cpp"
CMAKE = ROOT / "CMakeLists.txt"
PREVIEW = ROOT / "docs/design-brief/images/round2/icon-preview.png"
GENERATOR = ROOT / "scripts/make_icon.py"
EXPECTED_SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def ico_entries(path):
    """Parse an .ico directory: [(width, height, bytes, payload_first_8), ...]."""
    data = path.read_bytes()
    reserved, kind, count = struct.unpack_from("<HHH", data, 0)
    if (reserved, kind) != (0, 1):
        raise AssertionError("not an icon directory")
    entries = []
    for i in range(count):
        width, height, colours, pad, planes, bits, length, offset = struct.unpack_from(
            "<BBBBHHII", data, 6 + 16 * i)
        payload = data[offset:offset + length]
        entries.append((width or 256, height or 256, length, payload[:16]))
    return entries


class IconTests(unittest.TestCase):
    def test_ico_has_every_size_windows_asks_for(self):
        entries = ico_entries(ICO)
        self.assertEqual([e[0] for e in entries], EXPECTED_SIZES)
        self.assertEqual([e[1] for e in entries], EXPECTED_SIZES)
        total = ICO.stat().st_size
        for width, _, length, head in entries:
            self.assertGreater(length, 0, width)
            if width >= 256:
                # 256px frames are PNG-compressed, like Windows' own icon tooling.
                self.assertEqual(head[:8], b"\x89PNG\r\n\x1a\n")
            else:
                # Smaller frames are 32bpp DIBs (used by the shell, taskbar, tray).
                self.assertEqual(struct.unpack_from("<I", head, 0)[0], 40)  # BITMAPINFOHEADER
                self.assertEqual(struct.unpack_from("<H", head, 14)[0], 32)  # biBitCount
        self.assertLess(sum(e[2] for e in entries), total)

    def test_resource_script_is_ascii_and_references_the_ico(self):
        raw = RC.read_bytes()
        raw.decode("ascii")  # rc.exe reads .rc in the system code page
        text = raw.decode("ascii")
        self.assertIn('#include "app_icon.h"', text)
        self.assertRegex(text, r"IDI_APP_ICON\s+ICON\s+\"app\.ico\"")
        self.assertTrue((RC.parent / "app.ico").exists())

    def test_resource_id_is_shared_by_rc_and_cpp(self):
        header = HEADER.read_text(encoding="ascii")
        ident = re.search(r"#define\s+IDI_APP_ICON\s+(\d+)", header)
        self.assertIsNotNone(ident)
        self.assertGreater(int(ident.group(1)), 0)
        self.assertNotIn("\ufeff", header)  # rc.exe chokes on a BOM in an include
        self.assertIn("MAKEINTRESOURCEW(IDI_APP_ICON)", MAIN.read_text(encoding="utf-8"))

    def test_cmake_compiles_the_resource_script(self):
        cmake = CMAKE.read_text(encoding="utf-8")
        self.assertIn("enable_language(RC)", cmake)
        self.assertRegex(cmake, r"add_executable\(ReadingAssistant WIN32[\s\S]*src/app/app\.rc\)")
        # /utf-8 and friends must stay off the rc.exe command line.
        self.assertIn("$<$<COMPILE_LANGUAGE:CXX>:/utf-8", cmake)

    def test_tray_and_window_icons_come_from_the_embedded_resource(self):
        main = MAIN.read_text(encoding="utf-8")
        # Loaded through the resource at the size the shell asks for, per DPI.
        self.assertIn("LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP_ICON)", main)
        self.assertIn("appIconSizeForDpi(int(app.iconDpi), true)", main)
        self.assertIn("appIconSizeForDpi(int(app.iconDpi), false)", main)
        # WM_DPICHANGED / display changes reload the icon at the new native size.
        self.assertIn("reloadIconsForDpi(app, dpi)", main)
        self.assertIn("case WM_DPICHANGED:", main)
        self.assertIn("case WM_DISPLAYCHANGE:", main)
        self.assertIn("appIconSizeForDpi(int(dpi), true)", main)
        # The tray gets the small icon, the window/taskbar the large one.
        self.assertIn("app.nid.hIcon = app.trayIcon", main)
        self.assertIn("hooks.icon = app.icon", main)
        self.assertIn("wc.hIcon = app.icon", main)
        self.assertIn("wc.hIconSm = app.trayIcon", main)
        # The stock icon stays as the fallback, and only loaded icons are freed.
        self.assertIn("LoadIconW(nullptr, IDI_APPLICATION)", main)
        self.assertRegex(main, r"if \(app\.trayIconOwned && app\.trayIcon\) DestroyIcon")
        # The old GDI-drawn green square with a Segoe UI "A" is gone.
        self.assertNotIn('DrawTextW(dc, L"A"', main)
        self.assertNotIn("CreateFontW", main)
        self.assertNotIn("RGB(0x0B, 0x6B, 0x54)", main)

    def test_generator_and_preview_are_committed(self):
        self.assertTrue(GENERATOR.exists())
        source = GENERATOR.read_text(encoding="utf-8")
        self.assertIn("ICO_SIZES", source)
        self.assertIn("write_ico", source)
        self.assertTrue(PREVIEW.exists())
        head = PREVIEW.read_bytes()[:8]
        self.assertEqual(head, b"\x89PNG\r\n\x1a\n")
        width, height = struct.unpack(">II", PREVIEW.read_bytes()[16:24])
        self.assertGreater(width, 400)
        self.assertGreater(height, 300)

    def test_docs_point_at_the_icon_assets_and_generator(self):
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        progress = (ROOT / "docs/progress.md").read_text(encoding="utf-8")
        self.assertIn("scripts/make_icon.py", readme)
        self.assertIn("src/app/app.ico", readme)
        self.assertIn("scripts/make_icon.py", progress)
        self.assertIn("icon-preview.png", progress)


if __name__ == "__main__":
    unittest.main()
