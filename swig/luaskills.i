class LuaTriggerSkill: public TriggerSkill {
public:
	LuaTriggerSkill(const char *name, Frequency frequency, const char *limit_mark, bool change_skill, bool limited_skill, bool hide_skill,
					bool shiming_skill, const char *waked_skills);
	void addEvent(TriggerEvent event);
	void setViewAsSkill(ViewAsSkill *view_as_skill);
	void setGlobal(bool global);
	void insertPriorityTable(TriggerEvent triggerEvent, int priority);
	void setGuhuoDialog(const char *type);
	void setJuguanDialog(const char *type);
	void setTiansuanDialog(const char *type);
	void setWakedSkills(const char *waked_skills);

	virtual Frequency getFrequency(const Player *target) const;

	virtual bool triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant data) const;
	virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const;
	virtual bool canWake(TriggerEvent event, ServerPlayer *player, QVariant &data, Room *room) const;

	LuaFunction on_trigger;
	LuaFunction can_trigger;
	LuaFunction dynamic_frequency;
	LuaFunction can_wake;

	int priority;
};

class SkillContext;

class LuaTriggerSkillV2: public TriggerSkillV2 {
public:
	LuaTriggerSkillV2(const char *name, Frequency frequency, const char *limit_mark);
	void addEvent(TriggerEvent event);
	void setViewAsSkill(ViewAsSkill *view_as_skill);
	void setGlobal(bool global);
	void setRule(bool rule);
	void setRecordOnce(bool once);
	void setBaseAmount(int amount);
	void setLimitScope(Skill::LimitScope scope);
	void setMaxUsageLimit(int limit);
	void setPhaseNameStr(const char *phase_name);
	void setShimingSkill(bool shiming);
	void setWakedSkills(const char *waked_skills);
	void setChangeSkill(bool change);
	void setHideSkill(bool hide);
	void setGuhuoDialog(const char *type);
	void setJuguanDialog(const char *type);
	void setTiansuanDialog(const char *type);
	void insertPriorityTable(TriggerEvent triggerEvent, int priority);

	virtual int getPriority() const;
	virtual int getPriority(TriggerEvent triggerEvent) const;
	virtual Frequency getFrequency(const Player *target) const;
	virtual Skill::LimitScope getLimitScope() const;
	virtual SkillInstanceRef getUsageRef(const SkillContext &ctx) const;
	virtual int getMaxUsageLimit(const SkillContext &ctx) const;

