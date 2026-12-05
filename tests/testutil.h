#pragma once

// Helpers shared by the test programs.

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QTemporaryDir>
#include <QtGlobal>

namespace testutil {

inline bool writeFile(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

inline QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Points every XDG folder (and so every Paths:: location) into a fresh temp
// directory for the life of the object, so no test reads or writes the user's
// real song book, config or log.
class IsolatedHome {
public:
    IsolatedHome() {
        for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
            m_saved.append(qgetenv(name));
            const QString path = m_dir.path() + "/" + QString::fromLatin1(name).toLower();
            QDir().mkpath(path);
            qputenv(name, path.toUtf8());
        }
    }
    ~IsolatedHome() {
        int i = 0;
        for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
            if (m_saved[i].isNull()) qunsetenv(name); else qputenv(name, m_saved[i]);
            ++i;
        }
    }
    QString path() const { return m_dir.path(); }

private:
    QTemporaryDir m_dir;
    QList<QByteArray> m_saved;
};

} // namespace testutil
