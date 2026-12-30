#include "web-host-server.h"

#include "web-host-connection.h"

#include <QDir>
#include <QNetworkInterface>
#include <QTcpServer>
#include <QTcpSocket>

#include <limits>

namespace
{
constexpr int MaxConnections = 64;
constexpr qint64 CompressMinimumBytes = 1024;
constexpr int DeflateLevel = 6;

const QByteArray ImmutableCache = QByteArrayLiteral("public, max-age=31536000, immutable");

void addHeader(WebHostResponse &response, const char *name, const QByteArray &value)
{
    response.headers.append(qMakePair(QByteArray(name), value));
}

bool isDigits(const QString &text)
{
    if (text.isEmpty())
        return false;
    for (const QChar ch : text) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9'))
            return false;
    }
    return true;
}

bool isLowerHex64(const QByteArray &text)
{
    if (text.size() != 64)
        return false;
    for (const char c : text) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    }
    return true;
}

// Vite names hashed build output "<name>-<8 chars>.<ext>".
bool looksHashed(const QString &name)
{
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot < 9 || dot == name.size() - 1)
        return false;
    for (int i = dot + 1; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (!((ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
              || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))))
            return false;
    }
    if (name.at(dot - 9) != QLatin1Char('-'))
        return false;
    for (int i = dot - 8; i < dot; ++i) {
        const QChar ch = name.at(i);
        if (!((ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
              || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
              || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
              || ch == QLatin1Char('_') || ch == QLatin1Char('-')))
            return false;
    }
    return true;
}

bool suffixIn(const QString &fileName, const QStringList &allowed)
{
    return allowed.contains(QFileInfo(fileName).suffix().toLower());
}

bool isImageFile(const QString &fileName)
{
    return suffixIn(fileName, {QStringLiteral("png"), QStringLiteral("jpg"),
        QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("avif"),
        QStringLiteral("bmp"), QStringLiteral("ico"), QStringLiteral("svg"),
        QStringLiteral("gif")});
}

bool isAudioFile(const QString &fileName)
{
    return suffixIn(fileName, {QStringLiteral("mp3"), QStringLiteral("ogg"),
        QStringLiteral("wav"), QStringLiteral("m4a"), QStringLiteral("aac"),
        QStringLiteral("flac"), QStringLiteral("opus")});
}

// The extensions web/vite.config.ts serves under /packages.
bool isPackageFile(const QString &fileName)
{
    return suffixIn(fileName, {QStringLiteral("png"), QStringLiteral("jpg"),
        QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("avif"),
        QStringLiteral("bmp"), QStringLiteral("ico"), QStringLiteral("svg"),
        QStringLiteral("gif"), QStringLiteral("ogg"), QStringLiteral("mp3"),
        QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("m4a"),
        QStringLiteral("mp4"), QStringLiteral("webm"), QStringLiteral("ttf"),
        QStringLiteral("otf"), QStringLiteral("woff"), QStringLiteral("woff2"),
        QStringLiteral("lua"), QStringLiteral("json")});
}

// The rel part must match [A-Za-z0-9_./-]+; the separators are already segment breaks.
bool isPackagePath(const QStringList &segments)
{
    for (const QString &segment : segments) {
        for (const QChar ch : segment) {
            const bool allowed = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
                || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
                || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                || ch == QLatin1Char('_') || ch == QLatin1Char('.') || ch == QLatin1Char('-');
            if (!allowed)
                return false;
        }
    }
    return true;
}

bool isCompressibleSuffix(const QString &suffix)
{
    return suffix == QLatin1String("wasm") || suffix == QLatin1String("js")
        || suffix == QLatin1String("mjs") || suffix == QLatin1String("json")
        || suffix == QLatin1String("css") || suffix == QLatin1String("html");
}

