#ifndef _SKILL_H
#define _SKILL_H

class Room;
class RoomState;
class Skill;
class SkillRuntimeCoordinator;

// Active while a V2 can_trigger callback runs. A global timing skill must not
// acquire itself onto the event seat from inside that callback.
class SkillTriggerScope
{
public:
    explicit SkillTriggerScope(const Skill *skill);
    ~SkillTriggerScope();
    static const Skill *current();

private:
    const Skill *m_previous;
    SkillTriggerScope(const SkillTriggerScope &) = delete;
    SkillTriggerScope &operator=(const SkillTriggerScope &) = delete;
};

#include "skill-dialog-info.h"
#include "target-tip.h"
#include "structs.h"
#include "scenario.h"
#include <QMutex>
#include <memory>
#include <optional>

#include <atomic>

enum class SkillDeclarationReason;
struct SkillDeclarationCandidate;

struct SkillContext {
    QString skill_name;
    SkillInstanceRef sourceRef;
    PhysicalEquipSource physicalEquipSource;
    SkillInstanceRef activationRef;
    ServerPlayer *initiator;
    ServerPlayer *invoker;
    ServerPlayer *owner;
    QList<ServerPlayer *> targets;
    QList<ServerPlayer *> updated_targets;
    const Card *use_card;
    const Card *updated_card;
    QVariant *original_data;
    int instanceID;
    qint64 executionID;

    ServerPlayer *preferredTarget;
    int preferredTargetSeat;

    bool is_forced;
    bool is_canceled;
    bool bypass_cost;
    bool manual_effect;
    TriggerEvent current_event;

    int amount;
    int modified_amount;
    bool modified_amount_set;
    int trigger_count;
    int multiplier;

    QString choice;
    QVariant extra_data;
    QMap<QString, QVariantMap> interceptor_data;

    SkillContext() : initiator(nullptr), invoker(nullptr), owner(nullptr), use_card(nullptr), updated_card(nullptr),
                     original_data(nullptr), instanceID(0), executionID(0), preferredTarget(nullptr), preferredTargetSeat(-1),
                      is_forced(false), is_canceled(false),
                      bypass_cost(false), manual_effect(false), current_event(NonTrigger),
                      amount(1), modified_amount(0), modified_amount_set(false),
                      trigger_count(0), multiplier(1) {}

    SkillInstanceRef getSourceRef() const { return sourceRef; }
    SkillInstanceRef getActivationRef() const { return activationRef; }
    void setModifiedAmount(int value) { modified_amount = value; modified_amount_set = true; }
    void clearModifiedAmount() { modified_amount = 0; modified_amount_set = false; }
    bool hasModifiedAmount() const { return modified_amount_set || modified_amount != 0; }
    QVariant toVariant() const;
};
Q_DECLARE_METATYPE(SkillContext)

struct ActiveSkillRequest {
    CardUseStruct::CardUseReason reason;
    QString pattern;
    const Player *initiator;
    SkillInstanceRef sourceRef;
    SkillInstanceRef activationRef;
    QList<int> selectedCardIds;
    QStringList selectedTargetNames;
    QString userString;

    ActiveSkillRequest() : reason(CardUseStruct::CARD_USE_REASON_UNKNOWN), initiator(nullptr) {}

    // Preserve proxy declarations; ordinary conversions carry their canonical card name.
    void setCardSelection(const Card *card);

    CardUseStruct::CardUseReason getReason() const { return reason; }
    QString getPattern() const { return pattern; }
    const Player *getInitiator() const { return initiator; }
    QString getActivationSkillName() const { return activationRef.key.skillName; }
    int getActivationInstanceId() const { return activationRef.key.instanceID; }
    QList<int> getSelectedCardIds() const { return selectedCardIds; }
    QStringList getSelectedTargetNames() const { return selectedTargetNames; }
    QString getUserString() const { return userString; }
};

class AmountSkillV2
{
public:
    virtual ~AmountSkillV2() {}
    virtual int getBaseAmount() const = 0;
};

enum CorrectSkillHolderSelector {
    CorrectSkill_Primary,
    CorrectSkill_Secondary,
    CorrectSkill_Participants,
    CorrectSkill_AllHolders,
    CorrectSkill_System
};

struct CorrectSkillContext {
    SkillInstanceRef instanceRef;
    const Player *holder;
    const Player *primary;
    const Player *secondary;
    const Card *card;
    int modType;
    MaxCardsType::MaxCardsCount maxCardsType;
    bool includeWeapon;
    int currentAmount;

    CorrectSkillContext()
        : holder(nullptr), primary(nullptr), secondary(nullptr), card(nullptr),
          modType(-1), maxCardsType(MaxCardsType::Max), includeWeapon(true), currentAmount(0) {}

    SkillInstanceRef getInstanceRef() const { return instanceRef; }
    const Player *getHolder() const { return holder; }
    const Player *getPrimary() const { return primary; }
    const Player *getSecondary() const { return secondary; }
    const Card *getCard() const { return card; }
    int getModType() const { return modType; }
    MaxCardsType::MaxCardsCount getMaxCardsType() const { return maxCardsType; }
    bool includesWeapon() const { return includeWeapon; }
    int getCurrentAmount() const { return currentAmount; }
    QVariant getStateValue(const QString &key, const QVariant &defaultValue = QVariant()) const;
};
Q_DECLARE_METATYPE(CorrectSkillContext)