	virtual TriggerList triggerable(TriggerEvent triggerEvent, Room *room,
	                                 ServerPlayer *player, QVariant &data) const;
	virtual void record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                   SkillContext &ctx) const;
	virtual bool cost(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                 SkillContext &ctx) const;
	virtual bool pay(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                 SkillContext &ctx) const;
	virtual bool effect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                   SkillContext &ctx) const;
	virtual bool effectTarget(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                          SkillContext &ctx, ServerPlayer *target) const;
	virtual void willInvoke(SkillContext &ctx) const;
	virtual void targetConfirming(SkillContext &ctx) const;
	virtual void invoking(SkillContext &ctx) const;
	virtual void effect(SkillContext &ctx) const;
	virtual void effectFinished(SkillContext &ctx) const;
	virtual bool checkCustomUsage(const SkillContext &ctx) const;
	virtual void addUsage(const SkillContext &ctx) const;
	virtual bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
	                     QVariant &data, ServerPlayer *owner) const;
	virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const;
	void onTurnBroken(const char *function_name, TriggerEvent triggerEvent, Room *room,
	                 ServerPlayer *player, SkillContext &ctx) const;
	void onShimingSuccess(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const;
	void onShimingFail(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const;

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
};

// Keep native equipment source checks visible to SWIG's inheritance graph.
%nodefaultctor EquipSkillV2;
class EquipSkillV2 : public TriggerSkillV2 {};
%feature("new", "0") LuaEquipSkillV2;
AUTHOR_TRACK_CTOR(LuaEquipSkillV2)
class LuaEquipSkillV2 : public EquipSkillV2 {
public:
    LuaEquipSkillV2(const char *name, const char *equipment, const char *equipmentType, Frequency frequency);
    void addEvent(TriggerEvent event);
    void setGlobal(bool value);
    void setViewAsSkill(ViewAsSkill *skill);
    void setBaseAmount(int amount);
    void insertPriorityTable(TriggerEvent event, int value);
    void setMovementSource(bool enabled);
    // SWIG clears the pure-virtual flag only when this 4-arg trigger is redeclared
    // here. TriggerSkillV2 implements it in C++, but that override is absent from
    // the SWIG interface, so LuaEquipSkillV2 was exported as a non-callable table.
    virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const;
    LuaFunction can_trigger;
    LuaFunction on_record;
    LuaFunction on_cost;
    LuaFunction on_pay;
    LuaFunction on_effect;
    LuaFunction on_effect_target;
    LuaFunction on_turn_broken;
    int priority;
};
%extend LuaEquipSkillV2 {
    QString objectName() const { return $self->objectName(); }
    QVariant property(const char *name) const { return $self->property(name); }
}

class ScenarioRule : public TriggerSkill {
public:
	ScenarioRule(Scenario *scenario);

	virtual bool triggerable(const ServerPlayer *target) const;
};

class LuaScenarioRule: public ScenarioRule {
public:
	LuaScenarioRule(Scenario *scenario);
	void addEvent(TriggerEvent event);
	void setGlobal(bool global);
	void insertPriorityTable(TriggerEvent triggerEvent, int priority);

	virtual bool triggerable(const ServerPlayer *target) const;
	virtual bool trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const;

	LuaFunction can_trigger;
	LuaFunction on_trigger;

	int priority;
};

class ProhibitSkill: public Skill {
public:
	ProhibitSkill(const QString &name);

	virtual bool isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const = 0;
};

class LuaProhibitSkill: public ProhibitSkill {
public:
	LuaProhibitSkill(const char *name, Frequency frequency);

	virtual bool isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const;
	void setEquipSkill(bool enabled);

	LuaFunction is_prohibited;
};

class ProhibitSkillV2: public ProhibitSkill {
public:
	ProhibitSkillV2(const QString &name);
	virtual bool isProhibited(const ProhibitSkillContext &context) const = 0;
	virtual bool isProhibited(const Player *from, const Player *to, const Card *card,
	                         const QList<const Player *> &others = QList<const Player *>()) const;
	CorrectSkillHolderSelector getHolderSelector() const;
	void setHolderSelector(CorrectSkillHolderSelector selector);
	bool setGate(QStringList atoms);
};

class LuaProhibitSkillV2: public ProhibitSkillV2 {
public:
	LuaProhibitSkillV2(const char *name, Frequency frequency);
	virtual bool isProhibited(const ProhibitSkillContext &context) const;
	LuaFunction is_prohibited;
};

class ProhibitPindianSkill: public Skill {
public:
	ProhibitPindianSkill(const QString &name);

	virtual bool isPindianProhibited(const Player *from, const Player *to) const = 0;
};

class LuaProhibitPindianSkill: public ProhibitPindianSkill {
public:
	LuaProhibitPindianSkill(const char *name, Frequency frequency);

	virtual bool isPindianProhibited(const Player *from, const Player *to) const;

	LuaFunction is_pindianprohibited;
};

class DistanceSkill: public Skill {
public:
	DistanceSkill(const QString &name);

	virtual int getCorrect(const Player *from, const Player *to) const;
	virtual int getFixed(const Player *from, const Player *to) const;
};

class LuaDistanceSkill: public DistanceSkill {
public:
	LuaDistanceSkill(const char *name, Frequency frequency);

	virtual int getCorrect(const Player *from, const Player *to) const;
	virtual int getFixed(const Player *from, const Player *to) const;

	LuaFunction correct_func;
	LuaFunction fixed_func;
};

class DistanceSkillV2: public DistanceSkill {
public:
	DistanceSkillV2(const QString &name);
	int getBaseAmount() const;
	CorrectSkillHolderSelector getHolderSelector() const;
	void setBaseAmount(int amount);
	void setHolderSelector(CorrectSkillHolderSelector selector);
	bool setGate(QStringList atoms);
};

class LuaDistanceSkillV2: public DistanceSkillV2 {
public:
	LuaDistanceSkillV2(const char *name, Frequency frequency);
	virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
	virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
	LuaFunction correct_func;
	LuaFunction fixed_func;
};

class MaxCardsSkill: public Skill {
public:
	MaxCardsSkill(const QString &name);

	virtual int getExtra(const Player *target) const;
	virtual int getFixed(const Player *target) const;
};

class LuaMaxCardsSkill: public MaxCardsSkill {
public:
	LuaMaxCardsSkill(const char *name, Frequency frequency);

	virtual int getExtra(const Player *target) const;
	virtual int getFixed(const Player *target) const;

	LuaFunction extra_func;
	LuaFunction fixed_func;
};

class MaxCardsSkillV2: public MaxCardsSkill {
public:
	MaxCardsSkillV2(const QString &name);
	int getBaseAmount() const;
	CorrectSkillHolderSelector getHolderSelector() const;
	void setBaseAmount(int amount);
	void setHolderSelector(CorrectSkillHolderSelector selector);
	bool setGate(QStringList atoms);
};

class LuaMaxCardsSkillV2: public MaxCardsSkillV2 {
public:
	LuaMaxCardsSkillV2(const char *name, Frequency frequency);
	virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
	virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
	LuaFunction correct_func;
	LuaFunction fixed_func;
};

class TargetModSkill: public Skill {
public:
	enum ModType {
		Residue,
		DistanceLimit,
		ExtraTarget
	};

	TargetModSkill(const QString &name);
	virtual QString getPattern() const;

	virtual int getResidueNum(const Player *from, const Card *card, const Player *to) const;
	virtual int getDistanceLimit(const Player *from, const Card *card, const Player *to) const;
	virtual int getExtraTargetNum(const Player *from, const Card *card) const;

protected:
	QString pattern;
};

class LuaTargetModSkill: public TargetModSkill {
public:
	LuaTargetModSkill(const char *name, const char *pattern, Frequency frequency);

	virtual int getResidueNum(const Player *from, const Card *card, const Player *to) const;
	virtual int getDistanceLimit(const Player *from, const Card *card, const Player *to) const;
	virtual int getExtraTargetNum(const Player *from, const Card *card) const;

	LuaFunction residue_func;
	LuaFunction distance_limit_func;
	LuaFunction extra_target_func;
};

class TargetModSkillV2: public TargetModSkill {
public:
	TargetModSkillV2(const QString &name, const QString &pattern = "Slash");
	int getBaseAmount() const;
	CorrectSkillHolderSelector getHolderSelector() const;
	void setBaseAmount(int amount);
	void setHolderSelector(CorrectSkillHolderSelector selector);
	bool setGate(QStringList atoms);
};

class LuaTargetModSkillV2: public TargetModSkillV2 {
public:
	LuaTargetModSkillV2(const char *name, const char *pattern, Frequency frequency);
	virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
	LuaFunction correct_func;
};

class InvaliditySkill: public Skill {
public:
	InvaliditySkill(const QString &name);

	virtual bool isSkillValid(const Player *player, const Skill *skill) const = 0;
};

class LuaInvaliditySkill: public InvaliditySkill {
public:
	LuaInvaliditySkill(const char *name, Frequency frequency);

	virtual bool isSkillValid(const Player *player, const Skill *skill) const;

	LuaFunction skill_valid;
};

class AttackRangeSkill: public Skill {
public:
	AttackRangeSkill(const QString &name);

	virtual int getExtra(const Player *target, bool include_weapon) const;
	virtual int getFixed(const Player *target, bool include_weapon) const;
};

class LuaAttackRangeSkill: public AttackRangeSkill {
public:
	LuaAttackRangeSkill(const char *name, Frequency frequency);

	virtual int getExtra(const Player *target, bool include_weapon) const;
	virtual int getFixed(const Player *target, bool include_weapon) const;

	LuaFunction extra_func;
	LuaFunction fixed_func;
};

class AttackRangeSkillV2: public AttackRangeSkill {
public:
	AttackRangeSkillV2(const QString &name);
	int getBaseAmount() const;
	CorrectSkillHolderSelector getHolderSelector() const;
	void setBaseAmount(int amount);
	void setHolderSelector(CorrectSkillHolderSelector selector);
	bool setGate(QStringList atoms);
};

class LuaAttackRangeSkillV2: public AttackRangeSkillV2 {
public:
	LuaAttackRangeSkillV2(const char *name, Frequency frequency);
	virtual CorrectSkillResult getCorrection(const CorrectSkillContext &context) const;
	virtual CorrectSkillResult getFixedValue(const CorrectSkillContext &context) const;
	LuaFunction correct_func;
	LuaFunction fixed_func;
};

class ViewAsEquipSkill : public Skill {
public:
	ViewAsEquipSkill(const QString &name);

	virtual QString viewAsEquip(const Player *target) const;
};

class LuaViewAsEquipSkill : public ViewAsEquipSkill {
public:
	LuaViewAsEquipSkill(const char *name, Frequency frequency);

	virtual QString viewAsEquip(const Player *target) const;

	LuaFunction view_as_equip;
};

class CardLimitSkill : public Skill {
public:
	CardLimitSkill(const QString &name);

	virtual QString limitList(const Player *target, const Card *card) const;
	virtual QString limitPattern(const Player *target, const Card *card) const;
	virtual QString limitReason(const Player *target, const Card *card) const;
};

class LuaCardLimitSkill : public CardLimitSkill {
public:
	LuaCardLimitSkill(const char *name, Frequency frequency);

	virtual QString limitList(const Player *target, const Card *card) const;
	virtual QString limitPattern(const Player *target, const Card *card) const;
	virtual QString limitReason(const Player *target, const Card *card) const;

	LuaFunction limit_list;
	LuaFunction limit_pattern;
	LuaFunction limit_reason;
};

class PreSelectionMetaSkill : public Skill {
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

class LuaPreSelectionMetaSkill : public PreSelectionMetaSkill {
public:
	LuaPreSelectionMetaSkill(const char *name, const char *active_skills);

	virtual QStringList onGeneralChoosing(Room *room, ServerPlayer *player,
								 QStringList generals, const QString &reason) const;
	virtual void onGeneralNotChosen(Room *room, ServerPlayer *player,
								  const QStringList &generals, const QString &chosen,
								  const QString &reason) const;

	LuaFunction on_general_choosing;
	LuaFunction on_general_not_chosen;
};

class AnytimeSkill : public Skill {
public:
	AnytimeSkill(const QString &name);

	virtual bool canTrigger(ServerPlayer *player) const;
	virtual bool onTrigger(Room *room, ServerPlayer *player) const;
};

class LuaAnytimeSkill : public AnytimeSkill {
public:
	LuaAnytimeSkill(const char *name, Frequency frequency);

	virtual bool canTrigger(ServerPlayer *player) const;
	virtual bool onTrigger(Room *room, ServerPlayer *player) const;

LuaFunction can_trigger;
    LuaFunction on_trigger;
};

class BattleArraySkill : public TriggerSkill {
public:
    BattleArraySkill(const QString &name, const QString &arrayType);

    virtual void summonFriends(ServerPlayer *player) const;

    QString getArrayType() const;
};

class LuaBattleArraySkill : public BattleArraySkill {
public:
    LuaBattleArraySkill(const char *name, const char *arrayType, Frequency frequency);

    virtual void summonFriends(ServerPlayer *player) const;

    LuaFunction on_summon;
};

// Expose ViewAsSkill::response_pattern as a Lua field. The C++ member is protected.
%include <attribute.i>
%attribute(ViewAsSkill, QString, response_pattern, getResponsePattern, setResponsePattern);

class ViewAsSkill: public Skill {
public:
	ViewAsSkill(const QString &name);
	QString getResponsePattern() const;
	void setResponsePattern(const QString &pattern);

	virtual bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const = 0;
	virtual const Card *viewAs(const QList<const Card *> &cards) const = 0;

	virtual bool isEnabledAtPlay(const Player *player) const;
	virtual bool isEnabledAtResponse(const Player *player, const QString &pattern) const;
	virtual bool isEnabledAtNullification(const ServerPlayer *player) const;

	bool isResponseOrUse() const;
	QString getExpandPile() const;
	void setExpandPile(const char *pile_names);
	QList<int> getExpandPileCardIds(const Player *player) const;
};

class ViewAsSkillV2: public ViewAsSkill {
public:
	enum TargetMode { NoTarget, SelectTargets };
	enum TargetEffectMode { EachTarget, WholeTargetGroup };
	enum EffectFlow { ContinueEffects, FinishSkill };
	ViewAsSkillV2(const QString &name, int n = 0);
	int getN() const;
	void setN(int n);
	void setResponseOrUse(bool enabled);
	virtual int getBaseAmount() const;
	int getEffectiveAmount(const SkillContext &context) const;
	virtual SkillInstanceRef getAmountRef(const SkillContext &context) const;
	virtual bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
	virtual const Card *viewAs(const QList<const Card *> &cards) const;
	EffectFlow skillEffect(SkillContext &context, ServerPlayer *target) const;
	bool declaresCardName() const;
	bool declaresByDialog(CardUseStruct::CardUseReason reason) const;
	bool canDeclare(const ActiveSkillRequest &request, const QString &name) const;
	QStringList usableNames(const ActiveSkillRequest &request) const;
};

class LuaViewAsSkillV2: public ViewAsSkillV2 {
public:
	LuaViewAsSkillV2(const char *name, Frequency frequency, const char *limit_mark);
    void setHistoryKey(const char *key);
	void setTargetMode(TargetMode mode);
	void setTargetEffectMode(TargetEffectMode mode);
	void setWillThrowSelectedCards(bool willThrow);
	void setChangeSkill(bool change);
	void setBaseAmount(int amount);
	void setLimitScope(Skill::LimitScope scope);
	void setMaxUsageLimit(int limit);
	void setPhaseNameStr(const char *phase_name);
	void setGuhuoDialog(const char *type);
	void setJuguanDialog(const char *type);
	void setTiansuanDialog(const char *type);

	virtual Skill::LimitScope getLimitScope() const;
	virtual SkillInstanceRef getUsageRef(const SkillContext &ctx) const;
	virtual SkillInstanceRef getAmountRef(const SkillContext &ctx) const;
	virtual int getMaxUsageLimit(const SkillContext &ctx) const;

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
	LuaFunction allow_declaration;
	LuaFunction build_card;
};

class LuaViewAsSkill: public ViewAsSkill {
public:
	LuaViewAsSkill(const char *name, const char *response_pattern, bool response_or_use, const char *expand_pile,
					Frequency frequency, const char *limit_mark);

	virtual bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
	virtual const Card *viewAs(const QList<const Card *> &cards) const;

	bool isEnabledAtPlay(const Player *player) const;
	bool isEnabledAtResponse(const Player *player, const QString &pattern) const;
	bool isEnabledAtNullification(const ServerPlayer *player) const;

	virtual bool shouldBeVisible(const Player *player) const;

	LuaFunction should_be_visible;

	LuaFunction view_filter;
	LuaFunction view_as;

	LuaFunction enabled_at_play;
	LuaFunction enabled_at_response;
	LuaFunction enabled_at_nullification;

	void setGuhuoDialog(const char *type);
	void setJuguanDialog(const char *type);
	void setTiansuanDialog(const char *type);
	void setWakedSkills(const char *waked_skills);
};

class OneCardViewAsSkill: public ViewAsSkill {
public:
	OneCardViewAsSkill(const QString &name);

	virtual bool viewFilter(const QList<const Card *> &selected, const Card *to_select) const;
	virtual const Card *viewAs(const QList<const Card *> &cards) const;

	virtual bool viewFilter(const Card *to_select) const;
	virtual const Card *viewAs(const Card *originalCard) const = 0;

protected:
	QString filter_pattern;
};

class FilterSkill: public OneCardViewAsSkill {
public:
	FilterSkill(const QString &name);
};

class LuaFilterSkill: public FilterSkill {
public:
	LuaFilterSkill(const char *name, Frequency frequency);

	bool viewFilter(const Card *to_select) const;
	const Card *viewAs(const Card *originalCard) const;

	LuaFunction view_filter;
	LuaFunction view_as;
};

class LuaSkillCard: public SkillCard {
public:
	LuaSkillCard(const char *name, const char *skillName);
	void setTargetFixed(bool target_fixed);
	void setWillThrow(bool will_throw);
	void setCanRecast(bool can_recast);
	void setHandlingMethod(Card::HandlingMethod handling_method);
	void setMute(bool mute);
	LuaSkillCard *clone() const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction about_to_use;
	LuaFunction on_use;
	LuaFunction on_effect;
	LuaFunction on_validate;
	LuaFunction on_validate_in_response;
};

class LuaBasicCard: public BasicCard {
public:
	LuaBasicCard(Card::Suit suit, int number, const char *obj_name, const char *class_name, const char *subtype);
	LuaBasicCard *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;
	void setTargetFixed(bool target_fixed);
	void setCanRecast(bool can_recast);
	void setGift(bool flag);
	void setDamageCard(bool flag);

	virtual void onUse(Room *room, CardUseStruct &card_use) const;
	virtual void onEffect(CardEffectStruct &effect) const;
	virtual void use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const;

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;
	virtual bool isAvailable(const Player *player) const;

	virtual QString getClassName() const;
	virtual QString getSubtype() const;
	virtual bool isKindOf(const char *cardType) const;

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction about_to_use;
	LuaFunction on_use;
	LuaFunction on_effect;
	LuaFunction on_validate;
	LuaFunction on_validate_in_response;
};

class LuaTrickCard: public TrickCard {
public:
	enum SubClass { TypeNormal, TypeSingleTargetTrick, TypeDelayedTrick, TypeAOE, TypeGlobalEffect };

	LuaTrickCard(Card::Suit suit, int number, const char *obj_name, const char *class_name, const char *subtype);
	LuaTrickCard *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;
	void setTargetFixed(bool target_fixed);
	void setCanRecast(bool can_recast);
	void setGift(bool flag);
	void setDamageCard(bool flag);

	virtual void onUse(Room *room, CardUseStruct &card_use) const;
	virtual void onEffect(CardEffectStruct &effect) const;
	virtual void use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const;
	virtual void onNullified(ServerPlayer *target) const;
	virtual bool isCancelable(const CardEffectStruct &effect) const;

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self, int &maxVotes) const;
	virtual bool isAvailable(const Player *player) const;

	virtual QString getClassName() const;
	void setSubClass(SubClass subclass);
	SubClass getSubClass() const;
	virtual QString getSubtype() const;
	virtual bool isKindOf(const char *cardType) const;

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
};

class LuaWeapon: public Weapon {
public:
	LuaWeapon(Card::Suit suit, int number, int range, const char *obj_name, const char *class_name);
	LuaWeapon *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;
	int getRange() const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
};

class LuaArmor: public Armor {
public:
	LuaArmor(Card::Suit suit, int number, const char *obj_name, const char *class_name);
	LuaArmor *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
};

class LuaHorse: public Horse {
public:
	LuaHorse(Card::Suit suit, int number, int range, const char *obj_name, const char *class_name);
	LuaHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;
	virtual int getCorrect(const Player *player) const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
    LuaFunction correct_func;
};

class LuaOffensiveHorse: public OffensiveHorse {
public:
	LuaOffensiveHorse(Card::Suit suit, int number, int correct, const char *obj_name, const char *class_name);
	LuaOffensiveHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;
	virtual int getCorrect(const Player *player) const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
    LuaFunction correct_func;
};

class LuaDefensiveHorse: public DefensiveHorse {
public:
	LuaDefensiveHorse(Card::Suit suit, int number, int correct, const char *obj_name, const char *class_name);
	LuaDefensiveHorse *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;
	virtual int getCorrect(const Player *player) const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
    LuaFunction correct_func;
};

class LuaTreasure: public Treasure {
public:
	LuaTreasure(Card::Suit suit, int number, const char *obj_name, const char *class_name);
	LuaTreasure *clone(Card::Suit suit = Card::SuitToBeDecided, int number = -1) const;

	void setGift(bool flag);
	void setTargetFixed(bool target_fixed);

	virtual bool targetsFeasible(const QList<const Player *> &targets, const Player *Self) const;
	virtual bool targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *Self) const;

	virtual void onInstall(ServerPlayer *player) const;
	virtual void onUninstall(ServerPlayer *player) const;

	virtual QString getClassName();
	virtual bool isKindOf(const char *cardType);

	LuaFunction filter;
	LuaFunction feasible;
	LuaFunction available;
	LuaFunction on_install;
	LuaFunction on_uninstall;
};

