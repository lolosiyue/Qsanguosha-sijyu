#include "server-health.h"
#include "server-admin.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QTcpSocket>
#include <QTimer>

#include <utility>

namespace
{
constexpr int MaxHeaderBytes = 8192;
constexpr int MaxConnections = 32;
constexpr int RequestTimeoutMs = 5000;

QByteArray tokenDigest(const QByteArray &token)
{
    return QCryptographicHash::hash(token, QCryptographicHash::Sha256);
}

bool matchesToken(const QByteArray &candidate, const QByteArray &expectedDigest)
{
    const QByteArray digest = tokenDigest(candidate);
    unsigned char difference = 0;
    for (int i = 0; i < digest.size(); ++i)
        difference |= digest.at(i) ^ expectedDigest.at(i);
    return difference == 0;
}

void respond(QTcpSocket *socket, const QByteArray &status, bool head = false,
             const QByteArray &body = {}, const QByteArray &extraHeaders = {},
             const QByteArray &contentType = {})
{
    QByteArray response = "HTTP/1.1 " + status
        + "\r\nConnection: close\r\nCache-Control: no-store\r\n";
    if (!contentType.isEmpty())
        response += "Content-Type: " + contentType + "\r\n";
    response += "Content-Length: "
        + QByteArray::number(body.size()) + "\r\n" + extraHeaders + "\r\n";
    if (!head)
        response += body;
    socket->write(response);
    socket->disconnectFromHost();
}

bool openHealthUi(QFile &file)
{
    const QString path = QStringLiteral("src/server/health-ui/index.html");
    file.setFileName(QDir::current().absoluteFilePath(path));
    if (file.open(QIODevice::ReadOnly))
        return true;

    QDir directory(QCoreApplication::applicationDirPath());
#ifdef QSAN_BIN_TO_DATA_RELATIVE
    file.setFileName(directory.absoluteFilePath(
        QStringLiteral(QSAN_BIN_TO_DATA_RELATIVE "/health-ui/index.html")));
    if (file.open(QIODevice::ReadOnly))
        return true;
#endif
    do {
        file.setFileName(directory.absoluteFilePath(path));
        if (file.open(QIODevice::ReadOnly))
            return true;
    } while (!directory.isRoot() && directory.cdUp());
    return false;
}
}

ServerHealth::ServerHealth(std::function<Status()> status,
                           std::function<ServerStatusSnapshot()> serverSnapshot,
                           std::function<QList<RoomStatusSnapshot>()> roomSnapshots)
    : m_status(std::move(status))
    , m_serverSnapshot(std::move(serverSnapshot))
    , m_roomSnapshots(std::move(roomSnapshots))
{
    startServerAdmin(&m_listener, m_serverSnapshot());
    QObject::connect(&m_listener, &QTcpServer::newConnection, &m_listener,
                     [this]() { acceptConnection(); });
}

bool ServerHealth::listen(const QString &address, quint16 port, const QByteArray &token)
{
    if (port == 0 || token.isEmpty())
        return true;

    QHostAddress bindAddress;
    if (address == QLatin1String("any"))
        bindAddress = QHostAddress::Any;
    else if (address == QLatin1String("any-ipv4"))
        bindAddress = QHostAddress::AnyIPv4;
    else if (address == QLatin1String("any-ipv6"))
        bindAddress = QHostAddress::AnyIPv6;
    else if (!bindAddress.setAddress(address))
        return false;

    m_tokenDigest = tokenDigest(token);
    return m_listener.listen(bindAddress, port);
}

void ServerHealth::acceptConnection()
{
    while (QTcpSocket *socket = m_listener.nextPendingConnection()) {
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        if (m_listener.findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly).size()
            > MaxConnections) {
            socket->abort();
            continue;
        }

        socket->setReadBufferSize(MaxHeaderBytes);
        QTimer::singleShot(RequestTimeoutMs, socket, &QTcpSocket::abort);
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [this, socket]() { readRequest(socket); });
        readRequest(socket);
    }
}