// Opt-in necessary condition for a System-selector correction callback: the engine
// calls it only while at least one atom holds, otherwise the skill contributes
// nothing. Atoms read live state on every query. Lua: spec.gate (lua/sgs_ex.lua).
class CorrectSkillGate
{
public:
    // Atom text: "[secondary.|any.]<player kind>:<name>" or "card_skill|card_flag|card_tip:<name>".
    // Player kinds: mark, flag, pile, skill (owned), tag (valid value), property (toBool),
    // trick (judging area), mark_prefix / mark_suffix (some non-zero mark matches).
    // "any." tests every seat, dead ones included. One "{primary}", "{secondary}" or
    // "{card_id}" in <name> is replaced per query; the atom fails while it is null.
    bool setAtoms(const QStringList &atoms);
    bool isEmpty() const { return m_atoms.isEmpty(); }
    bool dependsOnlyOnSource() const { return m_sourceOnly; }
    bool mayApply(const Player *primary, const Player *secondary, const Card *card) const;

private:
    enum Kind { Mark, Flag, Pile, OwnsSkill, Tag, Property, Trick, MarkPrefix, MarkSuffix,
                CardSkill, CardFlag, CardTip, OwnsAnySkill };
    enum Scope { ScopePrimary, ScopeSecondary, ScopeAny };
    enum Slot { SlotNone, SlotPrimary, SlotSecondary, SlotCardId };
    struct Atom {
        Kind kind;
        Scope scope;
        Slot slot;
        QString name; // Text before the slot, or the whole name without one.
        QString tail; // Text after the slot.
        QByteArray property;
        QSet<QString> skillNames;
    };
    static bool playerHolds(const Atom &atom, const Player *player, const QString &name);
    QList<Atom> m_atoms;
    bool m_sourceOnly = false;
};

struct ProhibitSkillContext {
    SkillInstanceRef instanceRef;
    const Player *holder = nullptr;
    const Player *from = nullptr;
    const Player *to = nullptr;
    const Card *card = nullptr;
    QList<const Player *> otherTargets;

    SkillInstanceRef getInstanceRef() const { return instanceRef; }
    const Player *getHolder() const { return holder; }
    const Player *getFrom() const { return from; }
    const Player *getTo() const { return to; }
    const Card *getCard() const { return card; }
    QList<const Player *> getOtherTargets() const { return otherTargets; }
    QVariant getStateValue(const QString &key, const QVariant &defaultValue = QVariant()) const;
};

struct CorrectSkillResult {
    bool applies;
    int value;
    bool unlimited;
    bool explicitSigned;

    CorrectSkillResult(bool isApplicable = false, int amount = 0, bool isUnlimited = false)
        : applies(isApplicable), value(amount), unlimited(isUnlimited), explicitSigned(false) {}
    static CorrectSkillResult noEffect() { return CorrectSkillResult(); }
    static CorrectSkillResult useAmount(int amount) { return CorrectSkillResult(true, amount, false); }
    static CorrectSkillResult signedAmount(int amount) {
        // Finite signed correction marker; kept for callers that opted out of the
        // legacy -1 residue sentinel (sentinel removed: -1 is now always finite).
        CorrectSkillResult result(true, amount, false);
        result.explicitSigned = true;
        return result;
    }
    static CorrectSkillResult unlimitedResidue() { return CorrectSkillResult(true, -1, true); }
};

class Skill : public QObject
{
    Q_OBJECT
public:
    enum Frequency
    {
        Frequent,
        NotFrequent,
        Compulsory,
        Limited,
        Wake,
        Club,
        NotCompulsory
    };
    Q_ENUM(Frequency)

    enum LimitScope
    {
        Limit_None,
        Limit_Round,
        Limit_Turn,
        Limit_Phase,
        Limit_Game,
        Limit_Custom
    };
    Q_ENUM(LimitScope)

    explicit Skill(const QString &name, Frequency frequent = NotFrequent);
    ~Skill() override;
    // Also invalidates target-rule selections when a gate or selector changes.
    static quint64 definitionMutationSerial();
    bool isLordSkill() const;
    bool isAttachedLordSkill() const;
    bool isChangeSkill() const;
    bool isLimitedSkill() const;
    bool isHideSkill() const;
    bool isShiMingSkill() const;
    virtual bool canPreshow() const;
    virtual bool relateToPlace(bool head = true) const;
    void setRelateToPlace(const QString &place);
    virtual bool shouldBeVisible(const Player *Self) const;
    QString getDescription(const Player *target = nullptr, int instanceId = 0) const;
    QString getOracleText(const Player *target = nullptr) const;
    QString getNotice(int index) const;
    bool isVisible() const;
    // Presentation only: rule actions keep their ownership and response legality.
    bool isVisibleForPlayer(const Player *player) const;

    // Advisory only: data rules cannot invoke callbacks or change legality.
    bool setTargetTipRules(const QString &json);
    QString targetTip(const TargetTipQuery &query) const;

    virtual int getEffectIndex(const ServerPlayer *player, const Card *card) const;
    virtual SkillDialogInfo getDialogInfo() const;
    // Shared declaration hooks keep specialised candidate and eligibility
    // rules in the skill instead of recreating them in each presenter.
    virtual SkillDeclarationReason declarationReason(const Player *self,
                                                     const QString &value,
                                                     const Card *card) const;
    virtual SkillDeclarationReason declarationReason(const ActiveSkillRequest &request,
                                                     const QString &value,
                                                     const Card *card) const;
    virtual QList<SkillDeclarationCandidate> declarationCandidates(
        const Player *self, CardUseStruct::CardUseReason reason,
        const QString &pattern, const QStringList &bannedPackages,
        quint64 requestId = 0) const;
    void initMediaSource();
    void playAudioEffect(int index = -1, bool superpose = true) const;
    virtual Frequency getFrequency(const Player *target = nullptr) const;
    QString getLimitMark() const;

