---
name: kuraoke-lyrics-internals
description: Use when changing Kuraoke Kami's lyrics handling, offsets, song scanning or identity, the importer (karaokeimp / Settings Import), or the optional whisper word-timing.
---

# Lyrics, offsets, import and whisper

- Startup: `server.serve()` runs `app.migrate_offsets()` (offsets saved in `config["offsets"]` are written into the matching `.lrc` as the standard `[offset:]` tag, then dropped from the config; entries without an `.lrc` stay as the fallback), then `app.start_scan()`. A watcher thread compares folder mtimes every 10 s and rescans; `karaokeimp` / `karaokelrc` also POST `/api/scan` to an open app. A song added by hand appears without pressing Scan.
- `library.lyrics_status()` returns `word | line | suspect | embedded | cdg | none`; `GET /api/songs?missing=1` keeps `none` + `suspect`. `karaokedoctor` and `library.facets()["missing"]` report the same two.
- In-app lyrics: `POST /api/lyrics_search {id, artist?, title?}` returns ranked lrclib candidates (full lyrics stay in the server's memory). `POST /api/lyrics_save {id, idx}` writes `<song>.lrc` (keeping one `.lrc.bak`) and reloads a playing song. `POST /api/sync_line {line}` sets the offset from mpv's `time-pos`; `POST /api/sync {delta|value}` nudges it.
- Offsets live in the `.lrc` `[offset:N]` line (N = -ms, LRC convention: positive shows lyrics earlier). `config["offsets"]` is only the fallback for MIDI / KAR / Chorus / CDG, and `scan(renamed=...)` moves those entries when a file is renamed.
- Song identity: `scan()` matches a renamed file to its old row by identical (size, mtime), else by the same normalised name + kind, and keeps its number and id. A rewritten file (not a pure rename) gets a new number.
- Importer: `kuraoke_kami/importer.py` (`plan`, `import_groups`, `ensure_folder`, `notify_running_app`, `default_dest`) backs both `karaokeimp` and the in-app Import (`Settings -> Import`: `GET /api/inbox`, `POST /api/inbox_import {names}`). It never overwrites and skips songs already in the book.
- Speech recognition is optional and lives outside the app: `tools/setup_whisper.sh` makes a venv in `~/.local/share/kuraoke-kami/whisper` (or `whisper_python` in the config); `kuraoke_kami/whisper.py` runs `tools/whisper_words.py` there as a subprocess and `align.py` (stdlib) turns the transcript into word-timed LRC. Never import faster-whisper in the app. `POST /api/lyrics_time {id, lang}` runs in the background; progress is `timing` in `/api/state`, availability is `whisper`.
