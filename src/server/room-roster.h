#ifndef ROOM_ROSTER_H
#define ROOM_ROSTER_H

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

class ServerPlayer;

class RoomRoster
{
public:
    void add(ServerPlayer *player);
    void remove(ServerPlayer *player);
    void insertAfter(ServerPlayer *before, ServerPlayer *player, bool addToAlive);
    void replacePlayers(const QList<ServerPlayer *> &players);

    QList<ServerPlayer *> players() const;
    QList<ServerPlayer *> alivePlayers() const;
    int aliveCount() const;
    bool hasAlivePlayerMark(const QString &mark) const;

    QList<ServerPlayer *> orderedFrom(ServerPlayer *current, bool includeDead) const;
    enum class MarkTest { Positive, Nonzero };
    static ServerPlayer *firstMarked(const QList<ServerPlayer *> &seats, const QString &mark, MarkTest test);
    enum class Order { Seats, CardTargets };
    static const QHash<ServerPlayer *, qsizetype> &actionOrder(const QList<ServerPlayer *> &seats,
                                                             Order order = Order::Seats);
    static QStringList targetNames(const QList<ServerPlayer *> &targets);
    static int seatCountBetween(const QList<ServerPlayer *> &alive, int from, int to);
    static QStringList namesBetweenSeats(const QList<ServerPlayer *> &alive, int from, int to);
    // Duplicate names map to null. The next lookup can replace the index.
    static const QHash<QString, ServerPlayer *> &playersByName(const QList<ServerPlayer *> &players);
    static QList<ServerPlayer *> playersWithTag(const QList<ServerPlayer *> &seats,
                                               const QString &prefix, const QString &key);
    QList<ServerPlayer *> otherPlayers(ServerPlayer *current, ServerPlayer *except, bool includeDead) const;

    ServerPlayer *findByFlag(const QString &flag, ServerPlayer *current, bool partial) const;
    ServerPlayer *findByGeneral(const QString &generalName, bool includeDead) const;
    ServerPlayer *findByObjectName(const QString &objectName, ServerPlayer *current, bool includeDead) const;
    QList<ServerPlayer *> findBySkill(const QString &skillName, ServerPlayer *current) const;
    ServerPlayer *findFirstBySkill(const QString &skillName, ServerPlayer *current, bool includeLose) const;

    QList<ServerPlayer *> pathBetween(ServerPlayer *from, ServerPlayer *to,
                                      bool includeFrom, bool includeTo) const;
    QList<ServerPlayer *> clockwisePath(ServerPlayer *from, ServerPlayer *to,
                                        bool includeFrom, bool includeTo) const;
    QList<ServerPlayer *> counterclockwisePath(ServerPlayer *from, ServerPlayer *to,
                                               bool includeFrom, bool includeTo) const;

    QList<ServerPlayer *> alivePlayersAfter(ServerPlayer *player) const;
    void removeAlive(ServerPlayer *player);
    void resetAliveToPlayers();
    void rebuildAlive();
    void reseatAlive();

    void swapSeats(ServerPlayer *first, ServerPlayer *second);
    void adjustSeats(bool keepOriginalStart);
    void reversePlayOrder();
    bool isPlayOrderReversed() const;

private:
    void relinkPlayers();
    void invalidateMembership();

    QList<ServerPlayer *> m_players;
    QList<ServerPlayer *> m_alivePlayers;
    // Seat changes replace the source order. Life changes also invalidate the living subset.
    mutable QList<ServerPlayer *> m_orderedSource;
    mutable QList<ServerPlayer *> m_orderedPlayers;
    mutable QList<ServerPlayer *> m_orderedLiving;
    mutable quint64 m_orderedLifeGeneration = 0;
    mutable QList<ServerPlayer *> m_flagLookupSeats;
    mutable quint64 m_flagLookupGeneration = 0;
    struct MarkLookup {
        struct Entry { quint64 version; ServerPlayer *first; };
        QList<ServerPlayer *> seats;
        QHash<QString, Entry> entries;
        ServerPlayer *find(const QList<ServerPlayer *> &order, const QString &mark, MarkTest test);
    };
    mutable MarkLookup m_aliveMarks;
    mutable QHash<QString, ServerPlayer *> m_exactFlags;
    mutable QHash<QString, ServerPlayer *> m_partialFlags;
    mutable ServerPlayer *m_orderedCurrent = nullptr;
    bool m_playOrderReversed = false;
};

#endif
