#include "player.h"
#include "correction-trace.h"
#include "hegemony-mode.h"
#include "engine.h"
#include "qt-collection-utils.h"
#include "room.h"
#include "serverplayer.h"
#include "skill-instance-utils.h"
//#include "client.h"
#include "standard.h"
#include "settings.h"
#include "server-info.h"
#include "exppattern.h"
#include "wrapped-card.h"
#include "card-lifetime-manager.h"
#include <src/util/ThreadSafeHelper.h>
#include "ai-probe.h"
#include "skill-set-generation.h"
#include "skill-owner-index.h"
#include <QDynamicPropertyChangeEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStringTokenizer>
#include <QVarLengthArray>
#include <atomic>
#include <algorithm>
#include <iterator>
#include <utility>

namespace {
// Bumped whenever a Player is created or destroyed; sibling lists cached per
// parent are rebuilt when it, or the parent's child count, changes.
std::atomic<quint64> g_playerGeneration{1};
std::atomic<quint64> g_controlStateGeneration{1};
std::atomic<quint64> g_flagGeneration{1};
std::atomic<quint64> g_positiveMarkGeneration{1};
std::atomic<quint64> g_tagPresenceGeneration{1};
// Single-key writes need only invalidate lookups in the same bucket.
// Collisions cause a fresh scan. Bulk replacements invalidate every bucket.
struct PresenceBuckets {
    std::atomic<quint64> versions[128]{};
    std::atomic<quint64> &operator()(const QString &key)
    {
        return versions[qHash(key, 0) % std::size(versions)];
    }
};
PresenceBuckets tagBucket, markBucket;

// A family of per-owner tags shares its first character. Only membership
// changes matter to an index of seats. Values are always read from the seat.
std::atomic<quint64> tagInitialVersions[256]{};

std::atomic<quint64> &tagInitialBucket(QChar initial)
{
    return tagInitialVersions[initial.unicode() % std::size(tagInitialVersions)];
}

void invalidateTagKey(const QString &key)
{
    tagBucket(key).fetch_add(1, std::memory_order_relaxed);
    if (!key.isEmpty()) tagInitialBucket(key.front()).fetch_add(1, std::memory_order_relaxed);
}

std::atomic<quint64> g_markReplacements{0};
std::atomic<quint64> g_controllerTagGeneration{0};
std::atomic<quint64> g_lifeGeneration{1};
std::atomic<quint64> g_seatGeneration{1};
std::atomic<quint64> g_objectNameGeneration{1};
std::atomic<quint64> g_dynamicPropertyGeneration{1};
}

Player::Player(QObject *parent)
    : QObject(parent), owner(false), general(nullptr), general2(nullptr),
    actual_general1(nullptr), actual_general2(nullptr),
    m_gender(General::Sexless), hp(-1), max_hp(-1), role("unknown"), state("online"),
    seat(0), player_seat(0), alive(true), removed(false), phase(NotActive),
    general_showed(false), general2_showed(false),
    face_up(true), chained(false),
    hasjudgearea(true),
    role_shown(false)
{
	equip_area << 0 << 1 << 2 << 3 << 4;
	static QList<const char*> areas;
	if(areas.isEmpty()) areas << "weapon_area" << "armor_area" << "defensive_horse_area" << "offensive_horse_area" << "treasure_area";
	foreach(int ea, equip_area) setProperty(areas[ea], true);
	connect(this, &QObject::objectNameChanged, this, [] {
		g_objectNameGeneration.fetch_add(1, std::memory_order_relaxed);
	}, Qt::DirectConnection);
	g_playerGeneration.fetch_add(1, std::memory_order_acq_rel);
}

void Player::setScreenName(const QString &screen_name)
{
    this->screen_name = screen_name;
}

QString Player::screenName() const
{
    return screen_name;
}

bool Player::isOwner() const
{
    return owner;
}

void Player::setOwner(bool owner)
{
    if (this->owner != owner){
        this->owner = owner;
        emit owner_changed(owner);
    }
}

bool Player::hasShownRole() const
{
    return role_shown;
}

void Player::setShownRole(bool shown)
{
    if (role_shown == shown) return;
    this->role_shown = shown;
    emit gameplay_property_changed();
}

void Player::setHp(int hp)
{
    if (this->hp != hp){
        const int before = this->hp;
        this->hp = hp;
        numericStateCommitted("hp", before, max_hp, handcards.size());
        emit hp_changed();
    }
}

int Player::getHp() const
{
    return hp;
}

int Player::getMaxHp() const
{
    return max_hp;
}

void Player::setMaxHp(int max_hp)
{
    if (this->max_hp != max_hp){
		const int hpBefore = hp, maxHpBefore = this->max_hp;
		this->max_hp = max_hp;
		if (hp > max_hp)
			hp = max_hp;
		numericStateCommitted("maxhp", hpBefore, maxHpBefore, handcards.size());
		emit hp_changed();
	}
}

void Player::numericStateCommitted(const char *, int, int, int)
{
    // Clients keep their existing presentation-only setters.
}

int Player::getLostHp() const
{
    return max_hp - qMax(hp, 0);
}

namespace {

// The turn flag can be absent, or present on more than one living sibling.
// Retain QObject sibling order, independent of the room's current seat.
QList<qsizetype> currentSeatIndices(const QList<const Player *> &living, quint64 flags, quint64 skills)
{
    static thread_local QList<const Player *> roster;
    static thread_local QList<qsizetype> indices;
    static thread_local quint64 lastFlags = 0, lastSkills = 0;
    // Managed restore swaps flags directly and also advances the skill set.
    if (flags != lastFlags || skills != lastSkills
        || !roster.isSharedWith(living) || roster.size() != living.size()) {
        indices.clear();
        for (qsizetype i = 0; i < living.size(); ++i)
            if (living.at(i)->hasFlag(QStringLiteral("CurrentPlayer"))) indices.append(i);
        roster = living;
        lastFlags = flags;
        lastSkills = skills;
    }
    return indices;
}

template<typename Accept>
const Player *findCurrentSeat(const Player *source, bool includeSelf, Accept accept)
{
    const auto living = source->getAliveSiblings(true);
    const bool live = TargetModSkillQueryScope::isActive();
    const auto flags = Player::flagGeneration();
    const auto skills = SkillSet::generation();
    const auto indices = live ? QList<qsizetype>() : currentSeatIndices(living, flags, skills);
    qsizetype next = 0;
    for (qsizetype i = 0; i < living.size(); ++i) {
        // A lord-skill callback can move the flag. Resume with the next
        // original sibling, reading live flags for the rest of this query.
        if (!live && flags == Player::flagGeneration() && skills == SkillSet::generation()) {
            if (next == indices.size()) break;
            i = indices.at(next++);
        } else if (!living.at(i)->hasFlag(QStringLiteral("CurrentPlayer"))) {
            continue;
        }
        const Player *player = living.at(i);
        if ((includeSelf || player != source) && accept(player)) return player;
    }
    return nullptr;
}

} // namespace

bool Player::isWounded() const
{
    if (hp < 0 || hp < max_hp) return true;
    return findCurrentSeat(this, false, [this](const Player *p) {
        return p->hasLordSkill(QStringLiteral("guiming")) && hasLordSkillKingdom(QStringLiteral("wu"), p);
    }) != nullptr;
}

General::Gender Player::getGender() const
{
    return m_gender;
}

void Player::setGender(General::Gender gender)
{
    if (m_gender == gender) return;
    m_gender = gender;
    emit gameplay_property_changed();
}

bool Player::isMale() const
{
    return m_gender == General::Male;
}

bool Player::isFemale() const
{
    return m_gender == General::Female;
}

bool Player::isNeuter() const
{
    return m_gender == General::Neuter;
}

int Player::getSeat() const
{
    return seat;
}

void Player::setSeat(int seat)
{
    if (this->seat == seat) return;
    this->seat = seat;
    g_seatGeneration.fetch_add(1, std::memory_order_relaxed);
    emit gameplay_property_changed();
}

Player::~Player()
{
    g_playerGeneration.fetch_add(1, std::memory_order_acq_rel);
    clearTags();
}

int Player::getPlayerSeat() const
{
    return player_seat;
}

void Player::setPlayerSeat(int player_seat)
{
    if (this->player_seat == player_seat) return;
    this->player_seat = player_seat;
    emit gameplay_property_changed();
}

bool Player::isClientPlayer() const {
    return inherits("ClientPlayer");
}

bool Player::isAdjacentTo(const Player *another) const
{
    if (seat<0||another->seat<0) return false;
    if (qAbs(seat-another->seat)==1) return true;
	int min = seat, max = seat;
	foreach(const Player *p, getAliveSiblings()){
		if (p->seat<0) continue;
		min = qMin(min,p->seat);
		max = qMax(max,p->seat);
	}
    return (seat == min && another->seat == max)
        || (seat == max && another->seat == min);
}

bool Player::isAlive() const
{
    return alive;
}

bool Player::isDead() const
{
    return !alive;
}

bool Player::isRest() const
{
    return property("RestPlayer").toBool();
}

void Player::setAlive(bool alive)
{
    if (this->alive == alive) return;
    this->alive = alive;
    g_lifeGeneration.fetch_add(1, std::memory_order_relaxed);
    emit gameplay_property_changed();
}

QString Player::getFlags() const
{
    return getFlagList().join("|");
}

bool Player::hasFlagContaining(const QString &part) const
{
    for (const QString &flag : flags) {
        if (flag.contains(part)) return true;
    }
    return false;
}

QStringList Player::getFlagList() const
{
    return QStringList(flags.values());
}

bool Player::matchesFlagList(const QStringList &expected) const
{
    // Compare the same iteration order as getFlagList(), without building a list.
    return flags.size() == expected.size()
        && std::equal(flags.cbegin(), flags.cend(), expected.cbegin());
}

quint64 Player::positiveMarkGeneration()
{
    return g_positiveMarkGeneration.load(std::memory_order_relaxed);
}

quint64 Player::markPresenceVersion(const QString &mark)
{
    // Both counters only increase. A map replacement invalidates every name
    // without touching each bucket. A collision only causes another scan.
    return g_markReplacements.load(std::memory_order_relaxed)
        + markBucket(mark).load(std::memory_order_relaxed);
}

void Player::invalidatePositiveMarks(const QString *changed)
{
    auto &version = changed ? markBucket(*changed) : g_markReplacements;
    version.fetch_add(1, std::memory_order_relaxed);
    g_positiveMarkGeneration.fetch_add(1, std::memory_order_relaxed);
}

quint64 Player::flagGeneration()
{
    return g_flagGeneration.load(std::memory_order_relaxed);
}

quint64 Player::lifeGeneration()
{
    return g_lifeGeneration.load(std::memory_order_relaxed);
}

quint64 Player::seatGeneration()
{
    return g_seatGeneration.load(std::memory_order_relaxed);
}

quint64 Player::objectNameGeneration()
{
    return g_objectNameGeneration.load(std::memory_order_relaxed);
}

quint64 Player::dynamicPropertyGeneration()
{
    return g_dynamicPropertyGeneration.load(std::memory_order_relaxed);
}

void Player::setFlags(const QString &flag)
{
    if (flag == ".") {
        // clearFlags owns the notification, including the unchanged-state check.
        clearFlags();
        return;
    }
    const bool removing = flag.startsWith("-");
    const QString name = removing ? flag.mid(1) : flag;
    if (flags.contains(name) == !removing) return;
    if (removing)
        flags.remove(name);
    else
        flags.insert(name);
    g_flagGeneration.fetch_add(1, std::memory_order_relaxed);
    emit gameplay_property_changed();
}

bool Player::hasFlag(const QString &flag) const
{
    // Rule hypotheses overlay reads only; actual flags and revision never change.
    return TargetModSkillQueryScope::flagValue(this, flag, flags.contains(flag));
}

void Player::clearFlags()
{
    if (flags.isEmpty()) return;
    flags.clear();
    g_flagGeneration.fetch_add(1, std::memory_order_relaxed);
    emit gameplay_property_changed();
}


// Both range queries and equipment effects walk the same definitions. Only
// skip the unowned prefix: the first callback may grant a later skill, so
// the rest of that particular walk must still use live ownership and order.
QList<const ViewAsEquipSkill *> Player::viewAsEquipCandidates() const
{
    const auto skills = Sanguosha->getViewAsEquipSkills();
    static thread_local QList<const ViewAsEquipSkill *> source;
    static thread_local QHash<const Player *, qsizetype> first;
    static thread_local quint64 generation = 0, definitions = 0, players = 0;
    const quint64 gen = SkillSet::generation();
    const quint64 serial = Skill::definitionMutationSerial();
    const quint64 lifetime = g_playerGeneration.load(std::memory_order_acquire);
    if (generation != gen || definitions != serial || players != lifetime
        || !source.isSharedWith(skills) || source.size() != skills.size()) {
        first.clear();
        source = skills;
        generation = gen;
        definitions = serial;
        players = lifetime;
    }
    const auto found = first.constFind(this);
    if (found != first.cend()) return skills.mid(found.value());
    qsizetype i = 0;
    while (i < skills.size()) {
        const auto *skill = skills.at(i);
        if (skill && ownsSkill(skill->objectName())) break;
        ++i;
    }
    first.insert(this, i);
    return skills.mid(i);
}

namespace {

bool playerMayHaveVirtualEquip(const Player *player)
{
    if (!player) return false;
    if (!player->property("View_As_Equips_List").toString().isEmpty())
        return true;
    const auto skills = player->viewAsEquipCandidates();
    for (const auto *skill : skills) {
        if (skill && player->hasSkill(skill->objectName()))
            return true;
    }
    return false;
}

bool inZhaofuRange(const Player *from, const Player *target, const QList<const Player *> &living)
{
    const QString name = QStringLiteral("zhaofu");
    return SkillOwnerIndex::visitLordSkillCandidates(living, name, [&](const Player *holder) {
        return holder != from && holder->hasLordSkill(name)
            && from->hasLordSkillKingdom(QStringLiteral("wu"), holder) && holder->distanceTo(target) == 1;
    });
}

bool attackRangeBanned(const Player *from, const Player *target)
{
    const QString banned = from->property("BanAttackRange").toString();
    const QString name = target->objectName();
    // The original split retained empty entries, including an empty list string.
    if (banned.isEmpty()) return name.isEmpty();
    for (QStringView entry : QStringView(banned).tokenize(QLatin1Char('+')))
        if (entry == name) return true;
    return false;
}

} // namespace

int Player::getAttackRange(bool include_weapon) const
{
    CorrectionTrace trace("Attack range", this);
    if (trace) {
        trace.context(CorrectionTrace::tr("includeWeapon=%1").arg(include_weapon));
        trace.note(QStringLiteral("default base"), 1);
    }
    if (hasFlag("InfinityAttackRange"))
        return trace.finish(999, (trace ? CorrectionTrace::tr("InfinityAttackRange flag") : QString()));

    int range = Sanguosha->correctAttackRange(this, include_weapon, true);
    if (trace) trace.note(QStringLiteral("fixed correction"), range);
    if (range<0) range = 1;

    if (include_weapon&&hasSkill("benshi"))
        include_weapon = false;
    if (trace && !include_weapon) trace.note(QStringLiteral("weapon scan disabled"), 0);

    if (include_weapon){
        // Physical weapons first. Only scan the full Weapon catalog (and thus
        // viewAsEquip) when this player can actually grant virtual equips —
        // otherwise 50p AI WorldView does weapons×players×TriggerOrder findChildren
        // work for every seat every decision.
        const QList<const Player *> areaOwners = effectiveEquipAreaOwners();
        for (const Player *areaOwner : areaOwners) {
            for (const EquipCard *eq : areaOwner->getWeapons()) {
                const Weapon *w = qobject_cast<const Weapon *>(eq);
                if (!w || (card_limitation.contains(Card::MethodEffect)
                           && isEquipsNullified(w, nullptr, areaOwner)))
                    continue;
                const int weaponRange = w->getRange(this);
                if (trace) trace.note(QStringLiteral("weapon range"), weaponRange, w->objectName());
                if (range == 1) range = weaponRange;
                else range = qMax(range, weaponRange);
            }
        }
        if (playerMayHaveVirtualEquip(this)) {
            static QList<const Weapon *> weapons = Sanguosha->findChildren<const Weapon *>();
            foreach (const Weapon *w, weapons) {
                if (hasWeapon(w->objectName())) {
                    const int weaponRange = w->getRange(this);
                    if (trace) trace.note(QStringLiteral("virtual weapon range"), weaponRange, w->objectName());
                    if (range == 1) range = weaponRange;
                    else range = qMax(range, weaponRange);
                }
            }
        }
    }
    const int extra = Sanguosha->correctAttackRange(this, include_weapon, false);
    if (trace) trace.note(QStringLiteral("add correction"), extra);
    range += extra;
    return trace.finish(qMax(range, 0), (trace ? CorrectionTrace::tr("clamped >= 0") : QString()));
}

bool Player::inMyAttackRange(const Player *other, int distance_fix, bool chengwu) const
{
    if (attack_range_pair.contains(other)) return true;
    if (this == other || attackRangeBanned(this, other)) return false;

	if (other->property("inMyAttackRangeKingdoms").toString().contains(getKingdom()))
		return true;

    if (inZhaofuRange(this, other, getAliveSiblings(true))) return true;

    if (chengwu && hasLordSkill("jinchengwu")){
        foreach(const Player *p, getAliveSiblings()){
            if (p->hasLordSkillKingdom("jin", this) && p->inMyAttackRange(other, distance_fix, false))
                return true;
        }
    }

    return distanceTo(other, distance_fix) <= getAttackRange();
}

static bool canUseEquipArea(const Player *areaOwner, int slot, bool needArea);

bool Player::inMyAttackRange(const Player *other, QList<int> card_ids, bool chengwu) const
{
    if (card_ids.isEmpty()) return inMyAttackRange(other, 0, chengwu);

    // Preserve the unconditional range rules before simulating equipment loss.
    if (attack_range_pair.contains(other)) return true;
    if (!other || this == other || attackRangeBanned(this, other))
        return false;
    if (other->property("inMyAttackRangeKingdoms").toString().contains(getKingdom())) return true;
    const auto living = getAliveSiblings(true);
    if (inZhaofuRange(this, other, living)) return true;
    if (chengwu && hasLordSkill("jinchengwu")) {
        for (const Player *p : living)
            if (p != this && p->hasLordSkillKingdom("jin", this) && p->inMyAttackRange(other, card_ids, false))
                return true;
    }

    bool weaponPaid = false;
    int remainingWeaponRange = -1;
    bool offensiveHorsePaid = false;
    bool remainingHorseFound = false;
    int remainingHorseCorrection = 0;
    QSet<const Player *> originalHorseAreas, remainingHorseAreas;
    QSet<QString> remainingHorseNames;
    const bool hegemony = Config.EnableHegemony;
    const auto equipped = getEffectiveEquips();
    for (const EffectiveEquip &source : equipped) {
        const Card *card = Sanguosha->getCard(source.cardId);
        if (!card) continue;
        const Card *real = card->getRealCard();
        const bool isPayment = card_ids.contains(source.cardId);
        if (const auto *weapon = qobject_cast<const Weapon *>(real)) {
            // Rebuild from surviving effects when paying with a weapon in a
            // benefiting area. Ordinary range can include disabled weapons.
            if (isPayment) weaponPaid = true;
            else if (canUseEquipArea(source.areaOwner, EquipCard::WeaponLocation, true)
                     && !isEquipsNullified(weapon, nullptr, source.areaOwner))
                remainingWeaponRange = qMax(remainingWeaponRange, weapon->getRange(this));
        } else if (const auto *horse = qobject_cast<const Horse *>(real);
                   horse && source.areaOwner->getEquipRealSlots(source.cardId).contains(EquipCard::OffensiveHorseLocation)) {
            if (!originalHorseAreas.contains(source.areaOwner)) {
                originalHorseAreas.insert(source.areaOwner);
                if (isPayment && !isEquipsNullified(horse, other, source.areaOwner))
                    offensiveHorsePaid = true;
            }
            if (isPayment) continue;
            if (!hegemony && horse->location() == EquipCard::OffensiveHorseLocation
                && canUseEquipArea(source.areaOwner, EquipCard::OffensiveHorseLocation, true)
                && !isEquipsNullified(horse, nullptr, source.areaOwner))
                remainingHorseNames.insert(horse->objectName());
            // The physical distance rule reads the first horse in each area.
            if (remainingHorseAreas.contains(source.areaOwner)) continue;
            remainingHorseAreas.insert(source.areaOwner);
            if (isEquipsNullified(horse, other, source.areaOwner)) continue;
            const int correction = hegemony ? horse->getCorrect() : horse->getCorrect(this);
            remainingHorseCorrection = hegemony && !remainingHorseFound ? correction
                : qMin(remainingHorseCorrection, correction);
            remainingHorseFound = true;
        }
    }

    const bool reduceWeaponRange = weaponPaid && !hasFlag("InfinityAttackRange") && !hasSkill("benshi");
    const bool mayHaveVirtualEquip = (reduceWeaponRange || offensiveHorsePaid) && playerMayHaveVirtualEquip(this);
    int distanceFix = 0;
    if (offensiveHorsePaid) {
        int currentHorseCorrection = getEffectiveHorseCorrection(false, other);
        if (!hegemony && mayHaveVirtualEquip) {
            static const auto horses = Sanguosha->findChildren<const OffensiveHorse *>();
            for (const OffensiveHorse *horse : horses) {
                const QString name = horse->objectName();
                if (hasOffensiveHorse(name))
                    currentHorseCorrection = qMin(currentHorseCorrection, horse->getCorrect(this));
                if (remainingHorseNames.contains(name)
                    || hasVirtualEquipEffect(name, EquipCard::OffensiveHorseLocation, nullptr, true))
                    remainingHorseCorrection = qMin(remainingHorseCorrection, horse->getCorrect(this));
            }
        }
        distanceFix = remainingHorseCorrection - currentHorseCorrection;
    }

    int range;
    if (reduceWeaponRange) {
        if (mayHaveVirtualEquip) {
            static const auto weapons = Sanguosha->findChildren<const Weapon *>();
            for (const Weapon *weapon : weapons)
                if (hasVirtualEquipEffect(weapon->objectName(), EquipCard::WeaponLocation, nullptr, true))
                    remainingWeaponRange = qMax(remainingWeaponRange, weapon->getRange(this));
        }
        const int fixed = Sanguosha->correctAttackRange(this, true, true);
        const int base = qMax(fixed < 0 ? 1 : fixed, remainingWeaponRange);
        range = qMax(0, base + Sanguosha->correctAttackRange(this, true, false));
    } else {
        range = getAttackRange();
    }
    return distanceTo(other, distanceFix) <= range;
}

