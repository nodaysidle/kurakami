---
name: kuraoke-debugging
description: Use when debugging, reproducing or testing Kuraoke Kami against a running server: reading logs, calling /api/doctor or /api/state, starting an isolated test instance, headless screenshots, or closing windows with hyprctl.
---

# Debugging Kuraoke Kami

- Logs: `bin/kuraoke-kami --logs` or `~/.local/state/kuraoke-kami/kuraoke.log` (tracebacks; browser errors are `ERROR browser: ...`). mpv writes `mpv.log` beside it.
- With the app running: `GET /api/doctor`, `GET /api/state` with header `X-Token` from `~/.config/kuraoke-kami/config.json`. The server binds `127.0.0.1` only and `/` answers loopback clients only, so nothing outside this machine can connect.
- Reproduce on an isolated instance, never on the user's: set `XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME` to a temp dir, `KURAOKE_MPV_OPTS=--ao=null`, write a config with another `port` (see the test-port rule in AGENTS.md), run `bin/kuraoke-kami --no-ui`. `python3 tests/fixtures.py DIR` builds a demo song of every format.
- The server quits about 3 s after the display window closes (the page sends a beacon) and after 120 s without display polls, but never if no display was ever seen (`--no-ui`). Headless screenshots therefore end the server unless something keeps polling `/api/state?d=1`.
- Hyprland here uses the Lua dispatch API: `hyprctl dispatch 'hl.dsp.window.close({ window = "address:0x.." })'`. The old `dispatch exec [rule] cmd` syntax fails.
