#include "ai.h"
//#include "serverplayer.h"
#include "engine.h"
//#include "standard.h"
#include "maneuvering.h"
#include "lua.hpp"
#include "lua-wrapper.h"
//#include "scenario.h"
#include "aux-skills.h"
#include "settings.h"
//#include "roomthread.h"
#include "wrapped-card.h"
#include "room.h"

AI::AI(ServerPlayer *player)
    : self(player)
{
    room = player->getRoom();
    response_skill = new ResponseSkill;
    response_skill->setParent(this);
}

typedef QPair<QString, QString> RolePair;

struct RoleMapping : public QMap < RolePair, AI::Relation >
{
    void set(const QString &role1, const QString &role2, AI::Relation relation, bool bidirectional = false)
    {
        insert(qMakePair(role1, role2), relation);
        if (bidirectional)
            insert(qMakePair(role2, role1), relation);
    }

    AI::Relation get(const QString &role1, const QString &role2) const
    {
        return value(qMakePair(role1, role2), AI::Neutrality);
    }
};

AI::Relation AI::GetRelation3v3(const ServerPlayer *a, const ServerPlayer *b)
{
    QChar c = a->getRole().at(0);
    if (b->getRole().startsWith(c))
        return Friend;
    return Enemy;
}

AI::Relation AI::GetRelationHegemony(const ServerPlayer *a, const ServerPlayer *b)
{
    if (!a || !b || a->getRoom() != b->getRoom())
        return Neutrality;
    if (a == b)
        return Friend;

    // Hegemony relations consume only the existing public-faction query.  The
    // room tag and another player's actual generals stay outside this boundary.
    const QString aKingdom = a->getSeemingKingdom();
    const QString bKingdom = b->getSeemingKingdom();
    const auto knownFaction = [](const QString &kingdom) {
        return !kingdom.isEmpty() && kingdom != QLatin1String("unknown")
            && kingdom != QLatin1String("god");
    };

    // This is a public pairwise query, so an unknown faction on either side
    // remains neutral.  Viewer-owned prospective prediction stays in the
    // existing willBeFriendWith() call sites.
    if (!knownFaction(aKingdom) || !knownFaction(bKingdom))
        return Neutrality;

    // Keep public recruitment/alliance semantics in Player::isFriendWith().
    if (a->isFriendWith(b))
        return Friend;
    if (aKingdom == QLatin1String("careerist")
        || bKingdom == QLatin1String("careerist"))
        return Enemy;
    return aKingdom == bKingdom ? Friend : Enemy;
}

AI::Relation AI::GetRelation(const ServerPlayer *a, const ServerPlayer *b)
{
    if (a == b) return Friend;
    // Function-local const initialization keeps concurrent rooms from
    // observing a partially populated role table.
    static const auto map = [] {
        RoleMapping result;
        result.set("lord", "lord", Friend);
        result.set("lord", "rebel", Enemy);
        result.set("lord", "loyalist", Friend);
        result.set("lord", "renegade", Neutrality);

        result.set("loyalist", "loyalist", Friend);
        result.set("loyalist", "lord", Friend);
        result.set("loyalist", "rebel", Enemy);
        result.set("loyalist", "renegade", Neutrality);

        result.set("rebel", "rebel", Friend);
        result.set("rebel", "lord", Enemy);
        result.set("rebel", "loyalist", Enemy);
        result.set("rebel", "renegade", Neutrality);

        result.set("renegade", "lord", Friend);
        result.set("renegade", "loyalist", Neutrality);
        result.set("renegade", "rebel", Neutrality);
        result.set("renegade", "renegade", Neutrality);

        return result;
    }();
    const QString roleA = a->getRole();
    const QString roleB = b->getRole();
    // Only entries involving a renegade differ in the other two tables.
    if (roleA != QLatin1String("renegade") && roleB != QLatin1String("renegade"))
        return map.get(roleA, roleB);
    static const auto map_good = [] {
        RoleMapping result = map;
        result.set("renegade", "loyalist", Enemy, false);
        result.set("renegade", "lord", Neutrality, true);
        result.set("renegade", "rebel", Friend, false);
        return result;
    }();
    static const auto map_bad = [] {
        RoleMapping result = map;
        result.set("renegade", "loyalist", Neutrality, true);
        result.set("renegade", "rebel", Enemy, true);
        return result;
    }();

    // This is the original native balance, never exported to the isolated
    // policy. Keep no pair answers. Role changes and replacement of the
    // exact living roster invalidate the aggregate, including during setup.
    static thread_local QList<ServerPlayer *> roster;
    static thread_local quint64 generation = 0;
    static thread_local int good = 0;
    const auto seats = a->getRoom()->getAlivePlayers();
    const auto current = Player::controlStateGeneration();
    if (generation != current || roster.size() != seats.size() || !roster.isSharedWith(seats)) {
        int balance = 0;
        for (ServerPlayer *p : seats) {
            switch (p->getRoleEnum()) {
            case Player::Lord:
            case Player::Loyalist: ++balance; break;
            case Player::Rebel: --balance; break;
            default: break;
            }
        }
        roster = seats;
        generation = current;
        good = balance;
    }
    if (good>0) return map_good.get(roleA, roleB);
    else if (good<0) return map_bad.get(roleA, roleB);
    return map.get(roleA, roleB);
}

