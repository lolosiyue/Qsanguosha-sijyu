#pragma once

#include <QFileInfo>
#ifdef Q_OS_UNIX
#include <unistd.h>

inline bool privateAdminCredentialFile(const QString &path)
{
    const QFileInfo file(path);
    const auto shared = QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther;
    return file.isFile() && file.ownerId() == ::geteuid() && !(file.permissions() & shared);
}
#endif

class QObject;
struct ServerStatusSnapshot;
void startServerAdmin(QObject *owner, const ServerStatusSnapshot &snapshot);
