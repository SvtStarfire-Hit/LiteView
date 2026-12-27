"""Interaction smoke tests for LiteView (uses lv_auto helper)."""
import ctypes
import sys
import time
from ctypes import wintypes
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from lv_auto import LiteView, ROOT, user32, VK_CONTROL, VK_SHIFT

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.GlobalLock.argtypes = [wintypes.HGLOBAL]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalUnlock.argtypes = [wintypes.HGLOBAL]
user32.OpenClipboard.argtypes = [wintypes.HWND]
user32.GetClipboardData.argtypes = [wintypes.UINT]
user32.GetClipboardData.restype = wintypes.HANDLE
user32.IsClipboardFormatAvailable.argtypes = [wintypes.UINT]
user32.EnumClipboardFormats.argtypes = [wintypes.UINT]
user32.EnumClipboardFormats.restype = wintypes.UINT


def clipboard_text():
    for _ in range(20):
        if user32.OpenClipboard(None):
            break
        time.sleep(0.05)
    else:
        return "<clipboard busy>"
    try:
        handle = user32.GetClipboardData(13)
        if not handle:
            return "<no text>"
        ptr = kernel32.GlobalLock(handle)
        try:
            return ctypes.wstring_at(ptr)
        finally:
            kernel32.GlobalUnlock(handle)
    finally:
        user32.CloseClipboard()


def clipboard_formats():
    for _ in range(20):
        if user32.OpenClipboard(None):
            break
        time.sleep(0.05)
    else:
        return []
    try:
        formats = []
        fmt = 0
        while True:
            fmt = user32.EnumClipboardFormats(fmt)
            if not fmt:
                break
            formats.append(fmt)
        return formats
    finally:
        user32.CloseClipboard()


def main():
    lv = LiteView(ROOT / "samples" / "still.png", "ui1", log_name="interact.log")
    print("client:", lv.client())
    lv.shot("_base")

    lv.click(406, 46)  # ZoomIn
    lv.shot("_zoom")
    lv.click(494, 46)  # RotateRight
    lv.shot("_rot")
    lv.click(310, 46)  # Fit
    lv.shot("_fit")

    lv.key(ord("I"))
    lv.shot("_info_off")
    lv.key(ord("I"))

    lv.key(0x70)  # F1 help
    lv.shot("_help")
    lv.key(ord("A"))  # dismiss overlay
    lv.shot("_help_closed")

    lv.click(126, 46)  # Next -> still.webp
    lv.shot("_next")
    lv.key(0x25)  # Left -> still.png
    lv.shot("_prev")

    lv.key(ord("S"))  # start slideshow
    time.sleep(3.4)
    lv.shot("_slideshow")
    lv.key(ord(" "))  # stop slideshow
    time.sleep(0.3)
    lv.shot("_slideshow_stop")

    # File/menu commands are not routed through WM_COMMAND; use the real shortcuts.
    lv.focus()
    lv.real_combo([VK_CONTROL], ord("C"))
    print("clipboard formats:", clipboard_formats())
    lv.shot("_copied")
    lv.real_combo([VK_CONTROL, VK_SHIFT], ord("C"))
    print("clipboard text:", repr(clipboard_text()))

    lv.key(ord("F"))
    time.sleep(3.2)
    lv.shot("_full_hidden")
    lv.move(700, 700)
    time.sleep(0.3)
    lv.shot("_full_chrome")
    time.sleep(2.8)
    lv.shot("_full_hidden2")
    lv.key(0x1B)  # Esc exits fullscreen
    time.sleep(0.4)
    lv.shot("_full_exit")
    print("client after fullscreen:", lv.client())

    lv.close()
    print("done")


if __name__ == "__main__":
    main()
