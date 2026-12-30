#include "author-content-store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <limits>

namespace {
bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

bool ensureDirectory(const QString &path, QString *error)
{
    if (!AuthorContentStore::safePath(path) || !QDir().mkpath(path)
        || !AuthorContentStore::safePath(path))
        return fail(error, QStringLiteral("unsafe_or_unwritable_directory: %1").arg(path));
    return true;
}

bool writeObject(const QString &path, const QJsonObject &object, QString *error)
{
    if (!AuthorContentStore::safePath(path))
        return fail(error, QStringLiteral("unsafe_path: %1").arg(path));
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const QByteArray bytes = QJsonDocument(object).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        return fail(error, file.errorString());
    if (!AuthorContentStore::safePath(path))
        return fail(error, QStringLiteral("unsafe_path: %1").arg(path));
    return file.commit() || fail(error, file.errorString());
}

bool validId(const QString &id)
{
    const QStringList parts = id.split(QLatin1Char('/'));
    return parts.size() == 2
        && (parts.first() == QLatin1String("extensions") || parts.first() == QLatin1String("user"))
        && parts.last().endsWith(QLatin1String(".lua"), Qt::CaseInsensitive)
        && !parts.last().contains(QLatin1Char('\\')) && !parts.last().contains(QLatin1Char(':'));
}

bool validSha256(const QString &sha256)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    return pattern.match(sha256).hasMatch();
}

bool validConfirmation(const QJsonObject &record)
{
    const QJsonValue capabilities = record.value(QStringLiteral("capabilities"));
    if (!capabilities.isArray() || record.value(QStringLiteral("policyVersion")).toInt() < 1)
        return false;
    for (const QJsonValue &value : capabilities.toArray())
        if (!value.isString() || value.toString().isEmpty())
            return false;
    return validSha256(record.value(QStringLiteral("sha256")).toString())
        && record.value(QStringLiteral("enabled")).isBool()
        && QDateTime::fromString(record.value(QStringLiteral("confirmedAt")).toString(), Qt::ISODate).isValid();
}

bool validFault(const QJsonObject &record)
{
    return record.value(QStringLiteral("faultCount")).toInt() > 0
        && record.value(QStringLiteral("lastError")).isString()
        && record.value(QStringLiteral("traceback")).isString()
        && QDateTime::fromString(record.value(QStringLiteral("lastErrorAt")).toString(), Qt::ISODate).isValid();
}

QJsonObject envelope(int revision)
{
    return {{QStringLiteral("schemaVersion"), AuthorContentStore::SchemaVersion},
            {QStringLiteral("policyVersion"), AuthorContentStore::PolicyVersion},
            {QStringLiteral("revision"), revision}};
}
}

AuthorContentStore::AuthorContentStore(const QString &userDataRoot)
    : m_root(QDir(userDataRoot).absoluteFilePath(QStringLiteral("author-content")))
{
}

bool AuthorContentStore::safePath(const QString &path)
{
    const QString absolute = QDir::fromNativeSeparators(path);
    if (!QDir::isAbsolutePath(absolute)
        || absolute.split(QLatin1Char('/')).contains(QStringLiteral("..")))
        return false;

    QString current = QDir::cleanPath(absolute);
    for (;;) {
        const QFileInfo info(current);
        if (info.isSymLink())
            return false;
#ifdef Q_OS_WIN
        const QString native = QDir::toNativeSeparators(current);
        const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
#endif
        if (info.exists()) {
#ifdef Q_OS_WIN
            constexpr auto pathCase = Qt::CaseInsensitive;
#else
            constexpr auto pathCase = Qt::CaseSensitive;
#endif
            if (QString::compare(QDir::fromNativeSeparators(info.canonicalFilePath()), current, pathCase) != 0)
                return false;
        }
        const QString parent = info.absolutePath();
        if (parent == current)
            return true;
        current = parent;
    }
}

QString AuthorContentStore::extensionsRoot() const
{
    return QDir(m_root).filePath(QStringLiteral("extensions"));
}

bool AuthorContentStore::ensureExtensionsRoot(QString *error) const
{
    return ensureDirectory(extensionsRoot(), error);
}

QString AuthorContentStore::documentPath(Document document) const
{
    return QDir(m_root).filePath(document == Document::Confirmations
        ? QStringLiteral("confirmations.json") : QStringLiteral("faults.json"));
}

bool AuthorContentStore::read(Document document, QJsonObject *entries, int *revision, QString *error) const
{
    const QString path = documentPath(document);
    if (!safePath(path))
        return fail(error, QStringLiteral("unsafe_path: %1").arg(path));
    const QFileInfo info(path);
    if (!info.exists()) {
        *entries = QJsonObject();
        *revision = 0;
        return true;
    }
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("read_error: %1").arg(path));
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return fail(error, file.errorString());

    const QJsonObject object = QJsonDocument::fromJson(bytes).object();
    const QJsonValue records = object.value(QStringLiteral("entries"));
    const int storedRevision = object.value(QStringLiteral("revision")).toInt(-1);
    const QString invalid = QStringLiteral("invalid_store: %1").arg(path);
    if (object.value(QStringLiteral("schemaVersion")).toInt() != SchemaVersion
        || object.value(QStringLiteral("policyVersion")).toInt() != PolicyVersion
        || storedRevision < 0 || !records.isObject())
        return fail(error, invalid);
    const QJsonObject all = records.toObject();
    for (auto entry = all.constBegin(); entry != all.constEnd(); ++entry) {
        const QJsonObject record = entry.value().toObject();
        if (!validId(entry.key()) || !entry.value().isObject())
            return fail(error, invalid);
        if (document == Document::Confirmations) {
            if (!validConfirmation(record))
                return fail(error, invalid);
        } else {
            for (auto skill = record.constBegin(); skill != record.constEnd(); ++skill) {
                if (skill.key().isEmpty() || !validFault(skill.value().toObject()))
                    return fail(error, invalid);
            }
        }
    }
    *entries = all;
    *revision = storedRevision;
    return true;
}