void Player::setFixedDistance(const Player *player, int distance)
{
    fixed_distance.insert(player, distance);
    emit gameplay_property_changed();
}

void Player::removeFixedDistance(const Player *player, int distance)
{
    if (fixed_distance.remove(player, distance)) emit gameplay_property_changed();
}

void Player::insertAttackRangePair(const Player *player)
{
    attack_range_pair.append(player);
}

void Player::removeAttackRangePair(const Player *player)
{
    attack_range_pair.removeOne(player);
}

int Player::distanceTo(const Player *other, int distance_fix) const
{
    CorrectionTrace trace("Distance", this, other);
    if (trace) trace.context(CorrectionTrace::tr("distance_fix=%1").arg(distance_fix));
    if (AiProbe::enabled()) AiProbe::bump(AiProbe::Slot_distanceTo);
	if (!other || this == other)
		return trace.finish(0, (trace ? CorrectionTrace::tr("null or self target") : QString()));
	if(other->seat<0)
		return trace.finish(999, (trace ? CorrectionTrace::tr("target seat < 0") : QString()));

    if (inherits("ClientPlayer")) {
        if (fixed_distance.contains(other)) {
            int fixed = 999;
            foreach (int d, fixed_distance.values(other)) {
                if (fixed > d) fixed = d;
            }
            return fixed;
        }

        QString prop_name = QString("distanceTo_%1").arg(other->objectName());
        QVariant cached_distance = property(prop_name.toLatin1().constData());
        if (cached_distance.isValid()) {
            int result = cached_distance.toInt() + distance_fix;
            return qMax(result, 1);
        }

        int right = qAbs(seat - other->seat);
        right = qMin(aliveCount() - right, right);

        const EquipCard *self_oh = getOffensiveHorse();
        if (self_oh) {
            const Horse *horse = qobject_cast<const Horse *>(self_oh);
            if (horse)
                right -= horse->getCorrect(this);
        }

        const EquipCard *other_dh = other->getDefensiveHorse();
        if (other_dh) {
            const Horse *horse = qobject_cast<const Horse *>(other_dh);
            if (horse)
                right += horse->getCorrect(other);
        }

        right += distance_fix;
        return qMax(right, 1);
    }

	int right = Sanguosha->correctDistance(this, other, true);
	if (trace) trace.note(QStringLiteral("fixed correction"), right);
	if (right>0) return trace.finish(right, (trace ? CorrectionTrace::tr("fixed skill override") : QString()));

	if (fixed_distance.contains(other)){
		right = 999;
		foreach(int d, fixed_distance.values(other)){
			if (right > d) right = d;
		}
		return trace.finish(right, (trace ? CorrectionTrace::tr("fixed distance map minimum") : QString()));
	}

	right = qAbs(seat - other->seat);
	right = qMin(aliveCount() - right, right);

	if (trace) trace.note(QStringLiteral("seat distance base"), right);
    const int correction = Sanguosha->correctDistance(this, other);
    if (trace) trace.note(QStringLiteral("add correction"), correction);
	right += correction;
	if (trace) trace.note(QStringLiteral("add distance_fix"), distance_fix);
	right += distance_fix;

	return trace.finish(qMax(right, 1), (trace ? CorrectionTrace::tr("clamped >= 1") : QString()));
}

void Player::setGeneral(const General *new_general)
{
    if (this->general != new_general){
        this->general = new_general;

        if (new_general && kingdom.isEmpty())
            setKingdom(new_general->getKingdom());

        emit general_changed();
    }
}

void Player::setGeneralName(const QString &general_name)
{
    const General *new_general = Sanguosha->getGeneral(general_name);
    //Q_ASSERT(general_name.isEmpty() || new_general);
    if(new_general) setGeneral(new_general);
}

QString Player::getGeneralName() const
{
    if (general)
        return general->objectName();
    return "";
}

void Player::setGeneral2Name(const QString &general_name)
{
    const General *new_general = Sanguosha->getGeneral(general_name);
    if (general2 != new_general){
        general2 = new_general;

        emit general2_changed();
    }
}

QString Player::getGeneral2Name() const
{
    if (general2)
        return general2->objectName();
    return "";
}

const General *Player::getGeneral2() const
{
    return general2;
}

const General *Player::getActualGeneral1() const
{
    return actual_general1;
}

const General *Player::getActualGeneral2() const
{
    return actual_general2;
}

QString Player::getActualGeneral1Name() const
{
    return actual_general1 ? actual_general1->objectName() : QString();
}

QString Player::getActualGeneral2Name() const
{
    return actual_general2 ? actual_general2->objectName() : QString();
}

void Player::setActualGeneral1(const General *new_general)
{
    if (actual_general1 == new_general) return;
    actual_general1 = new_general;
    emit gameplay_property_changed();
}

void Player::setActualGeneral2(const General *new_general)
{
    if (actual_general2 == new_general) return;
    actual_general2 = new_general;
    emit gameplay_property_changed();
}

void Player::setActualGeneral1Name(const QString &name)
{
    setActualGeneral1(name.isEmpty() ? nullptr : Sanguosha->getGeneral(name));
}

void Player::setActualGeneral2Name(const QString &name)
{
    setActualGeneral2(name.isEmpty() ? nullptr : Sanguosha->getGeneral(name));
}

QString Player::getState() const
{
    return state;
}

quint64 Player::controlStateGeneration()
{
    return g_controlStateGeneration.load(std::memory_order_relaxed);
}

void Player::setState(const QString &state)
{
    if (this->state != state){
        this->state = state;
        g_controlStateGeneration.fetch_add(1, std::memory_order_relaxed);
        emit state_changed();
    }
}

void Player::setRole(const QString &role)
{
    if (this->role != role){
        this->role = role;
        // Native AI relation queries use the control generation to validate
        // the room balance. Invalidate before any property or signal callbacks.
        g_controlStateGeneration.fetch_add(1, std::memory_order_relaxed);
        // Private knowledge belongs to this assignment, including A -> B -> A changes.
        setProperty("_role_visibility", QVariant());
        emit role_changed(role);
    }
}

QString Player::getRole() const
{
    return role;
}

Player::Role Player::getRoleEnum() const
{
    if (role == QLatin1String("lord")) return Lord;
    if (role == QLatin1String("loyalist")) return Loyalist;
    if (role == QLatin1String("rebel")) return Rebel;
    if (role == QLatin1String("renegade")) return Renegade;
    return UnknownRole;
}

const General *Player::getAvatarGeneral() const
{
    if (general) return general;
    return Sanguosha->getGeneral(property("avatar").toString());
}

const General *Player::getGeneral() const
{
    return general;
}

bool Player::isLord() const
{
    if (Config.EnableHegemony)
        return hasShownGeneral() && isHegemonyLord();
    return getRole() == "lord";
}

const Player *Player::getLord(bool include_death) const
{
    if ((include_death || isAlive()) && isHegemonyLord())
        return this;
    const QString ownKingdom = actual_general1 ? actual_general1->getKingdom() : getKingdom();
    const QList<const Player *> siblings = include_death ? getSiblings() : getAliveSiblings();
    for (const Player *other : siblings) {
        // Never inspect another player's concealed actual general.
        if (other->hasShownGeneral() && other->getKingdom() == ownKingdom
            && other->isHegemonyLord())
            return other;
    }
    return nullptr;
}

bool Player::resolveOwnedSkill(const QString &query, QString &baseName, int &instanceId) const
{
    if (query.isEmpty() || m_skillInstances.isEmpty()) return false;

    // A leading '#' belongs to a hidden skill. Let the shared parser handle
    // every suffix, including malformed and nonpositive instance numbers.
    // Most seat notifications miss a bare name, so look it up by reference.
    const bool hasSuffix = query.indexOf(QLatin1Char('#'), 1) >= 0;
    instanceId = hasSuffix ? SkillInstanceUtils::parseName(query, baseName) : 0;
    if (instanceId > 0) return hasSkillInstance(baseName, instanceId);
    const auto it = m_skillInstances.constFind(hasSuffix ? baseName : query);
    if (it == m_skillInstances.cend() || it->isEmpty()) return false;
    if (!hasSuffix) baseName = query;
    // A single ordinary instance needs no second map lookup. In Hegemony
    // leave bare names unresolved until after the reveal restrictions.
    if (!Config.EnableHegemony && it->size() == 1) instanceId = it->firstKey();
    return true;
}

bool Player::hasSkill(const QString &skill_name, bool include_lose) const
{
    AiProbe::ScopedProbe probe(AiProbe::Slot_hasSkill);
    QString baseName;
    int queryInstanceId;
    if (!resolveOwnedSkill(skill_name, baseName, queryInstanceId)) return false;
    if (include_lose) return true;

    const Skill *skill = Sanguosha->getSkill(baseName);
    if (!skill) return false;

    // A concealed innate skill cannot bypass a restriction on revealing its
    // general. Acquired copies and a second, unrestricted slot remain usable.
    if (Config.EnableHegemony && ownSkill(skill_name) && !hasAcquiredSkill(baseName)
        && !hasShownSkill(skill_name)) {
        const bool head = inHeadSkills(skill_name);
        const bool deputy = inDeputySkills(skill_name);
        if ((head || deputy) && (!head || !disableShow(true).isEmpty())
            && (!deputy || !disableShow(false).isEmpty())) return false;
    }

    bool valid = false;
    if (skill->isAttachedLordSkill() || skill->property("IgnoreInvalidity").toBool() || !skill->isVisible()) {
        valid = true;
    } else if (inherits("ClientPlayer")) {
        QMutexLocker locker(&m_skillCacheMutex);
        return m_skillValidityCache.value(baseName, true);
    } else if (queryInstanceId > 0) {
        valid = !isSkillInvalid(skill, queryInstanceId);
    } else {
        // The callback may change the map. Capture the single ID by value
        // or take an ordered snapshot when there are several instances.
        const auto held = m_skillInstances.constFind(baseName);
        if (held != m_skillInstances.cend() && held->size() == 1) {
            valid = !isSkillInvalid(skill, held->firstKey());
        } else if (held != m_skillInstances.cend()) {
            QVarLengthArray<int, 4> ids;
            ids.reserve(held->size());
            for (auto it = held->cbegin(); it != held->cend(); ++it) ids.append(it.key());
            for (int instanceId : std::as_const(ids)) {
                if (!isSkillInvalid(skill, instanceId)) {
                    valid = true;
                    break;
                }
            }
        }
    }
    QMutexLocker locker(&m_skillCacheMutex);
    m_skillValidityCache[baseName] = valid;
    return valid;
}

bool Player::ownsSkill(const QString &skill_name) const
{
    QString baseName;
    int instanceId;
    return resolveOwnedSkill(skill_name, baseName, instanceId);
}

bool Player::ownsAnySkillNamed(const QSet<QString> &baseNames) const
{
    // Each key is an unqualified skill name. Match any owned instance, including
    // hidden or invalidated ones, just as ownsSkill does for a base name.
    if (baseNames.size() <= m_skillInstances.size()) {
        for (const QString &name : baseNames) {
            const auto it = m_skillInstances.constFind(name);
            if (it != m_skillInstances.cend() && !it->isEmpty()) return true;
        }
    } else {
        for (auto it = m_skillInstances.cbegin(); it != m_skillInstances.cend(); ++it)
            if (!it->isEmpty() && baseNames.contains(it.key())) return true;
    }
    return false;
}

bool Player::hasSkill(const Skill *skill, bool include_lose) const
{
    if (!skill) return false;
    if (skill->isLordSkill() && !hasLordSkill(skill->objectName())) return false;
    return hasSkill(skill->objectName(), include_lose);
}

bool Player::hasSkills(const QString &skill_name, bool include_lose) const
{
    // Single-name queries are common in AI roster walks. Keep the full
    // validity check, including callbacks, without building two string lists.
    if (!skill_name.contains(QLatin1Char('|')) && !skill_name.contains(QLatin1Char('+')))
        return hasSkill(skill_name, include_lose);
    // A roster scan often asks every player the same compound expression.
    // Cache only its syntax. Nested validity callbacks may replace this slot,
    // so keep a value snapshot and run every leaf in the original order.
    struct Expression {
        QString text;
        QList<QStringList> groups;
    };
    static thread_local Expression expressions[32];
    auto &entry = expressions[qHash(skill_name) % std::size(expressions)];
    if (entry.text != skill_name) {
        entry.text = skill_name;
        entry.groups.clear();
        for (const QString &alternative : skill_name.split(QLatin1Char('|')))
            entry.groups.append(alternative.split(QLatin1Char('+')));
    }
    const auto groups = entry.groups;
    for (const auto &group : groups) {
        bool match = true;
        for (const QString &name : group) {
            if (!hasSkill(name, include_lose)) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

bool Player::hasSkillFamily(const QString &family, bool include_lose) const
{
    if (family.isEmpty()) return false;
    // Same answer as hasSkills() over every owned member: hasSkill() keeps the
    // include_lose, invalidity and hidden-general rules.
    for (auto it = m_skillInstances.constBegin(); it != m_skillInstances.constEnd(); ++it) {
        if (it->isEmpty()) continue;
        const Skill *skill = Sanguosha->getSkill(it.key());
        if (skill && skill->inFamily(family) && hasSkill(it.key(), include_lose)) return true;
    }
    return false;
}

bool Player::hasInnateSkill(const QString &skill_name) const
{
    QString baseName;
    int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    auto outerIt = m_skillInstances.constFind(baseName);
    if (outerIt == m_skillInstances.constEnd()) return false;
    if (instanceId > 0) {
        auto innerIt = outerIt->constFind(instanceId);
        return innerIt != outerIt->constEnd() && innerIt.value().source == SourceInnate;
    }
    for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt) {
        if (innerIt.value().source == SourceInnate)
            return true;
    }
    return false;
}

bool Player::hasInnateSkill(const Skill *skill) const
{
    return skill&&hasInnateSkill(skill->objectName());
}

bool Player::ownSkill(const QString &skill_name) const
{
    // Donor ownership means an innate general skill, independent of preshow.
    return hasInnateSkill(skill_name);
}

bool Player::ownSkill(const Skill *skill) const
{
    return skill && ownSkill(skill->objectName());
}

bool Player::hasLordSkill(const QString &skill_name, bool include_lose) const
{
    if (Config.EnableHegemony) {
        const Skill *skill = Sanguosha->getSkill(skill_name);
        return skill && skill->isLordSkill() && isLord() && hasSkill(skill_name, include_lose);
    }
	if(isLord()){
		static QString ban_gm = QString("06_3v3|06_XMode|02_1v1|03_1v2");
		if(ServerInfo.EnableHegemony||ban_gm.contains(ServerInfo.GameMode)
		||Config.value("WithoutLordskill").toBool()) return false;
		return hasSkill(skill_name,include_lose);
	}else{
		// A held skill with HolderSharesLordSkills (帷帝、圣尊) lends the lord's lord skills.
		for (const QString &holder : lordShareHolders()) {
			if (hasSkill(holder)) {
				foreach(const Player *player, getAliveSiblings()){
					if (player->isLord()&&player->hasLordSkill(skill_name,true))
						return true;
				}
				break;
			}
		}
		return hasAcquiredSkill(skill_name)&&hasSkill(skill_name,include_lose);
	}
}

bool Player::hasLordSkill(const Skill *skill, bool include_lose) const
{
    return skill&&hasLordSkill(skill->objectName(), include_lose);
}

QStringList Player::lordShareHolders() const
{
    // The property is fixed per definition, so only the held names need a rescan, and
    // only when the skill set changes: inMyAttackRange asks hasLordSkill of every sibling.
    QMutexLocker locker(&m_skillCacheMutex);
    const quint64 generation = SkillSet::generation();
    if (m_lordShareGeneration != generation) {
        m_lordShareHolders.clear();
        for (auto it = m_skillInstances.constBegin(); it != m_skillInstances.constEnd(); ++it) {
            const Skill *holder = it->isEmpty() ? nullptr : Sanguosha->getSkill(it.key());
            if (holder && holder->property("HolderSharesLordSkills").toBool())
                m_lordShareHolders << it.key();
        }
        m_lordShareGeneration = generation;
    }
    return m_lordShareHolders;
}

QString Player::lordSkillLender() const
{
    if (role == "lord") return QString();
    for (const QString &holder : lordShareHolders())
        if (hasSkill(holder)) return holder;
    return QString();
}

QString Player::lordSkillVoice(const QString &skill_name) const
{
    const QString lender = lordSkillLender();
    return lender.isEmpty() ? skill_name : lender;
}

bool Player::isSkillInvalid(const Skill *skill, int instanceId) const
{
    if (AiProbe::enabled()) AiProbe::bump(AiProbe::Slot_isSkillInvalid);
    if (!skill) return false;

    if (skill->property("IgnoreInvalidity").toBool())
        return false;

    if (!Sanguosha->correctSkillValidity(this, skill)) {
        // A held skill with HolderIgnoresInvaliditySkills (衍梦) lifts every InvaliditySkill
        // from the holder's general skills. Checked only after a rejection, which is rare.
        bool shielded = false;
        if (!skill->isEquipSkill()) {
            for (auto it = m_skillInstances.constBegin(); !shielded && it != m_skillInstances.constEnd(); ++it) {
                const Skill *holder = it->isEmpty() ? nullptr : Sanguosha->getSkill(it.key());
                shielded = holder && holder->property("HolderIgnoresInvaliditySkills").toBool();
            }
        }
        if (!shielded)
            return true;
    }

    const auto invalidity = tag.constFind(QStringLiteral("SkillInvalidityRecords"));
    if (invalidity == tag.cend()) return false;
    const QStringList records = invalidity.value().toStringList();
    if (records.isEmpty()) return false;

    const QString name = skill->objectName();
    const bool equip = skill->isEquipSkill();

    // Index the record text, never the outcome of a validity callback. Hold
    // the backing list so replacing, appending or removing records detaches it.
    // The name and equipment status are re-read even when the list is shared.
    struct InvalidityRecords {
        QStringList source;
        QSet<std::pair<QString, int>> keys;
        bool all = false;
    };
    static thread_local InvalidityRecords index;
    if (index.source.size() != records.size() || !index.source.isSharedWith(records)
        || index.source.constData() != records.constData()) {
        index.source = records;
        index.keys.clear();
        index.all = false;
        for (const QString &record : records) {
            const qsizetype split = record.indexOf(QLatin1Char('|'));
            if (split < 0 || record.indexOf(QLatin1Char('|'), split + 1) < 0) continue;
            QString base;
            const int id = SkillInstanceUtils::parseName(record.left(split), base);
            if (base == QStringLiteral("all")) index.all = true;
            index.keys.insert({base, id});
        }
    }
    return (index.all && !equip) || index.keys.contains({name, 0})
        || (instanceId != 0 && index.keys.contains({name, instanceId}));
}

bool Player::isSkillInvalid(const QString &skill_name, int instanceId) const
{
    const Skill *skill = Sanguosha->getSkill(skill_name);
    if (!skill) return false;
    return isSkillInvalid(skill, instanceId);
}

int Player::acquireSkill(const QString &skill_name, bool head, int instanceId)
{
    return acquireSkill(skill_name, head, instanceId, SkillInstanceRef(), SkillInstanceRef());
}

int Player::acquireSkill(const QString &skill_name, bool head, int instanceId,
                         const SkillInstanceRef &frozenSource,
                         const SkillInstanceRef &grantActivation)
{
    return acquireSkill(skill_name, head, instanceId, frozenSource, grantActivation, false);
}

int Player::acquireSkill(const QString &skill_name, bool head, int instanceId,
                         const SkillInstanceRef &frozenSource,
                         const SkillInstanceRef &grantActivation, bool unbound)
{
    return acquireSkill(skill_name, head, instanceId, frozenSource, grantActivation, unbound, {});
}

int Player::acquireSkill(const QString &skill_name, bool head, int instanceId,
                         const SkillInstanceRef &frozenSource,
                         const SkillInstanceRef &grantActivation, bool unbound,
                         const std::function<void(int)> &committed)
{
    bool createdDirectly = false;
    int lastId = m_nextSkillInstanceIds.value(skill_name, 0);
    // Install frozen provenance before the first skill_set_changed signal.
    if (frozenSource.isValid() || unbound || committed) instanceId = lastId + 1;
    if (instanceId <= lastId || hasSkillInstance(skill_name, instanceId)) {
        instanceId = createSkillInstance(skill_name, SourceAcquired, true);
    } else {
        m_nextSkillInstanceIds[skill_name] = instanceId;
        m_skillInstances[skill_name][instanceId] = SkillInstance();
        createdDirectly = true;
    }

    SkillInstance &inst = m_skillInstances[skill_name][instanceId];
    inst.skillName = skill_name;
    inst.instanceID = instanceId;
    inst.source = SourceAcquired;
    inst.parent = SkillInstanceKey();
    inst.parentRef = SkillInstanceRef();
    inst.frozenSourceRef = frozenSource;
    inst.grantActivationRef = grantActivation;
    inst.visible = true;
    inst.state = QVariantMap();
    inst.hasAmountOverride = false;
    inst.amountOverride = 0;
    inst.correctState.clear();
    inst.bindHead = (unbound || frozenSource.isValid()) ? 0 : (head ? 1 : 2);

    if (instanceId > m_nextSkillInstanceIds.value(skill_name, 0))
        m_nextSkillInstanceIds[skill_name] = instanceId;

    QString formatted = SkillInstanceUtils::formatName(skill_name, instanceId);
    if (!acquired_skills.contains(formatted))
        acquired_skills << formatted;

    QSet<QString> &targetSet = head ? head_acquired_skills : deputy_acquired_skills;
    if (inst.bindHead != 0) targetSet.insert(formatted);

    // Publish the exact committed ID before the first signal can expire the grant
    // or unwind acquisition. Receipt callbacks only store state; they never run rules.
    if (committed) committed(instanceId);
    if (createdDirectly)
        SkillSet::bump(this);
    emit skill_set_changed();

    return instanceId;
}

void Player::detachSkill(const QString &skill_name)
{
    QString base;
    int instId = SkillInstanceUtils::parseName(skill_name, base);
    if (instId == 0) {
        // Remove all instances with this name from SSOT and the legacy container.
        bool changed = m_skillInstances.remove(skill_name) > 0;
        QString prefix = skill_name + "#";
        QStringList toRemove;
        foreach (const QString &s, acquired_skills) {
            if (s == skill_name || s.startsWith(prefix))
                toRemove << s;
        }
        foreach (const QString &s, toRemove)
            changed = acquired_skills.removeOne(s) || changed;
        if (changed)
            SkillSet::bump(this);
    emit skill_set_changed();
    } else {
        const bool removedInstance = removeSkillInstance(base, instId);
        if (acquired_skills.removeOne(skill_name) && !removedInstance)
            SkillSet::bump(this);
    emit skill_set_changed();
    }
}

void Player::detachSkill(const QString &skill_name, bool head)
{
    QSet<QString> &targetSet = head ? head_acquired_skills : deputy_acquired_skills;

    QString base;
    int instId = SkillInstanceUtils::parseName(skill_name, base);
    if (instId == 0) {
        // Remove all instances with this name from SSOT and the legacy container.
        bool changed = m_skillInstances.remove(skill_name) > 0;
        QString prefix = skill_name + "#";
        QStringList toRemove;
        foreach (const QString &s, targetSet) {
            if (s == skill_name || s.startsWith(prefix))
                toRemove << s;
        }
        foreach (const QString &s, toRemove)
            changed = targetSet.remove(s) || changed;
        // Also remove all matching entries from acquired_skills.
        QStringList toRemove2;
        foreach (const QString &s, acquired_skills) {
            if (s == skill_name || s.startsWith(prefix))
                toRemove2 << s;
        }
        foreach (const QString &s, toRemove2)
            changed = acquired_skills.removeOne(s) || changed;
        if (changed)
            SkillSet::bump(this);
    emit skill_set_changed();
    } else {
        const bool removedInstance = removeSkillInstance(base, instId);
        if (targetSet.remove(skill_name) && !removedInstance)
            SkillSet::bump(this);
    emit skill_set_changed();
    }
}

void Player::detachAllSkills()
{
    const bool changed = !m_skillInstances.isEmpty() || !acquired_skills.isEmpty()
        || !head_acquired_skills.isEmpty() || !deputy_acquired_skills.isEmpty();
    m_skillInstances.clear();
    // Keep m_nextSkillInstanceIds: IDs are never reused.
    acquired_skills.clear();
    head_acquired_skills.clear();
    deputy_acquired_skills.clear();
    if (changed)
        SkillSet::bump(this);
    emit skill_set_changed();
}

void Player::addSkill(const QString &skill_name)
{
    if (!skills.contains(skill_name))
        skills << skill_name;
    // Each acquisition creates a distinct native instance; head and deputy copies differ.
    int parentId = createSkillInstance(skill_name, SourceInnate, true);
    foreach (const Skill *related, Sanguosha->getRelatedSkills(skill_name))
        createSkillInstance(related->objectName(), SourceHelper, skill_name, parentId, related->isVisible());
}

void Player::addSkill(const QString &skill_name, bool head_skill)
{
    const Skill *skill = Sanguosha->getSkill(skill_name);
    if (!skill) return;

    if (!skills.contains(skill_name))
        skills << skill_name;

    if (head_skill) {
        head_skills[skill_name] = !skill->canPreshow() || general_showed;
    } else {
        deputy_skills[skill_name] = !skill->canPreshow() || general2_showed;
    }

    // Each acquisition creates a distinct native instance; head and deputy copies differ.
    int newId = createSkillInstance(skill_name, SourceInnate, true);
    m_skillInstances[skill_name][newId].bindHead = head_skill ? 1 : 2;
    foreach (const Skill *related, Sanguosha->getRelatedSkills(skill_name)) {
        int helperId = createSkillInstance(related->objectName(), SourceHelper,
                                           skill_name, newId, related->isVisible());
        m_skillInstances[related->objectName()][helperId].bindHead = head_skill ? 1 : 2;
    }
}

void Player::loseSkill(const QString &skill_name)
{
    const bool removedLegacySkill = skills.removeOne(skill_name);
    // Remove the lowest-ID native instance (source=SourceInnate).
    auto outerIt = m_skillInstances.find(skill_name);
    if (outerIt == m_skillInstances.end()) {
        if (removedLegacySkill)
            SkillSet::bump(this);
    emit skill_set_changed();
        return;
    }
    int targetId = -1;
    for (auto it = outerIt->constBegin(); it != outerIt->constEnd(); ++it) {
        if (it.value().source == SourceInnate) {
            if (targetId == -1 || it.key() < targetId)
                targetId = it.key();
        }
    }
    if (targetId > 0) {
        QList<SkillInstanceKey> children = getChildSkillInstanceKeys(SkillInstanceKey(skill_name, targetId));
        removeSkillInstance(skill_name, targetId);
        foreach (const SkillInstanceKey &child, children)
            removeSkillInstance(child.skillName, child.instanceID);
    } else if (removedLegacySkill) {
        SkillSet::bump(this);
    emit skill_set_changed();
    }
}

void Player::loseSkill(const QString &skill_name, bool head)
{
    const bool removedLegacySkill = head
        ? head_skills.remove(skill_name) > 0
        : deputy_skills.remove(skill_name) > 0;
    // Remove the native instance bound to the selected head/deputy slot.
    auto outerIt = m_skillInstances.find(skill_name);
    if (outerIt == m_skillInstances.end()) {
        if (removedLegacySkill)
            SkillSet::bump(this);
    emit skill_set_changed();
        return;
    }
    int targetBind = head ? 1 : 2;
    int targetId = -1;
    for (auto it = outerIt->constBegin(); it != outerIt->constEnd(); ++it) {
        if (it.value().source == SourceInnate && it.value().bindHead == targetBind) {
            if (targetId == -1 || it.key() < targetId)
                targetId = it.key();
        }
    }
    if (targetId > 0) {
        QList<SkillInstanceKey> children = getChildSkillInstanceKeys(SkillInstanceKey(skill_name, targetId));
        removeSkillInstance(skill_name, targetId);
        foreach (const SkillInstanceKey &child, children)
            removeSkillInstance(child.skillName, child.instanceID);
    } else if (removedLegacySkill) {
        SkillSet::bump(this);
    emit skill_set_changed();
    }
}

QString Player::getPhaseString() const
{
    switch (phase){
    case RoundStart: return "round_start";
    case Start: return "start";
    case Judge: return "judge";
    case Draw: return "draw";
    case Play: return "play";
    case Discard: return "discard";
    case Finish: return "finish";
    case NotActive:
    default:
        return "not_active";
    }
}

void Player::setPhaseString(const QString &phase_str)
{
    static QMap<QString, Phase> phase_map;
    if (phase_map.isEmpty()){
        phase_map.insert("round_start", RoundStart);
        phase_map.insert("start", Start);
        phase_map.insert("judge", Judge);
        phase_map.insert("draw", Draw);
        phase_map.insert("play", Play);
        phase_map.insert("discard", Discard);
        phase_map.insert("finish", Finish);
        phase_map.insert("not_active", NotActive);
    }
    setPhase(phase_map.value(phase_str, NotActive));
}

static const EquipCard *realEquip(const WrappedCard *outer)
{
    return outer ? qobject_cast<const EquipCard *>(outer->getRealCard()) : nullptr;
}

static bool CompareByLocation(const WrappedCard *a, const WrappedCard *b)
{
    const EquipCard *left = realEquip(a);
    const EquipCard *right = realEquip(b);
    return left && right && left->location() < right->location();
}

void Player::setEquip(const Card *equip)
{
    //const EquipCard *card = qobject_cast<const EquipCard *>(equip->getRealCard());
    //Q_ASSERT(card != nullptr);
	const WrappedCard *outer = qobject_cast<const WrappedCard *>(Sanguosha->getCard(equip->getId()));
	if (outer)
		equips << outer;
	/*switch (card->location()){
    case EquipCard::WeaponLocation: weapon = equip; break;
    case EquipCard::ArmorLocation: armor = equip; break;
    case EquipCard::DefensiveHorseLocation: defensive_horse = equip; break;
    case EquipCard::OffensiveHorseLocation: offensive_horse = equip; break;
    case EquipCard::TreasureLocation: treasure = equip; break;
    }*/
	if (equips.length()>1)
		std::stable_sort(equips.begin(), equips.end(), CompareByLocation);
}

void Player::removeEquip(const Card *equip)
{
    //const EquipCard *card = qobject_cast<const EquipCard *>(Sanguosha->getEngineCard(equip->getId()));
    //const EquipCard *card = qobject_cast<const EquipCard *>(equip->getRealCard());
    //Q_ASSERT(card != nullptr);
    foreach(const WrappedCard *outer, equips){
        if (outer->getId()==equip->getId())
			equips.removeOne(outer);
    }
	/*switch (card->location()){
    case EquipCard::WeaponLocation: weapon = nullptr; break;
    case EquipCard::ArmorLocation: armor = nullptr; break;
    case EquipCard::DefensiveHorseLocation: defensive_horse = nullptr; break;
    case EquipCard::OffensiveHorseLocation: offensive_horse = nullptr; break;
    case EquipCard::TreasureLocation: treasure = nullptr; break;
    }*/
}

bool Player::hasEquip(const Card *card) const
{
    //Q_ASSERT(card != nullptr);
    QList<int> ids;
    if (card->isVirtualCard())
        ids << card->getSubcards();
    else ids << card->getId();
    if (ids.isEmpty()) return false;
    foreach(const WrappedCard *outer, equips){
        if (ids.contains(outer->getId()))
            return true;
    }
    return false;
}

bool Player::hasEquip() const
{
    return !equips.isEmpty();//weapon != nullptr || armor != nullptr || defensive_horse != nullptr || offensive_horse != nullptr || treasure != nullptr;
}

QList<int> Player::getEquipRealSlots(int card_id) const
{
    const Card *card = Sanguosha->getCard(card_id);
    if (card) {
        const EquipCard *equip = qobject_cast<const EquipCard *>(card->getRealCard());
        if (equip) {
            return equip->getOccupyLocations();
        }
    }
    return QList<int>();
}

QList<const EquipCard *> Player::getWeapons() const
{
    QList<const EquipCard *> _equips;
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(0))
            if (const EquipCard *e = realEquip(outer)) _equips << e;
    }
    return _equips;
}