%{

#include "author-skill-faults.h"
#include "lua-wrapper.h"
#include "clientplayer.h"
#include "gamerule.h"
#include "room.h"
#include "lua.hpp"

static bool luaPushGameModeCallback(lua_State *L, const QString &mode, const char *field)
{
	lua_getglobal(L, "sgs");
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	lua_getfield(L, -1, "GameModeCallbacks");
	lua_remove(L, -2);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	lua_getfield(L, -1, mode.toUtf8().constData());
	lua_remove(L, -2);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	lua_getfield(L, -1, field);
	lua_remove(L, -2);
	if (!lua_isfunction(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	return true;
}

bool tryLuaGameModeReward(Room *room, ServerPlayer *killer, ServerPlayer *victim)
{
	if (!room || !victim)
		return false;
	lua_State *L = room->getLuaState();
	if (!L)
		return false;
	if (!luaPushGameModeCallback(L, room->getMode(), "reward"))
		return false;
	if (killer)
		SWIG_NewPointerObj(L, killer, SWIGTYPE_p_ServerPlayer, 0);
	else
		lua_pushnil(L);
	SWIG_NewPointerObj(L, victim, SWIGTYPE_p_ServerPlayer, 0);
	if (LuaRuntime::protectedCall(L, 2, 1, 0) != 0) {
		qWarning("GameMode reward callback error: %s", qUtf8Printable(luaErrorWithTraceback(L)));
		lua_pop(L, 1);
		return false;
	}
	const bool handled = lua_toboolean(L, -1) && !lua_isnil(L, -1);
	lua_pop(L, 1);
	return handled;
}

bool tryLuaGameModeGetWinner(Room *room, ServerPlayer *victim, QString *winner)
{
	if (!room || !victim || !winner)
		return false;
	lua_State *L = room->getLuaState();
	if (!L)
		return false;
	if (!luaPushGameModeCallback(L, room->getMode(), "getWinner"))
		return false;
	SWIG_NewPointerObj(L, victim, SWIGTYPE_p_ServerPlayer, 0);
	if (LuaRuntime::protectedCall(L, 1, 1, 0) != 0) {
		qWarning("GameMode getWinner callback error: %s", qUtf8Printable(luaErrorWithTraceback(L)));
		lua_pop(L, 1);
		return false;
	}
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	size_t len = 0;
	const char *text = lua_tolstring(L, -1, &len);
	*winner = text ? QString::fromUtf8(text, int(len)) : QString();
	lua_pop(L, 1);
	return true;
}

static void luaRoomCallbackError(lua_State *L, const AuthorSkillFaults::Callback &callback, Room *room)
{
	if (callback.isAuthor() || !room) {
		callback.discardError();
		return;
	}
	const QString message = QString::fromUtf8(lua_tostring(L, -1));
	lua_pop(L, 1);
	room->output(message);
}

bool LuaTriggerSkill::triggerable(ServerPlayer *target, Room *room, TriggerEvent event, ServerPlayer *owner, QVariant data) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (can_trigger == 0)
		return TriggerSkill::triggerable(target, room, event, owner, data);

	lua_State*L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, can_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTriggerSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	lua_pushinteger(L, event);
	SWIG_NewPointerObj(L, owner, SWIGTYPE_p_ServerPlayer, 0);
	SWIG_NewPointerObj(L, &data, SWIGTYPE_p_QVariant, 0);

	if (callback.call(6, 1)!=0) {
		luaRoomCallbackError(L, callback, room);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaTriggerSkill::canWake(TriggerEvent event, ServerPlayer *player, QVariant &data, Room *room) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (can_wake == 0)
		return TriggerSkill::canWake(event, player, data, room);

	lua_State*L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, can_wake, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTriggerSkill, 0);
	lua_pushinteger(L, event);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
	SWIG_NewPointerObj(L, &data, SWIGTYPE_p_QVariant, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	if (callback.call(5, 1)!=0) {
		luaRoomCallbackError(L, callback, room);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaTriggerSkill::trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_trigger == 0)
		return false;

	lua_State*L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTriggerSkill, 0);
	lua_pushinteger(L, event);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
	SWIG_NewPointerObj(L, &data, SWIGTYPE_p_QVariant, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	if (callback.call(5, 1)!=0) {
		luaRoomCallbackError(L, callback, room);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

template <typename LuaSkill>
static SkillInstanceRef luaSkillUsageRef(lua_State *L, const LuaFunction &ref, const LuaSkill *self,
	                                    swig_type_info *selfType,
	                                    const SkillContext &ctx, const char *owner)
{
	const AuthorSkillFaults::Callback callback(L, ref, self);
	if (!callback.push())
		return SkillInstanceRef();
	SWIG_NewPointerObj(L, const_cast<LuaSkill *>(self), selfType, 0);
	SWIG_NewPointerObj(L, const_cast<SkillContext *>(&ctx), SWIGTYPE_p_SkillContext, 0);
	if (callback.call(2, 1) != 0) {
		if (!callback.isAuthor())
			qWarning("%s::get_usage_ref error: %s", owner, lua_tostring(L, -1));
		lua_pop(L, 1);
		return SkillInstanceRef();
	}

	void *usageRefPtr = nullptr;
	const int converted = SWIG_ConvertPtr(L, -1, &usageRefPtr, SWIGTYPE_p_SkillInstanceRef, 0);
	SkillInstanceRef result;
	if (SWIG_IsOK(converted) && usageRefPtr)
		result = *static_cast<SkillInstanceRef *>(usageRefPtr);
	else
		qWarning("%s::get_usage_ref must return SkillInstanceRef", owner);
	lua_pop(L, 1);
	return result;
}

LuaTriggerSkillV2::LuaTriggerSkillV2(const char *name, Frequency frequency, const char *limit_mark)
	: TriggerSkillV2(name), on_record(0), can_trigger(0), on_cost(0), on_pay(0), on_effect(0), on_effect_target(0), on_turn_broken(0), check_custom_usage(0), on_add_usage(0),
	  get_usage_ref(0), on_willInvoke(0), on_targetConfirming(0), on_invoking(0), on_effectContext(0), on_effectFinished(0),
	  m_limitScope(Limit_None), m_maxUsageLimit(1)
{
	this->frequency = frequency;
	this->limit_mark = limit_mark;
	this->priority = 2;
}

int LuaTriggerSkillV2::getPriority() const
{
	return priority;
}

Skill::LimitScope LuaTriggerSkillV2::getLimitScope() const
{
	return m_limitScope;
}

SkillInstanceRef LuaTriggerSkillV2::getUsageRef(const SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return SkillInstanceRef();

	if (!get_usage_ref) return TriggerSkillV2::getUsageRef(ctx);
	return luaSkillUsageRef(LuaRuntime::currentState(), get_usage_ref,
		this, SWIGTYPE_p_LuaTriggerSkillV2,
		ctx, "LuaTriggerSkillV2");
}

int LuaTriggerSkillV2::getMaxUsageLimit(const SkillContext &) const
{
	return m_maxUsageLimit;
}

bool LuaTriggerSkillV2::cost(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_cost == 0)
		return TriggerSkillV2::cost(triggerEvent, room, player, ctx);
	try {
		lua_State *L = room->getLuaState();

		int e = static_cast<int>(triggerEvent);

		const AuthorSkillFaults::Callback callback(L, on_cost, this);
		if (!callback.push())
			return false;

		LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
		SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

		lua_pushinteger(L, e);

		SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

		SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

		SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

		int error = callback.call(5, 1);
		if (error) {
			luaRoomCallbackError(L, callback, room);
			return !callback.isAuthor();
		} else {
			bool result = lua_toboolean(L, -1);
			lua_pop(L, 1);
			return result;
		}
	}
	catch (TriggerEvent e) {
		if (e == TurnBroken || e == StageChange)
			onTurnBroken("on_cost", triggerEvent, room, player, ctx);
		throw e;
	}
}

bool LuaTriggerSkillV2::pay(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_pay == 0)
		return TriggerSkillV2::pay(triggerEvent, room, player, ctx);
	try {
		lua_State *L = room->getLuaState();

		int e = static_cast<int>(triggerEvent);

		const AuthorSkillFaults::Callback callback(L, on_pay, this);
		if (!callback.push())
			return false;

		LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
		SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

		lua_pushinteger(L, e);

		SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

		SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

		SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

		int error = callback.call(5, 1);
		if (error) {
			luaRoomCallbackError(L, callback, room);
			return false;
		} else {
			bool result = lua_toboolean(L, -1);
			lua_pop(L, 1);
			return result;
		}
	}
	catch (TriggerEvent e) {
		if (e == TurnBroken || e == StageChange)
			onTurnBroken("on_pay", triggerEvent, room, player, ctx);
		throw e;
	}
}

bool LuaTriggerSkillV2::effect(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_effect == 0)
		return TriggerSkillV2::effect(triggerEvent, room, player, ctx);

	try {
		lua_State *L = room->getLuaState();

		int e = static_cast<int>(triggerEvent);

		const AuthorSkillFaults::Callback callback(L, on_effect, this);
		if (!callback.push())
			return false;

		LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
		SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

		lua_pushinteger(L, e);

		SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

		SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

		SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

		int error = callback.call(5, 1);
		if (error) {
			luaRoomCallbackError(L, callback, room);
			return false;
		} else {
			bool result = lua_toboolean(L, -1);
			lua_pop(L, 1);
			return result;
		}
	}
	catch (TriggerEvent e) {
		if (e == TurnBroken || e == StageChange)
			onTurnBroken("on_effect", triggerEvent, room, player, ctx);
		throw e;
	}
}

bool LuaTriggerSkillV2::effectTarget(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx, ServerPlayer *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_effect_target == 0)
		return TriggerSkillV2::effectTarget(triggerEvent, room, player, ctx, target);

	try {
		lua_State *L = room->getLuaState();

		int e = static_cast<int>(triggerEvent);

		const AuthorSkillFaults::Callback callback(L, on_effect_target, this);
		if (!callback.push())
			return false;

		LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
		SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

		lua_pushinteger(L, e);

		SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

		SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

		SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

		SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);

		int error = callback.call(6, 1);
		if (error) {
			luaRoomCallbackError(L, callback, room);
			return false;
		} else {
			bool result = lua_toboolean(L, -1);
			lua_pop(L, 1);
			return result;
		}
	}
	catch (TriggerEvent e) {
		if (e == TurnBroken || e == StageChange)
			onTurnBroken("on_effect_target", triggerEvent, room, player, ctx);
		throw e;
	}
}

