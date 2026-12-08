# Saves one window of the PORTABLE test OBS (or any window whose title starts with the given text) to a PNG with
# PrintWindow, so it works while the window is covered and never takes focus or captures anything else on the desktop.
#   python -I tools/shot-obs.py "OBS 33.0.3" docs/screenshots/sync-70.png
#   python -I tools/shot-obs.py --list            list top level window titles of obs64.exe processes
# SHOT_OBS_PATH picks another test OBS by a part of its folder path (default obs-33.0.3-portable; the update test
# uses its own copy, update-obs).
import ctypes
import ctypes.wintypes as wt
import os
import sys

from PIL import Image

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
kernel32 = ctypes.windll.kernel32
user32.SetProcessDPIAware()

EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


def proc_name(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    h = kernel32.OpenProcess(0x1000, False, pid.value)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return ""
    buf = ctypes.create_unicode_buffer(512)
    size = wt.DWORD(512)
    ok = kernel32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size))
    kernel32.CloseHandle(h)
    return buf.value if ok else ""


def obs_windows():
    found = []

    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        n = user32.GetWindowTextLengthW(hwnd)
        if n == 0:
            return True
        t = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, t, n + 1)
        exe = proc_name(hwnd).lower()
        if exe.endswith("obs64.exe") and os.environ.get("SHOT_OBS_PATH", "obs-33.0.3-portable").lower() in exe.replace("\\", "/"):
            found.append((hwnd, t.value))
        return True

    user32.EnumWindows(EnumProc(cb), 0)
    return found


def shot(hwnd, out):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    hdc = user32.GetWindowDC(hwnd)
    mem = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mem, bmp)
    user32.PrintWindow(hwnd, mem, 2)  # PW_RENDERFULLCONTENT

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                    ("biBitCount", wt.WORD), ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                    ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                    ("biClrImportant", wt.DWORD)]

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth, bi.biHeight, bi.biPlanes, bi.biBitCount = w, -h, 1, 32
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(bi), 0)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, hdc)
    Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB").save(out)
    print(f"saved {out} {w}x{h}")


if __name__ == "__main__":
    wins = obs_windows()
    if len(sys.argv) > 1 and sys.argv[1] == "--list":
        for hwnd, title in wins:
            print(hwnd, title)
        sys.exit(0)
    prefix, out = sys.argv[1], sys.argv[2]
    match = [w for w in wins if w[1].startswith(prefix)]
    if not match:
        print("no portable OBS window starts with " + repr(prefix) + "; windows: " + repr([t for _, t in wins]))
        sys.exit(1)
    shot(match[0][0], out)
