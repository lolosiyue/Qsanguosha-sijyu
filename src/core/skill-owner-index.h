#ifndef SKILL_OWNER_INDEX_H
#define SKILL_OWNER_INDEX_H

#include "player.h"
#include "skill-set-generation.h"
#include <QHash>
#include <QPointer>
#include <algorithm>
#include <utility>

// A value snapshot in the caller's seat order. Never cache availability,
// state, amounts or callback results. A nested query can replace the cached
// snapshot without changing the one held by an outer dispatch.
class SkillOwnerIndex
{
public:
    struct Owner {
        int seat;
        QList<int> ids;
    };

    // A room can alternate between both rosters on every callback.
    enum class Roster { All, Living, AliveSeats };
    template<Roster order = Roster::All, typename Seat>
    static SkillOwnerIndex forPlayers(const QObject *room, const QList<Seat *> &players,
                                      bool *rebuilt = nullptr)
    {
        // Server dispatch uses turn order. Passive rules use QObject sibling
        // order, a separate Seat specialization.
        static thread_local QPointer<const QObject> cachedRoom;
        static thread_local QList<Seat *> roster;
        static thread_local SkillOwnerIndex index;
        // Only the current index needs the reverse lookup. Suspended callers
        // retain just their ordered byName snapshot.
        static thread_local QMultiHash<const Player *, SeatSkills> byHolder;
        const quint64 generation = SkillSet::generation();
        const bool sameOrder = room && cachedRoom == room && roster.size() == players.size()
            && roster.isSharedWith(players);
        const bool refresh = !sameOrder || index.generation != generation;
        if (rebuilt) *rebuilt = refresh;
        if (!refresh) return index;

        // Preserve the previous value snapshot for any suspended outer
        // dispatch. Replace only lists whose ordered IDs actually changed.
        const auto change = SkillSet::lastHolderChange();
        if (sameOrder && change.holder && change.last == generation && index.generation >= change.first) {
            // The hint may refer to a different room. Read only players in
            // the pinned roster, including every occurrence of a duplicate.
            const auto range = byHolder.equal_range(change.holder);
            for (auto it = range.first; it != range.second; ++it)
                index.updateSeat(it.value(), players.at(it->seat));
            index.generation = generation;
        } else {
            index.byName.clear();
            byHolder.clear();
            byHolder.reserve(players.size());
            for (int seat = 0; seat < players.size(); ++seat) {
                const Player *player = players.at(seat);
                if (!player) continue;
                // Read the same ordered keys as getSkillInstanceIds without
                // formatting each name#id and parsing it back again.
                const auto &skills = player->m_skillInstances;
                SeatSkills held{seat, {}};
                held.names.reserve(skills.size());
                for (auto it = skills.cbegin(); it != skills.cend(); ++it) {
                    if (it->isEmpty()) continue;
                    held.names.append(it.key());
                    index.byName[it.key()].append(Owner{seat, it->keys()});
                }
                byHolder.insert(player, std::move(held));
            }
            cachedRoom = room;
            roster = players;
            index.generation = generation;
        }
        return index;
    }

    // A lord skill may be lent to a player without a local instance. Include
    // every possible borrower, even when the lending skill is currently invalid.
    // Leave role, reveal state, kingdom and effective ownership to hasLordSkill.
    template<typename Visit>
    static bool visitLordSkillCandidates(const QList<const Player *> &players,
                                         const QString &name, Visit visit)
    {
        static thread_local QList<const Player *> roster;
        static thread_local QString skillName;
        static thread_local quint64 revision = 0;
        static thread_local QList<qsizetype> seats;
        const quint64 generation = SkillSet::generation();
        if (generation != revision || skillName != name
            || !roster.isSharedWith(players) || roster.size() != players.size()) {
            QList<qsizetype> selected;
            for (qsizetype i = 0; i < players.size(); ++i) {
                const Player *player = players.at(i);
                if (player->ownsSkill(name) || !player->lordShareHolders().isEmpty())
                    selected.append(i);
            }
            seats.swap(selected);
            roster = players;
            skillName = name;
            revision = generation;
        }
        const auto candidates = seats;
        qsizetype next = 0;
        for (qsizetype i = 0; i < players.size(); ++i) {
            if (generation == SkillSet::generation()) {
                if (next == candidates.size()) break;
                i = candidates.at(next++);
            }
            if (visit(players.at(i))) return true;
        }
        return false;
    }