QList<const EquipCard *> Player::getArmors() const {
    QList<const EquipCard *> _equips;
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(1))
            if (const EquipCard *e = realEquip(outer)) _equips << e;
    }
    return _equips;
}

QList<const EquipCard *> Player::getDefensiveHorses() const {
    QList<const EquipCard *> _equips;
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(2))
            if (const EquipCard *e = realEquip(outer)) _equips << e;
    }
    return _equips;
}

QList<const EquipCard *> Player::getOffensiveHorses() const {
    QList<const EquipCard *> _equips;
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(3))
            if (const EquipCard *e = realEquip(outer)) _equips << e;
    }
    return _equips;
}

QList<const EquipCard *> Player::getTreasures() const {
    QList<const EquipCard *> _equips;
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(4))
            if (const EquipCard *e = realEquip(outer)) _equips << e;
    }
    return _equips;
}

bool Player::hasWeapons() const { return !getWeapons().isEmpty(); }
bool Player::hasArmors() const { return !getArmors().isEmpty(); }
bool Player::hasDefensiveHorses() const { return !getDefensiveHorses().isEmpty(); }
bool Player::hasOffensiveHorses() const { return !getOffensiveHorses().isEmpty(); }
bool Player::hasTreasures() const { return !getTreasures().isEmpty(); }

int Player::getWeaponsCount() const { return getWeapons().length(); }
int Player::getArmorsCount() const { return getArmors().length(); }
int Player::getDefensiveHorsesCount() const { return getDefensiveHorses().length(); }
int Player::getOffensiveHorsesCount() const { return getOffensiveHorses().length(); }
int Player::getTreasuresCount() const { return getTreasures().length(); }

const EquipCard *Player::getWeapon() const
{
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(0)) return realEquip(outer);
    }
	return nullptr;
}

const EquipCard *Player::getArmor() const
{
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(1)) return realEquip(outer);
    }
	return nullptr;
}

const EquipCard *Player::getDefensiveHorse() const
{
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(2)) return realEquip(outer);
    }
    return nullptr;
}

const EquipCard *Player::getOffensiveHorse() const
{
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(3)) return realEquip(outer);
    }
    return nullptr;
}

const EquipCard *Player::getTreasure() const
{
    foreach(const WrappedCard *outer, equips){
        if (getEquipRealSlots(outer->getEffectiveId()).contains(4)) return realEquip(outer);
    }
    return nullptr;
}

QList<const Card *> Player::getEquips(int index) const
{
    QList<const Card *> _equips;
    foreach(const WrappedCard *outer, equips){
        const EquipCard *e = realEquip(outer);
        if (e && (index<0||e->location()==index))
			_equips << e;
    }/*
    if (weapon)
        equips << weapon;
    if (armor)
        equips << armor;
    if (defensive_horse)
        equips << defensive_horse;
    if (offensive_horse)
        equips << offensive_horse;
    if (treasure)
        equips << treasure;*/
    return _equips;
}

QList<int> Player::getEquipsId() const
{
    QList<int> _equips;
    foreach(const WrappedCard *outer, equips)
        _equips << outer->getId();
    return _equips;
}

QList<const Player *> Player::effectiveEquipAreaOwners() const
{
    const auto *room = qobject_cast<const Room *>(parent());
    return room ? room->effectiveEquipAreaOwners(this) : QList<const Player *>{this};
}

QList<EffectiveEquip> Player::getEffectiveEquips() const
{
    QList<EffectiveEquip> result;
    for (const Player *areaOwner : effectiveEquipAreaOwners()) {
        for (int cardId : areaOwner->getEquipsId())
            result.append({cardId, areaOwner, this});
    }
    return result;
}

const EquipCard *Player::getEquip(int index) const
{
    foreach(const WrappedCard *outer, equips){
        const EquipCard *e = realEquip(outer);
        if (e && e->location()==index) return e;
    }/*
    WrappedCard *equip;
    switch (index){
    case 0: equip = weapon; break;
    case 1: equip = armor; break;
    case 2: equip = defensive_horse; break;
    case 3: equip = offensive_horse; break;
    case 4: equip = treasure; break;
    default:
        return nullptr;
    }
    if (equip != nullptr)
        return qobject_cast<const EquipCard *>(equip->getRealCard());*/
    return nullptr;
}

bool Player::viewAsEquip(const QString &equip_name) const
{
    return !viewAsEquipSources(equip_name).isEmpty();
}

QList<SkillInstanceRef> Player::viewAsEquipSources(const QString &equip_name) const
{
    // A property-granted equip has no general-skill source to reveal.
    const QString granted = property("View_As_Equips_List").toString();
    if (granted.isEmpty() ? equip_name.isEmpty() : granted.split(QLatin1Char('+')).contains(equip_name))
        return {SkillInstanceRef()};

    bool locked = Sanguosha->getLuaMutex().tryLock();
    if (!locked) {
        if (inherits("ClientPlayer")) return {};
        Sanguosha->getLuaMutex().lock();
    }
    QList<SkillInstanceRef> sources;
    const auto skills = viewAsEquipCandidates();
    for (const auto *skill : skills) {
        if (!skill) continue;
        const QString skillName = skill->objectName();
        // hasSkill would answer false anyway; skip its name parsing for unheld skills.
        if (!m_skillInstances.contains(skillName) || !hasSkill(skillName)
            || !skill->viewAsEquip(this).split(",").contains(equip_name)) continue;
        for (int id : getValidSkillInstanceIds(skillName))
            sources << SkillInstanceRef(objectName(), SkillInstanceKey(skillName, id));
    }
    Sanguosha->getLuaMutex().unlock();
    return sources;
}

bool Player::isLocked(const Card *card, bool isHandcard) const
{
	if(Sanguosha->getCurrentCardUseReason() == CardUseStruct::CARD_USE_REASON_RESPONSE)
		return isCardLimited(card, Card::MethodResponse, isHandcard);
	return isCardLimited(card, Card::MethodUse, isHandcard);
}

// EquipsNullified uses ExpPattern's four fields: card, suit, number, and place.
// Expand short forms such as "Armor" or "Armor|red" before matching.
// Appending "|.|.|" would leave the fourth field empty, not the wildcard ".";
// ExpPattern::matchOne() would then reject the place and silently disable the limit.
static QString normalizedEquipsNullifiedPattern(const QString &pattern)
{
	QString normalized = pattern;
	int fields = pattern.count('|') + 1;
	while (fields < 4) {
		normalized += "|.";
		++fields;
	}
	return normalized;
}

void Player::addEquipsNullified(const QString &pattern, const QString &reason, bool single_turn)
{
	setCardLimitation("effect", normalizedEquipsNullifiedPattern(pattern), reason, single_turn);
}

void Player::removeEquipsNullified(const QString &pattern, const QString &reason, bool single_turn)
{
	QString _pattern = normalizedEquipsNullifiedPattern(pattern);
	if (!_pattern.endsWith("$1") && !_pattern.endsWith("$0"))
		_pattern = single_turn ? _pattern + "$1" : _pattern + "$0";
	removeCardLimitation("effect", _pattern, reason);
}

bool Player::isEquipsNullified(const Card *card, const Player *sourcePlayer, const Player *areaOwner) const
{
	if (!card) return false;

	QString basePattern = card->objectName();
	if (basePattern.isEmpty()) return false;

	// EquipsNullified alone supports |target:<objectName>. ExpPattern only parses
	// card, suit, number and place, so the generic CardLimitation path would drop
	// the target field and turn a source-specific restriction into a global one.
	//
	const QString targetMarker = QStringLiteral("|target:");
	foreach (QString pattern, card_limitation.value(Card::MethodEffect)) {
		pattern.chop(2); // $0 means permanent; $1 means one turn.

		QString targetName;
		const int markerPos = pattern.lastIndexOf(targetMarker);
		if (markerPos >= 0) {
			targetName = pattern.mid(markerPos + targetMarker.length());
			pattern = pattern.left(markerPos);

			// Apply only to the specified source; skip when no source is known.
			if (sourcePlayer == nullptr || sourcePlayer->objectName() != targetName)
				continue;
		}

		if (Sanguosha->matchExpPattern(pattern, areaOwner ? areaOwner : this, card))
			return true;
	}

	return false;
}

static bool matchesPhysicalEquipName(const EquipCard *equip, const QString &name)
{
    if (equip->objectName() == name || equip->isKindOf(name.toLatin1().constData())) return true;
    if (!Config.EnableHegemony) return false;
    // Donor cards retain CamelCase runtime names; native helpers use snake_case.
    QString actual = equip->objectName();
    QString requested = name;
    actual.remove(QLatin1Char('_'));
    requested.remove(QLatin1Char('_'));
    return actual.compare(requested, Qt::CaseInsensitive) == 0;
}

static bool canUseEquipArea(const Player *areaOwner, int slot, bool needArea)
{
    if (!needArea) return true;
    // Equipment triggers probe the same five keys for every notified seat.
    // The mark and the area itself can both change during the broadcast.
    static const QString markKeys[] = {QStringLiteral("IgnoreArea0"), QStringLiteral("IgnoreArea1"),
        QStringLiteral("IgnoreArea2"), QStringLiteral("IgnoreArea3"), QStringLiteral("IgnoreArea4")};
    const QString key = slot >= 0 && slot < int(std::size(markKeys))
        ? markKeys[slot] : QStringLiteral("IgnoreArea%1").arg(slot);
    return areaOwner->getMark(key) > 0 || areaOwner->hasEquipArea(slot);
}

EffectiveEquip Player::getEffectiveEquip(const QString &name, int slot,
                                         const Player *sourcePlayer, bool needArea) const
{
    if (!isAlive()) return {};
    for (const Player *areaOwner : effectiveEquipAreaOwners()) {
        if (slot >= 0 && !canUseEquipArea(areaOwner, slot, needArea)) continue;
        for (const WrappedCard *outer : areaOwner->equips) {
            const EquipCard *equip = realEquip(outer);
            if (!equip || (slot >= 0 && equip->location() != slot)) continue;
            if (slot < 0 && !canUseEquipArea(areaOwner, equip->location(), needArea)) continue;
            if ((name.isEmpty() || matchesPhysicalEquipName(equip, name))
                && !isEquipsNullified(equip, sourcePlayer, areaOwner))
                return {outer->getId(), areaOwner, this};
        }
    }
    return {};
}

int Player::getEffectiveHorseCorrection(bool defensive, const Player *other) const
{
    int correction = 0;
    bool found = false;
    for (const Player *areaOwner : effectiveEquipAreaOwners()) {
        const EquipCard *card = defensive ? areaOwner->getDefensiveHorse() : areaOwner->getOffensiveHorse();
        const auto *horse = qobject_cast<const Horse *>(card);
        if (!horse || isEquipsNullified(horse, other, areaOwner)) continue;
        const int value = Config.EnableHegemony ? horse->getCorrect() : horse->getCorrect(this);
        if (Config.EnableHegemony && !found) correction = value;
        else correction = defensive ? qMax(correction, value) : qMin(correction, value);
        found = true;
    }
    return correction;
}

template<typename Equip>
static bool isNamedEquip(const QString &name)
{
    static const auto names = [] {
        QSet<QString> result;
        for (const Equip *equip : Sanguosha->findChildren<const Equip *>()) result.insert(equip->objectName());
        return result;
    }();
    return names.contains(name);
}

bool Player::hasVirtualEquipEffect(const QString &name, int slot, const Player *sourcePlayer, bool needArea) const
{
    if (!isAlive() || !canUseEquipArea(this, slot, needArea) || !viewAsEquip(name)) return false;
    Card *card = Sanguosha->cloneCard(name);
    if (!card) return false;
    card->deleteLater();
    return !isEquipsNullified(card, sourcePlayer);
}

bool Player::hasWeapon(const QString &name, const Player *sourcePlayer, bool needArea) const
{
    if (name.isEmpty()) return false;
    return getEffectiveEquip(name, EquipCard::WeaponLocation, sourcePlayer, needArea).cardId >= 0
        || (isNamedEquip<Weapon>(name) && hasVirtualEquipEffect(name, EquipCard::WeaponLocation, sourcePlayer, needArea));
}

bool Player::hasArmorEffect(const QString &name, const Player *sourcePlayer, bool needArea) const
{
    if (getEffectiveEquip(name, EquipCard::ArmorLocation, sourcePlayer, needArea).cardId >= 0)
        return true;
    if (!isAlive() || !canUseEquipArea(this, EquipCard::ArmorLocation, needArea)) return false;
    if (!name.isEmpty())
        return isNamedEquip<Armor>(name) && hasVirtualEquipEffect(name, EquipCard::ArmorLocation, sourcePlayer, needArea);

    QStringList virtualNames = property("View_As_Equips_List").toString().split("+");
    for (auto it = m_skillInstances.cbegin(); it != m_skillInstances.cend(); ++it) {
        if (const ViewAsEquipSkill *skill = Sanguosha->getViewAsEquipSkill(it.key())) {
            const QString equipment = skill->viewAsEquip(this);
            if (!equipment.isEmpty() && hasSkill(it.key())) virtualNames << equipment.split(",");
        }
    }
    for (const QString &armor : virtualNames) {
        if (!isNamedEquip<Armor>(armor)) continue;
        if (Card *card = Sanguosha->cloneCard(armor)) {
            card->deleteLater();
            if (!isEquipsNullified(card, sourcePlayer)) return true;
        }
    }
    return false;
}

