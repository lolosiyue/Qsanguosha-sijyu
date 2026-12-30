#include "roguelike-run.h"

#include "engine.h"
#include "game-rng.h"
#include "general.h"
#include "skill.h"
#include "work-scenario.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <tuple>
#include <utility>

namespace {

constexpr int LastStage = 3;
constexpr int DraftSize = 3;
constexpr int MinimumAugments = 2;
constexpr int BaseDraw = 4;
constexpr int MaxHealth = 999; // ScenarioWork's validated scene limit.
constexpr qint64 MaxSaveBytes = 64 * 1024;

using QSanExpedition::Effect;
using QSanExpedition::Family;
using QSanExpedition::Opening;
using QSanExpedition::Upgrade;
using QSanExpedition::ComboRecipe;

const QStringList LegacyHeroes { "zhaoyun", "zhenji", "huangyueying" };
const QStringList EnemyIds { "huanggai", "lvmeng", "xuchu", "zhangliao", "ganning", "xiahoudun" };
const QStringList LegacyRewardSkills { "yingzi", "paoxiao" };
const QString BossId = QStringLiteral("lvbu");
const QString NormalRoute = QStringLiteral("normal");
const QString EliteRoute = QStringLiteral("elite");
const QString BossRoute = QStringLiteral("boss");
const QString HealReward = QStringLiteral("heal");
const QString HealthReward = QStringLiteral("max-hp");
const QString DrawReward = QStringLiteral("opening-draw");
const QString ArmorReward = QStringLiteral("opening-armor");
const QString FieldTriageReward = QStringLiteral("field-triage");
const QString RapidVolley = QStringLiteral("rapid-volley");

struct HeroProfile {
    QString id;
    const char *hint;
};

struct HeroFamily {
    Family family;
    QList<HeroProfile> heroes;
};

const HeroFamily HeroFamilies[] {
    { Family::Assault, {
        { "guanyu", QT_TRANSLATE_NOOP("RoguelikeRun", "Turn red cards into Slash.") },
        { "zhangfei", QT_TRANSLATE_NOOP("RoguelikeRun", "Use Slash repeatedly.") },
        { "machao", QT_TRANSLATE_NOOP("RoguelikeRun", "Use Iron Cavalry to pressure Jink.") }
    } },
    { Family::Strategy, {
        { "huangyueying", QT_TRANSLATE_NOOP("RoguelikeRun", "Gain value from trick cards.") },
        { "zhugeliang", QT_TRANSLATE_NOOP("RoguelikeRun", "Arrange the top of the deck.") },
        { "zhouyu", QT_TRANSLATE_NOOP("RoguelikeRun", "Draw extra cards.") }
    } },
    { Family::Guard, {
        { "zhaoyun", QT_TRANSLATE_NOOP("RoguelikeRun", "Swap Slash and Jink.") },
        { "zhenji", QT_TRANSLATE_NOOP("RoguelikeRun", "Use black hand cards as Jink.") },
        { "simayi", QT_TRANSLATE_NOOP("RoguelikeRun", "Change judgments with hand cards.") }
    } }
};

const HeroProfile *findHero(const HeroFamily &family, const QString &id)
{
    for (const auto &hero : family.heroes)
        if (hero.id == id)
            return &hero;
    return nullptr;
}

QString familyId(Family family)
{
    switch (family) {
    case Family::Assault: return QStringLiteral("assault");
    case Family::Strategy: return QStringLiteral("strategy");
    case Family::Guard: return QStringLiteral("guard");
    }
    Q_UNREACHABLE();
}

QString familyLabel(Family family, bool hero)
{
    switch (family) {
    case Family::Assault:
        return hero ? QCoreApplication::translate("RoguelikeRun", "Vanguard")
                    : QCoreApplication::translate("RoguelikeRun", "Assault");
    case Family::Strategy:
        return hero ? QCoreApplication::translate("RoguelikeRun", "Schemer")
                    : QCoreApplication::translate("RoguelikeRun", "Strategy");
    case Family::Guard:
        return hero ? QCoreApplication::translate("RoguelikeRun", "Adaptive")
                    : QCoreApplication::translate("RoguelikeRun", "Guard");
    }
    Q_UNREACHABLE();
}

bool availableUpgrade(const Upgrade &upgrade, const General *hero, int maxHp)
{
    if (!hero)
        return false;
    switch (upgrade.effect) {
    case Effect::Skill: {
        const Skill *skill = Sanguosha->getSkill(upgrade.id);
        return skill && !skill->property("OwnerOnly").toBool() && !hero->hasSkill(upgrade.id, true);
    }
    case Effect::Draw: return true;
    case Effect::Health: return maxHp < MaxHealth;
    case Effect::Armor: return hero->getStartHujia() < MaxHealth;
    default: return true;
    }
}

bool knowsMasterySource(const Upgrade &upgrade, const General *hero, const QStringList &chosen)
{
    return std::any_of(upgrade.masterySources.cbegin(), upgrade.masterySources.cend(), [&](const QString &id) {
        return QSanExpedition::knowsTactic(hero, chosen, id);
    });
}

bool availableAugment(const Upgrade &upgrade, const General *hero, const QStringList &chosen)
{
    return Sanguosha->getSkill(QString::fromLatin1(upgrade.battleSkill))
        && (upgrade.id != RapidVolley || !QSanExpedition::knowsTactic(hero, chosen, QStringLiteral("paoxiao")));
}

bool availableSkillAugment(const Upgrade &upgrade, const General *hero, const QStringList &chosen, int version)
{
    return Sanguosha && Sanguosha->getSkill(QString::fromLatin1(upgrade.battleSkill))
        && !QSanExpedition::skillAugmentSources(upgrade, hero, chosen, version).isEmpty();
}

bool hasSkillAugment(const QList<QString> &ids, int version)
{
    return std::any_of(ids.cbegin(), ids.cend(), [version](const QString &id) {
        const auto *upgrade = QSanExpedition::findUpgrade(id, version);
        return upgrade && upgrade->effect == Effect::SkillAugment;
    });
}

bool comboHasOpportunity(const ComboRecipe &recipe, int nextStage)
{
    return recipe.extraFieldRecovery == 0 || nextStage < LastStage;
}

QList<const ComboRecipe *> completedCombos(int version, const General *hero, const QStringList &chosen)
{
    QList<const ComboRecipe *> result;
    if (version == 5) {
        for (const auto &recipe : QSanExpedition::comboRecipes()) {
            if (QSanExpedition::knowsTactic(hero, chosen, recipe.left)
                && QSanExpedition::knowsTactic(hero, chosen, recipe.right))
                result << &recipe;
        }
    }
    return result;
}

QSet<QString> immediateComboTactics(const General *hero, const QStringList &chosen, int nextStage)
{
    QSet<QString> result;
    for (const auto &recipe : QSanExpedition::comboRecipes()) {
        const bool left = QSanExpedition::knowsTactic(hero, chosen, recipe.left);
        const bool right = QSanExpedition::knowsTactic(hero, chosen, recipe.right);
        if (left != right && comboHasOpportunity(recipe, nextStage))
            result.insert(left ? recipe.right : recipe.left);
    }
    return result;
}

bool hasUpgradeCapacity(const General *hero, const QStringList &chosen, int choicesBeforeLastDraft, int version)
{
    if (!hero)
        return false;
    int eligible = 0, augments = 0;
    for (const auto &upgrade : QSanExpedition::upgrades()) {
        if (!QSanExpedition::upgradeInVersion(upgrade, version) || chosen.contains(upgrade.id))
            continue;
        if (upgrade.effect == Effect::Augment) {
            // Acquiring Paoxiao can make Rapid Volley redundant in future rounds.
            if (availableAugment(upgrade, hero, chosen)
                && (choicesBeforeLastDraft == 0 || upgrade.id != RapidVolley)) {
                ++augments;
                ++eligible;
            }
            continue;
        }
        const bool independentOfOpening = upgrade.effect == Effect::Skill
            || upgrade.effect == Effect::Draw || upgrade.effect == Effect::Armor;
        if (independentOfOpening && availableUpgrade(upgrade, hero, MaxHealth))
            ++eligible;
    }
    return eligible >= DraftSize + choicesBeforeLastDraft
        && (version < 6 || augments >= MinimumAugments + choicesBeforeLastDraft);
}

QString seedText(quint64 seed)
{
    return QString::number(seed, 16).rightJustified(16, QLatin1Char('0'));
}

quint64 derivedSeed(quint64 seed, int stage, const QByteArray &domain)
{
    const auto key = seedText(seed).toLatin1() + '/' + QByteArray::number(stage) + '/' + domain;
    const auto hash = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
    return qFromBigEndian<quint64>(hash.constData());
}

QStringList shuffled(QStringList ids, quint64 seed)
{
    GameRng rng;
    rng.seed(seed);
    for (int i = int(ids.size()) - 1; i > 0; --i)
        ids.swapItemsAt(i, rng.bounded(i + 1));
    return ids;
}

QStringList diverseDraft(const QStringList &orderedIds, int version, const QSet<QString> &comboTactics)
{
    const bool requireSkillAugment = version >= 7 && hasSkillAugment(orderedIds, version);
    const int minimumAugments = requireSkillAugment ? 1 : MinimumAugments;
    struct Candidate {
        const Upgrade *upgrade;
        QString dimension;
        bool unlocksCombo;
    };
    QList<Candidate> candidates;
    bool anyComboAvailable = false;
    for (const auto &id : orderedIds) {
        if (const auto *upgrade = QSanExpedition::findUpgrade(id, version)) {
            const bool unlocks = comboTactics.contains(id);
            anyComboAvailable = anyComboAvailable || unlocks;
            candidates << Candidate { upgrade, QSanExpedition::upgradeDimension(*upgrade), unlocks };
        }
    }
    const auto distinct = [](const auto &first, const auto &second, const auto &third) {
        return 1 + int(second != first) + int(third != first && third != second);
    };
    const auto presentDraft = [version](QList<const Upgrade *> choices) {
        if (version < 6) {
            std::stable_sort(choices.begin(), choices.end(), [](const auto *left, const auto *right) {
                return left->family < right->family;
            });
        }
        QStringList ids;
        for (const auto *upgrade : choices)
            ids << upgrade->id;
        return ids;
    };
    QList<const Upgrade *> best;
    std::tuple<int, int, bool> bestScore {};
    // Visit tied combinations in the original seeded order.
    for (int i = 0; i < candidates.size() - 2; ++i) {
        const auto &first = candidates.at(i);
        for (int j = i + 1; j < candidates.size() - 1; ++j) {
            const auto &second = candidates.at(j);
            for (int k = j + 1; k < candidates.size(); ++k) {
                const auto &third = candidates.at(k);
                if (version >= 6 && int(first.upgrade->effect == Effect::Augment)
                        + int(second.upgrade->effect == Effect::Augment)
                        + int(third.upgrade->effect == Effect::Augment) < minimumAugments)
                    continue;
                if (requireSkillAugment && first.upgrade->effect != Effect::SkillAugment
                    && second.upgrade->effect != Effect::SkillAugment && third.upgrade->effect != Effect::SkillAugment)
                    continue;
                const int families = distinct(first.upgrade->family, second.upgrade->family, third.upgrade->family);
                const int dimensions = distinct(first.dimension, second.dimension, third.dimension);
                const bool unlocksCombo = first.unlocksCombo || second.unlocksCombo || third.unlocksCombo;
                const std::tuple<int, int, bool> score { families, dimensions, unlocksCombo };
                if (score > bestScore) {
                    bestScore = score;
                    best = { first.upgrade, second.upgrade, third.upgrade };
                    if (families == DraftSize && dimensions == DraftSize && (unlocksCombo || !anyComboAvailable))
                        return presentDraft(std::move(best));
                }
            }
        }
    }
    return presentDraft(std::move(best));
}

QVariantMap option(const QString &id, const QString &title, const QString &description)
{
    return { { "id", id }, { "title", title }, { "description", description } };
}

QString upgradeTitle(const Upgrade &upgrade)
{
    return upgrade.title ? QCoreApplication::translate("RoguelikeRun", upgrade.title)
                         : Sanguosha->translate(upgrade.id);
}

QString describeCombo(const ComboRecipe &recipe)
{
    return QCoreApplication::translate("RoguelikeRun", recipe.title) + QStringLiteral(" · ")
        + QCoreApplication::translate("RoguelikeRun", recipe.description);
}

QString translatedCards(const QStringList &names)
{
    QStringList captions;
    for (const auto &name : names)
        captions << Sanguosha->translate(name);
    return captions.join(QStringLiteral(" · "));
}

bool readUniqueIds(const QJsonValue &value, QStringList *ids)
{
    if (!value.isArray())
        return false;
    const auto array = value.toArray();
    for (const auto &entry : array) {
        const auto id = entry.toString();
        if (id.isEmpty() || ids->contains(id))
            return false;
        ids->append(id);
    }
    return true;
}

QJsonArray cardIdsJson(const QList<int> &ids)
{
    QJsonArray array;
    for (int id : ids)
        array.append(id);
    return array;
}

QJsonObject openingJson(const Opening &opening, int version)
{
    QJsonObject saved { { "hp", opening.hp }, { "armor", opening.armor }, { "draw", opening.draw },
        { "heroStarts", opening.heroStarts }, { "eliteSupplyReplaced", opening.eliteSupplyReplaced },
        { "hand", cardIdsJson(opening.hand) }, { "equipment", cardIdsJson(opening.equipment) } };
    if (version >= 4)
        saved.insert("opponentDrawDelta", opening.opponentDrawDelta);
    return saved;
}

bool readOpening(const QJsonValue &value, int maxHp, int version, Opening *opening)
{
    const auto saved = value.toObject();
    opening->hp = saved.value("hp").toInt(-1);
    opening->armor = saved.value("armor").toInt(-1);
    opening->draw = saved.value("draw").toInt(-1);
    opening->heroStarts = saved.value("heroStarts").toBool();
    opening->eliteSupplyReplaced = saved.value("eliteSupplyReplaced").toBool();
    if (version >= 4)
        opening->opponentDrawDelta = saved.value("opponentDrawDelta").toInt(1);
    if (opening->hp < 1 || opening->hp > maxHp || opening->armor < 0 || opening->armor > MaxHealth
        || opening->draw < 0 || opening->draw > BaseDraw + 2
        || opening->opponentDrawDelta < -1 || opening->opponentDrawDelta > 0)
        return false;
    QSet<int> used;
    const auto takeIds = [&](const char *key, QList<int> &ids, int maxCount) {
        const auto items = saved.value(QLatin1String(key)).toArray();
        if (items.size() > maxCount)
            return false;
        for (const auto &entry : items) {
            const int id = entry.toInt(-1);
            if (id < 0 || used.contains(id))
                return false;
            ids << id;
            used.insert(id);
        }
        return true;
    };
    return takeIds("hand", opening->hand, 5) && takeIds("equipment", opening->equipment, 1)
        && saved == openingJson(*opening, version);
}

QString sceneCardIds(const QList<int> &ids)
{
    QStringList numbers;
    for (int id : ids)
        numbers << QString::number(id);
    return numbers.join(QLatin1Char(','));
}

bool readDocument(const QString &path, QJsonObject *object)
{
    QFile file(path);
    if (!QFileInfo::exists(path)) {
        *object = {};
        return true;
    }
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto bytes = file.read(MaxSaveBytes + 1);
    if (bytes.size() > MaxSaveBytes || file.error() != QFileDevice::NoError)
        return false;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (!document.isObject() || document.object().isEmpty() || error.error != QJsonParseError::NoError)
        return false;
    *object = document.object();
    return true;
}

bool availableGeneral(const QString &id)
{
    const General *general = Sanguosha->getGeneral(id);
    return general && !general->isHidden() && !general->isTotallyHidden()
        && general->getMaxHp() > 0 && general->getMaxHp() <= MaxHealth;
}

int opponentStartingDraw(bool difficultRoute, int delta)
{
    return BaseDraw + int(difficultRoute) + delta;
}

} // namespace