    // Same traversal as getAliveSiblings(includeSelf) for predicates that
    // require hasSkill(baseName). The visitor must still check live validity.
    // Borrowed lord skills and effects that outlive their owner need other paths.
    template<typename Visit>
    static bool visitLivingHolders(const Player *target, const QString &baseName,
                                   bool includeSelf, Visit visit)
    {
        const auto players = target->getAliveSiblings(true);
        const auto index = forPlayers<Roster::Living>(target->parent(), players);
        return index.visitOwners(players, nullptr, baseName,
            [&](const Player *holder, const QList<int> &, bool) {
                return (includeSelf || holder != target) && visit(holder);
            });
    }

    // Each owner's IDs are frozen at the start of that owner's callback.
    // Changing a skill or its name can add a holder that wasn't indexed.
    // In that case resume at the next seat of the original roster, including
    // seats that did not previously own anything. A true result stops the scan.
    template<typename Seat, typename Visit>
    bool visitOwners(const QList<Seat *> &players, const QObject *skill, const QString &name,
                     Visit visit, int firstSeat = 0) const
    {
        const auto found = byName.constFind(name);
        if (found == byName.cend()) return false;
        const auto &candidates = found.value();
        // An owner-only record can prove an initial range empty. A stale
        // snapshot must still charge every unindexed owner in original order.
        if (firstSeat > 0 && (generation != SkillSet::generation() || (skill && name != skill->objectName())))
            firstSeat = 0;
        qsizetype next = 0;
        if (firstSeat > 0) {
            next = std::lower_bound(candidates.cbegin(), candidates.cend(), firstSeat,
                [](const Owner &entry, int pos) { return entry.seat < pos; }) - candidates.cbegin();
        }
        for (int seat = firstSeat; seat < players.size(); ++seat) {
            if (generation == SkillSet::generation() && (!skill || name == skill->objectName())) {
                // A record can temporarily change the name and then restore it.
                // Rejoin the index without revisiting seats or charging extra steps.
                while (next < candidates.size() && candidates.at(next).seat < seat) ++next;
                if (next == candidates.size()) break;
                const Owner &owner = candidates.at(next++);
                seat = owner.seat;
                if (visit(players.at(seat), owner.ids, true)) return true;
                continue;
            }
            Seat *player = players.at(seat);
            if (!player) continue;
            const auto ids = player->getSkillInstanceIds(skill ? skill->objectName() : name);
            if (!ids.isEmpty() && visit(player, ids, false)) return true;
        }
        return false;
    }

    quint64 generation = 0;
    QHash<QString, QList<Owner>> byName;

private:
    struct SeatSkills {
        int seat;
        QStringList names;
    };

    void updateSeat(SeatSkills &held, const Player *player)
    {
        const int seat = held.seat;
        const auto &skills = player->m_skillInstances;
        const auto before = [](const Owner &entry, int pos) { return entry.seat < pos; };
        // Only names previously held here can have lost an owner. Never
        // detach the shared owner lists when their ordered IDs are unchanged.
        for (const QString &name : std::as_const(held.names)) {
            const auto current = skills.constFind(name);
            if (current != skills.cend() && !current->isEmpty()) continue;
            auto &list = byName[name];
            const auto pos = std::lower_bound(list.cbegin(), list.cend(), seat, before) - list.cbegin();
            list.removeAt(pos);
            if (list.isEmpty()) byName.remove(name);
        }
        held.names.clear();
        held.names.reserve(skills.size());
        for (auto it = skills.cbegin(); it != skills.cend(); ++it) {
            if (it->isEmpty()) continue;
            held.names.append(it.key());
            const auto old = byName.constFind(it.key());
            if (old == byName.cend()) {
                byName[it.key()].append(Owner{seat, it->keys()});
                continue;
            }
            const auto owner = std::lower_bound(old->cbegin(), old->cend(), seat, before);
            const auto pos = owner - old->cbegin();
            if (owner == old->cend() || owner->seat != seat) {
                byName[it.key()].insert(pos, Owner{seat, it->keys()});
            } else if (owner->ids.size() != it->size()
                       || !std::equal(owner->ids.cbegin(), owner->ids.cend(), it->keyBegin())) {
                byName[it.key()][pos].ids = it->keys();
            }
        }
    }
};

#endif