bool acceptsDeflate(const QByteArray &header)
{
    for (const QByteArray &item : header.split(',')) {
        const QList<QByteArray> parts = item.split(';');
        if (parts.first().trimmed().toLower() != "deflate")
            continue;
        for (int i = 1; i < parts.size(); ++i) {
            const QByteArray parameter = parts.at(i).trimmed().toLower();
            if (parameter.startsWith("q=")) {
                bool ok = false;
                const double weight = parameter.mid(2).toDouble(&ok);
                return !ok || weight > 0;
            }
        }
        return true;
    }
    return false;
}

bool etagMatches(const QByteArray &header, const QByteArray &etag)
{
    for (const QByteArray &item : header.split(',')) {
        QByteArray candidate = item.trimmed();
        if (candidate == "*")
            return true;
        if (candidate.startsWith("W/"))
            candidate = candidate.mid(2);
        if (!candidate.isEmpty() && candidate == etag)
            return true;
    }
    return false;
}

bool ifRangeAllows(const QByteArray &ifRange, const QByteArray &etag, const QByteArray &lastModified)
{
    const QByteArray value = ifRange.trimmed();
    if (value.isEmpty())
        return true;
    return value.startsWith('"') ? value == etag : value == lastModified;
}

// Saturates instead of overflowing; false when text is not all digits.
bool parseDigits(const QByteArray &text, qint64 *value)
{
    if (text.isEmpty())
        return false;
    qint64 result = 0;
    for (const char c : text) {
        if (c < '0' || c > '9')
            return false;
        const int digit = c - '0';
        const qint64 maximum = std::numeric_limits<qint64>::max();
        result = result > (maximum - digit) / 10 ? maximum : result * 10 + digit;
    }
    *value = result;
    return true;
}

struct ByteRange
{
    enum class Kind { Ignore, Unsatisfiable, Satisfiable };
    Kind kind = Kind::Ignore;
    qint64 first = 0;
    qint64 last = 0;
};

// Only a single "bytes=a-b", "bytes=a-" or "bytes=-n" is honoured; anything else is
// ignored so the caller sends the whole file.
ByteRange parseRange(const QByteArray &header, qint64 size)
{
    const QByteArray value = header.trimmed();
    if (!value.startsWith("bytes="))
        return {};
    const QByteArray spec = value.mid(6).trimmed();
    const int dash = spec.indexOf('-');
    if (dash < 0 || spec.contains(','))
        return {};
    const QByteArray from = spec.left(dash).trimmed();
    const QByteArray to = spec.mid(dash + 1).trimmed();

    ByteRange range;
    qint64 number = 0;
    if (from.isEmpty()) {
        if (!parseDigits(to, &number))
            return {};
        if (number == 0 || size == 0) {
            range.kind = ByteRange::Kind::Unsatisfiable;
            return range;
        }
        range.first = qMax<qint64>(0, size - number);
        range.last = size - 1;
        range.kind = ByteRange::Kind::Satisfiable;
        return range;
    }
    if (!parseDigits(from, &range.first))
        return {};
    range.last = std::numeric_limits<qint64>::max();
    if (!to.isEmpty() && (!parseDigits(to, &range.last) || range.last < range.first))
        return {};
    if (range.first >= size) {
        range.kind = ByteRange::Kind::Unsatisfiable;
        return range;
    }
    range.last = qMin(range.last, size - 1);
    range.kind = ByteRange::Kind::Satisfiable;
    return range;
}
}

WebHostServer::WebHostServer(const WebHostOptions &options)
    : m_options(options)
{
    m_assetsRoot = m_options.webRoot + QStringLiteral("/assets");
    if (!m_options.mediaRoot.isEmpty()) {
        m_imageRoot = m_options.mediaRoot + QStringLiteral("/image");
        m_audioRoot = m_options.mediaRoot + QStringLiteral("/audio");
    }
}

WebHostServer::~WebHostServer()
{
    shutdown();
}

