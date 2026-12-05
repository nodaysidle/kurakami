<div align="center">
  <img src="share/kurakami.svg" width="144" alt="Kurakami icon">
  <h1>Kurakami</h1>
  <p><strong>An offline home karaoke machine, native to Omarchy.</strong></p>
  <p>Type a song number, press Enter, sing. Big word-by-word lyrics, your own files, nothing leaves your machine.</p>
</div>

<p align="center"><img src="docs/screenshots/lyrics.png" alt="Lyrics filling word by word, the next line below, the progress strip and controls at the bottom"></p>

Kurakami is the Omarchy-native version of Kuraoke Kami: one C++ and Qt Quick program instead of a Python server and a
browser window. It follows the Omarchy theme (light or dark, switching live) and is driven from the keyboard. `mpv`
plays, `fluidsynth` renders MIDI and `ffmpeg` mixes the melody and chorus stems. The only network calls are the lyrics
lookups you ask for.

It reads and writes the same song book, settings and lyrics as Kuraoke Kami, so song numbers and sync offsets carry
over. Don't run both at once: they share `config.json` and `library.db`, and the last one to write wins.

The full walkthrough is the **[user guide](USERGUIDE.md)**.

## On screen

<table>
  <tr>
    <td width="50%" align="center"><img src="docs/screenshots/idle.png" alt="Idle screen: song number 10008 typed, its title and artist under it, highlighted in the song book on the right"><br><sub>Type a number: the song shows and the book jumps to it</sub></td>
    <td width="50%" align="center"><img src="docs/screenshots/intro.png" alt="Intro: song number, title, artist and a countdown"><br><sub>Intro with countdown</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/songbook.png" alt="Song book sheet with search, language chips, the Missing lyrics filter and a lyrics badge per song"><br><sub>Song book (<code>/</code>): search, filters, lyrics badges</sub></td>
    <td align="center"><img src="docs/screenshots/find-lyrics.png" alt="Find lyrics dialog with artist, title, Search and speech recognition"><br><sub>Find lyrics (<code>L</code>)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/sync.png" alt="Tap to sync: one lyric line large, the next under it, the keys to choose a line"><br><sub>Tap to sync (<code>T</code>)</sub></td>
    <td align="center"><img src="docs/screenshots/settings.png" alt="Settings sheet: language, intro length, song folders, import"><br><sub>Settings (<code>S</code>)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/video.png" alt="A video song playing with its lyrics on a dark band over the picture"><br><sub>Video songs play in step with the lyrics</sub></td>
    <td align="center"><img src="docs/screenshots/lyrics-light.png" alt="The lyrics screen in a light Omarchy theme"><br><sub>Follows the Omarchy theme, light or dark</sub></td>
  </tr>
</table>

| Screen | What it does |
|---|---|
| **Idle** | A big number box. While you type, the matching song (title, artist, lyrics badge) appears under it and the song book beside it jumps to it; **Enter** reserves it. Click a song in the book to sing it. |
| **Intro** | Song number, title, artist and a countdown. Warns when the song has no lyrics (press `L`) or doubtful ones (press `T`). **Space** skips it. |
| **Lyrics** | Two lines in the middle, the sung words filling in the theme's colour, count-in dots before the first line and after long breaks. Bottom strip: progress, elapsed and remaining time, restart, pause, next. Key, tempo, melody and chorus show top right when not at their default. Video plays behind the lyrics; CD+G is drawn from its graphics. |
| **Song book** (`/`) | Search by number, title or artist; language chips; **Missing lyrics (N)**; a lyrics badge per song. `↑` `↓` choose, `Enter` adds to the queue, `Shift+Enter` sings next, `L` finds lyrics. |
| **Find lyrics** (`L`) | Editable artist and title, ranked lrclib.net matches (timed or plain, length, first lines). Pick one and it is saved and shown at once. Below: **Time with speech recognition**. |
| **Tap to sync** (`T`) | One lyric line, big. `←` `→` choose it, `T` or `Enter` the moment it is sung, `Esc` cancels. |
| **Queue** (`Q`) | Move to top, remove, clear; `U` undoes a remove or a clear. |
| **Settings** (`S`) | Language (English or Tagalog), intro length, hide duplicates; song folders with their start numbers, rescan; import from the inbox; SoundFont; diagnostics; rebuild the song book; quit. |
| **Error** | The reason and "Skipping in 5 s", then the queue moves on. |

## Keyboard