bool Player::hasDefensiveHorse(const QString &name, bool needArea) const
{
    return isNamedEquip<DefensiveHorse>(name)
        && (getEffectiveEquip(name, EquipCard::DefensiveHorseLocation, nullptr, needArea).cardId >= 0
            || hasVirtualEquipEffect(name, EquipCard::DefensiveHorseLocation, nullptr, needArea));
}

bool Player::hasOffensiveHorse(const QString &name, bool needArea) const
{
    return isNamedEquip<OffensiveHorse>(name)
        && (getEffectiveEquip(name, EquipCard::OffensiveHorseLocation, nullptr, needArea).cardId >= 0
            || hasVirtualEquipEffect(name, EquipCard::OffensiveHorseLocation, nullptr, needArea));
}

bool Player::hasTreasure(const QString &name, bool needArea) const
{
    return isNamedEquip<Treasure>(name)
        && (getEffectiveEquip(name, EquipCard::TreasureLocation, nullptr, needArea).cardId >= 0
            || hasVirtualEquipEffect(name, EquipCard::TreasureLocation, nullptr, needArea));
}

QList<const Card *> Player::getJudgingArea() const
{
    return judging_area;
}

QList<int> Player::getJudgingAreaID() const
{
    QList<int>ids;
    foreach(const Card *j, judging_area)
        ids << j->getId();
    return ids;
}

Player::Phase Player::getPhase() const
{
    return phase;
}

void Player::setPhase(Phase phase)
{
    if (this->phase == phase) return;
    this->phase = phase;
    emit phase_changed();
}

bool Player::faceUp() const
{
    return face_up;
}

void Player::setFaceUp(bool face_up)
{
    if (this->face_up != face_up){
        this->face_up = face_up;
        emit state_changed();
    }
}

bool Player::isRemoved() const
{
    return removed;
}

void Player::setRemoved(bool removed)
{
    if (this->removed == removed) return;
    this->removed = removed;
    g_lifeGeneration.fetch_add(1, std::memory_order_relaxed);
    emit gameplay_property_changed();
}

int Player::getMaxCards() const
{
    return getMaxCards(MaxCardsType::Max);
}

int Player::getMaxCards(MaxCardsType::MaxCardsCount type) const
{
    CorrectionTrace trace("Hand limit", this);
    if (trace) trace.context(CorrectionTrace::tr("maxCardsType=%1").arg(int(type)));
    int origin = Sanguosha->correctMaxCards(this, true, type);
    if (trace) trace.note(QStringLiteral("fixed correction"), origin);
    if (origin < 0) {
        origin = qMax(hp, 0);
        if (trace) trace.note(QStringLiteral("HP base"), origin);
    }
    // Hegemony uses the donor HP plus correction rule, without identity-mode
    // compensation for an odd sum of the two generals' printed HP.
    if (!Config.EnableHegemony && general && general2 && Config.MaxHpScheme == 3) {
        int genMaxHp = general->getMaxHp() + general2->getMaxHp();
        if (getMark("AwakenLostMaxHp") < 1 && genMaxHp % 2 != 0) {
            origin++;
            if (trace) trace.note(QStringLiteral("odd dual-general HP compensation"), 1);
        }
    }
    int extra = Sanguosha->correctMaxCards(this, false, type);
    if (trace) trace.note(QStringLiteral("add correction"), extra);
    int result = qMax(origin + extra, 0);
    return trace.finish(result, (trace ? CorrectionTrace::tr("clamped >= 0") : QString()));
}

QString Player::getKingdom() const
{
	if(kingdom.isEmpty()){
		if(general) return general->getKingdom();
	}else{
		if(kingdom.contains("+")){
			QStringList kins = kingdom.split("+");
			foreach(QString king, kins)
				if (king != "god") return king;
			return kins.first();
		}
	}
    return kingdom;
}

void Player::setKingdom(const QString &kingdom)
{
    QString _kingdom = kingdom.split("+").first();
    if (this->kingdom != _kingdom){
        this->kingdom = _kingdom;
        emit general_changed();
    }
}

bool Player::isKongcheng() const
{
    return getHandcardNum() == 0;
}

bool Player::isNude() const
{
    return isKongcheng() && equips.isEmpty();
}

bool Player::isAllNude() const
{
    return isNude() && judging_area.isEmpty();
}

bool Player::canDiscard(const Player *to, const QString &flags) const
{
    if (!to || isDead() || to->isDead()) return false;
    if (flags.contains("h")){
		foreach(const Card *h, to->getHandcards())
			if (canDiscard(to,h->getId())) return true;
	}
    if (flags.contains("e")){
		foreach(const Card *e, to->getEquips())
			if (canDiscard(to,e->getId())) return true;
	}
    if (flags.contains("j")){
		foreach(const Card *j, to->getJudgingArea())
			if (canDiscard(to,j->getId())) return true;
	}
    return false;
}

bool Player::canDiscard(const Player *to, int card_id) const
{
	if (this==to) return !isCardLimited(Sanguosha->getCard(card_id),Card::MethodDiscard);
	return Sanguosha->isCardLimited(this,Sanguosha->getCard(card_id),Card::MethodDiscard)==nullptr;
}

bool Player::canDiscard(const QString &flags, const Player *to) const
{
	if(to==nullptr) to = this;
	return canDiscard(to,flags);
}

bool Player::canDiscard(int card_id, const Player *to) const
{
	if(to==nullptr) to = this;
	return canDiscard(to,card_id);
}

bool Player::canMove(const Player *to, const QString &flags) const
{
    if (!to || isDead() || to->isDead()) return false;
    if (flags.contains("h")){
        foreach(const Card *h, to->getHandcards())
            if (canMove(to, h->getId())) return true;
    }
    if (flags.contains("e")){
        foreach(const Card *e, to->getEquips())
            if (canMove(to, e->getId())) return true;
    }
    if (flags.contains("j")){
        foreach(const Card *j, to->getJudgingArea())
            if (canMove(to, j->getId())) return true;
    }
    return false;
}

bool Player::canMove(const Player *to, int card_id) const
{
    if (this == to) return !isCardLimited(Sanguosha->getCard(card_id), Card::MethodMove);
    return Sanguosha->isCardLimited(this, Sanguosha->getCard(card_id), Card::MethodMove) == nullptr;
}

bool Player::canMove(const QString &flags, const Player *to) const
{
    if (to == nullptr) to = this;
    return canMove(to, flags);
}

bool Player::canMove(int card_id, const Player *to) const
{
    if (to == nullptr) to = this;
    return canMove(to, card_id);
}

bool Player::canGet(const Player *to, const QString &flags) const
{
    if (!to || isDead() || to->isDead()) return false;
    if (flags.contains("h")){
        foreach(const Card *h, to->getHandcards())
            if (canGet(to, h->getId())) return true;
    }
    if (flags.contains("e")){
        foreach(const Card *e, to->getEquips())
            if (canGet(to, e->getId())) return true;
    }
    if (flags.contains("j")){
        foreach(const Card *j, to->getJudgingArea())
            if (canGet(to, j->getId())) return true;
    }
    return false;
}

bool Player::canGet(const Player *to, int card_id) const
{
    const Card *card = Sanguosha->getCard(card_id);
    if (this == to)
        return !isCardLimited(card, Card::MethodGet) && !isCardLimited(card, Card::MethodMove);
    return Sanguosha->isCardLimited(this, card, Card::MethodGet) == nullptr
        && Sanguosha->isCardLimited(this, card, Card::MethodMove) == nullptr;
}

bool Player::canGet(const QString &flags, const Player *to) const
{
    if (to == nullptr) to = this;
    return canGet(to, flags);
}

bool Player::canGet(int card_id, const Player *to) const
{
    if (to == nullptr) to = this;
    return canGet(to, card_id);
}

void Player::addDelayedTrick(const Card *trick)
{
    judging_area << trick;
}

void Player::removeDelayedTrick(const Card *trick)
{
    foreach(const Card *j, judging_area){
        if (j->getId() == trick->getId())
            judging_area.removeOne(j);
    }
}

bool Player::containsTrick(const QString &trick_name) const
{
    for (const Card *trick : judging_area) {
        if (trick->objectName() == trick_name)
            return true;
    }
    return false;
}

bool Player::isChained() const
{
    return chained;
}

void Player::setChained(bool chained)
{
    if (this->chained != chained){
        this->chained = chained;
        emit state_changed();
    }
}

void Player::addMark(const QString &mark, int add_num)
{
    setMark(mark, getMark(mark)+add_num);
}

void Player::removeMark(const QString &mark, int remove_num)
{
    setMark(mark, qMax(0, getMark(mark)-remove_num));
}

void Player::setMark(const QString &mark, int value)
{
    setMarkWithReceipt(mark, value, {});
}

void Player::setMarkWithReceipt(const QString &mark, int value,
                               const std::function<void(const QString &, int, int)> &committed)
{
    const int before = getMark(mark);
    if (before == value) return;
    if (value == 0) marks.remove(mark);
    else marks[mark] = value;
    ++m_markGeneration;
    // Both positive and nonzero roster lookups depend on these transitions.
    if ((before > 0) != (value > 0) || (before == 0) != (value == 0)) invalidatePositiveMarks(&mark);
    // The callback only stores the receipt; no signal or game event has run yet.
    if (committed) committed(mark, before, value);
    emit mark_changed();
}

int Player::getMark(const QString &mark) const
{
    return marks.value(mark, 0);
}

int Player::getHujia() const
{
    return getMark("@HuJia");
}

QStringList Player::getMarkNames() const
{
    return marks.keys();
}

QStringList Player::getMarkNamesContaining(const QString &part) const
{
    const auto matching = [&] {
        QStringList result;
        for (auto it = marks.cbegin(); it != marks.cend(); ++it)
            if (it.key().contains(part)) result.append(it.key());
        return result;
    };
    // ClientPlayer also writes its presentation marks directly. Only server
    // marks have a revision covering setMark, copyFrom and state publication.
    if (isClientPlayer()) return matching();
    struct Match {
        quint64 revision;
        QString part;
        QStringList names;
    };
    // Keep one filter per live player, including empty results. The lifetime
    // generation prevents a new player at the same address inheriting a match.
    static thread_local QHash<const Player *, Match> cache;
    static thread_local quint64 players = 0;
    const auto lifetime = g_playerGeneration.load(std::memory_order_acquire);
    if (players != lifetime) {
        cache.clear();
        players = lifetime;
    }
    const auto found = cache.constFind(this);
    if (found != cache.cend() && found->revision == m_markGeneration && found->part == part)
        return found->names;
    const auto result = matching();
    cache.insert(this, Match{m_markGeneration, part, result});
    return result;
}

bool Player::hasMarkWithPrefix(const QString &prefix) const
{
    // QMap groups matching names contiguously. Don't allocate a copy of all
    // marks for each rule and potential target.
    for (auto it = marks.lowerBound(prefix); it != marks.cend() && it.key().startsWith(prefix); ++it)
        if (it.value() != 0) return true;
    return false;
}

bool Player::hasMarkWithSuffix(const QString &suffix) const
{
    for (auto it = marks.cbegin(); it != marks.cend(); ++it)
        if (it.value() != 0 && it.key().endsWith(suffix)) return true;
    return false;
}

bool Player::hasClub(const QString &club_name) const
{
    return getMark("@amclub_" + club_name) > 0;
}

bool Player::hasClub() const
{
    return getClubName() != "";
}

QString Player::getClubName() const{
    foreach(QString name, getMarkNames()){
        if (name.startsWith("@amclub_")){
            return name.right(name.length() - 8);
        }
    }
    return "";
}

bool Player::canSlash(const Player *other, const Card *slash, bool distance_limit,
    int rangefix, const QList<const Player *> &others) const
{
	if (!other || !other->isAlive()) {
        CorrectionTrace trace("Can Slash", this, other, slash);
        return trace.finish(false, (trace ? CorrectionTrace::tr("missing/dead target") : QString()));
    }
	if (!slash){
		Slash *newslash = new Slash(Card::NoSuit, 0);
		newslash->deleteLater();
		slash = newslash;
	}
    CorrectionTrace trace("Can Slash", this, other, slash);
    if (trace) trace.context(CorrectionTrace::tr("distance_limit=%1 rangefix=%2 selectedOthers=%3").arg(distance_limit).arg(rangefix).arg(others.size()));
    if (isCardLimited(slash,Card::MethodUse)) return trace.finish(false, (trace ? CorrectionTrace::tr("isCardLimited(MethodUse)=true; internal reason not traced") : QString()));
    if (isProhibited(other, slash, others)) return trace.finish(false, (trace ? CorrectionTrace::tr("ProhibitSkill rejected target") : QString()));
	if (attack_range_pair.contains(other)) return trace.finish(true, (trace ? CorrectionTrace::tr("attack range pair override") : QString()));
	if (distance_limit){
		rangefix -= Sanguosha->correctCardTarget(TargetModSkill::DistanceLimit, this, slash, other);
		if (trace) trace.note(QStringLiteral("rangefix after distance modifier"), rangefix);
		if (rangefix>-500) return trace.finish(inMyAttackRange(other, rangefix), (trace ? CorrectionTrace::tr("inMyAttackRange result") : QString()));
	}
	return trace.finish(this != other, (trace ? CorrectionTrace::tr("self-target gate; distance gate bypassed") : QString()));
}

bool Player::canSlash(const Player *other, bool distance_limit, int rangefix, const QList<const Player *> &others) const
{
    return canSlash(other, nullptr, distance_limit, rangefix, others);
}

int Player::getCardCount(bool include_equip, bool include_judging) const
{
    int count = getHandcardNum();
    if (include_equip) count += equips.length();
    if (include_judging) count += judging_area.length();
    return count;
}

QList<int> Player::getPile(const QString &pile_name) const
{
    return piles[pile_name];
}

void Player::setPileCardPresent(const QString &pileName, int cardId, bool present)
{
    if (pileName.isEmpty() || cardId < 0) return;
    // Reconcile one named destination reservation without touching other piles
    // or emitting a second physical move; CardMovementService owns that commit.
    auto it = piles.find(pileName);
    if (present) {
        if (it != piles.end() && it->contains(cardId)) return;
        piles[pileName].append(cardId);
    } else {
        if (it == piles.end() || it->removeAll(cardId) == 0) return;
    }
    emit gameplay_property_changed();
}

QStringList Player::getPileNames() const
{
    /*QStringList names;
    foreach(QString pile_name, piles.keys())
        names.append(pile_name);*/
    return piles.keys();
}

QString Player::getPileName(int card_id) const
{
    foreach(QString pile_name, piles.keys()){
        if (piles[pile_name].contains(card_id))
            return pile_name;
    }
    foreach(const Card *h, handcards){
        if (h->getId() == card_id)
            return "hand_area";
    }
    foreach(const WrappedCard *outer, equips){
        if (outer->getId() == card_id)
            return "equip_area";
    }
    foreach(const Card *j, judging_area){
        if (j->getId() == card_id)
            return "judge_area";
    }
    return "";
}

bool Player::pileOpen(const QString &pile_name, const QString &player) const
{
    if (pile_name == QLatin1String("wooden_ox")) {
        if (const auto *room = qobject_cast<const Room *>(parent())) {
            const Player *beneficiary = room->getEquipAreaBeneficiary(this);
            if (beneficiary && beneficiary != this) return beneficiary->objectName() == player;
        }
    }
    return pile_open[pile_name].contains(player);
}

void Player::setPileOpen(const QString &pile_name, const QString &player)
{
    if(player==".") pile_open[pile_name].clear();
	else pile_open[pile_name].append(player);
}

void Player::removePileOpen(const QString &pile_name, const QString &player)
{
    pile_open[pile_name].removeOne(player);
}

// In expand-pile syntax: the own "wooden_ox" and "&" piles, plus the pile named by each
// "HandPile:<pile>" flag, where "%pile" means the other players' piles (宝锤).
QStringList Player::getHandPileNames() const
{
    QStringList names;
    for (auto it = piles.cbegin(); it != piles.cend(); ++it) {
        if (it.key() == QLatin1String("wooden_ox") || it.key().startsWith(QLatin1Char('&')))
            names << it.key();
    }
    for (const QString &flag : flags) {
        if (flag.startsWith(QLatin1String("HandPile:")))
            names << flag.mid(9);
    }
    return names;
}

QList<int> Player::getHandPile() const
{
    QList<int> result;
    const QList<const Player *> areaOwners = effectiveEquipAreaOwners();
    foreach (const QString &pile, getHandPileNames()) {
        if (pile.startsWith("%")) {
            foreach (const Player *p, getAliveSiblings())
                result << p->getPile(pile.mid(1));
        } else if (pile != QLatin1String("wooden_ox") || areaOwners.contains(this)) {
            result << getPile(pile);
        }
    }
    for (const Player *areaOwner : areaOwners) {
        if (areaOwner == this) continue;
        for (const Card *card : areaOwner->getEquips(EquipCard::TreasureLocation)) {
            if (card->objectName() == QLatin1String("wooden_ox")
                && !isEquipsNullified(card, nullptr, areaOwner)) {
                result << areaOwner->getPile(QStringLiteral("wooden_ox"));
                break;
            }
        }
    }
    return result;
}

QStringList Player::getGeneralPile(const QString &pile_name) const
{
    return general_piles.value(pile_name);
}

QStringList Player::getGeneralPileNames() const
{
    return general_piles.keys();
}

QString Player::getGeneralPileName(const QString &general_name) const
{
    foreach(QString pile_name, general_piles.keys()){
        if (general_piles[pile_name].contains(general_name))
            return pile_name;
    }
    return QString();
}

bool Player::generalPileOpen(const QString &pile_name, const QString &player) const
{
    return general_pile_open[pile_name].contains(player);
}

void Player::setGeneralPileOpen(const QString &pile_name, const QString &player)
{
    if (player == ".")
        general_pile_open[pile_name].clear();
    else if (!general_pile_open[pile_name].contains(player))
        general_pile_open[pile_name].append(player);
}

void Player::addHistory(const QString &name, int times)
{
    history[name] += times;
}

int Player::getSlashCount() const
{/*
    return history.value("Slash", 0)
        + history.value("ThunderSlash", 0)
        + history.value("FireSlash", 0)
        + history.value("IceSlash", 0);*/
    static QStringList classnames;
	if(classnames.isEmpty()){
		foreach(const Slash *slash, Sanguosha->findChildren<const Slash *>()){
			if (classnames.contains(slash->getClassName())) continue;
			classnames << slash->getClassName();
		}
	}
    int count = 0;
    for (const QString &classname : std::as_const(classnames))
        count += TargetModSkillQueryScope::historyValue(this, classname, history.value(classname, 0));
    return count;
}

void Player::clearHistory(const QString &name)
{
    if (name.isEmpty()) history.clear();
    else history.remove(name);
}

bool Player::hasUsed(const QString &card_class, bool actual) const
{
    return usedTimes(card_class, actual) > 0;
}

int Player::usedTimes(const QString &card_class, bool actual) const
{
    if (!actual){
        if (property("AllSkillNoLimitingTimes").toBool()) return 0;
        if (property("SkillNoLimitingTimes").toString().split("+").contains(card_class)) return 0;
    }
    return TargetModSkillQueryScope::historyValue(this, card_class, history.value(card_class, 0));
}

bool Player::hasEquipSkill(const QString &skill_name) const
{
    if (skill_name.isEmpty() || !Sanguosha->getSkill(skill_name)) return false;
    for (const Player *areaOwner : effectiveEquipAreaOwners()) {
        for (const WrappedCard *outer : areaOwner->equips) {
            const EquipCard *card = realEquip(outer);
            if (!card) continue;
            const Skill *skill = Sanguosha->getSkill(card);
            if (skill && skill->objectName() == skill_name) return true;
        }
    }
    if (!isNamedEquip<EquipCard>(skill_name)) return false;
    return viewAsEquip(skill_name);
}

QSet<const TriggerSkill *> Player::getTriggerSkills() const
{
    QSet<const TriggerSkill *> skillList;
    for (const Skill *skill : getSkillList(false, false)) {
        if (const auto *trigger = qobject_cast<const TriggerSkill *>(skill)) skillList << trigger;
    }
    return skillList;
}

QSet<const Skill *> Player::getSkills(bool include_equip, bool visible_only) const
{
    QList<const Skill *> skills = getSkillList(include_equip, visible_only);
    return qsanToSet(skills);
}

QList<const Skill *> Player::getSkillList(bool include_equip, bool visible_only) const
{
    if (AiProbe::enabled()) AiProbe::bump(AiProbe::Slot_getSkillList);
    QList<const Skill *> skillList;
    QSet<QString> added;
    // Derive this from SSOT m_skillInstances (baseName already resolved).
    for (auto outerIt = m_skillInstances.constBegin(); outerIt != m_skillInstances.constEnd(); ++outerIt) {
        const QString &baseName = outerIt.key();
        const bool hasOrdinarySource = std::any_of(outerIt->cbegin(), outerIt->cend(), [](const SkillInstance &instance) {
            if (instance.state.contains(QStringLiteral("physical_equipment_card_id"))) return false;
            return instance.source != SourceAttached || !instance.parentRef.isValid()
                || !Sanguosha->getViewAsEquipSkill(instance.parentRef.key.skillName);
        });
        if (!hasOrdinarySource) continue;
        // The outer map already has one entry per base name. Deduplication
        // is only needed when merging the equipment sources below.
        const Skill *skill = Sanguosha->getSkill(baseName);
        if (skill == nullptr || (visible_only && !skill->isVisible())) continue;
        skillList << skill;
        if (include_equip) added.insert(baseName);
    }
    if (include_equip) {
        for (const Player *areaOwner : effectiveEquipAreaOwners()) {
            for (const WrappedCard *outer : areaOwner->equips) {
                const Skill *skill = Sanguosha->getSkill(realEquip(outer));
                if (!skill || (visible_only && !skill->isVisible()) || added.contains(skill->objectName())) continue;
                skillList << skill;
                added.insert(skill->objectName());
            }
        }
        for (const auto &instances : m_skillInstances) {
            for (const SkillInstance &instance : instances) {
                if (instance.source != SourceAttached || !instance.parentRef.isValid()
                    || !Sanguosha->getViewAsEquipSkill(instance.parentRef.key.skillName)
                    || added.contains(instance.skillName)) continue;
                const Skill *skill = Sanguosha->getSkill(instance.skillName);
                if (!skill || (visible_only && !skill->isVisible())) continue;
                skillList << skill;
                added.insert(instance.skillName);
            }
        }
    }
    return skillList;
}

QSet<const Skill *> Player::getVisibleSkills(bool include_equip) const
{
    QList<const Skill *> skills = getVisibleSkillList(include_equip);
    return qsanToSet(skills);
}

