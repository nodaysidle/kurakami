#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVariantMap>

// Optional speech recognition: faster-whisper in its own venv (setup-whisper)
// times a song's lyrics from its audio, or transcribes a song that has none.
// The app only starts a subprocess (whisper_words.py); it never loads the
// model itself. Everything here blocks: run it off the GUI thread.
namespace Whisper {

// The venv's python: cfg["whisper_python"], else <data>/whisper/bin/python.
QString python(const QJsonObject &cfg);
// whisper_words.py / setup-whisper: beside an installed binary
// (<appdir>/../share/kurakami/), then in the XDG data folders, then in the
// source tree. Empty when none is there.
QString runner();
QString setupScript();
// True when that python imports faster_whisper (takes a few seconds).
bool available(const QJsonObject &cfg);
// The word-timestamped segments of one song ([{start, end, text, words:
// [{w, s, e}]}]); `language` gets the language heard. Throws
// std::runtime_error with the recogniser's last error line.
QJsonArray transcribe(const QJsonObject &cfg, const QString &path, const QString &lang = "auto",
                      QString *language = nullptr);
// Lyrics stored in the file's tags (some downloads carry them), or empty.
QString tagLyrics(const QString &path);

// what: "timed" (the known words, new times; share = how many were heard) or
// "transcribed" (no words known: the recogniser's own, share 1).
struct Timed {
    QString lrc;
    QString what;
    double share = 0;
};
// Word-timed lyrics for one audio/video song (a Library row: path, artist,
// title). Does not write them. Throws std::runtime_error.
Timed timeSong(const QJsonObject &cfg, const QVariantMap &song, const QString &lang = "auto");

} // namespace Whisper
