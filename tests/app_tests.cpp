#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "cdgview.h"
#include "engine.h"
#include "songlist.h"
#include "videosync.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// QTest::keyClicks takes only widgets: the same, one key at a time, for a window.
void typeText(QWindow *window, const QString &text) {
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class AppTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        // The tests' own config, song book and cache: never the user's.
        QVERIFY(m_home.isValid());
        for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
            qputenv(name, (m_home.path() + "/" + name).toUtf8());
        qmlRegisterType<VideoSync>("Kurakami", 1, 0, "VideoSync");
        qmlRegisterType<CdgView>("Kurakami", 1, 0, "CdgView");
        qmlRegisterUncreatableType<Engine>("Kurakami", 1, 0, "Engine", "");
        qmlRegisterUncreatableType<SongList>("Kurakami", 1, 0, "SongList", "");
    }

    void pathsUnderHomeShowAsTilde() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/language");
        const QString home = QDir::homePath();
        QCOMPARE(backend.displayPath(home + "/Music/Karaoke"), QString("~/Music/Karaoke"));
        QCOMPARE(backend.displayPath("~/Music"), QString("~/Music"));
        QCOMPARE(backend.displayPath(home), QString("~"));
        QCOMPARE(backend.displayPath(home + "x/songs"), home + "x/songs"); // a sibling of home, not inside it
        QCOMPARE(backend.displayPath("/srv/songs"), QString("/srv/songs"));
        QCOMPARE(backend.displayPath(""), QString());
    }

    // Closing the window mid-job must not drop the job's result: speech
    // recognition takes minutes, and its lyrics are written back on the GUI
    // thread once it is done, so the app has to outlive its window.
    void speechTimingFinishesAfterTheWindowCloses() {
        QTemporaryDir dir;
        const QString songs = dir.path() + "/timing";
        QVERIFY(QDir().mkpath(songs));
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i", "sine=f=440:d=3", songs + "/Singer - Slow Song.mp3"});
        QVERIFY(ffmpeg.waitForFinished(60000) && ffmpeg.exitCode() == 0);
        // The stand-in for the speech-recognition venv answers late, the way
        // a real model does, so the window closes while it is still working.
        const QString python = qEnvironmentVariable("XDG_DATA_HOME") + "/kuraoke-kami/whisper/bin/python";
        QVERIFY(QDir().mkpath(QFileInfo(python).path()));
        QVERIFY(write(python, "#!/bin/sh\n[ \"$1\" = -c ] && exit 0\nsleep 1\n"
                              "echo '{\"language\": \"en\", \"segments\": [{\"start\": 0.5, \"end\": 1.5, \"text\": \"La la\","
                              " \"words\": [{\"w\": \" La\", \"s\": 0.5, \"e\": 0.9}, {\"w\": \" la\", \"s\": 1.0, \"e\": 1.4}]}]}'\n"));
        QFile(python).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

        Backend backend(dir.path() + "/language");
        QCOMPARE(backend.addFolder(songs, 70000, "en", ""), QString());
        QTRY_VERIFY(!backend.songByNumber(70000).isEmpty());
        QTRY_VERIFY(backend.whisperReady());
        const qint64 id = backend.songByNumber(70000).value("id").toLongLong();
        QCOMPARE(backend.timeLyrics(id, "en"), QString());

        QWindow window;
        window.show();
        QTimer::singleShot(100, &window, &QWindow::close);
        QTimer::singleShot(30000, qApp, &QCoreApplication::quit); // a stuck job fails rather than hangs
        QCoreApplication::exec();
        QFile::remove(python);
        QVERIFY(!backend.timing().value("running").toBool());
        QVERIFY(QFile::exists(songs + "/Singer - Slow Song.lrc"));
    }

    void backendWritesTheLanguageAndKeepsTheTokenOut() {
        QTemporaryDir dir;
        Backend backend(dir.path() + "/language");
        QCOMPARE(backend.setConfig("lang", "tl"), QString());
        QFile file(dir.path() + "/language");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().trimmed(), QByteArray("tl"));
        QCOMPARE(backend.lang(), QString("tl"));
        QVERIFY(!backend.setConfig("intro", "lots").isEmpty()); // not a number
        QVERIFY(!backend.config().contains("token"));
        QCOMPARE(backend.setConfig("lang", "en"), QString());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme and song folder, so the test never depends
        // on the desktop's or the user's.
        QTemporaryDir dir;
        const QString songs = dir.path() + "/songs";
        QVERIFY(QDir().mkpath(songs));
        QVERIFY(write(songs + "/Neon Harbor - Paper Lanterns.mp3", "not really audio"));
        QVERIFY(write(songs + "/Juno Park - Northbound.mp3", "not really audio"));
        QVERIFY(write(songs + "/Juno Park - Northbound.lrc", "[00:01.00]Hold the light\n[00:03.00]a little longer\n"));
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/language");
        QCOMPARE(backend.addFolder(songs, 10000, "en", ""), QString());
        QTRY_COMPARE(backend.book()->rowCount(), 2);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("engine", backend.engine());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto opened = [&](const char *name) { return window->findChild<QObject *>(name)->property("opened").toBool(); };
        auto shown = [&](const char *name) { return window->findChild<QObject *>(name)->property("visible").toBool(); };

        // Digits make a song number, its song shows, Backspace and Esc undo it.
        auto *entry = item(window->contentItem(), "entry");
        QVERIFY(entry);
        typeText(window, "10001");
        QCOMPARE(entry->property("text").toString(), QString("10001"));
        QTRY_VERIFY(item(window->contentItem(), "preview")->findChild<QQuickItem *>() != nullptr);
        QTest::keyClick(window, Qt::Key_Backspace);
        QCOMPARE(entry->property("text").toString(), QString("1000"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(entry->property("text").toString(), QString());
        QCOMPARE(item(window->contentItem(), "songCount")->property("text").toString(), QString("2 songs in the book"));

        // Q is the queue, H the shortcuts; Esc closes each.
        QTest::keyClick(window, Qt::Key_Q);
        QTRY_VERIFY(opened("queue"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("queue"));
        QTest::keyClick(window, Qt::Key_H);
        QTRY_VERIFY(opened("help"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("help"));

        // In Settings a text field gets every key: digits, N and Q are text,
        // not a song number, the next song or the queue.
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(opened("settings"));
        auto *folder = window->findChild<QQuickItem *>("folderPath");
        QVERIFY(folder);
        folder->forceActiveFocus();
        typeText(window, "12NQ");
        QCOMPARE(folder->property("text").toString(), QString("12NQ"));
        QCOMPARE(entry->property("text").toString(), QString());
        QVERIFY(!opened("queue"));
        QCOMPARE(backend.engine()->phase(), QString("idle"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("settings"));

        // The song book opens on its search, which takes the letters at
        // once: typed while the sheet still slides in, none is lost and none
        // reaches the stage (N there would skip the song).
        QTest::keyClick(window, Qt::Key_Slash);
        auto *search = window->findChild<QQuickItem *>("search");
        QVERIFY(search->hasActiveFocus());
        typeText(window, "north");
        QTRY_VERIFY(opened("songBook"));
        QCOMPARE(search->property("text").toString(), QString("north"));
        QTRY_COMPARE(backend.songs()->rowCount(), 1);
        // Enter in the search reserves the song it found; the book stays
        // open for the next one, as on the web app.
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.engine()->song().value("title").toString(), QString("Northbound"));
        QVERIFY(opened("songBook"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("songBook"));

        // The queue: a removed song and a cleared queue both come back with U,
        // in their places.
        Engine *karaoke = backend.engine();
        const QVariantMap sung = karaoke->song();
        backend.songs()->setProperty("text", QString());
        QTRY_COMPARE(backend.songs()->rowCount(), 2);
        QVariantMap other = backend.songs()->at(0);
        if (other.value("id") == sung.value("id"))
            other = backend.songs()->at(1);
        karaoke->reserve(sung);
        karaoke->reserve(other);
        karaoke->reserve(sung);
        auto titles = [&] {
            QStringList out;
            for (const QVariant &item : karaoke->queue())
                out << item.toMap().value("song").toMap().value("title").toString();
            return out;
        };
        const QStringList before = titles();
        QCOMPARE(before.size(), 3);
        QVERIFY(before.at(1) != before.at(0));
        QTest::keyClick(window, Qt::Key_Q);
        QTRY_VERIFY(opened("queue"));
        QObject *queue = window->findChild<QObject *>("queue");
        QMetaObject::invokeMethod(queue, "remove", Q_ARG(QVariant, karaoke->queue().at(1)), Q_ARG(QVariant, 1));
        QCOMPARE(titles(), QStringList({before.at(0), before.at(2)}));
        QTest::keyClick(window, Qt::Key_U);
        QTRY_COMPARE(titles(), before);
        QMetaObject::invokeMethod(queue, "clear");
        QVERIFY(titles().isEmpty());
        QTest::keyClick(window, Qt::Key_U);
        QTRY_COMPARE(titles(), before);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("queue"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

private:
    QTemporaryDir m_home;
};

QTEST_MAIN(AppTests)
#include "app_tests.moc"