void LuaEquipSkillV2::onTurnBroken(const char *function_name, TriggerEvent triggerEvent, Room *room,
                                    ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_turn_broken == 0) return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_turn_broken, this);
	if (!callback.push())
		return;

	LuaEquipSkillV2 *self = const_cast<LuaEquipSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaEquipSkillV2, 0);

	lua_pushstring(L, function_name);

	lua_pushinteger(L, static_cast<int>(triggerEvent));

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(6, 0)) {
        luaRoomCallbackError(L, callback, room);
    }
}

void LuaEquipSkillV2::record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_record == 0) return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_record, this);
	if (!callback.push())
		return;

	LuaEquipSkillV2 *self = const_cast<LuaEquipSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaEquipSkillV2, 0);

	lua_pushinteger(L, static_cast<int>(triggerEvent));

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(5, 0)) {
        luaRoomCallbackError(L, callback, room);
    }
}

// The equipment callbacks enter the same V2 lifecycle; Lua errors fail closed.
static bool luaEquipV2Callback(const LuaEquipSkillV2 *self, const LuaFunction &ref,
                               const char *name, TriggerEvent event, Room *room,
                               ServerPlayer *player, SkillContext &ctx, bool fallback,
                               ServerPlayer *target = nullptr, bool withTarget = false)
{
    if (AuthorSkillFaults::isSkillDisabled(self))
        return false;

    if (!ref) return fallback;
    try {
        lua_State *L = room->getLuaState();
        const AuthorSkillFaults::Callback callback(L, ref, self);
        if (!callback.push())
            return false;
        SWIG_NewPointerObj(L, const_cast<LuaEquipSkillV2 *>(self), SWIGTYPE_p_LuaEquipSkillV2, 0);
        lua_pushinteger(L, event);
        SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
        SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
        SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);
        if (withTarget) SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);
        if (callback.call(withTarget ? 6 : 5, 1)) {
            luaRoomCallbackError(L, callback, room);
            return false;
        }
        const bool result = lua_toboolean(L, -1);
        lua_pop(L, 1);
        return result;
    } catch (TriggerEvent interrupted) {
        if (interrupted == TurnBroken || interrupted == StageChange)
            self->onTurnBroken(name, event, room, player, ctx);
        throw;
    }
}

bool LuaEquipSkillV2::cost(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
    return luaEquipV2Callback(this, on_cost, "on_cost", event, room, player, ctx, true);
}

bool LuaEquipSkillV2::pay(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
    return luaEquipV2Callback(this, on_pay, "on_pay", event, room, player, ctx, true);
}

bool LuaEquipSkillV2::effect(TriggerEvent event, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
    return luaEquipV2Callback(this, on_effect, "on_effect", event, room, player, ctx, false);
}

bool LuaEquipSkillV2::effectTarget(TriggerEvent event, Room *room, ServerPlayer *player,
                                 SkillContext &ctx, ServerPlayer *target) const
{
    return luaEquipV2Callback(this, on_effect_target, "on_effect_target", event, room, player, ctx,
                              false, target, true);
}

void LuaTriggerSkillV2::onTurnBroken(const char *function_name, TriggerEvent triggerEvent, Room *room,
                                    ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_turn_broken == 0) return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_turn_broken, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	lua_pushstring(L, function_name);

	lua_pushinteger(L, static_cast<int>(triggerEvent));

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(6, 0) != 0)
		callback.discardError();
}

void LuaTriggerSkillV2::record(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_record == 0) return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_record, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	lua_pushinteger(L, static_cast<int>(triggerEvent));

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(5, 0) != 0)
		callback.discardError();
}

static QStringList splitLuaV2TriggerNames(const QString &names)
{
    const QString arrowToken = QStringLiteral("->");
    const auto arrow = names.indexOf(arrowToken);
    if (arrow < 0)
        return names.split(QLatin1Char('+'));

    if (names.indexOf(arrowToken, arrow + arrowToken.size()) >= 0) {
        qWarning("Lua V2 can_trigger ignored an owner group with multiple '->': %s", qUtf8Printable(names));
        return {};
    }

    // After the first arrow, '+' separates targets within the last trigger entry.
    const auto separator = names.lastIndexOf(QLatin1Char('+'), arrow);
    if (separator < 0)
        return QStringList{names};

    QStringList entries = names.left(separator).split(QLatin1Char('+'));
    entries << names.mid(separator + 1);
    return entries;
}

