#include "room-roster.h"

#include "engine.h"

#include "serverplayer.h"
#include "skill-owner-index.h"

#include <QStringList>
#include <QVector>
#include <algorithm>

void RoomRoster::add(ServerPlayer *player)
{
    m_players << player;
    invalidateMembership();
}

void RoomRoster::remove(ServerPlayer *player)
{
    m_players.removeOne(player);
    m_alivePlayers.removeOne(player);
    invalidateMembership();
}

void RoomRoster::insertAfter(ServerPlayer *before, ServerPlayer *player, bool addToAlive)
{
    const int offset = m_playOrderReversed ? 0 : 1;
    m_players.insert(m_players.indexOf(before) + offset, player);
    if (addToAlive)
        m_alivePlayers.insert(m_alivePlayers.indexOf(before) + offset, player);
    // Keep dead seats in the ring and honor the current play direction.
    relinkPlayers();
    invalidateMembership();
}

void RoomRoster::replacePlayers(const QList<ServerPlayer *> &players)
{
    m_players = players;
    rebuildAlive();
    relinkPlayers();
    invalidateMembership();
}

QList<ServerPlayer *> RoomRoster::players() const
{
    return m_players;
}

QList<ServerPlayer *> RoomRoster::alivePlayers() const
{
    return m_alivePlayers;
}

int RoomRoster::aliveCount() const
{
    return m_alivePlayers.count();
}

QList<ServerPlayer *> RoomRoster::orderedFrom(ServerPlayer *current, bool includeDead) const
{
    if (!current)
        return m_players;

    if (m_orderedCurrent != current || m_orderedSource != m_players) {
        const int index = m_players.indexOf(current);
        if (index < 0)
            return m_players;

        m_orderedPlayers = m_players.mid(index);
        m_orderedPlayers.append(m_players.mid(0, index));
        m_orderedSource = m_players;
        m_orderedCurrent = current;
        m_orderedLifeGeneration = 0;
    }
    if (includeDead) return m_orderedPlayers;

    // Death/revival can precede rebuildAlive(). Follow the live flags used by
    // the original query, including a change inside a nested skill callback.
    const quint64 generation = Player::lifeGeneration();
    if (m_orderedLifeGeneration != generation) {
        const auto dead = [](const ServerPlayer *player) { return !player->isAlive(); };
        m_orderedLiving = m_orderedPlayers;
        if (std::any_of(m_orderedPlayers.cbegin(), m_orderedPlayers.cend(), dead))
            m_orderedLiving.erase(std::remove_if(m_orderedLiving.begin(), m_orderedLiving.end(), dead), m_orderedLiving.end());
        m_orderedLifeGeneration = generation;
    }
    return m_orderedLiving;
}

const QHash<ServerPlayer *, qsizetype> &RoomRoster::actionOrder(const QList<ServerPlayer *> &seats, Order order)
{
    // A single TargetConfirmed dispatch can alternate between both lists on
    // every seat. Pin each order independently, including duplicates.
    struct Ranks {
        QList<ServerPlayer *> roster;
        QHash<ServerPlayer *, qsizetype> positions;
    };
    static thread_local Ranks seatsIndex, targetsIndex;
    auto &index = order == Order::CardTargets ? targetsIndex : seatsIndex;
    auto &roster = index.roster;
    auto &positions = index.positions;
    if (!roster.isSharedWith(seats) || roster.size() != seats.size()) {
        positions.clear();
        positions.reserve(seats.size());
        // The first occurrence wins, as in QList::indexOf.
        for (qsizetype i = seats.size(); i > 0; --i)
            positions.insert(seats.at(i - 1), i - 1);
        roster = seats;
    }
    return positions;
}

namespace {
// Lua's % gives a nonnegative residue even for a destination before the
// origin. Reduce the seats separately to avoid signed subtraction overflow.
int seatResidue(int seat, int count)
{
    const int residue = seat % count;
    return residue < 0 ? residue + count : residue;
}
}