bool WebHostServer::initialize(QString *error)
{
    // Host header validation (DNS rebinding): the addresses this machine owns right now.
    const auto addLocal = [this](QHostAddress address) {
        address.setScopeId(QString());
        m_localAddresses.insert(address.toString());
    };
    addLocal(QHostAddress(QHostAddress::LocalHost));
    addLocal(QHostAddress(QHostAddress::LocalHostIPv6));
    const QList<QHostAddress> interfaceAddresses = QNetworkInterface::allAddresses();
    for (const QHostAddress &address : interfaceAddresses)
        addLocal(address);

    m_listener = new QTcpServer(this);
    connect(m_listener, &QTcpServer::newConnection, this, &WebHostServer::acceptConnections);
    if (!m_listener->listen(m_options.bindAddress, m_options.port)) {
        *error = QStringLiteral("cannot listen on %1:%2: %3")
            .arg(m_options.bindAddress.toString()).arg(m_options.port)
            .arg(m_listener->errorString());
        return false;
    }
    m_address = m_listener->serverAddress();
    m_port = m_listener->serverPort();
    precompress();
    return true;
}

void WebHostServer::shutdown()
{
    if (m_listener)
        m_listener->close();
    const QSet<WebHostConnection *> connections = m_connections;
    for (WebHostConnection *connection : connections)
        delete connection;
    m_connections.clear();
}

void WebHostServer::acceptConnections()
{
    while (QTcpSocket *socket = m_listener->nextPendingConnection()) {
        if (m_connections.size() >= MaxConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        auto *connection = new WebHostConnection(this, socket);
        m_connections.insert(connection);
        connect(connection, &QObject::destroyed, this,
            [this, connection] { m_connections.remove(connection); });
    }
}

// The first phone must not wait behind a multi-second compression of the WASM module.
void WebHostServer::precompress()
{
    QList<QStringList> targets;
    const QDir rules(m_options.webRoot + QStringLiteral("/rules"));
    const QStringList modules = rules.entryList(
        {QStringLiteral("*.wasm"), QStringLiteral("*.mjs")}, QDir::Files);
    for (const QString &name : modules)
        targets.append(QStringList{QStringLiteral("rules"), name});
    targets.append(QStringList{QStringLiteral("translations.json")});
    targets.append(QStringList{QStringLiteral("cards.json")});

    for (const QStringList &segments : std::as_const(targets)) {
        QFileInfo info;
        if (!WebHostPath::resolveFile(m_options.webRoot, segments, &info))
            continue;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly) || file.size() < CompressMinimumBytes)
            continue;
        deflated(info, &file, file.size(),
                 qMax<qint64>(0, info.lastModified().toMSecsSinceEpoch()));
    }
}

bool WebHostServer::hostAllowed(const QByteArray &hostHeader) const
{
    QByteArray host = hostHeader.trimmed();
    QByteArray portText;
    if (host.startsWith('[')) {
        const int close = host.indexOf(']');
        if (close < 0)
            return false;
        const QByteArray rest = host.mid(close + 1);
        if (!rest.isEmpty() && !rest.startsWith(':'))
            return false;
        portText = rest.mid(1);
        host = host.mid(1, close - 1);
    } else {
        const int colon = host.indexOf(':');
        if (colon >= 0) {
            if (host.indexOf(':', colon + 1) >= 0)
                return false;
            portText = host.mid(colon + 1);
            host.truncate(colon);
        }
    }
    if (host.isEmpty())
        return false;
    if (!portText.isEmpty()) {
        qint64 port = 0;
        if (!parseDigits(portText, &port) || port != m_port)
            return false;
    }
    if (host.toLower() == "localhost")
        return true;
    QHostAddress address;
    if (!address.setAddress(QString::fromLatin1(host)))
        return false;
    address.setScopeId(QString());
    return m_localAddresses.contains(address.toString());
}

WebHostResponse WebHostServer::errorResponse(int status)
{
    WebHostResponse response;
    response.status = status;
    response.bytes = QByteArray::number(status) + ' ' + webHostReason(status) + '\n';
    response.length = response.bytes.size();
    addHeader(response, "Content-Type", QByteArrayLiteral("text/plain; charset=utf-8"));
    addHeader(response, "Cache-Control", QByteArrayLiteral("no-store"));
    // Malformed requests leave the stream in an unknown state; a missing file does not.
    response.close = status == 400 || status == 431 || status == 505;
    return response;
}