RoguelikeRun::RoguelikeRun(const QString &savePath, QObject *parent)
    : QObject(parent), m_savePath(savePath)
{
    reload();
}

QString RoguelikeRun::phaseName(Phase phase)
{
    static const QStringList names { "idle", "hero", "camp", "route", "battle", "reward", "victory", "defeat" };
    return names.at(int(phase));
}

QJsonObject RoguelikeRun::encode(const Run &run)
{
    QJsonObject saved { { "schema", run.version }, { "phase", phaseName(run.phase) } };
    if (run.phase != Phase::Idle) {
        saved.insert("id", run.id);
        saved.insert("seed", seedText(run.seed));
        saved.insert("stage", run.stage);
        saved.insert("hero", run.hero);
        saved.insert("hp", run.hp);
        saved.insert("maxHp", run.maxHp);
        if (run.version == 1) {
            saved.insert("bonusDraw", run.legacyBonusDraw);
            saved.insert("skills", QJsonArray::fromStringList(run.legacySkills));
        } else {
            saved.insert("heroOffers", QJsonArray::fromStringList(run.heroOffers));
            saved.insert("rewardOffers", QJsonArray::fromStringList(run.rewardOffers));
            if (run.version >= 6 && !run.rerolledOffers.isEmpty()) {
                QJsonObject rerolls;
                for (auto it = run.rerolledOffers.cbegin(); it != run.rerolledOffers.cend(); ++it)
                    rerolls.insert(QString::number(it.key()), it.value());
                saved.insert("rerolledOffers", rerolls);
            }
            saved.insert("upgrades", QJsonArray::fromStringList(run.upgrades));
            saved.insert("eliteSupply", run.eliteSupply);
            saved.insert("pendingVictory", run.pendingVictory);
            if (run.opening)
                saved.insert("battleOpening", openingJson(*run.opening, run.version));
        }
        saved.insert("route", run.route);
        saved.insert("compatibility", run.compatibility);
    }
    return saved;
}