int RoomRoster::seatCountBetween(const QList<ServerPlayer *> &alive, int from, int to)
{
    const int count = int(alive.size());
    if (!count) return 0;
    const int start = seatResidue(from, count), end = seatResidue(to, count);
    if (start == end) return 0;

    // Count [from, to) on the original modulo ring, not by list indices.
    // Seats can have holes or share a residue during a seating change.
    static thread_local QList<ServerPlayer *> roster;
    static thread_local QVector<int> before;
    static thread_local quint64 generation = 0;
    const quint64 current = Player::seatGeneration();
    if (current != generation || roster.size() != count || roster.constData() != alive.constData()) {
        before.fill(0, count + 1);
        for (const ServerPlayer *player : alive)
            ++before[seatResidue(player->getSeat(), count) + 1];
        for (int i = 1; i <= count; ++i)
            before[i] += before[i - 1];
        roster = alive;
        generation = current;
    }
    return before[end] - before[start] + (end < start ? count : 0);
}

QStringList RoomRoster::namesBetweenSeats(const QList<ServerPlayer *> &alive, int from, int to)
{
    const int count = int(alive.size());
    if (!count) return {};
    const int start = seatResidue(from, count), end = seatResidue(to, count);
    if (start == end) return {};
    QStringList result;
    // Preserve roster order and duplicates. No relationship is retained.
    for (const ServerPlayer *player : alive) {
        const int seat = seatResidue(player->getSeat(), count);
        if (start < end ? seat >= start && seat < end : seat >= start || seat < end)
            result.append(player->objectName());
    }
    return result;
}

QStringList RoomRoster::targetNames(const QList<ServerPlayer *> &targets)
{
    // Share only the public spelling of this exact ordered list. A nested
    // callback may edit the use, rename a player or replace the cache.
    static thread_local QList<ServerPlayer *> order;
    static thread_local QStringList names;
    static thread_local quint64 version = 0;
    const quint64 current = Player::objectNameGeneration();
    if (version != current || order.size() != targets.size() || order.constData() != targets.constData()) {
        QStringList next;
        next.reserve(targets.size());
        for (const ServerPlayer *player : targets)
            if (player) next.append(player->objectName());
        order = targets;
        names.swap(next);
        version = current;
    }
    return names;
}

QList<ServerPlayer *> RoomRoster::otherPlayers(ServerPlayer *current, ServerPlayer *except, bool includeDead) const
{
    QList<ServerPlayer *> otherPlayers = orderedFrom(current, includeDead);
    if (except)
        otherPlayers.removeOne(except);
    return otherPlayers;
}

ServerPlayer *RoomRoster::MarkLookup::find(const QList<ServerPlayer *> &order, const QString &mark, MarkTest test)
{
    // The first match depends on the exact roster and order. A change to
    // another mark should not invalidate every hit and miss in this walk.
    if (seats.size() != order.size() || !seats.isSharedWith(order)) {
        seats = order;
        entries.clear();
    }
    const quint64 version = Player::markPresenceVersion(mark);
    const auto found = entries.constFind(mark);
    if (found != entries.cend() && found->version == version) return found->first;
    ServerPlayer *first = nullptr;
    for (ServerPlayer *seat : order) {
        const int value = seat->getMark(mark);
        if (test == MarkTest::Positive ? value > 0 : value != 0) {
            first = seat;
            break;
        }
    }
    if (found == entries.cend() && entries.size() >= 128) entries.clear();
    entries.insert(mark, Entry{version, first});
    return first;
}

ServerPlayer *RoomRoster::firstMarked(const QList<ServerPlayer *> &seats, const QString &mark, MarkTest test)
{
    static thread_local MarkLookup positive, nonzero;
    return (test == MarkTest::Positive ? positive : nonzero).find(seats, mark, test);
}

