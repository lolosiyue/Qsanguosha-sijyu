#ifndef QSAN_WEB_HOST_HTTP_H
#define QSAN_WEB_HOST_HTTP_H

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QList>
#include <QLocale>
#include <QPair>
#include <QTimeZone>

#include <memory>

// The request head, reduced to what the host acts on.
struct WebHostRequest
{
    QByteArray method;
    QByteArray target;
    int minorVersion = 1;
    // The connection must close after this response (client asked, or HTTP/1.0).
    bool close = false;
    QByteArray host;
    QByteArray acceptEncoding;
    QByteArray ifNoneMatch;
    QByteArray ifRange;
    QByteArray range;
};

struct WebHostResponse
{
    int status = 500;
    // Content-Length, Date, Connection and nosniff are added when the response is sent.
    QList<QPair<QByteArray, QByteArray>> headers;
    // At most one body source. offset is the first byte read from shared or file.
    QByteArray bytes;
    std::shared_ptr<const QByteArray> shared;
    std::unique_ptr<QFile> file;
    qint64 offset = 0;
    // Length of the body this response describes; HEAD sends the headers only.
    qint64 length = 0;
    bool close = false;
};

inline const char *webHostReason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 206: return "Partial Content";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 416: return "Range Not Satisfiable";
    case 431: return "Request Header Fields Too Large";
    case 505: return "HTTP Version Not Supported";
    default: return "Internal Server Error";
    }
}

inline QByteArray webHostHttpDate(qint64 msecsSinceEpoch)
{
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(msecsSinceEpoch, QTimeZone::utc());
    return QLocale::c().toString(time, QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'")).toLatin1();
}

#endif
