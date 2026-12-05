---
name: kurakami-debugging
description: Use when debugging, reproducing or testing Kurakami (the native Qt app): reading logs, the doctor, an isolated instance on a temp XDG home or a copy of the real library, screenshots with omarchy agent look, or the window test.
---

# Debugging Kurakami

- Logs: `build/kurakami --logs`, or `~/.local/state/kuraoke-kami/kuraoke.log` (QML warnings and errors land there too).
  mpv writes `mpv.log` beside it. `build/kurakami --doctor` checks tools, SoundFont, speech recognition, the song book,
  lyrics counts and the last errors, with the app closed.
- Isolated instance: export `XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME` pointing into a temp dir and
  `KURAOKE_MPV_OPTS=--ao=null`. For the real library, copy `~/.config/kuraoke-kami/config.json` and
  `~/.local/share/kuraoke-kami/library.db` into that temp tree; never touch the originals. `build/kurakami --scan` then
  indexes the copy's folders.
- See the window: `omarchy agent look app --keys "1 0 0 0 6 Return" --after 10 --out shot.png -- build/kurakami`, with
  the XDG variables exported (not `env ... build/kurakami`: the tool needs the binary itself to press keys). `--after` is
  whole seconds. `--theme catppuccin-latte` and `--language ar` (right to left) check the look; `--language tl` shows the
  Tagalog catalog. Keys go through the window's Shortcuts by their `sequence` text, so text fields cannot be typed into.
- Under the look tool the app skips the single-instance handover (`<runtime dir>/kurakami.sock`); launched any other way,
  a second `kurakami` only brings the user's open window forward and exits.
- The window test (`tests/app_tests.cpp`, `windowLoadsAndAnswersTheKeyboard`) loads `Main.qml` offscreen on a temp XDG
  home and sends real key events: use it for focus and keyboard bugs. Run one suite with
  `QT_QPA_PLATFORM=offscreen build/app_tests`.
- Qt Quick traps met here: a modal Popup blocks window Shortcuts (sheets are `modal: false; dim: true`); sheets take
  their layer and focus on `aboutToShow`, not `onOpened`; inside a type with its own `engine` property, `engine` means
  that property (StageView passes `stage.karaoke`).