QList<const Skill *> Player::getVisibleSkillList(bool include_equip) const
{
    return getSkillList(include_equip, true);
}

QStringList Player::getAcquiredSkills() const
{
    QStringList result;
    for (auto outerIt = m_skillInstances.constBegin(); outerIt != m_skillInstances.constEnd(); ++outerIt) {
        for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt) {
            if (innerIt.value().source == SourceAcquired)
                result << SkillInstanceUtils::formatName(outerIt.key(), innerIt.key());
        }
    }
    return result;
}

QStringList Player::getSkillNames() const
{
    QStringList names;
    for (auto outerIt = m_skillInstances.constBegin(); outerIt != m_skillInstances.constEnd(); ++outerIt) {
        for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt) {
            names << SkillInstanceUtils::formatName(outerIt.key(), innerIt.key());
        }
    }
    return names;
}

bool Player::hasAcquiredSkill(const QString &skill_name) const
{
    QString baseName;
    int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    auto outerIt = m_skillInstances.constFind(baseName);
    if (outerIt == m_skillInstances.end()) return false;
    if (instanceId > 0) {
        auto innerIt = outerIt->constFind(instanceId);
        return innerIt != outerIt->constEnd() && innerIt.value().source == SourceAcquired;
    }
    for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt) {
        if (innerIt.value().source == SourceAcquired)
            return true;
    }
    return false;
}

int Player::getSkillInstanceId(const QString &skill_name) const
{
    QString baseName;
    int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    auto outerIt = m_skillInstances.constFind(baseName);
    if (outerIt == m_skillInstances.end()) return 0;
    if (instanceId > 0)
        return outerIt->contains(instanceId) ? instanceId : 0;
    if (outerIt->isEmpty()) return 0;
    return outerIt->firstKey();
}

QList<int> Player::getSkillInstanceIds(const QString &skill_name) const
{
    QString baseName;
    const int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    const auto owned = m_skillInstances.constFind(baseName);
    if (owned == m_skillInstances.cend()) return {};
    if (instanceId <= 0) return owned->keys();
    return owned->contains(instanceId) ? QList<int>{instanceId} : QList<int>{};
}

QList<int> Player::getValidSkillInstanceIds(const QString &skill_name) const
{
    QList<int> result;
    QString baseName = SkillInstanceUtils::baseName(skill_name);
    QList<int> ids = getSkillInstanceIds(skill_name);
    const Skill *skill = Sanguosha->getSkill(baseName);
    if (!skill) {
        return ids;
    }
    foreach (int id, ids) {
        if (isSkillInvalid(skill, id)) continue;
        result << id;
    }
    return result;
}

bool Player::isSkillInstanceEffectAvailable(const QString &skillName, int instanceID,
                                           const Player *targetModPreviewOwner) const
{
    if (!hasSkillInstance(skillName, instanceID)) return false;
    const SkillInstance *effectEntry = findSkillInstance(skillName, instanceID);
    if (effectEntry && effectEntry->source == SourceAttached
        && getSkillInstanceStateValue(skillName, instanceID, "accepted_view_as_effect").toBool()
        && getMark(ViewAsSkillV2::borrowedActivationMarkName(skillName)) == instanceID)
        return !isSkillInvalid(skillName, instanceID);
    if (!HegemonyMode::enabledFor(this)) return !isSkillInvalid(skillName, instanceID);

    const Player *sourceOwner = this;
    const SkillInstanceRef ref(objectName(), SkillInstanceKey(skillName, instanceID));
    const SkillInstanceRef root = SkillInstanceUtils::resolveRootRef(ref,
        [this, &sourceOwner](const SkillInstanceRef &current) -> const SkillInstance * {
            if (!sourceOwner || sourceOwner->objectName() != current.ownerObjectName) {
                sourceOwner = nullptr;
                for (const Player *sibling : getSiblings(true)) {
                    if (sibling->objectName() == current.ownerObjectName) {
                        sourceOwner = sibling;
                        break;
                    }
                }
            }
            if (!sourceOwner || sourceOwner->isSkillInvalid(current.key.skillName, current.key.instanceID))
                return nullptr;
            return sourceOwner->findSkillInstance(current.key.skillName, current.key.instanceID);
        }, false); // Availability follows the live grant, not its retired provenance.
    if (!root.isValid()) return false;
    const SkillInstance *instance = sourceOwner->findSkillInstance(root.key.skillName, root.key.instanceID);
    // Read the exact root binding, never a shown/acquired same-name sibling.
    // This gate is for continuous effects, not concealed trigger candidates.
    if (instance->source == SourceAcquired) return true;
    // Only TargetMod selection may preview the user's own revealable root.
    // A concealed source belonging to another player must never be an oracle.
    if (targetModPreviewOwner == sourceOwner && sourceOwner->isAlive()
        && instance->source == SourceInnate
        && sourceOwner->canShowGeneral(instance->bindHead == 1 ? "h"
                                      : instance->bindHead == 2 ? "d" : ""))
        return true;
    return instance->source == SourceInnate
        && HegemonyMode::innateGeneralShown(sourceOwner, instance->bindHead);
}

// ========================================
// Multi-instance skill authority (SSOT) API.
// ========================================
int Player::createSkillInstance(const QString &skillName, SkillInstanceSource source, bool visible)
{
    return createSkillInstance(skillName, source, QString(), 0, visible);
}

int Player::createSkillInstance(const QString &skillName, SkillInstanceSource source, const QString &parentSkillName, int parentInstanceID, bool visible)
{
    int nextId = m_nextSkillInstanceIds.value(skillName, 0) + 1;
    m_nextSkillInstanceIds[skillName] = nextId;

    SkillInstance inst;
    inst.skillName = skillName;
    inst.instanceID = nextId;
    inst.source = source;
    inst.parent = SkillInstanceKey(parentSkillName, parentInstanceID);
    inst.visible = visible;
    inst.state = QVariantMap();

    m_skillInstances[skillName][nextId] = inst;
    SkillSet::bump(this);
    emit skill_set_changed();
    return nextId;
}

int Player::createSkillInstance(const QString &skillName, SkillInstanceSource source, const SkillInstanceRef &parentRef, bool visible)
{
    int instanceId = createSkillInstance(skillName, source, parentRef.key.skillName,
                                         parentRef.key.instanceID, visible);
    m_skillInstances[skillName][instanceId].parentRef = parentRef;
    return instanceId;
}

bool Player::removeSkillInstance(const QString &skillName, int instanceID)
{
    if (instanceID <= 0) return false;
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return false;

    SkillInstance removed = innerIt.value();
    QString formatted = SkillInstanceUtils::formatName(skillName, instanceID);
    {
        QMutexLocker locker(&m_preshowMutex);
        m_preshowedSkillInstances.remove(formatted);
    }
    outerIt->erase(innerIt);
    bool noInstancesRemain = outerIt->isEmpty();
    if (noInstancesRemain)
        m_skillInstances.erase(outerIt);

    // Removed identities must not carry text into a later snapshot reusing that ID.
    description_s2k2v.remove(formatted);
    setProperty(("changeTranslation" + formatted).toUtf8().constData(), QVariant());

    acquired_skills.removeOne(formatted);
    head_acquired_skills.remove(formatted);
    deputy_acquired_skills.remove(formatted);
    if (removed.source == SourceInnate) {
        if (removed.bindHead == 1)
            head_skills.remove(skillName);
        else if (removed.bindHead == 2)
            deputy_skills.remove(skillName);
        bool innateRemains = false;
        auto remaining = m_skillInstances.constFind(skillName);
        if (remaining != m_skillInstances.constEnd()) {
            for (auto it = remaining->constBegin(); it != remaining->constEnd(); ++it) {
                if (it.value().source == SourceInnate) {
                    innateRemains = true;
                    break;
                }
            }
        }
        if (!innateRemains)
            skills.removeOne(skillName);
    }
    SkillSet::bump(this);
    emit skill_set_changed();
    return true;
}

bool Player::hasSkillInstance(const QString &skillName, int instanceID) const
{
    if (instanceID <= 0) return false;
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    return outerIt->contains(instanceID);
}

const SkillInstance *Player::findSkillInstance(const QString &skillName, int instanceID) const
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return nullptr;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return nullptr;
    return &innerIt.value();
}

QList<SkillInstanceKey> Player::getChildSkillInstanceKeys(const SkillInstanceKey &parent) const
{
    QList<SkillInstanceKey> result;
    for (auto outerIt = m_skillInstances.constBegin(); outerIt != m_skillInstances.constEnd(); ++outerIt) {
        for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt) {
            const SkillInstance &instance = innerIt.value();
            if (instance.source == SourceHelper && instance.parent == parent)
                result << instance.key();
        }
    }
    return result;
}

QList<SkillInstance> Player::getSkillInstances() const
{
    QList<SkillInstance> result;
    result.reserve(m_skillInstances.size());
    for (auto outerIt = m_skillInstances.constBegin(); outerIt != m_skillInstances.constEnd(); ++outerIt) {
        for (auto innerIt = outerIt->constBegin(); innerIt != outerIt->constEnd(); ++innerIt)
            result << innerIt.value();
    }
    return result;
}

QList<Player::AttachedSkillLink> Player::attachedSkillLinks(const QString &childName) const
{
    // Detaching a child may change this map synchronously. Snapshot the same
    // ordered keys and parents, without copying private state or other skills.
    QList<AttachedSkillLink> links;
    const auto append = [&](const QMap<int, SkillInstance> &instances) {
        for (const SkillInstance &instance : instances)
            if (instance.source == SourceAttached)
                links.append(AttachedSkillLink{instance.key(), instance.parentRef});
    };
    if (childName.isNull()) {
        for (const auto &instances : m_skillInstances) append(instances);
    } else {
        const auto it = m_skillInstances.constFind(childName);
        if (it != m_skillInstances.cend()) append(it.value());
    }
    return links;
}

void Player::clearSkillInstances()
{
    {
        QMutexLocker locker(&m_preshowMutex);
        m_preshowedSkillInstances.clear();
    }
    const bool changed = !m_skillInstances.isEmpty() || !skills.isEmpty()
        || !acquired_skills.isEmpty() || !head_skills.isEmpty() || !deputy_skills.isEmpty()
        || !head_acquired_skills.isEmpty() || !deputy_acquired_skills.isEmpty();
    m_skillInstances.clear();
    m_nextSkillInstanceIds.clear();
    skills.clear();
    acquired_skills.clear();
    head_skills.clear();
    deputy_skills.clear();
    head_acquired_skills.clear();
    deputy_acquired_skills.clear();
    if (changed)
        SkillSet::bump(this);
    emit skill_set_changed();
}

void Player::reserveSkillInstanceId(const QString &skillName, int instanceID)
{
    if (skillName.isEmpty() || instanceID <= 0) return;
    m_nextSkillInstanceIds[skillName] = qMax(m_nextSkillInstanceIds.value(skillName, 0), instanceID);
}

void Player::upsertSkillInstance(const SkillInstance &instance)
{
    if (instance.skillName.isEmpty() || instance.instanceID <= 0) return;
    m_skillInstances[instance.skillName][instance.instanceID] = instance;
    m_nextSkillInstanceIds[instance.skillName] = qMax(m_nextSkillInstanceIds.value(instance.skillName, 0),
                                                      instance.instanceID);

    QString formatted = SkillInstanceUtils::formatName(instance.skillName, instance.instanceID);
    if (instance.source == SourceInnate) {
        if (!skills.contains(instance.skillName))
            skills << instance.skillName;
        // Visibility is public metadata, never the owner's private preshow.
        if (instance.bindHead == 1 && !head_skills.contains(instance.skillName))
            head_skills[instance.skillName] = false;
        else if (instance.bindHead == 2 && !deputy_skills.contains(instance.skillName))
            deputy_skills[instance.skillName] = false;
    } else if (instance.source == SourceAcquired) {
        if (!acquired_skills.contains(formatted))
            acquired_skills << formatted;
        if (instance.bindHead == 1)
            head_acquired_skills.insert(formatted);
        else if (instance.bindHead == 2)
            deputy_acquired_skills.insert(formatted);
    }
    SkillSet::bump(this);
    emit skill_set_changed();
}

void Player::setSkillInstanceState(const QString &skillName, int instanceID, const QVariantMap &state,
                                  SkillStateVisibility visibility)
{
    restoreSkillInstanceState(skillName, instanceID, state,
        visibility == SkillStatePublic ? state.keys() : QStringList());
}

void Player::restoreSkillInstanceState(const QString &skillName, int instanceID, const QVariantMap &state,
                                      QStringList publicKeys)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return;
    // Canonicalize visibility and reject dangling public keys during snapshot restoration.
    publicKeys.removeDuplicates();
    for (auto it = publicKeys.begin(); it != publicKeys.end(); ) {
        if (it->isEmpty() || !state.contains(*it)) it = publicKeys.erase(it);
        else ++it;
    }
    publicKeys.sort();
    if (innerIt.value().state == state && innerIt.value().publicStateKeys == publicKeys) return;
    innerIt.value().state = state;
    innerIt.value().publicStateKeys = publicKeys;
    emit skill_state_changed();
}

QVariantMap Player::getSkillInstanceState(const QString &skillName, int instanceID) const
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return QVariantMap();
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return QVariantMap();
    return innerIt.value().state;
}

QVariantMap Player::getSkillInstancePublicState(const QString &skillName, int instanceID) const
{
    QVariantMap result;
    if (const SkillInstance *instance = findSkillInstance(skillName, instanceID)) {
        for (const QString &key : instance->publicStateKeys) {
            const auto it = instance->state.constFind(key);
            if (it != instance->state.cend()) result.insert(key, it.value());
        }
    }
    return result;
}

SkillStateVisibility Player::getSkillInstanceStateVisibility(const QString &skillName, int instanceID,
                                                            const QString &key) const
{
    const SkillInstance *instance = findSkillInstance(skillName, instanceID);
    return instance && instance->state.contains(key) && instance->publicStateKeys.contains(key)
        ? SkillStatePublic : SkillStatePrivate;
}

void Player::removeSkillInstanceState(const QString &skillName, int instanceID)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return;
    if (innerIt.value().state.isEmpty() && innerIt.value().publicStateKeys.isEmpty()) return;
    innerIt.value().state.clear();
    innerIt.value().publicStateKeys.clear();
    emit skill_state_changed();
}

void Player::setSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key,
                                       const QVariant &value, SkillStateVisibility visibility)
{
    if (key.isEmpty()) return;
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return;
    const bool isPublic = visibility == SkillStatePublic;
    if (innerIt.value().state.contains(key) && innerIt.value().state.value(key) == value
        && innerIt.value().publicStateKeys.contains(key) == isPublic) return;
    innerIt.value().state[key] = value;
    innerIt.value().publicStateKeys.removeAll(key);
    if (isPublic) {
        innerIt.value().publicStateKeys << key;
        innerIt.value().publicStateKeys.sort();
    }
    emit skill_state_changed();
}

QVariant Player::getSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key, const QVariant &defaultValue) const
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return defaultValue;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return defaultValue;
    return innerIt.value().state.value(key, defaultValue);
}

void Player::removeSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return;
    const bool removed = innerIt.value().state.remove(key) > 0;
    const bool visibilityRemoved = innerIt.value().publicStateKeys.removeAll(key) > 0;
    if (removed || visibilityRemoved)
        emit skill_state_changed();
}

QStringList Player::getSkillInstanceStateStringList(const QString &skillName, int instanceID,
                                                    const QString &key) const
{
    const QVariant value = getSkillInstanceStateValue(skillName, instanceID, key);
    // Do not reinterpret scalar strings (including legacy delimiter records).
    return value.userType() == QMetaType::QStringList ? value.toStringList() : QStringList();
}

bool Player::setSkillInstanceStateStringList(const QString &skillName, int instanceID,
                                             const QString &key, QStringList values, SkillStateVisibility visibility)
{
    if (key.isEmpty() || !findSkillInstance(skillName, instanceID)) return false;
    if (values.isEmpty()) removeSkillInstanceStateValue(skillName, instanceID, key);
    else setSkillInstanceStateValue(skillName, instanceID, key, QVariant(values), visibility);
    return true;
}

int Player::removeSkillInstanceStateKeys(const QString &skillName, int instanceID, QStringList keys)
{
    if (!findSkillInstance(skillName, instanceID)) return 0;
    int removed = 0;
    for (const QString &key : keys) {
        if (key.isEmpty() || !getSkillInstanceState(skillName, instanceID).contains(key)) continue;
        removeSkillInstanceStateValue(skillName, instanceID, key);
        ++removed;
    }
    return removed;
}

bool Player::hasSkillInstanceAmountOverride(const QString &skillName, int instanceID) const
{
    const SkillInstance *instance = findSkillInstance(skillName, instanceID);
    return instance && instance->hasAmountOverride;
}

int Player::getSkillInstanceAmountOverride(const QString &skillName, int instanceID) const
{
    const SkillInstance *instance = findSkillInstance(skillName, instanceID);
    return instance ? instance->amountOverride : 0;
}

bool Player::setSkillInstanceAmountOverride(const QString &skillName, int instanceID, int amount)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return false;
    if (innerIt.value().hasAmountOverride && innerIt.value().amountOverride == amount)
        return true;
    innerIt.value().hasAmountOverride = true;
    innerIt.value().amountOverride = amount;
    innerIt.value().state.remove("__description_amount");
    emit skill_state_changed();
    return true;
}

bool Player::resetSkillInstanceAmountOverride(const QString &skillName, int instanceID)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return false;
    if (!innerIt.value().hasAmountOverride)
        return true;
    innerIt.value().hasAmountOverride = false;
    innerIt.value().amountOverride = 0;
    innerIt.value().state.remove("__description_amount");
    emit skill_state_changed();
    return true;
}

QVariantMap Player::getSkillInstanceCorrectState(const QString &skillName, int instanceID) const
{
    const SkillInstance *instance = findSkillInstance(skillName, instanceID);
    return instance ? instance->correctState : QVariantMap();
}

QVariant Player::getSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                                    const QString &key,
                                                    const QVariant &defaultValue) const
{
    const SkillInstance *instance = findSkillInstance(skillName, instanceID);
    return instance ? instance->correctState.value(key, defaultValue) : defaultValue;
}

bool Player::setSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                                const QString &key, const QVariant &value)
{
    if (key.isEmpty()) return false;
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return false;
    if (innerIt.value().correctState.contains(key) && innerIt.value().correctState.value(key) == value)
        return true;
    innerIt.value().correctState.insert(key, value);
    QVariantMap sources = innerIt.value().state.value("__description_correct").toMap();
    sources.remove(key);
    if (sources.isEmpty()) innerIt.value().state.remove("__description_correct");
    else innerIt.value().state.insert("__description_correct", sources);
    emit skill_state_changed();
    return true;
}

bool Player::removeSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                                   const QString &key)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end() || !innerIt.value().correctState.contains(key)) return false;
    innerIt.value().correctState.remove(key);
    QVariantMap sources = innerIt.value().state.value("__description_correct").toMap();
    sources.remove(key);
    if (sources.isEmpty()) innerIt.value().state.remove("__description_correct");
    else innerIt.value().state.insert("__description_correct", sources);
    emit skill_state_changed();
    return true;
}

bool Player::clearSkillInstanceCorrectState(const QString &skillName, int instanceID)
{
    auto outerIt = m_skillInstances.find(skillName);
    if (outerIt == m_skillInstances.end()) return false;
    auto innerIt = outerIt->find(instanceID);
    if (innerIt == outerIt->end()) return false;
    if (innerIt.value().correctState.isEmpty()) return true;
    innerIt.value().correctState.clear();
    innerIt.value().state.remove("__description_correct");
    emit skill_state_changed();
    return true;
}

bool Player::event(QEvent *event)
{
    if (event->type() == QEvent::DynamicPropertyChange) {
        g_dynamicPropertyGeneration.fetch_add(1, std::memory_order_relaxed);
        const auto *change = static_cast<QDynamicPropertyChangeEvent *>(event);
        if (change->propertyName().startsWith("changeTranslation"))
            emit skill_state_changed();
    }
    return QObject::event(event);
}

void Player::setSkillDescriptionState(const QVariantMap &usage, const QVariantMap &validity,
                                      const QVariantList &effects)
{
    if (m_skillDescriptionUsage == usage && m_skillDescriptionValidity == validity
        && m_skillDescriptionEffects == effects) return;
    m_skillDescriptionUsage = usage;
    m_skillDescriptionValidity = validity;
    m_skillDescriptionEffects = effects;
    emit skill_state_changed();
}

bool Player::hasCardLimitations() const
{
    return std::any_of(card_limitation.cbegin(), card_limitation.cend(),
                       [](const QStringList &patterns) { return !patterns.isEmpty(); });
}

QVariantList Player::getCardLimitationDetails() const
{
    QVariantList result;
    for (auto method = card_limitation.cbegin(); method != card_limitation.cend(); ++method) {
        QStringList patterns = method.value();
        patterns.removeDuplicates();
        for (const QString &pattern : patterns) {
            result << QVariantMap{{"method", static_cast<int>(method.key())}, {"pattern", pattern},
                {"reason", card_limitation_reasons.value(method.key()).value(pattern)},
                {"single_turn", pattern.endsWith("$1")}};
        }
    }
    return result;
}

