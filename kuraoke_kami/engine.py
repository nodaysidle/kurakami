"""The karaoke machine: queue, current song, live key/tempo/melody/chorus. One instance per process."""
import itertools
import os
import threading
import time
from pathlib import Path

from . import config, library
from .log import log
from .lyrics import lrc_get_offset, lrc_set_offset, parse_lrc
from .player import Mpv, graph, prepare

KEY_RANGE, TEMPO_RANGE = (-12, 12), (0.5, 1.5)
LOAD_TIMEOUT = 5.0   # seconds mpv gets to open a prepared file before the song is shown as failed


def write_lrc(path, text):
    """Replace an .lrc atomically: a reader never sees half a file."""
    path = Path(path)
    tmp = path.with_name(f"{path.name}.{os.getpid()}.{threading.get_ident()}.tmp")
    try:
        tmp.write_text(text, encoding="utf-8")
        tmp.replace(path)
    finally:
        tmp.unlink(missing_ok=True)


class Engine:
    def __init__(self, cfg):
        self.cfg = cfg
        self.lock = threading.RLock()
        self.mpv = Mpv(self._on_end)
        self.queue, self.qid = [], itertools.count(1)
        self.phase, self.song, self.prep = "idle", None, None
        self.gen = 0          # bumps whenever the current song is abandoned
        self.rev = 0          # bumps per song so clients know to refetch lyrics
        self.key, self.tempo, self.lyric_offset = 0, 1.0, 0.0
        self.melody, self.chorus = cfg["melody"], cfg["chorus"]
        self.intro_until, self.error = 0.0, ""
        self.skip_intro = threading.Event()
        self.mpv.set("volume", cfg["volume"])
        log.info("engine ready")

    # ---------------------------------------------------------------- queue
    def reserve(self, song, top=False, at=None):
        """Queue a song: at the end, first (`top`), or at index `at` (undo of a removal puts it back there)."""
        with self.lock:
            item = {"qid": next(self.qid), "song": song}
            n = len(self.queue)
            self.queue.insert(0 if top else n if at is None else max(0, min(n, at)), item)
            if self.phase == "idle":
                self._advance()
        return item

    def unqueue(self, qid):
        with self.lock:
            self.queue = [q for q in self.queue if q["qid"] != qid]

    def move_top(self, qid):
        with self.lock:
            hit = [q for q in self.queue if q["qid"] == qid]
            if hit:
                self.queue.remove(hit[0]); self.queue.insert(0, hit[0])

    def clear(self):
        with self.lock:
            self.queue = []

    # ---------------------------------------------------------------- playback flow
    def next(self):
        with self.lock:
            self._advance()

    def _advance(self):
        self.gen += 1
        self.skip_intro.set()
        try:
            self.mpv.cmd("stop")
        except (RuntimeError, TimeoutError):
            pass
        if not self.queue:
            self.phase, self.song, self.prep, self.error = "idle", None, None, ""
            self.rev += 1
            return
        item = self.queue.pop(0)
        self.song, self.prep, self.error = item["song"], None, ""
        self.key, self.tempo = 0, 1.0
        self.lyric_offset = self._lrc_offset(self.song["path"])
        self.melody, self.chorus = self.cfg["melody"], self.cfg["chorus"]
        self.phase, self.rev = "prep", self.rev + 1
        self.intro_until = time.time() + self.cfg["intro"]
        self.skip_intro.clear()
        threading.Thread(target=self._run, args=(self.gen, self.song), daemon=True).start()

    def _run(self, gen, song):
        try:
            prep = prepare(song, self.cfg)
        except Exception as ex:  # missing soundfont, bad file, ffmpeg failure: show it, move on
            log.exception("could not prepare %s", song["path"])
            return self._fail(gen, str(ex))
        with self.lock:
            if gen != self.gen: return
            self.prep, self.phase = prep, "intro"
        self.skip_intro.wait(max(0.0, self.intro_until - time.time()))
        err = None
        with self.lock:
            if gen != self.gen: return
            try:
                self.mpv.set("pause", True)
                self._graph()
                self.mpv.cmd("loadfile", prep["audio"], "replace")
            except (RuntimeError, TimeoutError) as ex:
                err = f"mpv: {ex}"
        if not err:
            # Wait for the file WITHOUT the lock: each mpv.get can take its full timeout when mpv is busy,
            # and state polls and controls need the lock meanwhile. The phase stays "intro" until we start.
            deadline = time.monotonic() + LOAD_TIMEOUT
            while gen == self.gen and not self.mpv.get("duration"):
                if time.monotonic() > deadline:
                    err = "mpv could not open " + prep["audio"]
                    break
                time.sleep(0.05)
        if not err:
            with self.lock:
                if gen != self.gen: return   # skipped (or replaced) while the file loaded
                try:
                    self.mpv.set("speed", self.tempo)   # tempo may have been changed during the intro
                    self.mpv.set("pause", False)
                    self.phase = "playing"
                except (RuntimeError, TimeoutError) as ex:
                    err = f"mpv: {ex}"
        if err:
            self._fail(gen, err)

    def _fail(self, gen, msg):
        """Show an error for a few seconds, then move on. Call without holding the lock."""
        with self.lock:   # the song may already be the next one by the time we log
            path = self.song["path"] if self.song else "?"
            stale = gen != self.gen
            if not stale:
                self.phase, self.error = "error", msg
        log.error("song failed: %s (%s)", msg, path)
        if stale:
            return
        time.sleep(5)
        with self.lock:
            if gen == self.gen: self._advance()

    def _on_end(self, reason):
        with self.lock:
            if self.phase not in ("playing", "paused"): return
            gen = self.gen
            if reason == "eof":
                return self._advance()
        if reason == "error":
            self._fail(gen, "mpv could not play this file")

    # ---------------------------------------------------------------- live controls
    def _graph(self):
        if self.prep:
            self.mpv.set("lavfi-complex", graph(self.prep["layers"], self.melody, self.chorus, self.key))

    def pause(self):
        with self.lock:
            if self.phase == "intro":
                self.skip_intro.set()
            elif self.phase in ("playing", "paused"):
                self.mpv.set("pause", self.phase == "playing")
                self.phase = "paused" if self.phase == "playing" else "playing"

    def restart(self):
        with self.lock:
            if self.phase in ("playing", "paused"):
                self.mpv.cmd("seek", 0, "absolute")

    def set_key(self, value=None, delta=0):
        with self.lock:
            v = 0 if value == 0 else self.key + delta if value is None else value
            self.key = max(KEY_RANGE[0], min(KEY_RANGE[1], int(v)))
            self._graph()

    def set_tempo(self, value=None, delta=0):
        with self.lock:
            v = self.tempo + delta if value is None else value
            self.tempo = round(max(TEMPO_RANGE[0], min(TEMPO_RANGE[1], v)), 2)
            if self.phase in ("playing", "paused"):
                self.mpv.set("speed", self.tempo)

    def _lrc_offset(self, path):
        """The offset lives in the song's .lrc; config["offsets"] is only the fallback (MIDI/KAR/Chorus/CDG)."""
        f = library.lrc_for(path)
        if f:
            try:
                return lrc_get_offset(f.read_text(errors="replace"))
            except OSError:
                pass
        return float(self.cfg["offsets"].get(path, 0.0))

    def set_sync(self, value=None, delta=0.0):
        """Shift this song's lyrics later (+) or earlier (-); written into the .lrc, so it outlives renames."""
        with self.lock:
            if not self.song:
                return False
            path = self.song["path"]
            v = delta + self.lyric_offset if value is None else value
            self.lyric_offset = round(max(-60.0, min(60.0, float(v))), 2)
            f = library.lrc_for(path)
            if f:
                try:
                    write_lrc(f, lrc_set_offset(f.read_text(errors="replace"), self.lyric_offset))
                except OSError:
                    log.exception("could not write %s, keeping the offset in the config", f)
                else:
                    try:
                        library.refresh(path)
                    except Exception:
                        log.exception("could not refresh the song book row for %s", path)
                    return True
            offsets = self.cfg["offsets"]
            if self.lyric_offset:
                offsets[path] = self.lyric_offset
            else:
                offsets.pop(path, None)
            config.save(self.cfg)
            return True

    def sync_line(self, line):
        """One press: put lyric line `line` where the singer is now -> the new offset (None if not singing)."""
        with self.lock:
            if self.phase not in ("playing", "paused") or not self.prep:
                return None
            lines = self.prep["lyrics"]
            line = int(line)
            if not 0 <= line < len(lines):
                raise ValueError("no such lyric line")
            start, gen = lines[line][0][0], self.gen
        pos = self.mpv.get("time-pos")   # mpv talk without the lock: other requests keep flowing
        if pos is None:
            return None
        with self.lock:
            if gen != self.gen:
                return None
            self.set_sync(pos - start)
            return self.lyric_offset

    def toggle(self, layer):
        with self.lock:
            if not (self.prep and self.prep["layers"].get(layer)):
                return  # song has no such layer
            setattr(self, layer, not getattr(self, layer))
            self.cfg[layer] = getattr(self, layer)
            config.save(self.cfg)
            self._graph()

    def set_volume(self, v):
        with self.lock:
            self.cfg["volume"] = max(0, min(130, int(v)))
            config.save(self.cfg)
            self.mpv.set("volume", self.cfg["volume"])

    # ---------------------------------------------------------------- snapshot for the UI
    def state(self):
        with self.lock:
            phase, prep = self.phase, self.prep
            s = {
                "phase": phase, "song": self.song, "rev": self.rev, "error": self.error,
                "key": self.key, "tempo": self.tempo, "lyric_offset": self.lyric_offset, "melody": self.melody, "chorus": self.chorus,
                "volume": self.cfg["volume"], "kind": self.song["kind"] if self.song else None,
                "caps": {"melody": bool(prep and prep["layers"].get("melody")),
                         "chorus": bool(prep and prep["layers"].get("chorus"))},
                "intro_left": max(0.0, self.intro_until - time.time()) if phase in ("prep", "intro") else 0,
                "queue": list(self.queue), "has_video": bool(prep and prep["video"]), "has_cdg": bool(prep and prep["cdg"]),
            }
        s["pos"] = self.mpv.get("time-pos") if phase in ("playing", "paused") else None
        s["duration"] = self.mpv.get("duration") if s["pos"] is not None else None
        return s

    def lyrics(self):
        with self.lock:
            return {"rev": self.rev, "lines": self.prep["lyrics"] if self.prep else []}

    def reload_lyrics(self, song_id):
        """The .lrc of the current song changed (lyrics_save): re-read it so the TV reloads."""
        with self.lock:
            song = self.song
            if not (song and self.prep and song["id"] == song_id and song["kind"] in ("audio", "video")):
                return False
            f = library.lrc_for(song["path"])
            try:
                self.prep["lyrics"] = parse_lrc(f.read_text(errors="replace")) if f else []
            except OSError:
                return False
            self.lyric_offset = self._lrc_offset(song["path"])
            song["lyrics"] = library.lyrics_status(song["path"], song["kind"])
            self.rev += 1
            return True

    def media(self, song_id, what):
        with self.lock:
            if self.song and self.song["id"] == song_id and self.prep:
                return self.prep.get(what)