void ServerHealth::readRequest(QTcpSocket *socket)
{
    if (socket->state() != QAbstractSocket::ConnectedState)
        return;

    const QByteArray request = socket->peek(MaxHeaderBytes);
    const auto headerEnd = request.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (request.size() == MaxHeaderBytes)
            respond(socket, "431 Request Header Fields Too Large");
        return;
    }

    const auto lines = request.left(headerEnd).split('\n');
    const auto firstLine = lines.first().trimmed().split(' ');
    const bool head = firstLine.first() == "HEAD";
    if (firstLine.size() != 3 || (firstLine.at(2) != "HTTP/1.1" && firstLine.at(2) != "HTTP/1.0"))
        return respond(socket, "400 Bad Request", head);

    const QByteArray &target = firstLine.at(1);
    const auto query = target.indexOf('?');
    const QByteArray path = query < 0 ? target : target.left(query);
    const bool live = path == "/health/live";
    const bool ui = path == "/health/ui" || path == "/health/ui/";
    const bool summary = path == "/status";
    const bool rooms = path == "/status/rooms" || path == "/status/rooms/";
    if (!live && !ui && !summary && !rooms && path != "/health" && path != "/health/ready")
        return respond(socket, "404 Not Found", head);

    bool authorizationSeen = false;
    bool healthTokenSeen = false;
    bool authorized = false;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray &line = lines.at(i);
        const auto separator = line.indexOf(':');
        if (separator <= 0 || line.startsWith(' ') || line.startsWith('\t'))
            return respond(socket, "400 Bad Request", head);

        const QByteArray name = line.left(separator).toLower();
        const QByteArray value = line.mid(separator + 1).trimmed();
        if (name == "authorization" && !authorizationSeen) {
            authorizationSeen = true;
            if (value.left(7).toLower() == "bearer ")
                authorized |= matchesToken(value.mid(7), m_tokenDigest);
            else if (value.left(6).toLower() == "basic ") {
                const QByteArray encoded = value.mid(6);
                const QByteArray credentials = QByteArray::fromBase64(encoded);
                const auto colon = credentials.indexOf(':');
                if (colon >= 0 && credentials.toBase64() == encoded)
                    authorized |= matchesToken(credentials.mid(colon + 1), m_tokenDigest);
            }
        } else if (name == "x-health-token" && !healthTokenSeen) {
            healthTokenSeen = true;
            authorized |= matchesToken(value, m_tokenDigest);
        } else if (name == "authorization" || name == "x-health-token") {
            return respond(socket, "400 Bad Request", head);
        }
    }

    if (!authorized)
        return respond(socket, "401 Unauthorized", head, {}, "WWW-Authenticate: Basic realm=\"Qsanguosha health\"\r\n");
    if (!head && firstLine.first() != "GET")
        return respond(socket, "405 Method Not Allowed", false, {}, "Allow: GET, HEAD\r\n");
    if (ui) {
        QFile file;
        if (!openHealthUi(file))
            return respond(socket, "404 Not Found", head);
        return respond(socket, "200 OK", head, file.readAll(), {}, "text/html; charset=utf-8");
    }

    if (summary || rooms) {
        const QJsonObject snapshot = summary ? serverStatusJson(m_serverSnapshot())
                                             : roomSnapshotsJson(m_roomSnapshots());
        return respond(socket, "200 OK", head, QJsonDocument(snapshot).toJson(QJsonDocument::Compact),
                       {}, "application/json");
    }

    const Status status = m_status();
    const bool ready = status.ready && !status.maintenance;
    const QByteArray body = QJsonDocument(QJsonObject{
        {QStringLiteral("live"), true},
        {QStringLiteral("ready"), ready},
        {QStringLiteral("maintenance"), status.maintenance},
    }).toJson(QJsonDocument::Compact);
    respond(socket, live || ready ? "200 OK" : "503 Service Unavailable", head,
            body, {}, "application/json");
}
