"""Windows smoke test. Uses only its own test-hook windows and disposable data.

Run from the repo with python scripts/lookup_smoke.py [--exe ...] [--shots build/review].
Screenshots are optional and require Pillow. No global input by default.
--focus-fixture explicitly permits one click inside the generated test canvas when needed.
"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
user = c.windll.user32
user.SetProcessDpiAwarenessContext(c.c_void_p(-4))
WM_APP = 0x8000


def wait_for(test, message, seconds=8):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        value = test()
        if value:
            return value
        time.sleep(0.04)
    raise RuntimeError(message)


def find_window(pid, name):
    handle = 0
    while handle := user.FindWindowExW(0, handle, name, None):
        owner = w.DWORD()
        user.GetWindowThreadProcessId(handle, c.byref(owner))
        if owner.value == pid:
            return handle
    return 0


def rect(handle):
    box = w.RECT()
    if not user.GetWindowRect(handle, c.byref(box)):
        raise c.WinError()
    return box.left, box.top, box.right, box.bottom


def get_text(handle):
    text = c.create_unicode_buffer(1025)
    user.SendMessageW(handle, 13, len(text), text)
    return text.value


def check_popup(popup, shots, log):
    edit = user.GetDlgItem(popup, 101)
    context = user.GetDlgItem(popup, 102)
    assert edit and context
    scale = user.GetDpiForWindow(popup) / 96

    def shot(name):
        if not shots:
            return
        from PIL import ImageGrab
        time.sleep(0.25)
        bounds = rect(popup)
        for x in (bounds[0] + 5, bounds[2] - 6):
            for y in (bounds[1] + 5, bounds[3] - 6):
                at = user.WindowFromPoint(w.POINT(x, y))
                assert user.GetAncestor(at, 2) == popup, "popup obscured"
        shots.mkdir(parents=True, exist_ok=True)
        ImageGrab.grab(bounds, all_screens=True).save(shots / (name + ".png"))

    def click(x, y):
        location = round(scale*x) | round(scale*y) << 16
        user.SendMessageW(popup, 0x201, 1, location)
        user.SendMessageW(popup, 0x202, 0, location)

    def inject(scenario):
        user.SendMessageW(popup, WM_APP + 31, scenario, 0)
        assert user.IsWindowVisible(popup)

    def drag(y):
        before = rect(popup)
        start = round(scale*100) | round(scale*y) << 16
        user.SendMessageW(popup, 0x201, 1, start)
        # Capture can also deliver a hover from the physical pointer.
        user.SendMessageW(popup, 0x200, 0, start + 40)
        assert rect(popup) == before
        for step in (1, 2):
            user.SendMessageW(popup, 0x200, 1, start + 12 + (6 << 16))
            expected = tuple(v + step*d for v, d in zip(before, (12, 6, 12, 6)))
            assert rect(popup) == expected, (before, rect(popup), expected)
        user.SendMessageW(popup, 0x202, 0, start)
        user.SendMessageW(popup, 0x200, 0, start + 20)
        time.sleep(0.15)
        assert user.IsWindowVisible(popup) and rect(popup) == expected

    inject(13)
    drag(8)
    assert user.IsWindowVisible(edit) and not user.IsWindowVisible(context)
    assert get_text(edit) == ""
    previous = rect(edit)
    shot("mini-recent")
    inject(10)
    assert get_text(edit) == "trying" and user.IsWindowVisible(context)
    assert previous == rect(edit)
    shot("mini-context")
    inject(16)
    drag(28)
    assert get_text(edit) == "trying"
    inject(1)
    drag(8)
    assert not user.IsWindowVisible(edit) and not user.IsWindowVisible(context)
    original = rect(popup)
    shot("result")
    click(32, 30)
    assert user.IsWindowVisible(edit) and get_text(edit) == "trying"
    assert user.SendMessageW(edit, 0xB0, 0, 0) == 6 << 16  # EM_GETSEL
    shot("editing")
    user.SendMessageW(edit, 12, 0, "   ")
    user.SendMessageW(edit, 0x100, 13, 0)
    assert user.IsWindowVisible(edit), "blank input dismissed the editor"
    user.SendMessageW(edit, 0x100, 27, 0)
    assert not user.IsWindowVisible(edit) and rect(popup) == original
    click(32, 30)
    assert get_text(edit) == "trying", "Esc did not restore the original"
    user.SendMessageW(edit, 12, 0, "Persistent")
    user.SendMessageW(edit, 0x100, 13, 0)
    wait_for(lambda: not user.IsWindowVisible(edit), "inline input did not submit")

    # Begin is posted by the worker. A hidden EDIT by itself is not a completed query.
    def requests():
        return log.read_text(encoding="utf-8").count("query needs_load mode=manual")

    wait_for(requests, "manual query did not reach the worker")
    assert requests() == 1, "blank validation or a duplicate Enter ran another request"

    def updated():
        click(32, 30)
        text = get_text(edit)
        if text == "Persistent":
            return True
        user.SendMessageW(edit, 0x100, 27, 0)
        return False

    wait_for(updated, "new term did not reach the result")
    assert rect(popup) == original and not user.IsWindowVisible(context)
    user.SendMessageW(edit, 0x100, 27, 0)
    print("OK: mini layout, title selection, blank validation, Esc, submit and position")

    inject(15)
    assert get_text(edit) == "ducl" and user.IsWindowVisible(context)
    assert user.SendMessageW(edit, 0xB0, 0, 0) == 4 << 16
    user.SendMessageW(edit, 12, 0, "duck")
    corrected = "She saw him duck as a duck flew past."
    assert get_text(context) == corrected
    shot("ocr-draft")
    click(44, 117)
    assert not user.IsWindowVisible(context)
    user.SendMessageW(edit, 12, 0, "鸭子")
    assert get_text(context) == ""
    click(44, 117)
    user.SendMessageW(edit, 12, 0, "duck")
    assert get_text(context) == corrected
    assert requests() == 1, "a tentative OCR word was queried before confirmation"
    user.SendMessageW(edit, 0x100, 13, 0)
    wait_for(lambda: requests() == 2, "corrected duplicate was rejected")
    assert not user.IsWindowVisible(context)
    inject(15)
    user.SendMessageW(context, 0xB1, 0, -1)  # EM_SETSEL
    assert user.SendMessageW(context, 0xB0, 0, 0) == len(get_text(context)) << 16
    user.SendMessageW(context, 0xC2, 1, "I saw a duck.")  # EM_REPLACESEL like typing
    user.SendMessageW(edit, 12, 0, "duck")
    assert get_text(context) == "I saw a duck.", "a manual context edit was overwritten"
    assert requests() == 2
    print("OK: OCR correction, duplicate position, language switch and manual context")


def check_region(proc, popup, shots, log, focus_fixture=False):
    """Select only a generated phrase in our own window."""
    import tkinter as tk

    surface = tk.Tk()
    surface.geometry("660x225+455+90")
    surface.title("阅读助手 · 英文框选测试")
    surface.attributes("-topmost", True)
    canvas = tk.Canvas(surface, width=660, height=225, bg="white", highlightthickness=0)
    canvas.pack()
    phrase = canvas.create_text(330, 102, text="for granted", font=("Arial", -32))
    edit = user.GetDlgItem(popup, 101)
    def pump(seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            surface.update()
            time.sleep(0.005)

    def wait_ui(test, error):
        # The UIA provider runs on the fixture's GUI thread. Keep pumping while
        # Windows is asking it about focus and protected fields.
        deadline = time.monotonic() + 12
        while time.monotonic() < deadline:
            surface.update()
            value = test()
            if value:
                return value
            time.sleep(.001)
        raise RuntimeError(error)

    def begin():
        scale = user.GetDpiForWindow(popup) / 96
        location = round(300 * scale) | round(117 * scale) << 16
        user.PostMessageW(popup, 0x201, 1, location)
        user.PostMessageW(popup, 0x202, 0, location)
        pick = wait_ui(lambda: find_window(proc.pid, "ReadingAssistantRegionPicker"),
                       "no picker; the test window must be able to take focus")
        wait_ui(lambda: not user.IsWindowVisible(popup), "input was not hidden")
        return pick

    def end():
        wait_ui(lambda: user.IsWindowVisible(edit), "mini window not restored")
        pump(.1)

    def select(box, *, expected_other=0, cancel_slow=False, screenshot=False):
        # Bounds are local to the generated canvas. Abort if a different app covers it.
        a, b, x, y = box
        assert 0 <= a < x <= canvas.winfo_width() and 0 <= b < y <= canvas.winfo_height()
        left, top = canvas.winfo_rootx(), canvas.winfo_rooty()
        own = user.GetAncestor(canvas.winfo_id(), 2)
        user.SetWindowPos(own, c.c_void_p(-2 if expected_other else -1), 0, 0, 0, 0, 0x13)
        if expected_other:
            user.SetWindowPos(expected_other, c.c_void_p(-1), 0, 0, 0, 0, 0x13)
        pump(.1)
        seen = set()
        for dx in (a, (a+x)//2, x-1):
            for dy in (b, (b+y)//2, y-1):
                hit = user.GetAncestor(user.WindowFromPoint(w.POINT(left + dx, top + dy)), 2)
                assert hit == own or (expected_other and hit == expected_other), "synthetic fixture obscured"
                seen.add(hit)
        if expected_other:
            assert seen == {own, expected_other}, "second fixture did not cover one corner"
        if user.GetForegroundWindow() in seen:
            user.AllowSetForegroundWindow(proc.pid)
        pick = begin()
        ox, oy, right, bottom = rect(pick)
        assert ox <= left+a < left+x <= right and oy <= top+b < top+y <= bottom
        def position(i, j):
            return (left+i-ox) | (top+j-oy) << 16
        user.PostMessageW(pick, 0x201, 1, position(x, y))
        pump(.05)
        user.PostMessageW(pick, 0x200, 1, position(a, b))
        pump(.14)
        if shots and screenshot:
            from PIL import ImageGrab
            # The test canvas was verified before the shade went up. Save only its
            # phrase and border, never a screenshot of the desktop behind it.
            assert user.GetForegroundWindow() == pick
            image = ImageGrab.grab((left+a-25, top+b-25, left+x+25, top+y+25),
                                   all_screens=True)
            image.save(shots / "region-drag.png")
            for i, j in [(25, 25), (image.width-26, image.height-26)]:
                red, green, blue = image.getpixel((i, j))[:3]
                assert green > red + 40 and blue > red + 25, "drag border moved"
        user.PostMessageW(pick, 0x202, 0, position(a, b))
        if cancel_slow:
            # Slow down only our own window's accessibility provider. Leave the
            # assistant free to paint its delayed progress control and cancel.
            pump(.036)
            def progress():
                window = find_window(proc.pid, "ReadingAssistantRegionPicker")
                if not window or window == pick or not user.IsWindowVisible(window):
                    return 0
                left_, top_, right_, bottom_ = rect(window)
                return window if right_ - left_ < 600 and bottom_ - top_ < 150 else 0
            button = wait_for(progress, "no delayed cancel control", seconds=2)
            user.PostMessageW(button, 0x201, 1, 0x00100010)
        end()

    try:
        surface.update()
        surface.lift()
        surface.focus_force()
        pump(.18)
        own = user.GetAncestor(canvas.winfo_id(), 2)
        if focus_fixture and user.GetForegroundWindow() != own:
            # Only for a user-requested interactive run. Never click another app.
            old = w.POINT()
            assert user.GetCursorPos(c.byref(old))
            target = w.POINT(canvas.winfo_rootx()+36, canvas.winfo_rooty()+25)
            assert user.GetAncestor(user.WindowFromPoint(target), 2) == own
            assert not any(user.GetAsyncKeyState(key) & 0x8000 for key in (1, 2, 16, 17, 18, 91, 92))
            assert user.SetCursorPos(target.x, target.y)
            actual = w.POINT()
            try:
                assert user.GetCursorPos(c.byref(actual))
                assert (actual.x, actual.y) == (target.x, target.y)
                assert user.GetAncestor(user.WindowFromPoint(actual), 2) == own
                user.mouse_event(6, 0, 0, 0, 0)
                pump(.12)
            finally:
                if user.GetCursorPos(c.byref(actual)) and (actual.x, actual.y) == (target.x, target.y):
                    user.SetCursorPos(old.x, old.y)
        if user.GetForegroundWindow() == own:
            user.AllowSetForegroundWindow(proc.pid)
        elif user.GetForegroundWindow() != popup:
            raise RuntimeError("start from a foreground terminal or use --region --focus-fixture")
        user.SendMessageW(popup, WM_APP + 31, 13, 0)
        user.SendMessageW(edit, 12, 0, "draft")
        pump(.15)
        initial = log.read_text(encoding="utf-8").count("query needs_load")
        for message, code in [(0x100,27), (0x204,0)]:
            picker = begin()
            user.PostMessageW(picker, message, code, 0)
            end()
            assert get_text(edit) == "draft", "cancel discarded draft"
        select((24, 32, 27, 36))
        assert get_text(edit) == "draft"
        select((50, 150, 280, 198))
        assert get_text(edit) == "draft", "empty area discarded draft"
        # A password field deliberately contains no actual data.
        password = user.CreateWindowExW(0, "EDIT", "", 0x50000020,
                                        385, 146, 205, 52, canvas.winfo_id(), 0, 0, None)
        assert password
        try:
            select((393, 150, 572, 193))
            assert get_text(edit) == "draft"
            assert "ocr region issue=3" in log.read_text(encoding="utf-8")
        finally:
            user.DestroyWindow(password)
        # The payload must never be collected across two applications/windows.
        surface.attributes("-topmost", False)
        cross = tk.Toplevel(surface)
        cross.overrideredirect(True)
        # Keep this independent so reactivating the primary test surface
        # cannot dismiss the small covering window.
        cross.geometry(f"76x75+{canvas.winfo_rootx()+8}+{canvas.winfo_rooty()+53}")
        cross.attributes("-topmost", True)
        pump(.08)
        try:
            select((28, 70, 260, 116), expected_other=user.GetAncestor(cross.winfo_id(), 2))
            assert get_text(edit) == "draft"
            cross_log = log.read_text(encoding="utf-8")
            assert "ocr region issue=5" in cross_log, cross_log[-560:]
        finally:
            cross.destroy()
            surface.attributes("-topmost", True)
            pump(.1)
        a, b, x, y = canvas.bbox(phrase)
        box = (a-12, b-8, x+12, y+8)
        select(box, cancel_slow=True)
        assert get_text(edit) == "draft" and "ocr region issue=0" not in log.read_text(encoding="utf-8")
        select(box, screenshot=True)
        surface.attributes("-topmost", False)
        pump(.12)
        trace = log.read_text(encoding="utf-8")
        for row in trace.splitlines():
            if "ocr region issue=" in row:
                print(row)
        assert "ocr region issue=0" in trace, trace[-480:]
        assert "ocr region issue=1" in trace, "blank area was not scanned"
        assert trace.count("ocr region issue=5") == 1, "unexpected additional focus change"
        assert get_text(edit).lower() == "for granted", "did not capture entire phrase"
        assert user.SendMessageW(edit, 0xB0, 0, 0) == 11 << 16
        assert trace.count("query needs_load") == initial
        if shots:
            from PIL import ImageGrab
            bounds = rect(popup)
            for i in (bounds[0]+8, bounds[2]-8):
                for j in (bounds[1]+8, bounds[3]-8):
                    assert user.GetAncestor(user.WindowFromPoint(w.POINT(i,j)), 2) == popup
            ImageGrab.grab(bounds, all_screens=True).save(shots / "region.png")
        user.PostMessageW(edit, 0x100, 13, 0)
        wait_ui(lambda: log.read_text(encoding="utf-8").count("query needs_load") > initial,
                "region query did not submit")
        assert "mini lookup mode=phrase" in log.read_text(encoding="utf-8")
        print("OK: cancel, small/blank/protected area, slow cancel, phrase and explicit submit")
    finally:
        surface.destroy()


def check_side_buttons(pid, data, log):
    """Use the test host's hook callback, never send global mouse clicks."""
    host = find_window(pid, "ReadingAssistantHost")
    user.SendMessageW(host, user.RegisterWindowMessageW("ReadingAssistant.Home"), 3, 0)
    home = find_window(pid, "ReadingAssistantHome")
    msg = user.RegisterWindowMessageW("ReadingAssistant.TestSideButton")

    def focus(window):
        wait_for(lambda: window and user.IsWindowVisible(window), "settings field not visible")
        user.SetForegroundWindow(home)
        user.SendMessageW(window, 0x201, 1, 0x50005)  # local left down/up
        user.SendMessageW(window, 0x202, 0, 0x50005)
        wait_for(lambda: user.GetForegroundWindow() == home, "settings not active")

    def click(side):
        assert user.GetForegroundWindow() == home
        for release in (0, 1):
            consumed = user.SendMessageW(host, msg, side, release)
            assert consumed == 1, (side, release)

    def record(control, side):
        edit = user.GetDlgItem(home, control)
        focus(edit)
        click(side)
        wait_for(lambda: get_text(edit) == f"xbutton{side}", "side button not recorded")

    record(303, 1)
    record(306, 2)
    focus(home)
    user.SendMessageW(host, user.RegisterWindowMessageW("ReadingAssistant.HomeCmd"), 26, 0)
    saved = json.loads((data / "config.json").read_text(encoding="utf-8-sig"))
    assert saved["hotkey"] == "xbutton1" and saved["hoverHotkey"] == "xbutton2"
    record(303, 2)  # Recording takes precedence over the saved hover action.
    record(308, 1)
    assert "hotkey fired" not in log.read_text(encoding="utf-8")
    x, y, _, _ = rect(home)
    old = w.POINT()
    user.GetCursorPos(c.byref(old))
    try:
        for side in (1, 2):
            focus(home)
            user.SetCursorPos(x + 100, y + 100)
            assert user.WindowFromPoint(w.POINT(x + 100, y + 100)) == home
            click(side)
            wait_for(lambda: log.read_text(encoding="utf-8").count("hotkey fired") == side,
                     "unexpected lookup count")
            time.sleep(0.4)
        events = log.read_text(encoding="utf-8")
        assert events.count("hotkey fired") == 2 and events.count("hover hotkey fired") == 1
    finally:
        user.SetCursorPos(old.x, old.y)
    print("OK: side button recording, save, priority, down/up and lookup dispatch")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, default=ROOT / "build/Release/ReadingAssistant.exe")
    parser.add_argument("--shots", type=Path)
    parser.add_argument("--side-buttons", action="store_true",
                        help="exercise settings and move the pointer temporarily over the test window")
    parser.add_argument("--region", action="store_true", help="test local OCR using a Tk fixture")
    parser.add_argument("--focus-fixture", action="store_true",
                        help="allow a single focus click inside the temporary --region window")
    args = parser.parse_args()
    if args.focus_fixture and not args.region:
        parser.error("--focus-fixture requires --region")
    if args.focus_fixture and not __debug__:
        parser.error("focus checks require a non-optimized Python interpreter")
    with tempfile.TemporaryDirectory(prefix="reading-lookup-") as folder:
        data = Path(folder) / "ReadingAssistant"
        data.mkdir()
        config = dict(lifecycle="manual", preloadModel=False, silentStart=True,
                      hotkey="ctrl+alt+shift+f9", miniHotkey="", readAloud="click",
                      miniWidth=360, miniHeight=574, popupWidth=340, popupHeight=542)
        (data / "config.json").write_text(json.dumps(config), encoding="utf-8")
        env = dict(os.environ, APPDATA=folder, LOCALAPPDATA=folder, READING_ASSISTANT_TEST_HOOK="1",
                   READING_ASSISTANT_EUDIC_DB=str(data / "absent.db"),
                   READING_ASSISTANT_DICTIONARY=str(data / "absent.json"))
        proc = subprocess.Popen([str(args.exe.resolve())], cwd=folder, env=env)
        try:
            log = data / "app.log"
            # FindWindowEx can see the top level while create() is still building EDITs.
            wait_for(lambda: log.exists() and "test hook enabled" in log.read_text(encoding="utf-8"),
                     "test instance did not finish creating its controls")
            popup = wait_for(lambda: find_window(proc.pid, "ReadingAssistantPopup"),
                             "popup missing, check for an existing test instance")
            if args.side_buttons:
                check_side_buttons(proc.pid, data, log)
            check_popup(popup, args.shots, log)
            if args.region:
                check_region(proc, popup, args.shots, log, args.focus_fixture)
        finally:
            host = find_window(proc.pid, "ReadingAssistantHost")
            if host:
                user.PostMessageW(host, 16, 0, 0)
            try:
                proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                proc.terminate()
                proc.wait(timeout=6)
                raise


if __name__ == "__main__":
    main()
