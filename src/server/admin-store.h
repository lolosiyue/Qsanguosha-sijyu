#pragma once

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#endif

class AdminStore : public QObject
{
public:
    AdminStore(QObject *owner, QString path, QSettings::Format format, QString defaultName,
               QJsonObject effective, QJsonObject sources, bool sharesOverlay = false,
               QJsonObject inherited = {})
        : QObject(owner), path(path), format(format), effective(effective), sources(sources), sharesOverlay(sharesOverlay)
    {
        defaults = {{"ServerName", defaultName}, {"RandomSeat", true},
            {"OperationTimeout", 15}, {"OperationNoLimit", false}, {"CountDownSeconds", 3},
            {"NullificationCountDown", 8}};
        for (const auto &key : defaults.keys()) {
            if (inherited.contains(key))
                defaults[key] = inherited.value(key);
        }
    }

    QJsonObject snapshot()
    {
        QFileInfo file(path);
        QFileInfo parent(file.absolutePath());
        while (!parent.exists() && !parent.isRoot())
            parent = QFileInfo(parent.absolutePath());
        const bool writable = !sharesOverlay && (!file.exists() || (file.isFile() && file.isWritable()))
            && parent.isDir() && parent.isWritable();
        // Isolate reads from QSettings' shared path cache. Equal-sized external
        // writes can otherwise be invisible within a filesystem timestamp tick.
        QTemporaryDir temp;
        const QString copy = QDir(temp.path()).filePath("snapshot");
        const bool readable = temp.isValid() && (!QFile::exists(path) || QFile::copy(path, copy));
        if (!readable)
            return {{"error", "persistence_unavailable"}};
        QSettings store(copy, format);
        store.setFallbacksEnabled(false);
        QJsonObject settings;
        for (const auto &key : defaults.keys()) {
            const auto source = sources.value(key).toString();
            const auto current = effective.value(key);
            QJsonValue saved;
            if (store.contains(key)) {
                QVariant raw = store.value(key);
                saved = current.isBool() ? QJsonValue(raw.toBool())
                    : current.isDouble() ? QJsonValue(raw.toInt()) : QJsonValue(raw.toString());
            }
            const bool overridden = source == "cli" || source == "overlay";
            const auto next = overridden ? current : saved.isNull() ? defaults.value(key) : saved;
            QJsonValue reason;
            if (overridden)
                reason = source + "_override";
            else if (!writable || store.status() != QSettings::NoError)
                reason = QStringLiteral("store_unwritable");
            settings[key] = QJsonObject{{"effectiveValue", current}, {"effectiveSource", source},
                {"persistedValue", saved}, {"nextStartValue", next}, {"targetStore", "qsettings"},
                {"requiresRestart", true}, {"pendingRestart", next != current},
                {"writable", reason.isNull()}, {"blockReason", reason}};
        }
        if (previous != settings) {
            previous = settings;
            revision = QUuid::createUuid().toString();
        }
        return {{"revision", revision}, {"settings", settings}};
    }

    QJsonObject handle(const QJsonObject &request)
    {
        if (request.isEmpty())
            return snapshot();
        const QString key = request.value("key").toString();
        if (!defaults.contains(key))
            return {{"error", "unknown_key"}};
        const auto unavailable = QJsonObject{{"error", "persistence_unavailable"}};
        // Stage with Qt's serializer and atomically replace the normal Linux
        // settings file under the same lock QSettings uses for its own sync.
        const auto source = sources.value(key).toString();
        if (source == "cli" || source == "overlay")
            return {{"error", "setting_overridden"}};
        QDir dir = QFileInfo(path).absoluteDir();
        if (!dir.mkpath("."))
            return unavailable;
        QLockFile lock(path + ".lock");
        if (!lock.tryLock(0))
            return unavailable;
        auto snap = snapshot();
        if (snap.contains("error"))
            return snap;
        auto item = snap.value("settings").toObject().value(key).toObject();
        if (request.value("revision") != snap.value("revision"))
            return {{"error", "revision_conflict"}};
        if (item.value("blockReason").toString().endsWith("_override"))
            return {{"error", "setting_overridden"}};
        if (!item.value("writable").toBool())
            return unavailable;
        const auto value = request.value("value");
        const bool changed = item.value("persistedValue") != value;
        if (changed) {
            QTemporaryDir temp(dir.filePath(".admin-XXXXXX"));
            const QString staged = QDir(temp.path()).filePath("settings");
            if (!temp.isValid() || (QFile::exists(path) && !QFile::copy(path, staged)))
                return unavailable;
            {
                QSettings store(staged, format);
                store.setValue(key, value.toVariant());
                store.sync();
                if (store.status() != QSettings::NoError)
                    return unavailable;
            }
            QFile input(staged);
            QSaveFile target(path);
            if (!input.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
                return unavailable;
            auto bytes = input.readAll();
            if (input.error() != QFile::NoError || target.write(bytes) != bytes.size() || !target.flush())
                return unavailable;
#ifdef Q_OS_UNIX
            if (::fsync(target.handle()) != 0)
                return unavailable;
#endif
            if (!target.commit())
                return unavailable;
#ifdef Q_OS_UNIX
            const int directory = ::open(QFile::encodeName(dir.absolutePath()).constData(), O_RDONLY);
            if (directory < 0)
                return unavailable;
            const bool synced = ::fsync(directory) == 0;
            ::close(directory);
            if (!synced)
                return unavailable;
#endif
            snap = snapshot();
            item = snap.value("settings").toObject().value(key).toObject();
            if (item.value("persistedValue") != value || !item.value("writable").toBool())
                return unavailable;
        }
        return {{"revision", revision}, {"key", key}, {"changed", changed}, {"setting", item}};
    }

private:
    QString path;
    QSettings::Format format;
    QJsonObject effective, sources, defaults, previous;
    bool sharesOverlay;
    QString revision;
};