namespace {
// Nested skill-type and suit <font> tags override an outer colour, so wrapping
// only the body still leaves the bold name and those words in their active colours.
QString greyInvalidSkillText(const QString &html)
{
    QString text = html;
    text.remove(QRegularExpression(QStringLiteral("<font\\b[^>]*>"),
                                   QRegularExpression::CaseInsensitiveOption));
    text.remove(QRegularExpression(QStringLiteral("</font>"),
                                   QRegularExpression::CaseInsensitiveOption));
    return QStringLiteral("<font color=\"#bab8ba\">") + text + QStringLiteral("</font>");
}

QString descriptionLabel(const QString &key)
{
    const QString translated = Sanguosha->translate(key);
    return translated == key ? QString() : translated;
}

QString descriptionJson(const QVariant &value)
{
    if (value.userType() == QMetaType::QString) return value.toString();
    // Serialise a one-element array so both primitive and structured state work.
    const QByteArray json = QJsonDocument(QJsonArray::fromVariantList({value})).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(json.mid(1, json.size() - 2));
}

QString descriptionPlayerName(const Player *holder, const QString &name)
{
    if (name.isEmpty()) return QString();
    QList<const Player *> players = holder->getSiblings();
    players << holder;
    for (const Player *player : players) {
        if (player && player->objectName() == name)
            return player->screenName().isEmpty() ? name : player->screenName();
    }
    return name;
}

QString descriptionStateValue(const Player *holder, const QString &key, const QVariant &value)
{
    const QString type = descriptionLabel(key + ".type");
    if (type == "player") return descriptionPlayerName(holder, value.toString());
    if (type == "players") {
        QStringList names;
        if (value.userType() == QMetaType::QStringList) {
            for (const QString &name : value.toStringList()) names << descriptionPlayerName(holder, name);
        } else {
            for (const QVariant &name : value.toList()) names << descriptionPlayerName(holder, name.toString());
        }
        return names.join(QStringLiteral("、"));
    }
    const QString translated = descriptionLabel(key + ".value." + value.toString());
    return translated.isEmpty() ? descriptionJson(value) : translated;
}

QString descriptionEffect(const Player *holder, const QVariantMap &effect)
{
    QString text;
    const QString kind = effect.value("kind").toString();
    if (kind == "invalidity") {
        QString name;
        const int id = SkillInstanceUtils::parseName(effect.value("target_skill").toString(), name);
        text = name == "all" ? Player::tr("Non-equipment skills are invalid")
                              : Player::tr("%1%2 is invalid").arg(Sanguosha->translate(name),
                                    id > 0 ? QString(" #%1").arg(id) : QString());
    } else if (kind == "card_limit") {
        QString method;
        switch (static_cast<Card::HandlingMethod>(effect.value("method").toInt())) {
        case Card::MethodUse: method = Player::tr("Use"); break;
        case Card::MethodResponse: method = Player::tr("Respond"); break;
        case Card::MethodDiscard: method = Player::tr("Discard"); break;
        default: method = Player::tr("Action %1").arg(effect.value("method").toInt()); break;
        }
        const QString reason = effect.value("reason").toString();
        const QString authored = descriptionLabel("@" + reason + ".effect");
        text = authored.isEmpty() ? Player::tr("Card %1 is restricted (pattern: %2)").arg(method, effect.value("pattern").toString())
                                  : authored;
    } else {
        text = Sanguosha->translate(effect.value("text").toString());
    }
    QStringList parts;
    parts << text.toHtmlEscaped();
    const QString sourcePlayer = descriptionPlayerName(holder, effect.value("source_player").toString());
    const QString sourceSkill = effect.value("source_skill").toString();
    QStringList source;
    if (!sourcePlayer.isEmpty()) source << sourcePlayer;
    if (!sourceSkill.isEmpty()) {
        QString name = Sanguosha->translate(sourceSkill);
        if (effect.value("source_instance").toInt() > 0)
            name += QString(" #%1").arg(effect.value("source_instance").toInt());
        source << name;
    }
    if (!source.isEmpty()) parts << Player::tr("Source: %1").arg(source.join(" / ").toHtmlEscaped());
    const QString reason = effect.value("reason").toString();
    if (!reason.isEmpty()) parts << Player::tr("Reason: %1").arg(Sanguosha->translate(reason).toHtmlEscaped());
    parts << Player::tr("Target: %1").arg(descriptionPlayerName(holder,
        effect.value("target", holder->objectName()).toString()).toHtmlEscaped());
    QString expiry = effect.value("expiry").toString();
    if (effect.value("single_turn").toBool()) expiry = Player::tr("Until the end of this turn");
    if (!expiry.isEmpty()) parts << Player::tr("Ends: %1").arg(Sanguosha->translate(expiry).toHtmlEscaped());
    return parts.join("<br/>");
}

QString descriptionUsageScope(const QVariantMap &usage)
{
    const QString scope = usage.value("scope").toString();
    if (scope == "round") return Player::tr("This round");
    if (scope == "turn") return Player::tr("This turn");
    if (scope == "game") return Player::tr("This game");
    if (scope == "phase") {
        const QString phaseName = usage.value("phase").toString();
        return phaseName.isEmpty() ? Player::tr("This phase")
            : Player::tr("%1 count").arg(Sanguosha->translate(phaseName));
    }
    return Player::tr(Sanguosha->translate(usage.value("scope_label",
        QStringLiteral("Custom scope")).toString()).toUtf8().constData());
}

// Live state the replica already holds for every viewer: public marks and the
// change-skill property. Reading them runs no rule callback. Wake skills count
// as awakened once their own mark is set, the same test as TriggerSkill::canWake.
QStringList descriptionSkillState(const Player *holder, const Skill *skill)
{
    QStringList items;
    const QString skillName = skill->objectName();
    const QString limitMark = skill->getLimitMark();
    if (skill->isLimitedSkill() && !limitMark.isEmpty()) {
        const int count = holder->getMark(limitMark);
        if (count <= 0) items << Player::tr("Used");
        else if (count == 1) items << Player::tr("Not yet used");
        else items << Player::tr("%1 uses left").arg(count);
    }
    if (skill->getFrequency(holder) == Skill::Wake)
        items << (holder->getMark(skillName) > 0 ? Player::tr("Awakened") : Player::tr("Not awakened"));
    if (skill->isChangeSkill()) {
        // Forms are written either as yang/yin or as ①②…; follow the description.
        const int state = holder->getChangeSkillState(skillName);
        QString form = state >= 1 && state <= 20 ? QString(QChar(0x2460 + state - 1)) : QString::number(state);
        if (state <= 2 && skill->getDescription(holder).contains(Player::tr("Yang")))
            form = state == 1 ? Player::tr("Yang") : Player::tr("Yin");
        items << Player::tr("Current form: %1").arg(form);
    }
    // "@<skill>" or "@<skill>_…" marks; a bare prefix would also catch other skills' marks.
    const QString ownMark = "@" + skillName;
    QStringList marks = holder->getMarkNames();
    marks.sort();
    for (const QString &mark : marks) {
        if (mark == limitMark || !mark.startsWith(ownMark)
            || (mark.size() > ownMark.size() && mark.at(ownMark.size()) != QLatin1Char('_'))) continue;
        const int count = holder->getMark(mark);
        if (count <= 0) continue;
        QString label = Sanguosha->translate(mark);
        if (label == mark) label = Sanguosha->translate(skillName);
        items << Player::tr("Mark %1: %2").arg(label).arg(count);
    }
    return items;
}

// GeneralInfoCard turns each item into a chip; other readers see one plain line.
QString descriptionStateLine(const QStringList &items)
{
    if (items.isEmpty()) return QString();
    QStringList wrapped;
    for (const QString &item : items)
        wrapped << QStringLiteral("<!--i-->") + item.toHtmlEscaped() + QStringLiteral("<!--/i-->");
    return QStringLiteral("<!--qsan-skill-state-->") + Player::tr("State: %1").arg(wrapped.join(" · "))
        + QStringLiteral("<!--/qsan-skill-state--><br/>");
}
}

QString Player::getSkillDescription() const
{
    return getSkillDescription(nullptr);
}

QString Player::getSkillDescription(const Player *viewer) const
{
    QString description;
    QMap<QString, QString> displayedCounters;
    QStringList relateds;
	QList<const Skill *> visibleSkills = getVisibleSkillList();
	bool useInnateSkillsAfterDeath = isDead() && visibleSkills.isEmpty();
	if (useInnateSkillsAfterDeath) {
		// Death clears runtime skill instances; retain the former UI behaviour by
		// describing the character's innate skills without restoring ownership.
		foreach (const QString &skillName, skills) {
			const Skill *skill = Sanguosha->getSkill(skillName);
			if (skill && skill->isVisible())
				visibleSkills << skill;
		}
	}
	const General *general = getGeneral();
	if (general&&general->objectName()!="anjiang")
		relateds << general->getRelatedSkillNames();
	general = getGeneral2();
	if (general&&general->objectName()!="anjiang")
		relateds << general->getRelatedSkillNames();
    QList<const Skill *> concealed_list;
    if (getGeneralName() == "anjiang" || getGeneral2Name() == "anjiang"){
        foreach(QString concealed_general, property("hegemony_generals").toString().split("+")){
			general = Sanguosha->getGeneral(concealed_general);
			if (general) concealed_list.append(general->getVisibleSkillList());
        }
    }
    foreach(const Skill *skill, visibleSkills){
        if (skill->isAttachedLordSkill() || concealed_list.contains(skill)
            || !skill->isVisibleForPlayer(this))
            continue;
        const QString skillName = skill->objectName();
        bool skillValid = true;
        const bool skillOwned = ownsSkill(skill->objectName())
            || (useInnateSkillsAfterDeath && skills.contains(skill->objectName()));
        // Attached-lord and IgnoreInvalidity skills stay in their normal colour.
        const bool tracksValidity = skillOwned && !skill->isAttachedLordSkill()
            && !skill->property("IgnoreInvalidity").toBool() && skill->isVisible();
        // The description snapshot is authoritative. ClientPlayer never fills
        // m_skillValidityCache, so a missing entry must not default to "valid".
        // Non-client callers keep that cache and do not enter Lua from here.
        const auto snapshotValid = [this](const Skill *queried, int id, bool cacheFallback) {
            const QString key = SkillInstanceUtils::formatName(queried->objectName(), id);
            if (m_skillDescriptionValidity.contains(key))
                return m_skillDescriptionValidity.value(key).toBool();
            if (inherits("ClientPlayer"))
                return !isSkillInvalid(queried, id);
            QMutexLocker locker(&m_skillCacheMutex);
            return m_skillValidityCache.value(queried->objectName(), cacheFallback);
        };
        if (!skillOwned)
            skillValid = false;
        else if (tracksValidity && getSkillInstanceIds(skillName).isEmpty())
            skillValid = snapshotValid(skill, 0, true);

        // Keep ownership in the player's instance table, never infer it from related skills.
        // Group equal rendered bodies, preserving the stable instance-ID order.
        QStringList bodies;
        QList<QStringList> details;
        QList<bool> groupValid;
        QList<QVariantMap> countedUsage;
        foreach (int id, getSkillInstanceIds(skillName)) {
            const SkillInstance *instance = findSkillInstance(skillName, id);
            if (!instance || !instance->visible)
                continue;
            const QString body = skill->getDescription(this, id);
            int group = bodies.indexOf(body);
            if (group < 0) {
                group = bodies.size();
                bodies << body;
                details.append(QStringList());
                groupValid.append(false);
            }
            QString source;
            switch (instance->source) {
            case SourceInnate: source = tr("Innate"); break;
            case SourceAcquired: source = tr("Acquired"); break;
            case SourceAttached: source = tr("Attached skill"); break;
            case SourceHelper: source = tr("Related helper"); break;
            }
            // A head/deputy label only distinguishes actual dual-general players.
            if (getGeneral2()) {
                if (instance->bindHead == 1) source += tr(" / Head general");
                else if (instance->bindHead == 2) source += tr(" / Deputy general");
            }
            QString detail = QString("<b>#%1</b> %2").arg(id).arg(source.toHtmlEscaped());
            const QString instanceKey = SkillInstanceUtils::formatName(skillName, id);
            const bool instanceValid = tracksValidity ? snapshotValid(skill, id, skillValid) : skillValid;
            groupValid[group] = groupValid.at(group) || instanceValid;
            const QVariantMap usage = viewer == this ? m_skillDescriptionUsage.value(instanceKey).toMap()
                                                     : QVariantMap();
            // Only pointer-identical owners see private state; others see declared public keys.
            const QVariantMap visibleState = viewer == this ? getSkillInstanceState(skillName, id)
                                                           : getSkillInstancePublicState(skillName, id);
            // Only actual counter summaries deserve a usage row; absent/None/custom
            // without counts must not add placeholders to every passive skill.
            const bool hasUsage = usage.contains("used") && usage.contains("limit")
                && usage.value("scope").toString() != "none";
            if (hasUsage) {
                QString usageText;
                const QString scope = usage.value("scope").toString();
                if (scope == "unavailable" || usage.value("unavailable").toBool())
                    usageText = tr("Counter unavailable");
                else {
                    countedUsage << usage;
                    const QString scopeText = descriptionUsageScope(usage);
                    const QString counter = usage.value("counter").toString();
                    // A shared count is rendered once; differing dynamic caps remain per-skill.
                    const QString displayKey = counter + ":" + QString::number(usage.value("limit").toInt());
                    if (!counter.isEmpty() && displayedCounters.contains(displayKey)) {
                        usageText = tr("%1 shared count, see %2").arg(scopeText, displayedCounters.value(displayKey));
                    } else {
                        usageText = tr("%1: used %2 / %3 times").arg(scopeText)
                            .arg(usage.value("used").toInt()).arg(usage.value("limit").toInt());
                        if (usage.value("shared").toBool()) usageText += tr(" (shared count)");
                        if (usage.value("limit").toInt() <= 0) usageText += tr(" (no uses currently available)");
                        if (usage.value("reserved").toInt() > 0)
                            usageText += tr("; %1 reserved, not yet committed").arg(usage.value("reserved").toInt());
                        if (!counter.isEmpty()) displayedCounters.insert(displayKey,
                            Sanguosha->translate(skillName) + QString(" #%1").arg(id));
                    }
                    if (!usage.value("label").toString().isEmpty()) usageText += tr("; %1").arg(Player::tr(Sanguosha->translate(
                        usage.value("label").toString()).toUtf8().constData()));
                }
                detail += "<br/>" + tr("Usage: %1").arg(usageText.toHtmlEscaped());
            }

            // Author labels are plain translation data; formatting never executes a rule callback.
            const auto readableState = [this, &skillName, &detail](const QString &category,
                                                                  const QVariantMap &values) {
                int described = 0;
                for (auto it = values.cbegin(); it != values.cend(); ++it) {
                    if (it.key().startsWith("__description_")) continue;
                    QString labelKey = "@" + skillName + "." + category + "." + it.key();
                    QString label = descriptionLabel(labelKey);
                    if (label.isEmpty() && category == "state") {
                        labelKey = "@skill-state." + it.key();
                        label = descriptionLabel(labelKey);
                    }
                    if (label.isEmpty()) continue;
                    const QString value = descriptionStateValue(this, labelKey, it.value());
                    detail += "<br/>" + (category == "state" ? tr("Skill state: %1: %2") : tr("Modification: %1: %2"))
                        .arg(label.toHtmlEscaped(), value.toHtmlEscaped());
                    ++described;
                }
                return described;
            };
            if (!visibleState.isEmpty()) {
                int rawCount = 0;
                for (auto it = visibleState.cbegin(); it != visibleState.cend(); ++it)
                    if (!it.key().startsWith("__description_")) ++rawCount;
                const int described = readableState("state", visibleState);
                if (described < rawCount)
                    detail += "<br/>" + tr("Skill state: %1 more entries (see technical details)").arg(rawCount - described);
            }
            readableState("correct", instance->correctState);
            const QVariantMap correctionSources = visibleState.value("__description_correct").toMap();
            for (auto it = correctionSources.cbegin(); it != correctionSources.cend(); ++it) {
                const QVariantMap change = it.value().toMap();
                if (!instance->correctState.contains(it.key()) || instance->correctState.value(it.key()) != change.value("value")) continue;
                const QString label = descriptionLabel("@" + skillName + ".correct." + it.key());
                const QString source = descriptionPlayerName(this, change.value("source_player").toString());
                if (!label.isEmpty() && !source.isEmpty())
                    detail += "<br/>" + tr("%1 modified by: %2").arg(label.toHtmlEscaped(), source.toHtmlEscaped());
            }
            if (instance->hasAmountOverride) {
                const QString label = descriptionLabel("@" + skillName + ".amount");
                if (!label.isEmpty()) {
                    const QString amount = usage.contains("base_amount")
                        ? QString("%1 → %2").arg(usage.value("base_amount").toInt()).arg(instance->amountOverride)
                        : QString::number(instance->amountOverride);
                    detail += "<br/>" + tr("Modification: %1: %2").arg(label.toHtmlEscaped(), amount);
                }
                const QVariantMap provenance = visibleState.value("__description_amount").toMap();
                if (!provenance.isEmpty() && provenance.value("value").toInt() == instance->amountOverride) {
                    const QString source = descriptionPlayerName(this, provenance.value("source_player").toString());
                    if (!source.isEmpty()) detail += "<br/>" + tr("Modified by: %1").arg(source.toHtmlEscaped());
                    const QString reason = provenance.value("reason").toString();
                    if (!reason.isEmpty()) detail += "<br/>" + tr("Modification reason: %1").arg(Sanguosha->translate(reason).toHtmlEscaped());
                }
            }

            // Raw values stay secondary: amountOverride is an absolute value, not a delta.
            // Do not invent a semantic label, modifier source, expiry or activation result.
            QStringList technical;
            technical << QString("owner: %1; skill: %2; instanceID: %3")
                .arg(objectName().toHtmlEscaped(), skillName.toHtmlEscaped()).arg(id);
            if (instance->parentRef.isValid()) {
                const SkillInstanceRef &parent = instance->parentRef;
                technical << QString("parentRef: %1 / %2 #%3")
                    .arg(parent.ownerObjectName.toHtmlEscaped(), parent.key.skillName.toHtmlEscaped())
                    .arg(parent.key.instanceID);
            }
            if (instance->hasAmountOverride)
                technical << tr("Absolute override amountOverride: %1").arg(instance->amountOverride);
            const auto appendState = [&technical](const QString &name, const QVariantMap &values) {
                if (values.isEmpty()) return;
                const QString json = QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(values))
                                                       .toJson(QJsonDocument::Compact));
                technical << name + ": " + json.toHtmlEscaped();
            };
            appendState("correctState", instance->correctState);
            if (hasUsage) appendState("usage", usage);
            // Read the filtered local replica, never a room/server or another player's state.
            appendState("state", visibleState);
            detail += QString("<br/><small><font color=\"#888888\">%1<br/>%2</font></small>")
                .arg(tr("Technical details"), technical.join("<br/>"));
            // Equal bodies can contain both valid and invalid instances. Grey the
            // affected instance's details without adding a redundant status row.
            if (!instanceValid) detail = greyInvalidSkillText(detail);
            details[group] << detail;
        }
        // Death/legacy descriptions have no runtime instance and must not fabricate one.
        if (bodies.isEmpty()) {
            if (!getSkillInstanceIds(skillName).isEmpty())
                continue; // Runtime instances exist but none may be shown.
            bodies << skill->getDescription(this);
            details.append(QStringList());
            groupValid.append(skillValid);
        }
        const QString oracle = skill->getOracleText(this);
        // Dead seats keep stale marks; their skills have no live state.
        QStringList state = isDead() ? QStringList() : descriptionSkillState(this, skill);
        // Remaining uses only when one counter covers the skill; several
        // instances keep their own rows in the details below.
        if (countedUsage.size() == 1) {
            const QVariantMap &usage = countedUsage.first();
            state << tr("%1: %2 left").arg(descriptionUsageScope(usage))
                .arg(qMax(0, usage.value("limit").toInt() - usage.value("used").toInt()));
        }
        const QString stateLine = descriptionStateLine(state);
        for (int group = 0; group < bodies.size(); ++group) {
            // Include the skill name. Leaving it outside the grey span made an
            // invalid skill look active, and nested type colours did the same
            // to the body.
            QString line = QString("<b>%1</b>：%2%3")
                .arg(Sanguosha->translate(skillName), group == 0 ? stateLine : QString(), bodies.at(group));
            if (!groupValid.at(group))
                line = greyInvalidSkillText(line);
            description += line + "<br/>";
            if (!oracle.isEmpty())
                description += QString("<font color=\"#bab8ba\">%1</font><br/>").arg(oracle);
            if (!details.at(group).isEmpty())
                description += details.at(group).join("<br/>") + "<br/>";
            description += "<br/>";
        }
		QString desc = skill->getWakedSkills();
		if(desc.isEmpty()) continue;
		relateds << desc.split(",");
    }
	while(relateds.length()>0){
		QString sn = relateds.first();
		relateds.removeAll(sn);
		if(hasSkill(sn, true)) continue;
		const Skill *sk = Sanguosha->getSkill(sn);
		if (sk&&sk->isVisible()) {
			QString oracle = sk->getOracleText(this);
			if (!oracle.isEmpty()) {
				description += QString("<font color=\"#01A5AF\"><b>%1</b>：%2</font><br/><font color=\"#bab8ba\">%3</font><br/><br/>").arg(Sanguosha->translate(sn)).arg(sk->getDescription(this)).arg(oracle);
			} else {
				description += QString("<font color=\"#01A5AF\"><b>%1</b>：%2</font><br/><br/>").arg(Sanguosha->translate(sn)).arg(sk->getDescription(this));
			}
		}
	}
    QStringList effects;
    for (const QVariant &effect : m_skillDescriptionEffects) {
        if (viewer == this || effect.toMap().value("public").toBool())
            effects << descriptionEffect(this, effect.toMap());
    }
    if (!effects.isEmpty()) {
        description += "<b>" + tr("Current effects") + "</b><br/>";
        description += effects.join("<br/><br/>") + "<br/><br/>";
    }
    if (description.isEmpty()) description = tr("No skills");
	else description.replace("\n", "<br/>");
    return description;
}

bool Player::isProhibited(const Player *to, const Card *card, const QList<const Player *> &others) const
{
    return Sanguosha->isProhibited(this, to, card, others);
}

bool Player::isPindianProhibited(const Player *to) const
{
    return Sanguosha->isPindianProhibited(this, to);
}

bool Player::canSlashWithoutCrossbow(const Card *slash) const
{
	if(!slash){
		Slash *newslash = new Slash(Card::NoSuit, 0);
		newslash->addSubcards(getEquips(0));
		newslash->deleteLater();
		slash = newslash;
	}
    int slash_count = getSlashCount();
    foreach(const Player *p, getAliveSiblings()){
        if (slash_count<=Sanguosha->correctCardTarget(TargetModSkill::Residue,this,slash,p))
            return true;
    }
    return false;
}

void Player::setCardLimitation(const QString &limit_list, const QString &pattern, const QString &reason, bool single_turn)
{
    const auto previousLimitations = card_limitation;
    const auto previousReasons = card_limitation_reasons;
    QString _pattern = pattern;
    if (!pattern.contains("$"))
        _pattern.append(single_turn ? "$1" : "$0");
    foreach(QString limit, limit_list.split(",")) {
        Card::HandlingMethod method = Sanguosha->getCardHandlingMethod(limit);
        card_limitation[method] << _pattern;
        if (!reason.isEmpty())
            card_limitation_reasons[method][_pattern] = reason;
    }
    if (card_limitation != previousLimitations || card_limitation_reasons != previousReasons)
        emit card_limitation_changed();
}

void Player::removeCardLimitation(const QString &limit_list, const QString &pattern, const QString &reason)
{
    const auto previousLimitations = card_limitation;
    const auto previousReasons = card_limitation_reasons;
    QString _pattern = pattern;
    if (!pattern.contains("$"))
        _pattern.append("$0");
    foreach(QString limit, limit_list.split(",")) {
        Card::HandlingMethod method = Sanguosha->getCardHandlingMethod(limit);
        card_limitation[method].removeOne(_pattern);
        if (reason.isEmpty())
            card_limitation_reasons[method].remove(_pattern);
        else if (card_limitation_reasons[method].value(_pattern) == reason)
            card_limitation_reasons[method].remove(_pattern);
        if (card_limitation[method].isEmpty())
            card_limitation.remove(method);
        if (card_limitation_reasons[method].isEmpty())
            card_limitation_reasons.remove(method);
    }
    if (card_limitation != previousLimitations || card_limitation_reasons != previousReasons)
        emit card_limitation_changed();
}