bool AuthorContentStore::update(Document document, const Edit &edit, QString *error) const
{
    if (!ensureDirectory(m_root, error))
        return false;
    const QString path = documentPath(document);
    const QString lockPath = path + QStringLiteral(".lock");
    if (!safePath(lockPath))
        return fail(error, QStringLiteral("unsafe_path: %1").arg(lockPath));
    QLockFile lock(lockPath);
    if (!lock.tryLock())
        return fail(error, QStringLiteral("store_locked: %1").arg(path));

    int revision;
    QJsonObject entries;
    if (!read(document, &entries, &revision, error))
        return false;
    const QJsonObject previous = entries;
    if (!edit(entries, error))
        return false;
    if (entries == previous)
        return true;
    if (revision == (std::numeric_limits<int>::max)())
        return fail(error, QStringLiteral("store_revision_overflow"));
    QJsonObject object = envelope(revision + 1);
    object.insert(QStringLiteral("entries"), entries);
    return writeObject(path, object, error);
}

bool AuthorContentStore::readConfirmations(QJsonObject *entries, QString *error) const
{
    int revision;
    return read(Document::Confirmations, entries, &revision, error);
}

bool AuthorContentStore::readFaults(QJsonObject *entries, QString *error) const
{
    int revision;
    return read(Document::Faults, entries, &revision, error);
}

bool AuthorContentStore::confirmAndEnable(const QString &id, const QString &sha256,
                                          const QStringList &capabilities, QString *error) const
{
    if (!validId(id) || !validSha256(sha256))
        return fail(error, QStringLiteral("invalid_confirmation"));
    return update(Document::Confirmations, [&](QJsonObject &entries, QString *) {
        entries.insert(id, QJsonObject{{QStringLiteral("sha256"), sha256},
                                       {QStringLiteral("enabled"), true},
                                       {QStringLiteral("policyVersion"), PolicyVersion},
                                       {QStringLiteral("capabilities"), QJsonArray::fromStringList(capabilities)},
                                       {QStringLiteral("confirmedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}});
        return true;
    }, error);
}

bool AuthorContentStore::setEnabled(const QString &id, const QString &sha256, bool enabled, QString *error) const
{
    return update(Document::Confirmations, [&](QJsonObject &entries, QString *editError) {
        QJsonObject record = entries.value(id).toObject();
        if (record.isEmpty() || (enabled && record.value(QStringLiteral("sha256")).toString() != sha256))
            return fail(editError, QStringLiteral("confirmation_required"));
        record.insert(QStringLiteral("enabled"), enabled);
        entries.insert(id, record);
        return true;
    }, error);
}

bool AuthorContentStore::revokeConfirmation(const QString &id, QString *error) const
{
    return update(Document::Confirmations, [&](QJsonObject &entries, QString *) {
        entries.remove(id);
        return true;
    }, error);
}

bool AuthorContentStore::recordFault(const QString &id, const QString &skillName, const QString &message,
                                     const QString &traceback, QString *error) const
{
    if (!validId(id) || skillName.isEmpty())
        return fail(error, QStringLiteral("invalid_fault"));
    return update(Document::Faults, [&](QJsonObject &entries, QString *editError) {
        QJsonObject skills = entries.value(id).toObject();
        const int count = skills.value(skillName).toObject().value(QStringLiteral("faultCount")).toInt();
        if (count == (std::numeric_limits<int>::max)())
            return fail(editError, QStringLiteral("fault_count_overflow"));
        skills.insert(skillName, QJsonObject{{QStringLiteral("faultCount"), count + 1},
                                             {QStringLiteral("lastError"), message},
                                             {QStringLiteral("lastErrorAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                                             {QStringLiteral("traceback"), traceback}});
        entries.insert(id, skills);
        return true;
    }, error);
}

bool AuthorContentStore::resetFaults(const QString &id, const QString &skillName, QString *error) const
{
    return update(Document::Faults, [&](QJsonObject &entries, QString *) {
        QJsonObject skills = entries.value(id).toObject();
        skills.remove(skillName);
        if (skillName.isEmpty() || skills.isEmpty())
            entries.remove(id);
        else
            entries.insert(id, skills);
        return true;
    }, error);
}

bool AuthorContentStore::writeLaunchSnapshot(const QString &sessionId, QJsonObject snapshot,
                                             QString *path, QString *error) const
{
    const QUuid uuid(sessionId);
    if (uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != sessionId)
        return fail(error, QStringLiteral("invalid_session_id"));
    const QString sessions = QDir(m_root).filePath(QStringLiteral("sessions"));
    if (!ensureDirectory(sessions, error))
        return false;
    const QDir parent(sessions);
    const QString directory = parent.filePath(sessionId);
    *path = QDir(directory).filePath(QStringLiteral("launch.json"));
    if (!safePath(directory) || !parent.mkdir(sessionId)) {
        path->clear();
        return fail(error, QStringLiteral("session_directory_error"));
    }
    const QJsonObject metadata = envelope(1);
    for (auto it = metadata.constBegin(); it != metadata.constEnd(); ++it)
        snapshot.insert(it.key(), it.value());
    return writeObject(*path, snapshot, error);
}
