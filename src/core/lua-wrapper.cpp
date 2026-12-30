#include "author-skill-faults.h"
#include "author-lua-sandbox.h"
#include "lua-wrapper.h"
#include "room.h"
#include "room-runtime.h"
#include "lua-runtime.h"
#include "engine.h"
#include "util.h"
#ifndef QSAN_ENGINE_BUILD
#include "wind.h"
#include "mobile.h"
#include "ol.h"
#endif

extern "C" {
#include "lua.hpp"
}

LuaTriggerSkill::LuaTriggerSkill(const QString &name, Frequency frequency, const QString &limit_mark,
	bool change_skill, bool limited_skill, bool hide_skill, bool shiming_skill, const QString &waked_skills)
    : TriggerSkill(name), on_trigger(0), can_trigger(0), dynamic_frequency(0), can_wake(0)
{
    this->frequency = frequency;
    this->limit_mark = limit_mark;
    this->change_skill = change_skill;
    this->limited_skill = limited_skill;
    this->hide_skill = hide_skill;
    this->shiming_skill = shiming_skill;
    this->waked_skills = waked_skills;
    this->priority = 2;//(frequency == Skill::Wake) ? 3 : 2;
}

int LuaTriggerSkill::getPriority(TriggerEvent triggerEvent) const
{
    return priority_table.value(triggerEvent, priority);
}

SkillDialogInfo LuaTriggerSkill::getDialogInfo() const
{
    if (guhuo_type != "") {
        return SkillDialogInfo::guhuo(objectName(), guhuo_type.contains("l"), guhuo_type.contains("r"),
            !guhuo_type.startsWith("!"), guhuo_type.contains("s"), guhuo_type.contains("d"), guhuo_type.contains("u"));
    } else if (juguan_type != "") {
        return SkillDialogInfo::juguan(objectName(), juguan_type);
    } else if (tiansuan_type != "") {
        return SkillDialogInfo::tiansuan(objectName(), tiansuan_type);
    }
    return SkillDialogInfo();
}

SkillDialogInfo LuaTriggerSkillV2::getDialogInfo() const
{
    if (guhuo_type != "") {
        return SkillDialogInfo::guhuo(objectName(), guhuo_type.contains("l"), guhuo_type.contains("r"),
            !guhuo_type.startsWith("!"), guhuo_type.contains("s"), guhuo_type.contains("d"), guhuo_type.contains("u"));
    } else if (juguan_type != "") {
        return SkillDialogInfo::juguan(objectName(), juguan_type);
    } else if (tiansuan_type != "") {
        return SkillDialogInfo::tiansuan(objectName(), tiansuan_type);
    }
    return SkillDialogInfo();
}

int LuaTriggerSkillV2::getPriority(TriggerEvent triggerEvent) const
{
    return priority_table.value(triggerEvent, priority);
}

bool LuaTriggerSkillV2::collectTriggerContexts(TriggerEvent event, Room *room, ServerPlayer *player,
                                            QVariant &data, QList<SkillContext> &contexts) const
{
    if (!m_rule) return false;
    const TriggerList candidates = triggerable(event, room, player, data);
    for (auto it = candidates.cbegin(); it != candidates.cend(); ++it) {
        if (!it.key()) continue;
        for (const QString &name : it.value()) {
            // A rule selects a decision maker, never another definition or a player grant.
            if (name != objectName()) continue;
            SkillContext ctx;
            ctx.skill_name = objectName();
            ctx.owner = it.key();
            ctx.invoker = player;
            ctx.original_data = &data;
            ctx.current_event = event;
            ctx.amount = getBaseAmount();
            contexts << ctx;
        }
    }
    return true;
}

bool LuaTriggerSkillV2::recordEvent(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
    // An absent Lua callback is a no-op for every owner and instance. Avoid
    // enumerating them and resolving source/amount contexts just to return.
    if (!on_record) return true;
    if (!m_rule) return false;
    SkillContext ctx;
    ctx.skill_name = objectName();
    ctx.invoker = player;
    ctx.original_data = &data;
    ctx.current_event = event;
    ctx.amount = getBaseAmount();
    record(event, room, player, ctx);
    return true;
}

bool LuaTriggerSkillV2::prepareSource(Room *room, SkillContext &ctx) const
{
    return m_rule ? isSourceAvailable(room, ctx) : TriggerSkillV2::prepareSource(room, ctx);
}