template <typename LuaSkill>
static TriggerList luaV2TriggerList(const LuaSkill *self, swig_type_info *selfType,
                                  TriggerEvent triggerEvent, Room *room, ServerPlayer *player,
                                  QVariant &data, bool allowNullPlayer)
{
	TriggerList result;
	if (AuthorSkillFaults::isSkillDisabled(self))
		return result;
	if (self->objectName() == QLatin1String("testoccupy"))
		qWarning("V2NOMINATE testoccupy event=%d can_trigger=%d player=%s allowNull=%d",
		         int(triggerEvent), self->can_trigger ? 1 : 0,
		         player ? qPrintable(player->objectName()) : "null", allowNullPlayer ? 1 : 0);
	if (!self->can_trigger || (!player && !allowNullPlayer)) return result;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, self->can_trigger, self);
	if (!callback.push())
		return result;
	SkillTriggerScope triggerScope(self);

	SWIG_NewPointerObj(L, const_cast<LuaSkill *>(self), selfType, 0);

	lua_pushinteger(L, triggerEvent);

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, &data, SWIGTYPE_p_QVariant, 0);

	if (callback.call(5, 2) != 0) {
		lua_pop(L, 1);
		return result;
	}

	// Most seat notifications return no candidate. Lua pads a bare return
	// with two nils. No owner or name conversion is needed in that case.
	if ((lua_isnil(L, -2) && lua_isnil(L, -1)) || (lua_isboolean(L, -2) && !lua_toboolean(L, -2))) {
		lua_pop(L, 2);
		return result;
	}

	// Attempt direct string conversion.
	QString trigger_str = QString::fromUtf8(lua_tostring(L, -2));
	QString obj_name_str = QString::fromUtf8(lua_tostring(L, -1));

	// A non-empty obj_name_str identifies multiple skill owners.
	if (!obj_name_str.isEmpty()) {
		lua_pop(L, 2);

		if (!trigger_str.isEmpty()) {
			QStringList skill_list = trigger_str.split("|");
			QStringList obj_name_list = obj_name_str.split("|");

			for (int i = 0; i < skill_list.size() && i < obj_name_list.size(); ++i) {
				// Find the player by objectName, not general name.
				ServerPlayer *who = room->findPlayerByObjectName(obj_name_list.at(i), true);
				if (who && !skill_list.at(i).isEmpty()) {
					QStringList names = splitLuaV2TriggerNames(skill_list.at(i));
					foreach (const QString &name, names) {
						QString skillName = name.trimmed();
						if (!skillName.isEmpty()) {
							// RoomThread expands the base name and validates the exact instance ID.
							result[who] << skillName;
						}
					}
				}
			}
		}
		return result;
	}

	// A single skill owner.
	ServerPlayer *ask_who = NULL;
	if (lua_isuserdata(L, -1)) {
		SWIG_ConvertPtr(L, -1, (void**)&ask_who, SWIGTYPE_p_ServerPlayer, 0);
	}

	// Check whether the first return value (L[-2]) is the skill name string.
	if (lua_isstring(L, -2)) {
		lua_pop(L, 2);

		if (!trigger_str.isEmpty()) {
			QStringList nameList = splitLuaV2TriggerNames(trigger_str);
			foreach (const QString &name, nameList) {
				QString skillName = name.trimmed();
				if (!skillName.isEmpty()) {
					ServerPlayer *who = ask_who ? ask_who : player;
					result[who] << skillName;
				}
			}
		}
	} else {
		lua_pop(L, 2);
	}

	return result;
}

TriggerList LuaTriggerSkillV2::triggerable(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
    return luaV2TriggerList(this, SWIGTYPE_p_LuaTriggerSkillV2, event, room, player, data, m_rule);
}

TriggerList LuaEquipSkillV2::triggerable(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
    return luaV2TriggerList(this, SWIGTYPE_p_LuaEquipSkillV2, event, room, player, data, true);
}

void LuaTriggerSkillV2::willInvoke(SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (!on_willInvoke) return;

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_willInvoke, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		callback.discardError();
}

void LuaTriggerSkillV2::targetConfirming(SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (!on_targetConfirming) return;

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_targetConfirming, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		callback.discardError();
}

void LuaTriggerSkillV2::invoking(SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (!on_invoking) return;

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_invoking, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		callback.discardError();
}

void LuaTriggerSkillV2::effect(SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (!on_effectContext) return;

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_effectContext, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		callback.discardError();
}

void LuaTriggerSkillV2::effectFinished(SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (!on_effectFinished) return;

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_effectFinished, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		callback.discardError();
}

bool LuaTriggerSkillV2::checkCustomUsage(const SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!check_custom_usage)
		return TriggerSkillV2::checkCustomUsage(ctx);

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, check_custom_usage, this);
	if (!callback.push())
		return false;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 1) != 0) {
		lua_pop(L, 1);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaTriggerSkillV2::addUsage(const SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (getLimitScope() != Limit_Custom || !on_add_usage) {
		TriggerSkillV2::addUsage(ctx);
		return;
	}

	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, on_add_usage, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);
	SWIG_NewPointerObj(L, &ctx, SWIGTYPE_p_SkillContext, 0);

	if (callback.call(2, 0) != 0)
		lua_pop(L, 1);
}

bool LuaTriggerSkillV2::trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	return TriggerSkillV2::trigger(triggerEvent, room, player, data, NULL);
}

bool LuaTriggerSkillV2::trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *player, QVariant &data, ServerPlayer *owner) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	return TriggerSkillV2::trigger(triggerEvent, room, player, data, owner);
}

void LuaTriggerSkillV2::onShimingSuccess(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_shiming_success == 0)
		return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_shiming_success, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, new SkillInstanceRef(ref), SWIGTYPE_p_SkillInstanceRef, SWIG_POINTER_OWN);

	int error = callback.call(4, 0);
	if (error) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaTriggerSkillV2::onShimingFail(Room *room, ServerPlayer *player, const SkillInstanceRef &ref) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_shiming_fail == 0)
		return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_shiming_fail, this);
	if (!callback.push())
		return;

	LuaTriggerSkillV2 *self = const_cast<LuaTriggerSkillV2 *>(this);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_LuaTriggerSkillV2, 0);

	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	SWIG_NewPointerObj(L, new SkillInstanceRef(ref), SWIGTYPE_p_SkillInstanceRef, SWIG_POINTER_OWN);

	int error = callback.call(4, 0);
	if (error) {
		luaRoomCallbackError(L, callback, room);
	}
}

bool LuaScenarioRule::triggerable(const ServerPlayer *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (can_trigger == 0)
		return ScenarioRule::triggerable(target);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, can_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaScenarioRule, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1)!=0) {
		luaRoomCallbackError(L, callback, target ? target->getRoom() : nullptr);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaScenarioRule::trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_trigger == 0)
		return false;

	lua_State*L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaScenarioRule, 0);
	lua_pushinteger(L, event);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
	SWIG_NewPointerObj(L, &data, SWIGTYPE_p_QVariant, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);

	if (callback.call(5, 1)!=0) {
		luaRoomCallbackError(L, callback, room);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

#if !defined(QSAN_ENGINE_BUILD)
#include <QMessageBox>
#endif
#include <QThread>
#include <QCoreApplication>

static void Error(lua_State *L, const AuthorSkillFaults::Callback &callback)
{
	if (callback.isAuthor()) {
		callback.discardError();
		return;
	}
	const QString error_string = lua_tostring(L, -1);
	lua_pop(L, 1);
	qWarning("Lua script error: %s", error_string.toUtf8().constData());
#if !defined(QSAN_ENGINE_BUILD)
	if (QThread::currentThread() == qApp->thread()) {
		QMessageBox::warning(nullptr, "Lua script error!", error_string);
	}
#endif
}

Skill::Frequency LuaTriggerSkill::getFrequency(const Player *target) const
{
	return Skill::getFrequency(target);
}

Skill::Frequency LuaTriggerSkillV2::getFrequency(const Player *target) const
{
	return Skill::getFrequency(target);
}

static void luaCorrectSkillError(lua_State *L, const AuthorSkillFaults::Callback &callback,
                                 const char *callbackName)
{
	if (callback.isAuthor()) {
		callback.discardError();
		return;
	}
	const char *message = lua_tostring(L, -1);
	qWarning("%s error: %s", callbackName, message ? message : "unknown Lua error");
	lua_pop(L, 1);
}

bool LuaProhibitSkill::isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (is_prohibited == 0)
		return false;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, is_prohibited, this);
	if (!callback.push())
		return false;

	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaProhibitSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);
	lua_createtable(L, others.length(), 0);
	for (int i = 0; i < others.length(); i++) {
		SWIG_NewPointerObj(L, others[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}

	if (callback.call(5, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaProhibitSkillV2::isProhibited(const ProhibitSkillContext &context) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (is_prohibited == 0) return false;
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, is_prohibited, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaProhibitSkillV2, 0);
	// Like CorrectSkillContext, this read-only query is borrowed for this callback.
	SWIG_NewPointerObj(L, const_cast<ProhibitSkillContext *>(&context), SWIGTYPE_p_ProhibitSkillContext, 0);
	if (callback.call(2, 1) != 0) {
		luaCorrectSkillError(L, callback, "LuaProhibitSkillV2::is_prohibited");
		return false;
	}
	const bool result = lua_isboolean(L, -1) && lua_toboolean(L, -1);
	if (!lua_isnil(L, -1) && !lua_isboolean(L, -1))
		qWarning("LuaProhibitSkillV2::is_prohibited returned an unsupported value; prohibition ignored");
	lua_pop(L, 1);
	return result;
}

bool LuaProhibitPindianSkill::isPindianProhibited(const Player *from, const Player *to) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (is_pindianprohibited == 0)
		return false;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, is_pindianprohibited, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaProhibitPindianSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

static CorrectSkillResult luaCorrectSkillResult(lua_State *L, int currentAmount,
	const char *callbackName)
{
	if (lua_isnil(L, -1) || (lua_isboolean(L, -1) && !lua_toboolean(L, -1))) {
		lua_pop(L, 1);
		return CorrectSkillResult::noEffect();
	}
	if (lua_isboolean(L, -1)) {
		lua_pop(L, 1);
		return CorrectSkillResult::useAmount(currentAmount);
	}
	if (lua_isnumber(L, -1)) {
		const int value = static_cast<int>(lua_tointeger(L, -1));
		lua_pop(L, 1);
		return CorrectSkillResult::useAmount(value);
	}
	if (lua_isuserdata(L, -1)) {
		CorrectSkillResult *result = NULL;
		if (SWIG_ConvertPtr(L, -1, (void**)&result, SWIGTYPE_p_CorrectSkillResult, 0) == SWIG_OK && result) {
			const CorrectSkillResult converted = *result;
			lua_pop(L, 1);
			return converted;
		}
	}
	qWarning("%s returned an unsupported value; contribution ignored", callbackName);
	lua_pop(L, 1);
	return CorrectSkillResult::noEffect();
}

#define LUA_CORRECT_V2_METHOD(CLASS, METHOD, FIELD, LABEL) \
CorrectSkillResult CLASS::METHOD(const CorrectSkillContext &context) const \
{ \
	if (AuthorSkillFaults::isSkillDisabled(this)) \
		return CorrectSkillResult::noEffect(); \
	if (FIELD == 0) return CorrectSkillResult::noEffect(); \
	lua_State *L = LuaRuntime::currentState(); \
	const AuthorSkillFaults::Callback callback(L, FIELD, this); \
	if (!callback.push()) \
		return CorrectSkillResult::noEffect(); \
	SWIG_NewPointerObj(L, const_cast<CLASS *>(this), SWIGTYPE_p_##CLASS, 0); \
	SWIG_NewPointerObj(L, const_cast<CorrectSkillContext *>(&context), SWIGTYPE_p_CorrectSkillContext, 0); \
	if (callback.call(2, 1) != 0) { \
		luaCorrectSkillError(L, callback, LABEL); \
		return CorrectSkillResult::noEffect(); \
	} \
	return luaCorrectSkillResult(L, context.currentAmount, LABEL); \
}

LUA_CORRECT_V2_METHOD(LuaDistanceSkillV2, getCorrection, correct_func,
	"LuaDistanceSkillV2::correct_func")
LUA_CORRECT_V2_METHOD(LuaDistanceSkillV2, getFixedValue, fixed_func,
	"LuaDistanceSkillV2::fixed_func")
LUA_CORRECT_V2_METHOD(LuaMaxCardsSkillV2, getCorrection, correct_func,
	"LuaMaxCardsSkillV2::correct_func")
LUA_CORRECT_V2_METHOD(LuaMaxCardsSkillV2, getFixedValue, fixed_func,
	"LuaMaxCardsSkillV2::fixed_func")
LUA_CORRECT_V2_METHOD(LuaTargetModSkillV2, getCorrection, correct_func,
	"LuaTargetModSkillV2::correct_func")
LUA_CORRECT_V2_METHOD(LuaAttackRangeSkillV2, getCorrection, correct_func,
	"LuaAttackRangeSkillV2::correct_func")
LUA_CORRECT_V2_METHOD(LuaAttackRangeSkillV2, getFixedValue, fixed_func,
	"LuaAttackRangeSkillV2::fixed_func")

#undef LUA_CORRECT_V2_METHOD

int LuaDistanceSkill::getCorrect(const Player *from, const Player *to) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (correct_func == 0)
		return DistanceSkill::getCorrect(from,to);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, correct_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDistanceSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : DistanceSkill::getCorrect(from,to);
	}

	int correct = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return correct;

}

int LuaDistanceSkill::getFixed(const Player *from, const Player *to) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return -1;

	if (fixed_func == 0)
		return DistanceSkill::getFixed(from,to);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, fixed_func, this);
	if (!callback.push())
		return -1;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDistanceSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? -1 : DistanceSkill::getFixed(from,to);
	}

	int fixed = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return fixed;

}

