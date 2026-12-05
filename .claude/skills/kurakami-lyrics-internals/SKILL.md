---
name: kurakami-lyrics-internals
description: Use when changing Kurakami's lyrics handling, offsets, song scanning or identity, the importer (kurakami import / Settings Import), lrclib lookups, or the optional whisper word-timing.
---

# Lyrics, offsets, import and whisper

- Startup: `Backend` runs `migrateOffsets()` (offsets in `config["offsets"]` are written into the matching `.lrc` as the
  standard `[offset:]` tag and dropped from the config; entries without an `.lrc` stay as the fallback), then a scan.
  A `QFileSystemWatcher` on every song folder rescans 3 s after a change, so songs dropped in by hand or by
  `kurakami import` appear without pressing Scan.
- `Library::lyricsStatus()` returns `word | line | suspect | embedded | cdg | none`; the Missing lyrics filter and the
  doctor count `none` and `suspect`. `Library::refresh(path)` re-reads one row after its `.lrc` changed.
- In-app lyrics: `Backend::searchLyrics` asks `Lrclib::candidates` (artist + title + length, then artist + title, then
  free text, then title only) and keeps the full texts in memory; `Backend::saveLyrics` writes `<song>.lrc` through
  `writeLyrics` (one `.lrc.bak` kept), refreshes the row and reloads a playing song. `Engine::syncLine` sets the offset
  from mpv's `time-pos`; `changeSync` / `setSync` nudge it.
- Offsets live in the `.lrc` `[offset:N]` line (N = -ms, LRC convention: positive shows lyrics earlier).
  `config["offsets"]` is only the fallback for MIDI, KAR, Chorus and CD+G, and `Config::moveOffsets` moves those
  entries when `Library::scan` reports a rename.
- Song identity: `Library::scan` matches a renamed file to its old row by identical (size, mtime), else by the same
  normalised name and kind, and keeps its number and id. A rewritten file (not a pure rename) gets a new number. The
  schema and numbering are byte-compatible with the Python app on `main`; keep them so.
- Importer: `Importer::plan`, `importGroups`, `ensureFolder`, `defaultDest` back both `kurakami import` (`src/cli.cpp`)
  and Settings → Import (`Backend::checkInbox`, `importInbox`). It never overwrites and skips songs already in the book.
  Unattended lookups (`Lrclib::find`) accept only a match within 8 s by the same or nearly the same artist.
- Speech recognition stays outside the app: `kurakami --setup-whisper` runs `share/kurakami/setup-whisper`, which makes
  a venv in `~/.local/share/kuraoke-kami/whisper` (or `whisper_python` in the config). `Whisper` runs
  `whisper_words.py` there as a subprocess and `Align::align` turns its transcript into word-timed LRC. Never link or
  embed faster-whisper.
- Tests: `tests/lyrics_tests.cpp`, `library_tests.cpp`, `lrclib_tests.cpp` (fake getter, no network),
  `importer_tests.cpp`, `whisper_tests.cpp`, `align_tests.cpp`. Many expected values are golden output of the Python app.
