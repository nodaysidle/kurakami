# AGENTS.md: Kuraoke Kami

Debugging starts with `bin/kuraoke-kami --doctor` (environment, song book, lyrics counts, recent errors; works with the app closed), then `bin/kuraoke-kami --logs`. Do not ask the user to reopen or reproduce first.

- Tests: `python3 -m unittest discover -s tests` and `node tests/test_lyricpage.js`. Keep the repo-root `package.json` (`"type": "commonjs"`): a `package.json` higher up (`~/dev/package.json`, `"type": "module"`) otherwise makes Node treat `tests/*.js` as ESM and `require` fails.
- Never `pkill -f kuraoke` / `pkill mpv`, and never kill by process name: that also kills the user's running app. Check `ss -ltn | grep :8890` before every test; start test servers with `& echo $!` and kill exactly that PID (test ports 188xx, never 8890).
- Reproduce on an isolated instance, never on the user's: skill `kuraoke-debugging`.
- Lyrics, offsets, importer, whisper: skill `kuraoke-lyrics-internals`.
