#ifndef _LUA_WRAPPER_H
#define _LUA_WRAPPER_H

//#include "skill.h"
#include "lua-runtime.h"
#include "standard.h"

struct lua_State;

// Lua debugging: add the Lua call stack (file and line) to an error message.
// The original error must be on top; this helper pushes and pops only its traceback.
QString luaErrorWithTraceback(lua_State *L, const char *fallback = nullptr);

class LuaTriggerSkill : public TriggerSkill
{
    Q_OBJECT

public:
    LuaTriggerSkill(const QString &name, Frequency frequency, const QString &limit_mark, bool change_skill, bool limited_skill, bool hide_skill,
                    bool shiming_skill, const QString &waked_skills);
    inline void addEvent(TriggerEvent triggerEvent)
    {
        events << triggerEvent;
    }
    inline void setViewAsSkill(ViewAsSkill *view_as_skill)
    {
        this->view_as_skill = view_as_skill;
    }
    inline void setGlobal(bool global)
    {
        this->global = global;
    }
    inline void insertPriorityTable(TriggerEvent triggerEvent, int priority)
    {
        priority_table[triggerEvent] = priority;
    }
    inline void setGuhuoDialog(const QString &type)
    {
        this->guhuo_type = type;
    }
    inline void setJuguanDialog(const QString &type)
    {
        this->juguan_type = type;
    }
    inline void setTiansuanDialog(const QString &type)
    {
        this->tiansuan_type = type;
    }
    inline void setWakedSkills(const QString &waked_skills)
    {
        this->waked_skills = waked_skills;
    }

    SkillDialogInfo getDialogInfo() const override;

    Frequency getFrequency(const Player *target) const;
    int getPriority(TriggerEvent triggerEvent) const;

    bool triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant data) const;
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;
    bool canWake(TriggerEvent triggerEvent, ServerPlayer *player, QVariant &data, Room *room) const;

    LuaFunction on_trigger;
    LuaFunction can_trigger;
    LuaFunction dynamic_frequency;
    LuaFunction can_wake;

    int priority;

protected:
    QMap<TriggerEvent, int> priority_table;
    QString guhuo_type;
    QString juguan_type;
    QString tiansuan_type;
};

class LuaTriggerSkillV2 : public TriggerSkillV2
{
    Q_OBJECT

public:
    LuaTriggerSkillV2(const QString &name, Frequency frequency, const QString &limit_mark);
    LuaTriggerSkillV2(const char *name, Frequency frequency, const char *limit_mark);
    inline void addEvent(TriggerEvent triggerEvent)
    {
        events << triggerEvent;
    }
    inline void setViewAsSkill(ViewAsSkill *view_as_skill)
    {
        this->view_as_skill = view_as_skill;
    }
    inline void setGlobal(bool global)
    {
        this->global = global;
    }
    inline void setBaseAmount(int amount)
    {
        m_baseAmount = amount;
    }
    inline void setLimitScope(Skill::LimitScope scope)
    {
        m_limitScope = scope;
    }
    inline void setMaxUsageLimit(int limit)
    {
        m_maxUsageLimit = limit;
    }
    inline void setPhaseNameStr(const QString &phase_name)
    {
        Skill::setPhaseName(phase_name);
    }
    inline void setShimingSkill(bool shiming)
    {
        shiming_skill = shiming;
    }
    inline void setWakedSkills(const QString &waked_skills)
    {
        this->waked_skills = waked_skills;
    }
    inline void setChangeSkill(bool change)
    {
        change_skill = change;
    }
    inline void setHideSkill(bool hide)
    {
        hide_skill = hide;
    }
    inline void setGuhuoDialog(const QString &type)
    {
        this->guhuo_type = type;
    }
    inline void setJuguanDialog(const QString &type)
    {
        this->juguan_type = type;
    }
    inline void setTiansuanDialog(const QString &type)
    {
        this->tiansuan_type = type;
    }
    inline void insertPriorityTable(TriggerEvent triggerEvent, int priority)
    {
        priority_table[triggerEvent] = priority;
    }

    SkillDialogInfo getDialogInfo() const override;

