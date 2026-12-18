"""Windows smoke test. Uses only its own test-hook windows and disposable data.

Run from the repo with python scripts/lookup_smoke.py [--exe ...] [--shots build/review].
Screenshots are optional and require Pillow. No global keyboard or mouse injection.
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

    inject(13)
    assert user.IsWindowVisible(edit) and not user.IsWindowVisible(context)
    assert get_text(edit) == ""
    previous = rect(edit)
    shot("mini-recent")
    inject(10)
    assert get_text(edit) == "trying" and user.IsWindowVisible(context)
    assert previous == rect(edit)
    shot("mini-context")
    inject(1)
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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, default=ROOT / "build/Release/ReadingAssistant.exe")
    parser.add_argument("--shots", type=Path)
    args = parser.parse_args()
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
            check_popup(popup, args.shots, log)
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