bool LuaTriggerSkillV2::isSourceAvailable(Room *room, const SkillContext &ctx) const
{
    if (!m_rule) return TriggerSkillV2::isSourceAvailable(room, ctx);
    return room && ctx.owner && room->getAllPlayers(true).contains(ctx.owner)
        && ctx.skill_name == objectName() && ctx.instanceID == 0
        && !ctx.activationRef.isValid() && !ctx.sourceRef.isValid();
}

LuaEquipSkillV2::LuaEquipSkillV2(const char *name, const char *equipment, const char *equipmentType,
                               Frequency frequency)
    : EquipSkillV2(name, equipment), m_equipmentType(QString::fromUtf8(equipmentType))
{
    this->frequency = frequency;
}

bool LuaEquipSkillV2::triggerable(const ServerPlayer *player) const
{
    if (!player) return false;
    if (m_equipmentType == "weapon") return player->hasWeapon(m_equipmentName);
    if (m_equipmentType == "armor") return player->hasArmorEffect(m_equipmentName);
    if (m_equipmentType == "treasure") return player->hasTreasure(m_equipmentName);
    if (m_equipmentType == "offensive_horse") return player->hasOffensiveHorse(m_equipmentName);
    if (m_equipmentType == "defensive_horse") return player->hasDefensiveHorse(m_equipmentName);
    return false;
}

bool LuaEquipSkillV2::usesEventSource(const SkillContext &ctx) const
{
    if (!m_movementSource || ctx.current_event != CardsMoveOneTime || !ctx.original_data) return false;
    const CardsMoveOneTimeStruct move = ctx.original_data->value<CardsMoveOneTimeStruct>();
    if (!ctx.owner || move.from != ctx.owner) return false;
    // The event must contain this physical equipment leaving this holder's slot.
    // A Lua selector cannot manufacture a virtual grant or an unrelated departure.
    for (int i = 0; i < move.card_ids.size() && i < move.from_places.size(); ++i) {
        const Card *card = Sanguosha->getEngineCard(move.card_ids.at(i));
        if (move.from_places.at(i) == Player::PlaceEquip && card && card->objectName() == m_equipmentName)
            return true;
    }
    return false;
}

LuaProhibitSkill::LuaProhibitSkill(const QString &name, Frequency frequency)
    : ProhibitSkill(name), is_prohibited(0)
{
    this->frequency = frequency;
}

LuaProhibitSkillV2::LuaProhibitSkillV2(const QString &name, Frequency frequency)
    : ProhibitSkillV2(name), is_prohibited(0)
{
    this->frequency = frequency;
}

LuaProhibitPindianSkill::LuaProhibitPindianSkill(const QString &name, Frequency frequency)
    : ProhibitPindianSkill(name), is_pindianprohibited(0)
{
    this->frequency = frequency;
}

LuaViewAsSkill::LuaViewAsSkill(const QString &name, const QString &response_pattern, bool response_or_use,
	const QString &expand_pile, Frequency frequency, const QString &limit_mark)
    : ViewAsSkill(name), view_filter(0), view_as(0), should_be_visible(0),
    enabled_at_play(0), enabled_at_response(0), enabled_at_nullification(0)
{
    this->response_pattern = response_pattern;
    this->response_or_use = response_or_use;
    this->expand_pile = expand_pile;
    this->frequency = frequency;
    this->limit_mark = QString(limit_mark);
}

bool LuaViewAsSkillV2::isEquipSkill() const
{
    // Only the registered equipment's own active component admits a zero-instance request.
    const auto *equipment = Sanguosha
        ? dynamic_cast<const EquipSkillV2 *>(Sanguosha->getSkill(objectName())) : nullptr;
    return equipment && equipment->getViewAsSkill() == this;
}
LuaViewAsSkillV2::LuaViewAsSkillV2(const QString &name, Frequency frequency, const QString &limit_mark)
    : ViewAsSkillV2(name), can_activate(0), can_select_card(0), card_selection_feasible(0), create_card(0),
      on_cost(0), on_pay(0), can_select_target(0), targets_feasible(0), on_effect(0),
      on_effect_target(0), on_effect_target_group(0), get_usage_ref(0), get_amount_ref(0),
      allow_declaration(0), build_card(0),
      m_targetMode(SelectTargets),
      m_targetEffectMode(EachTarget), m_willThrowSelectedCards(true), m_limitScope(Limit_None),
      m_maxUsageLimit(1)
{
    this->frequency = frequency;
    this->limit_mark = limit_mark;
}

