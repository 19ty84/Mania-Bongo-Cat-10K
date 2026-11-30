#!/usr/bin/env python3
"""End-to-end tests for Mania-Bongo-Cat-10K.

The test launches the real exe, injects global key events and compares actual
window captures with images composed from assets/ (and with preview_1/2.png).
"""

import ctypes
import os
import shutil
import subprocess
import sys
import time
import traceback
from ctypes import wintypes
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist" / "Mania-Bongo-Cat-10K"
ASSETS = DIST / "assets"
SOURCE_ASSETS = ROOT / "assets"  # has the preview_1/2 references
TITLE = "Mania Bongo Cat 10K"
RUN_DIR = ROOT / "_test_run"

WM_COMMAND = 0x0111
WM_CLOSE = 0x0010
IDM_TOPMOST, IDM_RELOAD = 101, 102
WS_THICKFRAME = 0x00040000
WS_CAPTION = 0x00C00000
WS_EX_TOPMOST = 0x00000008
GWL_STYLE, GWL_EXSTYLE = -16, -20
MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = 0x0002, 0x0004
KEYEVENTF_KEYUP = 0x0002

ctypes.windll.shcore.SetProcessDpiAwareness(2)

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

user32.FindWindowW.restype = wintypes.HWND
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetDC.restype = wintypes.HDC
user32.GetDC.argtypes = [wintypes.HWND]
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
user32.GetWindowLongW.restype = wintypes.LONG
user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, wintypes.UINT]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.GetForegroundWindow.restype = wintypes.HWND
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.keybd_event.argtypes = [wintypes.BYTE, wintypes.BYTE, wintypes.DWORD, ctypes.c_size_t]
user32.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
user32.mouse_event.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_size_t]
user32.GetDpiForWindow.restype = wintypes.UINT
user32.GetDpiForWindow.argtypes = [wintypes.HWND]
user32.IsWindow.restype = wintypes.BOOL
user32.IsWindow.argtypes = [wintypes.HWND]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsHungAppWindow.restype = wintypes.BOOL
user32.IsHungAppWindow.argtypes = [wintypes.HWND]
user32.SendMessageTimeoutW.restype = wintypes.LPARAM
user32.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                       wintypes.LPARAM, wintypes.UINT, wintypes.UINT,
                                       ctypes.POINTER(ctypes.c_size_t)]

gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.BitBlt.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wintypes.HDC, ctypes.c_int, ctypes.c_int, wintypes.DWORD]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
                ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD),
                ("biCompression", wintypes.DWORD), ("biSizeImage", wintypes.DWORD),
                ("biXPelsPerMeter", wintypes.LONG), ("biYPelsPerMeter", wintypes.LONG),
                ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


gdi32.CreateDIBSection.restype = wintypes.HBITMAP
gdi32.CreateDIBSection.argtypes = [wintypes.HDC, ctypes.POINTER(BITMAPINFO), wintypes.UINT,
                                   ctypes.POINTER(ctypes.c_void_p), wintypes.HANDLE, wintypes.DWORD]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wintypes.HDC]
gdi32.CreateSolidBrush.restype = wintypes.HBRUSH
gdi32.CreateSolidBrush.argtypes = [wintypes.DWORD]


WNDPROC = ctypes.WINFUNCTYPE(wintypes.LPARAM, wintypes.HWND, wintypes.UINT,
                             wintypes.WPARAM, wintypes.LPARAM)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.UINT), ("style", wintypes.UINT), ("lpfnWndProc", WNDPROC),
                ("cbClsExtra", ctypes.c_int), ("cbWndExtra", ctypes.c_int),
                ("hInstance", wintypes.HINSTANCE), ("hIcon", wintypes.HICON),
                ("hCursor", wintypes.HANDLE), ("hbrBackground", wintypes.HBRUSH),
                ("lpszMenuName", wintypes.LPCWSTR), ("lpszClassName", wintypes.LPCWSTR),
                ("hIconSm", wintypes.HICON)]