    QString getClubName() const;
    QString getClubMark() const;
    QString getWakedSkills() const;
    QStringList getSources(const QString &general, const int skinId) const;
    QStringList getSources() const;
    bool setProperty(const char* name, const QVariant& value);

    virtual LimitScope getLimitScope() const;
    virtual SkillInstanceRef getUsageRef(const SkillContext &ctx) const;
    virtual int getMaxUsageLimit(const SkillContext &ctx) const;
    virtual bool isUsable(const SkillContext &ctx) const;
    virtual void addUsage(const SkillContext &ctx) const;
    virtual void resetUsage(const SkillContext &ctx) const;
    virtual void resetUsage(ServerPlayer *owner, ServerPlayer *target = nullptr) const;
    virtual bool checkCustomUsage(const SkillContext &ctx) const;

    void setPhaseName(const QString &name) { m_phaseName = name; }
    QString getPhaseName() const { return m_phaseName; }

    virtual bool isEquipSkill() const;

    // A family names the skill this one is a version of (nosganglie, vsganglie -> "ganglie").
    // Declared by the skill itself while packages load; read-only afterwards.
    void addFamily(const QString &family) { if (!family.isEmpty() && !m_families.contains(family)) m_families << family; }
    bool inFamily(const QString &family) const { return m_families.contains(family); }
    QStringList familyList() const { return m_families; }

protected:
    Frequency frequency;
    QString limit_mark;
    QString relate_to_place;
    QString club_name;
    QString m_phaseName;
    bool attached_lord_skill;
    bool change_skill;
    bool limited_skill;
    bool hide_skill;
    bool shiming_skill;
    QString waked_skills;

protected:
    ServerPlayer *getUsageHolder(const SkillContext &ctx) const;
    QString getUsageTagKey(const SkillContext &ctx) const;

private:
    friend class Room;
    friend class SkillRuntimeCoordinator;

    TargetTipRules m_targetTipRules;
    bool lord_skill;
    mutable QMutex m_mediaSourceMutex;
    mutable std::optional<QString> m_pendingMediaSourceName;
    mutable QStringList sources;
    QStringList m_families;
    mutable QHash<QString, QStringList> skinSourceHash;
    int m_instanceId;
    static int m_globalInstanceCount;
};

class ViewAsSkill : public Skill
{
    Q_OBJECT

public:
    ViewAsSkill(const QString &name);

    virtual bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const = 0;
    virtual const Card *viewAs(const QList<const Card *> &cards) const = 0;

    bool isAvailable(const Player *invoker, CardUseStruct::CardUseReason reason, const QString &pattern) const;
    virtual bool isEnabledAtPlay(const Player *player) const;
    virtual bool isEnabledAtResponse(const Player *player, const QString &pattern) const;
    virtual bool isEnabledAtNullification(const ServerPlayer *player) const;
    static const ViewAsSkill *parseViewAsSkill(const Skill *skill);

    inline virtual bool isResponseOrUse() const
    {
        return response_or_use;
    }
    inline QString getExpandPile() const
    {
        return expand_pile;
    }
    inline void setExpandPile(const QString &pile_names)
    {
        expand_pile = pile_names;
    }
    // Lua packages still assign the legacy nullification probe (Kanpo does this in C++).
    inline void setResponsePattern(const QString &pattern)
    {
        response_pattern = pattern;
    }
    inline QString getResponsePattern() const
    {
        return response_pattern;
    }
    QList<int> getExpandPileCardIds(const Player *player) const;

protected:
    QString response_pattern;
    bool response_or_use;
    QString expand_pile;
};

class ViewAsSkillV2 : public ViewAsSkill, public AmountSkillV2
{
public:
    enum TargetMode { NoTarget, SelectTargets };
    enum TargetEffectMode { EachTarget, WholeTargetGroup };
    enum EffectFlow { ContinueEffects, FinishSkill };
    explicit ViewAsSkillV2(const QString &name, int n = 0);

    // Shared entry gate for server, AI and presenters. The virtual callback
    // supplies skill rules; a borrowed response may additionally pin its source.
    bool canActivateRequest(const ActiveSkillRequest &request) const;
    static QString borrowedActivationMarkName(const QString &skillName);
    virtual bool canActivate(const ActiveSkillRequest &request) const;
    // Candidate rules see only the ordered prefix. Feasibility checks completion
    // (including any whole-set constraints), and need not replay that prefix.
    virtual bool canSelectCard(const ActiveSkillRequest &request, const Card *candidate) const;
    virtual bool cardSelectionFeasible(const ActiveSkillRequest &request) const;
    // Construction hook for a complete selection. Validate declarations and
    // other skill-specific input here. The default non-declaration is a proxy.
    virtual const Card *createCard(const ActiveSkillRequest &request) const;