QList<ServerPlayer *> RoomRoster::playersWithTag(const QList<ServerPlayer *> &seats,
                                                 const QString &prefix, const QString &key)
{
    // Index a whole family in seat order. Keys may remain valid after skill
    // loss or death. Never retain the tag values, cards or a mutable iterator.
    if (prefix.isEmpty() || !key.startsWith(prefix) || seats.size() < 16) {
        QList<ServerPlayer *> result;
        for (auto *seat : seats)
            if (seat->getTag(key).isValid()) result.append(seat);
        return result;
    }
    static thread_local QList<ServerPlayer *> roster;
    static thread_local QString family;
    static thread_local quint64 version = 0;
    static thread_local QHash<QString, QList<ServerPlayer *>> holders;
    const quint64 generation = Player::tagPrefixVersion(prefix.front());
    if (version != generation || family != prefix || roster.size() != seats.size()
        || !roster.isSharedWith(seats)) {
        holders.clear();
        for (auto *seat : seats) {
            const auto tags = seat->getAllTags();
            for (auto it = tags.lowerBound(prefix); it != tags.cend() && it.key().startsWith(prefix); ++it)
                if (it->isValid()) holders[it.key()].append(seat);
        }
        roster = seats;
        family = prefix;
        version = generation;
    }
    return holders.value(key);
}

bool RoomRoster::hasAlivePlayerMark(const QString &mark) const
{
    // Use the live getAlivePlayers() roster even during a seat rebuild.
    return m_aliveMarks.find(m_alivePlayers, mark, MarkTest::Positive) != nullptr;
}

ServerPlayer *RoomRoster::findByFlag(const QString &flag, ServerPlayer *current, bool partial) const
{
    const auto seats = orderedFrom(current, false);
    // Exact flag reads can be overlaid for a hypothetical rule query.
    const bool cacheable = partial || !TargetModSkillQueryScope::isActive();
    auto &answers = partial ? m_partialFlags : m_exactFlags;
    if (cacheable) {
        const quint64 generation = Player::flagGeneration();
        if (m_flagLookupGeneration != generation || m_flagLookupSeats != seats) {
            m_exactFlags.clear();
            m_partialFlags.clear();
            m_flagLookupGeneration = generation;
            m_flagLookupSeats = seats;
        }
        const auto found = answers.constFind(flag);
        if (found != answers.cend()) return found.value();
    }
    ServerPlayer *first = nullptr;
    for (ServerPlayer *seat : seats) {
        if (partial ? seat->hasFlagContaining(flag) : seat->hasFlag(flag)) {
            first = seat;
            break;
        }
    }
    if (cacheable) {
        if (answers.size() >= 128) answers.clear();
        answers.insert(flag, first);
    }
    return first;
}

ServerPlayer *RoomRoster::findByGeneral(const QString &generalName, bool includeDead) const
{
    const QList<ServerPlayer *> candidates = includeDead ? m_players : m_alivePlayers;
    if (generalName.contains("+")) {
        const QStringList names = generalName.split("+");
        foreach (ServerPlayer *player, candidates) {
            if (names.contains(player->getGeneralName()))
                return player;
        }
    } else {
        foreach (ServerPlayer *player, candidates) {
            if (player->getGeneralName() == generalName)
                return player;
        }
    }
    return nullptr;
}

const QHash<QString, ServerPlayer *> &RoomRoster::playersByName(const QList<ServerPlayer *> &players)
{
    // A Room can be read by both the server and room worker. Keep each
    // lookup table local to its reader, pinned to the exact roster buffer.
    static thread_local QList<ServerPlayer *> roster;
    static thread_local QHash<QString, ServerPlayer *> byName;
    static thread_local quint64 names = 0;
    const quint64 generation = Player::objectNameGeneration();
    if (names != generation || roster.constData() != players.constData() || roster.size() != players.size()) {
        byName.clear();
        byName.reserve(players.size());
        for (ServerPlayer *player : players) {
            if (!player) continue;
            const QString name = player->objectName();
            auto found = byName.find(name);
            if (found == byName.end())
                byName.insert(name, player);
            else
                found.value() = nullptr; // Duplicate names require ordered lookup.
        }
        roster = players;
        names = generation;
    }
    return byName;
}

