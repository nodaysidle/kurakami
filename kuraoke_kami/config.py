"""Preferences: one JSON file, saved on every change."""
import json
import os
import secrets
import threading
from pathlib import Path

_h = Path.home()
CFG_DIR = Path(os.environ.get("XDG_CONFIG_HOME", _h / ".config")) / "kuraoke-kami"
DATA_DIR = Path(os.environ.get("XDG_DATA_HOME", _h / ".local/share")) / "kuraoke-kami"
CACHE_DIR = Path(os.environ.get("XDG_CACHE_HOME", _h / ".cache")) / "kuraoke-kami"
STATE_DIR = Path(os.environ.get("XDG_STATE_HOME", _h / ".local/state")) / "kuraoke-kami"
LOG_FILE = STATE_DIR / "kuraoke.log"
CFG_FILE = CFG_DIR / "config.json"
DB_FILE = DATA_DIR / "library.db"

DEFAULTS = {
    "lang": "en",            # UI language: en | tl
    "folders": [],           # {path, start, lang, country}
    "inbox": "~/Downloads",  # folder the Inbox page imports new songs from
    "whisper_python": "",    # speech recognition venv python; blank = ~/.local/share/kuraoke-kami/whisper (setup_whisper.sh)
    "whisper_model": "small",
    "lang_filter": [],       # empty = show all
    "country_filter": [],
    "dedupe": False,
    "volume": 80,
    "melody": False,         # guide-vocal layer audible by default?
    "chorus": True,          # backing-vocal layer audible by default?
    "port": 8890,
    "soundfont": "",
    "intro": 5,              # seconds of intro screen
    "offsets": {},           # fallback only: songs without an .lrc (MIDI/KAR/Chorus/CDG) -> seconds later (+)
    "token": "",
}
# keys the web UI may change through /api/config
EDITABLE = {"lang", "lang_filter", "country_filter", "dedupe", "volume", "melody", "chorus",
            "inbox", "port", "soundfont", "intro"}

# numbers that must stay inside a range (inclusive)
RANGES = {"port": (1, 65535), "volume": (0, 130), "intro": (0, 60)}
# lists whose items are not strings
LIST_ITEMS = {"folders": dict}

_lock = threading.Lock()


def coerce(key, value):
    """`value` checked against the type of DEFAULTS[key]: the value to store, or ValueError.

    A bad value would otherwise surface far away (a str intro breaks the next song, a str port the next start)."""
    default = DEFAULTS[key]
    ok = False
    if isinstance(default, bool):
        ok = isinstance(value, bool)
    elif isinstance(default, int):   # bool is an int in Python: never accept it as a number
        ok = isinstance(value, (int, float)) and not isinstance(value, bool)
        if ok and key == "port":
            ok = float(value).is_integer()
            value = int(value) if ok else value
    elif isinstance(default, str):
        ok = isinstance(value, str)
    elif isinstance(default, list):
        ok = isinstance(value, list) and all(isinstance(v, LIST_ITEMS.get(key, str)) for v in value)
    elif isinstance(default, dict):
        ok = isinstance(value, dict)
    if ok and key in RANGES:
        lo, hi = RANGES[key]
        ok = lo <= value <= hi
    if not ok:
        raise ValueError(f"{key}: invalid value {value!r}")
    return value


def load():
    cfg = dict(DEFAULTS)
    try:
        saved = json.loads(CFG_FILE.read_text())
    except (OSError, ValueError):
        saved = {}
    if isinstance(saved, dict):
        for k, v in saved.items():
            if k not in DEFAULTS:   # drop keys of older versions
                continue
            try:
                cfg[k] = coerce(k, v)
            except ValueError:      # a hand-edited bad value falls back to the default instead of breaking later
                pass
    if not cfg["token"]:
        cfg["token"] = secrets.token_urlsafe(12)
        save(cfg)
    return cfg


def save(cfg):
    with _lock:
        CFG_DIR.mkdir(parents=True, exist_ok=True)
        tmp = CFG_FILE.with_suffix(".tmp")
        tmp.write_text(json.dumps(cfg, indent=2, ensure_ascii=False))
        os.chmod(tmp, 0o600)  # holds the access token
        tmp.replace(CFG_FILE)
