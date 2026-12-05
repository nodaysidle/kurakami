#include "config.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <cmath>

#include "paths.h"

namespace {
// Numbers that must stay inside a range (inclusive).
struct Range {
    double low, high;
};
const QHash<QString, Range> &ranges() {
    static const QHash<QString, Range> r{{"port", {1, 65535}}, {"volume", {0, 130}}, {"intro", {0, 60}}};
    return r;
}
}

namespace Config {

QJsonObject defaults() {
    return {
        {"lang", "en"},            // UI language: en | tl
        {"folders", QJsonArray()}, // {path, start, lang, country}
        {"inbox", "~/Downloads"},  // folder Settings > Import takes new songs from
        {"whisper_python", ""},    // speech recognition venv python; blank = <data>/whisper
        {"whisper_model", "small"},
        {"lang_filter", QJsonArray()}, // empty = every language
        {"country_filter", QJsonArray()},
        {"dedupe", false},
        {"volume", 80},
        {"melody", false},         // guide-vocal layer audible by default
        {"chorus", true},          // backing-vocal layer audible by default
        {"port", 8890},            // the Python app's; kept so both can share the file
        {"soundfont", ""},
        {"intro", 5},              // seconds of intro screen
        {"offsets", QJsonObject()}, // songs without an .lrc (MIDI, KAR, Chorus, CD+G): path -> seconds later (+)
        {"token", ""},             // the Python app's; kept as it is
    };
}

QSet<QString> editable() {
    return {"lang", "lang_filter", "country_filter", "dedupe", "volume", "melody", "chorus",
            "inbox", "soundfont", "intro", "whisper_model"};
}

std::optional<QJsonValue> coerce(const QString &key, const QJsonValue &value, QString *error) {
    const QJsonObject defs = defaults();
    auto fail = [&]() -> std::optional<QJsonValue> {
        if (error)
            *error = QString("%1: invalid value %2").arg(key, QString::fromUtf8(QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact)).mid(1).chopped(1));
        return std::nullopt;
    };
    if (!defs.contains(key))
        return fail();
    const QJsonValue def = defs.value(key);
    QJsonValue out = value;
    bool ok = false;
    switch (def.type()) {
    case QJsonValue::Bool:
        ok = value.isBool();
        break;
    case QJsonValue::Double:
        ok = value.isDouble();
        if (ok && key == "port") {
            const double d = value.toDouble();
            ok = std::floor(d) == d;
            out = int(d);
        }
        break;
    case QJsonValue::String:
        ok = value.isString();
        if (ok && key == "lang")
            ok = value.toString() == "en" || value.toString() == "tl";
        break;
    case QJsonValue::Array:
        ok = value.isArray();
        for (const QJsonValue &item : value.toArray())
            ok = ok && (key == "folders" ? item.isObject() : item.isString());
        break;
    case QJsonValue::Object:
        ok = value.isObject();
        break;
    default:
        break;
    }
    if (ok && ranges().contains(key)) {
        const Range r = ranges().value(key);
        const double d = value.toDouble();
        ok = d >= r.low && d <= r.high;
    }
    if (!ok)
        return fail();
    return out;
}

QJsonObject load() {
    QJsonObject cfg = defaults();
    QFile file(Paths::configFile());
    if (!file.open(QIODevice::ReadOnly))
        return cfg;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return cfg;
    const QJsonObject saved = doc.object();
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        if (!cfg.contains(it.key())) // keys of older versions are dropped
            continue;
        if (const auto v = coerce(it.key(), it.value()))
            cfg[it.key()] = *v;      // a bad hand-edited value keeps its default
    }
    return cfg;
}

bool save(const QJsonObject &cfg, QString *error) {
    QDir().mkpath(Paths::configDir());
    QSaveFile file(Paths::configFile());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // holds the Python app's access token
    file.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

bool moveOffsets(QJsonObject &cfg, const QList<QPair<QString, QString>> &renamed) {
    QJsonObject offsets = cfg.value("offsets").toObject();
    bool moved = false;
    for (const auto &[from, to] : renamed)
        if (offsets.contains(from)) {
            offsets.insert(to, offsets.take(from));
            moved = true;
        }
    if (moved)
        cfg.insert("offsets", offsets);
    return moved;
}

} // namespace Config
