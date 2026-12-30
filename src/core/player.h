#ifndef _PLAYER_H
#define _PLAYER_H

#include "general.h"
#include "card.h"
#include "skill-instance-types.h"
#include <QMutex>
#include <functional>
//#include "wrapped-card.h"

class EquipCard;
class Weapon;
class Horse;
class DelayedTrick;
class WrappedCard;
class ViewAsEquipSkill;
class Player;

struct EffectiveEquip
{
    int cardId = -1;
    const Player *areaOwner = nullptr;
    const Player *beneficiary = nullptr;
};

namespace MaxCardsType {
    enum MaxCardsCount { Max = 1, Normal = 0, Min = -1 };
}

class Player : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString screenname READ screenName WRITE setScreenName)
    Q_PROPERTY(int hp READ getHp WRITE setHp)
    Q_PROPERTY(int maxhp READ getMaxHp WRITE setMaxHp)
    Q_PROPERTY(QString kingdom READ getKingdom WRITE setKingdom)
    Q_PROPERTY(QString hegemony_kingdom READ getHegemonyKingdom WRITE setHegemonyKingdom)
    Q_PROPERTY(QString role READ getRole WRITE setRole)
    Q_PROPERTY(QString general READ getGeneralName WRITE setGeneralName)
    Q_PROPERTY(QString general2 READ getGeneral2Name WRITE setGeneral2Name)
    Q_PROPERTY(QString state READ getState WRITE setState)
    Q_PROPERTY(int handcard_num READ getHandcardNum)
    Q_PROPERTY(int seat READ getSeat WRITE setSeat)
    Q_PROPERTY(int player_seat READ getPlayerSeat WRITE setPlayerSeat)
    Q_PROPERTY(QString phase READ getPhaseString WRITE setPhaseString)
    Q_PROPERTY(bool faceup READ faceUp WRITE setFaceUp)
    Q_PROPERTY(bool alive READ isAlive WRITE setAlive)
    // Property updates must reach the same state used by targeting and distance.
    Q_PROPERTY(bool removed READ isRemoved WRITE setRemoved)
    Q_PROPERTY(QString flags READ getFlags WRITE setFlags)
    Q_PROPERTY(bool chained READ isChained WRITE setChained)
    Q_PROPERTY(bool owner READ isOwner WRITE setOwner)
    Q_PROPERTY(bool role_shown READ hasShownRole WRITE setShownRole)
    Q_PROPERTY(General::Gender gender READ getGender WRITE setGender)
    Q_PROPERTY(bool general_showed READ hasShownGeneral WRITE setGeneralShowed)
    Q_PROPERTY(bool general2_showed READ hasShownGeneral2 WRITE setGeneral2Showed)
    Q_PROPERTY(QStringList disable_show READ getDisableShow WRITE setDisableShowReasons)
    Q_PROPERTY(QString actual_general1 READ getActualGeneral1Name WRITE setActualGeneral1Name)
    Q_PROPERTY(QString actual_general2 READ getActualGeneral2Name WRITE setActualGeneral2Name)
    //Q_PROPERTY(QList<int> equip_area READ getEquipAreas WRITE setEquipAreas)
    Q_PROPERTY(bool weapon_area READ hasWeaponArea WRITE setWeaponArea)
    Q_PROPERTY(bool armor_area READ hasArmorArea WRITE setArmorArea)
    Q_PROPERTY(bool defensive_horse_area READ hasDefensiveHorseArea WRITE setDefensiveHorseArea)
    Q_PROPERTY(bool offensive_horse_area READ hasOffensiveHorseArea WRITE setOffensiveHorseArea)
    Q_PROPERTY(bool treasure_area READ hasTreasureArea WRITE setTreasureArea)
    Q_PROPERTY(bool hasjudgearea READ hasJudgeArea WRITE setJudgeArea)
    Q_PROPERTY(QString yiji_gift_counts READ yijiGiftCounts WRITE setYijiGiftCounts NOTIFY yijiGiftCountsChanged)

