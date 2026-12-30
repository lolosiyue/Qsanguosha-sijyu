#ifndef QSAN_WEB_HOST_PATH_H
#define QSAN_WEB_HOST_PATH_H

#include <QByteArray>
#include <QFileInfo>
#include <QString>
#include <QStringList>

// Request-target decoding and file resolution for the static web host. Everything here is
// pure: it only looks at its arguments and at the file system.
namespace WebHostPath
{
struct Target
{
    // Percent-decoded path segments; never empty, ".", ".." or containing a separator.
    QStringList segments;
    // The path ended in "/" (and was not just "/"). Only SPA routes may carry one.
    bool trailingSlash = false;
    // Raw text after the first '?', not decoded.
    QByteArray query;
};

// Decodes an origin-form request target once. Rejects NUL and control characters,
// backslash, colon, invalid percent escapes or UTF-8, "." and ".." segments and empty
// segments other than a single trailing slash.
bool decodeTarget(const QByteArray &requestTarget, Target *target);

bool hasQueryParameter(const QByteArray &query, const QByteArray &name);

// Finds a regular file named by segments below root. No component below root may be a
// symbolic link or junction, no segment may be a dot-file, and the canonical path must
// stay inside the canonical root. The root itself may be a link.
bool resolveFile(const QString &root, const QStringList &segments, QFileInfo *file);

QByteArray contentType(const QString &fileName);
}

#endif