| Key | Action | Key | Action |
|---|---|---|---|
| `0-9` `Enter` | reserve by number (`Backspace` deletes, `Esc` clears) | `+` / `-` | key up / down (±12 semitones) |
| `Space` | pause / skip the intro | `[` / `]` | tempo slower / faster (50–150 %) |
| `N` / `R` | next song / restart | `M` / `C` | melody / chorus on or off |
| `T` | tap to sync the lyrics | `,` / `.` | lyrics earlier / later (0.25 s) |
| `L` | find lyrics | `<` / `>` | lyrics earlier / later (2 s) |
| `/` or `Tab` | song book | `↑` / `↓` | volume |
| `Q` / `S` | queue / settings | `F` | fullscreen |
| `U` | undo | `H` / `Esc` | keyboard shortcuts / close |

Key and tempo reset for every song. Melody, chorus and volume are remembered. Lyric offsets are saved in the song's
`.lrc`.

## Install

Needs Qt 6 (Quick, Quick Controls, Svg, Multimedia with its FFmpeg backend, Sql, Network, DBus) and CMake to build, and `mpv`, `ffmpeg` and, for
MIDI and KAR, `fluidsynth` with a SoundFont to play:

```bash
sudo pacman -S --needed cmake qt6-base qt6-declarative qt6-svg qt6-multimedia qt6-multimedia-ffmpeg \
  mpv ffmpeg fluidsynth soundfont-fluid
git clone https://github.com/nodaysidle/kurakami.git
cd kurakami
bin/build
cmake --install build --prefix ~/.local
```

This installs `~/.local/bin/kurakami`, the desktop entry and the icon, so **Kurakami** shows in the app launcher
(`Super + Space`). To have it in the Omarchy menu under **Apps** too, add this to
`~/.config/omarchy/extensions/omarchy-menu.jsonc`:

```jsonc
"apps.kurakami": {
  "icon": "󰍬",
  "label": "Kurakami",
  "description": "Offline home karaoke, native",
  "aliases": ["kurakami", "karaoke", "sing", "videoke"],
  "action": "uwsm-app -- gtk-launch kurakami.desktop"
},
```

Optional, for timing lyrics from the audio: `kurakami --setup-whisper` (about 1 GB, once).

**First run:** open Kurakami, press `S`, add a song folder with a start number (for example `10000`) and press
**Add folder & scan**. Type a song number and press Enter. Opening Kurakami again while it runs brings the open window
forward.

## From the terminal

```text
kurakami --doctor          tools, SoundFont, speech recognition, song book, lyrics counts, recent errors
kurakami --logs            the last 80 lines of the log
kurakami --scan            index new and changed songs in the song folders
kurakami import [inbox]    move downloaded songs into the song book (default ~/Downloads); try --dry-run first
kurakami fetch-lrc [dir]   look up timed lyrics for songs that have none
kurakami --setup-whisper   install speech recognition for lyrics timing
```

`kurakami --help` lists every option. These work with the app closed; an open app notices new songs in its folders by
itself within a few seconds.

## Adding songs

Three ways, same rules:

- **In the app:** **Settings → Import → Check inbox** lists the songs in the inbox folder (`~/Downloads` by default),
  ticked, with their cleaned names. **Import selected** moves them into the song book.
- **`kurakami import`** in a terminal.
- **Drop files** into a song folder. The app sees them within a few seconds.

