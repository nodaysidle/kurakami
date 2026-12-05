"""Server + engine tests with a fake mpv: config validation, job claims, the mpv load wait, sync, reserve.

No mpv, ffmpeg or network; config and the song book live in a temp dir.

    python3 -m unittest discover -s tests -v
"""
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from kuraoke_kami import config, engine, server  # noqa: E402


class FakeMpv:
    """Answers like mpv; `duration` stays None until `ready` is set (a file that is still opening)."""

    def __init__(self, on_eof):
        self.on_eof = on_eof
        self.ready = threading.Event()
        self.props, self.cmds = {}, []

    def cmd(self, *a, timeout=3):
        self.cmds.append(a)

    def get(self, name):
        if name == "duration":
            if not self.ready.wait(0.2):   # mpv answering slowly while the file opens
                return None
            return 120.0
        return self.props.get(name)

    def set(self, name, value):
        self.props[name] = value

    def close(self):
        pass


def fake_prepare(song, cfg):
    return {"audio": "/x/a.mka", "layers": {"base": 1}, "video": None, "cdg": None, "lyrics": []}


class Isolated(unittest.TestCase):
    """Temp config/data dirs, fake mpv and prepare: nothing here touches the real machine."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self._cfg = (config.CFG_DIR, config.CFG_FILE, config.DATA_DIR, config.DB_FILE)
        config.CFG_DIR, config.CFG_FILE = self.tmp / "cfg", self.tmp / "cfg" / "config.json"
        config.DATA_DIR, config.DB_FILE = self.tmp / "data", self.tmp / "data" / "lib.db"
        self._eng = (engine.Mpv, engine.prepare, engine.LOAD_TIMEOUT)
        engine.Mpv, engine.prepare = FakeMpv, fake_prepare
        self.cfg = dict(config.DEFAULTS, intro=0, token="t")

    def tearDown(self):
        config.CFG_DIR, config.CFG_FILE, config.DATA_DIR, config.DB_FILE = self._cfg
        engine.Mpv, engine.prepare, engine.LOAD_TIMEOUT = self._eng

    def song(self, n=1):
        return {"id": n, "number": 1000 + n, "title": f"Song {n}", "artist": "A", "kind": "audio",
                "path": str(self.tmp / f"song{n}.mp3"), "lyrics": "none"}

    def wait_for(self, cond, secs=3.0):
        end = time.monotonic() + secs
        while time.monotonic() < end:
            if cond():
                return True
            time.sleep(0.02)
        return False


class ConfigCoerce(Isolated):
    def test_accepts_values_of_the_default_type(self):
        self.assertEqual(config.coerce("intro", 8), 8)
        self.assertEqual(config.coerce("intro", 2.5), 2.5)
        self.assertEqual(config.coerce("port", 8891.0), 8891)
        self.assertIs(config.coerce("dedupe", True), True)
        self.assertEqual(config.coerce("lang_filter", ["en", "tl"]), ["en", "tl"])
        self.assertEqual(config.coerce("folders", [{"path": "/x"}]), [{"path": "/x"}])

    def test_rejects_wrong_types_and_ranges(self):
        for key, bad in (("intro", "5"), ("intro", True), ("intro", -1), ("port", "8890"), ("port", 0),
                         ("port", 80.5), ("volume", 500), ("dedupe", 1), ("lang", 3), ("lang_filter", "en"),
                         ("lang_filter", [1]), ("folders", ["/x"])):
            with self.subTest(key=key, value=bad), self.assertRaises(ValueError):
                config.coerce(key, bad)

    def test_load_drops_a_bad_saved_value_to_its_default(self):
        config.CFG_DIR.mkdir(parents=True)
        config.CFG_FILE.write_text('{"intro": "soon", "port": 9000, "volume": 70, "token": "abc"}')
        cfg = config.load()
        self.assertEqual(cfg["intro"], config.DEFAULTS["intro"])
        self.assertEqual((cfg["port"], cfg["volume"], cfg["token"]), (9000, 70, "abc"))

    def test_load_survives_a_non_object_file(self):
        config.CFG_DIR.mkdir(parents=True)
        config.CFG_FILE.write_text("[1, 2]")
        self.assertEqual(config.load()["intro"], config.DEFAULTS["intro"])

    def test_config_action_rejects_before_saving(self):
        app = server.App(self.cfg)
        with self.assertRaises(ValueError):
            app.act("config", {"intro": "x"})
        self.assertEqual(self.cfg["intro"], 0)
        self.assertEqual(app.act("config", {"intro": 7, "token": "stolen"}), {"ok": True})
        self.assertEqual((self.cfg["intro"], self.cfg["token"]), (7, "t"))   # token is not editable


class JobClaims(Isolated):
    def test_claim_is_exclusive_under_contention(self):
        app = server.App(self.cfg)
        wins, go = [], threading.Barrier(8)

        def race():
            go.wait()
            if app._claim(app.timing, "running"):
                wins.append(1)
        threads = [threading.Thread(target=race) for _ in range(8)]
        for t in threads: t.start()
        for t in threads: t.join()
        self.assertEqual(len(wins), 1)

    def test_lyrics_time_busy_while_the_availability_check_runs(self):
        app = server.App(self.cfg)
        song = self.song()
        checking, release = threading.Event(), threading.Event()

        def slow_available(cfg):
            checking.set(); release.wait(2); return False
        old = (server.library.get, server.whisper.available)
        server.library.get, server.whisper.available = (lambda song_id=None, number=None: song), slow_available
        try:
            first = []
            t = threading.Thread(target=lambda: first.append(app.lyrics_time({"id": 1})))
            t.start()
            self.assertTrue(checking.wait(2))
            self.assertEqual(app.lyrics_time({"id": 1}), {"ok": False, "error": "busy"})
            release.set(); t.join()
        finally:
            server.library.get, server.whisper.available = old
        self.assertEqual(first, [{"ok": False, "error": "unavailable"}])
        self.assertFalse(app.timing["running"])   # released again: the next try is not stuck on busy

    def test_a_crash_in_the_availability_check_releases_the_claim(self):
        app = server.App(self.cfg)
        song = self.song()

        def broken(cfg):
            raise PermissionError("venv unreadable")
        old = (server.library.get, server.whisper.available)
        server.library.get, server.whisper.available = (lambda song_id=None, number=None: song), broken
        try:
            app.timing.update(id=99, error="old failure", result="timed")
            with self.assertRaises(PermissionError):
                app.lyrics_time({"id": 1})
            self.assertFalse(app.timing["running"])
            self.assertEqual((app.timing["id"], app.timing["error"], app.timing["result"]), (1, "", ""))
            server.whisper.available = lambda cfg: False
            self.assertEqual(app.lyrics_time({"id": 1}), {"ok": False, "error": "unavailable"})   # not "busy"
        finally:
            server.library.get, server.whisper.available = old

    def test_a_crash_while_planning_the_import_releases_the_claim(self):
        app = server.App(self.cfg)
        from kuraoke_kami import importer   # inbox_import imports it lazily: patch the module itself
        real = importer.plan
        importer.plan = lambda path: (_ for _ in ()).throw(RuntimeError("bad inbox"))
        try:
            with self.assertRaises(RuntimeError):
                app.inbox_import({"names": ["x"]})
            self.assertFalse(app.scan["importing"])
            importer.plan = lambda path: (_ for _ in ()).throw(FileNotFoundError("gone"))
            self.assertEqual(app.inbox_import({"names": ["x"]})["ok"], False)
            self.assertFalse(app.scan["importing"])
        finally:
            importer.plan = real


class EngineLoadWait(Isolated):
    def test_state_answers_while_mpv_opens_the_file(self):
        e = engine.Engine(self.cfg)
        e.reserve(self.song())
        self.assertTrue(self.wait_for(lambda: len(e.mpv.cmds) >= 2 and e.mpv.cmds[-1][0] == "loadfile"))
        t0 = time.monotonic()
        s = e.state()   # used to wait for the whole load: the lock was held across it
        self.assertLess(time.monotonic() - t0, 0.15)
        self.assertEqual(s["phase"], "intro")
        e.mpv.ready.set()
        self.assertTrue(self.wait_for(lambda: e.phase == "playing"))
        self.assertIs(e.mpv.props["pause"], False)

    def test_skip_during_the_load_never_starts_the_old_song(self):
        e = engine.Engine(self.cfg)
        e.reserve(self.song())
        self.assertTrue(self.wait_for(lambda: any(c[0] == "loadfile" for c in e.mpv.cmds)))
        e.next()   # queue empty: back to idle
        e.mpv.ready.set()
        time.sleep(0.3)
        self.assertEqual(e.phase, "idle")
        self.assertNotEqual(e.mpv.props.get("pause"), False)

    def test_a_file_that_never_opens_fails_after_the_timeout(self):
        engine.LOAD_TIMEOUT = 0.3
        e = engine.Engine(self.cfg)
        e.reserve(self.song())
        self.assertTrue(self.wait_for(lambda: e.phase == "error", secs=3))
        self.assertIn("could not open", e.error)


class EngineSmall(Isolated):
    def test_sync_reports_whether_it_applied(self):
        e = engine.Engine(self.cfg)
        self.assertFalse(e.set_sync(delta=0.5))   # no song: nothing applied
        e.song = self.song()
        self.assertTrue(e.set_sync(delta=0.5))
        self.assertEqual(e.lyric_offset, 0.5)
        app = server.App(self.cfg)
        self.assertEqual(app.act("sync", {"delta": 1}), {"ok": False, "offset": None})

    def test_reserve_at_puts_a_song_back_in_its_slot(self):
        e = engine.Engine(self.cfg)
        e.phase = "playing"   # keep reserve from starting the first song
        for n in (1, 2, 3):
            e.reserve(self.song(n))
        e.reserve(self.song(9), at=1)
        self.assertEqual([q["song"]["id"] for q in e.queue], [1, 9, 2, 3])
        e.reserve(self.song(8), at=99)
        self.assertEqual(e.queue[-1]["song"]["id"], 8)


if __name__ == "__main__":
    unittest.main()


class AppWindow(Isolated):
    """The window is a browser app of its own: picked browser, its profile, its host name."""

    def test_default_browser_used_when_chromium_family(self):
        from kuraoke_kami import window
        orig = (window._ask, window._exec_of)
        try:
            window._ask = lambda cmd: "helium.desktop" if cmd[0] == "omarchy-cmd-default-browser" else ""
            window._exec_of = lambda desk: "/usr/bin/helium-browser"
            self.assertEqual(window._default_browser(), "/usr/bin/helium-browser")
            window._exec_of = lambda desk: "/usr/bin/brave-origin"   # first-run page first: never picked
            self.assertIsNone(window._default_browser())
            window._exec_of = lambda desk: "/usr/bin/firefox"
            self.assertIsNone(window._default_browser())
        finally:
            window._ask, window._exec_of = orig

    def test_window_args_use_own_profile_and_host(self):
        from kuraoke_kami import window
        a = window.args(18897)
        self.assertIn(f"--user-data-dir={window.PROFILE}", a)
        self.assertIn("--app=http://kuraoke-kami.localhost:18897/?display=1", a)
        self.assertEqual(window.APP_ID, "chrome-kuraoke-kami.localhost__-Default")
        desktop = (ROOT / "kuraoke-kami.desktop").read_text()
        self.assertIn(f"StartupWMClass={window.APP_ID}", desktop)

    def test_server_accepts_the_window_host_only(self):
        import http.client
        app, httpd = server.serve(dict(self.cfg, port=18897))
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        try:
            def status(host):
                c = http.client.HTTPConnection("127.0.0.1", 18897, timeout=3)
                c.request("GET", "/", headers={"Host": host})
                r = c.getresponse(); r.read(); c.close()
                return r.status
            self.assertEqual(status("kuraoke-kami.localhost:18897"), 200)
            self.assertEqual(status("127.0.0.1:18897"), 200)
            self.assertEqual(status("evil.localhost:18897"), 403)
            self.assertEqual(status("example.com"), 403)
        finally:
            httpd.shutdown(); httpd.server_close(); app.engine.mpv.close()