    // Recheck current material, prefix rules and completion for a supplied list.
    // Neither query grants activation, reserves payment or authorizes targets.
    bool validateCardSelection(const ActiveSkillRequest &request) const;
    const Card *createCardFromSelection(const ActiveSkillRequest &request) const;
    // Equipment activations reuse their registered EquipSkillV2 source contract;
    // they do not manufacture a Player SkillInstance for the equipment.
    bool prepareEquipSource(Room *room, SkillContext &context) const;
    bool isEquipSourceAvailable(Room *room, const SkillContext &context) const;
    // Opt-in AI contract: exactly getN() distinct hand cards, independently accepted
    // by canSelectCard(empty). Every selection produces the same card identity and
    // target rules; no suit/number inheritance, equipment cost or selection side effect.
    // Implementations must have contract tests before returning true.
    virtual bool hasIndependentAIConversion() const { return false; }
    // A skill may collapse all legal material choices to one exact ordered
    // selection. Returning true promises that empty/alternate UI spellings are
    // equivalent to this selection for every declaration, product and target.
    // The engine still checks material visibility, availability and legality.
    virtual bool canonicalCardSelection(const ActiveSkillRequest &, QList<int> &) const { return false; }
    virtual bool willThrowSelectedCards() const;
    virtual bool cost(Room *room, SkillContext &context, const ActiveSkillRequest &request) const;
    virtual bool pay(Room *room, SkillContext &context, const ActiveSkillRequest &request) const;
    virtual QString historyKey(const ActiveSkillRequest &request) const;
    virtual TargetMode targetMode() const;
    virtual bool canSelectTarget(const ActiveSkillRequest &request, const QList<const Player *> &selected,
                                 const Player *candidate) const;
    virtual bool targetsFeasible(const ActiveSkillRequest &request, const QList<const Player *> &selected) const;
    virtual TargetEffectMode targetEffectMode() const;
    virtual EffectFlow effect(SkillContext &context) const;
    virtual EffectFlow effectOnTarget(SkillContext &context, ServerPlayer *target) const;
    virtual EffectFlow effectOnTargetGroup(SkillContext &context, const QList<ServerPlayer *> &targets) const;
    EffectFlow skillEffect(SkillContext &context, ServerPlayer *target) const;

    int getN() const { return m_n; }
    void setN(int n);
    void setResponseOrUse(bool enabled) { response_or_use = enabled; }

    virtual int getBaseAmount() const;
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    int getEffectiveAmount(const SkillContext &context) const;
    virtual SkillInstanceRef getAmountRef(const SkillContext &context) const;

    // V2 skills are activated through ActiveSkillRequest, never the legacy
    // ViewAs callbacks.  These adapters keep accidental legacy callers safe.
    bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const override;
    const Card *viewAs(const QList<const Card *> &cards) const override;

    // Guhuo-style declaration: with a "guhuo" dialog (on this skill or its owner)
    // the player declares a basic/trick card name. One rule set then feeds the
    // client dialog, the default createCard(), ambiguous response choices in the
    // default cost() and the default historyKey(), so a declaration outside the
    // dialog or the requested pattern never becomes a card.
    // This skill's dialog, or its owner's for a trigger-owned conversion.
    SkillDialogInfo declarationDialog() const;
    bool declaresCardName() const;
    // False when a response takes its name from the requested pattern instead.
    bool declaresByDialog(CardUseStruct::CardUseReason reason) const;
    // Dialog filters and bans, allowDeclaration(), locks, then play availability
    // or the requested pattern, all checked on the selected material.
    bool canDeclare(const ActiveSkillRequest &request, const QString &name) const;
    QStringList usableNames(const ActiveSkillRequest &request) const;
    SkillDeclarationReason declarationReason(const Player *self, const QString &value,
                                             const Card *card) const override;
    SkillDeclarationReason declarationReason(const ActiveSkillRequest &request, const QString &value,
                                             const Card *card) const override;

protected:
    // Instance-sensitive declarations share this gate with server reconstruction.
    virtual bool allowDeclaration(const ActiveSkillRequest &request, const QString &name) const;
    virtual bool allowDeclaration(const Player *player, const QString &name) const;
    // Builds the card for an accepted name: by default a clone over the selected
    // material under this skill's name. Proxy cards override it.
    virtual Card *buildCard(const ActiveSkillRequest &request, const QString &name) const;

    int m_n;
    int m_baseAmount;

protected:
    QString declaredName(const ActiveSkillRequest &request) const;

private:
    QStringList listedNames() const;
    bool canDeclareListed(const ActiveSkillRequest &request, const QString &name) const;
    friend struct ActiveSkillRequest;
    // Recover UI-selected inputs from a produced card. Fixed native material
    // (for example a deck-top conversion) is not a second player selection.
    virtual QList<int> selectionIdsFromCard(const ActiveSkillRequest &request, const Card *card) const;
};

// Pins a nested response to a skill instance that already exists.
class BorrowedActivationScope
{
public:
    BorrowedActivationScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry);
    ~BorrowedActivationScope();

    BorrowedActivationScope(const BorrowedActivationScope &) = delete;
    BorrowedActivationScope &operator=(const BorrowedActivationScope &) = delete;
    BorrowedActivationScope(BorrowedActivationScope &&) = delete;
    BorrowedActivationScope &operator=(BorrowedActivationScope &&) = delete;

private:
    Room *m_room;
    ServerPlayer *m_player;
    QString m_selector;
    int m_previous;
};

class SkillPromptScope
{
public:
    SkillPromptScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry, const QVariantMap &prompt);

    static QVariantMap read(const Player *player, const SkillInstanceRef &entry);
    static void write(ServerPlayer *player, const SkillInstanceKey &key, const QVariantMap &prompt);

private:
    struct PromptState {
        ServerPlayer *player;
        SkillInstanceKey key;
        QVariant previous;
        ~PromptState();
    } m_prompt;
    BorrowedActivationScope m_activation; // Restore the mark before restoring the prompt.
};

