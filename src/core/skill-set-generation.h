#ifndef _SKILL_SET_GENERATION_H
#define _SKILL_SET_GENERATION_H

// Global generation counter for the skill set. Incremented whenever any Player's skills change, alongside Player::skill_set_changed.
// Cross-player derived caches, such as the set of skills held across the room, use it to detect stale results;
// the set changes only a few times per turn but may be queried tens of thousands of times per AI decision.

#include <QAtomicInteger>

class Player;

namespace SkillSet {

inline QAtomicInteger<quint64> &generationCounter()
{
    static QAtomicInteger<quint64> counter(1);
    return counter;
}

inline quint64 generation()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return generationCounter().loadRelaxed();
#else
    return generationCounter().load();
#endif
}

// A reader may catch up a single changed holder without rescanning every
// player's instance map. A change on another thread, a bulk restore or a
// skipped generation always requires a full refresh. No player is dereferenced
// through this hint.
struct HolderChange {
    quint64 first = 0;
    quint64 last = 0;
    const Player *holder = nullptr;
};

inline HolderChange &lastHolderChange()
{
    static thread_local HolderChange hint;
    return hint;
}

inline void bump(const Player *holder = nullptr)
{
    const quint64 previous = generationCounter().fetchAndAddRelaxed(1);
    auto &hint = lastHolderChange();
    if (hint.last != previous || hint.holder != holder || !holder)
        hint.first = previous;
    hint.last = previous + 1;
    hint.holder = holder;
}

}

#endif