bool RoguelikeRun::decode(const QJsonObject &saved, Run *run)
{
    const int version = saved.value("schema").toInt(-1);
    const bool supported = version >= 1 && version <= CurrentVersion;
    const QJsonObject idle { { "schema", version }, { "phase", "idle" } };
    if (saved.isEmpty() || (supported && saved == idle)) {
        *run = Run {};
        return true;
    }
    Run next;
    next.version = version;
    next.id = saved.value("id").toString();
    bool seedOk = false;
    next.seed = saved.value("seed").toString().toULongLong(&seedOk, 16);
    next.stage = saved.value("stage").toInt(-1);
    next.hero = saved.value("hero").toString();
    next.hp = saved.value("hp").toInt(-1);
    next.maxHp = saved.value("maxHp").toInt(-1);
    next.route = saved.value("route").toString();
    next.compatibility = saved.value("compatibility").toObject();
    if (!supported || QUuid(next.id).isNull()
        || !seedOk || !next.compatibility.value("contentReadable").toBool()
        || next.stage < 1 || next.stage > LastStage || next.maxHp < 0 || next.maxHp > MaxHealth
        || next.hp < 0 || next.hp > next.maxHp)
        return false;
    for (int p = int(Phase::Hero); p <= int(Phase::Defeat); ++p) {
        if (saved.value("phase") == phaseName(Phase(p))) {
            next.phase = Phase(p);
            break;
        }
    }
    if (next.version == 1) {
        next.legacyBonusDraw = saved.value("bonusDraw").toInt(-1);
        if (next.phase == Phase::Camp || next.legacyBonusDraw < 0
            || !readUniqueIds(saved.value("skills"), &next.legacySkills)
            || next.legacyBonusDraw + next.legacySkills.size() >= next.stage)
            return false;
        for (const auto &skill : next.legacySkills)
            if (!LegacyRewardSkills.contains(skill))
                return false;
    } else {
        next.eliteSupply = saved.value("eliteSupply").toBool();
        next.pendingVictory = saved.value("pendingVictory").toBool();
        if (!readUniqueIds(saved.value("heroOffers"), &next.heroOffers)
            || !readUniqueIds(saved.value("rewardOffers"), &next.rewardOffers)
            || !readUniqueIds(saved.value("upgrades"), &next.upgrades)
            || next.heroOffers.size() != DraftSize)
            return false;
        for (int i = 0; i < DraftSize; ++i)
            if (!findHero(HeroFamilies[i], next.heroOffers.at(i)))
                return false;
        const bool beforeBattleOne = next.phase == Phase::Hero || next.phase == Phase::Camp;
        const bool choosingUpgrade = next.phase == Phase::Camp || next.phase == Phase::Reward;
        if (next.upgrades.size() != (beforeBattleOne ? 0 : next.stage)
            || next.rewardOffers.size() != (choosingUpgrade ? DraftSize : 0)
            || (next.pendingVictory && (next.phase != Phase::Battle || next.stage == LastStage || next.eliteSupply))
            || (next.eliteSupply && (next.stage == 1 || (next.phase != Phase::Route && next.phase != Phase::Battle))))
            return false;
        const auto *hero = next.version >= 7 && Sanguosha ? Sanguosha->getGeneral(next.hero) : nullptr;
        QStringList adopted;
        for (const auto &id : next.upgrades) {
            const auto *upgrade = QSanExpedition::findUpgrade(id, next.version);
            if (!upgrade || (upgrade->effect == Effect::SkillAugment
                    && !availableSkillAugment(*upgrade, hero, adopted, next.version)))
                return false;
            adopted << id;
        }
        int offeredAugments = 0;
        for (const auto &id : next.rewardOffers) {
            const auto *upgrade = QSanExpedition::findUpgrade(id, next.version);
            if (!upgrade || next.upgrades.contains(id) || (upgrade->effect == Effect::SkillAugment
                    && !availableSkillAugment(*upgrade, hero, next.upgrades, next.version)))
                return false;
            offeredAugments += int(upgrade->effect == Effect::Augment);
        }
        if (next.version == 6 && choosingUpgrade && offeredAugments < MinimumAugments)
            return false;
        const auto savedRerolls = saved.value("rerolledOffers");
        if (!savedRerolls.isUndefined()) {
            if (next.version < 6 || !choosingUpgrade || !savedRerolls.isObject())
                return false;
            const auto rerolls = savedRerolls.toObject();
            QSet<QString> seen;
            for (auto it = rerolls.constBegin(); it != rerolls.constEnd(); ++it) {
                bool slotOk = false;
                const int slot = it.key().toInt(&slotOk);
                const QString id = it.value().toString();
                const auto *upgrade = QSanExpedition::findUpgrade(id, next.version);
                if (!slotOk || slot < 0 || slot >= DraftSize || it.key() != QString::number(slot)
                    || !upgrade || seen.contains(id) || (upgrade->effect == Effect::SkillAugment
                        && !availableSkillAugment(*upgrade, hero, next.upgrades, next.version))
                    || next.rewardOffers.contains(id) || next.upgrades.contains(id))
                    return false;
                next.rerolledOffers.insert(slot, id);
                seen.insert(id);
            }
        }
        if (next.version >= 7 && choosingUpgrade) {
            if (!hero)
                return false;
            const bool hasPersonalChoice = hasSkillAugment(eligibleActionRewards(next), next.version);
            const int minCommon = hasPersonalChoice ? 1 : MinimumAugments;
            const bool choseToReplaceProfile = hasSkillAugment(next.rerolledOffers.values(), next.version);
            if (offeredAugments < minCommon || (hasPersonalChoice && !choseToReplaceProfile
                    && !hasSkillAugment(next.rewardOffers, next.version)))
                return false;
        }
        if (next.version >= 3 && next.phase == Phase::Battle && !next.pendingVictory) {
            Opening opening;
            if (!readOpening(saved.value("battleOpening"), next.maxHp, next.version, &opening))
                return false;
            next.opening = std::move(opening);
        }
    }
    if (next.phase == Phase::Idle || saved != encode(next))
        return false;
    if (next.phase == Phase::Hero) {
        if (next.stage != 1 || !next.hero.isEmpty() || next.hp != 0 || next.maxHp != 0)
            return false;
    } else {
        const auto &heroes = next.version == 1 ? LegacyHeroes : next.heroOffers;
        if (!heroes.contains(next.hero) || next.maxHp < 1 || (next.hp == 0) != (next.phase == Phase::Defeat)
            || (next.phase == Phase::Camp && next.stage != 1))
            return false;
    }
    if (next.phase == Phase::Battle || next.phase == Phase::Reward) {
        if (next.stage == LastStage ? next.route != BossRoute
                                   : next.route != NormalRoute && next.route != EliteRoute)
            return false;
    } else if (!next.route.isEmpty()) {
        return false;
    }
    if ((next.phase == Phase::Reward && next.stage == LastStage)
        || (next.phase == Phase::Victory && next.stage != LastStage))
        return false;
    *run = std::move(next);
    return true;
}

QStringList RoguelikeRun::drawHeroOffers(quint64 seed, int version)
{
    QStringList offers;
    for (const auto &family : HeroFamilies) {
        QStringList candidates;
        for (const auto &hero : family.heroes)
            if (availableGeneral(hero.id)
                && hasUpgradeCapacity(Sanguosha->getGeneral(hero.id), {}, LastStage - 1, version))
                candidates << hero.id;
        if (candidates.isEmpty())
            return {};
        const QByteArray domain = "hero-" + familyId(family.family).toLatin1();
        offers << shuffled(candidates, derivedSeed(seed, 0, domain)).first();
    }
    return offers;
}