int LuaMaxCardsSkill::getExtra(const Player *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (extra_func == 0)
		return MaxCardsSkill::getExtra(target);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, extra_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaMaxCardsSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : MaxCardsSkill::getExtra(target);
	}

	int extra = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return extra;

}

int LuaMaxCardsSkill::getFixed(const Player *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return -1;

	if (fixed_func == 0)
		return MaxCardsSkill::getFixed(target);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, fixed_func, this);
	if (!callback.push())
		return -1;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaMaxCardsSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? -1 : MaxCardsSkill::getFixed(target);
	}

	int fixed = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return fixed;

}

int LuaTargetModSkill::getResidueNum(const Player *from, const Card *card, const Player *to) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (residue_func == 0)
		return TargetModSkill::getResidueNum(from,card,to);
	if (!from || !card)
		return TargetModSkill::getResidueNum(from,card,to);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, residue_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTargetModSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : TargetModSkill::getResidueNum(from,card,to);
	}

	int residue = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return residue;

}

int LuaTargetModSkill::getDistanceLimit(const Player *from, const Card *card, const Player *to) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (distance_limit_func == 0)
		return TargetModSkill::getDistanceLimit(from,card,to);
	if (!from || !card)
		return TargetModSkill::getDistanceLimit(from,card,to);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, distance_limit_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTargetModSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);
	SWIG_NewPointerObj(L, to, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : TargetModSkill::getDistanceLimit(from,card,to);
	}

	int distance_limit = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return distance_limit;

}

int LuaTargetModSkill::getExtraTargetNum(const Player *from, const Card *card) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (extra_target_func == 0)
		return TargetModSkill::getExtraTargetNum(from,card);
	if (!from || !card)
		return TargetModSkill::getExtraTargetNum(from,card);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, extra_target_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTargetModSkill, 0);
	SWIG_NewPointerObj(L, from, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : TargetModSkill::getExtraTargetNum(from,card);
	}

	int extra = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return extra;

}

int LuaAttackRangeSkill::getExtra(const Player *target, bool include_weapon) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (extra_func == 0)
		return AttackRangeSkill::getExtra(target, include_weapon);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, extra_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaAttackRangeSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);
	lua_pushboolean(L, include_weapon);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : AttackRangeSkill::getExtra(target, include_weapon);
	}

	int extra = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return extra;

}

int LuaAttackRangeSkill::getFixed(const Player *target, bool include_weapon) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return -1;

	if (fixed_func == 0)
		return AttackRangeSkill::getFixed(target, include_weapon);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, fixed_func, this);
	if (!callback.push())
		return -1;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaAttackRangeSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);
	lua_pushboolean(L, include_weapon);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? -1 : AttackRangeSkill::getFixed(target, include_weapon);
	}

	int fixed = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return fixed;

}

bool LuaInvaliditySkill::isSkillValid(const Player *player, const Skill *skill) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return true;

	if (skill_valid == 0)
		return true;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, skill_valid, this);
	if (!callback.push())
		return true;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaInvaliditySkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, skill, SWIGTYPE_p_Skill, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return true;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaFilterSkill::viewFilter(const Card *to_select) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (view_filter == 0)
		return false;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, view_filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaFilterSkill, 0);
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Card, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

const Card *LuaFilterSkill::viewAs(const Card *originalCard) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (view_as == 0)
		return nullptr;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, view_as, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaFilterSkill, 0);
	SWIG_NewPointerObj(L, originalCard, SWIGTYPE_p_Card, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return nullptr;
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return nullptr;
}

QString LuaViewAsEquipSkill::viewAsEquip(const Player *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return QString();

	if (view_as_equip == 0)
		return QString();

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, view_as_equip, this);
	if (!callback.push())
		return QString();
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsEquipSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return QString();
	}

	const QString &result = lua_tostring(L, -1);
	lua_pop(L, 1);
	return result;
}

QString LuaCardLimitSkill::limitList(const Player *target, const Card *card) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return QString();

	if (limit_list == 0)
		return QString();

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, limit_list, this);
	if (!callback.push())
		return QString();
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaCardLimitSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return QString();
	}

	const QString &result = lua_tostring(L, -1);
	lua_pop(L, 1);
	return result;
}

QString LuaCardLimitSkill::limitPattern(const Player *target, const Card *card) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return QString();

	if (limit_pattern == 0)
		return QString();

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, limit_pattern, this);
	if (!callback.push())
		return QString();
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaCardLimitSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return QString();
	}

	const QString &result = lua_tostring(L, -1);
	lua_pop(L, 1);
	return result;
}

QString LuaCardLimitSkill::limitReason(const Player *target, const Card *card) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return QString();

	if (limit_reason == 0)
		return QString();

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, limit_reason, this);
	if (!callback.push())
		return QString();
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaCardLimitSkill, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return QString();
	}

	const QString &result = lua_tostring(L, -1);
	lua_pop(L, 1);
	return result;
}

QStringList LuaPreSelectionMetaSkill::onGeneralChoosing(Room *room, ServerPlayer *player,
											QStringList generals, const QString &reason) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return generals;

	if (on_general_choosing == 0)
		return generals;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_general_choosing, this);
	if (!callback.push())
		return generals;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaPreSelectionMetaSkill, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
	lua_createtable(L, generals.length(), 0);
	for (int i = 0; i < generals.length(); i++) {
		lua_pushstring(L, generals.at(i).toLatin1().data());
		lua_rawseti(L, -2, i + 1);
	}
	lua_pushstring(L, reason.toLatin1().data());

	if (callback.call(5, 1) != 0) {
		Error(L, callback);
		return generals;
	}

	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return generals;
	}

	QStringList result;
	size_t len = lua_rawlen(L, -1);
	for (size_t i = 1; i <= len; i++) {
		lua_rawgeti(L, -1, i);
		result << QString::fromUtf8(lua_tostring(L, -1));
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
	return result;
}

void LuaPreSelectionMetaSkill::onGeneralNotChosen(Room *room, ServerPlayer *player,
										 const QStringList &generals, const QString &chosen,
										 const QString &reason) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_general_not_chosen == 0)
		return;

	lua_State *L = room->getLuaState();

	const AuthorSkillFaults::Callback callback(L, on_general_not_chosen, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaPreSelectionMetaSkill, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);
	lua_createtable(L, generals.length(), 0);
	for (int i = 0; i < generals.length(); i++) {
		lua_pushstring(L, generals.at(i).toLatin1().data());
		lua_rawseti(L, -2, i + 1);
	}
	lua_pushstring(L, chosen.toLatin1().data());
	lua_pushstring(L, reason.toLatin1().data());

	if (callback.call(6, 0) != 0) {
		Error(L, callback);
	}
}

