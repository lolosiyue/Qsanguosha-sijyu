#ifndef QSAN_EXPEDITION_SKILL_PROFILE_H
#define QSAN_EXPEDITION_SKILL_PROFILE_H

#include <QCoreApplication>
#include <QStringList>

namespace QSanExpedition {

enum class SkillProfileKind { Magnitude, EchoAndSalvage, Salvage };

struct SkillProfile {
    const char *id;
    SkillProfileKind kind;
    const char *previewText;
    bool limitByAliveCount = false;
};

// A magnitude profile is valid only if the effect body reads the execution's effective amount.
inline constexpr SkillProfile SkillProfiles[] {
    { "biyue", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Cards drawn at the finish phase · %1") },
    { "fankui", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Maximum cards taken per point of damage · %1") },
    { "guanxing", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Cards viewed in a duel · %1"), true },
    { "jizhi", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Top cards revealed and processed per activation · %1") },
    { "tishen", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Recovery multiplier before the HP cap · ×%1") },
    { "xiaoji", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Cards drawn per equipment lost · %1") },
    { "yingzi", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Extra cards in the draw phase · %1") },
    { "zhiheng", SkillProfileKind::Magnitude, QT_TRANSLATE_NOOP("RoguelikeRun", "Cards drawn per discarded card · %1") },
    { "wusheng", SkillProfileKind::EchoAndSalvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Use a red card as Slash.") },
    { "longdan", SkillProfileKind::EchoAndSalvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Convert Slash and Jink into each other.") },
    { "qixi", SkillProfileKind::EchoAndSalvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Use a black card as Dismantlement.") },
    { "expedition_feint_duel", SkillProfileKind::EchoAndSalvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Use a Jink from your hand as Duel.") },
    { "expedition_dismantling_tools", SkillProfileKind::EchoAndSalvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Use an equipment card as Dismantlement.") },
    { "qingguo", SkillProfileKind::Salvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Play a black hand card as Jink.") },
    { "jijiu", SkillProfileKind::Salvage, QT_TRANSLATE_NOOP("RoguelikeRun", "Use a red card as Peach outside your turn.") }
};

static_assert([] {
    for (const auto &profile : SkillProfiles)
        if (!profile.previewText || !*profile.previewText)
            return false;
    return true;
}(), "Every expedition skill profile needs preview text");

inline const SkillProfile *findSkillProfile(const QString &skillId)
{
    for (const auto &profile : SkillProfiles) {
        if (skillId == QLatin1String(profile.id))
            return &profile;
    }
    return nullptr;
}

inline QStringList skillProfileIds(SkillProfileKind kind)
{
    QStringList ids;
    for (const auto &profile : SkillProfiles) {
        if (profile.kind == kind || (kind == SkillProfileKind::Salvage && profile.kind == SkillProfileKind::EchoAndSalvage))
            ids << QString::fromLatin1(profile.id);
    }
    return ids;
}

} // namespace QSanExpedition

inline const QStringList &expeditionMagnitudeSkills()
{
    static const QStringList ids = QSanExpedition::skillProfileIds(QSanExpedition::SkillProfileKind::Magnitude);
    return ids;
}

inline const QStringList &expeditionEchoSkills()
{
    static const QStringList ids = QSanExpedition::skillProfileIds(QSanExpedition::SkillProfileKind::EchoAndSalvage);
    return ids;
}

inline const QStringList &expeditionSalvageSkills()
{
    static const QStringList ids = QSanExpedition::skillProfileIds(QSanExpedition::SkillProfileKind::Salvage);
    return ids;
}

inline int expeditionMagnitudeBaseAmount(const QString &skillId, int amount, int aliveCount)
{
    const auto *profile = QSanExpedition::findSkillProfile(skillId);
    return profile && profile->limitByAliveCount ? qMin(amount, aliveCount) : amount;
}

#endif
