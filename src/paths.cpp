#include "paths.h"

#include <QDir>

namespace {
// $XDG_<name> when set (and absolute, as the spec asks), else ~/<fallback>;
// then the app's own folder in it.
QString base(const char *variable, const char *fallback) {
    QString root = qEnvironmentVariable(variable);
    if (root.isEmpty() || !QDir::isAbsolutePath(root))
        root = QDir::homePath() + "/" + fallback;
    return root + "/kuraoke-kami";
}
}

namespace Paths {
QString configDir() { return base("XDG_CONFIG_HOME", ".config"); }
QString dataDir() { return base("XDG_DATA_HOME", ".local/share"); }
QString cacheDir() { return base("XDG_CACHE_HOME", ".cache"); }
QString stateDir() { return base("XDG_STATE_HOME", ".local/state"); }
QString configFile() { return configDir() + "/config.json"; }
QString dbFile() { return dataDir() + "/library.db"; }
QString logFile() { return stateDir() + "/kuraoke.log"; }
QString languageFile() { return configDir() + "/language"; }
QString expandUser(const QString &path) {
    if (path == "~")
        return QDir::homePath();
    if (path.startsWith("~/"))
        return QDir::homePath() + path.mid(1);
    return path;
}
}
