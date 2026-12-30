#include "web-host-connection.h"

#include "web-host-server.h"

#include <QDebug>
#include <QTcpSocket>
#include <QTimer>

namespace
{
constexpr int MaxHeadBytes = 16 * 1024;
// Bounds what the socket buffers on its own, so a client cannot make us hold more
// than a few requests ahead.
constexpr int ReadBufferBytes = 64 * 1024;
constexpr qint64 ChunkBytes = 256 * 1024;
// Body chunks are queued only while the socket holds less than this.
constexpr qint64 HighWaterBytes = 1024 * 1024;
constexpr int IdleTimeoutMs = 15000;

bool isTokenChar(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c != '\0' && QByteArrayView("!#$%&'*+-.^_`|~").contains(c));
}

bool isToken(const QByteArray &text)
{
    if (text.isEmpty())
        return false;
    for (const char c : text) {
        if (!isTokenChar(c))
            return false;
    }
    return true;
}

// Control characters other than HTAB, which header values may carry.
bool hasControl(const QByteArray &text)
{
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == 0x7F)
            return true;
    }
    return false;
}

bool isZero(const QByteArray &digits)
{
    if (digits.isEmpty())
        return false;
    for (const char c : digits) {
        if (c != '0')
            return false;
    }
    return true;
}

void appendList(QByteArray &target, const QByteArray &value)
{
    if (!target.isEmpty())
        target += ", ";
    target += value;
}

QList<QByteArray> splitLines(const QByteArray &head)
{
    QList<QByteArray> lines;
    int start = 0;
    for (;;) {
        const int end = head.indexOf("\r\n", start);
        if (end < 0) {
            lines.append(head.mid(start));
            return lines;
        }
        lines.append(head.mid(start, end - start));
        start = end + 2;
    }
}
}

WebHostConnection::WebHostConnection(WebHostServer *server, QTcpSocket *socket)
    : QObject(server), m_server(server), m_socket(socket), m_idle(new QTimer(this))
{
    m_socket->setParent(this);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_socket->setReadBufferSize(ReadBufferBytes);
    m_idle->setSingleShot(true);
    m_idle->setInterval(IdleTimeoutMs);
    connect(m_idle, &QTimer::timeout, this, &WebHostConnection::abortConnection);
    connect(m_socket, &QTcpSocket::readyRead, this, [this] {
        m_idle->start();
        process();
    });
    connect(m_socket, &QTcpSocket::bytesWritten, this, [this] {
        m_idle->start();
        pump();
        process();
    });
    connect(m_socket, &QTcpSocket::disconnected, this, &QObject::deleteLater);
    m_idle->start();
}

void WebHostConnection::process()
{
    // Pipelined requests are answered strictly in order: nothing is parsed while a body is
    // still streaming or the socket is backed up.
    while (!m_closing && !m_streaming && m_socket->bytesToWrite() < HighWaterBytes) {
        WebHostRequest request;
        WebHostResponse error;
        const Parse state = parseHead(&request, &error);
        if (state == Parse::NeedMore) {
            if (m_socket->bytesAvailable() == 0)
                return;
            m_buffer += m_socket->readAll();
            continue;
        }
        if (state == Parse::Error) {
            send(std::move(error), false, true);
            return;
        }
        WebHostResponse response = m_server->handle(request);
        qDebug("web-host %s %s -> %d", request.method.constData(),
               request.target.left(200).constData(), response.status);
        send(std::move(response), request.method == "HEAD", request.close);
    }
}