    void setRule(bool rule) { m_rule = rule; if (rule) global = true; }
    bool collectTriggerContexts(TriggerEvent event, Room *room, ServerPlayer *player,
                                QVariant &data, QList<SkillContext> &contexts) const override;
    bool recordEvent(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const override;
    bool usesEventPriority() const override { return m_rule; }
    bool canCollectTriggerContexts() const override { return m_rule; }
    bool prepareSource(Room *room, SkillContext &ctx) const override;
    bool isSourceAvailable(Room *room, const SkillContext &ctx) const override;

    virtual int getPriority() const;
    virtual int getPriority(TriggerEvent triggerEvent) const;
    virtual Frequency getFrequency(const Player *target) const;
    virtual Skill::LimitScope getLimitScope() const override;
    virtual SkillInstanceRef getUsageRef(const SkillContext &ctx) const override;
    virtual int getMaxUsageLimit(const SkillContext &ctx) const override;

    virtual TriggerList triggerable(TriggerEvent triggerEvent, Room *room,
                                     ServerPlayer *player, QVariant &data) const override;
    virtual void record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                       SkillContext &ctx) const override;
    virtual bool cost(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                      SkillContext &ctx) const override;
    virtual bool pay(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                     SkillContext &ctx) const override;
    virtual bool effect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                        SkillContext &ctx) const override;
    virtual bool effectTarget(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                              SkillContext &ctx, ServerPlayer *target) const override;
    virtual void willInvoke(SkillContext &ctx) const override;
    virtual void targetConfirming(SkillContext &ctx) const override;
    virtual void invoking(SkillContext &ctx) const override;
    virtual void effect(SkillContext &ctx) const override;
    virtual void effectFinished(SkillContext &ctx) const override;
    virtual bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                         QVariant &data, ServerPlayer *owner) const override;
    virtual bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                          QVariant &data) const override;
    void onTurnBroken(const char *function_name, TriggerEvent triggerEvent, Room *room,
                      ServerPlayer *player, SkillContext &ctx) const;
    virtual bool checkCustomUsage(const SkillContext &ctx) const override;
    virtual void addUsage(const SkillContext &ctx) const override;

    void onShimingSuccess(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const override;
    void onShimingFail(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const override;

    LuaFunction on_record;
    LuaFunction can_trigger;
    LuaFunction on_cost;
    LuaFunction on_pay;
    LuaFunction on_effect;
    LuaFunction on_effect_target;
    LuaFunction on_turn_broken;
    LuaFunction check_custom_usage;
    LuaFunction on_add_usage;
    LuaFunction get_usage_ref;
    LuaFunction on_willInvoke;
    LuaFunction on_targetConfirming;
    LuaFunction on_invoking;
    LuaFunction on_effectContext;
    LuaFunction on_effectFinished;
    LuaFunction dynamic_frequency;
    LuaFunction on_shiming_success;
    LuaFunction on_shiming_fail;

    int priority;

protected:
    QString guhuo_type;
    QString juguan_type;
    QString tiansuan_type;
    QMap<TriggerEvent, int> priority_table;
    Skill::LimitScope m_limitScope;
    int m_maxUsageLimit;
    bool m_rule = false;
};

// Equipment uses the native source authority, including exact virtual grants.
class LuaEquipSkillV2 : public EquipSkillV2
{
public:
    LuaEquipSkillV2(const char *name, const char *equipment, const char *equipmentType, Frequency frequency);
    void addEvent(TriggerEvent event) { events << event; }
    void setGlobal(bool value) { global = value; }
    void setViewAsSkill(ViewAsSkill *skill) { view_as_skill = skill; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    void insertPriorityTable(TriggerEvent event, int value) { m_priorities[event] = value; }
    void setMovementSource(bool enabled) { m_movementSource = enabled; }
    int getPriority(TriggerEvent event) const override { return m_priorities.value(event, priority); }
    bool triggerable(const ServerPlayer *player) const override;
    TriggerList triggerable(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const override;
    void record(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const override;
    bool cost(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const override;
    bool pay(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const override;
    bool effect(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const override;
    bool effectTarget(TriggerEvent event, Room *room, ServerPlayer *player,
                      SkillContext &ctx, ServerPlayer *target) const override;
    void onTurnBroken(const char *callback, TriggerEvent event, Room *room,
                      ServerPlayer *player, SkillContext &ctx) const;
    LuaFunction can_trigger;
    LuaFunction on_record;
    LuaFunction on_cost;
    LuaFunction on_pay;
    LuaFunction on_effect;
    LuaFunction on_effect_target;
    LuaFunction on_turn_broken;
    int priority = 2;

protected:
    bool usesEventSource(const SkillContext &ctx) const override;
    QString m_equipmentType;
    QMap<TriggerEvent, int> m_priorities;
    bool m_movementSource = false;
};

class LuaScenarioRule : public ScenarioRule
{
    Q_OBJECT

public:
    static const QString &S_EXTRA_OPTION_RANDOM_ROLES;
    static const QString &S_EXTRA_OPTION_REST_IN_DISCARD_PILE;

    LuaScenarioRule(Scenario *scenario);

    inline void addEvent(TriggerEvent triggerEvent)
    {
        events << triggerEvent;
    }
    inline void setGlobal(bool global)
    {
        this->global = global;
    }
    inline void insertPriorityTable(TriggerEvent triggerEvent, int priority)
    {
        priority_table[triggerEvent] = priority;
    }

    bool triggerable(const ServerPlayer *target) const;
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const;

    LuaFunction can_trigger;
    LuaFunction on_trigger;

    int priority;
protected:
    QMap<TriggerEvent, int> priority_table;
};

class LuaProhibitSkill : public ProhibitSkill
{
    Q_OBJECT

public:
    LuaProhibitSkill(const QString &name, Frequency frequency);

    bool isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const;
    // Equipment prohibitions are not EquipSkillV2, but still need the equip invalidity exemption.
    void setEquipSkill(bool enabled) { m_equipSkill = enabled; }
    bool isEquipSkill() const override { return m_equipSkill; }

    LuaFunction is_prohibited;

private:
    bool m_equipSkill = false;
};

class LuaProhibitSkillV2 : public ProhibitSkillV2
{
public:
    LuaProhibitSkillV2(const QString &name, Frequency frequency);

    using ProhibitSkillV2::isProhibited;
    bool isProhibited(const ProhibitSkillContext &context) const override;

    LuaFunction is_prohibited;
};

class LuaProhibitPindianSkill : public ProhibitPindianSkill
{
    Q_OBJECT

public:
    LuaProhibitPindianSkill(const QString &name, Frequency frequency);

    bool isPindianProhibited(const Player *from, const Player *to) const;

    LuaFunction is_pindianprohibited;
};

class LuaViewAsSkill : public ViewAsSkill
{
    Q_OBJECT

public:
    LuaViewAsSkill(const QString &name, const QString &response_pattern, bool response_or_use, const QString &expand_pile,
                   Frequency frequency, const QString &limit_mark);

    bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
    const Card *viewAs(const QList<const Card *> &cards) const;

    bool shouldBeVisible(const Player *player) const;

    inline void setGuhuoDialog(const QString &type)
    {
        this->guhuo_type = type;
    }
    inline void setJuguanDialog(const QString &type)
    {
        this->juguan_type = type;
    }
    inline void setTiansuanDialog(const QString &type)
    {
        this->tiansuan_type = type;
    }
    inline void setWakedSkills(const QString &waked_skills)
    {
        this->waked_skills = waked_skills;
    }

    LuaFunction view_filter;
    LuaFunction view_as;

    LuaFunction should_be_visible;

    LuaFunction enabled_at_play;
    LuaFunction enabled_at_response;
    LuaFunction enabled_at_nullification;

    bool isEnabledAtPlay(const Player *player) const;
    bool isEnabledAtResponse(const Player *player, const QString &pattern) const;
    bool isEnabledAtNullification(const ServerPlayer *player) const;
    SkillDialogInfo getDialogInfo() const override;
private:
    QString guhuo_type;
    QString juguan_type;
    QString tiansuan_type;
};

class LuaViewAsSkillV2 : public ViewAsSkillV2
{
public:
    LuaViewAsSkillV2(const QString &name, Frequency frequency, const QString &limit_mark);
    bool isEquipSkill() const override;
    void setHistoryKey(const QString &key) { m_historyKey = key; }
    QString historyKey(const ActiveSkillRequest &request) const override
    {
        return m_historyKey.isEmpty() ? ViewAsSkillV2::historyKey(request) : m_historyKey;
    }

    bool canActivate(const ActiveSkillRequest &request) const;
    bool canSelectCard(const ActiveSkillRequest &request, const Card *candidate) const;
    bool cardSelectionFeasible(const ActiveSkillRequest &request) const;
    const Card *createCard(const ActiveSkillRequest &request) const;
    bool willThrowSelectedCards() const;
    bool cost(Room *room, SkillContext &context, const ActiveSkillRequest &request) const;
    bool pay(Room *room, SkillContext &context, const ActiveSkillRequest &request) const;
    bool canSelectTarget(const ActiveSkillRequest &request, const QList<const Player *> &selected,
                         const Player *candidate) const;
    bool targetsFeasible(const ActiveSkillRequest &request, const QList<const Player *> &selected) const;
    EffectFlow effect(SkillContext &context) const;
    EffectFlow effectOnTarget(SkillContext &context, ServerPlayer *target) const;
    EffectFlow effectOnTargetGroup(SkillContext &context, const QList<ServerPlayer *> &targets) const;
    TargetMode targetMode() const;
    TargetEffectMode targetEffectMode() const;
    SkillDialogInfo getDialogInfo() const override;

    void setTargetMode(TargetMode mode) { m_targetMode = mode; }
    void setTargetEffectMode(TargetEffectMode mode) { m_targetEffectMode = mode; }
    void setWillThrowSelectedCards(bool willThrow) { m_willThrowSelectedCards = willThrow; }
    void setChangeSkill(bool change) { change_skill = change; }
    void setBaseAmount(int amount) { m_baseAmount = amount; }
    void setLimitScope(Skill::LimitScope scope) { m_limitScope = scope; }
    void setMaxUsageLimit(int limit) { m_maxUsageLimit = limit; }
    void setPhaseNameStr(const QString &phase_name) { Skill::setPhaseName(phase_name); }
    void setGuhuoDialog(const QString &type) { guhuo_type = type; }
    void setJuguanDialog(const QString &type) { juguan_type = type; }
    void setTiansuanDialog(const QString &type) { tiansuan_type = type; }

    Skill::LimitScope getLimitScope() const override { return m_limitScope; }
    SkillInstanceRef getUsageRef(const SkillContext &ctx) const override;
    SkillInstanceRef getAmountRef(const SkillContext &ctx) const override;
    int getMaxUsageLimit(const SkillContext &ctx) const override { Q_UNUSED(ctx); return m_maxUsageLimit; }

    LuaFunction can_activate;
    LuaFunction can_select_card;
    LuaFunction card_selection_feasible;
    LuaFunction create_card;
    LuaFunction on_cost;
    LuaFunction on_pay;
    LuaFunction can_select_target;
    LuaFunction targets_feasible;
    LuaFunction on_effect;
    LuaFunction on_effect_target;
    LuaFunction on_effect_target_group;
    LuaFunction get_usage_ref;
    LuaFunction get_amount_ref;
    // Guhuo-style hooks (guhuo_type): extra declaration rule and a custom card build.
    LuaFunction allow_declaration;
    LuaFunction build_card;

protected:
    bool allowDeclaration(const Player *player, const QString &name) const override;
    Card *buildCard(const ActiveSkillRequest &request, const QString &name) const override;

private:
    TargetMode m_targetMode;
    TargetEffectMode m_targetEffectMode;
    bool m_willThrowSelectedCards;
    Skill::LimitScope m_limitScope;
    int m_maxUsageLimit;
    QString m_historyKey;
    QString guhuo_type;
    QString juguan_type;
    QString tiansuan_type;
};

class LuaFilterSkill : public FilterSkill
{
    Q_OBJECT

public:
    LuaFilterSkill(const QString &name, Frequency frequency);

    bool viewFilter(const Card *to_select) const;
    const Card *viewAs(const Card *originalCard) const;

    LuaFunction view_filter;
    LuaFunction view_as;
};

class LuaDistanceSkill : public DistanceSkill
{
    Q_OBJECT

public:
    LuaDistanceSkill(const QString &name, Frequency frequency);

    int getCorrect(const Player *from, const Player *to) const;
    int getFixed(const Player *from, const Player *to) const;

    LuaFunction correct_func;
    LuaFunction fixed_func;
};

class LuaDistanceSkillV2 : public DistanceSkillV2
{
public:
    LuaDistanceSkillV2(const QString &name, Frequency frequency);

    CorrectSkillResult getCorrection(const CorrectSkillContext &context) const override;
    CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const override;

    LuaFunction correct_func;
    LuaFunction fixed_func;
};

class LuaMaxCardsSkill : public MaxCardsSkill
{
    Q_OBJECT

public:
    LuaMaxCardsSkill(const QString &name, Frequency frequency);

    int getExtra(const Player *target) const;
    int getFixed(const Player *target) const;

    LuaFunction extra_func;
    LuaFunction fixed_func;
};

class LuaMaxCardsSkillV2 : public MaxCardsSkillV2
{
public:
    LuaMaxCardsSkillV2(const QString &name, Frequency frequency);

    CorrectSkillResult getCorrection(const CorrectSkillContext &context) const override;
    CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const override;

    LuaFunction correct_func;
    LuaFunction fixed_func;
};

class LuaTargetModSkill : public TargetModSkill
{
    Q_OBJECT

public:
    LuaTargetModSkill(const QString &name, const QString &pattern, Frequency frequency);

    int getResidueNum(const Player *from, const Card *card, const Player *to) const;
    int getDistanceLimit(const Player *from, const Card *card, const Player *to) const;
    int getExtraTargetNum(const Player *from, const Card *card) const;

    LuaFunction residue_func;
    LuaFunction distance_limit_func;
    LuaFunction extra_target_func;
};

class LuaTargetModSkillV2 : public TargetModSkillV2
{
public:
    LuaTargetModSkillV2(const QString &name, const QString &pattern, Frequency frequency);

    CorrectSkillResult getCorrection(const CorrectSkillContext &context) const override;

    LuaFunction correct_func;
};

class LuaInvaliditySkill : public InvaliditySkill
{
    Q_OBJECT

public:
    LuaInvaliditySkill(const QString &name, Frequency frequency);

    bool isSkillValid(const Player *player, const Skill *skill) const;

    LuaFunction skill_valid;
};

class LuaAttackRangeSkill : public AttackRangeSkill
{
    Q_OBJECT

public:
    LuaAttackRangeSkill(const QString &name, Frequency frequency);

    int getExtra(const Player *target, bool include_weapon) const;
    int getFixed(const Player *target, bool include_weapon) const;

    LuaFunction extra_func;
    LuaFunction fixed_func;
};

class LuaAttackRangeSkillV2 : public AttackRangeSkillV2
{
public:
    LuaAttackRangeSkillV2(const QString &name, Frequency frequency);

    CorrectSkillResult getCorrection(const CorrectSkillContext &context) const override;
    CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const override;

    LuaFunction correct_func;
    LuaFunction fixed_func;
};

class LuaViewAsEquipSkill : public ViewAsEquipSkill
{
    Q_OBJECT

public:
    LuaViewAsEquipSkill(const QString &name, Frequency frequency);

    QString viewAsEquip(const Player *target) const;

    LuaFunction view_as_equip;
};

class LuaCardLimitSkill : public CardLimitSkill
{
    Q_OBJECT

public:
    LuaCardLimitSkill(const QString &name, Frequency frequency);

    QString limitList(const Player *target, const Card *card) const;
    QString limitPattern(const Player *target, const Card *card) const;
    QString limitReason(const Player *target, const Card *card) const;

    LuaFunction limit_list;
    LuaFunction limit_pattern;
    LuaFunction limit_reason;
};

class LuaPreSelectionMetaSkill : public PreSelectionMetaSkill
{
    Q_OBJECT

public:
    LuaPreSelectionMetaSkill(const QString &name, const QString &active_skills);

    virtual QStringList onGeneralChoosing(Room *room, ServerPlayer *player,
                                          QStringList generals, const QString &reason) const;
    virtual void onGeneralNotChosen(Room *room, ServerPlayer *player,
                                    const QStringList &generals, const QString &chosen,
                                    const QString &reason) const;

    LuaFunction on_general_choosing;
    LuaFunction on_general_not_chosen;
};

class LuaAnytimeSkill : public AnytimeSkill
{
    Q_OBJECT

public:
    LuaAnytimeSkill(const QString &name, Frequency frequency);

    virtual bool canTrigger(ServerPlayer *player) const;
    virtual bool onTrigger(Room *room, ServerPlayer *player) const;

    LuaFunction can_trigger;
    LuaFunction on_trigger;
};

class LuaBattleArraySkill : public BattleArraySkill
{
    Q_OBJECT

public:
    LuaBattleArraySkill(const QString &name, const QString &arrayType, Frequency frequency);

    virtual void summonFriends(ServerPlayer *player) const;

    LuaFunction on_summon;
};

inline QStringList luaCardKindOfNames(const QStringList &classNames,
                                      const QStringList &baseNames,
                                      const QStringList &extraNames = QStringList())
{
    QStringList names = classNames;
    names << QStringLiteral("LuaCard") << extraNames << baseNames;
    names.removeAll(QString());
    names.removeDuplicates();
    return names;
}

class LuaSkillCard : public SkillCard
{
    Q_OBJECT

public:
    LuaSkillCard(const QString &name, const QString &skillName);
    LuaSkillCard *clone() const;
    const QString &authorSkillName() const { return m_skillName; }
    void registerPrototype();
    static bool hasLocalPrototype(const QString &name);
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }
    inline void setWillThrow(bool will_throw)
    {
        this->will_throw = will_throw;
    }
    inline void setCanRecast(bool can_recast)
    {
        this->can_recast = can_recast;
    }
    inline void setHandlingMethod(Card::HandlingMethod handling_method)
    {
        this->handling_method = handling_method;
    }
    inline void setMute(bool mute)
    {
        this->mute = mute;
    }

    // member functions that do not expose to Lua interpreter
    static LuaSkillCard *Parse(const QString &str);

    QString toString(bool hidden = false) const;

    // these functions are defined at swig/luaskills.i
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;
    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    void onUse(Room *room, CardUseStruct &card_use) const;
    void use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const;
    void onEffect(CardEffectStruct &effect) const;
    const Card *validate(CardUseStruct &cardUse) const;
    const Card *validateInResponse(ServerPlayer *user) const;

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction about_to_use;
    LuaFunction on_use;
    LuaFunction on_effect;
    LuaFunction on_validate;
    LuaFunction on_validate_in_response;
};

class LuaBasicCard : public BasicCard
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaBasicCard(Card::Suit suit, int number, const QString &obj_name, const QString &class_name, const QString &subtype);
    LuaBasicCard *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }
    inline void setCanRecast(bool can_recast)
    {
        this->can_recast = can_recast;
    }

    // member functions that do not expose to Lua interpreter

    void onUse(Room *room, CardUseStruct &card_use) const;
    void onEffect(CardEffectStruct &effect) const;
    void use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const;

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;
    bool isAvailable(const Player *player) const;

    inline QString getClassName() const
    {
		return class_names.first();
    }
    inline QString getSubtype() const
    {
        return subtype;
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType,"LuaCard") == 0
		|| class_names.contains(QString(cardType))
		|| BasicCard::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, BasicCard::getKindOfNames());
    }
    const Card *validate(CardUseStruct &cardUse) const;
    const Card *validateInResponse(ServerPlayer *user) const;

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction about_to_use;
    LuaFunction on_use;
    LuaFunction on_effect;
    LuaFunction on_validate;
    LuaFunction on_validate_in_response;

private:
    QStringList class_names;
	QString class_name, subtype;
};

class LuaTrickCard : public TrickCard
{
    Q_OBJECT

public:
    enum SubClass
    {
        TypeNormal, TypeSingleTargetTrick, TypeDelayedTrick, TypeAOE, TypeGlobalEffect
    };

    Q_INVOKABLE LuaTrickCard(Card::Suit suit, int number, const QString &obj_name, const QString &class_name, const QString &subtype);
    LuaTrickCard *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }
    inline void setCanRecast(bool can_recast)
    {
        this->can_recast = can_recast;
    }

    // member functions that do not expose to Lua interpreter

    void onUse(Room *room, CardUseStruct &card_use) const;
    void onEffect(CardEffectStruct &effect) const;
    void use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const;
    void onNullified(ServerPlayer *target) const;
    bool isCancelable(const CardEffectStruct &effect) const;

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;
    bool isAvailable(const Player *player) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline void setSubtype(const QString &subtype)
    {
        this->subtype = subtype;
    }
    inline QString getSubtype() const
    {
        return subtype;
    }
    inline void setSubClass(SubClass subclass)
    {
        this->subclass = subclass;
    }
    inline SubClass getSubClass() const
    {
        return subclass;
    }
    inline bool isKindOf(const char *cardType) const
    {
		if(strcmp(cardType, "LuaCard") == 0 || class_names.contains(QString(cardType)) || TrickCard::isKindOf(cardType))
			return true;
		switch (subclass) {
		case TypeSingleTargetTrick: return strcmp(cardType, "SingleTargetTrick") == 0; break;
		case TypeDelayedTrick: return strcmp(cardType, "DelayedTrick") == 0; break;
		case TypeGlobalEffect: return strcmp(cardType, "GlobalEffect") == 0; break;
		case TypeAOE: return strcmp(cardType, "AOE") == 0; break;
		//case TypeNormal:
		default:
			break;
		}
		return false;
    }
    inline QStringList getKindOfNames() const override
    {
        QStringList extraNames;
        switch (subclass) {
        case TypeSingleTargetTrick: extraNames << QStringLiteral("SingleTargetTrick"); break;
        case TypeDelayedTrick: extraNames << QStringLiteral("DelayedTrick"); break;
        case TypeGlobalEffect: extraNames << QStringLiteral("GlobalEffect"); break;
        case TypeAOE: extraNames << QStringLiteral("AOE"); break;
        default: break;
        }
        return luaCardKindOfNames(class_names, TrickCard::getKindOfNames(), extraNames);
    }
    const Card *validate(CardUseStruct &cardUse) const;
    const Card *validateInResponse(ServerPlayer *user) const;

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction is_cancelable;
    LuaFunction about_to_use;
    LuaFunction on_use;
    LuaFunction on_effect;
    LuaFunction on_nullified;
    LuaFunction on_validate;
    LuaFunction on_validate_in_response;

private:
    SubClass subclass;
    QStringList class_names;
    QString class_name, subtype;
};

class LuaWeapon : public Weapon
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaWeapon(Card::Suit suit, int number, int range, const QString &obj_name, const QString &class_name);
    LuaWeapon *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    // member functions that do not expose to Lua interpreter

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline int getRange() const
    {
        return range;
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| Weapon::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, Weapon::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;

private:
    QStringList class_names;
    QString class_name;
};

class LuaArmor : public Armor
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaArmor(Card::Suit suit, int number, const QString &obj_name, const QString &class_name);
    LuaArmor *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    // member functions that do not expose to Lua interpreter

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| Armor::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, Armor::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;

private:
    QStringList class_names;
    QString class_name;
};