void Player::removeCardLimitationByReason(const QString &reason)
{
    if (reason.isEmpty()) return;
    const auto previousLimitations = card_limitation;
    const auto previousReasons = card_limitation_reasons;
    foreach(Card::HandlingMethod method, card_limitation_reasons.keys()) {
        QStringList patternsToRemove;
        foreach(QString pattern, card_limitation_reasons[method].keys()) {
            if (card_limitation_reasons[method][pattern] == reason)
                patternsToRemove << pattern;
        }
        foreach(QString pattern, patternsToRemove) {
            card_limitation[method].removeOne(pattern);
            card_limitation_reasons[method].remove(pattern);
        }
        if (card_limitation[method].isEmpty())
            card_limitation.remove(method);
        if (card_limitation_reasons[method].isEmpty())
            card_limitation_reasons.remove(method);
    }
    if (card_limitation != previousLimitations || card_limitation_reasons != previousReasons)
        emit card_limitation_changed();
}

void Player::clearCardLimitation(bool single_turn)
{
    const auto previousLimitations = card_limitation;
    const auto previousReasons = card_limitation_reasons;
    foreach(Card::HandlingMethod method, card_limitation.keys()){
        foreach(QString pattern, card_limitation[method]){
            if (!single_turn || pattern.endsWith("$1")){
                card_limitation[method].removeOne(pattern);
                card_limitation_reasons[method].remove(pattern);
                if(card_limitation[method].isEmpty())
                    card_limitation.remove(method);
                if(card_limitation_reasons[method].isEmpty())
                    card_limitation_reasons.remove(method);
            }
        }
    }
    if (card_limitation != previousLimitations || card_limitation_reasons != previousReasons)
        emit card_limitation_changed();
}

QStringList Player::getCardLimitationReasons(Card::HandlingMethod method) const
{
    return card_limitation_reasons.value(method).values();
}

bool Player::isCardLimited(const Card *card, Card::HandlingMethod method, bool isHandcard) const
{
    if (method == Card::MethodNone) return false;
    if (card->inherits("SkillCard") && method == card->getHandlingMethod()){
        QStringList patterns = card_limitation.value(method);
        if (!patterns.isEmpty()) {
            for (QString &pattern : patterns) {
                pattern.chop(2);
                if (isHandcard) pattern.replace("hand", ".");
            }
            foreach(int card_id, card->getSubcards()){
                const Card *c = Sanguosha->getCard(card_id);
                foreach(const QString &pattern, patterns){
                    if (Sanguosha->matchExpPattern(pattern,this, c)) return true;
                }
            }
        }
    } else {
        if(method==Card::MethodUse&&card->inherits("Peach")&&getMark("Global_PreventPeach")>0)
			return true;
		foreach(QString pattern, card_limitation[method]){
			pattern.chop(2);
            if (isHandcard) pattern.replace("hand", ".");
            if (Sanguosha->matchExpPattern(pattern,this, card)) return true;
        }
    }

    if (inherits("ClientPlayer")) {
        QString cache_key = QString("%1|%2|%3")
            .arg(card->toString())
            .arg(static_cast<int>(method))
            .arg(isHandcard ? 1 : 0);
        QVariantMap cache = property("client_card_limited_cache").toMap();

        SafeLuaMutex &lua_mutex = Sanguosha->getLuaMutex();
        if (lua_mutex.tryLock(0)) {
            bool limited_by_engine = Sanguosha->isCardLimited(this, card, method, isHandcard) != nullptr;
            lua_mutex.unlock();

            cache.insert(cache_key, limited_by_engine);
            const_cast<Player *>(this)->setProperty("client_card_limited_cache", cache);
            return limited_by_engine;
        }

        if (cache.contains(cache_key))
            return cache.value(cache_key).toBool();

        // Fallback: local card_limitation checks above already ran; return not-limited to keep UI responsive.
        return false;
    }

    return Sanguosha->isCardLimited(this, card, method, isHandcard)!=nullptr;
}

void Player::addQinggangTag(const Card *card)
{
    QStringList qinggang = getTag("Qinggang").toStringList();
    qinggang.append(card->toString());
    setTag("Qinggang", QVariant(qinggang));
	addEquipsNullified("Armor");
}

void Player::removeQinggangTag(const Card *card)
{
    QStringList qinggang = getTag("Qinggang").toStringList();
	foreach(QString qg, qinggang){
		if(qg==card->toString()){
			qinggang.removeOne(qg);
			removeEquipsNullified("Armor");
			setTag("Qinggang", QVariant(qinggang));
		}
	}
}

void Player::copyFrom(Player *p)
{
    marks = QMap<QString, int>(p->marks);
    ++m_markGeneration;
    invalidatePositiveMarks();
    piles = QMap<QString, QList<int> >(p->piles);
    general_piles = QMap<QString, QStringList>(p->general_piles);
    general_pile_open = QMap<QString, QStringList>(p->general_pile_open);
    m_skillInstances = p->m_skillInstances;
    m_nextSkillInstanceIds = p->m_nextSkillInstanceIds;
    SkillSet::bump(this);
    m_lordShareGeneration = 0;
    acquired_skills = QStringList(p->acquired_skills);
    flags = QSet<QString>(p->flags);
    // A copy can also replace the iteration order of an equal set.
    g_flagGeneration.fetch_add(1, std::memory_order_relaxed);
    history = QHash<QString, int>(p->history);
    m_gender = p->m_gender;

    hp = p->hp;
    max_hp = p->max_hp;
    kingdom = p->kingdom;
    if (role != p->role) {
        role = p->role;
        g_controlStateGeneration.fetch_add(1, std::memory_order_relaxed);
    }
    if (seat != p->seat) {
        seat = p->seat;
        g_seatGeneration.fetch_add(1, std::memory_order_relaxed);
    }
    if (alive != p->alive) {
        alive = p->alive;
        g_lifeGeneration.fetch_add(1, std::memory_order_relaxed);
    }

    phase = p->phase;/*
    weapon = p->weapon;
    armor = p->armor;
    defensive_horse = p->defensive_horse;
    offensive_horse = p->offensive_horse;
    treasure = p->treasure;*/
    equip_area = p->equip_area;
    equips = p->equips;
    face_up = p->face_up;
    chained = p->chained;
    judging_area = QList<const Card*>(p->judging_area);
    fixed_distance = QMultiHash<const Player *, int>(p->fixed_distance);
    card_limitation = QMap<Card::HandlingMethod, QStringList>(p->card_limitation);

    globalCardLifetimeManager().releaseVariantTags(this);
    tag.clear();
    invalidateTagPresence();
    for (auto it = p->tag.cbegin(); it != p->tag.cend(); ++it)
        setTag(it.key(), it.value());
}

QList<const Player *> Player::getSiblings(bool include_self) const
{
    QList<const Player *> siblings;
    if (parent()){
        // Players are always direct children of their Room/Client. The Room also
        // parents many other objects, so scanning its children on every rule query
        // is costly in large rooms; reuse the list until a Player is created or
        // destroyed or the parent's children change.
        struct CachedSiblings {
            quint64 generation = 0;
            qsizetype childCount = -1;
            QList<const Player *> players;
        };
        static thread_local QHash<const QObject *, CachedSiblings> cache;
        const QObject *owner = parent();
        const quint64 generation = g_playerGeneration.load(std::memory_order_acquire);
        const qsizetype childCount = owner->children().size();
        auto it = cache.find(owner);
        if (it == cache.end()) {
            if (cache.size() > 32) cache.clear();
            it = cache.insert(owner, CachedSiblings());
        }
        if (it->generation != generation || it->childCount != childCount) {
            it->players = owner->findChildren<const Player *>(QString(), Qt::FindDirectChildrenOnly);
            it->generation = generation;
            it->childCount = childCount;
        }
        siblings = it->players;
        if (include_self) return siblings;
		siblings.removeOne(this);
    }
    return siblings;
}

QList<const Player *> Player::getAliveSiblings(bool include_self) const
{
    // Keep the QObject child order used by correction skills, independent of
    // the room's turn order. Snapshot the living set before any callback runs.
    static thread_local QList<const Player *> source, living;
    static thread_local quint64 life = 0;
    const auto siblings = getSiblings(true);
    const quint64 generation = lifeGeneration();
    if (generation != life || !source.isSharedWith(siblings) || source.size() != siblings.size()) {
        source = siblings;
        living = siblings;
        const auto dead = [](const Player *p) { return !p->isAlive(); };
        if (std::any_of(siblings.cbegin(), siblings.cend(), dead))
            living.erase(std::remove_if(living.begin(), living.end(), dead), living.end());
        life = generation;
    }
    if (include_self) return living;
    auto others = living;
    others.removeOne(this);
    return others;
}

bool Player::isNostalGeneral(const Player *p, const QString &general_name)
{
    static QStringList nostalMark;
    if (nostalMark.isEmpty())
        nostalMark << "nos_" << "tw_";
    foreach(QString s, nostalMark){
        QString nostalName = s + general_name;
        if (p->getGeneralName().contains(nostalName) || p->getGeneral2Name().contains(nostalName))
            return true;
    }

    return false;
}

bool Player::hasEquipArea(int i) const
{
    if (i == 0) return hasWeaponArea();
    else if (i == 1) return hasArmorArea();
    else if (i == 2) return hasDefensiveHorseArea();
    else if (i == 3) return hasOffensiveHorseArea();
    else if (i == 4) return hasTreasureArea();
    return false;
}

bool Player::hasEquipArea() const
{
    foreach(int i, equip_area){
		if(hasEquipArea(i))
			return true;
	}
	return false;
}

bool Player::hasWeaponArea() const
{
    return equip_area.contains(0)&&weapon_area;
}

void Player::setWeaponArea(bool flag)
{
	setEquipArea(0,flag);
}

bool Player::hasArmorArea() const
{
    return equip_area.contains(1)&&armor_area;
}

void Player::setArmorArea(bool flag)
{
	setEquipArea(1,flag);
}

bool Player::hasDefensiveHorseArea() const
{
    return equip_area.contains(2)&&defensive_horse_area;
}

void Player::setDefensiveHorseArea(bool flag)
{
	setEquipArea(2,flag);
}

bool Player::hasOffensiveHorseArea() const
{
    return equip_area.contains(3)&&offensive_horse_area;
}

void Player::setOffensiveHorseArea(bool flag)
{
	setEquipArea(3,flag);
}

bool Player::hasTreasureArea() const
{
    return equip_area.contains(4)&&treasure_area;
}

void Player::setTreasureArea(bool flag)
{
	setEquipArea(4,flag);
}

void Player::setEquipArea(int i, bool flag)
{
    const int previousCount = equip_area.count(i);
    if (flag){
		if (!equip_area.contains(i)) equip_area << i;
	}else equip_area.removeOne(i);
    weapon_area = equip_area.contains(0);
    armor_area = equip_area.contains(1);
    defensive_horse_area = equip_area.contains(2);
    offensive_horse_area = equip_area.contains(3);
    treasure_area = equip_area.contains(4);
    if (equip_area.count(i) != previousCount)
        emit gameplay_property_changed();
}

void Player::setEquipAreaCount(int i, int count)
{
    if (i < 0 || i > 4)
        return;

    const int previousCount = equip_area.count(i);
    count = qMax(0, count);

    while (equip_area.removeOne(i)) {
    }

    for (int n = 0; n < count; ++n)
        equip_area << i;

    weapon_area = equip_area.contains(0);
    armor_area = equip_area.contains(1);
    defensive_horse_area = equip_area.contains(2);
    offensive_horse_area = equip_area.contains(3);
    treasure_area = equip_area.contains(4);
    if (count != previousCount)
        emit gameplay_property_changed();
}

void Player::addEquipArea(int i)
{
    equip_area << i;
    switch (i) {
        case 0: weapon_area = true; break;
        case 1: armor_area = true; break;
        case 2: defensive_horse_area = true; break;
        case 3: offensive_horse_area = true; break;
        case 4: treasure_area = true; break;
    }
    emit gameplay_property_changed();
}

int Player::getEquipArea(int i) const
{
    int n = 0;
	foreach(int ea, equip_area){
		if (i<0||ea==i) n++;
	}
	return n;
}

bool Player::hasJudgeArea() const
{
    return hasjudgearea;
}

void Player::setJudgeArea(bool flag)
{
    if (hasjudgearea == flag)
        return;
    this->hasjudgearea = flag;
    emit gameplay_property_changed();
}

bool Player::canPindian(const Player *target, bool except_self) const
{
    if (isKongcheng()) return false;
    if(target){
		if (except_self && this == target) return false;
		if (target->isKongcheng()) return false;
		return !isPindianProhibited(target);
	}else{
		foreach(const Player *p, getAliveSiblings(!except_self)){
			if (canPindian(p))
				return true;
		}
	}
    return false;
}
/*
bool Player::canPindian(bool except_self) const
{
    if (isDead() || isKongcheng()) return false;
    foreach(const Player *p, getAliveSiblings(!except_self)){
        if (canPindian(p, except_self))
            return true;
    }
    return false;
}*/

bool Player::canBePindianed(bool except_self) const
{
    if (isKongcheng()) return false;
    foreach(const Player *p, getAliveSiblings(!except_self)){
        if (p->canPindian(this))
            return true;
    }
    return false;
}

bool Player::isYourFriend(const Player *fri) const
{
    if (role=="renegade"||fri->getRole()=="renegade") return this == fri;
    if (role.isEmpty()||fri->getRole().isEmpty()) return false;
    return fri->getRole().startsWith(role.at(0));
}

int Player::getChangeSkillState(const QString &skill_name) const
{
    QString str = "ChangeSkill_" + skill_name + "_State";
    int n = property(str.toStdString().c_str()).toInt();
    if (n <= 0) n = 1;
    return n;
}

bool Player::hasCard(const Card *card) const
{
    return card && hasCard(card->getEffectiveId());
}

bool Player::hasCard(int id) const
{
    return hasHandCardId(id) || hasEquipId(id);
}

bool Player::hasHandCardId(int id) const
{
    // Use the same visible hand and physical IDs as handCards(), without
    // materializing every ID to answer one membership question.
    const auto hand = getHandcards();
    return std::any_of(hand.cbegin(), hand.cend(), [id](const Card *card) {
        return card->getId() == id;
    });
}

bool Player::hasEquipId(int id) const
{
    return std::any_of(equips.cbegin(), equips.cend(), [id](const WrappedCard *card) {
        return card->getId() == id;
    });
}

QList<int> Player::handCards() const
{
    QList<int> cardIds;
    foreach(const Card *card, getHandcards())
        cardIds << card->getId();
    return cardIds;
}

QList<int> Player::getdrawPile() const
{
    QObject *room = Sanguosha->currentRoomObject();
	if(room){
		Room *serverRoom = qobject_cast<Room *>(room);
		if(serverRoom) return serverRoom->getDrawPile();
	}
	return QList<int>();//ListS2I(property("PlayerWantToGetDrawPile").toString().split("+"));
}

QList<int> Player::getdiscardPile() const
{
    QObject *room = Sanguosha->currentRoomObject();
	if(room){
		Room *serverRoom = qobject_cast<Room *>(room);
		if(serverRoom) return serverRoom->getDiscardPile();
	}
	return QList<int>();// ListS2I(property("PlayerWantToGetDiscardPile").toString().split("+"));
}

QString Player::getDeathReason() const
{
    return property("My_Death_Reason").toString();
}

bool Player::isJieGeneral() const
{
    if (getGeneralName().startsWith("tenyear_") || getGeneral2Name().startsWith("tenyear_"))
        return true;
    if (getGeneralName().startsWith("ol_") || getGeneral2Name().startsWith("ol_"))
        return true;
    if (getGeneralName().startsWith("second_ol_") || getGeneral2Name().startsWith("second_ol_"))
        return true;
    if (getGeneralName().startsWith("mobile_") || getGeneral2Name().startsWith("mobile_"))
        return true;/*
    QString translate, translate2;
    if (translate.startsWith("界") || translate2.startsWith("界")) return true;
    if (translate.startsWith("OL界") || translate2.startsWith("OL界")) return true;
    if (translate.startsWith("手杀界") || translate2.startsWith("手杀界")) return true;
    if ((translate.startsWith("界") && translate.endsWith("-手杀")) ||
            (translate2.startsWith("界") && translate2.endsWith("-手杀"))) return true;*/
    return false;
}

bool Player::isJieGeneral(const QString &name, const QString &except_name) const
{
    if (!isJieGeneral()) return false;

    if (except_name != ""){
        if (getGeneralName().contains(except_name) || getGeneral2Name().contains(except_name))
            return false;
    }

    if (name == "") return true;

    if (getGeneralName().contains(name) || getGeneral2Name().contains(name)) return true;
    return false;
}

bool Player::hasHideSkill(int general) const
{
    if (general == 1 && getGeneral())
        return getGeneral()->hasHideSkill();
    else if (general == 2 && getGeneral2())
        return getGeneral2()->hasHideSkill();
    return false;
}

bool Player::inYinniState() const
{
    return !property("yinni_general").toString().isEmpty() || !property("yinni_general2").toString().isEmpty();
}

bool Player::canSeeHandcard(const Player *player) const
{
    if (this == player || (ServerInfo.GameMode == "04_2v2" && isYourFriend(player))) return true;
    // These grants require positive marks, including named suffixes.
    const auto granted = [](const QMap<QString, int> &values, const QString &prefix) {
        for (auto it = values.lowerBound(prefix); it != values.cend() && it.key().startsWith(prefix); ++it)
            if (it.value() > 0) return true;
        return false;
    };
    if (granted(player->marks, QStringLiteral("HandcardVisible_ALL"))) return true;
    // Most viewers have no per-seat grant. Test the range before fetching a
    // name and constructing a different search key for every seat.
    const QString prefix = QStringLiteral("HandcardVisible_");
    const auto first = marks.lowerBound(prefix);
    if (first == marks.cend() || !first.key().startsWith(prefix)) return false;
    return granted(marks, prefix + player->objectName());
}

QString Player::getLogName() const
{
	QString general_name = Sanguosha->translate(getGeneralName());
	if (getGeneral2()) general_name += "/"+Sanguosha->translate(getGeneral2Name());
	if (getGeneralName() == "anjiang")
		general_name += QString("[%1]").arg(getSeat());
	return general_name;
}

void Player::removeCard(int id, Place place)
{
    // Unknown client cards have no physical Card instance to remove.
    if (id < 0) return;
    switch (place){
    case PlaceHand: {
		const int before = handcards.size();
		foreach(const Card *h, handcards){
			if(h && h->getId()==id)
				handcards.removeOne(h);
		}
        if (before != handcards.size())
            numericStateCommitted("hand_remove", hp, max_hp, before);
        break;
    }case PlaceEquip: {
        if (const Card *card = Sanguosha->getCard(id)) removeEquip(card);
        break;
    }case PlaceDelayedTrick: {
        if (const Card *card = Sanguosha->getCard(id)) removeDelayedTrick(card);
        break;
    }case PlaceSpecial: {
		foreach(QString pile_name, piles.keys()){
			if (piles[pile_name].contains(id)){
				piles[pile_name].removeAll(id);
				if(piles[pile_name].isEmpty())
					piles.remove(pile_name);
			}
		}
        break;
    }default:
        return;
    }
    emit gameplay_property_changed();
}

QList<const Card *> Player::getHandcards() const
{
    return handcards;
}

void Player::addCard(int id, Place place)
{
    // Keep the shared physical-card collections free of hidden/unresolved cards.
    if (id < 0) return;
    const Card *card = Sanguosha->getCard(id);
    if (card == nullptr) return;
    switch (place){
    case PlaceHand: {
		foreach(const Card *h, handcards){
			if(h && h->getId()==id)
				return;
		}
        handcards << card;
        numericStateCommitted("hand_add", hp, max_hp, handcards.size() - 1);
        break;
    }case PlaceEquip: {
        setEquip(card);
        break;
    }case PlaceDelayedTrick: {
        addDelayedTrick(card);
        break;
    }default:
        return;
    }
    emit gameplay_property_changed();
}

bool Player::isLastHandCard(const Card *card, bool contain) const
{
	QList<int> hids = handCards();
	if(card->isVirtualCard()){
		QList<int> ids = card->getSubcards();
		if(ids.length()>0){
			if (contain){
				foreach(int id, hids){
					if (!ids.contains(id))
						return false;
				}
				return true;
			} else if(ids.length()>=hids.length()){
				foreach(int id, ids){
					if (!hids.contains(id))
						return false;
				}
				return true;
			}
		}
	}
    return hids.length()==1&&hids.contains(card->getEffectiveId());
}

bool Player::hasTurn() const
{
    return findCurrentSeat(this, true, [](const Player *) { return true; }) != nullptr;
}

const Player *Player::firstCurrentSibling(const Skill *requiredSkill) const
{
    return findCurrentSeat(this, false, [requiredSkill](const Player *sibling) {
        return !requiredSkill || sibling->hasSkill(requiredSkill->objectName());
    });
}

int Player::getHandcardNum() const
{
    return handcards.length();
}

int Player::getRandomHandCardId() const
{
    const Card *c = getRandomHandCard();
	if (c) return c->getEffectiveId();
	return -1;
}

const Card *Player::getRandomHandCard() const
{
	if (handcards.isEmpty()) return nullptr;
    return handcards.at(qsanRandomBounded(handcards.length()));
}

void Player::drawCard(const Card *card)
{
    handcards << card;
    numericStateCommitted("hand_draw", hp, max_hp, handcards.size() - 1);
}

void Player::sortHandCards(const QString &hands)
{
    sortHandCards(ListS2I(hands.split("+")));
}

void Player::sortHandCards(QList<int>hands)
{
    if(hands.length()!=handcards.length()) return;
	handcards.clear();
	foreach(int id, hands)
		handcards << Sanguosha->getCard(id);
}

void Player::setSkillDescriptionSwap(const QString &skill_name, const QString &key, const QString &value, int instanceId)
{
    QString storageKey = skill_name;
    if (instanceId > 0)
        storageKey = QString("%1#%2").arg(skill_name).arg(instanceId);

    QHash<QString, QString> swap = description_s2k2v[storageKey];
	QString _value;
	if(value.contains("+")){
		foreach (QString v, value.split("+"))
			_value.append(Sanguosha->translate(v));
	}else
		_value = Sanguosha->translate(value);
	swap[key] = _value;
	description_s2k2v[storageKey] = swap;
    emit skill_state_changed();
}

