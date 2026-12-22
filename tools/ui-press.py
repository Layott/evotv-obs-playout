# Presses a button or lists the texts in one window by UI Automation (the Python twin of ui-press.ps1), so no mouse
# click can land in another window and nothing else on the desktop is read. Used by tools/update-test.mjs.
#   _test/uia-venv/Scripts/python.exe -I tools/ui-press.py --window "EVO TV Playout update" --button "Install and restart OBS"
#   ... --window-prefix "OBS 33.0.3" --list        names of every control in that window (one per line)
#   ... --window-prefix "OBS 33.0.3" --close       closes that window (a clean OBS exit)
#   ... --window-prefix "OBS 33.0.3" --open-dock "EVO TV Playout"   ticks that dock in OBS's Docks menu (a plugin's dock
#       starts hidden in OBS 33 until someone opens it there)
# Needs the test venv: python -m venv _test/uia-venv; _test/uia-venv/Scripts/python.exe -m pip install uiautomation==2.0.29
# Exit 0 on success, 1 with a message otherwise.
import argparse
import sys

import uiautomation as auto


def find_window(name, prefix, timeout):
    def match(c, _depth):
        n = c.Name or ""
        return c.ControlTypeName == "WindowControl" and (n == name if name else n.startswith(prefix))

    # top level windows first, then windows owned by them (a message box hangs below OBS's main window)
    for depth in (1, 3):
        w = auto.WindowControl(searchDepth=depth, Compare=match)
        if w.Exists(timeout if depth == 1 else 1, 0.25):
            return w
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--window")
    ap.add_argument("--window-prefix")
    ap.add_argument("--button")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--close", action="store_true")
    ap.add_argument("--open-dock")
    ap.add_argument("--timeout", type=float, default=10)
    a = ap.parse_args()
    if not a.window and not a.window_prefix:
        print("give --window or --window-prefix")
        return 1
    auto.SetGlobalSearchTimeout(2)
    win = find_window(a.window, a.window_prefix, a.timeout)
    if not win:
        print("no window " + repr(a.window or a.window_prefix + "..."))
        return 1
    if a.close:  # the main window closes OBS the way a person does, so it saves its layout
        win.GetWindowPattern().Close()
        print("closed " + a.window_prefix)
        return 0
    if a.open_dock:
        menu = win.MenuItemControl(Name="Docks")
        if not menu.Exists(a.timeout, 0.25):
            print("no Docks menu in " + repr(win.Name))
            return 1
        ec = menu.GetExpandCollapsePattern()
        pid = win.ProcessId
        item = auto.MenuItemControl(searchDepth=6, Compare=lambda c, _d: c.Name == a.open_dock and c.ProcessId == pid)
        found = False
        for _try in range(4):  # the popup can be slow to appear, or close again when OBS is busy
            ec.Expand()
            if item.Exists(4, 0.25):
                found = True
                break
            try:
                ec.Collapse()
            except Exception:
                pass
        if not found:
            print("no dock " + repr(a.open_dock) + " in the Docks menu")
            return 1
        tp = item.GetTogglePattern()
        if tp.ToggleState != 1:
            item.GetInvokePattern().Invoke()  # the menu closes by itself
            print("opened dock " + a.open_dock)
        else:
            ec.Collapse()
            print("dock " + a.open_dock + " was already open")
        return 0
    if a.list:
        for c, _d in auto.WalkControl(win, maxDepth=30):
            if c.Name and not c.IsOffscreen:
                print(c.ControlTypeName.replace("Control", "") + "\t" + c.Name.replace("\n", " | "))
        return 0
    if a.button:
        b = win.ButtonControl(Name=a.button)
        if not b.Exists(a.timeout, 0.25) or b.IsOffscreen:
            print("no button " + repr(a.button) + " in " + repr(win.Name))
            return 1
        if not b.IsEnabled:
            print("button " + repr(a.button) + " is disabled")
            return 1
        name = win.Name  # read before the press: the button may close the window (and OBS with it)
        b.GetInvokePattern().Invoke()
        print("pressed " + a.button + " in " + name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