ServerPlayer *RoomRoster::findByObjectName(const QString &objectName, ServerPlayer *current, bool includeDead) const
{
    const auto &byName = playersByName(m_players);
    const auto found = byName.constFind(objectName);
    if (found == byName.cend()) return nullptr;
    if (ServerPlayer *player = found.value()) {
        // orderedFrom returns the full roster when there is no current seat.
        if (includeDead || player->isAlive() || !current || !m_players.contains(current)) return player;
        return nullptr;
    }
    foreach (ServerPlayer *player, orderedFrom(current, includeDead)) {
        if (player->objectName() == objectName)
            return player;
    }
    return nullptr;
}

void RoomRoster::invalidateMembership()
{
    // A removed seat can be replaced at the same address before the next lookup.
    m_orderedCurrent = nullptr;
    m_flagLookupGeneration = 0;
    m_aliveMarks.entries.clear();
}

QList<ServerPlayer *> RoomRoster::findBySkill(const QString &skillName, ServerPlayer *current) const
{
    QList<ServerPlayer *> playersWithSkill;
    const auto seats = orderedFrom(current, false);
    if (seats.isEmpty()) return playersWithSkill;
    const auto owners = SkillOwnerIndex::forPlayers<SkillOwnerIndex::Roster::Living>(
        seats.first() ? seats.first()->parent() : nullptr, seats);
    owners.visitOwners(seats, nullptr, skillName, [&](ServerPlayer *player, const QList<int> &, bool) {
        if (player->hasSkill(skillName)) playersWithSkill << player;
        return false;
    });
    return playersWithSkill;
}

ServerPlayer *RoomRoster::findFirstBySkill(const QString &skillName, ServerPlayer *current, bool includeLose) const
{
    const auto seats = orderedFrom(current, false);
    if (seats.isEmpty()) return nullptr;
    // Raw ownership also accepts a specific instance. Hidden base names
    // begin with '#' and do not need a separate scan.
    if (includeLose && skillName.indexOf(QLatin1Char('#'), 1) >= 0) {
        for (ServerPlayer *player : seats)
            if (player->hasSkill(skillName, true)) return player;
        return nullptr;
    }
    ServerPlayer *first = nullptr;
    const auto owners = SkillOwnerIndex::forPlayers<SkillOwnerIndex::Roster::Living>(
        seats.first() ? seats.first()->parent() : nullptr, seats);
    owners.visitOwners(seats, nullptr, skillName, [&](ServerPlayer *player, const QList<int> &, bool) {
        if (!player->hasSkill(skillName, includeLose)) return false;
        first = player;
        return true;
    });
    return first;
}

QList<ServerPlayer *> RoomRoster::pathBetween(ServerPlayer *from, ServerPlayer *to,
                                              bool includeFrom, bool includeTo) const
{
    if (!from || !to || from == to)
        return QList<ServerPlayer *>();

    const QList<ServerPlayer *> clockwise = clockwisePath(from, to, includeFrom, includeTo);
    const QList<ServerPlayer *> counterclockwise = counterclockwisePath(from, to, includeFrom, includeTo);
    return clockwise.length() <= counterclockwise.length() ? clockwise : counterclockwise;
}

QList<ServerPlayer *> RoomRoster::clockwisePath(ServerPlayer *from, ServerPlayer *to,
                                                bool includeFrom, bool includeTo) const
{
    QList<ServerPlayer *> path;
    if (!from || !to)
        return path;

    if (from == to) {
        if (includeFrom && includeTo)
            path << from;
        return path;
    }

    if (includeFrom)
        path << from;

    ServerPlayer *current = from->getNextAlive();
    while (current && current != to) {
        path << current;
        current = current->getNextAlive();
    }

    if (includeTo && current == to)
        path << to;
    return path;
}