AI::Relation AI::relationTo(const ServerPlayer *other) const
{
    if (self == other)
        return Friend;

    const Scenario *scenario = room->getScenario();
    if (scenario)
        return scenario->relationTo(self, other);

    if (room->getMode() == "06_3v3" || room->getMode() == "06_XMode" || room->getMode() == "08_defense" || room->getMode() == "04_2v2")
        return GetRelation3v3(self, other);
    else if (Config.EnableHegemony)
        return GetRelationHegemony(self, other);

    return GetRelation(self, other);
}

bool AI::isFriend(const ServerPlayer *other) const
{
    return relationTo(other) == Friend;
}

bool AI::isEnemy(const ServerPlayer *other) const
{
    return relationTo(other) == Enemy;
}

QList<ServerPlayer *> AI::getEnemies() const
{
    QList<ServerPlayer *> enemies;
    foreach(ServerPlayer *p, room->getOtherPlayers(self))
        if (isEnemy(p)) enemies << p;

    return enemies;
}

QList<ServerPlayer *> AI::getFriends() const
{
    QList<ServerPlayer *> friends;
    foreach(ServerPlayer *p, room->getOtherPlayers(self))
        if (isFriend(p)) friends << p;

    return friends;
}

AIResult AI::decide(const AIRequest &request)
{
    AIResult result;
    result.decisionId = request.decisionId;
    result.stateRevision = request.stateRevision;
    if (request.hasSkillActionContext)
        return result;
    result.handled = true;
    if (request.kind == AIRequest::Activate) {
        CardUseStruct use;
        use.from = self;
        activate(use);
        if (!use.card)
            return result;
        result.kind = AIResult::UseCard;
        result.action.legacyCardString = use.card->toString();
        foreach (ServerPlayer *target, use.to) {
            if (target)
                result.action.selectedTargetNames << target->objectName();
        }
        if (use.hasSkillActivationRequest
            && use.activationRef.isValid() && use.sourceRef.isValid()) {
            result.action.hasSkillActionContext = true;
            result.action.skillActionContext.activationRef = use.activationRef;
            result.action.skillActionContext.sourceRef = use.sourceRef;
            result.action.skillActionContext.activationQuotaAvailable = true;
            result.action.skillActionContext.sourceQuotaAvailable = true;
        } else if (const ActiveSkillCard *active = qobject_cast<const ActiveSkillCard *>(use.card)) {
            if (!active->getActivationSkillName().isEmpty()
                && active->getActivationSkillInstanceId() > 0) {
                // SkillCard::toString() returns only the class name, and Card::Parse cannot restore a V2 skill instance;
                // pass the instance to applyResult to rebuild its context and proxy.
                result.action.legacyCardString.clear();
                result.action.selectedCardIds = active->getSubcards();
                result.action.userString = active->getUserString();
                result.action.hasSkillActionContext = true;
                result.action.skillActionContext.activationRef = SkillInstanceRef(self->objectName(),
                    SkillInstanceKey(active->getActivationSkillName(),
                                     active->getActivationSkillInstanceId()));
            }
        }
        return result;
    }

    const QString answer = askForUseCard(request.pattern, request.prompt,
                                         request.handlingMethod);
    if (answer.isEmpty() || answer == QStringLiteral("."))
        return result;
    result.kind = AIResult::UseCard;
    result.action.legacyCardString = answer;
    return result;
}

void AI::filterEvent(TriggerEvent, ServerPlayer *, const QVariant &)
{
    // dummy
}

void AI::activate(CardUseStruct &card_use)
{
    foreach (const Card *card, self->getHandcards()) {
        if (card->targetFixed()&&card->isAvailable(self)) {
            if (useCard(card)) {
                card_use.card = card;
                card_use.from = self;
                break;
            }
        }
    }
}