WebHostConnection::Parse WebHostConnection::parseHead(WebHostRequest *request,
                                                      WebHostResponse *error)
{
    int skip = 0;
    while (m_buffer.size() - skip >= 2 && m_buffer.at(skip) == '\r' && m_buffer.at(skip + 1) == '\n')
        skip += 2;
    m_buffer.remove(0, skip);

    const int headEnd = m_buffer.indexOf("\r\n\r\n");
    if (headEnd < 0) {
        if (m_buffer.size() <= MaxHeadBytes)
            return Parse::NeedMore;
        *error = WebHostServer::errorResponse(431);
        return Parse::Error;
    }
    if (headEnd + 4 > MaxHeadBytes) {
        *error = WebHostServer::errorResponse(431);
        return Parse::Error;
    }
    const QList<QByteArray> lines = splitLines(m_buffer.left(headEnd));
    m_buffer.remove(0, headEnd + 4);

    const auto reject = [error](int status) {
        *error = WebHostServer::errorResponse(status);
        return Parse::Error;
    };

    const QByteArray &requestLine = lines.first();
    const QList<QByteArray> parts = requestLine.split(' ');
    if (hasControl(requestLine) || parts.size() != 3 || !isToken(parts.at(0))
        || parts.at(1).isEmpty())
        return reject(400);
    const QByteArray &version = parts.at(2);
    if (version == "HTTP/1.1")
        request->minorVersion = 1;
    else if (version == "HTTP/1.0")
        request->minorVersion = 0;
    else
        return reject(version.startsWith("HTTP/") ? 505 : 400);
    request->method = parts.at(0);
    request->target = parts.at(1);

    bool hostSeen = false;
    bool lengthSeen = false;
    bool closeRequested = false;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray &line = lines.at(i);
        // No obsolete line folding, no malformed field names.
        if (line.isEmpty() || line.at(0) == ' ' || line.at(0) == '\t')
            return reject(400);
        const int colon = line.indexOf(':');
        if (colon <= 0)
            return reject(400);
        const QByteArray name = line.left(colon);
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (!isToken(name) || hasControl(value))
            return reject(400);

        const QByteArray lower = name.toLower();
        if (lower == "host") {
            if (hostSeen)
                return reject(400);
            hostSeen = true;
            request->host = value;
        } else if (lower == "content-length") {
            // Requests never carry a body.
            if (lengthSeen || !isZero(value))
                return reject(400);
            lengthSeen = true;
        } else if (lower == "transfer-encoding") {
            return reject(400);
        } else if (lower == "connection") {
            for (const QByteArray &token : value.split(',')) {
                if (token.trimmed().toLower() == "close")
                    closeRequested = true;
            }
        } else if (lower == "accept-encoding") {
            appendList(request->acceptEncoding, value);
        } else if (lower == "if-none-match") {
            appendList(request->ifNoneMatch, value);
        } else if (lower == "if-range") {
            appendList(request->ifRange, value);
        } else if (lower == "range") {
            appendList(request->range, value);
        }
    }
    request->close = closeRequested || request->minorVersion == 0;
    return Parse::Request;
}

void WebHostConnection::send(WebHostResponse &&response, bool headOnly, bool close)
{
    close = close || response.close;
    QByteArray head = "HTTP/1.1 " + QByteArray::number(response.status) + ' '
        + webHostReason(response.status) + "\r\n";
    head += "Date: " + webHostHttpDate(QDateTime::currentMSecsSinceEpoch()) + "\r\n";
    head += "X-Content-Type-Options: nosniff\r\n";
    for (const auto &header : std::as_const(response.headers))
        head += header.first + ": " + header.second + "\r\n";
    if (response.status != 304)
        head += "Content-Length: " + QByteArray::number(response.length) + "\r\n";
    if (close)
        head += "Connection: close\r\n";
    head += "\r\n";
    m_socket->write(head);
    m_closeAfter = close;

    if (headOnly || response.status == 304 || response.length == 0) {
        finishBody();
        return;
    }
    if (!response.bytes.isEmpty()) {
        m_socket->write(response.bytes);
        finishBody();
        return;
    }
    m_file = std::move(response.file);
    m_shared = std::move(response.shared);
    m_offset = response.offset;
    m_remaining = response.length;
    if (m_file && !m_file->seek(m_offset)) {
        abortConnection();
        return;
    }
    m_streaming = true;
    pump();
}

void WebHostConnection::pump()
{
    if (!m_streaming)
        return;
    while (m_remaining > 0 && m_socket->bytesToWrite() < HighWaterBytes) {
        const qint64 count = qMin(ChunkBytes, m_remaining);
        qint64 written = -1;
        if (m_file) {
            const QByteArray chunk = m_file->read(count);
            // The file shrank after Content-Length was sent; the response cannot be completed.
            if (chunk.size() != count) {
                abortConnection();
                return;
            }
            written = m_socket->write(chunk);
        } else {
            written = m_socket->write(m_shared->constData() + m_offset, count);
            m_offset += count;
        }
        // The peer is gone; do not read the rest of a large file into a dead socket.
        if (written != count) {
            abortConnection();
            return;
        }
        m_remaining -= count;
    }
    if (m_remaining == 0)
        finishBody();
}

void WebHostConnection::finishBody()
{
    m_streaming = false;
    m_file.reset();
    m_shared.reset();
    m_remaining = 0;
    if (m_closeAfter) {
        m_closing = true;
        // Flushes what is queued, then closes.
        m_socket->disconnectFromHost();
    }
}

void WebHostConnection::abortConnection()
{
    m_closing = true;
    m_streaming = false;
    m_socket->abort();
    deleteLater();
}
