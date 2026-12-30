#ifndef QSAN_SERVER_HEALTH_H
#define QSAN_SERVER_HEALTH_H

#include "server-status.h"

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

    ServerHealth(std::function<Status()> status,
                 std::function<ServerStatusSnapshot()> serverSnapshot,
                 std::function<QList<RoomStatusSnapshot>()> roomSnapshots);
    bool listen(const QString &address, quint16 port, const QByteArray &token);

private:
    void acceptConnection();
    void readRequest(QTcpSocket *socket);

    std::function<Status()> m_status;
    std::function<ServerStatusSnapshot()> m_serverSnapshot;
    std::function<QList<RoomStatusSnapshot>()> m_roomSnapshots;
    QByteArray m_tokenDigest;
    QTcpServer m_listener;
};

#endif
