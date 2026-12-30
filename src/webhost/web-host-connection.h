#ifndef QSAN_WEB_HOST_CONNECTION_H
#define QSAN_WEB_HOST_CONNECTION_H

#include "web-host-http.h"

#include <QObject>

#include <memory>

class QTcpSocket;
class QTimer;
class WebHostServer;

// One accepted HTTP/1.1 connection: parses pipelined request heads one at a time, asks
// the server for a response and streams its body without queueing more than a bounded
// amount in the socket. Deletes itself when the socket disconnects or goes idle.
class WebHostConnection : public QObject
{
    Q_OBJECT

public:
    WebHostConnection(WebHostServer *server, QTcpSocket *socket);

private:
    enum class Parse { NeedMore, Request, Error };

    void process();
    void pump();
    Parse parseHead(WebHostRequest *request, WebHostResponse *error);
    void send(WebHostResponse &&response, bool headOnly, bool close);
    void finishBody();
    void abortConnection();

    WebHostServer *m_server;
    QTcpSocket *m_socket;
    QTimer *m_idle;
    QByteArray m_buffer;
    // Body of the response being streamed.
    std::unique_ptr<QFile> m_file;
    std::shared_ptr<const QByteArray> m_shared;
    qint64 m_offset = 0;
    qint64 m_remaining = 0;
    bool m_streaming = false;
    bool m_closeAfter = false;
    bool m_closing = false;
};

#endif