The importer cleans names to `Artist - Title.ext`: it drops "(Official Video)", yt-dlp video ids, `- Topic` and ALL CAPS,
turns `_` into spaces, and understands YouTube-style titles such as `Artist 'Title'`, `Artist "Title"` and
`Artist | Title`. With no artist in the name it reads the file's tags. CD+G and audio pairs and Clone Hero folders stay
together. It fetches timed lyrics from [lrclib.net](https://lrclib.net), never overwrites, and skips songs already in the
book.

**Song numbers are stable.** Each folder counts from its own start number (`10000`, `20000`…). Rescans keep numbers, and
a renamed file keeps its number and its lyric timing.

## Lyrics

| Badge | Meaning |
|---|---|
| **Word-timed lyrics** | `.lrc` with a time for every word |
| **Line-timed lyrics** | `.lrc` timed per line; the words are spread across the line |
| **Lyrics may be out of sync** | they run past the end of the song, stop before its middle, or were untimed: likely another cut |
| **No lyrics** | nothing found yet |
| no badge | MIDI, KAR and Clone Hero lyrics inside the file, or CD+G graphics |

**Find lyrics (`L`)** asks lrclib for the artist, title and length, then artist and title, then free text, then the title
alone. Timed lyrics rank first, then the closest length. The pick is written as `Artist - Title.lrc` next to the song (an
existing one is kept once as `.lrc.bak`) and a playing song reloads it.

**Tap to sync (`T`)**: choose a line, press `T` when it is sung, trim with `,` `.` `<` `>`. The offset is saved in the
`.lrc` as the standard `[offset:]` tag, so it survives renames and moves. MIDI, KAR, Clone Hero and CD+G songs keep it
in the settings.

**Speech recognition** listens to the song on this machine
([faster-whisper](https://github.com/SYSTRAN/faster-whisper), "small" model) and writes word-timed lyrics: every known
word gets the time it is heard, and with no words known it writes down what is sung.

## Song formats

| Type | Files | Lyrics |
|---|---|---|
| Audio | `.mp3` `.flac` `.ogg` `.m4a` `.opus` `.wav` | `Artist - Title.lrc` next to it |
| Video | `.mp4` `.mkv` `.webm` `.m4v` | burned in, or a `.lrc`; a second audio track is the guide vocal |
| MIDI / KAR | `.mid` `.midi` `.kar` | lyric or KAR text events, per word |
| CD+G | `.cdg` with a same-name audio file | drawn from the CD+G graphics |
| Clone Hero | a folder with `song.ini`, `notes.mid` or `notes.chart`, and audio | `PART VOCALS` |

**Melody and chorus** are real, separate tracks switched live: Clone Hero `vocals.*` and `harmony*` or `backing*`, MIDI
tracks named *melody* or *vocal* and *chorus* or *backing*, a video's second audio track. MIDI is rendered once per song
with `fluidsynth` into stems (cached), key shifting uses `rubberband`, and tempo keeps the pitch.

## Where things live

| What | Where |
|---|---|
| Your songs, their `.lrc` lyrics and offsets | your song folders |
| Settings | `~/.config/kuraoke-kami/config.json` |
| Song book (numbers) | `~/.local/share/kuraoke-kami/library.db` |
| Speech recognition | `~/.local/share/kuraoke-kami/whisper` |
| Rendered MIDI and stems | `~/.cache/kuraoke-kami/` (safe to delete) |
| Log | `~/.local/state/kuraoke-kami/kuraoke.log` (`mpv.log` beside it) |

The folders keep the `kuraoke-kami` name so Kurakami and Kuraoke Kami share one song book.

## Building and testing

```bash
bin/build          # CMake, Release, into build/
bin/test           # builds, then runs every QtTest suite offscreen
```

| Layer | Technology |
|---|---|
| Window | Qt Quick and Quick Controls (Material), themed from the Omarchy theme; English and Tagalog catalogs |
| Song book | SQLite through Qt Sql, folder watching with `QFileSystemWatcher`, rename-stable numbers |
| Playback | `mpv` over its JSON IPC socket; video drawn by Qt Multimedia and kept in step with mpv's clock |
| MIDI and stems | own SMF reader and writer, `fluidsynth`, `ffmpeg` |
| Lyrics | LRC (line or word, `[offset:]`), MIDI and KAR events, Clone Hero `PART VOCALS` and `.chart`, CD+G decoder |
| Lookups | lrclib.net through Qt Network; speech recognition as a separate Python helper in its own venv |

The tests cover the parsers, numbering and renames, lyrics status and offsets, lrclib, the importer, the alignment, the
CD+G decoder, the engine against a fake mpv, real playback with mpv, ffmpeg and fluidsynth, and the window driven by its
keys. None needs the network.

## Known limits

- The scan reads artist and title from file and folder names; tags are read only by the importer.
- `.mpg` and `.avi` are not scanned. Convert: `ffmpeg -i in.mpg -c:v libx264 -pix_fmt yuv420p -c:a aac out.mp4`.
- `.sng` files and zipped CD+G are not read; unpack them first.
- Line-timed LRC spreads each line's words evenly; word-timed LRC and MIDI are exact.
- CD+G fine-scroll offsets are ignored; whole-tile scrolls work.

## Privacy

No accounts, no telemetry. The only network calls are the lyrics lookups (import, `fetch-lrc`, **Find lyrics**), which
send artist, title and length to lrclib.net. Speech recognition runs on this machine; its setup downloads the model once.
Use it for songs you own.

## License

[MIT](LICENSE). The songs and lyrics you add are yours and stay on your machine.