WebHostResponse WebHostServer::handle(const WebHostRequest &request)
{
    if (request.method != "GET" && request.method != "HEAD") {
        WebHostResponse response = errorResponse(405);
        addHeader(response, "Allow", QByteArrayLiteral("GET, HEAD"));
        return response;
    }
    WebHostPath::Target target;
    if (!hostAllowed(request.host) || !WebHostPath::decodeTarget(request.target, &target))
        return errorResponse(400);
    return route(request, target);
}

WebHostResponse WebHostServer::route(const WebHostRequest &request,
                                     const WebHostPath::Target &target)
{
    const QStringList &segments = target.segments;
    const QString first = segments.value(0);
    const bool spaRoute = segments.isEmpty()
        || (segments.size() == 1 && first == QLatin1String("host"))
        || (segments.size() == 2 && first == QLatin1String("room") && isDigits(segments.at(1)));
    if (target.trailingSlash && !spaRoute)
        return errorResponse(400);

    QFileInfo info;
    FilePolicy policy;
    policy.immutable = WebHostPath::hasQueryParameter(target.query, "v");

    if (spaRoute) {
        if (!WebHostPath::resolveFile(m_options.webRoot, {QStringLiteral("index.html")}, &info))
            return errorResponse(404);
        policy.compressible = true;
        policy.immutable = false;
        return serveFile(request, info, policy);
    }
    if (segments.size() == 1 && first == QLatin1String("party.json"))
        return jsonResponse(m_options.partyJson, QByteArrayLiteral("no-store"));
    if (segments.size() == 1 && first == QLatin1String("game-ui-config.json"))
        return jsonResponse(m_options.uiConfigJson, QByteArrayLiteral("no-cache"));

    if (first == QLatin1String("rules") && segments.value(1) == QLatin1String("content")) {
        const QByteArray hash = segments.size() == 3 ? segments.at(2).toLatin1() : QByteArray();
        const QString path = isLowerHex64(hash) ? m_options.contentFiles.value(hash) : QString();
        info = QFileInfo(path);
        if (path.isEmpty() || !info.isFile())
            return errorResponse(404);
        policy.contentType = QByteArrayLiteral("application/octet-stream");
        policy.immutable = true;
        return serveFile(request, info, policy);
    }
    if (first == QLatin1String("assets") && segments.size() > 1) {
        const QStringList relative = segments.mid(1);
        const bool packaged = WebHostPath::resolveFile(m_assetsRoot, relative, &info);
        // The install tree's image/ folder is served for pictures only.
        if (!packaged && (!isImageFile(segments.last())
                          || !WebHostPath::resolveFile(m_imageRoot, relative, &info)))
            return errorResponse(404);
        policy.compressible = packaged;
        policy.immutable = policy.immutable || (packaged && looksHashed(info.fileName()));
        return serveFile(request, info, policy);
    }
    if (first == QLatin1String("audio") && segments.size() > 1) {
        if (!isAudioFile(segments.last())
            || !WebHostPath::resolveFile(m_audioRoot, segments.mid(1), &info))
            return errorResponse(404);
        policy.ranges = true;
        return serveFile(request, info, policy);
    }
    if (first == QLatin1String("packages") && segments.size() > 1) {
        const QStringList relative = segments.mid(1);
        if (!isPackagePath(relative) || !isPackageFile(relative.last())
            || !WebHostPath::resolveFile(m_options.packagesRoot, relative, &info))
            return errorResponse(404);
        policy.ranges = true;
        return serveFile(request, info, policy);
    }

    if (!WebHostPath::resolveFile(m_options.webRoot, segments, &info))
        return errorResponse(404);
    policy.compressible = true;
    if (segments.size() == 1 && info.fileName().compare(QLatin1String("index.html"), Qt::CaseInsensitive) == 0)
        policy.immutable = false;
    return serveFile(request, info, policy);
}

WebHostResponse WebHostServer::jsonResponse(const QByteArray &body,
                                            const QByteArray &cacheControl) const
{
    WebHostResponse response;
    response.status = 200;
    response.bytes = body;
    response.length = body.size();
    addHeader(response, "Content-Type", QByteArrayLiteral("application/json"));
    addHeader(response, "Cache-Control", cacheControl);
    return response;
}