kernel32.GetModuleHandleW.restype = wintypes.HMODULE
kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
user32.RegisterClassExW.restype = wintypes.ATOM
user32.RegisterClassExW.argtypes = [ctypes.POINTER(WNDCLASSEXW)]
user32.CreateWindowExW.restype = wintypes.HWND
user32.CreateWindowExW.argtypes = [wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR,
                                   wintypes.DWORD, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_int, wintypes.HWND, wintypes.HMENU,
                                   wintypes.HINSTANCE, wintypes.LPVOID]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
user32.UpdateWindow.argtypes = [wintypes.HWND]
user32.DestroyWindow.argtypes = [wintypes.HWND]
user32.DefWindowProcW.restype = wintypes.LPARAM
user32.DefWindowProcW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.LoadCursorW.restype = wintypes.HANDLE
user32.LoadCursorW.argtypes = [wintypes.HINSTANCE, ctypes.c_void_p]

_focus_sink_proc = None


def create_focus_sink():
    """A plain window in this process, used to take the foreground while testing."""
    global _focus_sink_proc

    @WNDPROC
    def procedure(hwnd, message, wparam, lparam):
        return user32.DefWindowProcW(hwnd, message, wparam, lparam)

    _focus_sink_proc = procedure
    instance = kernel32.GetModuleHandleW(None)
    window_class = WNDCLASSEXW()
    window_class.cbSize = ctypes.sizeof(WNDCLASSEXW)
    window_class.lpfnWndProc = procedure
    window_class.hInstance = instance
    window_class.hCursor = user32.LoadCursorW(None, 32512)  # IDC_ARROW
    window_class.hbrBackground = gdi32.CreateSolidBrush(0x00F0F0F0)
    window_class.lpszClassName = "BongoCatTestFocusSink"
    if not user32.RegisterClassExW(ctypes.byref(window_class)):
        raise AssertionError(f"RegisterClassExW failed: {ctypes.get_last_error()}")
    hwnd = user32.CreateWindowExW(0, "BongoCatTestFocusSink", "Bongo test focus sink",
                                  0x00CF0000, 20, 20, 360, 240,
                                  None, None, instance, None)
    if not hwnd:
        raise AssertionError(f"CreateWindowExW failed: {ctypes.get_last_error()}")
    user32.ShowWindow(hwnd, 5)  # SW_SHOW
    user32.UpdateWindow(hwnd)
    return hwnd


# ---------------------------------------------------------------- helpers

def client_size(hwnd):
    rect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    return rect.right, rect.bottom


def window_rect(hwnd):
    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return rect.left, rect.top, rect.right, rect.bottom


def set_client_size(hwnd, width, height):
    left, top, right, bottom = window_rect(hwnd)
    cw, ch = client_size(hwnd)
    border_x = (right - left) - cw
    border_y = (bottom - top) - ch
    user32.SetWindowPos(hwnd, None, left, top, width + border_x, height + border_y,
                        0x0004 | 0x0010)  # SWP_NOZORDER | SWP_NOACTIVATE