public:
    enum Phase
    {
        RoundStart, Start, Judge, Draw, Play, Discard, Finish, NotActive, PhaseNone
    };
    Q_ENUM(Phase)
    enum Place
    {
        PlaceHand, PlaceEquip, PlaceDelayedTrick, PlaceJudge,
        PlaceSpecial, DiscardPile, DrawPile, PlaceTable, PlaceUnknown,
        PlaceWuGu,
        // Append the donor destination without renumbering existing wire values.
        DrawPileBottom
    };
    Q_ENUM(Place)
    enum Role
    {
        UnknownRole = -1, Lord, Loyalist, Rebel, Renegade
    };
    Q_ENUM(Role)

    explicit Player(QObject *parent);
    ~Player() override;

    void setScreenName(const QString &screen_name);
    QString screenName() const;

    // property setters/getters
    int getHp() const;
    void setHp(int hp);
    int getMaxHp() const;
    void setMaxHp(int max_hp);
    int getLostHp() const;
    bool isWounded() const;
    bool canRecover() const;
    bool canTransform() const;
    General::Gender getGender() const;
    virtual void setGender(General::Gender gender);
    bool isMale() const;
    bool isFemale() const;
    bool isNeuter() const;

    bool isOwner() const;
    void setOwner(bool owner);

    bool hasShownRole() const;
    void setShownRole(bool shown);

    virtual int getMaxCards() const;
    int getMaxCards(MaxCardsType::MaxCardsCount type) const;

    QString getKingdom() const;
    QString getSeemingKingdom() const;
    QString getHegemonyKingdom() const;
    void setHegemonyKingdom(const QString &kingdom);
    void setKingdom(const QString &kingdom);

    void setRole(const QString &role);
    QString getRole() const;
    Role getRoleEnum() const;

    void setGeneral(const General *general);
    void setGeneralName(const QString &general_name);
    QString getGeneralName() const;

    void setGeneral2Name(const QString &general_name);
    QString getGeneral2Name() const;
    const General *getGeneral2() const;
    const General *getActualGeneral1() const;
    const General *getActualGeneral2() const;
    QString getActualGeneral1Name() const;
    QString getActualGeneral2Name() const;
    void setActualGeneral1(const General *general);
    void setActualGeneral2(const General *general);
    void setActualGeneral1Name(const QString &name);
    void setActualGeneral2Name(const QString &name);

    void setState(const QString &state);
    static quint64 controlStateGeneration();
    QString getState() const;

    int getSeat() const;
    void setSeat(int seat);
    int getPlayerSeat() const;
    void setPlayerSeat(int player_seat);
    bool isAdjacentTo(const Player *another) const;
    QString getPhaseString() const;
    void setPhaseString(const QString &phase_str);
    Phase getPhase() const;
    void setPhase(Phase phase);

    int getAttackRange(bool include_weapon = true) const;
    bool inMyAttackRange(const Player *other, int distance_fix = 0, bool chengwu = true) const;
    bool inMyAttackRange(const Player *other, QList<int> card_ids, bool chengwu = true) const;

    bool isAlive() const;
    bool isDead() const;
    bool isRest() const;
    void setAlive(bool alive);

    QString getFlags() const;
    QStringList getFlagList() const;
    bool matchesFlagList(const QStringList &expected) const;
    static quint64 flagGeneration();
    static quint64 positiveMarkGeneration();
    static quint64 markPresenceVersion(const QString &mark);
    static quint64 lifeGeneration();
    static quint64 seatGeneration();
    static quint64 objectNameGeneration();
    static quint64 dynamicPropertyGeneration();
    virtual void setFlags(const QString &flag);
    bool hasFlag(const QString &flag) const;
    bool hasFlagContaining(const QString &part) const;
    void clearFlags();

    bool faceUp() const;
    void setFaceUp(bool face_up);

    bool isRemoved() const;
    void setRemoved(bool removed);

    virtual int aliveCount(bool includeRemoved = false) const = 0;
    void setFixedDistance(const Player *player, int distance);
    void removeFixedDistance(const Player *player, int distance);
    // Inspect one contribution count without exposing the mutable distance map.
    int fixedDistanceCount(const Player *player, int distance) const
    { return fixed_distance.count(player, distance); }
    void insertAttackRangePair(const Player *player);
    void removeAttackRangePair(const Player *player);
    int distanceTo(const Player *other, int distance_fix = 0) const;
    const General *getAvatarGeneral() const;
    const General *getGeneral() const;

    bool isLord() const;
    const Player *getLord(bool include_death = false) const;

    int acquireSkill(const QString &skill_name, bool head = true, int instanceId = -1);
    int acquireSkill(const QString &skill_name, bool head, int instanceId,
                     const SkillInstanceRef &frozenSource,
                     const SkillInstanceRef &grantActivation);
    int acquireSkill(const QString &skill_name, bool head, int instanceId,
                     const SkillInstanceRef &frozenSource,
                     const SkillInstanceRef &grantActivation, bool unbound);
    int acquireSkill(const QString &skill_name, bool head, int instanceId,
                     const SkillInstanceRef &frozenSource,
                     const SkillInstanceRef &grantActivation, bool unbound,
                     const std::function<void(int)> &committed);
    void detachSkill(const QString &skill_name);
    void detachSkill(const QString &skill_name, bool head);
    void detachAllSkills();
    virtual void addSkill(const QString &skill_name);
    virtual void addSkill(const QString &skill_name, bool head_skill);
    virtual void loseSkill(const QString &skill_name);
    virtual void loseSkill(const QString &skill_name, bool head);
    bool hasSkill(const QString &skill_name, bool include_lose = false) const;
    bool hasSkill(const Skill *skill, bool include_lose = false) const;
    bool hasSkills(const QString &skill_name, bool include_lose = false) const;
    bool hasSkillFamily(const QString &family, bool include_lose = false) const;
    bool ownsSkill(const QString &skill_name) const;
    bool ownsAnySkillNamed(const QSet<QString> &baseNames) const;
    bool hasInnateSkill(const QString &skill_name) const;
    bool hasInnateSkill(const Skill *skill) const;
    bool ownSkill(const QString &skill_name) const;
    bool ownSkill(const Skill *skill) const;
    bool hasLordSkill(const QString &skill_name, bool include_lose = false) const;
    bool hasLordSkill(const Skill *skill, bool include_lose = false) const;
    bool isSkillInvalid(const Skill *skill, int instanceId = 0) const;
    bool isSkillInvalid(const QString &skill_name, int instanceId = 0) const;

    // === Authoritative multi-instance skill container (SSOT) ===
    int createSkillInstance(const QString &skillName, SkillInstanceSource source, bool visible = true);
    int createSkillInstance(const QString &skillName, SkillInstanceSource source, const QString &parentSkillName, int parentInstanceID, bool visible = true);
    int createSkillInstance(const QString &skillName, SkillInstanceSource source, const SkillInstanceRef &parentRef, bool visible = true);
    bool removeSkillInstance(const QString &skillName, int instanceID);
    bool hasSkillInstance(const QString &skillName, int instanceID) const;
    const SkillInstance *findSkillInstance(const QString &skillName, int instanceID) const;
    // Continuous V2 effects only: validity plus the exact root's reveal state.
    // Trigger candidates continue using getValidSkillInstanceIds().
    bool isSkillInstanceEffectAvailable(const QString &skillName, int instanceID,
                                        const Player *targetModPreviewOwner = nullptr) const;
    QList<SkillInstanceKey> getChildSkillInstanceKeys(const SkillInstanceKey &parent) const;
    QList<SkillInstance> getSkillInstances() const;
    struct AttachedSkillLink {
        SkillInstanceKey key;
        SkillInstanceRef parentRef;
    };
    QList<AttachedSkillLink> attachedSkillLinks(const QString &childName = QString()) const;
    void clearSkillInstances();
    void upsertSkillInstance(const SkillInstance &instance);
    // Restore retired provenance IDs without manufacturing live instances.
    void reserveSkillInstanceId(const QString &skillName, int instanceID);
    // Unspecified visibility is private, including replacement of a previously public value.
    virtual void setSkillInstanceState(const QString &skillName, int instanceID, const QVariantMap &state,
                                      SkillStateVisibility visibility = SkillStatePrivate);
    QVariantMap getSkillInstanceState(const QString &skillName, int instanceID) const;
    QVariantMap getSkillInstancePublicState(const QString &skillName, int instanceID) const;
    // Atomically restore a mixed-visibility replica/snapshot; gameplay uses the virtual setters.
    void restoreSkillInstanceState(const QString &skillName, int instanceID, const QVariantMap &state,
                                   QStringList publicKeys);
    SkillStateVisibility getSkillInstanceStateVisibility(const QString &skillName, int instanceID,
                                                         const QString &key) const;
    virtual void removeSkillInstanceState(const QString &skillName, int instanceID);
    virtual void setSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key,
                                           const QVariant &value, SkillStateVisibility visibility = SkillStatePrivate);
    QVariant getSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key, const QVariant &defaultValue = QVariant()) const;
    virtual void removeSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key);
    // Private state conveniences. Mutations use virtual setters so ServerPlayer
    // retains the same synchronization and lifetime policy.
    QStringList getSkillInstanceStateStringList(const QString &skillName, int instanceID, const QString &key) const;
    bool setSkillInstanceStateStringList(const QString &skillName, int instanceID,
                                         const QString &key, QStringList values,
                                         SkillStateVisibility visibility = SkillStatePrivate);
    int removeSkillInstanceStateKeys(const QString &skillName, int instanceID, QStringList keys);
    bool hasSkillInstanceAmountOverride(const QString &skillName, int instanceID) const;
    int getSkillInstanceAmountOverride(const QString &skillName, int instanceID) const;
    bool setSkillInstanceAmountOverride(const QString &skillName, int instanceID, int amount);
    bool resetSkillInstanceAmountOverride(const QString &skillName, int instanceID);
    QVariantMap getSkillInstanceCorrectState(const QString &skillName, int instanceID) const;
    QVariant getSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                               const QString &key,
                                               const QVariant &defaultValue = QVariant()) const;
    bool setSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                           const QString &key, const QVariant &value);
    bool removeSkillInstanceCorrectStateValue(const QString &skillName, int instanceID,
                                              const QString &key);
    bool clearSkillInstanceCorrectState(const QString &skillName, int instanceID);
    virtual QString getGameMode() const = 0;
    bool isClientPlayer() const;

    void setEquip(const Card *equip);
    void removeEquip(const Card *equip);
    bool hasEquip(const Card *card) const;
    bool hasEquip() const;

    QList<const Card *> getJudgingArea() const;
    QList<int> getJudgingAreaID() const;
    void addDelayedTrick(const Card *trick);
    void removeDelayedTrick(const Card *trick);
    bool containsTrick(const QString &trick_name) const;

    virtual int getHandcardNum() const;
    virtual void removeCard(int id, Place place);
    virtual void addCard(int id, Place place);
    virtual QList<const Card *> getHandcards() const;
    QList<int> handCards() const;
    int getRandomHandCardId() const;
    const Card *getRandomHandCard() const;
    void drawCard(const Card *card);

    const EquipCard *getWeapon() const;
    const EquipCard *getArmor() const;
    const EquipCard *getDefensiveHorse() const;
    const EquipCard *getOffensiveHorse() const;
    const EquipCard *getTreasure() const;

    QList<const EquipCard *> getWeapons() const;
    QList<const EquipCard *> getArmors() const;
    QList<const EquipCard *> getDefensiveHorses() const;
    QList<const EquipCard *> getOffensiveHorses() const;
    QList<const EquipCard *> getTreasures() const;
    bool hasWeapons() const;
    bool hasArmors() const;
    bool hasDefensiveHorses() const;
    bool hasOffensiveHorses() const;
    bool hasTreasures() const;
    int getWeaponsCount() const;
    int getArmorsCount() const;
    int getDefensiveHorsesCount() const;
    int getOffensiveHorsesCount() const;
    int getTreasuresCount() const;
    QList<int> getEquipRealSlots(int card_id) const;

    QList<const Card *> getEquips(int index = -1) const;
    QList<int> getEquipsId() const;
    QList<EffectiveEquip> getEffectiveEquips() const;
    EffectiveEquip getEffectiveEquip(const QString &name, int slot = -1,
                                      const Player *sourcePlayer = nullptr, bool needArea = true) const;
    int getEffectiveHorseCorrection(bool defensive, const Player *other) const;
    const EquipCard *getEquip(int index) const;

    bool viewAsEquip(const QString &equip_name) const;
    // The suffix beginning at the first owned definition. Callers must check
    // live ownership and availability in order, including after callbacks.
    QList<const ViewAsEquipSkill *> viewAsEquipCandidates() const;
    // An invalid ref denotes a property grant; an empty list means no grant.
    QList<SkillInstanceRef> viewAsEquipSources(const QString &equip_name) const;
    bool hasWeapon(const QString &weapon_name, const Player *sourcePlayer = nullptr, bool need_area = true) const;
    bool hasArmorEffect(const QString &armor_name, const Player *sourcePlayer = nullptr, bool need_area = true) const;
    bool hasDefensiveHorse(const QString &horse_name, bool need_area = true) const;
    bool hasOffensiveHorse(const QString &horse_name, bool need_area = true) const;
    bool hasTreasure(const QString &treasure_name, bool need_area = true) const;

    bool isKongcheng() const;
    bool isNude() const;
    bool isAllNude() const;

    bool canDiscard(const Player *to, const QString &flags) const;
    bool canDiscard(const Player *to, int card_id) const;
    bool canDiscard(const QString &flags, const Player *to = nullptr) const;
    bool canDiscard(int card_id, const Player *to = nullptr) const;

    void addMark(const QString &mark, int add_num = 1);
    void removeMark(const QString &mark, int remove_num = 1);
    virtual void setMark(const QString &mark, int value);
    int getMark(const QString &mark) const;
    int getHujia() const;
    QStringList getMarkNames() const;
    QStringList getMarkNamesContaining(const QString &part) const;
    QMap<QString, int> markSnapshot() const { return marks; }
    bool hasMarkWithPrefix(const QString &prefix) const;
    bool hasMarkWithSuffix(const QString &suffix) const;
    quint64 markGeneration() const { return m_markGeneration; }

    bool hasClub(const QString &club_name) const;
    bool hasClub() const;
    QString getClubName() const;

    void setChained(bool chained);
    bool isChained() const;
    bool canBeChainedBy(const Player *source = nullptr) const;

    bool canSlash(const Player *other, const Card *slash, bool distance_limit = true, int rangefix = 0, const QList<const Player *> &others = QList<const Player *>()) const;
    bool canSlash(const Player *other, bool distance_limit = true, int rangefix = 0, const QList<const Player *> &others = QList<const Player *>()) const;
    int getCardCount(bool include_equip = true, bool include_judging = false) const;

    QList<int> getPile(const QString &pile_name) const;
    void setPileCardPresent(const QString &pileName, int cardId, bool present);
    QStringList getPileNames() const;
    QString getPileName(int card_id) const;
    bool pileOpen(const QString &pile_name, const QString &player) const;
    void setPileOpen(const QString &pile_name, const QString &player);
    void removePileOpen(const QString &pile_name, const QString &player);
    QStringList getHandPileNames() const;
    virtual QList<int> getHandPile() const;

    QStringList getGeneralPile(const QString &pile_name) const;
    QStringList getGeneralPileNames() const;
    QString getGeneralPileName(const QString &general_name) const;
    bool generalPileOpen(const QString &pile_name, const QString &player) const;
    void setGeneralPileOpen(const QString &pile_name, const QString &player);

    void addHistory(const QString &name, int times = 1);
    void clearHistory(const QString &name = "");
    bool hasUsed(const QString &card_class, bool actual = false) const;
    int usedTimes(const QString &card_class, bool actual = false) const;
    int getSlashCount() const;

    bool hasEquipSkill(const QString &skill_name) const;
    QSet<const TriggerSkill *> getTriggerSkills() const;
    QSet<const Skill *> getSkills(bool include_equip = false, bool visible_only = true) const;
    QList<const Skill *> getSkillList(bool include_equip = false, bool visible_only = true) const;
    QSet<const Skill *> getVisibleSkills(bool include_equip = false) const;
    QList<const Skill *> getVisibleSkillList(bool include_equip = false) const;
    QStringList getAcquiredSkills() const;
    QStringList getSkillNames() const;
    bool hasAcquiredSkill(const QString &skill_name) const;
    int getSkillInstanceId(const QString &skill_name) const;
    QList<int> getSkillInstanceIds(const QString &skill_name) const;
    // Valid, non-invalidated instance IDs for this skill name; all live IDs are positive.
    QList<int> getValidSkillInstanceIds(const QString &skill_name) const;
    QString getSkillDescription() const;
    // Full state requires this holder as viewer; other callers see only declared public keys.
    QString getSkillDescription(const Player *viewer) const;
    void setSkillDescriptionState(const QVariantMap &usage, const QVariantMap &validity,
                                  const QVariantList &effects);
    QVariantList getCardLimitationDetails() const;
    bool hasCardLimitations() const;

    // === Per-instance skill amount overrides ===
    // Runtime overrides change a skill instance's contribution (modified_amount).
    // instanceId=0 applies to all same-name instances, including innate ones.
    // instanceId=N applies only to instance #N.
    // Precedence: per-instance override > global override > native skill value.
    virtual bool isProhibited(const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const;
    virtual bool isPindianProhibited(const Player *to) const;
    bool canSlashWithoutCrossbow(const Card *slash = nullptr) const;
    virtual bool isLastHandCard(const Card *card, bool contain = false) const;

    bool hasEquipArea(int i) const;
    bool hasEquipArea() const;
    void setEquipArea(int i, bool flag);
    void setEquipAreaCount(int i, int count);
    int getEquipArea(int i = -1) const;
    void addEquipArea(int i);
    bool hasWeaponArea() const;
    bool hasArmorArea() const;
    bool hasDefensiveHorseArea() const;
    bool hasOffensiveHorseArea() const;
    bool hasTreasureArea() const;
    void setWeaponArea(bool flag);
    void setArmorArea(bool flag);
    void setDefensiveHorseArea(bool flag);
    void setOffensiveHorseArea(bool flag);
    void setTreasureArea(bool flag);
    bool hasJudgeArea() const;
    void setJudgeArea(bool flag);
    bool canPindian(const Player *target = nullptr, bool except_self = true) const;

    QHash<QString, int> getHistory() const { return history; }
    //bool canPindian(bool except_self = true) const;
    bool canBePindianed(bool except_self = true) const;
    bool isYourFriend(const Player *fri) const;
    int getChangeSkillState(const QString &skill_name) const;
    bool hasCard(const Card *card) const;
    bool hasCard(int id) const;
    bool hasHandCardId(int id) const;
    bool hasEquipId(int id) const;
    QList<int> getdrawPile() const;
    QList<int> getdiscardPile() const;
    QString getDeathReason() const;
    bool isJieGeneral() const;
    bool isJieGeneral(const QString &name, const QString &except_name = "") const;
    bool hasHideSkill(int general = 1) const;
    bool inYinniState() const;
    bool canSeeHandcard(const Player *player) const;
    void addEquipsNullified(const QString &pattern, const QString &reason = "", bool single_turn = true);
    void removeEquipsNullified(const QString &pattern, const QString &reason = "", bool single_turn = true);
    bool isEquipsNullified(const Card *card, const Player *sourcePlayer = nullptr,
                           const Player *areaOwner = nullptr) const;
    bool hasTurn() const;
    const Player *firstCurrentSibling(const Skill *requiredSkill = nullptr) const;

    QList<int> getShownHandcards() const;
    void setShownHandcards(QList<int> &ids);
    bool isShownHandcard(int id) const;
    QList<int> getBrokenEquips() const;
    void setBrokenEquips(QList<int> &ids);
    bool isBrokenEquip(int id) const;
    bool isAbnormal() const;

    inline bool isJilei(const Card *card, bool isHandcard = false) const
    {
        return isCardLimited(card, Card::MethodDiscard, isHandcard);
    }/*
    inline bool isLocked(const Card *card, bool isHandcard = false) const
    {
		return isCardLimited(card, Card::MethodUse, isHandcard);
    }*/
    bool isLocked(const Card *card, bool isHandcard = false) const;

    // Held HolderSharesLordSkills skill (帷帝、圣尊) through which a non-lord uses the lord's lord skills.
    QString lordSkillLender() const;
    // Skill name to voice and log for lord skill `skill_name`: the lender when there is one.
    QString lordSkillVoice(const QString &skill_name) const;
    bool isWeidi() const
    {
		return !lordSkillLender().isEmpty();
    }

    void setCardLimitation(const QString &limit_list, const QString &pattern, const QString &reason = "", bool single_turn = false);
    void removeCardLimitation(const QString &limit_list, const QString &pattern, const QString &reason = "");
    void removeCardLimitationByReason(const QString &reason);
    void clearCardLimitation(bool single_turn = false);
    bool isCardLimited(const Card *card, Card::HandlingMethod method, bool isHandcard = false) const;
    QStringList getCardLimitationReasons(Card::HandlingMethod method) const;

    bool canMove(const Player *to, const QString &flags) const;
    bool canMove(const Player *to, int card_id) const;
    bool canMove(const QString &flags, const Player *to = nullptr) const;
    bool canMove(int card_id, const Player *to = nullptr) const;

    bool canGet(const Player *to, const QString &flags) const;
    bool canGet(const Player *to, int card_id) const;
    bool canGet(const QString &flags, const Player *to = nullptr) const;
    bool canGet(int card_id, const Player *to = nullptr) const;
    QString getLogName() const;
    void sortHandCards(const QString &hands);
    void sortHandCards(QList<int>hands);

    // just for convenience
    void addQinggangTag(const Card *card);
    void removeQinggangTag(const Card *card);

    void copyFrom(Player *p);

    QList<const Player *> getSiblings(bool include_self = false) const;
    QList<const Player *> getAliveSiblings(bool include_self = false) const;
    void setSkillDescriptionSwap(const QString &skill_name, const QString &key, const QString &value, int instanceId = 0);
    QHash<QString, QString> getSkillDescriptionSwap(const QString &skill_name, int instanceId = 0) const;
    const QMap<QString, QHash<QString, QString> > &getAllSkillDescriptionSwaps() const;

    void setCardDescriptionSwap(const QString &card_name, const QString &key, const QString &value);
    QHash<QString, QString> getCardDescriptionSwap(const QString &card_name) const;
    const QMap<QString, QHash<QString, QString> > &getAllCardDescriptionSwaps() const;

    void setTag(const QString &key, const QVariant &value);
    QVariant getTag(const QString &key, const QVariant &defaultValue = QVariant()) const;
    bool hasTagInRoom(const QString &key) const;
    static quint64 tagPrefixVersion(QChar initial);

    // Validity only. Pin the exact list: room queries use the living roster,
    // while sibling checks can also include dead players.
    template<typename Seat>
    static bool hasTagInSeats(const QList<Seat *> &seats, const QString &key)
    {
        struct Entry { quint64 version; bool present; };
        static thread_local QList<Seat *> roster;
        static thread_local QHash<QString, Entry> presence;
        if (roster.size() != seats.size() || roster.constData() != seats.constData()) {
            roster = seats;
            presence.clear();
        }
        const auto version = tagPresenceVersion(key);
        const auto found = presence.constFind(key);
        if (found != presence.cend() && found->version == version) return found->present;
        bool present = false;
        for (const Player *seat : seats) {
            const auto it = seat->tag.constFind(key);
            if (it != seat->tag.cend() && it->isValid()) {
                present = true;
                break;
            }
        }
        if (presence.size() >= 128) presence.clear();
        presence.insert(key, Entry{version, present});
        return present;
    }

    QVariantMap getAllTags() const { return tag; }
    void removeTag(const QString &key);
    void clearTags();
    QString yijiGiftCounts() const;
    void setYijiGiftCounts(const QString &counts);

    bool setProperty(const char* name, const QVariant& value);

    static bool isNostalGeneral(const Player *p, const QString &general_name);
    // One-way: true once any player in this process has had a Controller_Name
    // tag. Lets AI relationship checks skip the per-call controller chain walk.
    static bool controllerTagEverSet();
    static quint64 controllerTagGeneration();
    
    bool hasLordSkillKingdom(const QString &kingdom, const Player *player = nullptr) const;

    bool isFriendWith(const Player *player, bool considerAnjiang = false) const;
    bool willBeFriendWith(const Player *player) const;
    QList<const Player *> getFormation() const;
    bool hasShownOneGeneral() const;
    bool hasShownGeneral() const;
    bool hasShownGeneral1() const { return hasShownGeneral(); }
    bool hasShownGeneral2() const;
    bool hasShownAllGenerals() const;
    bool isHegemonyLord() const;
    virtual int getPlayerNumWithSameKingdom(const QString &reason,
        const QString &kingdom = QString(), MaxCardsType::MaxCardsCount type = MaxCardsType::Max) const;
    virtual QStringList getBigKingdoms(const QString &reason,
        MaxCardsType::MaxCardsCount type = MaxCardsType::Min) const;
    void setGeneralShowed(bool showed);
    void setGeneral2Showed(bool showed);
    bool canShowGeneral(const QString &position) const;
    QStringList disableShow(bool head = true) const;
    QStringList getDisableShow() const { return disable_show; }
    void setDisableShowReasons(const QStringList &reasons);
    void setDisableShow(const QString &flags, const QString &reason);
    void removeDisableShow(const QString &reason);
    bool cheakSkillLocation(const QString &skill_name, bool head) const;
    bool cheakSkillLocation(const QString &skill_name, const QVariant &shown) const;
    bool inHeadSkills(const QString &skill_name) const;
    bool inDeputySkills(const QString &skill_name) const;
    bool canPreshowSkill(const QString &name) const;
    void setSkillPreshowed(const QString &skill, bool preshowed = true);
    void setSkillsPreshowed(const QString &flag = "hd", bool preshowed = true);
    QSet<QString> getPreshowedSkillInstances() const;
    bool replacePreshowedSkillInstances(const QSet<QString> &instances);
    bool hasPreshowedSkill(const QString &name) const;
    bool hasPreshowedSkill(const Skill *skill) const;
    bool hasShownSkill(const QString &skill_name) const;
    bool hasShownSkill(const Skill *skill) const;
    bool isHidden(bool head_general) const;
    virtual Player *getNextAlive(int n = 1) const = 0;
    virtual Player *getLastAlive(int n = 1) const = 0;


protected:
    // Pure commit observation only; subclasses must not dispatch gameplay here.
    virtual void numericStateCommitted(const char *mutation, int hpBefore,
                                       int maxHpBefore, int handBefore);
    bool event(QEvent *event) override;
    const QMultiHash<const Player *, int> &fixedDistances() const { return fixed_distance; }
    const QList<const Player *> &attackRangePairs() const { return attack_range_pair; }

    QMap<QString, int> marks;
    QMap<QString, QList<int> > piles;
    QMap<QString, QStringList> general_piles;
    QMap<QString, QStringList> general_pile_open;
    QStringList skills, acquired_skills;
    QMap<QString, bool> head_skills;
    QMap<QString, bool> deputy_skills;
    // Owner-private opt-in, keyed by exact innate instance (not display name).
    QSet<QString> m_preshowedSkillInstances;
    mutable QMutex m_preshowMutex;
    QStringList disable_show;
    QSet<QString> head_acquired_skills, deputy_acquired_skills;
    bool general_showed;
    bool general2_showed;
    mutable QMutex m_skillCacheMutex;
    mutable QMap<QString, bool> m_skillValidityCache;
    // Held skills with HolderSharesLordSkills, rebuilt when SkillSet::generation() changes.
    mutable quint64 m_lordShareGeneration = 0;
    mutable QStringList m_lordShareHolders;
    QStringList lordShareHolders() const;

    // Authoritative multi-instance skill container (the only source of truth).
    // m_skillInstances[skillName][instanceID] = SkillInstance
    QMap<QString, QMap<int, SkillInstance>> m_skillInstances;
    // Next ID per skill name; monotonically increasing and never reused.
    QMap<QString, int> m_nextSkillInstanceIds;
    QHash<QString, int> history;
    QSet<QString> flags;
    QMap<QString, QHash<QString, QString> > description_s2k2v;
    QMap<QString, QHash<QString, QString> > card_description_swaps;
    // Key: skillName for a global override, or skillName#N for one instance.
    // Value: modified_amount contributed by that instance.
    QVariantMap tag;
    QList<int> shown_handcards;
    QList<int> broken_equips;

private:
    friend class PlayerStateService;
    friend class RoomManagedState;
    friend class SkillOwnerIndex;
    bool resolveOwnedSkill(const QString &query, QString &baseName, int &instanceId) const;
    static void invalidateTagPresence(bool controllersReplaced = true);
    static quint64 tagPresenceVersion(const QString &key);
    void invalidatePositiveMarks(const QString *changed = nullptr);
    quint64 m_markGeneration = 0;
    QList<const Player *> effectiveEquipAreaOwners() const;
    bool hasVirtualEquipEffect(const QString &name, int slot, const Player *sourcePlayer, bool needArea) const;
    // Commit receipts before mark_changed can re-enter game rules.
    void setMarkWithReceipt(const QString &mark, int value,
                            const std::function<void(const QString &, int, int)> &committed);
    QVariantMap m_skillDescriptionUsage;
    QVariantMap m_skillDescriptionValidity;
    QVariantList m_skillDescriptionEffects;
    QString screen_name;
    bool owner;
    const General *general, *general2;
    // Authoritative hidden identities are supplied by the room/session and
    // synchronized only to the owning client; visible general pointers stay public UI state.
    const General *actual_general1, *actual_general2;
    General::Gender m_gender;
    int hp, max_hp;
    QString kingdom, role, state;
    int seat, player_seat;
    bool alive;
    bool removed;

    Phase phase;
    QList<int> equip_area;
    QList<const WrappedCard *> equips;
    //WrappedCard *weapon, *armor, *defensive_horse, *offensive_horse, *treasure;
    bool face_up;
    bool chained;
    bool weapon_area;
    bool armor_area;
    bool defensive_horse_area;
    bool offensive_horse_area;
    bool treasure_area;
    bool hasjudgearea;
    bool role_shown;
    QMap<QString, QStringList> pile_open;
    QList<const Card *> handcards, judging_area;

    QMultiHash<const Player *, int> fixed_distance;
    QList<const Player *> attack_range_pair;

    QMap<Card::HandlingMethod, QStringList> card_limitation;
    QMap<Card::HandlingMethod, QMap<QString, QString>> card_limitation_reasons;

signals:
    void yijiGiftCountsChanged();
    void general_changed();
    void general2_changed();
    void role_changed(const QString &new_role);
    void state_changed();
    void hp_changed();
    void kingdom_changed();
    void phase_changed();
    void owner_changed(bool owner);
    void showncards_changed();
    void brokenEquips_changed();
    void gameplay_property_changed();
    void mark_changed();
    void skill_set_changed();
    void skill_state_changed();
    void card_limitation_changed();
};

void setEngineSelf(Player *player);

#endif
