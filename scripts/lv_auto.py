"""Test automation helpers for LiteView (Windows, DPI-aware)."""
import ctypes
import os
import subprocess
import sys
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
_TOOLS = ROOT / "samples" / "_tools"
if _TOOLS.is_dir():
    sys.path.insert(0, str(_TOOLS))
from PIL import ImageGrab  # noqa: E402

try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    pass

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.PostMessageW.restype = wintypes.BOOL
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, ctypes.c_int, wintypes.UINT]

WM_CLOSE = 0x0010
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_LBUTTONDBLCLK = 0x0203
WM_DROPFILES = 0x0233
WM_MOUSEMOVE = 0x0200
WM_MOUSEWHEEL = 0x020A
WM_COMMAND = 0x0111
WM_RBUTTONDOWN = 0x0204
WM_RBUTTONUP = 0x0205
MK_LBUTTON = 0x0001
MK_RBUTTON = 0x0002
VK_ESCAPE = 0x1B
VK_RETURN = 0x0D
VK_END = 0x23
VK_UP = 0x26
VK_DOWN = 0x28
VK_LEFT = 0x25
VK_RIGHT = 0x27
VK_HOME = 0x24
VK_CONTROL = 0x11
VK_SHIFT = 0x10
VK_MENU = 0x12
KEYEVENTF_EXTENDEDKEY = 0x0001
KEYEVENTF_KEYUP = 0x0002
EXTENDED_KEYS = {0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2D, 0x2E, 0x90, 0xA3, 0xA5}
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOACTIVATE = 0x0010
SWP_SHOWWINDOW = 0x0040
HWND_TOPMOST = wintypes.HWND(-1)


