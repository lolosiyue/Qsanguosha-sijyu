#ifndef QSAN_ROGUELIKE_UPGRADES_H
#define QSAN_ROGUELIKE_UPGRADES_H

#include <QStringList>
#include <QVariant>
#include <optional>

class General;

namespace QSanExpedition {

enum class Family { Assault, Strategy, Guard };
enum class Effect {
    Skill, Draw, Health, Armor, BloodForSteel, Armory, EliteSpoils, YieldInitiative, LastStand, FieldDressing,
    SupplyRaid, SiegeStores, FieldTriage, Mastery, Augment, SkillAugment
};
enum class Dimension {
    CardConversion, SlashTempo, SlashControl, HandPressure, Judgment, CardFlow, OpeningHand,
    Vitality, Armor, Equipment, TurnOrder, Retaliation, Pindian, PhaseTrade, DelayedTrick, AfterBattle,
    SlashUse, SlashDamage, TrickUse, DrawPhase, EquipLoss, EquipEntry, JinkUse, FinishPhase,
    SkillMagnitude, SkillEcho, SkillSalvage
};
enum class SkillAugment { None, Magnitude, Echo, Salvage };

struct Upgrade {
    QString id;
    Family family;
    Effect effect;
    int version;
    Dimension dimension;
    const char *title;
    const char *summary;
    const char *insight;
    const char *v6Insight = nullptr;
    const char *v6Summary = nullptr;
    const char *battleSkill = nullptr;
    QStringList masterySources {};
    SkillAugment skillAugment = SkillAugment::None;
};

struct ComboRecipe {
    QString left;
    QString right;
    const char *title;
    const char *description;
    QString battleSkill;
    int extraFieldRecovery = 0;
};

const QList<Upgrade> &upgrades();
bool upgradeInVersion(const Upgrade &upgrade, int version);
const Upgrade *findUpgrade(const QString &id, int version);
const QList<ComboRecipe> &comboRecipes();
bool knowsTactic(const General *hero, const QStringList &chosen, const QString &id);
QString upgradeDimension(const Upgrade &upgrade);
QString dimensionLabel(const Upgrade &upgrade);
QString upgradeSummary(const Upgrade &upgrade, int version);
QString upgradeInsight(const Upgrade &upgrade, const General *hero, const QStringList &chosen, int version);
QStringList skillAugmentSources(const Upgrade &upgrade, const General *hero, const QStringList &chosen, int version);
QVariantList describeSkillAugment(const Upgrade &upgrade, const QStringList &sources);
QStringList requiredCards(Effect effect);

// A projection describes what happens at GameReady. Equipment stays outside
// the hand count; draw counts only the cards still to be drawn at random.
struct OpeningProjection {
    int hp = 0;
    int armor = 0;
    int draw = 0;
    bool heroStarts = true;
    bool eliteSupplyReplaced = false;
    QStringList hand;
    QStringList equipment;
    int opponentDrawDelta = 0;
};

struct Opening {
    int hp = 0;
    int armor = 0;
    int draw = 0;
    bool heroStarts = true;
    bool eliteSupplyReplaced = false;
    QList<int> hand;
    QList<int> equipment;
    int opponentDrawDelta = 0;
};

OpeningProjection projectOpening(int hp, int maxHp, int armor, int draw, bool eliteSupply,
    bool difficultRoute, const QStringList &chosen);
QList<int> eligibleCards();
bool containsCards(const QList<int> &pool, const QStringList &names);
std::optional<Opening> resolveOpening(const OpeningProjection &projection, const QList<int> &pool, quint64 seed);
bool matchesOpening(const OpeningProjection &projection, const Opening &opening, const QList<int> &pool);
QStringList cardNames(const QList<int> &ids);

} // namespace QSanExpedition

#endif