QStringList RoguelikeRun::drawUpgradeOffers(const Run &run)
{
    const QByteArray domain = run.phase == Phase::Camp ? QByteArrayLiteral("camp") : run.route.toLatin1();
    if (run.version >= 6) {
        const auto seed = derivedSeed(run.seed, run.stage, domain + "-augments");
        return diverseDraft(shuffled(eligibleActionRewards(run), seed), run.version, {});
    }

    QStringList offers, spares;
    const auto pool = run.version >= 3 ? QSanExpedition::eligibleCards() : QList<int> {};
    for (const auto &family : HeroFamilies) {
        QStringList candidates;
        for (const auto &upgrade : QSanExpedition::upgrades()) {
            if (upgrade.family == family.family && upgradeEligible(run, upgrade, pool))
                candidates << upgrade.id;
        }
        const auto seed = derivedSeed(run.seed, run.stage, domain + '-' + familyId(family.family).toLatin1());
        candidates = shuffled(candidates, seed);
        if (!candidates.isEmpty())
            offers << candidates.takeFirst();
        spares << candidates;
    }
    const auto orderedSpares = shuffled(spares, derivedSeed(run.seed, run.stage, domain + "-spares"));
    if (run.version >= 4) {
        const int nextStage = run.stage + int(run.phase == Phase::Reward);
        const auto comboTactics = run.version == 5
            ? immediateComboTactics(Sanguosha->getGeneral(run.hero), run.upgrades, nextStage) : QSet<QString> {};
        return diverseDraft(offers + orderedSpares, run.version, comboTactics);
    }

    // A depleted family borrows a legal spare from the remaining families.
    for (const auto &id : orderedSpares) {
        if (offers.size() >= DraftSize)
            break;
        offers << id;
    }
    return offers;
}

QStringList RoguelikeRun::eligibleActionRewards(const Run &run)
{
    QStringList candidates;
    for (const auto &upgrade : QSanExpedition::upgrades()) {
        if (upgradeEligible(run, upgrade, {}))
            candidates << upgrade.id;
    }
    return candidates;
}

QSanExpedition::OpeningProjection RoguelikeRun::projectedOpening(const Run &run, bool difficultRoute)
{
    const auto *hero = Sanguosha->getGeneral(run.hero);
    const int innateArmor = hero ? hero->getStartHujia() : 0;
    const bool afterVictory = run.phase == Phase::Reward || run.pendingVictory;
    const bool eliteSupply = afterVictory ? run.route == EliteRoute : run.eliteSupply;
    return QSanExpedition::projectOpening(run.hp, run.maxHp, qMin(MaxHealth, innateArmor + bonusArmor(run)),
        BaseDraw + bonusDraw(run) + int(eliteSupply), eliteSupply, difficultRoute, run.upgrades);
}

RoguelikeRun::Run RoguelikeRun::withUpgrade(const Run &run, const Upgrade &upgrade)
{
    Run next = run;
    next.upgrades << upgrade.id;
    if (upgrade.effect == Effect::Health) {
        ++next.hp;
        ++next.maxHp;
    }
    return next;
}

bool RoguelikeRun::upgradeEligible(const Run &run, const Upgrade &upgrade, const QList<int> &pool)
{
    const auto *hero = Sanguosha->getGeneral(run.hero);
    if (!QSanExpedition::upgradeInVersion(upgrade, run.version) || run.upgrades.contains(upgrade.id)
        || !availableUpgrade(upgrade, hero, run.maxHp))
        return false;
    if (upgrade.version < 3)
        return true;
    if (upgrade.effect == Effect::Mastery)
        return Sanguosha->getSkill(QString::fromLatin1(upgrade.battleSkill))
            && knowsMasterySource(upgrade, hero, run.upgrades);
    if (upgrade.effect == Effect::Augment)
        return availableAugment(upgrade, hero, run.upgrades);
    if (upgrade.effect == Effect::SkillAugment)
        return availableSkillAugment(upgrade, hero, run.upgrades, run.version);
    if (!QSanExpedition::containsCards(pool, QSanExpedition::requiredCards(upgrade.effect)))
        return false;
    const int nextStage = run.phase == Phase::Reward ? run.stage + 1 : run.stage;
    if (nextStage < LastStage)
        return true;
    if (upgrade.effect == Effect::FieldTriage)
        return false;
    if (upgrade.effect == Effect::EliteSpoils)
        return run.phase == Phase::Reward && run.route == EliteRoute;
    if (upgrade.effect == Effect::BloodForSteel || upgrade.effect == Effect::LastStand
        || upgrade.effect == Effect::FieldDressing) {
        const auto before = projectedOpening(run, true);
        const auto after = projectedOpening(withUpgrade(run, upgrade), true);
        return upgrade.effect == Effect::BloodForSteel ? after.hand.size() > before.hand.size()
            : upgrade.effect == Effect::LastStand ? after.armor > before.armor
                                                   : after.draw < before.draw;
    }
    return true;
}

QStringList RoguelikeRun::battleSkills(const Run &run)
{
    if (run.version == 1)
        return run.legacySkills;
    QStringList skills;
    for (const auto &id : run.upgrades) {
        const auto *upgrade = QSanExpedition::findUpgrade(id, run.version);
        if (upgrade && upgrade->effect == Effect::Skill)
            skills << id;
    }
    return skills;
}

QStringList RoguelikeRun::sceneSkillGrants(const Run &run)
{
    QStringList grants = battleSkills(run);
    if (run.version < 5)
        return grants;

    const auto *hero = Sanguosha->getGeneral(run.hero);
    for (const auto &id : run.upgrades) {
        const auto *upgrade = QSanExpedition::findUpgrade(id, run.version);
        if (upgrade && (upgrade->effect == Effect::Augment
                || (upgrade->effect == Effect::Mastery && knowsMasterySource(*upgrade, hero, run.upgrades))
                || (upgrade->effect == Effect::SkillAugment && availableSkillAugment(*upgrade, hero, run.upgrades, run.version))))
            grants << QString::fromLatin1(upgrade->battleSkill);
    }
    for (const auto *recipe : completedCombos(run.version, hero, run.upgrades)) {
        if (!recipe->battleSkill.isEmpty())
            grants << recipe->battleSkill;
    }
    grants.removeDuplicates();
    return grants;
}

int RoguelikeRun::bonusDraw(const Run &run)
{
    return run.version == 1 ? run.legacyBonusDraw : int(run.upgrades.contains(DrawReward));
}

int RoguelikeRun::bonusArmor(const Run &run)
{
    return run.version >= 2 && run.upgrades.contains(ArmorReward) ? 1 : 0;
}

int RoguelikeRun::victories(const Run &run)
{
    if (run.phase == Phase::Victory)
        return LastStage;
    if (run.phase == Phase::Reward || run.pendingVictory)
        return run.stage;
    return run.stage - 1;
}

void RoguelikeRun::reload()
{
    if (m_activeBattle || (m_pendingResult && !m_saveChangedElsewhere))
        return;
    QJsonObject document;
    Run loaded;
    m_saveReadable = readDocument(m_savePath, &document) && decode(document, &loaded);
    if (!m_saveReadable) {
        reportError(tr("Unable to read the expedition save."));
        return;
    }
    m_saved = document;
    m_run = std::move(loaded);
    m_pendingResult.reset();
    m_saveChangedElsewhere = false;
    m_error.clear();
    emit stateChanged();
}

bool RoguelikeRun::save(const Run &next)
{
    if (!m_saveReadable)
        return false;
    if (!QDir().mkpath(QFileInfo(m_savePath).absolutePath())) {
        reportError(tr("Unable to save the expedition."));
        return false;
    }
    QLockFile lock(m_savePath + QStringLiteral(".lock"));
    if (!lock.tryLock()) {
        reportError(tr("Unable to lock the expedition save."));
        return false;
    }
    QJsonObject current;
    if (!readDocument(m_savePath, &current)) {
        reportError(tr("Unable to read the expedition save."));
        return false;
    }
    const QJsonObject document = encode(next);
    if (current != m_saved && current != document) {
        m_saveChangedElsewhere = true;
        reportError(tr("Another game window changed this expedition. Reopen the expedition page."));
        return false;
    }
    if (current != document) {
        const auto bytes = QJsonDocument(document).toJson(QJsonDocument::Indented);
        QSaveFile file(m_savePath);
        if (bytes.size() > MaxSaveBytes || !file.open(QIODevice::WriteOnly)
            || file.write(bytes) != bytes.size() || !file.commit()) {
            reportError(tr("Unable to save the expedition."));
            return false;
        }
    }
    m_run = next;
    m_saved = document;
    m_saveChangedElsewhere = false;
    m_error.clear();
    lock.unlock();
    emit stateChanged();
    return true;
}

