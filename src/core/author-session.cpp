#include "author-session.h"

#include "author-content-store.h"
#include "runtime-paths.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUuid>

#include <memory>

#ifdef Q_OS_WIN
#include <io.h>
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
std::unique_ptr<const AuthorSession> session;
constexpr qint64 MaxSourceBytes = 4 * 1024 * 1024;
constexpr qint64 MaxSnapshotBytes = 1024 * 1024;
constexpr qint64 MaxTotalSourceBytes = 64 * 1024 * 1024;

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

bool samePath(const QString &a, const QString &b)
{
#ifdef Q_OS_WIN
    constexpr auto pathCase = Qt::CaseInsensitive;
#else
    constexpr auto pathCase = Qt::CaseSensitive;
#endif
    return a.compare(b, pathCase) == 0;
}

bool matchesFile(const QFile &file, const QString &path)
{
#ifdef Q_OS_WIN
    const HANDLE opened = reinterpret_cast<HANDLE>(_get_osfhandle(file.handle()));
    const HANDLE named = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (named == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION a{}, b{};
    const bool matched = GetFileInformationByHandle(opened, &a)
        && GetFileInformationByHandle(named, &b)
        && !(a.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        && !(b.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        && a.dwVolumeSerialNumber == b.dwVolumeSerialNumber
        && a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
    CloseHandle(named);
    return matched;
#else
    struct stat opened{}, named{};
    return fstat(file.handle(), &opened) == 0 && lstat(QFile::encodeName(path).constData(), &named) == 0
        && S_ISREG(opened.st_mode) && S_ISREG(named.st_mode)
        && opened.st_dev == named.st_dev && opened.st_ino == named.st_ino;
#endif
}

bool readChecked(const QString &path, qint64 limit, QByteArray *bytes)
{
    if (!AuthorContentStore::safePath(path) || !QFileInfo(path).isFile())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit || !matchesFile(file, path))
        return false;
    *bytes = file.read(limit + 1);
    return bytes->size() <= limit && file.error() == QFileDevice::NoError && file.atEnd()
        && AuthorContentStore::safePath(path) && matchesFile(file, path);
}
}

bool AuthorSession::initializeFromLaunchFile(const QString &path, QString *error)
{
    if (session)
        return fail(error, QStringLiteral("Author session is already initialized"));
    const QString userRoot = QSanRuntimePaths::userDataRoot();
    const QString assetRoot = QSanRuntimePaths::assetRoot();
    const AuthorContentStore store(userRoot);
    const QString launchPath = QDir::fromNativeSeparators(path);
    const QFileInfo launchInfo(launchPath);
    const QString id = launchInfo.dir().dirName();
    const QUuid uuid(id);
    const QString expectedPath = QDir(store.root()).filePath(QStringLiteral("sessions/%1/launch.json").arg(id));
    QByteArray bytes;
    if (uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != id || !samePath(launchPath, expectedPath)
        || !readChecked(launchPath, MaxSnapshotBytes, &bytes))
        return fail(error, QStringLiteral("Invalid author session launch path"));

    const QJsonObject snapshot = QJsonDocument::fromJson(bytes).object();
    const QString faultsPath = QDir(store.root()).filePath(QStringLiteral("faults.json"));
    const QJsonValue requestedFaults = snapshot.value(QStringLiteral("faultsPath"));
    const QJsonArray entries = snapshot.value(QStringLiteral("entries")).toArray();
    if (snapshot.value(QStringLiteral("schemaVersion")).toInt() != AuthorContentStore::SchemaVersion
        || snapshot.value(QStringLiteral("policyVersion")).toInt() != AuthorContentStore::PolicyVersion
        || snapshot.value(QStringLiteral("sessionId")).toString() != id
        || !samePath(snapshot.value(QStringLiteral("assetRoot")).toString(), assetRoot)
        || !samePath(snapshot.value(QStringLiteral("userDataRoot")).toString(), userRoot)
        || (!requestedFaults.isUndefined() && !samePath(QDir::fromNativeSeparators(requestedFaults.toString()), faultsPath))
        || !AuthorContentStore::safePath(faultsPath) || entries.isEmpty())
        return fail(error, QStringLiteral("Invalid author session snapshot"));

    QJsonObject confirmations, faults;
    if (!store.readConfirmations(&confirmations, error) || !store.readFaults(&faults, error))
        return false;

    auto pending = std::make_unique<AuthorSession>();
    pending->m_userDataRoot = userRoot;
    pending->m_signupIdentity = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSet<QString> identities;
    qint64 totalBytes = 0;
    for (const QJsonValue &value : entries) {
        const QJsonObject entry = value.toObject();
        const QString entryId = entry.value(QStringLiteral("id")).toString();
        const QStringList parts = entryId.split(QLatin1Char('/'));
        const bool isUser = parts.first() == QLatin1String("user");
        if (parts.size() != 2 || (!isUser && parts.first() != QLatin1String("extensions"))
            || !parts.last().endsWith(QLatin1String(".lua"), Qt::CaseInsensitive)
            || parts.last().contains(QLatin1Char('\\')) || parts.last().contains(QLatin1Char(':')))
            return fail(error, QStringLiteral("Invalid author extension ID"));

        const QString sourceRoot = isUser ? store.extensionsRoot() : QDir(assetRoot).filePath(QStringLiteral("extensions"));
        const QString sourcePath = QDir::fromNativeSeparators(entry.value(QStringLiteral("sourcePath")).toString());
        const QString sha256 = entry.value(QStringLiteral("sha256")).toString();
        const QJsonObject confirmation = confirmations.value(entryId).toObject();
#ifdef Q_OS_WIN
        const QString identity = entryId.toCaseFolded();
#else
        const QString &identity = entryId;
#endif
        if (identities.contains(identity) || !samePath(sourcePath, QDir(sourceRoot).filePath(parts.last()))
            || !confirmation.value(QStringLiteral("enabled")).toBool()
            || confirmation.value(QStringLiteral("policyVersion")).toInt() != AuthorContentStore::PolicyVersion
            || confirmation.value(QStringLiteral("sha256")).toString() != sha256
            || !readChecked(sourcePath, qMin(MaxSourceBytes, MaxTotalSourceBytes - totalBytes), &bytes)
            || QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) != sha256)
            return fail(error, QStringLiteral("Author extension fingerprint or identity changed: %1").arg(entryId));

        identities.insert(identity);
        totalBytes += bytes.size();
        pending->m_entries.append({entryId, bytes, faults.value(entryId).toObject()});
    }
    QJsonObject latest;
    if (!store.readConfirmations(&latest, error))
        return false;
    if (latest != confirmations)
        return fail(error, QStringLiteral("Author confirmations changed during startup"));
    session = std::move(pending);
    return true;
}

bool AuthorSession::isActive()
{
    return bool(session);
}

const QVector<AuthorSession::Entry> &AuthorSession::entries()
{
    return session->m_entries;
}

const QString &AuthorSession::userDataRoot()
{
    return session->m_userDataRoot;
}

const QString &AuthorSession::signupIdentity()
{
    return session->m_signupIdentity;
}