class SkillResponsePromptScope
{
public:
    SkillResponsePromptScope(Room *room, ServerPlayer *player, const SkillInstanceRef &entry);

private:
    struct UseState {
        explicit UseState(RoomState *state);
        ~UseState();

        RoomState *state;
        CardUseStruct::CardUseReason reason;
        QString pattern;
    } m_useState;
    BorrowedActivationScope m_activation; // Restore the mark before restoring the room state.
};

class ZeroCardViewAsSkill : public ViewAsSkill
{
    Q_OBJECT

public:
    ZeroCardViewAsSkill(const QString &name);

    bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
    const Card *viewAs(const QList<const Card *> &cards) const;
    virtual const Card *viewAs() const = 0;
};

class OneCardViewAsSkill : public ViewAsSkill
{
    Q_OBJECT

public:
    OneCardViewAsSkill(const QString &name);

    bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
    const Card *viewAs(const QList<const Card *> &cards) const;

    virtual bool viewFilter(const Card *to_select) const;
    virtual const Card *viewAs(const Card *originalCard) const = 0;

protected:
    QString filter_pattern;
};

class FilterSkill : public OneCardViewAsSkill
{
    Q_OBJECT

public:
    FilterSkill(const QString &name);

private:
    friend class AiDecisionCoordinator;
    // Native isolated projection only: true/null means no match; a matching
    // result is a fresh caller-owned face. Never mutate Room or WrappedCard.
    virtual bool projectAIJudgmentCard(const Card *original, const Card *&filtered) const;
};

typedef QMap<ServerPlayer*, QStringList> TriggerList;

class TriggerSkill : public Skill
{
    Q_OBJECT

public:
    TriggerSkill(const QString &name);
    const ViewAsSkill *getViewAsSkill() const;
    QList<TriggerEvent> getTriggerEvents() const;

    virtual int getPriority(TriggerEvent event) const;
    virtual bool triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant data) const;
    virtual bool triggerable(const ServerPlayer *target, Room *room, TriggerEvent event) const;
    virtual bool triggerable(const ServerPlayer *target) const;
    virtual bool canWake(TriggerEvent event, ServerPlayer *player,QVariant data, Room *room) const;
    virtual void record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data, ServerPlayer *owner) const;
    virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data, ServerPlayer *owner) const;
    virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const = 0;
    virtual bool hasEvent(TriggerEvent event) const;
    virtual bool hasCan(ServerPlayer *target, ServerPlayer *owner) const;

    inline double getDynamicPriority() const
    {
        return dynamic_priority;
    }
    inline void setDynamicPriority(double value)
    {
        dynamic_priority = value;
    }

    inline bool isGlobal() const
    {
        return global;
    }

protected:
    const ViewAsSkill *view_as_skill;
    QList<TriggerEvent> events;
    bool global;

private:
    mutable double dynamic_priority;
};

class ScenarioRule : public TriggerSkill
{
    Q_OBJECT

public:
    ScenarioRule(Scenario *scenario);

    virtual int getPriority(TriggerEvent triggerEvent) const;
    virtual bool triggerable(const ServerPlayer *target) const;
};

class MasochismSkill : public TriggerSkill
{
    Q_OBJECT

public:
    MasochismSkill(const QString &name);

    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual void onDamaged(ServerPlayer *target, const DamageStruct &damage) const = 0;
};

class PhaseChangeSkill : public TriggerSkill
{
    Q_OBJECT

public:
    PhaseChangeSkill(const QString &name);

    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual bool onPhaseChange(ServerPlayer *player, Room *room) const = 0;
};

class DrawCardsSkill : public TriggerSkill
{
    Q_OBJECT

public:
    DrawCardsSkill(const QString &name, bool is_initial = false);

    virtual bool triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant data) const;
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual int getDrawNum(ServerPlayer *player, int n) const = 0;

protected:
    bool is_initial;
};

class GameStartSkill : public TriggerSkill
{
    Q_OBJECT

public:
    GameStartSkill(const QString &name);

    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual void onGameStart(ServerPlayer *player) const = 0;
};

class TriggerSkillV2 : public TriggerSkill, public AmountSkillV2
{
    Q_OBJECT

public:
    TriggerSkillV2(const QString &name);

    virtual bool prepareSource(Room *room, SkillContext &ctx) const;
    virtual bool isSourceAvailable(Room *room, const SkillContext &ctx) const;
    // Opt in to a verified removal event, without reviving a retired instance.
    virtual bool acceptsRemovalEvent(TriggerEvent, const QVariant &) const { return false; }

