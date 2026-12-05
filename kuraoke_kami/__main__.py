import atexit
import errno
import signal
import subprocess
import sys
import webbrowser

from . import config, doctor, log, window
from .server import serve


def open_ui(port):
    """Open the TV screen as an app of its own: a Chromium-family browser in app mode with its own profile.
    Its window is not part of the user's browser (own process, no extensions, its own Wayland app id
    "chrome-kuraoke-kami.localhost__-Default", which the desktop entry claims for the name and icon)."""
    browser = window.browser()
    if browser:
        subprocess.Popen([browser, *window.args(port)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         start_new_session=True)
        return
    webbrowser.open(f"http://127.0.0.1:{port}/?display=1")


def main():
    cfg = config.load()
    if "--doctor" in sys.argv:
        return print(doctor.report(cfg))
    if "--logs" in sys.argv:
        return print("\n".join(log.tail(80)) or f"(no log yet: {config.LOG_FILE})")
    log.setup()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))  # so `kill` still lets mpv and the socket be cleaned up
    try:
        app, httpd = serve(cfg)
    except OSError as e:
        if e.errno != errno.EADDRINUSE:
            raise
        print(f"Already running on port {cfg['port']}; opening the screen.")
        return open_ui(cfg["port"])
    log.log.info("started on port %s", cfg["port"])
    atexit.register(app.engine.mpv.close)
    print(f"Kuraoke Kami on http://127.0.0.1:{cfg['port']}/")
    if "--no-ui" not in sys.argv:
        open_ui(cfg["port"])
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass


main()