void RoguelikeRun::reportError(const QString &error)
{
    m_error = error;
    emit stateChanged();
}

QList<RoguelikeRun::Route> RoguelikeRun::routes() const
{
    if (m_run.stage == LastStage)
        return { { BossRoute, BossId, 6 } };
    const auto enemies = shuffled(EnemyIds, derivedSeed(m_run.seed, 0, "enemies"));
    const int index = (m_run.stage - 1) * 2;
    return { { NormalRoute, enemies.at(index), m_run.stage + 2 },
        { EliteRoute, enemies.at(index + 1), m_run.stage + 3 } };
}

QStringList RoguelikeRun::legacyRewardIds() const
{
    QStringList survival;
    if (m_run.hp < m_run.maxHp)
        survival << HealReward;
    if (m_run.maxHp < MaxHealth)
        survival << HealthReward;
    QStringList tactics { DrawReward };
    const General *hero = Sanguosha->getGeneral(m_run.hero);
    for (const auto &skill : LegacyRewardSkills) {
        if (hero && Sanguosha->getSkill(skill) && !hero->hasSkill(skill, true) && !m_run.legacySkills.contains(skill))
            tactics << skill;
    }
    survival = shuffled(survival, derivedSeed(m_run.seed, m_run.stage, "survival-reward"));
    tactics = shuffled(tactics, derivedSeed(m_run.seed, m_run.stage, "tactics-reward"));
    QStringList offers;
    if (!survival.isEmpty())
        offers << survival.takeFirst();
    offers << tactics.takeFirst();

    const int count = m_run.route == EliteRoute ? 3 : 2;
    for (const auto &id : shuffled(survival + tactics, derivedSeed(m_run.seed, m_run.stage, "extra-reward"))) {
        if (offers.size() >= count)
            break;
        offers << id;
    }
    return offers;
}

QVariantMap RoguelikeRun::describeLegacyReward(const QString &id) const
{
    if (id == HealReward)
        return option(id, tr("Field medicine"), tr("Recover 2 HP, up to your maximum."));
    if (id == HealthReward)
        return option(id, tr("Fortitude"), tr("Gain 1 maximum HP and recover 1 HP."));
    if (id == DrawReward)
        return option(id, tr("Provisions"), tr("Draw 1 additional starting card in every remaining battle."));
    return option(id, Sanguosha->translate(id), id == QLatin1String("yingzi")
        ? tr("Gain the skill for the rest of this run. Draw an extra card in your draw phase.")
        : tr("Gain the skill for the rest of this run. You can use any number of Slashes."));
}

QVariantMap RoguelikeRun::describeUpgrade(const QString &id, const QList<int> &pool) const
{
    const auto *upgrade = QSanExpedition::findUpgrade(id, m_run.version);
    if (!upgrade)
        return {};
    const auto *skill = upgrade->effect == Effect::Skill ? Sanguosha->getSkill(id) : nullptr;
    const QString unavailable = tr("This upgrade is unavailable with the installed rules.");
    const QString summary = upgrade->effect == Effect::Skill && !skill
        ? unavailable : QSanExpedition::upgradeSummary(*upgrade, m_run.version);
    QVariantMap card = option(id, upgradeTitle(*upgrade), summary);
    if (skill)
        card.insert("detail", skill->getDescription());
    if (m_run.version >= 3) {
        const auto *hero = Sanguosha->getGeneral(m_run.hero);
        card.insert("insight", QSanExpedition::upgradeInsight(*upgrade, hero, m_run.upgrades, m_run.version));
        const bool eligible = upgradeEligible(m_run, *upgrade, pool);
        if (upgrade->effect == Effect::FieldTriage || upgrade->effect == Effect::Mastery
            || upgrade->effect == Effect::Augment || upgrade->effect == Effect::SkillAugment) {
            if (!eligible)
                card.insert("description", unavailable);
        } else if (upgrade->effect != Effect::Skill) {
            card.insert("conditions", eligible ? describeUpgradeOpening(*upgrade) : unavailable);
        }
        if (m_run.version == 5 && eligible) {
            QStringList ready, paths;
            const int nextStage = m_run.stage + int(m_run.phase == Phase::Reward);
            for (const auto &recipe : QSanExpedition::comboRecipes()) {
                if (id != recipe.left && id != recipe.right)
                    continue;
                const QString &partnerId = id == recipe.left ? recipe.right : recipe.left;
                if (QSanExpedition::knowsTactic(hero, m_run.upgrades, partnerId)) {
                    if (comboHasOpportunity(recipe, nextStage))
                        ready << describeCombo(recipe);
                } else if (nextStage < LastStage && comboHasOpportunity(recipe, nextStage + 1)) {
                    const auto *partner = QSanExpedition::findUpgrade(partnerId, m_run.version);
                    if (!partner || !availableUpgrade(*partner, hero, m_run.maxHp))
                        continue;
                    const auto required = QSanExpedition::requiredCards(partner->effect);
                    if (required.isEmpty() || QSanExpedition::containsCards(
                            pool.isEmpty() ? QSanExpedition::eligibleCards() : pool, required))
                        paths << tr("Requires %1 · %2").arg(upgradeTitle(*partner), describeCombo(recipe));
                }
            }
            card.insert("comboReady", ready);
            card.insert("comboPaths", paths);
        }
    }
    if (m_run.version >= 4) {
        card.insert("dimension", QSanExpedition::upgradeDimension(*upgrade));
        card.insert("dimensionLabel", QSanExpedition::dimensionLabel(*upgrade));
    }
    if (m_run.version >= 6)
        card.insert("canReroll", canRerollRewardAt(int(m_run.rewardOffers.indexOf(id))));
    if (upgrade->effect == Effect::SkillAugment) {
        card.insert("kind", QStringLiteral("skill-augment"));
        card.insert("kindLabel", tr("Skill Upgrade"));
        card.insert("skillChanges", skillAugmentPreview(id));
    }
    card.insert("family", familyId(upgrade->family));
    card.insert("familyLabel", familyLabel(upgrade->family, false));
    return card;
}

QVariantList RoguelikeRun::skillAugmentPreview(const QString &upgradeId) const
{
    const auto *upgrade = QSanExpedition::findUpgrade(upgradeId, m_run.version);
    if (!m_saveReadable || !Sanguosha || !upgrade || upgrade->effect != Effect::SkillAugment
        || !Sanguosha->getSkill(QString::fromLatin1(upgrade->battleSkill)))
        return {};
    const auto *hero = Sanguosha->getGeneral(m_run.hero);
    const auto sources = QSanExpedition::skillAugmentSources(*upgrade, hero, m_run.upgrades, m_run.version);
    return QSanExpedition::describeSkillAugment(*upgrade, sources);
}