    // Opt-in selectors can supply exact sources and decision makers without a
    // second dispatcher. False keeps the ordinary owner-indexed collection.
    virtual bool collectTriggerContexts(TriggerEvent, Room *, ServerPlayer *, QVariant &,
                                        QList<SkillContext> &) const
    {
        m_defaultCollector.store(true, std::memory_order_relaxed);
        return false;
    }
    // False once this definition is known to keep the default collector above, so
    // the dispatcher skips the collect callback and its per-candidate bookkeeping.
    virtual bool canCollectTriggerContexts() const
    {
        return !m_defaultCollector.load(std::memory_order_relaxed);
    }
    virtual bool recordEvent(TriggerEvent, Room *, ServerPlayer *, QVariant &) const
    {
        m_defaultEventRecord.store(true, std::memory_order_relaxed);
        return false;
    }
    // Like the default collector, these flags describe the implementation,
    // never the result of a skill callback or a particular player's state.
    bool usesDefaultEventRecord() const { return m_defaultEventRecord.load(std::memory_order_relaxed); }
    bool usesDefaultRecord() const { return m_defaultRecord.load(std::memory_order_relaxed); }
    bool usesDefaultTriggerList() const { return m_defaultTriggerList.load(std::memory_order_relaxed); }
    virtual bool usesEventPriority() const { return false; }
    // A global skill whose record reads only the event, not its holder, records
    // once per dispatch instead of once per holder instance.
    bool recordsOncePerEvent() const { return m_recordOnce; }
    void setRecordOnce(bool once) { m_recordOnce = once; }
    // Per-instance record() is a no-op unless the event target is its owner.
    // This declaration never restricts recordEvent() or triggerable().
    bool recordsAtOwnerSeat() const { return m_recordAtOwnerSeat; }
    // Opt-in for recordEvent() implementations that consume the record pass
    // without doing anything when the notified seat lacks this definition.
    bool eventRecordRequiresOwner(TriggerEvent event) const {
        return m_eventRecordRequiresOwner
            && (m_ownerRecordTiming == NonTrigger || m_ownerRecordTiming == event);
    }
    // A holder-registered skill whose contexts resolve as rule timing, as a global
    // rule does: no trigger order choice and, if hidden or sourceless, no skill observer events.
    bool resolvesAsRule() const { return m_ruleResolution; }
    void setRuleResolution(bool rule) { m_ruleResolution = rule; }
    virtual ServerPlayer *triggerOrderPlayer(Room *, const SkillContext &ctx) const { return ctx.owner; }