bool LuaViewAsSkillV2::willThrowSelectedCards() const
{
    return m_willThrowSelectedCards;
}

ViewAsSkillV2::TargetMode LuaViewAsSkillV2::targetMode() const
{
    return m_targetMode;
}

ViewAsSkillV2::TargetEffectMode LuaViewAsSkillV2::targetEffectMode() const
{
    return m_targetEffectMode;
}

SkillDialogInfo LuaViewAsSkillV2::getDialogInfo() const
{
    if (guhuo_type != "") {
        return SkillDialogInfo::guhuo(objectName(), guhuo_type.contains("l"), guhuo_type.contains("r"),
            !guhuo_type.startsWith("!"), guhuo_type.contains("s"), guhuo_type.contains("d"), guhuo_type.contains("u"));
    } else if (juguan_type != "") {
        return SkillDialogInfo::juguan(objectName(), juguan_type);
    } else if (tiansuan_type != "") {
        return SkillDialogInfo::tiansuan(objectName(), tiansuan_type);
    }
    return SkillDialogInfo();
}

SkillDialogInfo LuaViewAsSkill::getDialogInfo() const
{
    if (guhuo_type != "") {
        return SkillDialogInfo::guhuo(objectName(), guhuo_type.contains("l"), guhuo_type.contains("r"),
			!guhuo_type.startsWith("!"), guhuo_type.contains("s"), guhuo_type.contains("d"), guhuo_type.contains("u"));
    } else if (juguan_type != "") {
        return SkillDialogInfo::juguan(objectName(), juguan_type);
    } else if (tiansuan_type != "") {
        return SkillDialogInfo::tiansuan(objectName(), tiansuan_type);
    }
    return SkillDialogInfo();
}

LuaFilterSkill::LuaFilterSkill(const QString &name, Frequency frequency)
    : FilterSkill(name), view_filter(0), view_as(0)
{
    this->frequency = frequency;
}

LuaDistanceSkill::LuaDistanceSkill(const QString &name, Frequency frequency)
    : DistanceSkill(name), correct_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

LuaDistanceSkillV2::LuaDistanceSkillV2(const QString &name, Frequency frequency)
    : DistanceSkillV2(name), correct_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

LuaMaxCardsSkill::LuaMaxCardsSkill(const QString &name, Frequency frequency)
    : MaxCardsSkill(name), extra_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

LuaMaxCardsSkillV2::LuaMaxCardsSkillV2(const QString &name, Frequency frequency)
    : MaxCardsSkillV2(name), correct_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

LuaTargetModSkill::LuaTargetModSkill(const QString &name, const QString &pattern, Frequency frequency)
    : TargetModSkill(name), residue_func(0), distance_limit_func(0), extra_target_func(0)
{
    this->pattern = pattern;
    this->frequency = frequency;
}

LuaTargetModSkillV2::LuaTargetModSkillV2(const QString &name, const QString &pattern, Frequency frequency)
    : TargetModSkillV2(name, pattern), correct_func(0)
{
    this->frequency = frequency;
}

LuaInvaliditySkill::LuaInvaliditySkill(const QString &name, Frequency frequency)
    : InvaliditySkill(name), skill_valid(0)
{
    this->frequency = frequency;
}

LuaAttackRangeSkill::LuaAttackRangeSkill(const QString &name, Frequency frequency)
    : AttackRangeSkill(name), extra_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

LuaAttackRangeSkillV2::LuaAttackRangeSkillV2(const QString &name, Frequency frequency)
    : AttackRangeSkillV2(name), correct_func(0), fixed_func(0)
{
    this->frequency = frequency;
}

QString luaErrorWithTraceback(lua_State *L, const char *fallback)
{
    const char *msg = lua_tostring(L, -1);
    if (!msg)
        msg = fallback ? fallback : "(unknown Lua error)";
    // Use level 1 to show the Lua call stack from the caller, including file and line.
    luaL_traceback(L, L, msg, 1);
    const char *tb = lua_tostring(L, -1);
    QString result = tb ? QString::fromUtf8(tb) : QString::fromUtf8(msg);
    lua_pop(L, 1); // Remove the traceback, leaving the original error on top for lua_pop().
    return result;
}