bool AI::useCard(const Card *card)
{
    if (card->isKindOf("EquipCard")) {
        const EquipCard *equip = qobject_cast<const EquipCard *>(card->getRealCard());
		if(!self->getEquip(equip->location())) return true;
        switch (equip->location()) {
        case EquipCard::WeaponLocation: {
			const Weapon *new_weapon = qobject_cast<const Weapon *>(equip);
            const Weapon *ole_weapon = qobject_cast<const Weapon *>(self->getWeapon());
            return new_weapon->getRange(self) > ole_weapon->getRange(self);
        }
        case EquipCard::ArmorLocation: return !self->getArmor();
        case EquipCard::OffensiveHorseLocation: return !self->getOffensiveHorse();
        case EquipCard::DefensiveHorseLocation: return !self->getDefensiveHorse();
        case EquipCard::TreasureLocation: return !self->getTreasure();
        default:
            return true;
        }
    }
    return card->isDamageCard()&&getEnemies().length()>=getFriends().length();
}

Card::Suit AI::askForSuit(const QString &)
{
    return Card::AllSuits[qsanRandomBounded(4)];
}

QString AI::askForKingdom(QStringList kingdoms)
{
    ServerPlayer *lord = room->getLord();
    if (lord&&lord!=self){
		if(isEnemy(lord)){
			foreach (QString k, kingdoms) {
				if(k!=lord->getKingdom())
					return k;
			}
		}else{
			foreach (const Skill *s, lord->getVisibleSkillList()) {
				if(s->isLordSkill()){
					foreach (QString k, kingdoms) {
						if(k==lord->getKingdom())
							return k;
					}
				}
			}
		}
	}
	qsanShuffle(kingdoms);
	foreach (ServerPlayer *p, room->getAlivePlayers()) {
		foreach (const Skill *s, p->getVisibleSkillList()) {
			if(s->getDescription(p).contains("势力数")){
				foreach (QString k, kingdoms) {
					if(k==p->getKingdom()){
						if(isEnemy(p))
							return k;
					}else{
						if(isFriend(p))
							return k;
					}
				}
			}
		}
	}
	return kingdoms.first();/*
    QString role;

    switch (self->getRoleEnum()) {
    case Player::Lord: role = kingdoms.at(qsanRandomBounded(kingdoms.length())); break;
    case Player::Renegade:
    case Player::Rebel: {
        if ((lord->hasLordSkill("xueyi") && self->getRoleEnum() == Player::Rebel) || lord->hasLordSkill("shichou"))
            role = "wei";
        else
            role = lord->getKingdom();
        break;
    }
    case Player::Loyalist: {
        if (lord->getGeneral()->isLord())
            role = lord->getKingdom();
        else if (lord->getGeneral2() && lord->getGeneral2()->isLord())
            role = lord->getGeneral2()->getKingdom();
        else {
            if (lord->hasSkill("yongsi")) kingdoms.removeOne(lord->getKingdom());
            role = kingdoms.at(qsanRandomBounded(kingdoms.length()));
        }
        break;
    }
    default:
        break;
    }

    return role;*/
}

bool AI::askForSkillInvoke(const QString &, const QVariant &)
{
    return false;
}

QString AI::askForChoice(const QString &, const QString &choice, const QVariant &)
{
    QStringList choices = choice.split("+");
    return choices.at(qsanRandomBounded(choices.length()));
}

QString AI::askForTriggerOrder(const QString &, QMap<ServerPlayer*, QStringList> &skills,
                                   bool, const QVariant &)
{
    QStringList allSkills;
    QMap<ServerPlayer*, QStringList>::iterator it;
    for (it = skills.begin(); it != skills.end(); ++it) {
        foreach (const QString &skill, it.value()) {
            if (!allSkills.contains(skill))
                allSkills << skill;
        }
    }
    if (allSkills.isEmpty())
        return QString();
    return allSkills.at(qsanRandomBounded(allSkills.length()));
}

QList<int> AI::askForDiscard(const QString &, int, int min_num, bool optional, bool include_equip, const QString &pattern)
{
    if (optional) return QList<int>();
    return self->forceToDiscard(min_num, include_equip, self->hasFlag("Global_AIDiscardExchanging"), pattern);
}

const Card *AI::askForNullification(const Card *, ServerPlayer *, ServerPlayer *, bool)
{
    return nullptr;
}

int AI::askForCardChosen(ServerPlayer *, const QString &, const QString &, Card::HandlingMethod)
{
    return -1;
}

