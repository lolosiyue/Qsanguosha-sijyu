#ifndef INVALIDITY_GATE_H
#define INVALIDITY_GATE_H

#include "player.h"
#include "skill.h"

// Most seats have no mark in the rule's range. Check the ordered keys
// before constructing a different name for every skill. Return the exact
// value: some rules check for positive marks, others for nonzero marks.
inline int skillInvalidityMark(const Player *player, const Skill *skill,
                               const QString &prefix, const QString &suffix = {})
{
    if (!player->hasMarkWithPrefix(prefix)) return 0;
    return player->getMark(prefix + skill->objectName() + suffix);
}

// Opt-in necessary conditions for a pure invalidity callback. Read live state
// on every query: marks, flags, death and skill attachment can change inside a
// single trigger dispatch. A possible invalidation still runs the Lua callback.
inline bool invalidityCallbackMayReject(const InvaliditySkill *rule,
                                        const Player *player, const Skill *skill)
{
    // Fixed per-player prerequisites do not depend on the queried skill name.
    const QString &mark = rule->gateMark();
    if (!mark.isEmpty() && (!player || player->getMark(mark) < 1))
        return false;

    const QString &prefix = rule->gateMarkPrefix();
    if (!prefix.isEmpty()
        && (!player || !skill || skillInvalidityMark(player, skill, prefix) < 1))
        return false;

    const QString &currentSkill = rule->gateCurrentSiblingSkill();
    if (!currentSkill.isEmpty() && player) {
        // Match getAliveSiblings() order and its exclusion of self, including
        // the first-flag-wins behavior if several players have CurrentPlayer.
        const Player *sibling = player->firstCurrentSibling();
        return sibling && sibling->hasSkill(currentSkill, true);
    }
    return true;
}

#endif