LuaViewAsEquipSkill::LuaViewAsEquipSkill(const QString &name, Frequency frequency)
    : ViewAsEquipSkill(name), view_as_equip(0)
{
    this->frequency = frequency;
}

LuaCardLimitSkill::LuaCardLimitSkill(const QString &name, Frequency frequency)
    : CardLimitSkill(name), limit_list(0), limit_pattern(0), limit_reason(0)
{
    this->frequency = frequency;
}

LuaPreSelectionMetaSkill::LuaPreSelectionMetaSkill(const QString &name, const QString &active_skills)
    : PreSelectionMetaSkill(name), on_general_choosing(0), on_general_not_chosen(0)
{
    this->active_skills = active_skills;
}

LuaAnytimeSkill::LuaAnytimeSkill(const QString &name, Frequency frequency)
    : AnytimeSkill(name), can_trigger(0), on_trigger(0)
{
    this->frequency = frequency;
}

LuaBattleArraySkill::LuaBattleArraySkill(const QString &name, const QString &arrayType, Frequency frequency)
    : BattleArraySkill(name, arrayType), on_summon(0)
{
    this->frequency = frequency;
}

void LuaBattleArraySkill::summonFriends(ServerPlayer *player) const
{
    if (on_summon == 0) {
        BattleArraySkill::summonFriends(player);
        return;
    }
    lua_State *L = on_summon.state();
    if (!L)
        return;
    const AuthorSkillFaults::Callback callback(L, on_summon, this);
    if (!callback.push())
        return;
    lua_pushlightuserdata(L, player);
    LuaRuntime *runtime = LuaRuntime::fromState(L);
    if (runtime == nullptr)
        return;
    const int result = callback.call(1, 0);
    if (result != 0) {
        if (!callback.isAuthor())
            qWarning("LuaBattleArraySkill::summonFriends error: %s",
                     qUtf8Printable(luaErrorWithTraceback(L)));
        lua_pop(L, 1);
    }
}

static QHash<QString, const LuaSkillCard *> LuaSkillCards;

LuaSkillCard::LuaSkillCard(const QString &name, const QString &skillName)
    : SkillCard(), filter(0), feasible(0), about_to_use(0), on_use(0), on_effect(0), on_validate(0), on_validate_in_response(0)
{
	if(name.isEmpty()) return;
	setObjectName(name);
	if (skillName.isEmpty())
		m_skillName = name.toLower().remove("card");
	else
		m_skillName = skillName;
    if (!AuthorLuaSandbox::stageSkillCard(this))
        registerPrototype();
}

void LuaSkillCard::registerPrototype()
{
    EngineRuntimeContext *context = Sanguosha ? Sanguosha->currentRoomContext() : nullptr;
    RoomRuntime *runtime = context ? context->roomRuntime() : nullptr;
    if (runtime)
        runtime->registerLuaSkillCard(objectName(), this);
    else
        LuaSkillCards.insert(objectName(), this);
}

bool LuaSkillCard::hasLocalPrototype(const QString &name)
{
    EngineRuntimeContext *context = Sanguosha ? Sanguosha->currentRoomContext() : nullptr;
    RoomRuntime *runtime = context ? context->roomRuntime() : nullptr;
    return runtime ? runtime->luaSkillCard(name) != nullptr : LuaSkillCards.contains(name);
}

LuaSkillCard *LuaSkillCard::clone() const
{
    LuaSkillCard *new_card = new LuaSkillCard("", "");
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->setObjectName(objectName());
    new_card->setSkillName(m_skillName);
    new_card->setSkillInstanceId(getSkillInstanceId());

    new_card->target_fixed = target_fixed;
    new_card->will_throw = will_throw;
    new_card->can_recast = can_recast;
    new_card->mute = mute;
    new_card->handling_method = handling_method;

    new_card->m_skillInstanceId = m_skillInstanceId;
    new_card->m_skillOwner = m_skillOwner;

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->about_to_use = about_to_use;
    new_card->on_use = on_use;
    new_card->on_effect = on_effect;
    new_card->on_validate = on_validate;
    new_card->on_validate_in_response = on_validate_in_response;

    return new_card;
}

static const LuaSkillCard *lookupLuaSkillCardPrototype(const QString &name)
{
    EngineRuntimeContext *context = Sanguosha ? Sanguosha->currentRoomContext() : nullptr;
    RoomRuntime *runtime = context ? context->roomRuntime() : nullptr;
    if (runtime) {
        if (const LuaSkillCard *c = runtime->luaSkillCard(name))
            return c;
    }
    return LuaSkillCards.value(name, nullptr);
}

