#ifndef QSAN_SERVER_STATUS_H
#define QSAN_SERVER_STATUS_H

#include <QtCore>

struct ServerStatusSnapshot
{
    qint64 uptimeMs = 0;
    QString bindAddress;
    quint16 port = 0;
    quint16 websocketPort = 0;
    QString gameMode;
    int roomCount = 0;
    int gamesRunning = 0;
    int playerCount = 0;
    int onlineCount = 0;
    int robotCount = 0;
    bool aiEnabled = false;
    bool luaEnabled = false;
    bool maintenance = false;
};

struct RoomStatusSnapshot
{
    int id = -1;
    QString state;
    QString gameMode;
    int playerCount = 0;
    int playerCapacity = 0;
    qint64 uptimeMs = -1;
};

struct PlayerStatusSnapshot
{
    QString id;
    QString name;
    QString ip;
    int roomId = -1;
    QString state;
};

inline QJsonObject serverStatusJson(const ServerStatusSnapshot &snapshot)
{
    return {
        {QStringLiteral("uptime_ms"), double(snapshot.uptimeMs)},
        {QStringLiteral("game_mode"), snapshot.gameMode},
        {QStringLiteral("rooms"), snapshot.roomCount},
        {QStringLiteral("games_running"), snapshot.gamesRunning},
        {QStringLiteral("players"), snapshot.playerCount},
        {QStringLiteral("online"), snapshot.onlineCount},
        {QStringLiteral("robots"), snapshot.robotCount},
        {QStringLiteral("maintenance"), snapshot.maintenance},
    };
}

inline QJsonObject roomSnapshotsJson(const QList<RoomStatusSnapshot> &rooms)
{
    QJsonArray items;
    for (const RoomStatusSnapshot &room : rooms) {
        items.append(QJsonObject {
            {QStringLiteral("id"), room.id},
            {QStringLiteral("state"), room.state},
            {QStringLiteral("game_mode"), room.gameMode},
            {QStringLiteral("players"), room.playerCount},
            {QStringLiteral("capacity"), room.playerCapacity},
            {QStringLiteral("uptime_ms"), room.uptimeMs >= 0
                ? QJsonValue(double(room.uptimeMs)) : QJsonValue(QJsonValue::Null)},
        });
    }
    return {{QStringLiteral("rooms"), items}};
}

#endif