bool LuaAnytimeSkill::canTrigger(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (can_trigger == 0)
		return AnytimeSkill::canTrigger(player);

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, can_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaAnytimeSkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1) != 0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaAnytimeSkill::onTrigger(Room *room, ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (on_trigger == 0)
		return AnytimeSkill::onTrigger(room, player);

	lua_State *L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_trigger, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaAnytimeSkill, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(3, 1) != 0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

// ----------------------

bool LuaViewAsSkill::viewFilter(const QList<const Card *> &selected, const Card *to_select) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (view_filter == 0)
		return false;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, view_filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	lua_createtable(L, selected.length(), 0);
	for (int i = 0; i < selected.length(); i++) {
		SWIG_NewPointerObj(L, selected[i], SWIGTYPE_p_Card, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Card, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

const Card *LuaViewAsSkill::viewAs(const QList<const Card *> &cards) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (view_as == 0)
		return nullptr;

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, view_as, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	lua_createtable(L, cards.length(), 0);
	for (int i = 0; i < cards.length(); i++) {
		SWIG_NewPointerObj(L, cards[i], SWIGTYPE_p_Card, 0);
		lua_rawseti(L, -2, i + 1);
	}

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return nullptr;
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return nullptr;
}

bool LuaViewAsSkill::shouldBeVisible(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (should_be_visible == 0)
		return ViewAsSkill::shouldBeVisible(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, should_be_visible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkill::isEnabledAtPlay(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (enabled_at_play == 0)
		return ViewAsSkill::isEnabledAtPlay(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, enabled_at_play, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkill::isEnabledAtResponse(const Player *player, const QString &pattern) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (enabled_at_response == 0)
		return ViewAsSkill::isEnabledAtResponse(player, pattern);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, enabled_at_response, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	lua_pushstring(L, pattern.toLatin1());

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkill::isEnabledAtNullification(const ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (enabled_at_nullification == 0)
		return ViewAsSkill::isEnabledAtNullification(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, enabled_at_nullification, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaViewAsSkill, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

// ---------------------

bool LuaSkillCard::targetFilter(const QList<const Player *> &targets, const Player *to_select,
	const Player *self) const
{
	int maxVotes = 0;
	return targetFilter(targets, to_select, self, maxVotes);
}

bool LuaSkillCard::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self,
	int &maxVotes) const
{
	maxVotes = 0;
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0) {
		const bool canSelect = SkillCard::targetFilter(targets, to_select, self);
		maxVotes = canSelect ? 1 : 0;
		return canSelect;
	}

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); ++i) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 2)!=0) {
		Error(L, callback);
		return false;
	}

	if (lua_isnumber(L, -1) && lua_isboolean(L, -2)) {
		maxVotes = lua_tointeger(L, -1);
		bool result = lua_toboolean(L, -2);
		lua_pop(L, 2);
		return result;
	}
	lua_pop(L, 2);
	return false;
}

bool LuaSkillCard::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return SkillCard::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaSkillCard::onUse(Room *room, CardUseStruct &card_use) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (about_to_use == 0)
		return SkillCard::onUse(room, card_use);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, about_to_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, &card_use, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(3, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaSkillCard::use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_use == 0)
		return SkillCard::use(room, source, targets);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, source, SWIGTYPE_p_ServerPlayer, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_ServerPlayer, 0);
		lua_rawseti(L, -2, i + 1);
	}

	if (callback.call(4, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaSkillCard::onEffect(CardEffectStruct &effect) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_effect == 0)
		return SkillCard::onEffect(effect);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_effect, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	SWIG_NewPointerObj(L, &effect, SWIGTYPE_p_CardEffectStruct, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, effect.to ? effect.to->getRoom() : nullptr);
	}
}

const Card *LuaSkillCard::validate(CardUseStruct &cardUse) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate == 0)
		return SkillCard::validate(cardUse);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	SWIG_NewPointerObj(L, &cardUse, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : SkillCard::validate(cardUse);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : SkillCard::validate(cardUse);
}

const Card *LuaSkillCard::validateInResponse(ServerPlayer *user) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate_in_response == 0)
		return SkillCard::validateInResponse(user);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate_in_response, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaSkillCard, 0);
	SWIG_NewPointerObj(L, user, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : SkillCard::validateInResponse(user);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : SkillCard::validateInResponse(user);
}


bool LuaBasicCard::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return BasicCard::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaBasicCard::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self,
	int &maxVotes) const
{
	maxVotes = 0;
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0) {
		const bool canSelect = BasicCard::targetFilter(targets, to_select, self);
		maxVotes = canSelect ? 1 : 0;
		return canSelect;
	}

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); ++i) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 2)!=0) {
		Error(L, callback);
		return false;
	}

	if (lua_isnumber(L, -1) && lua_isboolean(L, -2)) {
		maxVotes = lua_tointeger(L, -1);
		bool result = lua_toboolean(L, -2);
		lua_pop(L, 2);
		return result;
	}
	lua_pop(L, 2);
	return false;
}

bool LuaBasicCard::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return BasicCard::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaBasicCard::onUse(Room *room, CardUseStruct &card_use) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (about_to_use == 0)
		return BasicCard::onUse(room, card_use);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, about_to_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, &card_use, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(3, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaBasicCard::use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_use == 0)
		return BasicCard::use(room, source, targets);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, source, SWIGTYPE_p_ServerPlayer, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_ServerPlayer, 0);
		lua_rawseti(L, -2, i + 1);
	}

	if (callback.call(4, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaBasicCard::onEffect(CardEffectStruct &effect) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_effect == 0)
		return BasicCard::onEffect(effect);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_effect, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, &effect, SWIGTYPE_p_CardEffectStruct, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, effect.to ? effect.to->getRoom() : nullptr);
	}
}

bool LuaBasicCard::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return BasicCard::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

const Card *LuaBasicCard::validate(CardUseStruct &cardUse) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate == 0)
		return BasicCard::validate(cardUse);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, &cardUse, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : BasicCard::validate(cardUse);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : BasicCard::validate(cardUse);
}

const Card *LuaBasicCard::validateInResponse(ServerPlayer *user) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate_in_response == 0)
		return BasicCard::validateInResponse(user);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate_in_response, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaBasicCard, 0);
	SWIG_NewPointerObj(L, user, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : BasicCard::validateInResponse(user);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : BasicCard::validateInResponse(user);
}

// ---------------------

bool LuaTrickCard::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return TrickCard::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaTrickCard::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self,
	int &maxVotes) const
{
	maxVotes = 0;
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0) {
		const bool canSelect = TrickCard::targetFilter(targets, to_select, self);
		maxVotes = canSelect ? 1 : 0;
		return canSelect;
	}

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); ++i) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 2)!=0) {
		Error(L, callback);
		return false;
	}

	if (lua_isnumber(L, -1) && lua_isboolean(L, -2)) {
		maxVotes = lua_tointeger(L, -1);
		bool result = lua_toboolean(L, -2);
		lua_pop(L, 2);
		return result;
	}
	lua_pop(L, 2);
	return false;
}

bool LuaTrickCard::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return TrickCard::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaTrickCard::onNullified(ServerPlayer *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_nullified == 0)
		return TrickCard::onNullified(target);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_nullified, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, target ? target->getRoom() : nullptr);
	}
}

bool LuaTrickCard::isCancelable(const CardEffectStruct &effect) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (is_cancelable == 0)
		return TrickCard::isCancelable(effect);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, is_cancelable, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, &effect, SWIGTYPE_p_CardEffectStruct, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}
	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaTrickCard::onUse(Room *room, CardUseStruct &card_use) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (about_to_use == 0)
		return TrickCard::onUse(room, card_use);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, about_to_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, &card_use, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(3, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaTrickCard::use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_use == 0)
		return TrickCard::use(room, source, targets);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_use, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, source, SWIGTYPE_p_ServerPlayer, 0);

	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_ServerPlayer, 0);
		lua_rawseti(L, -2, i + 1);
	}

	if (callback.call(4, 0)!=0) {
		luaRoomCallbackError(L, callback, room);
	}
}

void LuaTrickCard::onEffect(CardEffectStruct &effect) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_effect == 0)
		return TrickCard::onEffect(effect);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_effect, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, &effect, SWIGTYPE_p_CardEffectStruct, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, effect.to ? effect.to->getRoom() : nullptr);
	}
}

bool LuaTrickCard::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return TrickCard::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

const Card *LuaTrickCard::validate(CardUseStruct &cardUse) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate == 0)
		return TrickCard::validate(cardUse);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, &cardUse, SWIGTYPE_p_CardUseStruct, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : TrickCard::validate(cardUse);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : TrickCard::validate(cardUse);
}

const Card *LuaTrickCard::validateInResponse(ServerPlayer *user) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (on_validate_in_response == 0)
		return TrickCard::validateInResponse(user);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_validate_in_response, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTrickCard, 0);
	SWIG_NewPointerObj(L, user, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? nullptr : TrickCard::validateInResponse(user);
	}

	void *card_ptr;
	int result = SWIG_ConvertPtr(L, -1, &card_ptr, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	if (SWIG_IsOK(result))
		return static_cast<const Card *>(card_ptr);
	return callback.isAuthor() ? nullptr : TrickCard::validateInResponse(user);
}

bool LuaWeapon::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return Weapon::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaWeapon, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaWeapon::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return Weapon::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaWeapon, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaWeapon::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return Weapon::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaWeapon, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaWeapon::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return Weapon::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaWeapon, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaWeapon::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return Weapon::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaWeapon, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

bool LuaArmor::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return Armor::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaArmor, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaArmor::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return Armor::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaArmor, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaArmor::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return Armor::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaArmor, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaArmor::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return Armor::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaArmor, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaArmor::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return Armor::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaArmor, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

bool LuaHorse::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return Horse::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaHorse::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return Horse::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaHorse::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return Horse::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaHorse::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return Horse::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaHorse::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return Horse::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

int LuaHorse::getCorrect(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (correct_func == 0)
		return Horse::getCorrect(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, correct_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : Horse::getCorrect(player);
	}

	int correct = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return correct;

}

bool LuaOffensiveHorse::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return OffensiveHorse::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaOffensiveHorse::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return OffensiveHorse::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaOffensiveHorse::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return OffensiveHorse::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaOffensiveHorse::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return OffensiveHorse::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaOffensiveHorse::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return OffensiveHorse::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

int LuaOffensiveHorse::getCorrect(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (correct_func == 0)
		return OffensiveHorse::getCorrect(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, correct_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaOffensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : OffensiveHorse::getCorrect(player);
	}

	int correct = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return correct;

}

bool LuaDefensiveHorse::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return DefensiveHorse::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;

	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaDefensiveHorse::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return DefensiveHorse::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaDefensiveHorse::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return DefensiveHorse::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaDefensiveHorse::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return DefensiveHorse::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaDefensiveHorse::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return DefensiveHorse::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

int LuaDefensiveHorse::getCorrect(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return 0;

	if (correct_func == 0)
		return DefensiveHorse::getCorrect(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, correct_func, this);
	if (!callback.push())
		return 0;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaDefensiveHorse, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return callback.isAuthor() ? 0 : DefensiveHorse::getCorrect(player);
	}

	int correct = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return correct;

}

