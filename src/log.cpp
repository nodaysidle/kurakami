#include "log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>
#include <cstdio>

#include "paths.h"

namespace {
QMutex logLock;
QtMessageHandler previous = nullptr;
constexpr qint64 MaxBytes = 500000;
constexpr int Backups = 2;

void rotate(const QString &path) {
    for (int i = Backups; i >= 1; --i) {
        const QString from = i == 1 ? path : path + "." + QString::number(i - 1);
        const QString to = path + "." + QString::number(i);
        QFile::remove(to);
        QFile::rename(from, to);
    }
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (previous)
        previous(type, context, message);
    const char *level = nullptr;
    switch (type) {
    case QtInfoMsg: level = "INFO"; break;
    case QtWarningMsg: level = "WARNING"; break;
    case QtCriticalMsg:
    case QtFatalMsg: level = "ERROR"; break;
    default: return;
    }
    const QString line = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss,zzz") + " " + level + " " + message + "\n";
    QMutexLocker locker(&logLock);
    const QString path = Paths::logFile();
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFileInfo(path).size() + line.size() > MaxBytes)
        rotate(path);
    QFile file(path);
    if (file.open(QIODevice::Append))
        file.write(line.toUtf8());
}
}

namespace Log {

void setup() {
    if (!previous)
        previous = qInstallMessageHandler(handler);
}

QStringList tail(int n, bool onlyErrors) {
    QFile file(Paths::logFile());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    for (QString &line : lines)
        if (line.endsWith('\r')) line.chop(1);
    if (onlyErrors) { // ERROR lines and the traceback lines after them
        QStringList keep;
        bool on = false;
        static const QRegularExpression digits("^\\d{4}");
        for (const QString &line : lines) {
            on = line.left(40).contains(" ERROR ") || (on && !digits.match(line).hasMatch());
            if (on)
                keep.append(line);
        }
        lines = keep;
    }
    return lines.mid(qMax(0, int(lines.size()) - n));
}

} // namespace Log
