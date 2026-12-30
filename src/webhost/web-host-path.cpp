#include "web-host-path.h"

#include <QStringConverter>

namespace WebHostPath
{
namespace
{
int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

#if defined(Q_OS_WIN)
// Windows resolves these names to devices or strips the trailing dot/space, so a URL
// segment could reach something other than the file it names.
bool isUnsafeWindowsName(const QString &segment)
{
    if (segment.endsWith(QLatin1Char('.')) || segment.endsWith(QLatin1Char(' ')))
        return true;
    for (const QChar ch : segment) {
        if (QStringLiteral("<>\"|?*").contains(ch))
            return true;
    }
    const int dot = segment.indexOf(QLatin1Char('.'));
    const QString base = (dot < 0 ? segment : segment.left(dot)).trimmed().toUpper();
    if (base == QLatin1String("CON") || base == QLatin1String("PRN")
        || base == QLatin1String("AUX") || base == QLatin1String("NUL")
        || base == QLatin1String("CONIN$") || base == QLatin1String("CONOUT$"))
        return true;
    if (base.size() == 4 && (base.startsWith(QLatin1String("COM"))
                             || base.startsWith(QLatin1String("LPT")))) {
        const ushort digit = base.at(3).unicode();
        return (digit >= '0' && digit <= '9') || digit == 0xB9 || digit == 0xB2 || digit == 0xB3;
    }
    return false;
}
#endif

bool isInside(const QString &canonicalRoot, const QString &canonicalFile)
{
#if defined(Q_OS_WIN)
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity sensitivity = Qt::CaseSensitive;
#endif
    const QString prefix = canonicalRoot.endsWith(QLatin1Char('/'))
        ? canonicalRoot : canonicalRoot + QLatin1Char('/');
    return canonicalFile.size() > prefix.size() && canonicalFile.startsWith(prefix, sensitivity);
}

struct ContentTypeEntry
{
    const char *suffix;
    const char *type;
};

constexpr ContentTypeEntry ContentTypes[] = {
    {"html", "text/html; charset=utf-8"},
    {"htm", "text/html; charset=utf-8"},
    {"js", "text/javascript; charset=utf-8"},
    {"mjs", "text/javascript; charset=utf-8"},
    {"json", "application/json; charset=utf-8"},
    {"map", "application/json; charset=utf-8"},
    {"wasm", "application/wasm"},
    {"css", "text/css; charset=utf-8"},
    {"txt", "text/plain; charset=utf-8"},
    {"lua", "text/plain; charset=utf-8"},
    {"svg", "image/svg+xml"},
    {"png", "image/png"},
    {"jpg", "image/jpeg"},
    {"jpeg", "image/jpeg"},
    {"webp", "image/webp"},
    {"gif", "image/gif"},
    {"avif", "image/avif"},
    {"bmp", "image/bmp"},
    {"ico", "image/x-icon"},
    {"woff", "font/woff"},
    {"woff2", "font/woff2"},
    {"ttf", "font/ttf"},
    {"otf", "font/otf"},
    {"mp3", "audio/mpeg"},
    {"ogg", "audio/ogg"},
    {"opus", "audio/ogg"},
    {"wav", "audio/wav"},
    {"m4a", "audio/mp4"},
    {"aac", "audio/aac"},
    {"flac", "audio/flac"},
    {"mp4", "video/mp4"},
    {"webm", "video/webm"},
};
}

bool decodeTarget(const QByteArray &requestTarget, Target *target)
{
    if (requestTarget.isEmpty() || requestTarget.at(0) != '/')
        return false;
    const int queryStart = requestTarget.indexOf('?');
    const QByteArray rawPath = queryStart < 0 ? requestTarget : requestTarget.left(queryStart);
    target->query = queryStart < 0 ? QByteArray() : requestTarget.mid(queryStart + 1);

    QByteArray bytes;
    bytes.reserve(rawPath.size());
    for (int i = 0; i < rawPath.size(); ++i) {
        unsigned char value = static_cast<unsigned char>(rawPath.at(i));
        if (value == '%') {
            if (i + 2 >= rawPath.size())
                return false;
            const int high = hexValue(rawPath.at(i + 1));
            const int low = hexValue(rawPath.at(i + 2));
            if (high < 0 || low < 0)
                return false;
            value = static_cast<unsigned char>((high << 4) | low);
            i += 2;
        }
        if (value < 0x20 || value == 0x7F || value == '\\' || value == ':')
            return false;
        bytes.append(static_cast<char>(value));
    }

    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString path = decoder(QByteArrayView(bytes));
    if (decoder.hasError())
        return false;
    for (const QChar ch : path) {
        if (ch.unicode() < 0x20 || (ch.unicode() >= 0x7F && ch.unicode() <= 0x9F))
            return false;
    }

    target->segments.clear();
    target->trailingSlash = false;
    if (path == QLatin1String("/"))
        return true;
    QStringList segments = path.mid(1).split(QLatin1Char('/'));
    if (segments.last().isEmpty()) {
        target->trailingSlash = true;
        segments.removeLast();
    }
    for (const QString &segment : std::as_const(segments)) {
        if (segment.isEmpty() || segment == QLatin1String(".") || segment == QLatin1String(".."))
            return false;
#if defined(Q_OS_WIN)
        if (isUnsafeWindowsName(segment))
            return false;
#endif
    }
    target->segments = segments;
    return true;
}

bool hasQueryParameter(const QByteArray &query, const QByteArray &name)
{
    const QByteArray prefix = name + '=';
    for (const QByteArray &item : query.split('&')) {
        if (item.startsWith(prefix))
            return true;
    }
    return false;
}

bool resolveFile(const QString &root, const QStringList &segments, QFileInfo *file)
{
    if (root.isEmpty() || segments.isEmpty())
        return false;
    const QFileInfo rootInfo(root);
    const QString canonicalRoot = rootInfo.canonicalFilePath();
    if (canonicalRoot.isEmpty() || !rootInfo.isDir())
        return false;

    // Walk from the canonical root so only the components below it are inspected.
    QString current = canonicalRoot;
    for (const QString &segment : segments) {
        if (segment.startsWith(QLatin1Char('.')))
            return false;
        if (!current.endsWith(QLatin1Char('/')))
            current += QLatin1Char('/');
        current += segment;
        const QFileInfo step(current);
        if (!step.exists() || step.isSymLink() || step.isJunction())
            return false;
    }
    const QFileInfo candidate(current);
    if (!candidate.isFile() || !isInside(canonicalRoot, candidate.canonicalFilePath()))
        return false;
    *file = candidate;
    return true;
}

QByteArray contentType(const QString &fileName)
{
    const QByteArray suffix = QFileInfo(fileName).suffix().toLower().toLatin1();
    for (const ContentTypeEntry &entry : ContentTypes) {
        if (suffix == entry.suffix)
            return QByteArray(entry.type);
    }
    return QByteArrayLiteral("application/octet-stream");
}
}
