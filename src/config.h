#pragma once

#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QJsonValue>
#include <QSet>
#include <QString>
#include <optional>

// Preferences: one JSON file (Paths::configFile()), the same one the Python app
// reads. Keys this app doesn't use (the Python app's port and token) are kept
// as they are, so both can run from one config.
namespace Config {
QJsonObject defaults();
// The keys the Settings sheet may change.
QSet<QString> editable();
// `value` checked against the type of defaults()[key] (and its range): the
// value to store, or nothing with a reason in `error`. A bool is never a number.
std::optional<QJsonValue> coerce(const QString &key, const QJsonValue &value, QString *error = nullptr);
// Defaults, overlaid with every saved value that passes coerce(); a bad saved
// value falls back to its default, an unreadable file to all of them.
QJsonObject load();
// Atomic (QSaveFile). False with a reason when it could not be written.
bool save(const QJsonObject &cfg, QString *error = nullptr);
// A scan renamed songs (old path, new path): their offsets in cfg (songs
// without an .lrc keep theirs there) go with them. True when any moved.
bool moveOffsets(QJsonObject &cfg, const QList<QPair<QString, QString>> &renamed);
}