QList<ServerPlayer *> RoomRoster::counterclockwisePath(ServerPlayer *from, ServerPlayer *to,
                                                       bool includeFrom, bool includeTo) const
{
    QList<ServerPlayer *> path;
    if (!from || !to)
        return path;

    if (from == to) {
        if (includeFrom && includeTo)
            path << from;
        return path;
    }

    if (includeTo)
        path << to;

    ServerPlayer *current = to->getNextAlive();
    while (current && current != from) {
        path << current;
        current = current->getNextAlive();
    }

    if (includeFrom && current == from)
        path << from;
    return path;
}

QList<ServerPlayer *> RoomRoster::alivePlayersAfter(ServerPlayer *player) const
{
    QList<ServerPlayer *> playersAfter;
    const int start = m_alivePlayers.indexOf(player) + 1;
    for (int i = start; i < m_alivePlayers.length(); ++i)
        playersAfter << m_alivePlayers[i];
    return playersAfter;
}

void RoomRoster::removeAlive(ServerPlayer *player)
{
    foreach (ServerPlayer *laterPlayer, alivePlayersAfter(player))
        laterPlayer->setSeat(laterPlayer->getSeat() - 1);
    m_alivePlayers.removeOne(player);
}

void RoomRoster::resetAliveToPlayers()
{
    m_alivePlayers = m_players;
}

void RoomRoster::rebuildAlive()
{
    m_alivePlayers.clear();
    foreach (ServerPlayer *player, m_players) {
        if (player->isAlive())
            m_alivePlayers << player;
    }
}

void RoomRoster::reseatAlive()
{
    for (int i = 0; i < m_alivePlayers.length(); ++i)
        m_alivePlayers[i]->setSeat(i + 1);
}

void RoomRoster::swapSeats(ServerPlayer *first, ServerPlayer *second)
{
    const int firstSeat = m_players.indexOf(first);
    const int secondSeat = m_players.indexOf(second);
    m_players.swapItemsAt(firstSeat, secondSeat);

    rebuildAlive();
    int nextAlive = 0;
    for (int i = 0; i < m_players.length(); ++i) {
        ServerPlayer *player = m_players.at(i);
        if (player->isAlive()) {
            // rebuildAlive preserves order. A seat-change signal can reenter
            // the room, so only use the cursor while the live entry agrees.
            if (m_alivePlayers.value(nextAlive) != player)
                nextAlive = m_alivePlayers.indexOf(player);
            player->setSeat(++nextAlive);
        } else {
            player->setSeat(0);
        }
        player->setPlayerSeat(i + 1);
    }
    relinkPlayers();
}

void RoomRoster::adjustSeats(bool keepOriginalStart)
{
    int firstIndex = 0;
    if (!keepOriginalStart) {
        foreach (ServerPlayer *player, m_players) {
            if (player->getRoleEnum() == Player::Lord)
                break;
            ++firstIndex;
        }
    }

    QList<ServerPlayer *> adjustedPlayers;
    for (int i = firstIndex; i < m_players.length(); ++i)
        adjustedPlayers << m_players.at(i);
    for (int i = 0; i < firstIndex; ++i)
        adjustedPlayers << m_players.at(i);
    m_players = adjustedPlayers;

    for (int i = 0; i < m_players.length(); ++i) {
        m_players[i]->setSeat(i + 1);
        m_players[i]->setPlayerSeat(i + 1);
    }
}

void RoomRoster::reversePlayOrder()
{
    m_playOrderReversed = !m_playOrderReversed;
    if (m_players.length() >= 2)
        relinkPlayers();
}

bool RoomRoster::isPlayOrderReversed() const
{
    return m_playOrderReversed;
}

void RoomRoster::relinkPlayers()
{
    const int count = m_players.length();
    if (count == 0)
        return;

    for (int i = 0; i < count; ++i) {
        const int nextIndex = m_playOrderReversed ? (i - 1 + count) % count : (i + 1) % count;
        m_players[i]->setNext(m_players[nextIndex]);
    }
}