QString RoguelikeRun::describeUpgradeOpening(const Upgrade &upgrade) const
{
    const Run candidate = withUpgrade(m_run, upgrade);
    QStringList lines;
    if (candidate.maxHp != m_run.maxHp)
        lines << tr("On adoption, current and maximum HP change from %1/%2 to %3/%4.")
                     .arg(m_run.hp).arg(m_run.maxHp).arg(candidate.hp).arg(candidate.maxHp);
    const auto cardList = [](const QStringList &names) {
        return names.isEmpty() ? tr("None") : translatedCards(names);
    };
    const auto changesForRoute = [&](bool difficultRoute) {
        const auto before = projectedOpening(m_run, difficultRoute);
        const auto after = projectedOpening(candidate, difficultRoute);
        QStringList changes;
        if (before.hp != after.hp)
            changes << tr("Opening HP %1 → %2").arg(before.hp).arg(after.hp);
        if (before.armor != after.armor)
            changes << tr("Opening armor %1 → %2").arg(before.armor).arg(after.armor);
        const auto beforeHand = before.draw + before.hand.size();
        const auto afterHand = after.draw + after.hand.size();
        if (beforeHand != afterHand) {
            if (before.draw != after.draw)
                changes << tr("Starting hand %1 → %2 (%3 → %4 random)")
                               .arg(beforeHand).arg(afterHand).arg(before.draw).arg(after.draw);
            else
                changes << tr("Starting hand %1 → %2 (%3 random)").arg(beforeHand).arg(afterHand).arg(after.draw);
        } else if (before.draw != after.draw) {
            changes << tr("Starting hand %1 (%2 → %3 random)").arg(afterHand).arg(before.draw).arg(after.draw);
        }
        if (before.opponentDrawDelta != after.opponentDrawDelta)
            changes << tr("Opponent's starting hand %1 → %2")
                           .arg(opponentStartingDraw(difficultRoute, before.opponentDrawDelta))
                           .arg(opponentStartingDraw(difficultRoute, after.opponentDrawDelta));
        if (before.hand != after.hand)
            changes << tr("Fixed hand cards %1 → %2").arg(cardList(before.hand), cardList(after.hand));
        if (before.equipment != after.equipment)
            changes << tr("Starting equipment %1 → %2").arg(cardList(before.equipment), cardList(after.equipment));
        if (before.heroStarts != after.heroStarts)
            changes << (after.heroStarts ? tr("You act first.") : tr("The opponent acts first."));
        if (after.eliteSupplyReplaced && !before.eliteSupplyReplaced)
            changes << tr("The fixed Dismantlement replaces the elite bonus card.");
        if (changes.isEmpty())
            changes << inactiveOpeningReason(upgrade.effect, difficultRoute, before);
        return changes.join(QStringLiteral(" · "));
    };
    const int nextStage = m_run.stage + int(m_run.phase == Phase::Reward);
    const QString separator = QStringLiteral(" · ");
    const QString difficult = changesForRoute(true);
    if (nextStage == LastStage) {
        lines << tr("Boss") + separator + difficult;
    } else {
        const QString normal = changesForRoute(false);
        if (normal == difficult) {
            lines << tr("Normal / Elite") + separator + normal;
        } else {
            lines << tr("Normal") + separator + normal;
            lines << tr("Elite") + separator + difficult;
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QString RoguelikeRun::inactiveOpeningReason(Effect effect, bool difficultRoute,
    const QSanExpedition::OpeningProjection &opening) const
{
    switch (effect) {
    case Effect::BloodForSteel:
        return difficultRoute ? tr("The HP trade requires at least 2 HP before opening effects.")
                              : tr("The HP trade applies only in elite and boss battles.");
    case Effect::EliteSpoils:
        return tr("There is no elite supply card to replace in this battle.");
    case Effect::FieldDressing:
        return tr("At full HP, no starting card is exchanged.");
    case Effect::LastStand:
        return opening.hp > 2 ? tr("Opening HP is %1. Last Stand Armor requires 2 HP or less.").arg(opening.hp)
                              : tr("Opening armor is already at its limit.");
    default:
        return tr("No opening change.");
    }
}

QVariantMap RoguelikeRun::describeHero(const QString &id) const
{
    const auto *hero = Sanguosha->getGeneral(id);
    QString description = tr("This general is unavailable with the installed rules.");
    if (hero) {
        description = tr("%1 maximum HP").arg(hero->getMaxHp());
        if (m_run.version >= 2) {
            QStringList skills;
            for (const Skill *skill : hero->getVisibleSkillList())
                skills << Sanguosha->translate(skill->objectName());
            if (!skills.isEmpty())
                description += QStringLiteral("<br/>") + skills.join(QStringLiteral(" · "));
        }
    }
    QVariantMap card = option(id, Sanguosha->translate(id), description);
    card.insert("generalId", id);
    if (m_run.version >= 2) {
        for (const auto &family : HeroFamilies) {
            const auto *profile = findHero(family, id);
            if (!profile)
                continue;
            if (hero)
                card.insert("description", description + QStringLiteral("<br/>")
                    + QCoreApplication::translate("RoguelikeRun", profile->hint));
            card.insert("family", familyId(family.family));
            card.insert("familyLabel", familyLabel(family.family, true));
            break;
        }
    }
    return card;
}

QString RoguelikeRun::describeOpening(const QSanExpedition::OpeningProjection &opening) const
{
    const QString start = opening.heroStarts ? tr("You act first.") : tr("The opponent acts first.");
    QString summary = tr("Your opening: %1 → %2 HP, %3 armor, %4 cards (%5 random).")
        .arg(m_run.hp).arg(opening.hp).arg(opening.armor)
        .arg(opening.draw + opening.hand.size()).arg(opening.draw)
        + QLatin1Char(' ') + start;
    if (!opening.hand.isEmpty())
        summary += QLatin1Char('\n') + tr("Fixed hand cards: %1").arg(translatedCards(opening.hand));
    if (!opening.equipment.isEmpty())
        summary += QLatin1Char('\n') + tr("Starting equipment: %1").arg(translatedCards(opening.equipment));
    if (opening.eliteSupplyReplaced)
        summary += QLatin1Char('\n') + tr("The fixed Dismantlement replaces the elite bonus card.");
    else if (m_run.eliteSupply)
        summary += QLatin1Char('\n') + tr("Includes 1 extra card from the last elite victory.");
    return summary;
}

QVariantMap RoguelikeRun::state() const
{
    QVariantList options;
    QStringList skills, upgrades, activeCombos;
    QString error = m_error;
    const bool currentRules = m_run.version >= 2;
    const bool choosingUpgrade = m_run.phase == Phase::Camp || m_run.phase == Phase::Reward;
    if (Sanguosha && m_saveReadable) {
        for (const auto &id : battleSkills(m_run))
            skills << Sanguosha->translate(id);
        if (m_run.version == 5 && !m_run.hero.isEmpty()) {
            const auto *hero = Sanguosha->getGeneral(m_run.hero);
            for (const auto *recipe : completedCombos(m_run.version, hero, m_run.upgrades))
                activeCombos << describeCombo(*recipe);
        }
        if (currentRules) {
            for (const auto &id : m_run.upgrades) {
                if (const auto *upgrade = QSanExpedition::findUpgrade(id, m_run.version))
                    upgrades << upgradeTitle(*upgrade);
            }
        } else {
            upgrades = skills;
            if (m_run.legacyBonusDraw > 0)
                upgrades << tr("Provisions");
        }
        if (m_run.phase == Phase::Hero) {
            const auto heroes = currentRules ? m_run.heroOffers
                : shuffled(LegacyHeroes, derivedSeed(m_run.seed, 0, "heroes"));
            for (const auto &id : heroes)
                options << describeHero(id);
        } else if (m_run.phase == Phase::Route) {
            for (const auto &route : routes()) {
                const QString enemy = Sanguosha->translate(route.enemy);
                const bool elite = route.id == EliteRoute;
                const bool boss = route.id == BossRoute;
                QSanExpedition::OpeningProjection opening;
                if (m_run.version >= 3)
                    opening = projectedOpening(m_run, elite || boss);
                const int enemyDraw = opponentStartingDraw(elite || boss, opening.opponentDrawDelta);
                const QString stats = tr("%1 · %2 HP · %3 starting cards").arg(enemy).arg(route.hp).arg(enemyDraw);
                const auto title = boss ? tr("Boss") : elite ? tr("Elite") : tr("Normal");
                QString reward = boss ? tr("Win to finish the expedition.")
                    : tr("Choose one of %1 rewards after victory.").arg(currentRules || elite ? DraftSize : 2);
                if (currentRules && elite)
                    reward += QLatin1Char('\n') + tr("Victory also grants 1 extra starting card in the next battle.");
                if (m_run.version >= 3)
                    reward += QLatin1Char('\n') + describeOpening(opening);
                auto card = option(route.id, title, stats + QLatin1Char('\n') + reward);
                card.insert("generalId", route.enemy);
                options << card;
            }
        } else if (choosingUpgrade) {
            const auto ids = currentRules ? m_run.rewardOffers : legacyRewardIds();
            QList<int> pool;
            if (m_run.version >= 3) {
                for (const auto &id : ids) {
                    const auto *upgrade = QSanExpedition::findUpgrade(id, m_run.version);
                    if (upgrade && !QSanExpedition::requiredCards(upgrade->effect).isEmpty()) {
                        pool = QSanExpedition::eligibleCards();
                        break;
                    }
                }
            }
            for (const auto &id : ids)
                options << (currentRules ? describeUpgrade(id, pool) : describeLegacyReward(id));
        }
    }
    if (m_run.pendingVictory && error.isEmpty())
        error = tr("Victory is saved. Restore the expedition's rules, then retry preparing the upgrades.");
    const int eliteSupply = currentRules && (m_run.eliteSupply
        || ((m_run.phase == Phase::Reward || m_run.pendingVictory) && m_run.route == EliteRoute)) ? 1 : 0;
    int openingDraw = BaseDraw + bonusDraw(m_run) + eliteSupply;
    int openingArmor = bonusArmor(m_run);
    if (m_run.version >= 3) {
        openingDraw = 0;
        openingArmor = 0;
        const auto *general = Sanguosha && !m_run.hero.isEmpty() ? Sanguosha->getGeneral(m_run.hero) : nullptr;
        if (general && m_run.phase != Phase::Victory && m_run.phase != Phase::Defeat) {
            if (m_run.opening) {
                openingDraw = m_run.opening->draw + int(m_run.opening->hand.size());
                openingArmor = m_run.opening->armor - general->getStartHujia();
            } else {
                const bool afterVictory = m_run.phase == Phase::Reward || m_run.pendingVictory;
                const bool bossNext = m_run.stage + int(afterVictory) == LastStage;
                const auto difficult = projectedOpening(m_run, true);
                const auto normal = bossNext ? difficult : projectedOpening(m_run, false);
                const int difficultDraw = difficult.draw + int(difficult.hand.size());
                if (difficultDraw == normal.draw + normal.hand.size())
                    openingDraw = difficultDraw;
                if (difficult.armor == normal.armor)
                    openingArmor = difficult.armor - general->getStartHujia();
            }
        }
    }
    const QString hero = Sanguosha && !m_run.hero.isEmpty() ? Sanguosha->translate(m_run.hero) : QString();
    return { { "version", m_run.version }, { "phase", phaseName(m_run.phase) },
        { "stage", m_run.stage }, { "victories", victories(m_run) }, { "heroName", hero }, { "heroId", m_run.hero },
        { "hp", m_run.hp }, { "maxHp", m_run.maxHp }, { "bonusDraw", bonusDraw(m_run) },
        { "bonusArmor", openingArmor }, { "eliteSupply", eliteSupply }, { "pendingVictory", m_run.pendingVictory },
        { "openingDraw", openingDraw }, { "skills", skills }, { "upgrades", upgrades },
        { "activeCombos", activeCombos },
        { "options", options }, { "error", error },
        { "seed", m_run.phase == Phase::Idle ? QString() : seedText(m_run.seed) } };
}

void RoguelikeRun::newRun()
{
    if (m_activeBattle || !m_saveReadable
        || (m_run.phase != Phase::Idle && m_run.phase != Phase::Victory && m_run.phase != Phase::Defeat))
        return;
    for (const auto &id : EnemyIds + QStringList { BossId }) {
        if (!availableGeneral(id)) {
            reportError(tr("The expedition requires the general %1.").arg(Sanguosha->translate(id)));
            return;
        }
    }
    Run next;
    next.phase = Phase::Hero;
    next.seed = QRandomGenerator::system()->generate64();
    next.heroOffers = drawHeroOffers(next.seed, next.version);
    if (next.heroOffers.size() != DraftSize) {
        reportError(tr("The installed rules do not provide an eligible general for every expedition style."));
        return;
    }
    next.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    next.compatibility = QSanWorks::currentCompatibility();
    if (!next.compatibility.value("contentReadable").toBool()) {
        reportError(tr("Unable to verify the expedition's installed rules."));
        return;
    }
    save(next);
}

void RoguelikeRun::chooseHero(const QString &id)
{
    const bool currentRules = m_run.version >= 2;
    const auto &heroes = currentRules ? m_run.heroOffers : LegacyHeroes;
    if (m_run.phase != Phase::Hero || !heroes.contains(id))
        return;
    if (!availableGeneral(id)) {
        reportError(tr("The expedition requires the general %1.").arg(Sanguosha->translate(id)));
        return;
    }
    const General *hero = Sanguosha->getGeneral(id);
    Run next = m_run;
    next.phase = currentRules ? Phase::Camp : Phase::Route;
    next.hero = id;
    next.maxHp = hero->getMaxHp();
    next.hp = qBound(1, hero->getStartHp(), next.maxHp);
    if (currentRules) {
        next.rewardOffers = drawUpgradeOffers(next);
        if (next.rewardOffers.size() != DraftSize || !hasUpgradeCapacity(hero, {}, LastStage - 1, next.version)) {
            reportError(tr("The installed rules provide fewer than 3 eligible upgrades."));
            return;
        }
    }
    save(next);
}

void RoguelikeRun::chooseRoute(const QString &id)
{
    if (m_run.phase != Phase::Route)
        return;
    const auto choices = routes();
    for (const auto &route : choices) {
        if (route.id != id)
            continue;
        Run next = m_run;
        next.phase = Phase::Battle;
        next.route = id;
        if (next.version >= 3) {
            const auto projection = projectedOpening(next, id != NormalRoute);
            const auto pool = projection.hand.isEmpty() && projection.equipment.isEmpty()
                ? QList<int> {} : QSanExpedition::eligibleCards();
            next.opening = QSanExpedition::resolveOpening(projection, pool,
                derivedSeed(next.seed, next.stage, "opening-" + id.toLatin1()));
            if (!next.opening) {
                reportError(tr("A required opening card is unavailable in the current deck."));
                return;
            }
        }
        if (save(next))
            startBattle();
        return;
    }
}

void RoguelikeRun::resumeBattle()
{
    if (m_run.phase != Phase::Battle || m_activeBattle)
        return;
    if (m_run.pendingVictory) {
        preparePendingRewards();
        return;
    }
    if (m_pendingResult) {
        retryBattleResult();
        return;
    }
    startBattle();
}

void RoguelikeRun::preparePendingRewards()
{
    if (m_run.compatibility != QSanWorks::currentCompatibility()) {
        reportError(tr("Victory is saved. Restore the expedition's rules, then retry preparing the upgrades."));
        return;
    }
    Run next = m_run;
    next.pendingVictory = false;
    next.phase = Phase::Reward;
    next.rewardOffers = drawUpgradeOffers(next);
    if (next.rewardOffers.size() != DraftSize) {
        reportError(tr("The installed rules provide fewer than 3 eligible upgrades."));
        return;
    }
    save(next);
}

void RoguelikeRun::chooseReward(const QString &id)
{
    if (m_run.phase != Phase::Camp && m_run.phase != Phase::Reward)
        return;
    Run next = m_run;
    if (m_run.version == 1) {
        if (!legacyRewardIds().contains(id))
            return;
        if (id == HealReward)
            next.hp = qMin(next.hp + 2, next.maxHp);
        else if (id == DrawReward)
            ++next.legacyBonusDraw;
        else if (id == HealthReward) {
            ++next.hp;
            ++next.maxHp;
        } else {
            next.legacySkills.append(id);
        }
    } else {
        const auto *upgrade = QSanExpedition::findUpgrade(id, next.version);
        if (!upgrade || !next.rewardOffers.contains(id))
            return;
        const auto pool = upgrade->version >= 3 && !QSanExpedition::requiredCards(upgrade->effect).isEmpty()
            ? QSanExpedition::eligibleCards() : QList<int> {};
        if (!upgradeEligible(m_run, *upgrade, pool)) {
            reportError(tr("This upgrade is unavailable with the installed rules."));
            return;
        }
        next = withUpgrade(m_run, *upgrade);
        next.rewardOffers.clear();
        next.rerolledOffers.clear();
        next.eliteSupply = m_run.phase == Phase::Reward && m_run.route == EliteRoute;
    }
    if (m_run.phase == Phase::Reward)
        ++next.stage;
    next.phase = Phase::Route;
    next.route.clear();
    save(next);
}

bool RoguelikeRun::canRerollRewardAt(int slot) const
{
    return m_run.version >= 6 && (m_run.phase == Phase::Camp || m_run.phase == Phase::Reward)
        && m_run.rewardOffers.size() == DraftSize && slot >= 0 && slot < DraftSize
        && !m_run.rerolledOffers.contains(slot) && !m_savePath.isEmpty() && m_saveReadable
        && !m_saveChangedElsewhere && !m_activeBattle && !m_pendingResult && !m_run.pendingVictory;
}

void RoguelikeRun::rerollReward(const QString &id)
{
    const int slot = int(m_run.rewardOffers.indexOf(id));
    if (!canRerollRewardAt(slot))
        return;
    const auto *original = QSanExpedition::findUpgrade(id, m_run.version);
    if (!original)
        return;

    QSet<QString> seen;
    for (const auto &offered : m_run.rewardOffers)
        seen.insert(offered);
    for (const auto &previous : m_run.rerolledOffers)
        seen.insert(previous);

    int keptAugments = 0;
    bool keptSkillAugment = false;
    QSet<QString> keptDimensions;
    for (int i = 0; i < DraftSize; ++i) {
        if (i == slot)
            continue;
        const auto *kept = QSanExpedition::findUpgrade(m_run.rewardOffers.at(i), m_run.version);
        if (!kept)
            return;
        keptDimensions.insert(QSanExpedition::upgradeDimension(*kept));
        keptAugments += int(kept->effect == Effect::Augment);
        keptSkillAugment = keptSkillAugment || kept->effect == Effect::SkillAugment;
    }
    const auto originalDimension = QSanExpedition::upgradeDimension(*original);
    const QByteArray domain = m_run.phase == Phase::Camp ? QByteArrayLiteral("camp") : m_run.route.toLatin1();
    const auto seed = derivedSeed(m_run.seed, m_run.stage, domain + "-reroll-" + QByteArray::number(slot));
    const auto eligible = eligibleActionRewards(m_run);
    const bool canSpecialize = m_run.version >= 7 && hasSkillAugment(eligible, m_run.version);
    const int minCommon = canSpecialize ? 1 : MinimumAugments;
    const bool preferSkillAugment = original->effect == Effect::SkillAugment && !keptSkillAugment;
    const auto candidates = shuffled(eligible, seed);
    const Upgrade *replacement = nullptr;
    std::tuple<bool, bool, bool, bool> bestScore {};
    for (const auto &candidate : candidates) {
        if (seen.contains(candidate))
            continue;
        const auto *upgrade = QSanExpedition::findUpgrade(candidate, m_run.version);
        if (keptAugments + int(upgrade->effect == Effect::Augment) < minCommon)
            continue;
        const auto dimension = QSanExpedition::upgradeDimension(*upgrade);
        const std::tuple<bool, bool, bool, bool> score { preferSkillAugment && upgrade->effect == Effect::SkillAugment,
            upgrade->family == original->family,
            !keptDimensions.contains(dimension), dimension != originalDimension };
        if (!replacement || score > bestScore) {
            replacement = upgrade;
            bestScore = score;
        }
    }
    if (!replacement) {
        reportError(tr("No replacement is available for this reward."));
        return;
    }
    Run next = m_run;
    next.rerolledOffers.insert(slot, id);
    next.rewardOffers[slot] = replacement->id;
    save(next);
}

void RoguelikeRun::abandonRun()
{
    if (m_run.phase == Phase::Idle || m_activeBattle)
        return;
    if (save(Run {}))
        m_pendingResult.reset();
}

void RoguelikeRun::startBattle()
{
    if (!m_saveReadable || m_activeBattle || m_pendingResult || m_run.pendingVictory)
        return;
    if (m_run.version >= 2 && m_run.stage < LastStage
        && !hasUpgradeCapacity(Sanguosha->getGeneral(m_run.hero), m_run.upgrades,
            LastStage - m_run.stage - 1, m_run.version)) {
        reportError(tr("The installed rules provide fewer than 3 eligible upgrades."));
        return;
    }
    const auto candidates = routes();
    for (const auto &route : candidates) {
        if (route.id != m_run.route)
            continue;
        const auto &locked = m_run.opening;
        if (m_run.version >= 3) {
            const auto projection = projectedOpening(m_run, route.id != NormalRoute);
            const auto pool = locked && (!locked->hand.isEmpty() || !locked->equipment.isEmpty())
                ? QSanExpedition::eligibleCards() : QList<int> {};
            if (!locked || !QSanExpedition::matchesOpening(projection, *locked, pool)) {
                reportError(tr("The locked opening no longer matches the current rules or deck."));
                return;
            }
        }
        ScenarioWork::LegacySceneDocument setup;
        QMap<QString, QString> hero {
            { "general", m_run.hero }, { "role", "lord" }, { "starter", "true" },
            { "hp", QString::number(m_run.hp) }, { "maxhp", QString::number(m_run.maxHp) },
            { "draw", QString::number(BaseDraw + bonusDraw(m_run) + int(m_run.eliteSupply)) }
        };
        const auto skills = sceneSkillGrants(m_run);
        if (!skills.isEmpty())
            hero.insert("acquireSkills", skills.join(QLatin1Char(',')));
        const int enemyDraw = opponentStartingDraw(route.id != NormalRoute, locked ? locked->opponentDrawDelta : 0);
        QMap<QString, QString> enemy {
            { "general", route.enemy }, { "role", "rebel" }, { "hp", QString::number(route.hp) },
            { "maxhp", QString::number(route.hp) }, { "draw", QString::number(enemyDraw) }
        };
        if (locked) {
            hero.insert("hp", QString::number(locked->hp));
            hero.insert("draw", QString::number(locked->draw));
            hero.insert("hujia", QString::number(locked->armor));
            if (!locked->hand.isEmpty())
                hero.insert("hand", sceneCardIds(locked->hand));
            if (!locked->equipment.isEmpty())
                hero.insert("equip", sceneCardIds(locked->equipment));
            if (!locked->heroStarts) {
                hero.remove("starter");
                enemy.insert("starter", "true");
            }
        } else if (bonusArmor(m_run) > 0) {
            const auto *general = Sanguosha->getGeneral(m_run.hero);
            if (!general) {
                reportError(tr("The expedition requires the general %1.").arg(Sanguosha->translate(m_run.hero)));
                return;
            }
            hero.insert("hujia", QString::number(general->getStartHujia() + bonusArmor(m_run)));
        }
        setup.players = { hero, enemy };

        ScenarioWork::SceneDefinition scene;
        scene.id = QStringLiteral("expedition-battle");
        scene.title = QStringLiteral("Roguelike Expedition");
        scene.setup = ScenarioWork::serializeLegacyScene(setup);
        scene.revision = ScenarioWork::computeSceneRevision(scene);

        ScenarioWork::WorkLaunch launch;
        launch.work.id = m_run.id;
        launch.work.title = scene.title;
        launch.work.rules = { { "secondGeneral", false } };
        launch.work.compatibility = m_run.compatibility;
        launch.work.carry.hp = launch.work.carry.maxhp = true;
        launch.work.scenes = { scene };
        launch.entryId = QStringLiteral("battle-%1-%2").arg(m_run.stage).arg(route.id);
        launch.work.entries = { { launch.entryId, scene.id, scene.revision, scene.title, {}, {} } };
        launch.work.revision = ScenarioWork::computeRevision(launch.work);
        launch.runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_activeBattle = launch;
        m_error.clear();
        emit stateChanged();
        emit battleRequested(launch, derivedSeed(m_run.seed, m_run.stage, route.id.toLatin1()));
        return;
    }
}

bool RoguelikeRun::recordBattleResult(const ScenarioWork::StageRunResult &result)
{
    if (!m_activeBattle || m_run.phase != Phase::Battle || m_pendingResult
        || result.runId != m_activeBattle->runId || result.workId != m_activeBattle->work.id
        || result.revision != m_activeBattle->work.revision || result.entryId != m_activeBattle->entryId)
        return false;
    m_pendingResult = result;
    return retryBattleResult();
}

bool RoguelikeRun::retryBattleResult()
{
    if (m_run.phase != Phase::Battle || !m_pendingResult)
        return false;
    Run next = m_run;
    const auto &result = *m_pendingResult;
    if (result.success && !result.aborted) {
        next.hp = result.carry.values.value("hp").toInt(0);
        next.maxHp = result.carry.values.value("maxhp").toInt(0);
        if (next.hp < 1 || next.hp > next.maxHp || next.maxHp > MaxHealth) {
            m_pendingResult.reset();
            reportError(tr("The battle returned invalid hero health."));
            return false;
        }
        next.phase = next.stage == LastStage ? Phase::Victory : Phase::Reward;
        if (next.version >= 4 && next.phase == Phase::Reward && next.route == NormalRoute
            && next.hp < next.maxHp && next.upgrades.contains(FieldTriageReward)) {
            int recovery = 1;
            const auto *hero = Sanguosha->getGeneral(next.hero);
            for (const auto *recipe : completedCombos(next.version, hero, next.upgrades))
                recovery += recipe->extraFieldRecovery;
            next.hp = qMin(next.hp + recovery, next.maxHp);
        }
    } else {
        next.phase = Phase::Defeat;
        next.hp = 0;
    }
    if (next.phase != Phase::Reward)
        next.route.clear();
    if (next.version >= 2) {
        next.eliteSupply = false;
        next.opening.reset();
        if (next.phase == Phase::Reward) {
            next.rewardOffers = drawUpgradeOffers(next);
            if (next.rewardOffers.size() != DraftSize) {
                // Commit the win and settled health while leaving reward generation retryable.
                next.phase = Phase::Battle;
                next.pendingVictory = true;
                next.rewardOffers.clear();
            }
        }
    }
    if (!save(next))
        return false;
    m_pendingResult.reset();
    if (m_run.version >= 6 && m_run.phase == Phase::Reward && !m_activeBattle)
        emit stateChanged();
    return true;
}

void RoguelikeRun::battleClosed(const QString &error)
{
    const bool rewardReady = m_activeBattle && m_run.version >= 6 && m_run.phase == Phase::Reward;
    m_activeBattle.reset();
    if (!error.isEmpty())
        reportError(error);
    else if (rewardReady)
        emit stateChanged();
}