class LuaHorse : public Horse
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name);
    LuaHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    // member functions that do not expose to Lua interpreter

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;
    int getCorrect(const Player *player = nullptr) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| Horse::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, Horse::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;
    LuaFunction correct_func;

private:
    QStringList class_names;
    QString class_name;
};

class LuaOffensiveHorse : public OffensiveHorse
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaOffensiveHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name);
    LuaOffensiveHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    // member functions that do not expose to Lua interpreter

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;
    int getCorrect(const Player *player = nullptr) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| OffensiveHorse::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, OffensiveHorse::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;
    LuaFunction correct_func;

private:
    QStringList class_names;
    QString class_name;
};

class LuaDefensiveHorse : public DefensiveHorse
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaDefensiveHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name);
    LuaDefensiveHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    // member functions that do not expose to Lua interpreter

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;
    int getCorrect(const Player *player = nullptr) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| DefensiveHorse::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, DefensiveHorse::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    // the lua callbacks
    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;
    LuaFunction correct_func;

private:
    QStringList class_names;
    QString class_name;
};

class LuaTreasure : public Treasure
{
    Q_OBJECT

public:
    Q_INVOKABLE LuaTreasure(Card::Suit suit, int number, const QString &obj_name, const QString &class_name);
    LuaTreasure *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

    bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
    bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
    bool isAvailable(const Player *player) const;

    void onInstall(ServerPlayer *player) const;
    void onUninstall(ServerPlayer *player) const;

    inline QString getClassName() const
    {
        return class_names.first();
    }
    inline bool isKindOf(const char *cardType) const
    {
		return strcmp(cardType, "LuaCard") == 0
			|| class_names.contains(QString(cardType))
			|| Treasure::isKindOf(cardType);
    }
    inline QStringList getKindOfNames() const override
    {
        return luaCardKindOfNames(class_names, Treasure::getKindOfNames());
    }
    inline void setTargetFixed(bool target_fixed)
    {
        this->target_fixed = target_fixed;
    }

    LuaFunction filter;
    LuaFunction feasible;
    LuaFunction available;
    LuaFunction on_install;
    LuaFunction on_uninstall;

private:
    QStringList class_names;
    QString class_name;
};

class LuaCardActionButton
{
public:
    LuaCardActionButton(const QString &name);
    ~LuaCardActionButton();

    void setIcon(const QString &iconName);
    void setTooltip(const QString &tooltip);
    void setActionMode(int mode);

    LuaFunction filter;
    LuaFunction on_click;

private:
    QString m_name;
    QString m_iconName;
    QString m_tooltip;
    int m_actionMode;
};

#endif