const Card *AI::askForCard(const QString &pattern, const QString &prompt, const QVariant &data, const Card::HandlingMethod method)
{
    Q_UNUSED(prompt);
    Q_UNUSED(data);

    QString match = pattern;
    if (match.endsWith(QLatin1Char('!')))
        match.chop(1);
    foreach (const Card *card, self->getCards("he")) {
        if (self->isCardLimited(card, method))
            continue;
        if (Sanguosha->matchPattern(match, self, card))
            return card;
    }
    return nullptr;
}

QString AI::askForUseCard(const QString &, const QString &, const Card::HandlingMethod)
{
    return ".";
}

int AI::askForAG(const QList<int> &card_ids, bool refusable, const QString &)
{
    if (refusable)
        return -1;

    return card_ids.at(qsanRandomBounded(card_ids.length()));
}

const Card *AI::askForCardShow(ServerPlayer *, const QString &)
{
    return self->getRandomHandCard();
}

static bool CompareByNumber(const Card *c1, const Card *c2)
{
    return c1->getNumber() < c2->getNumber();
}

const Card *AI::askForPindian(ServerPlayer *requestor, const QString &reason)
{
    QList<const Card *> cards = self->getHandcards();
    std::sort(cards.begin(), cards.end(), CompareByNumber);

    // zhiba special case
    if (reason == "zhiba_pindian" && self->hasLordSkill("zhiba"))
        return cards.last();

    if (requestor != self && isFriend(requestor))
        return cards.first();
    return cards.last();
}

ServerPlayer *AI::askForPlayerChosen(const QList<ServerPlayer *> &targets, const QString &reason)
{
    Q_UNUSED(reason);
    return targets.at(qsanRandomBounded(targets.length()));
}

QList<ServerPlayer *> AI::askForPlayersChosen(const QList<ServerPlayer *> &targets, const QString &reason, int min_num, int max_num)
{
    Q_UNUSED(reason)
    Q_UNUSED(max_num)
    QList<ServerPlayer *> result, copy = targets;
    while (result.length() < min_num) {
        if (copy.isEmpty()) break;
        result << copy.takeAt(qsanRandomBounded(copy.length()));
    }
    return result;
}

const Card *AI::askForSinglePeach(ServerPlayer *dying)
{
    if (isFriend(dying)) {
        foreach (int id, self->getHandPile()) {
            const Card *card = Sanguosha->getCard(id);
			if(self->isLocked(card)||self->isProhibited(dying,card)) continue;
			if (card->isKindOf("Peach") && self->getMark("Global_PreventPeach")<1)
                return card;
            if (card->isKindOf("Analeptic") && dying == self)
                return card;
        }
        foreach (const Card *card, self->getHandcards()) {
            if(self->isLocked(card)||self->isProhibited(dying,card)) continue;
			if (card->isKindOf("Peach") && self->getMark("Global_PreventPeach")<1)
                return card;
            if (card->isKindOf("Analeptic") && dying == self)
                return card;
        }
    }
    return nullptr;
}

ServerPlayer *AI::askForYiji(const QList<int> &, const QString &, int &)
{
    return nullptr;
}

void AI::askForGuanxing(const QList<int> &cards, QList<int> &up, QList<int> &bottom, int guanxing_type)
{
    Q_UNUSED(bottom);
    Q_UNUSED(guanxing_type);

    if (guanxing_type == Room::GuanxingDownOnly) {
        bottom = cards;
        up.clear();
    } else {
        up = cards;
        bottom.clear();
    }
}

QString AI::askForGeneral(const QStringList &generals, const QString &default_choice, const QString &reason)
{
    Q_UNUSED(reason);
    if (!default_choice.isEmpty() && generals.contains(default_choice))
        return default_choice;
    if (!generals.isEmpty())
        return generals.at(qsanRandomBounded(generals.length()));
    return "caocao";
}

LuaAI::LuaAI(ServerPlayer *player)
    : AI(player), callback(0)
{
}

QString LuaAI::askForUseCard(const QString &pattern, const QString &prompt, const Card::HandlingMethod method)
{
    if (callback == 0)
        return AI::askForUseCard(pattern, prompt, method);
    lua_State*L = room->getLuaState();

    pushCallback(L, __FUNCTION__);
    lua_pushstring(L, pattern.toLatin1());
    lua_pushstring(L, prompt.toLatin1());
    lua_pushinteger(L, method);

    int error = LuaRuntime::protectedCall(L, 4, 1, 0);
    QString result;
    if (error != 0)
        result = luaErrorWithTraceback(L);
    else
        result = QString::fromUtf8(lua_tostring(L, -1));
    lua_pop(L, 1);

    if (error!=0) {
        room->output(result);
        return ".";
    }
    return result;
}

