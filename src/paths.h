#pragma once

#include <QString>

// Where Kurakami keeps its files: the same folders the Python Kuraoke Kami
// used (~/.config/kuraoke-kami, ~/.local/share/kuraoke-kami, ...), so the song
// book, its numbers and the settings carry over. Each call reads the XDG
// variables again, so tests can point them at a temp directory.
namespace Paths {
QString configDir();
QString dataDir();
QString cacheDir();
QString stateDir();
QString configFile();   // configDir()/config.json
QString dbFile();       // dataDir()/library.db
QString logFile();      // stateDir()/kuraoke.log
QString languageFile(); // configDir()/language: the in-app language the Translator follows
// "~" and "~/x" -> the home folder (Python's expanduser); anything else unchanged.
QString expandUser(const QString &path);
}