bool LuaTreasure::targetFilter(const QList<const Player *> &targets, const Player *to_select, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (filter == 0)
		return Treasure::targetFilter(targets, to_select, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, filter, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTreasure, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, to_select, SWIGTYPE_p_Player, 0);
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(4, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaTreasure::targetsFeasible(const QList<const Player *> &targets, const Player *self) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (feasible == 0)
		return Treasure::targetsFeasible(targets, self);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTreasure, 0);
	lua_createtable(L, targets.length(), 0);
	for (int i = 0; i < targets.length(); i++) {
		SWIG_NewPointerObj(L, targets[i], SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
	SWIG_NewPointerObj(L, self, SWIGTYPE_p_Player, 0);

	if (callback.call(3, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaTreasure::isAvailable(const Player *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (available == 0)
		return Treasure::isAvailable(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, available, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTreasure, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_Player, 0);

	if (callback.call(2, 1)!=0) {
		Error(L, callback);
		return false;
	}

	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

void LuaTreasure::onInstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_install == 0)
		return Treasure::onInstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_install, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTreasure, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}

void LuaTreasure::onUninstall(ServerPlayer *player) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return;

	if (on_uninstall == 0)
		return Treasure::onUninstall(player);

	lua_State*L = LuaRuntime::currentState();

	const AuthorSkillFaults::Callback callback(L, on_uninstall, this);
	if (!callback.push())
		return;
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_LuaTreasure, 0);
	SWIG_NewPointerObj(L, player, SWIGTYPE_p_ServerPlayer, 0);

	if (callback.call(2, 0)!=0) {
		luaRoomCallbackError(L, callback, player ? player->getRoom() : nullptr);
	}
}
static bool luaActivePCall(lua_State *L, const AuthorSkillFaults::Callback &callback,
                           int nargs, int nresults, const char *name)
{
	if (callback.call(nargs, nresults) == 0) return true;
	if (!callback.isAuthor())
		qWarning("LuaViewAsSkillV2::%s error: %s", name, lua_tostring(L, -1));
	lua_pop(L, 1);
	return false;
}

SkillInstanceRef LuaViewAsSkillV2::getUsageRef(const SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return SkillInstanceRef();

	if (!get_usage_ref) return ViewAsSkillV2::getUsageRef(ctx);
	return luaSkillUsageRef(LuaRuntime::currentState(), get_usage_ref,
		this, SWIGTYPE_p_LuaViewAsSkillV2,
		ctx, "LuaViewAsSkillV2");
}

SkillInstanceRef LuaViewAsSkillV2::getAmountRef(const SkillContext &ctx) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return SkillInstanceRef();

	if (!get_amount_ref) return ViewAsSkillV2::getAmountRef(ctx);
	return luaSkillUsageRef(LuaRuntime::currentState(), get_amount_ref,
		this, SWIGTYPE_p_LuaViewAsSkillV2,
		ctx, "LuaViewAsSkillV2 amount");
}

bool LuaViewAsSkillV2::canActivate(const ActiveSkillRequest &request) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!can_activate) return ViewAsSkillV2::canActivate(request);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, can_activate, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	if (!luaActivePCall(L, callback, 2, 1, "can_activate")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkillV2::canSelectCard(const ActiveSkillRequest &request, const Card *candidate) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!can_select_card) return ViewAsSkillV2::canSelectCard(request, candidate);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, can_select_card, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	SWIG_NewPointerObj(L, const_cast<Card *>(candidate), SWIGTYPE_p_Card, 0);
	if (!luaActivePCall(L, callback, 3, 1, "can_select_card")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkillV2::cardSelectionFeasible(const ActiveSkillRequest &request) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!card_selection_feasible) return ViewAsSkillV2::cardSelectionFeasible(request);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, card_selection_feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	if (!luaActivePCall(L, callback, 2, 1, "card_selection_feasible")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

const Card *LuaViewAsSkillV2::createCard(const ActiveSkillRequest &request) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (!create_card) return ViewAsSkillV2::createCard(request);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, create_card, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	if (!luaActivePCall(L, callback, 2, 1, "create_card")) return nullptr;
	void *card = nullptr;
	const int converted = SWIG_ConvertPtr(L, -1, &card, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	return SWIG_IsOK(converted) ? static_cast<const Card *>(card) : nullptr;
}

bool LuaViewAsSkillV2::allowDeclaration(const Player *player, const QString &name) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!allow_declaration) return ViewAsSkillV2::allowDeclaration(player, name);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, allow_declaration, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<Player *>(player), SWIGTYPE_p_Player, 0);
	lua_pushstring(L, name.toUtf8().constData());
	if (!luaActivePCall(L, callback, 3, 1, "allow_declaration")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

Card *LuaViewAsSkillV2::buildCard(const ActiveSkillRequest &request, const QString &name) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return nullptr;

	if (!build_card) return ViewAsSkillV2::buildCard(request, name);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, build_card, this);
	if (!callback.push())
		return nullptr;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	lua_pushstring(L, name.toUtf8().constData());
	if (!luaActivePCall(L, callback, 3, 1, "build_card")) return nullptr;
	void *card = nullptr;
	const int converted = SWIG_ConvertPtr(L, -1, &card, SWIGTYPE_p_Card, 0);
	lua_pop(L, 1);
	return SWIG_IsOK(converted) ? static_cast<Card *>(card) : nullptr;
}

bool LuaViewAsSkillV2::cost(Room *room, SkillContext &context, const ActiveSkillRequest &request) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!on_cost) return ViewAsSkillV2::cost(room, context, request);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, on_cost, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, &context, SWIGTYPE_p_SkillContext, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	if (!luaActivePCall(L, callback, 4, 1, "cost")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkillV2::pay(Room *room, SkillContext &context, const ActiveSkillRequest &request) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!on_pay) return ViewAsSkillV2::pay(room, context, request);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, on_pay, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, room, SWIGTYPE_p_Room, 0);
	SWIG_NewPointerObj(L, &context, SWIGTYPE_p_SkillContext, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	if (!luaActivePCall(L, callback, 4, 1, "pay")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

static void pushActiveTargets(lua_State *L, const QList<const Player *> &selected)
{
	lua_createtable(L, selected.length(), 0);
	for (int i = 0; i < selected.length(); ++i) {
		SWIG_NewPointerObj(L, const_cast<Player *>(selected.at(i)), SWIGTYPE_p_Player, 0);
		lua_rawseti(L, -2, i + 1);
	}
}

bool LuaViewAsSkillV2::canSelectTarget(const ActiveSkillRequest &request, const QList<const Player *> &selected,
		const Player *candidate) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!can_select_target) return ViewAsSkillV2::canSelectTarget(request, selected, candidate);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, can_select_target, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	pushActiveTargets(L, selected);
	SWIG_NewPointerObj(L, const_cast<Player *>(candidate), SWIGTYPE_p_Player, 0);
	if (!luaActivePCall(L, callback, 4, 1, "can_select_target")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

bool LuaViewAsSkillV2::targetsFeasible(const ActiveSkillRequest &request, const QList<const Player *> &selected) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return false;

	if (!targets_feasible) return ViewAsSkillV2::targetsFeasible(request, selected);
	lua_State *L = LuaRuntime::currentState();
	const AuthorSkillFaults::Callback callback(L, targets_feasible, this);
	if (!callback.push())
		return false;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(this), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, const_cast<ActiveSkillRequest *>(&request), SWIGTYPE_p_ActiveSkillRequest, 0);
	pushActiveTargets(L, selected);
	if (!luaActivePCall(L, callback, 3, 1, "targets_feasible")) return false;
	const bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

static ViewAsSkillV2::EffectFlow luaActiveEffectResult(lua_State *L, const LuaFunction &ref,
	const LuaViewAsSkillV2 *self, SkillContext &context, ServerPlayer *target,
	const QList<ServerPlayer *> *targets, const char *name)
{
	const AuthorSkillFaults::Callback callback(L, ref, self);
	if (!callback.push())
		return ViewAsSkillV2::FinishSkill;
	SWIG_NewPointerObj(L, const_cast<LuaViewAsSkillV2 *>(self), SWIGTYPE_p_LuaViewAsSkillV2, 0);
	SWIG_NewPointerObj(L, &context, SWIGTYPE_p_SkillContext, 0);
	int nargs = 2;
	if (target) {
		SWIG_NewPointerObj(L, target, SWIGTYPE_p_ServerPlayer, 0);
		++nargs;
	} else if (targets) {
		lua_createtable(L, targets->length(), 0);
		for (int i = 0; i < targets->length(); ++i) {
			SWIG_NewPointerObj(L, targets->at(i), SWIGTYPE_p_ServerPlayer, 0);
			lua_rawseti(L, -2, i + 1);
		}
		++nargs;
	}
	if (!luaActivePCall(L, callback, nargs, 1, name)) return ViewAsSkillV2::FinishSkill;
	const ViewAsSkillV2::EffectFlow result = lua_isnil(L, -1)
		? ViewAsSkillV2::ContinueEffects
		: static_cast<ViewAsSkillV2::EffectFlow>(lua_tointeger(L, -1));
	lua_pop(L, 1);
	return result == ViewAsSkillV2::FinishSkill ? result : ViewAsSkillV2::ContinueEffects;
}

ViewAsSkillV2::EffectFlow LuaViewAsSkillV2::effect(SkillContext &context) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return ViewAsSkillV2::FinishSkill;

	if (!on_effect) return ViewAsSkillV2::effect(context);
	return luaActiveEffectResult(LuaRuntime::currentState(), on_effect, this, context, nullptr, nullptr, "on_effect");
}

ViewAsSkillV2::EffectFlow LuaViewAsSkillV2::effectOnTarget(SkillContext &context, ServerPlayer *target) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return ViewAsSkillV2::FinishSkill;

	if (!on_effect_target) return ViewAsSkillV2::effectOnTarget(context, target);
	return luaActiveEffectResult(LuaRuntime::currentState(), on_effect_target, this, context, target, nullptr, "on_effect_target");
}

ViewAsSkillV2::EffectFlow LuaViewAsSkillV2::effectOnTargetGroup(SkillContext &context,
	const QList<ServerPlayer *> &targets) const
{
	if (AuthorSkillFaults::isSkillDisabled(this))
		return ViewAsSkillV2::FinishSkill;

	if (!on_effect_target_group) return ViewAsSkillV2::effectOnTargetGroup(context, targets);
	return luaActiveEffectResult(LuaRuntime::currentState(), on_effect_target_group, this, context, nullptr, &targets,
		"on_effect_target_group");
}

%}