WebHostResponse WebHostServer::serveFile(const WebHostRequest &request, const QFileInfo &info,
                                         const FilePolicy &policy)
{
    auto file = std::make_unique<QFile>(info.absoluteFilePath());
    if (!file->open(QIODevice::ReadOnly))
        return errorResponse(404);
    const qint64 size = file->size();
    const qint64 modified = qMax<qint64>(0, info.lastModified().toMSecsSinceEpoch());

    const bool eligible = policy.compressible && size >= CompressMinimumBytes
        && isCompressibleSuffix(info.suffix().toLower());
    std::shared_ptr<const QByteArray> compressed;
    if (eligible && acceptsDeflate(request.acceptEncoding))
        compressed = deflated(info, file.get(), size, modified);

    QByteArray etag = '"' + QByteArray::number(size, 16) + '-' + QByteArray::number(modified, 16);
    etag += compressed ? "-d\"" : "\"";
    const QByteArray lastModified = webHostHttpDate(modified);

    WebHostResponse response;
    addHeader(response, "ETag", etag);
    addHeader(response, "Last-Modified", lastModified);
    addHeader(response, "Cache-Control",
              policy.immutable ? ImmutableCache : QByteArrayLiteral("no-cache"));
    if (eligible)
        addHeader(response, "Vary", QByteArrayLiteral("Accept-Encoding"));
    if (policy.ranges)
        addHeader(response, "Accept-Ranges", QByteArrayLiteral("bytes"));
    if (etagMatches(request.ifNoneMatch, etag)) {
        response.status = 304;
        return response;
    }
    addHeader(response, "Content-Type", policy.contentType.isEmpty()
        ? WebHostPath::contentType(info.fileName()) : policy.contentType);

    if (policy.ranges && !request.range.isEmpty()
        && ifRangeAllows(request.ifRange, etag, lastModified)) {
        const ByteRange range = parseRange(request.range, size);
        if (range.kind == ByteRange::Kind::Unsatisfiable) {
            WebHostResponse unsatisfiable = errorResponse(416);
            addHeader(unsatisfiable, "Content-Range", "bytes */" + QByteArray::number(size));
            return unsatisfiable;
        }
        if (range.kind == ByteRange::Kind::Satisfiable) {
            response.status = 206;
            addHeader(response, "Content-Range", "bytes " + QByteArray::number(range.first)
                + '-' + QByteArray::number(range.last) + '/' + QByteArray::number(size));
            response.offset = range.first;
            response.length = range.last - range.first + 1;
            response.file = std::move(file);
            return response;
        }
    }

    response.status = 200;
    if (compressed) {
        addHeader(response, "Content-Encoding", QByteArrayLiteral("deflate"));
        addHeader(response, "X-Uncompressed-Length", QByteArray::number(size));
        response.length = compressed->size();
        response.shared = std::move(compressed);
    } else {
        response.length = size;
        response.file = std::move(file);
    }
    return response;
}

std::shared_ptr<const QByteArray> WebHostServer::deflated(const QFileInfo &info, QFile *file,
                                                          qint64 size, qint64 modified)
{
    const QString key = info.absoluteFilePath();
    const auto cached = m_compressed.constFind(key);
    if (cached != m_compressed.constEnd() && cached->size == size && cached->modified == modified)
        return cached->data;

    if (!file->seek(0))
        return nullptr;
    const QByteArray bytes = file->readAll();
    // A file that changed while it was read is sent as is rather than cached.
    if (bytes.size() != size)
        return nullptr;
    QByteArray packed = qCompress(bytes, DeflateLevel);
    if (packed.size() <= 4)
        return nullptr;
    // qCompress prefixes the original length; HTTP "deflate" is the bare zlib stream.
    packed.remove(0, 4);
    auto data = std::make_shared<const QByteArray>(std::move(packed));
    m_compressed.insert(key, CompressedFile{size, modified, data});
    return data;
}