QHash<QString, QString> Player::getSkillDescriptionSwap(const QString &skill_name, int instanceId) const
{
    QString storageKey = skill_name;
    if (instanceId > 0)
        storageKey = QString("%1#%2").arg(skill_name).arg(instanceId);

    return description_s2k2v[storageKey];
}

const QMap<QString, QHash<QString, QString> > &Player::getAllSkillDescriptionSwaps() const
{
    return description_s2k2v;
}

void Player::setCardDescriptionSwap(const QString &card_name, const QString &key, const QString &value)
{
    QHash<QString, QString> swap = card_description_swaps[card_name];
    QString _value;
    if(value.contains("+")){
        foreach (QString v, value.split("+"))
            _value.append(Sanguosha->translate(v));
    }else
        _value = Sanguosha->translate(value);
    swap[key] = _value;
    card_description_swaps[card_name] = swap;
}

QHash<QString, QString> Player::getCardDescriptionSwap(const QString &card_name) const
{
    return card_description_swaps[card_name];
}

const QMap<QString, QHash<QString, QString> > &Player::getAllCardDescriptionSwaps() const
{
    return card_description_swaps;
}

namespace {
std::atomic_bool g_controllerTagEverSet{false};
}

bool Player::controllerTagEverSet()
{
    return g_controllerTagEverSet.load(std::memory_order_relaxed);
}

quint64 Player::controllerTagGeneration()
{
    return g_controllerTagGeneration.load(std::memory_order_relaxed);
}

void Player::setTag(const QString &key, const QVariant &value) {
    const bool controller = key == QLatin1String("Controller_Name");
    if (controller && !value.toString().isEmpty())
        g_controllerTagEverSet.store(true, std::memory_order_relaxed);
    QByteArray error;
    if (!globalCardLifetimeManager().retainVariantTag(this, key.toUtf8(), value, &error)) {
        qWarning("Player tag '%s' rejected: %s", qPrintable(key), error.constData());
        return;
    }
    const auto previous = tag.constFind(key);
    const bool present = previous != tag.cend() && previous->isValid();
    if (previous == tag.cend() ? !value.isValid() : previous.value() == value) return;
    const bool presenceChanged = present != value.isValid();
    tag[key] = value;
    if (controller) invalidateTagPresence();
    else if (presenceChanged) invalidateTagKey(key);
    emit gameplay_property_changed();
}

QVariant Player::getTag(const QString &key, const QVariant &defaultValue) const {
    return tag.value(key, defaultValue);
}

void Player::invalidateTagPresence(bool controllersReplaced)
{
    g_tagPresenceGeneration.fetch_add(1, std::memory_order_relaxed);
    // A bulk tag swap (including managed restore) can change the controller
    // without going through setTag. Ordinary unrelated tags keep this index.
    if (controllersReplaced) g_controllerTagGeneration.fetch_add(1, std::memory_order_relaxed);
}

quint64 Player::tagPrefixVersion(QChar initial)
{
    return g_tagPresenceGeneration.load(std::memory_order_relaxed)
        + tagInitialBucket(initial).load(std::memory_order_relaxed);
}

quint64 Player::tagPresenceVersion(const QString &key)
{
    return g_tagPresenceGeneration.load(std::memory_order_relaxed)
        + tagBucket(key).load(std::memory_order_relaxed);
}

bool Player::hasTagInRoom(const QString &key) const
{
    const auto seats = getSiblings(true);
    return seats.isEmpty() ? getTag(key).isValid() : hasTagInSeats(seats, key);
}

void Player::removeTag(const QString &key) {
    const bool controller = key == QLatin1String("Controller_Name");
    globalCardLifetimeManager().releaseVariantTag(this, key.toUtf8());
    if (tag.remove(key)) {
        if (controller) invalidateTagPresence();
        else invalidateTagKey(key);
        emit gameplay_property_changed();
    }
}

void Player::clearTags() {
    globalCardLifetimeManager().releaseVariantTags(this);
    if (tag.isEmpty()) return;
    tag.clear();
    invalidateTagPresence();
    emit gameplay_property_changed();
}

QString Player::yijiGiftCounts() const
{
    return getTag(QStringLiteral("YijiGiftCounts")).toString();
}

void Player::setYijiGiftCounts(const QString &counts)
{
    if (counts == yijiGiftCounts()) return;
    const QString key = QStringLiteral("YijiGiftCounts");
    // Keep this synchronized property in the player state captured by rewind.
    if (counts.isEmpty())
        removeTag(key);
    else
        setTag(key, counts);
    emit yijiGiftCountsChanged();
}

bool Player::setProperty(const char* name, const QVariant& value) {
    const QVariant before = property(name);
    const bool result = ThreadSafeHelper::setProperty(this, name, value);
    // Named gameplay properties already signal through their setters. Dynamic
    // properties can also feed Lua rules; distanceTo_* is derived presentation.
    if (metaObject()->indexOfProperty(name) < 0 && !QByteArray(name).startsWith("distanceTo_")
        && before != property(name)) emit gameplay_property_changed();
    return result;
}


/**
 * Checks whether a player meets the kingdom requirement for a lord skill.
 * @param player Player being checked.
 * @param targetKingdom Target kingdom code (for example, "qun", "wei", "shu").
 */
bool Player::hasLordSkillKingdom(const QString& targetKingdom, const Player *player) const {
    // 1. Check the player's own kingdom first; no property lookup is needed on a match.
    if (this->getKingdom() == targetKingdom) {
        return true;
    }

    // 2. Read the special property.
    const QString lordskill_kingdom = this->property("lordskill_kingdom").toString();
    
    // 3. If the property is empty after step 1 failed, return false.
    if (lordskill_kingdom.isEmpty()) {
        return false;
    }

    // 4. Check whether the property contains the target kingdom or "all".
    const QStringList kingdoms = lordskill_kingdom.split('+');
    if (player) {
        // If a target player is supplied, check whether that player also qualifies.
        if (kingdoms.contains(player->objectName())) {
            return true;
        }
    }
    return kingdoms.contains(targetKingdom) || kingdoms.contains("all");
}

bool Player::canRecover() const
{
    return isAlive() && isWounded() && !isRemoved() && getMark("command5_effect") == 0
        && !tag.value("CannotRecover").toBool();
}

bool Player::canTransform() const
{
    return Config.EnableHegemony && isAlive() && getActualGeneral2();
}

bool Player::cheakSkillLocation(const QString &skillName, bool head) const
{
    return head ? inHeadSkills(skillName) : inDeputySkills(skillName);
}

bool Player::cheakSkillLocation(const QString &skillName, const QVariant &shown) const
{
    if (!hasShownSkill(skillName)) return false;
    const QStringList skillSlots = shown.toStringList();
    return (skillSlots.contains("head") && hasShownGeneral() && inHeadSkills(skillName))
        || (skillSlots.contains("deputy") && hasShownGeneral2() && inDeputySkills(skillName));
}

QString Player::getHegemonyKingdom() const
{
    const QString chosen = tag.value("HegemonyKingdom").toString();
    if (!chosen.isEmpty()) return chosen;
    if (!actual_general1) return QString();
    if (actual_general2) {
        const QStringList kingdoms = actual_general1->compareKingdomsWith(actual_general2);
        if (!kingdoms.isEmpty()) return kingdoms.first();
    }
    return actual_general1->getKingdom();
}

void Player::setHegemonyKingdom(const QString &kingdom)
{
    tag["HegemonyKingdom"] = kingdom;
    invalidateTagPresence(false);
}

QString Player::getSeemingKingdom() const
{
    if (!HegemonyMode::enabled()) return getKingdom();
    return HegemonyMode::seemingKingdom(this);
}

bool Player::isFriendWith(const Player *player, bool considerAnjiang) const
{
    Q_ASSERT(player);
    if (this == player)
        return true;

    if (player == nullptr)
        return false;

    // Identity relationships do not depend on national-war reveal flags.
    if (!HegemonyMode::enabled())
        return isYourFriend(player);
    return HegemonyMode::isFriendWith(this, player, considerAnjiang);
}

bool Player::willBeFriendWith(const Player *player) const
{
    if (this == player)
        return true;
    if (player == nullptr)
        return false;
    if (isFriendWith(player))
        return true;
    if (HegemonyMode::enabled())
        return HegemonyMode::willBeFriendWith(this, player);
    if (!player->hasShownOneGeneral())
        return false;
    if (!hasShownGeneral()) {
        QString myRole = getRole();
        int i = 1;
        foreach (const Player *p, getSiblings()) {
            if (p->getRole() == myRole) {
                if (p->hasShownGeneral() && p->getRole() != "careerist")
                    ++i;
            }
        }
        if (i > (getSiblings().length() / 2))
            return false;
    }
    return role == player->role;
}

QList<const Player *> Player::getFormation() const
{
    QList<const Player *> teammates;
    teammates << this;
    int n = aliveCount(false);
    int num = n;
    for (int i = 1; i < n; ++i) {
        Player *target = getNextAlive(i);
        if (isFriendWith(target))
            teammates << target;
        else {
            num = i;
            break;
        }
    }

    n -= num;
    for (int i = 1; i < n; ++i) {
        Player *target = getLastAlive(i);
        if (isFriendWith(target))
            teammates << target;
        else
            break;
    }

    return teammates;
}

bool Player::hasShownOneGeneral() const
{
    return hasShownGeneral() || hasShownGeneral2();
}

bool Player::hasShownGeneral() const
{
    return general_showed;
}

bool Player::hasShownGeneral2() const
{
    return general2_showed;
}

bool Player::hasShownAllGenerals() const
{
    return general_showed && (!(actual_general2 ? actual_general2 : general2) || general2_showed);
}

bool Player::isHegemonyLord() const
{
    // Identity-mode lord generals must not become Hegemony lords by accident.
    const General *head = actual_general1 ? actual_general1 : (general_showed ? general : nullptr);
    return head && head->isLord()
        && (head->objectName().startsWith(QStringLiteral("lord_"))
            || head->objectName().startsWith(QStringLiteral("heg_lord_")));
}

int Player::getPlayerNumWithSameKingdom(const QString &reason, const QString &kingdom,
    MaxCardsType::MaxCardsCount type) const
{
    const QString target = kingdom.isEmpty() ? getSeemingKingdom() : kingdom;
    QList<const Player *> players = getAliveSiblings();
    if (isAlive()) players.prepend(this);
    int count = 0;
    for (const Player *player : players) {
        const QString faction = player->getSeemingKingdom();
        if (faction.isEmpty()) continue;
        if (faction == QLatin1String("careerist")) {
            if (target == QLatin1String("careerist")) count = 1;
        } else if (faction == target) {
            ++count;
        }
    }
    // Preserve legacy identity-room Hongfa prediction. New Hegemony counts
    // actual seats; PeaceSpell accounts for heavenly_army in its own hand limit.
    if (!Config.EnableHegemony && reason != QLatin1String("AI") && type == MaxCardsType::Max
        && target == QLatin1String("qun") && isAlive() && hasShownGeneral()
        && hasLordSkill(QStringLiteral("heg_hongfa")))
        count += getPile(QStringLiteral("heavenly_army")).size();
    return count;
}

QStringList Player::getBigKingdoms(const QString &reason, MaxCardsType::MaxCardsCount type) const
{
    QList<const Player *> players = getAliveSiblings();
    if (isAlive()) players.prepend(this);
    const Player *jadeSealOwner = nullptr;
    for (const Player *player : players) {
        if (player->hasShownOneGeneral() && player->hasTreasure(QStringLiteral("JadeSeal"))) {
            jadeSealOwner = player;
            break;
        }
    }
    if (jadeSealOwner) type = MaxCardsType::Max;
    QStringList biggest;
    int maximum = 1;
    QStringList factions = Sanguosha->getKingdoms();
    for (const Player *player : players) {
        const QString faction = player->getSeemingKingdom();
        if (faction.startsWith("careerist_") && !factions.contains(faction)) factions << faction;
    }
    for (const QString &kingdom : factions) {
        if (kingdom == QLatin1String("god")) continue;
        const int count = getPlayerNumWithSameKingdom(reason, kingdom, type);
        if (count <= 1 || count < maximum) continue;
        if (count > maximum) {
            biggest.clear();
            maximum = count;
        }
        biggest << kingdom;
    }
    if (jadeSealOwner) {
        biggest.clear();
        biggest << (jadeSealOwner->getRole() == QLatin1String("careerist")
            ? jadeSealOwner->objectName() : jadeSealOwner->getSeemingKingdom());
    }
    return biggest;
}

bool Player::canBeChainedBy(const Player *source) const
{
    if (isChained() || !hasArmorEffect(QStringLiteral("IronArmor"), source)) return true;
    const QStringList biggest = (source ? source : this)->getBigKingdoms(
        QStringLiteral("IronArmor"), MaxCardsType::Normal);
    if (biggest.isEmpty()) return true;
    if (!hasShownOneGeneral()) return false;
    return biggest.contains(getRole() == QLatin1String("careerist") ? objectName() : getSeemingKingdom());
}

void Player::setGeneralShowed(bool showed)
{
    if (general_showed == showed)
        return;
    general_showed = showed;
    emit gameplay_property_changed();
}

void Player::setGeneral2Showed(bool showed)
{
    if (general2_showed == showed)
        return;
    general2_showed = showed;
    emit gameplay_property_changed();
}

bool Player::canShowGeneral(const QString &position) const
{
    if (position == "h")
        return !hasShownGeneral() && disableShow(true).isEmpty();
    else if (position == "d")
        return (actual_general2 || getGeneral2()) && !hasShownGeneral2() && disableShow(false).isEmpty();
    return false;
}

QStringList Player::disableShow(bool head) const
{
    QStringList reasons;
    const QChar flag = head ? QLatin1Char('h') : QLatin1Char('d');
    for (const QString &entry : disable_show) {
        const int separator = entry.indexOf(QLatin1Char(','));
        if (separator > 0 && entry.left(separator).contains(flag))
            reasons << entry.mid(separator + 1);
    }
    return reasons;
}

void Player::setDisableShowReasons(const QStringList &reasons)
{
    if (disable_show == reasons) return;
    disable_show = reasons;
    emit gameplay_property_changed();
    emit skill_state_changed();
}

void Player::setDisableShow(const QString &flags, const QString &reason)
{
    // Add only missing slots so repeating h then hd still restricts the deputy.
    QString missing;
    if (flags.contains(QLatin1Char('h')) && !disableShow(true).contains(reason)) missing += QLatin1Char('h');
    if (flags.contains(QLatin1Char('d')) && !disableShow(false).contains(reason)) missing += QLatin1Char('d');
    if (missing.isEmpty()) return;
    QStringList reasons = disable_show;
    reasons << missing + QLatin1Char(',') + reason;
    setDisableShowReasons(reasons);
}

void Player::removeDisableShow(const QString &reason)
{
    QStringList reasons;
    for (const QString &entry : disable_show) {
        const int separator = entry.indexOf(QLatin1Char(','));
        if (separator < 0 || entry.mid(separator + 1) != reason) reasons << entry;
    }
    setDisableShowReasons(reasons);
}

bool Player::inHeadSkills(const QString &skill_name) const
{
    QString baseName;
    const int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    if (instanceId != 0) {
        const SkillInstance *instance = findSkillInstance(baseName, instanceId);
        return instance && instance->bindHead == 1;
    }
    const Skill *skill = Sanguosha->getSkill(skill_name);
    if (skill == nullptr) return false;
    
    if (skill->isAttachedLordSkill())
        return true;
    
    if (!skill->isVisible()) {
        const Skill *main_skill = Sanguosha->getMainSkill(skill_name);
        // An unregistered hidden skill is returned unchanged by getMainSkill; do not recurse on itself.
        if (main_skill != nullptr && main_skill != skill)
            return inHeadSkills(main_skill->objectName());
    }
    
    auto outerIt = m_skillInstances.find(baseName);
    if (outerIt == m_skillInstances.end()) return false;
    for (auto it = outerIt->constBegin(); it != outerIt->constEnd(); ++it) {
        if (it.value().bindHead == 1)
            return true;
    }
    return false;
}

bool Player::inDeputySkills(const QString &skill_name) const
{
    QString baseName;
    const int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    if (instanceId != 0) {
        const SkillInstance *instance = findSkillInstance(baseName, instanceId);
        return instance && instance->bindHead == 2;
    }
    if (general2 == nullptr) return false;
    
    const Skill *skill = Sanguosha->getSkill(skill_name);
    if (skill == nullptr) return false;
    
    if (!skill->isVisible()) {
        const Skill *main_skill = Sanguosha->getMainSkill(skill_name);
        // Likewise, delegate only when resolution found a different main skill.
        if (main_skill != nullptr && main_skill != skill)
            return inDeputySkills(main_skill->objectName());
    }
    
    auto outerIt = m_skillInstances.find(baseName);
    if (outerIt == m_skillInstances.end()) return false;
    for (auto it = outerIt->constBegin(); it != outerIt->constEnd(); ++it) {
        if (it.value().bindHead == 2)
            return true;
    }
    return false;
}

bool Player::canPreshowSkill(const QString &name) const
{
    QString baseName;
    int id = SkillInstanceUtils::parseName(name, baseName);
    if (id <= 0) {
        const QList<int> ids = getSkillInstanceIds(baseName);
        if (ids.size() != 1) return false;
        id = ids.first();
    }
    const SkillInstance *instance = findSkillInstance(baseName, id);
    const Skill *skill = Sanguosha->getSkill(baseName);
    if (!isAlive() || !instance || instance->source != SourceInnate
        || !skill || !skill->isVisible() || !skill->canPreshow()) return false;
    if (!HegemonyMode::innateGeneralConcealed(this, instance->bindHead)) return false;
    return canShowGeneral(instance->bindHead == 1 ? "h" : "d");
}

void Player::setSkillPreshowed(const QString &name, bool preshowed)
{
    QString baseName;
    int id = SkillInstanceUtils::parseName(name, baseName);
    if (id <= 0) {
        const QList<int> ids = getSkillInstanceIds(baseName);
        // Bare names are safe only when they identify one source.
        if (ids.size() != 1) return;
        id = ids.first();
    }
    const SkillInstance *instance = findSkillInstance(baseName, id);
    if (!instance || instance->source != SourceInnate) return;
    const QString key = SkillInstanceUtils::formatName(baseName, id);
    {
        QMutexLocker locker(&m_preshowMutex);
        if (m_preshowedSkillInstances.contains(key) == preshowed) return;
        if (preshowed) m_preshowedSkillInstances.insert(key);
        else m_preshowedSkillInstances.remove(key);
    }
    emit skill_state_changed();
}

void Player::setSkillsPreshowed(const QString &flag, bool preshowed)
{
    for (const SkillInstance &instance : getSkillInstances()) {
        const Skill *skill = Sanguosha->getSkill(instance.skillName);
        if (instance.source != SourceInnate || !skill || !skill->canPreshow()) continue;
        if ((instance.bindHead == 1 && flag.contains('h'))
            || (instance.bindHead == 2 && flag.contains('d')))
            setSkillPreshowed(SkillInstanceUtils::formatName(instance.skillName, instance.instanceID), preshowed);
    }
}

QSet<QString> Player::getPreshowedSkillInstances() const
{
    QMutexLocker locker(&m_preshowMutex);
    return m_preshowedSkillInstances;
}

bool Player::replacePreshowedSkillInstances(const QSet<QString> &instances)
{
    QSet<QString> normalized;
    for (const QString &key : instances) {
        QString baseName;
        const int instanceId = SkillInstanceUtils::parseName(key, baseName);
        if (instanceId <= 0
            || SkillInstanceUtils::formatName(baseName, instanceId) != key)
            continue;
        const SkillInstance *instance = findSkillInstance(baseName, instanceId);
        if (instance == nullptr || instance->source != SourceInnate)
            continue;
        normalized.insert(key);
    }

    QMutexLocker locker(&m_preshowMutex);
    if (m_preshowedSkillInstances == normalized)
        return false;
    m_preshowedSkillInstances = normalized;
    locker.unlock();
    // A snapshot is one state mutation even when several instance keys change.
    emit skill_state_changed();
    return true;
}

bool Player::hasPreshowedSkill(const QString &name) const
{
    QString baseName;
    const int id = SkillInstanceUtils::parseName(name, baseName);
    const Skill *skill = Sanguosha->getSkill(baseName);
    if (!skill) return false;
    QMutexLocker locker(&m_preshowMutex);
    for (int candidateId : getSkillInstanceIds(baseName)) {
        if (id > 0 && candidateId != id) continue;
        const SkillInstance *instance = findSkillInstance(baseName, candidateId);
        if (!instance || instance->source != SourceInnate) continue;
        if (HegemonyMode::innateGeneralShown(this, instance->bindHead)
            || !skill->canPreshow()
            || m_preshowedSkillInstances.contains(SkillInstanceUtils::formatName(baseName, candidateId)))
            return true;
    }
    return false;
}

bool Player::hasPreshowedSkill(const Skill *skill) const
{
    return skill && hasPreshowedSkill(skill->objectName());
}

bool Player::hasShownSkill(const QString &skill_name) const
{
    if (!HegemonyMode::enabled())
        return hasSkill(skill_name);
    return HegemonyMode::hasShownSkill(this, skill_name);
}

bool Player::hasShownSkill(const Skill *skill) const
{
    return hasShownSkill(skill->objectName());
}

bool Player::isHidden(bool head_general) const
{
    if (head_general ? general_showed : general2_showed)
        return false;
    
    bool hasToggle = false;
    for (const SkillInstance &instance : getSkillInstances()) {
        if (instance.source != SourceInnate || instance.bindHead != (head_general ? 1 : 2)) continue;
        const Skill *skill = Sanguosha->getSkill(instance.skillName);
        if (!skill || !skill->canPreshow()) continue;
        hasToggle = true;
        if (hasPreshowedSkill(SkillInstanceUtils::formatName(instance.skillName, instance.instanceID))) return false;
    }
    return hasToggle;
}

QList<int> Player::getShownHandcards() const
{
    return shown_handcards;
}

void Player::setShownHandcards(QList<int> &ids)
{
    shown_handcards = ids;
    emit showncards_changed();
}

bool Player::isShownHandcard(int id) const
{
    if (shown_handcards.isEmpty() || id < 0)
        return false;
    return shown_handcards.contains(id);
}

QList<int> Player::getBrokenEquips() const
{
    return broken_equips;
}

void Player::setBrokenEquips(QList<int> &ids)
{
    broken_equips = ids;
    emit brokenEquips_changed();
}

bool Player::isBrokenEquip(int id) const
{
    if (broken_equips.isEmpty() || id < 0)
        return false;
    return broken_equips.contains(id);
}

bool Player::isAbnormal() const
{
    return chained || !shown_handcards.isEmpty() || !broken_equips.isEmpty();
}