def grab(hwnd):
    width, height = client_size(hwnd)
    hdc = user32.GetDC(hwnd)
    mem = gdi32.CreateCompatibleDC(hdc)
    bmi = BITMAPINFO()
    bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.bmiHeader.biWidth = width
    bmi.bmiHeader.biHeight = -height
    bmi.bmiHeader.biPlanes = 1
    bmi.bmiHeader.biBitCount = 32
    bits = ctypes.c_void_p()
    bmp = gdi32.CreateDIBSection(mem, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
    old = gdi32.SelectObject(mem, bmp)
    gdi32.BitBlt(mem, 0, 0, width, height, hdc, 0, 0, 0x00CC0020)
    buffer = ctypes.string_at(bits, width * height * 4)
    gdi32.SelectObject(mem, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, hdc)
    return Image.frombuffer("RGBA", (width, height), buffer, "raw", "BGRA", 0, 1)


_IMAGE_CACHE = {}


def load_rgba(name):
    if name not in _IMAGE_CACHE:
        _IMAGE_CACHE[name] = np.array(Image.open(ASSETS / f"{name}.png").convert("RGBA")).astype(np.int32)
    return _IMAGE_CACHE[name]


def build_expected(names):
    base = load_rgba("base").copy()
    for name in names:
        layer = load_rgba(name)
        alpha = layer[..., 3:4] / 255.0
        base[..., :3] = np.round(layer[..., :3] * alpha + base[..., :3] * (1.0 - alpha)).astype(np.int32)
        base[..., 3] = 255
    return base[..., :3]


def compare_image(capture, names, label, reference=None):
    got = np.array(capture.convert("RGB")).astype(np.int32)
    expected = build_expected(names)
    if expected.shape != got.shape:
        raise AssertionError(f"{label}: size {got.shape} != {expected.shape}")
    diff = np.abs(got - expected)
    worst = int(diff.max())
    bad = int((diff.max(axis=2) > 2).sum())
    if bad:
        raise AssertionError(f"{label}: {bad} pixels differ by more than 2 (max {worst})")
    if reference is not None:
        ref = np.array(Image.open(SOURCE_ASSETS / reference).convert("RGB")).astype(np.int32)
        ref_bad = int((np.abs(got - ref).max(axis=2) > 2).sum())
        if ref_bad:
            raise AssertionError(f"{label}: {ref_bad} pixels differ from {reference}")
    print(f"  ok  {label} (max channel diff {worst}, reference {reference or '-'})")


def wait_for_image(hwnd, names, label, timeout=2.5):
    """Wait until the window shows the expected image (repaints can lag a little)."""
    expected = build_expected(names)
    deadline = time.time() + timeout
    worst = 0
    while True:
        got = np.array(grab(hwnd).convert("RGB")).astype(np.int32)
        if got.shape == expected.shape:
            diff = np.abs(got - expected)
            worst = int(diff.max())
            if int((diff.max(axis=2) > 2).sum()) == 0:
                waited = timeout - (deadline - time.time())
                print(f"  ok  {label} (after {waited * 1000:.0f} ms, max channel diff {worst})")
                return
        if time.time() > deadline:
            break
        time.sleep(0.03)
    result = ctypes.c_size_t(0)
    sent = user32.SendMessageTimeoutW(hwnd, 0x0000, 0, 0, 0x0002, 1000, ctypes.byref(result))
    print(f"  [diag] hung={bool(user32.IsHungAppWindow(hwnd))} alive={bool(sent)}")
    raise AssertionError(f"{label}: expected image did not appear within {timeout}s (max diff {worst})")

def force_foreground(hwnd):
    if user32.GetForegroundWindow() == hwnd:
        return True
    foreground = user32.GetForegroundWindow()
    current = kernel32.GetCurrentThreadId()
    owner = user32.GetWindowThreadProcessId(foreground, None) if foreground else 0
    if owner and owner != current:
        user32.AttachThreadInput(current, owner, True)
        user32.SetForegroundWindow(hwnd)
        user32.AttachThreadInput(current, owner, False)
    else:
        user32.SetForegroundWindow(hwnd)
    time.sleep(0.2)
    return user32.GetForegroundWindow() == hwnd


KEYS = {
    "a": 0x41, "s": 0x53, "d": 0x44, "f": 0x46, "j": 0x4A, "k": 0x4B, "l": 0x4C,
    ";": 0xBA, "space": 0x20,
    "f1": 0x70, "f2": 0x71, "f3": 0x72, "f4": 0x73, "f5": 0x74,
    "f6": 0x75, "f7": 0x76, "f8": 0x77, "f9": 0x78, "f10": 0x79, "f24": 0x87,
}


def key_down(name):
    user32.keybd_event(KEYS[name], 0, 0, 0)


def key_up(name):
    user32.keybd_event(KEYS[name], 0, KEYEVENTF_KEYUP, 0)


def press(names, settle=0.15):
    for name in names:
        key_down(name)
    time.sleep(settle)


def release(names, settle=0.15):
    for name in reversed(names):
        key_up(name)
    time.sleep(settle)


def wait_window(title, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW(None, title)
        if hwnd:
            return hwnd
        time.sleep(0.05)
    raise AssertionError(f"window {title!r} did not appear")


def wait_dialog(timeout=4.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW("#32770", TITLE)
        if hwnd:
            return hwnd
        time.sleep(0.05)
    return 0


def dismiss_dialog(hwnd):
    user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    deadline = time.time() + 4.0
    while time.time() < deadline:
        if not user32.IsWindow(hwnd):
            time.sleep(0.2)
            return
        time.sleep(0.05)
    raise AssertionError("dialog did not close")


def write_config(path, lines):
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


IDLE = ["left_left_idle", "left_right_idle", "right_left_idle", "right_right_idle",
        "left_tail_idle", "right_tail_idle"]


def run():
    if not DIST.exists():
        raise SystemExit(f"missing {DIST}")

    if RUN_DIR.exists():
        shutil.rmtree(RUN_DIR)
    app = RUN_DIR / "app"
    shutil.copytree(DIST, app)
    exe = app / "Mania-Bongo-Cat-10K.exe"
    config = app / "config.txt"

    assert config.exists(), "config.txt should ship with the exe"
    raw = config.read_bytes()
    assert raw.startswith(b"\xef\xbb\xbf"), "config.txt should be UTF-8 with BOM"
    text = raw.decode("utf-8-sig")
    for line in ("1=a", "2=s", "3=d", "4=f", "5=j", "6=k", "7=l", "8=;", "9=space", "10=space"):
        assert line in text, f"missing default mapping {line}"

    process = subprocess.Popen([str(exe)])
    hwnd = 0
    try:
        hwnd = wait_window(TITLE)
        time.sleep(0.6)

        print("== window ==")
        style = user32.GetWindowLongW(hwnd, GWL_STYLE)
        assert style & WS_CAPTION and style & WS_THICKFRAME, "window must be bordered and resizable"
        exstyle = user32.GetWindowLongW(hwnd, GWL_EXSTYLE)
        assert exstyle & WS_EX_TOPMOST, "window should start always-on-top"
        dpi = user32.GetDpiForWindow(hwnd)
        cw, ch = client_size(hwnd)
        expected_w = round(640 * dpi / 96)
        expected_h = round(expected_w * 540 / 960)
        assert abs(cw - expected_w) <= 1 and abs(ch - expected_h) <= 1, \
            f"default client {cw}x{ch}, expected {expected_w}x{expected_h} at {dpi} dpi"
        print(f"  ok  bordered, resizable, topmost, client {cw}x{ch} at {dpi} dpi")

        assert force_foreground(hwnd), "could not bring the cat window to the foreground"
        set_client_size(hwnd, 960, 540)
        time.sleep(0.4)
        assert client_size(hwnd) == (960, 540), f"client is {client_size(hwnd)}"

        print("== overlay rules ==")
        compare_image(grab(hwnd), IDLE, "idle", "preview_1.png")

        cases = [
            (["a"], ["left_left_1", "left_right_idle", "right_left_idle", "right_right_idle",
                     "left_tail_idle", "right_tail_idle"], None),
            (["s", "d"], ["left_left_2", "left_right_1", "right_left_idle", "right_right_idle",
                          "left_tail_idle", "right_tail_idle"], None),
            (["d", "f", "l", ";"], ["left_left_idle", "left_right_3", "right_left_idle",
                                    "right_right_3", "left_tail_idle", "right_tail_idle"], None),
            (["j", "k", "l"], ["left_left_idle", "left_right_idle", "right_left_3",
                               "right_right_1", "left_tail_idle", "right_tail_idle"], None),
            (["s", "f", "k", ";"], ["left_left_2", "left_right_2", "right_left_2",
                                    "right_right_2", "left_tail_idle", "right_tail_idle"], None),
            # space is bound to both 9 and 10 by default, so both tails react
            (["space"], ["left_left_idle", "left_right_idle", "right_left_idle", "right_right_idle",
                         "left_tail_1", "right_tail_1"], None),
        ]
        for pressed, names, reference in cases:
            press(pressed)
            compare_image(grab(hwnd), names, f"keys {pressed}", reference)
            release(pressed)
        compare_image(grab(hwnd), IDLE, "all released")

        # preview_2 needs key 10 on its own key, so give it F10 for this case.
        print("== preview_2 case ==")
        write_config(config, [f"{i + 1}={name}" for i, name in enumerate("asdfjkl;")] + ["9=space", "10=f10"])
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        time.sleep(0.4)
        press(["a", "s", "f", "j", "f10"])
        compare_image(grab(hwnd), ["left_left_3", "left_right_2", "right_left_1",
                                   "right_right_idle", "left_tail_idle", "right_tail_1"],
                      "keys 1,2,4,5,10", "preview_2.png")
        release(["a", "s", "f", "j", "f10"])

        print("== config reload ==")
        write_config(config, [f"{i + 1}=f{i + 1}" for i in range(10)])
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        time.sleep(0.4)
        press(["f1", "f2"])
        compare_image(grab(hwnd), ["left_left_3", "left_right_idle", "right_left_idle",
                                   "right_right_idle", "left_tail_idle", "right_tail_idle"],
                      "remapped to F1/F2")
        release(["f1", "f2"])

        write_config(config, ["1=not-a-key"])
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        dialog = wait_dialog()
        assert dialog, "invalid config should show an error dialog"
        print("  ok  invalid key name shows an error dialog")
        dismiss_dialog(dialog)
        time.sleep(0.4)
        press(["f1"])
        compare_image(grab(hwnd), ["left_left_1", "left_right_idle", "right_left_idle",
                                   "right_right_idle", "left_tail_idle", "right_tail_idle"],
                      "old keymap kept after a bad config")
        release(["f1"])

        config.unlink()
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        dialog = wait_dialog()
        assert dialog, "missing config should show a notice"
        dismiss_dialog(dialog)
        time.sleep(0.5)
        assert config.exists(), "missing config.txt should be recreated"
        assert b"1=a" in config.read_bytes(), "recreated config should hold the defaults"
        press(["a"])
        compare_image(grab(hwnd), ["left_left_1", "left_right_idle", "right_left_idle",
                                   "right_right_idle", "left_tail_idle", "right_tail_idle"],
                      "defaults after recreating config.txt")
        release(["a"])
        print("  ok  missing config.txt is recreated with defaults")

        print("== topmost toggle ==")
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_TOPMOST, 0)
        time.sleep(0.3)
        assert not (user32.GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST), "topmost should turn off"
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_TOPMOST, 0)
        time.sleep(0.3)
        assert user32.GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST, "topmost should turn on"
        print("  ok  right-click menu toggle works")

        print("== global hook while unfocused ==")
        write_config(config, ["1=f24", "2=s", "3=d", "4=f", "5=j", "6=k", "7=l", "8=;",
                              "9=space", "10=space"])
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        time.sleep(0.4)
        # A real window of this process takes the foreground, so the cat is truly
        # unfocused but the privilege level is identical.
        sink = create_focus_sink()
        try:
            force_foreground(sink)
            assert user32.GetForegroundWindow() == sink, "could not give the test window the focus"
            press(["f24"])
            wait_for_image(hwnd, ["left_left_1", "left_right_idle", "right_left_idle",
                                  "right_right_idle", "left_tail_idle", "right_tail_idle"],
                           "key pressed while another window had focus")
            release(["f24"])
            wait_for_image(hwnd, IDLE, "idle again while unfocused")
        finally:
            user32.DestroyWindow(sink)
        force_foreground(hwnd)
        write_config(config, [f"{i + 1}={name}" for i, name in enumerate("asdfjkl;")] +
                     ["9=space", "10=space"])
        user32.PostMessageW(hwnd, WM_COMMAND, IDM_RELOAD, 0)
        time.sleep(0.4)

        print("== aspect ratio drag ==")
        set_client_size(hwnd, 960, 540)
        time.sleep(0.4)
        left, top, right, bottom = window_rect(hwnd)
        start_x, start_y = right - 4, bottom - 4
        user32.SetCursorPos(start_x, start_y)
        time.sleep(0.2)
        user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
        widths = []
        for step in range(1, 11):
            user32.SetCursorPos(start_x + 30 * step, start_y + 10 * step)
            time.sleep(0.03)
            widths.append(client_size(hwnd)[0])
        user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
        time.sleep(0.5)
        cw, ch = client_size(hwnd)
        assert cw > 1000, f"window did not grow when dragging its corner ({cw}x{ch})"
        assert all(b >= a for a, b in zip(widths, widths[1:])), \
            f"corner resize oscillated instead of growing monotonically: {widths}"
        ratio = cw / ch
        assert abs(ratio - 16 / 9) < 0.02, f"aspect ratio after drag is {ratio:.3f} ({cw}x{ch})"
        print(f"  ok  corner drag keeps 16:9 without oscillation ({cw}x{ch})")

        print("== shutdown ==")
        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
        process.wait(timeout=8)
        assert process.returncode == 0, f"exit code {process.returncode}"
        hwnd = 0
        print("  ok  closes cleanly with exit code 0")

        print("== missing assets ==")
        shutil.rmtree(app / "assets")
        process = subprocess.Popen([str(exe)])
        dialog = wait_dialog(8.0)
        assert dialog, "missing assets should show an error dialog"
        text = ctypes.create_unicode_buffer(4096)
        user32.GetWindowTextW(dialog, text, 4096)
        print("  ok  missing assets shows an error dialog")
        dismiss_dialog(dialog)
        process.wait(timeout=8)
        assert process.returncode == 1, f"missing assets should exit with 1, got {process.returncode}"
        print("  ok  exits with code 1 after the error")

        print("== unicode path ==")
        unicode_app = RUN_DIR / "中文 路径" / "app 副本"
        shutil.copytree(DIST, unicode_app)
        result = subprocess.run([str(unicode_app / "Mania-Bongo-Cat-10K.exe"), "--write-config"],
                                cwd=str(RUN_DIR), timeout=15)
        assert result.returncode == 0, f"--write-config exited with {result.returncode}"
        assert b"1=a" in (unicode_app / "config.txt").read_bytes(), "config not written in unicode path"
        process = subprocess.Popen([str(unicode_app / "Mania-Bongo-Cat-10K.exe")], cwd=str(RUN_DIR))
        unicode_hwnd = wait_window(TITLE, 8.0)
        time.sleep(0.5)
        assert client_size(unicode_hwnd) == (960, 540), f"unexpected client {client_size(unicode_hwnd)}"
        assert force_foreground(unicode_hwnd)
        compare_image(grab(unicode_hwnd), IDLE, "renders from a path with spaces and Chinese")
        user32.PostMessageW(unicode_hwnd, WM_CLOSE, 0, 0)
        process.wait(timeout=8)
        assert process.returncode == 0
        assert not (RUN_DIR / "config.txt").exists(), "config must stay next to the exe"
        print("  ok  works from a folder with spaces and Chinese characters")

        print("\nALL TESTS PASSED")
        return 0
    finally:
        if process.poll() is None:
            process.kill()
        if hwnd:
            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
        time.sleep(0.2)
        shutil.rmtree(RUN_DIR, ignore_errors=True)


if __name__ == "__main__":
    try:
        sys.exit(run())
    except AssertionError as error:
        print(f"\nFAILED: {error}")
        traceback.print_exc()
        sys.exit(1)