    virtual TriggerList triggerable(TriggerEvent triggerEvent, Room *room,
                                     ServerPlayer *player, QVariant &data) const;
    virtual void record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                       SkillContext &ctx) const;
    virtual bool cost(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                      SkillContext &ctx) const;
    virtual bool pay(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                     SkillContext &ctx) const;
    // Runs instead of pay() when bypass_cost waived it; consumes the quota pay() would.
    virtual void payBypassed(TriggerEvent, Room *, ServerPlayer *, SkillContext &ctx) const { addUsage(ctx); }
    virtual bool effect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                        SkillContext &ctx) const;
    virtual bool effectTarget(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                              SkillContext &ctx, ServerPlayer *target) const;
    virtual bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                         QVariant &data, ServerPlayer *owner) const override;
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                 QVariant &data) const override;

    bool skillEffect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                      SkillContext &ctx, ServerPlayer *target) const;
    // Resurrection effects must opt in; ordinary effects require a living recipient.
    virtual bool allowsDeadTarget(const SkillContext &, const ServerPlayer *) const { return false; }

    virtual void willInvoke(SkillContext &ctx) const;
    virtual void targetConfirming(SkillContext &ctx) const;
    virtual void invoking(SkillContext &ctx) const;
    virtual void effect(SkillContext &ctx) const;
    virtual void effectFinished(SkillContext &ctx) const;

    virtual int getBaseAmount() const;
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    int getEffectiveAmount(const SkillContext &ctx) const;

    static QString parseSkillName(const QString &fullName, QString *source = NULL,
                                   QString *target = NULL, int *multiplier = NULL,
                                   int *instanceId = NULL);

    virtual void onShimingSuccess(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const {}
    virtual void onShimingFail(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const {}

protected:
    int m_baseAmount;
    bool m_recordOnce = false;
    bool m_recordAtOwnerSeat = false;
    bool m_eventRecordRequiresOwner = false;
    // NonTrigger covers every subscribed event. A named timing leaves the
    // other events' ordinary per-instance passes and charges intact.
    TriggerEvent m_ownerRecordTiming = NonTrigger;
    bool m_ruleResolution = false;

private:
    mutable std::atomic<bool> m_defaultCollector{false};
    mutable std::atomic<bool> m_defaultEventRecord{false};
    mutable std::atomic<bool> m_defaultRecord{false};
    mutable std::atomic<bool> m_defaultTriggerList{false};
};

class RetrialSkill : public TriggerSkill
{
    Q_OBJECT
        
public:
    RetrialSkill(const QString &name, bool exchange = false);

    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual const Card *onRetrial(ServerPlayer *player, JudgeStruct *judge) const = 0;

private:
    bool exchange;
};

class SPConvertSkill : public GameStartSkill
{
    Q_OBJECT

public:
    SPConvertSkill(const QString &from, const QString &to);

    bool triggerable(const ServerPlayer *target) const;
    void onGameStart(ServerPlayer *player) const;

private:
    QString from, to;
    QStringList to_list;
};

class ProhibitSkill : public Skill
{
    Q_OBJECT

public:
    ProhibitSkill(const QString &name);

    virtual bool isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const = 0;
};

class ProhibitSkillV2 : public ProhibitSkill
{
public:
    explicit ProhibitSkillV2(const QString &name);

    virtual bool isProhibited(const ProhibitSkillContext &context) const = 0;
    // Unscoped legacy calls must not bypass holder/instance availability checks.
    bool isProhibited(const Player *, const Player *, const Card *,
                      const QList<const Player *> & = QList<const Player *>()) const final override;
    CorrectSkillHolderSelector getHolderSelector() const { return m_holderSelector; }
    void setHolderSelector(CorrectSkillHolderSelector selector);
    // System only: primary = from, secondary = to.
    const CorrectSkillGate &getGate() const { return m_gate; }
    bool setGate(const QStringList &atoms) { return m_gate.setAtoms(atoms); }

private:
    CorrectSkillHolderSelector m_holderSelector;
    CorrectSkillGate m_gate;
};

class ProhibitPindianSkill : public Skill
{
    Q_OBJECT

public:
    ProhibitPindianSkill(const QString &name);

    virtual bool isPindianProhibited(const Player *from, const Player *to) const = 0;
};

class DistanceSkill : public Skill
{
    Q_OBJECT

public:
    DistanceSkill(const QString &name);

    virtual int getCorrect(const Player *from, const Player *to) const;
    virtual int getFixed(const Player *from, const Player *to) const;
};

class ShowDistanceSkill : public ViewAsSkillV2
{
public:
    explicit ShowDistanceSkill(const QString &name);
    bool canActivate(const ActiveSkillRequest &request) const override;
    TargetMode targetMode() const override { return NoTarget; }
    bool willThrowSelectedCards() const override { return false; }
    const Card *createCard(const ActiveSkillRequest &request) const override;
};

class DistanceSkillV2 : public DistanceSkill, public AmountSkillV2
{
public:
    explicit DistanceSkillV2(const QString &name);
    const ViewAsSkillV2 *getViewAsSkill() const { return m_reveal.get(); }

    virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
    virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
    int getBaseAmount() const override { return m_baseAmount; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    CorrectSkillHolderSelector getHolderSelector() const { return m_holderSelector; }
    void setHolderSelector(CorrectSkillHolderSelector selector);
    const CorrectSkillGate &getGate() const { return m_gate; }
    bool setGate(const QStringList &atoms) { return m_gate.setAtoms(atoms); }

protected:
    int m_baseAmount;
    CorrectSkillHolderSelector m_holderSelector;
    CorrectSkillGate m_gate;

private:
    // QObject parenting would register the entry as a second same-name skill.
    std::unique_ptr<ShowDistanceSkill> m_reveal;
};

class MaxCardsSkill : public Skill
{
    Q_OBJECT

public:
    MaxCardsSkill(const QString &name);

    virtual int getExtra(const Player *target) const;
    virtual int getExtra(const Player *target, MaxCardsType::MaxCardsCount type) const;
    virtual int getFixed(const Player *target) const;
};

class MaxCardsSkillV2 : public MaxCardsSkill, public AmountSkillV2
{
public:
    explicit MaxCardsSkillV2(const QString &name);

    virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
    virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
    int getBaseAmount() const override { return m_baseAmount; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    CorrectSkillHolderSelector getHolderSelector() const { return m_holderSelector; }
    void setHolderSelector(CorrectSkillHolderSelector selector);
    const CorrectSkillGate &getGate() const { return m_gate; }
    bool setGate(const QStringList &atoms) { return m_gate.setAtoms(atoms); }

protected:
    int m_baseAmount;
    CorrectSkillHolderSelector m_holderSelector;
    CorrectSkillGate m_gate;
};

class TargetModSkill : public Skill
{
    Q_OBJECT

public:
    enum ModType
    {
        Residue,
        DistanceLimit,
        ExtraTarget
    };
    Q_ENUM(ModType)

    TargetModSkill(const QString &name);
    virtual QString getPattern() const;

    virtual int getResidueNum(const Player *from, const Card *card, const Player *to) const;
    virtual int getDistanceLimit(const Player *from, const Card *card, const Player *to) const;
    virtual int getExtraTargetNum(const Player *from, const Card *card) const;
    // A skill, rather than a card subclass, declares when its hidden source is required.
    virtual bool requiresShowForUse(const CardUseStruct &use) const;

protected:
    QString pattern;
};

class TargetModSkillV2 : public TargetModSkill, public AmountSkillV2
{
public:
    explicit TargetModSkillV2(const QString &name, const QString &pattern = "Slash");

    virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
    virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
    int getBaseAmount() const override { return m_baseAmount; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    CorrectSkillHolderSelector getHolderSelector() const { return m_holderSelector; }
    void setHolderSelector(CorrectSkillHolderSelector selector);
    const CorrectSkillGate &getGate() const { return m_gate; }
    bool setGate(const QStringList &atoms) { return m_gate.setAtoms(atoms); }

protected:
    int m_baseAmount;
    CorrectSkillHolderSelector m_holderSelector;
    CorrectSkillGate m_gate;
};

class SlashNoDistanceLimitSkill : public TargetModSkill
{
    Q_OBJECT

public:
    SlashNoDistanceLimitSkill(const QString &skill_name);

    int getDistanceLimit(const Player *from, const Card *card, const Player *to) const;

protected:
    QString name;
};

class InvaliditySkill : public Skill
{
    Q_OBJECT

public:
    InvaliditySkill(const QString &skill_name);

    virtual bool isSkillValid(const Player *player, const Skill *skill) const = 0;

    // Required by invalidity-gate.h; mirrors the dynamic property of the same name and avoids a property() lookup on every query.
    const QString &gateMark() const { return m_gateMark; }
    const QString &gateMarkPrefix() const { return m_gateMarkPrefix; }
    const QString &gateCurrentSiblingSkill() const { return m_gateCurrentSiblingSkill; }

protected:
    bool event(QEvent *event) override;

private:
    QString m_gateMark;
    QString m_gateMarkPrefix;
    QString m_gateCurrentSiblingSkill;
};

class AttackRangeSkill : public Skill
{
    Q_OBJECT

public:
    AttackRangeSkill(const QString &name);

    virtual int getExtra(const Player *target, bool include_weapon) const;
    virtual int getFixed(const Player *target, bool include_weapon) const;
    //virtual bool inRange(const Player *from, const Player *to) const;
};

class AttackRangeSkillV2 : public AttackRangeSkill, public AmountSkillV2
{
public:
    explicit AttackRangeSkillV2(const QString &name);

    virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
    virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
    int getBaseAmount() const override { return m_baseAmount; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    CorrectSkillHolderSelector getHolderSelector() const { return m_holderSelector; }
    void setHolderSelector(CorrectSkillHolderSelector selector);
    const CorrectSkillGate &getGate() const { return m_gate; }
    bool setGate(const QStringList &atoms) { return m_gate.setAtoms(atoms); }

protected:
    int m_baseAmount;
    CorrectSkillHolderSelector m_holderSelector;
    CorrectSkillGate m_gate;
};

class ViewAsEquipSkill : public Skill
{
    Q_OBJECT

public:
    ViewAsEquipSkill(const QString &name);

    virtual QString viewAsEquip(const Player *target) const;
};

class CardLimitSkill : public Skill
{
    Q_OBJECT

public:
    CardLimitSkill(const QString &name);

    virtual QString limitList(const Player *target) const;
    virtual QString limitPattern(const Player *target) const;
    virtual QString limitReason(const Player *target) const;
    virtual QString limitList(const Player *target, const Card *card) const;
    virtual QString limitPattern(const Player *target, const Card *card) const;
    virtual QString limitReason(const Player *target, const Card *card) const;
};

class DetachEffectSkill : public TriggerSkill
{
    Q_OBJECT

public:
    DetachEffectSkill(const QString &skillname, const QString &pilename = "");

    bool triggerable(const ServerPlayer *target) const;
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    virtual void onSkillDetached(Room *room, ServerPlayer *player) const;

private:
    QString name, pile_name;
};

class WeaponSkill : public TriggerSkill
{
    Q_OBJECT

public:
    WeaponSkill(const QString &name);

    virtual bool triggerable(const ServerPlayer *target) const;
    virtual bool isEquipSkill() const override;
};

class ArmorSkill : public TriggerSkill
{
    Q_OBJECT

public:
    ArmorSkill(const QString &name);

    virtual bool triggerable(const ServerPlayer *target) const;
    virtual bool isEquipSkill() const override;
};

class TreasureSkill : public TriggerSkill
{
    Q_OBJECT

public:
    TreasureSkill(const QString &name);

    virtual bool triggerable(const ServerPlayer *target) const;
    virtual bool isEquipSkill() const override;
};

// Equipment owns source admission; the dispatcher only runs the V2 lifecycle.
class EquipSkillV2 : public TriggerSkillV2
{
public:
    EquipSkillV2(const QString &name, const QString &equipmentName);
    bool isEquipSkill() const override { return true; }
    bool prepareSource(Room *room, SkillContext &ctx) const override;
    bool isSourceAvailable(Room *room, const SkillContext &ctx) const override;

protected:
    // Opt in only when the selector validates a movement or card continuation.
    virtual bool usesEventSource(const SkillContext &) const { return false; }
    QString m_equipmentName;
};

class WeaponSkillV2 : public EquipSkillV2
{
public:
    explicit WeaponSkillV2(const QString &name, const QString &equipmentName = QString());
    bool triggerable(const ServerPlayer *target) const override;
    TriggerList triggerable(TriggerEvent event, Room *room, ServerPlayer *target,
                            QVariant &data) const override;
};

class ArmorSkillV2 : public EquipSkillV2
{
public:
    explicit ArmorSkillV2(const QString &name, const QString &equipmentName = QString());
    bool triggerable(const ServerPlayer *target) const override;
    TriggerList triggerable(TriggerEvent event, Room *room, ServerPlayer *target,
                            QVariant &data) const override;
};

class TreasureSkillV2 : public EquipSkillV2
{
public:
    explicit TreasureSkillV2(const QString &name, const QString &equipmentName = QString());
    bool triggerable(const ServerPlayer *target) const override;
    TriggerList triggerable(TriggerEvent event, Room *room, ServerPlayer *target,
                            QVariant &data) const override;
};

class MarkAssignSkill : public GameStartSkill
{
    Q_OBJECT

public:
    MarkAssignSkill(const QString &mark, int n);

    void onGameStart(ServerPlayer *player) const;

private:
    QString mark_name;
    int n;
};

class PreSelectionMetaSkill : public Skill
{
    Q_OBJECT

public:
    PreSelectionMetaSkill(const QString &name);

    virtual QStringList onGeneralChoosing(Room *room, ServerPlayer *player,
                                          QStringList generals, const QString &reason) const;
    virtual void onGeneralNotChosen(Room *room, ServerPlayer *player,
                                    const QStringList &generals, const QString &chosen,
                                    const QString &reason) const;

    QString getActiveSkills() const;

protected:
    QString active_skills;
};

class AnytimeSkill : public Skill
{
    Q_OBJECT

public:
    AnytimeSkill(const QString &name);

    virtual bool canTrigger(ServerPlayer *player) const;
    virtual bool onTrigger(Room *room, ServerPlayer *player) const;

    inline bool isAnytime() const { return true; }
};

class BattleArraySkill : public TriggerSkill
{
    Q_OBJECT

public:
    BattleArraySkill(const QString &name, const QString &arrayType);

    virtual void summonFriends(ServerPlayer *player) const;

    inline QString getArrayType() const { return array_type; }

private:
    QString array_type;
};

class ArraySummonSkill : public ZeroCardViewAsSkill
{
    Q_OBJECT

public:
    explicit ArraySummonSkill(const QString &name);

    const Card *viewAs() const override;
    bool isEnabledAtPlay(const Player *player) const override;
};

#endif