QList<int> LuaAI::askForDiscard(const QString &reason, int discard_num, int min_num, bool optional, bool include_equip, const QString &pattern)
{
    lua_State*L = room->getLuaState();

    pushCallback(L, __FUNCTION__);
    lua_pushstring(L, reason.toLatin1());
    lua_pushinteger(L, discard_num);
    lua_pushinteger(L, min_num);
    lua_pushboolean(L, optional);
    lua_pushboolean(L, include_equip);
    lua_pushstring(L, pattern.toLatin1());

    if (LuaRuntime::protectedCall(L, 7, 1, 0)!=0) {
		const QString error_msg = luaErrorWithTraceback(L);
		lua_pop(L, 1);
		room->output(error_msg);
        return AI::askForDiscard(reason, discard_num, min_num, optional, include_equip, pattern);
    }

    QList<int> result;
    if (getTable(L, result))
        return result;
    return AI::askForDiscard(reason, discard_num, min_num, optional, include_equip, pattern);
}

bool LuaAI::getTable(lua_State*L, QList<int> &table)
{
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    size_t len = lua_rawlen(L, -1);
    for (size_t i = 1; i <= len; i++) {
        lua_rawgeti(L, -1, i);
        table << lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    return true;
}

int LuaAI::askForAG(const QList<int> &card_ids, bool refusable, const QString &reason)
{
    lua_State*L = room->getLuaState();

    pushCallback(L, __FUNCTION__);
    pushQIntList(L, card_ids);
    lua_pushboolean(L, refusable);
    lua_pushstring(L, reason.toLatin1());

    if (LuaRuntime::protectedCall(L, 4, 1, 0)!=0) {
		const QString error_msg = luaErrorWithTraceback(L);
		lua_pop(L, 1);
		room->output(error_msg);
        return AI::askForAG(card_ids, refusable, reason);
    }

    int card_id = lua_tointeger(L, -1);
    lua_pop(L, 1);

    return card_id;
}

void LuaAI::pushCallback(lua_State*L, const char *function_name)
{
    Q_ASSERT(callback);

    callback.push(L);
    lua_pushstring(L, function_name);
}

void LuaAI::pushQIntList(lua_State*L, const QList<int> &list)
{
    lua_createtable(L, list.length(), 0);

    for (int i = 0; i < list.length(); i++) {
        lua_pushinteger(L, list.at(i));
        lua_rawseti(L, -2, i + 1);
    }
}

void LuaAI::askForGuanxing(const QList<int> &cards, QList<int> &up, QList<int> &bottom, int guanxing_type)
{
    lua_State*L = room->getLuaState();

    pushCallback(L, __FUNCTION__);
    pushQIntList(L, cards);
    lua_pushinteger(L, guanxing_type);

    if (LuaRuntime::protectedCall(L, 3, 2, 0)!=0) {
		const QString error_msg = luaErrorWithTraceback(L);
		lua_pop(L, 1);
		room->output(error_msg);
        return AI::askForGuanxing(cards, up, bottom, guanxing_type);
    }
    size_t len = lua_rawlen(L, -1);
    for (size_t i = 1; i <= len; i++) {
        lua_rawgeti(L, -1, i);
        bottom << lua_tointeger(L, -1);
		lua_pop(L, 1);
    }
	len = lua_rawlen(L, -2);
    for (size_t i = 1; i <= len; i++) {
        lua_rawgeti(L, -2, i);
        up << lua_tointeger(L, -1);
		lua_pop(L, 1);
    }
    //getTable(L, bottom);
    //getTable(L, up);
}

QString LuaAI::askForGeneral(const QStringList &generals, const QString &default_choice, const QString &reason)
{
    if (callback == 0)
        return AI::askForGeneral(generals, default_choice, reason);
    lua_State *L = room->getLuaState();

    pushCallback(L, __FUNCTION__);
    lua_createtable(L, generals.length(), 0);
    for (int i = 0; i < generals.length(); i++) {
        lua_pushstring(L, generals.at(i).toLatin1().data());
        lua_rawseti(L, -2, i + 1);
    }
    lua_pushstring(L, default_choice.toLatin1().data());
    lua_pushstring(L, reason.toLatin1().data());

    if (LuaRuntime::protectedCall(L, 4, 1, 0) != 0) {
        const QString error_msg = luaErrorWithTraceback(L);
        lua_pop(L, 1);
        room->output(error_msg);
        return AI::askForGeneral(generals, default_choice, reason);
    }

    QString result = lua_tostring(L, -1);
    lua_pop(L, 1);

    if (result.isEmpty())
        return AI::askForGeneral(generals, default_choice, reason);

    return result;
}