LuaSkillCard *LuaSkillCard::Parse(const QString &str)
{
    static QRegularExpression rx("#(\\w+):(.*):(.*)");
    static QRegularExpression e_rx("#(\\w*)\\[(\\w+):(.+)\\]:(.*):(.*)");

    // Normalize the duplicate # prefix once objectName already starts with #.
    QString wire = str;
    while (wire.startsWith(QStringLiteral("##")))
        wire.remove(0, 1);

    QString name, suit, number, subcard_str, user_string;

    QRegularExpressionMatch match = rx.match(wire);
    if (match.hasMatch()) {
        name = match.captured(1);
        subcard_str = match.captured(2);
        user_string = match.captured(3);
    } else if ((match = e_rx.match(wire)).hasMatch()) {
        name = match.captured(1);
        suit = match.captured(2);
        number = match.captured(3);
        subcard_str = match.captured(4);
        user_string = match.captured(5);
    } else
        return nullptr;

    const LuaSkillCard *c = lookupLuaSkillCardPrototype(name);
    if (!c) {
        if (name.startsWith(QLatin1Char('#')))
            c = lookupLuaSkillCardPrototype(name.mid(1));
        else
            c = lookupLuaSkillCardPrototype(QLatin1Char('#') + name);
    }
    if (c == nullptr || AuthorSkillFaults::isSkillDisabled(c)) return nullptr;

    LuaSkillCard *new_card = c->clone();

    if (subcard_str != ".")
        new_card->addSubcards(ListS2I(subcard_str.split("+")));

    if (suit.length()>0){
		static QMap<QString, Card::Suit> suit_map;
		if (suit_map.isEmpty()) {
			suit_map.insert("spade", Card::Spade);
			suit_map.insert("club", Card::Club);
			suit_map.insert("heart", Card::Heart);
			suit_map.insert("diamond", Card::Diamond);
			suit_map.insert("no_suit_red", Card::NoSuitRed);
			suit_map.insert("no_suit_black", Card::NoSuitBlack);
			//suit_map.insert("no_suit", Card::NoSuit);
		}
        new_card->setSuit(suit_map.value(suit, Card::NoSuit));
	}
    if (number.length()>0) {
        if (number == "A") new_card->setNumber(1);
        else if (number == "J") new_card->setNumber(11);
        else if (number == "Q") new_card->setNumber(12);
        else if (number == "K") new_card->setNumber(13);
        else new_card->setNumber(number.toInt());
    }
    new_card->setUserString(user_string);

    return new_card;
}

QString LuaSkillCard::toString(bool hidden) const
{
    QString name = objectName();
    if (!name.startsWith(QLatin1Char('#')))
        name.prepend(QLatin1Char('#'));
	if(hidden) return QString("%1[no_suit:0]:.:").arg(name);
    return QString("%1[%2:%3]:%4:%5").arg(name)
        .arg(getSuitString()).arg(getNumberString())
        .arg(subcardString()).arg(user_string);
}

LuaBasicCard::LuaBasicCard(Card::Suit suit, int number, const QString &obj_name, const QString &class_name, const QString &subtype)
    : BasicCard(suit, number), filter(0), feasible(0), available(0), about_to_use(0), on_use(0), on_effect(0), on_validate(0), on_validate_in_response(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
    this->subtype = subtype;
}

LuaBasicCard *LuaBasicCard::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaBasicCard *new_card = new LuaBasicCard(suit, number, objectName(), class_name, subtype);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->target_fixed = target_fixed;
    new_card->can_recast = can_recast;
    new_card->damage_card = damage_card;
    new_card->is_gift = is_gift;
    new_card->single_target = single_target;

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->available = available;
    new_card->about_to_use = about_to_use;
    new_card->on_use = on_use;
    new_card->on_effect = on_effect;
    new_card->on_validate = on_validate;
    new_card->on_validate_in_response = on_validate_in_response;

    return new_card;
}

LuaTrickCard::LuaTrickCard(Card::Suit suit, int number, const QString &obj_name, const QString &class_name, const QString &subtype)
    : TrickCard(suit, number), filter(0), feasible(0), available(0), is_cancelable(0),
    about_to_use(0), on_use(0), on_effect(0), on_nullified(0), on_validate(0), on_validate_in_response(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
    this->subtype = subtype;
}

