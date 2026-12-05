# AGENTS.md: Kurakami

The Omarchy-native Kuraoke Kami: C++17, Qt Quick, CMake, one binary (`kurakami`). `main` holds the older Python and web
app; its data folders are the same (`~/.config/kuraoke-kami`, `~/.local/share/kuraoke-kami/library.db`), so the two share
one song book.

Debugging starts with `build/kurakami --doctor` (tools, SoundFont, speech recognition, song book, lyrics counts, recent
errors; works with the app closed), then `build/kurakami --logs`. Do not ask the user to reopen or reproduce first.

- Build and test: `bin/build`, `bin/test` (every QtTest suite, offscreen). Run a CLI command only after a build that
  succeeded (`bin/build && build/kurakami --doctor`): an old binary ignores the arguments and opens the window.
- Never kill by process name (`pkill kurakami`, `pkill mpv`, `pkill -f kuraoke`): that kills the user's own app and its
  mpv. Kill only a PID you started.
- Never run the app on the user's data: set `XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME` to a temp dir
  and `KURAOKE_MPV_OPTS=--ao=null`. Copy the real `config.json` and `library.db` there to test on the real library. Skill
  `kurakami-debugging`.
- Look at the window with `omarchy agent look app [--keys ...] [--theme ...] [--language ...] -- build/kurakami`, never by
  launching it: a second instance hands over to the user's open window. `--keys` presses the window's Shortcuts by their
  `sequence` text (`/`, not `slash`) and cannot type into a text field; the window test in `tests/app_tests.cpp` sends real
  keys.
- Lyrics, offsets, scanning, the importer, whisper: skill `kurakami-lyrics-internals`.
- Every `qsTr` string needs an entry in `src/i18n/en.json` and `src/i18n/tl.json`; `app_tests` fails otherwise.
