#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantMap>

// Health check: `kurakami --doctor`, or Settings -> Diagnostics. Says what is
// wrong and how to fix it: the tools songs need, the song book, speech
// recognition and the last errors in the log. Works with the app closed.
// Runs a few tools and reads the song book: call it off the GUI thread.
namespace Doctor {

// ok: all is well. Otherwise warn tells a warning (something optional or
// worth a look) from a failure (something songs need).
struct Check {
    QString name;
    bool ok;
    QString detail;
    bool warn = false;
};

// engineState: phase, song, error and ready of the running engine, or empty
// when run from the command line (then there is no engine row).
QList<Check> checks(const QJsonObject &cfg, const QVariantMap &engineState = {});
// The text --doctor prints: one row per check, the last errors, the log's path.
QString report(const QJsonObject &cfg, const QVariantMap &engineState = {});

} // namespace Doctor