class LiteView:
    def __init__(self, target, name, log_name="run.log", topmost=True):
        self.proc = subprocess.Popen(
            [str(ROOT / "dist" / "LiteView.exe"), str(target)],
            env={**os.environ, "LITEVIEW_LOG": str(ROOT / "test_shots" / log_name)},
        )
        self.hwnd = None
        self.shots = ROOT / "test_shots"
        self.shots.mkdir(exist_ok=True)
        self.shot_name = name
        deadline = time.time() + 8
        while time.time() < deadline and self.hwnd is None:
            self.hwnd = self._find_window()
            if self.hwnd is None:
                time.sleep(0.1)
        if self.hwnd is None:
            raise RuntimeError("window not found")
        # Make the window topmost so screen captures are deterministic; tests close the app afterwards.
        if topmost:
            user32.SetWindowPos(self.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)
        time.sleep(0.8)

    def _find_window(self):
        found = []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def callback(hwnd, _):
            pid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == self.proc.pid and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
            return True

        user32.EnumWindows(callback, 0)
        return found[0] if found else None

    def rect(self):
        r = wintypes.RECT()
        user32.GetWindowRect(self.hwnd, ctypes.byref(r))
        return r.left, r.top, r.right, r.bottom

    def client(self):
        c = wintypes.RECT()
        user32.GetClientRect(self.hwnd, ctypes.byref(c))
        p = wintypes.POINT(0, 0)
        user32.ClientToScreen(self.hwnd, ctypes.byref(p))
        return p.x, p.y, c.right - c.left, c.bottom - c.top

    def shot(self, suffix=""):
        r = self.rect()
        path = self.shots / f"{self.shot_name}{suffix}.png"
        ImageGrab.grab(bbox=r).save(path)
        return path

    def shot_full(self, suffix=""):
        path = self.shots / f"{self.shot_name}{suffix}.png"
        ImageGrab.grab().save(path)
        return path

    def _msg(self, msg, wparam, lparam):
        user32.PostMessageW(self.hwnd, msg, wparam, lparam)

    def key(self, vk, wait=0.45):
        self._msg(WM_KEYDOWN, vk, 0x00000001)
        self._msg(WM_KEYUP, vk, 0xC0000001)
        time.sleep(wait)

    def key_down(self, vk):
        self._msg(WM_KEYDOWN, vk, 0x00000001)

    def key_up(self, vk):
        self._msg(WM_KEYUP, vk, 0xC0000001)

    def move(self, x, y, wait=0.2):
        lp = (y & 0xFFFF) << 16 | (x & 0xFFFF)
        self._msg(WM_MOUSEMOVE, 0, lp)
        time.sleep(wait)

    def click(self, x, y, wait=0.4):
        lp = (y & 0xFFFF) << 16 | (x & 0xFFFF)
        self._msg(WM_MOUSEMOVE, 0, lp)
        self._msg(WM_LBUTTONDOWN, MK_LBUTTON, lp)
        self._msg(WM_LBUTTONUP, 0, lp)
        time.sleep(wait)

    def command(self, cmd_id, wait=0.4):
        self._msg(WM_COMMAND, cmd_id, 0)
        time.sleep(wait)

    def right_click(self, x, y, wait=0.5):
        lp = (y & 0xFFFF) << 16 | (x & 0xFFFF)
        self._msg(WM_MOUSEMOVE, 0, lp)
        self._msg(WM_RBUTTONDOWN, MK_RBUTTON, lp)
        self._msg(WM_RBUTTONUP, 0, lp)
        time.sleep(wait)

    def double_click(self, x, y, wait=0.5):
        lp = (y & 0xFFFF) << 16 | (x & 0xFFFF)
        self._msg(WM_MOUSEMOVE, 0, lp)
        self._msg(WM_LBUTTONDOWN, MK_LBUTTON, lp)
        self._msg(WM_LBUTTONUP, 0, lp)
        self._msg(WM_LBUTTONDBLCLK, MK_LBUTTON, lp)
        self._msg(WM_LBUTTONUP, 0, lp)
        time.sleep(wait)

    def drag(self, x1, y1, x2, y2, steps=6, wait=0.3):
        def lp(x, y):
            return (int(y) & 0xFFFF) << 16 | (int(x) & 0xFFFF)
        self._msg(WM_MOUSEMOVE, 0, lp(x1, y1))
        self._msg(WM_LBUTTONDOWN, MK_LBUTTON, lp(x1, y1))
        for i in range(1, steps + 1):
            x = x1 + (x2 - x1) * i / steps
            y = y1 + (y2 - y1) * i / steps
            self._msg(WM_MOUSEMOVE, MK_LBUTTON, lp(x, y))
            time.sleep(0.02)
        self._msg(WM_LBUTTONUP, 0, lp(x2, y2))
        time.sleep(wait)

    def focus(self, wait=0.25):
        """Bring the window to the foreground (needed for real keyboard input)."""
        u = user32
        k = ctypes.WinDLL("kernel32")
        u.GetForegroundWindow.restype = wintypes.HWND
        u.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        u.GetWindowThreadProcessId.restype = wintypes.DWORD
        u.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
        cur_tid = k.GetCurrentThreadId()
        fg = u.GetForegroundWindow()
        fg_pid = wintypes.DWORD()
        fg_tid = u.GetWindowThreadProcessId(fg, ctypes.byref(fg_pid)) if fg else 0
        tgt_tid = u.GetWindowThreadProcessId(self.hwnd, None)
        attached = []
        for tid in {fg_tid, tgt_tid}:
            if tid and tid != cur_tid:
                u.AttachThreadInput(cur_tid, tid, True)
                attached.append(tid)
        u.ShowWindow(self.hwnd, 5)
        u.BringWindowToTop(self.hwnd)
        u.SetForegroundWindow(self.hwnd)
        u.SetFocus(self.hwnd)
        for tid in attached:
            u.AttachThreadInput(cur_tid, tid, False)
        time.sleep(wait)
        return u.GetForegroundWindow() == self.hwnd

    def real_key(self, vk, wait=0.35, hold=0.04):
        """Send a real keyboard event (works for shortcuts that read GetKeyState)."""
        u = user32
        scan = u.MapVirtualKeyW(vk, 0)
        flags = KEYEVENTF_EXTENDEDKEY if vk in EXTENDED_KEYS else 0
        u.keybd_event(vk, scan, flags, 0)
        time.sleep(hold)
        u.keybd_event(vk, scan, flags | KEYEVENTF_KEYUP, 0)
        time.sleep(wait)

    def real_combo(self, modifiers, vk, wait=0.4, hold=0.04):
        u = user32
        for m in modifiers:
            u.keybd_event(m, u.MapVirtualKeyW(m, 0), 0, 0)
            time.sleep(0.03)
        scan = u.MapVirtualKeyW(vk, 0)
        flags = KEYEVENTF_EXTENDEDKEY if vk in EXTENDED_KEYS else 0
        u.keybd_event(vk, scan, flags, 0)
        time.sleep(hold)
        u.keybd_event(vk, scan, flags | KEYEVENTF_KEYUP, 0)
        for m in reversed(modifiers):
            u.keybd_event(m, u.MapVirtualKeyW(m, 0), KEYEVENTF_KEYUP, 0)
            time.sleep(0.03)
        time.sleep(wait)

    def wheel(self, delta, x, y, wait=0.4):
        pt = wintypes.POINT(x, y)
        user32.ClientToScreen(self.hwnd, ctypes.byref(pt))
        lp = (pt.y & 0xFFFF) << 16 | (pt.x & 0xFFFF)
        self._msg(WM_MOUSEWHEEL, (delta & 0xFFFF) << 16, lp)
        time.sleep(wait)

    def real_click(self, x, y, wait=0.4):
        """Click at screen coordinates using real mouse input."""
        u = user32
        u.SetCursorPos(x, y)
        time.sleep(0.08)
        u.mouse_event(0x0002, 0, 0, 0, 0)  # LEFTDOWN
        time.sleep(0.04)
        u.mouse_event(0x0004, 0, 0, 0, 0)  # LEFTUP
        time.sleep(wait)

    def close(self):
        if self.hwnd:
            self._msg(WM_CLOSE, 0, 0)
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=3)
