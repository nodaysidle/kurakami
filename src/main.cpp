// Kurakami: a karaoke machine for the living room. Type a song's number,
// sing along to word-by-word lyrics.

#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QDir>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QSocketNotifier>
#include <QUrl>
#include <csignal>
#include <unistd.h>

#include "backend.h"
#include "cdgview.h"
#include "cli.h"
#include "log.h"
#include "paths.h"
#include "videosync.h"
#include "theme.h"
#include "translator.h"

namespace {

// Where the open Kurakami listens for a second launch.
QString instanceSocket() {
    QString run = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (run.isEmpty())
        run = QDir::tempPath();
    return run + "/kurakami.sock";
}

// One Kurakami at a time, as one mpv and one song book: a second launch asks
// the open one to come to the front, and quits. True when one was open.
bool askOpenInstance() {
    QLocalSocket socket;
    socket.connectToServer(instanceSocket());
    if (!socket.waitForConnected(500))
        return false;
    socket.write("show\n");
    socket.waitForBytesWritten(500);
    // Hyprland gives focus only on its own say-so: ask it directly. 0.57 and
    // later take a Lua dispatch (the old form fails there, exit 7); older
    // ones only the old form.
    QProcess::startDetached("sh", {"-c", "hyprctl dispatch 'hl.dsp.focus({ window = \"class:^(kurakami)$\" })' >/dev/null 2>&1"
                                         " || hyprctl dispatch focuswindow 'class:^(kurakami)$' >/dev/null 2>&1"});
    return true;
}

// SIGTERM (logout, kill), SIGINT and SIGHUP end Kurakami the ordinary way, so
// settings are saved and mpv is told to quit. The handler only writes a byte.
int signalPipe[2] = {-1, -1};

void quitOnSignals(QCoreApplication &app) {
    if (pipe(signalPipe) != 0)
        return;
    auto *notifier = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, &app);
    QObject::connect(notifier, &QSocketNotifier::activated, &app, [] {
        char byte;
        if (read(signalPipe[0], &byte, 1) == 1)
            QCoreApplication::quit();
    });
    struct sigaction action {};
    action.sa_handler = [](int) {
        const char byte = 1;
        [[maybe_unused]] const ssize_t n = write(signalPipe[1], &byte, 1);
    };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    for (int sig : {SIGTERM, SIGINT, SIGHUP})
        sigaction(sig, &action, nullptr);
}

} // namespace

int main(int argc, char *argv[]) {
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    if (Cli::handles(args)) {
        QCoreApplication app(argc, argv);
        app.setApplicationName("kurakami");
        app.setApplicationVersion(KURAKAMI_VERSION);
        return Cli::run(args).value_or(0);
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("kurakami");
    app.setApplicationVersion(KURAKAMI_VERSION);
    quitOnSignals(app);

    // Matches the window to kurakami.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("kurakami");
    app.setWindowIcon(QIcon::fromTheme("kurakami", QIcon(":/kurakami.svg")));

    QQuickStyle::setStyle("Material");

    Log::setup();
    qInfo("kurakami %s starting", qPrintable(app.applicationVersion()));

    // The app keeps its own English/Tagalog choice: the Backend writes it to
    // its language file and the Translator follows that file. The look tool
    // sets Omarchy's language instead (--language ar), so under it the
    // Translator reads Omarchy's file and the Backend leaves it alone.
    const bool look = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    // The look tool's screenshots run beside the user's own Kurakami.
    if (!look && askOpenInstance()) {
        qInfo("already open: brought it to the front");
        return 0;
    }
    Translator translator(look ? QString() : Paths::languageFile());
    app.installTranslator(&translator);

    qmlRegisterType<VideoSync>("Kurakami", 1, 0, "VideoSync");
    qmlRegisterType<CdgView>("Kurakami", 1, 0, "CdgView");
    qmlRegisterUncreatableType<Engine>("Kurakami", 1, 0, "Engine", "the app's one engine is `engine`");
    qmlRegisterUncreatableType<SongList>("Kurakami", 1, 0, "SongList", "lists come from `backend`");

    Theme theme;
    Backend backend(look ? QString() : Paths::languageFile());
    backend.engine()->start();
    // mpv stops with the window, not after it.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, [&backend] { backend.engine()->quit(); });

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("engine", backend.engine());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    QLocalServer instance;
    if (!look) {
        QLocalServer::removeServer(instanceSocket()); // left by a Kurakami that was killed
        instance.setSocketOptions(QLocalServer::UserAccessOption);
        if (!instance.listen(instanceSocket()))
            qWarning("cannot listen on %s: %s", qPrintable(instanceSocket()), qPrintable(instance.errorString()));
        QObject::connect(&instance, &QLocalServer::newConnection, &app, [&instance, window] {
            while (QLocalSocket *peer = instance.nextPendingConnection()) {
                QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
                if (window) { // no raise() on Wayland: hyprctl above brings it forward
                    window->show();
                    window->requestActivate();
                }
            }
        });
    }
    // Speech timing or an import can keep Kurakami running, windowless, after
    // the window closes. The song and the queue end with the window, as on a
    // quit; mpv stays, idle, so a new launch shows this window again ready to
    // sing rather than starting a second Kurakami on the same config.
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, &backend, [&backend] {
        backend.engine()->clearQueue();
        backend.engine()->next();
    });

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [window, shot] {
            if (window)
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