LuaTrickCard *LuaTrickCard::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaTrickCard *new_card = new LuaTrickCard(suit, number, objectName(), class_name, subtype);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);
    new_card->subclass = subclass;

    new_card->target_fixed = target_fixed;
    new_card->can_recast = can_recast;
    new_card->damage_card = damage_card;
    new_card->is_gift = is_gift;
    new_card->single_target = single_target;

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->available = available;
    new_card->is_cancelable = is_cancelable;
    new_card->about_to_use = about_to_use;
    new_card->on_use = on_use;
    new_card->on_effect = on_effect;
    new_card->on_nullified = on_nullified;
    new_card->on_validate = on_validate;
    new_card->on_validate_in_response = on_validate_in_response;

    return new_card;
}

LuaWeapon::LuaWeapon(Card::Suit suit, int number, int range, const QString &obj_name, const QString &class_name)
    : Weapon(suit, number, range), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaWeapon *LuaWeapon::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaWeapon *new_card = new LuaWeapon(suit, number, getRange(), objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;

    return new_card;
}

LuaArmor::LuaArmor(Card::Suit suit, int number, const QString &obj_name, const QString &class_name)
    : Armor(suit, number), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaArmor *LuaArmor::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaArmor *new_card = new LuaArmor(suit, number, objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;

    return new_card;
}

LuaHorse::LuaHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name)
    : Horse(suit, number, correct), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0), correct_func(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaHorse *LuaHorse::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaHorse *new_card = new LuaHorse(suit, number, getCorrect(), objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;
    new_card->correct_func = correct_func;

    return new_card;
}

LuaOffensiveHorse::LuaOffensiveHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name)
    : OffensiveHorse(suit, number, correct), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0), correct_func(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaOffensiveHorse *LuaOffensiveHorse::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaOffensiveHorse *new_card = new LuaOffensiveHorse(suit, number, getCorrect(), objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;
    new_card->correct_func = correct_func;
    new_card->occupy_locations = occupy_locations;

    return new_card;
}

LuaDefensiveHorse::LuaDefensiveHorse(Card::Suit suit, int number, int correct, const QString &obj_name, const QString &class_name)
    : DefensiveHorse(suit, number, correct), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0), correct_func(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaDefensiveHorse *LuaDefensiveHorse::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaDefensiveHorse *new_card = new LuaDefensiveHorse(suit, number, getCorrect(), objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;
    new_card->correct_func = correct_func;
    new_card->occupy_locations = occupy_locations;

    return new_card;
}

LuaTreasure::LuaTreasure(Card::Suit suit, int number, const QString &obj_name, const QString &class_name)
    : Treasure(suit, number), filter(0), feasible(0), available(0), on_install(0), on_uninstall(0)
{
    setObjectName(obj_name);
    this->class_name = class_name;
    this->class_names = class_name.split("|");
}

LuaTreasure *LuaTreasure::clone(Card::Suit suit, int number) const
{
    if (suit == Card::SuitToBeDecided) suit = getSuit();
    if (number == -1) number = getNumber();
    LuaTreasure *new_card = new LuaTreasure(suit, number, objectName(), class_name);
    const QString authorEntry = AuthorSkillFaults::definitionEntry(this);
    if (!authorEntry.isEmpty())
        AuthorSkillFaults::markDefinition(new_card, authorEntry);

    new_card->filter = filter;
    new_card->feasible = feasible;
    new_card->target_fixed = target_fixed;
    new_card->is_gift = is_gift;
    new_card->available = available;
    new_card->on_install = on_install;
    new_card->on_uninstall = on_uninstall;

    return new_card;
}

LuaCardActionButton::LuaCardActionButton(const QString &name)
    : m_name(name), m_actionMode(0), filter(0), on_click(0)
{
}

LuaCardActionButton::~LuaCardActionButton()
{
}

void LuaCardActionButton::setIcon(const QString &iconName)
{
    m_iconName = iconName;
}

void LuaCardActionButton::setTooltip(const QString &tooltip)
{
    m_tooltip = tooltip;
}

void LuaCardActionButton::setActionMode(int mode)
{
    m_actionMode = mode;
}

LuaScenarioRule::LuaScenarioRule(Scenario *scenario)
    : ScenarioRule(scenario), can_trigger(0), on_trigger(0)
{
    //events << GameReady << EventPhaseStart << FetchDrawPileCard;
}

