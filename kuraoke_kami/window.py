"""The app window: which browser draws it and how it is started."""
import configparser
import os
import shutil
import subprocess
from pathlib import Path

from . import config

HOST = "kuraoke-kami.localhost"   # Chromium resolves *.localhost to loopback itself; the host names the window
APP_ID = f"chrome-{HOST}__-Default"   # Wayland app id Chromium gives an --app window of HOST in the profile "Default"
PROFILE = config.DATA_DIR / "window"  # the window's own browser profile: no extensions, no handoff to a running browser
# Chromium-family browsers that open an --app window straight away in a new profile. Brave Origin is left out:
# a new profile shows its own welcome page first, whatever the flags.
CHROMIUM = ("helium-browser", "chromium", "google-chrome-stable", "brave", "brave-browser", "microsoft-edge-stable",
            "vivaldi-stable")


def _ask(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=3).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def _exec_of(desk):
    """First word of Exec= in the desktop entry `desk`, from the same data dirs the desktop searches."""
    dirs = [os.environ.get("XDG_DATA_HOME", str(Path.home() / ".local/share")),
            *os.environ.get("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(":")]
    for d in dirs:
        f = Path(d) / "applications" / desk
        if not f.is_file():
            continue
        cp = configparser.ConfigParser(interpolation=None, strict=False)
        try:
            cp.read(f, encoding="utf-8")
            cmd = cp.get("Desktop Entry", "Exec", fallback="").split()
        except (configparser.Error, UnicodeDecodeError):
            return None
        return shutil.which(cmd[0]) if cmd else None
    return None


def _default_browser():
    """The desktop's default browser when it is one of CHROMIUM, else None.
    Omarchy's own answer first: xdg-settings there names its wrapper entry (omarchy-browser.desktop)."""
    for desk in (_ask(["omarchy-cmd-default-browser"]), _ask(["xdg-settings", "get", "default-web-browser"])):
        exe = _exec_of(desk) if desk.endswith(".desktop") else None
        if exe and os.path.basename(exe) in CHROMIUM:
            return exe
    return None


def browser():
    """Chromium-family browser to draw the window with: the default browser if it is one, else the first installed."""
    return _default_browser() or next((p for p in map(shutil.which, CHROMIUM) if p), None)


def args(port):
    return [f"--user-data-dir={PROFILE}", "--no-first-run", "--no-default-browser-check",
            f"--app=http://{HOST}:{port}/?display=1"]
