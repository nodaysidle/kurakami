#pragma once

#include <QStringList>

// One rotating log file (Paths::logFile(), 500 KB, two old copies), in the
// Python app's format: "2026-12-05 14:23:01,123 ERROR message".
namespace Log {
// Routes qInfo (INFO), qWarning (WARNING) and qCritical/qFatal (ERROR) to the
// file as well as stderr. qDebug goes to stderr only.
void setup();
// The last `n` lines; with onlyErrors, ERROR lines and the lines that follow
// them up to the next timestamped line.
QStringList tail(int n = 40, bool onlyErrors = false);
}
