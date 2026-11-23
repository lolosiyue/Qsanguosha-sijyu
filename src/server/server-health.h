#ifndef QSAN_SERVER_HEALTH_H
#define QSAN_SERVER_HEALTH_H

#include <QByteArray>
#include <QTcpServer>

#include <functional>

class ServerHealth
{
public:
    struct Status
    {
        bool ready;
        bool maintenance;
    };

    explicit ServerHealth(std::function<Status()> status);
    bool listen(const QString &address, quint16 port, const QByteArray &token);

private:
    void acceptConnection();
    void readRequest(QTcpSocket *socket);

    std::function<Status()> m_status;
    QByteArray m_tokenDigest;
    QTcpServer m_listener;
};

#endif
