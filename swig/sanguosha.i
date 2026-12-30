%module sgs

%{

#include "author-lua-sandbox.h"
#include "structs.h"
#include "engine.h"
#include "wrapped-card.h"
#include "ai.h"
#include "ai-runtime.h"
#include "room.h"
#include "room-roster.h"
#include "roomthread.h"
#include "skill-owner-index.h"
#include "lua-wrapper.h"
#include "card-lifetime-manager.h"
#include <cstring>
#include <stdexcept>

namespace QSanEngine {
extern Player *Self;
}

//#include <QDir>

// Install the lifetime hooks before native.i and generated wrappers use them.
static void qsgsCardNewPointerObj(lua_State *state, void *pointer,
                                 swig_type_info *type, int owner);
static int qsgsCardConvertPtr(lua_State *state, int index, void **pointer,
                              swig_type_info *type, int flags);
static void *qsgsCardMustGetPtr(lua_State *state, int index, swig_type_info *type,
                               int flags, int argnum, const char *functionName);

#undef SWIG_NewPointerObj
#undef SWIG_ConvertPtr
#undef SWIG_MustGetPtr
#define SWIG_NewPointerObj(L, ptr, type, owner) \
    qsgsCardNewPointerObj(L, (void *)(ptr), type, owner)
#define SWIG_ConvertPtr(L, index, ptr, type, flags) \
    qsgsCardConvertPtr(L, index, ptr, type, flags)
#define SWIG_MustGetPtr(L, index, type, flags, argnum, fnname) \
    qsgsCardMustGetPtr(L, index, type, flags, argnum, fnname)

%}

%include "naturalvar.i"
%include "native.i"
%include "qvariant.i"
%include "list.i"

// These state conveniences accept a dense array of strings, with no delimiter
// encoding or numeric coercion. Leave existing QStringList bindings unchanged.
%typemap(in, checkfn = "lua_istable") QStringList stateStrings
%{
{
    const size_t count = lua_rawlen(L, $input);
    size_t entries = 0;
    lua_pushnil(L);
    while (lua_next(L, $input)) {
        if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1
            || static_cast<size_t>(lua_tointeger(L, -2)) > count
            || lua_type(L, -1) != LUA_TSTRING) {
            lua_pop(L, 2);
            SWIG_fail_arg("$symname", $argnum, "dense string array");
        }
        ++entries;
        lua_pop(L, 1);
    }
    if (entries != count) SWIG_fail_arg("$symname", $argnum, "dense string array");
    for (size_t i = 0; i < count; ++i) {
        lua_rawgeti(L, $input, i + 1);
        size_t length = 0;
        const char *value = lua_tolstring(L, -1, &length);
        $1 << QString::fromUtf8(value, static_cast<int>(length));
        lua_pop(L, 1);
    }
}
%}

%typemap(out) QStringList Player::getSkillInstanceStateStringList
%{
    lua_createtable(L, $1.size(), 0);
    for (int i = 0; i < $1.size(); ++i) {
        const QByteArray value = $1.at(i).toUtf8();
        lua_pushlstring(L, value.constData(), value.size());
        lua_rawseti(L, -2, i + 1);
    }
    SWIG_arg++;
%}

// World views cross Lua boundaries as owned primitive tables, never userdata.
%typemap(out) AIWorldView %{
    AiLuaRuntime::pushWorldView(L, $1);
    SWIG_arg++;
%}

%init %{
	lua_CFunction cardGc = [](lua_State *state) -> int {
		if (!lua_isuserdata(state, 1))
			return 0;
		swig_lua_userdata *userdata = (swig_lua_userdata *)lua_touserdata(state, 1);
		Card *card = static_cast<Card *>(userdata->ptr);
		bool originalOwner = userdata->own != 0;
		const auto boundToken = globalCardLifetimeManager().releaseWrapperBinding(
			lua_touserdata(state, 1), &originalOwner);
		if (!boundToken)
			return SWIG_Lua_class_destruct(state);
		if (!card) {
			userdata->own = 0;
			return 0;
		}
		if (originalOwner && globalCardLifetimeManager().isLive(boundToken)) {
			if (card->parent())
				globalCardLifetimeManager().markAdopted(boundToken);
			else
				globalCardLifetimeManager().requestLuaDelete(boundToken);
		}
		userdata->own = 0;
		userdata->ptr = nullptr;
		return 0;
	};
	lua_CFunction equalsFunction = [](lua_State *state) -> int {
		if (!lua_isuserdata(state, 1) || !lua_isuserdata(state, 2))
			return 0;
		const auto leftToken = globalCardLifetimeManager().wrapperBinding(
			lua_touserdata(state, 1));
		const auto rightToken = globalCardLifetimeManager().wrapperBinding(
			lua_touserdata(state, 2));
		const bool leftCard = !!leftToken;
		const bool rightCard = !!rightToken;
		if (leftCard || rightCard) {
			if (!leftCard || !rightCard)
				lua_pushboolean(state, 0);
			else {
				lua_pushboolean(state, leftToken && rightToken && leftToken.get() == rightToken.get());
			}
			return 1;
		}
		return SWIG_Lua_class_equal(state);
	};
	lua_pushcfunction(L, equalsFunction);
	const int pointerEquals = lua_gettop(L);
	for (int i = 0; swig_types[i]; ++i) {
		if (!swig_types[i]->clientdata) continue;
		swig_lua_class *clss = (swig_lua_class *)swig_types[i]->clientdata;
		SWIG_Lua_get_class_metatable(L, clss->name);
		if (lua_istable(L, -1)) {
            lua_pushliteral(L, "__newindex");
            lua_rawget(L, -2);
            if (lua_isfunction(L, -1)) {
                lua_pushcclosure(L, [](lua_State *state) -> int {
                    if (AuthorLuaSandbox::isAuthorLuaCall(state)) {
                        QObject *object = nullptr;
                        if (SWIG_IsOK(SWIG_Lua_ConvertPtr(state, 1, reinterpret_cast<void **>(&object),
                                                         SWIGTYPE_p_QObject, 0))
                            && !AuthorLuaSandbox::canWriteFields(state, object))
                            return luaL_error(state, "Author Lua cannot modify another package's definitions");
                    }
                    lua_pushvalue(state, lua_upvalueindex(1));
                    lua_insert(state, 1);
                    lua_call(state, 3, 0);
                    return 0;
                }, 1);
                lua_setfield(L, -2, "__newindex");
            } else {
                lua_pop(L, 1);
            }
            const bool cardClass = qsgsCardExposure(swig_types[i])
                || qsgsQObjectExposure(swig_types[i]);
			if (cardClass) {
				lua_pushstring(L, "__eq");
				lua_pushvalue(L, pointerEquals);
				lua_rawset(L, -3);
				lua_pushstring(L, "__gc");
				lua_pushcfunction(L, cardGc);
				lua_rawset(L, -3);
			}
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
%}

// These guards also cover native wrappers reached from a trusted helper
// while an author callback is on the Lua stack.
%define AUTHOR_BLOCK(METHOD)
%exception METHOD {
    if (AuthorLuaSandbox::isAuthorLuaCall(L)) {
        lua_pushliteral(L, "Native method is disabled in author Lua");
        SWIG_fail;
    }
    $action
}
%enddef

%define AUTHOR_OWNED_METHOD(METHOD)
%exception METHOD {
    if (AuthorLuaSandbox::isAuthorLuaCall(L) && !AuthorLuaSandbox::canWriteFields(L, arg1)) {
        lua_pushliteral(L, "Author Lua cannot modify another package's definitions");
        SWIG_fail;
    }
    $action
}
%enddef

// Pair non-owning constructor results with their subsequent pointer wrapper.
%define AUTHOR_TRACK_CTOR(CLASS)
%exception CLASS::CLASS {
    $action
    if (AuthorLuaSandbox::isAuthorLuaCall(L) && result)
        AuthorLuaSandbox::markPendingDefinition(result);
}
%enddef

AUTHOR_BLOCK(QObject::deleteLater)
AUTHOR_BLOCK(QObject::setProperty)
AUTHOR_BLOCK(Skill::setProperty)
AUTHOR_BLOCK(WrappedCard::deleteLater)
AUTHOR_BLOCK(ServerPlayer::saveRecord)
AUTHOR_BLOCK(ServerPlayer::setSocket)
AUTHOR_BLOCK(Room::addSocket)
AUTHOR_BLOCK(Room::doScript)
AUTHOR_BLOCK(Room::getLuaState)
AUTHOR_BLOCK(Room::askForQml)
AUTHOR_BLOCK(Room::addQmlElement)
AUTHOR_BLOCK(Room::updateQmlElement)
AUTHOR_BLOCK(Room::removeQmlElement)
AUTHOR_BLOCK(Room::clearQmlElements)
AUTHOR_BLOCK(Room::setUiElement)
AUTHOR_BLOCK(Room::setUiSlot)
AUTHOR_BLOCK(Room::setUiFile)
AUTHOR_BLOCK(Room::setUiThemePack)
AUTHOR_BLOCK(Room::setUiColor)
AUTHOR_BLOCK(Room::resetUi)
AUTHOR_BLOCK(Room::doNotify)
AUTHOR_BLOCK(Room::doBroadcastNotify)
AUTHOR_BLOCK(Engine::addQmlMark)
AUTHOR_BLOCK(Engine::setAiData)
AUTHOR_BLOCK(Engine::getAiData)
AUTHOR_BLOCK(Engine::setPackage)
AUTHOR_BLOCK(Engine::getPackage)
AUTHOR_BLOCK(Engine::finishLuaDefinitions)
AUTHOR_BLOCK(Engine::addScenario)
AUTHOR_BLOCK(Engine::addModes)
AUTHOR_BLOCK(Engine::setGameModeShuffleSeats)
AUTHOR_BLOCK(Engine::setGameModeLordWelfare)
AUTHOR_BLOCK(Engine::setGameModeRewardPolicy)
AUTHOR_BLOCK(Engine::setGameModeWinPolicy)
AUTHOR_BLOCK(Engine::addModeGroup)
AUTHOR_BLOCK(Engine::addRoleMapping)
AUTHOR_BLOCK(Engine::addSkipGeneralMode)
AUTHOR_BLOCK(Engine::removeSkipGeneralMode)
AUTHOR_BLOCK(Engine::addShowRoleMode)
AUTHOR_BLOCK(Engine::removeShowRoleMode)
AUTHOR_BLOCK(Engine::addBanPackage)
AUTHOR_BLOCK(Engine::setZhinangCard)
AUTHOR_BLOCK(Engine::addResourceAlias)
AUTHOR_BLOCK(Engine::setAudioType)
AUTHOR_BLOCK(Engine::playAudioEffect)
AUTHOR_BLOCK(Engine::playSystemAudioEffect)

AUTHOR_OWNED_METHOD(QObject::setObjectName)
AUTHOR_OWNED_METHOD(Package::insertRelatedSkills)
AUTHOR_OWNED_METHOD(Package::insertConvertPairs)
AUTHOR_OWNED_METHOD(Package::addSkills)
AUTHOR_OWNED_METHOD(General::addSkill)
AUTHOR_OWNED_METHOD(General::setHeadMaxHpAdjustedValue)
AUTHOR_OWNED_METHOD(General::setDeputyMaxHpAdjustedValue)
AUTHOR_OWNED_METHOD(General::setSubordinateKingdom)
AUTHOR_OWNED_METHOD(General::setStartHp)
AUTHOR_OWNED_METHOD(General::setStartHujia)
AUTHOR_OWNED_METHOD(General::setGender)
AUTHOR_OWNED_METHOD(General::addRelateSkill)
AUTHOR_OWNED_METHOD(General::setAudioType)
AUTHOR_OWNED_METHOD(General::setImage)
AUTHOR_OWNED_METHOD(General::addCompanion)
AUTHOR_OWNED_METHOD(Skill::setRelateToPlace)
AUTHOR_OWNED_METHOD(Skill::setTargetTipRules)
AUTHOR_OWNED_METHOD(Skill::addFamily)
AUTHOR_OWNED_METHOD(Skill::initMediaSource)
AUTHOR_OWNED_METHOD(Card::setId)
AUTHOR_OWNED_METHOD(Card::setNumber)
AUTHOR_OWNED_METHOD(Card::setSuit)
AUTHOR_OWNED_METHOD(Card::setSkillName)
AUTHOR_OWNED_METHOD(Card::setSkillInstanceId)
AUTHOR_OWNED_METHOD(Card::setSourceSkill)
AUTHOR_OWNED_METHOD(Card::setActivationSkill)
AUTHOR_OWNED_METHOD(Card::addCharTag)
AUTHOR_OWNED_METHOD(Card::setGift)
AUTHOR_OWNED_METHOD(Card::setDamageCard)
AUTHOR_OWNED_METHOD(Card::setSingleTargetCard)
AUTHOR_OWNED_METHOD(Card::setMute)
AUTHOR_OWNED_METHOD(Card::setCanRecast)
AUTHOR_OWNED_METHOD(Card::addSubcard)
AUTHOR_OWNED_METHOD(Card::addSubcards)
AUTHOR_OWNED_METHOD(Card::clearSubcards)
AUTHOR_OWNED_METHOD(WrappedCard::takeOver)
AUTHOR_OWNED_METHOD(WrappedCard::copyEverythingFrom)
AUTHOR_OWNED_METHOD(WrappedCard::setModified)

%exception QObject::setParent {
    if (AuthorLuaSandbox::isAuthorLuaCall(L)
        && (!AuthorLuaSandbox::ownsDefinition(L, arg1) || !AuthorLuaSandbox::ownsDefinition(L, arg2))) {
        lua_pushliteral(L, "Author Lua can only reparent objects it created");
        SWIG_fail;
    }
    $action
}

// ----------------------------------------

class QObject {
public:
	QString objectName() const;
	void setObjectName(const char*name);
	bool inherits(const char*class_name);
	bool setProperty(const char*name, const QVariant&value);
	QVariant property(const char*name) const;
	void setParent(QObject*parent);
	void deleteLater();
};

%feature("new", "0") General;
%feature("new", "0") Package;
%feature("new", "0") LuaScenario;
%feature("new", "0") LuaTriggerSkill;
%feature("new", "0") LuaTriggerSkillV2;
%feature("new", "0") LuaScenarioRule;
%feature("new", "0") LuaProhibitSkill;
%feature("new", "0") LuaProhibitSkillV2;
%feature("new", "0") LuaProhibitPindianSkill;
%feature("new", "0") LuaDistanceSkill;
%feature("new", "0") LuaDistanceSkillV2;
%feature("new", "0") LuaMaxCardsSkill;
%feature("new", "0") LuaMaxCardsSkillV2;
%feature("new", "0") LuaTargetModSkill;
%feature("new", "0") LuaTargetModSkillV2;
%feature("new", "0") LuaInvaliditySkill;
%feature("new", "0") LuaAttackRangeSkill;
%feature("new", "0") LuaAttackRangeSkillV2;
%feature("new", "0") LuaViewAsEquipSkill;
%feature("new", "0") LuaCardLimitSkill;
%feature("new", "0") LuaPreSelectionMetaSkill;
%feature("new", "0") LuaAnytimeSkill;
%feature("new", "0") LuaBattleArraySkill;
%feature("new", "0") LuaViewAsSkillV2;
%feature("new", "0") LuaViewAsSkill;
%feature("new", "0") LuaFilterSkill;
%feature("new", "0") LuaSkillCard;
%feature("new", "0") LuaBasicCard;
%feature("new", "0") LuaTrickCard;
%feature("new", "0") LuaWeapon;
%feature("new", "0") LuaArmor;
%feature("new", "0") LuaHorse;
%feature("new", "0") LuaOffensiveHorse;
%feature("new", "0") LuaDefensiveHorse;
%feature("new", "0") LuaTreasure;

AUTHOR_TRACK_CTOR(General)
AUTHOR_TRACK_CTOR(Package)
AUTHOR_TRACK_CTOR(LuaScenario)
AUTHOR_TRACK_CTOR(LuaTriggerSkill)
AUTHOR_TRACK_CTOR(LuaTriggerSkillV2)
AUTHOR_TRACK_CTOR(LuaScenarioRule)
AUTHOR_TRACK_CTOR(LuaProhibitSkill)
AUTHOR_TRACK_CTOR(LuaProhibitSkillV2)
AUTHOR_TRACK_CTOR(LuaProhibitPindianSkill)
AUTHOR_TRACK_CTOR(LuaDistanceSkill)
AUTHOR_TRACK_CTOR(LuaDistanceSkillV2)
AUTHOR_TRACK_CTOR(LuaMaxCardsSkill)
AUTHOR_TRACK_CTOR(LuaMaxCardsSkillV2)
AUTHOR_TRACK_CTOR(LuaTargetModSkill)
AUTHOR_TRACK_CTOR(LuaTargetModSkillV2)
AUTHOR_TRACK_CTOR(LuaInvaliditySkill)
AUTHOR_TRACK_CTOR(LuaAttackRangeSkill)
AUTHOR_TRACK_CTOR(LuaAttackRangeSkillV2)
AUTHOR_TRACK_CTOR(LuaViewAsEquipSkill)
AUTHOR_TRACK_CTOR(LuaCardLimitSkill)
AUTHOR_TRACK_CTOR(LuaPreSelectionMetaSkill)
AUTHOR_TRACK_CTOR(LuaAnytimeSkill)
AUTHOR_TRACK_CTOR(LuaBattleArraySkill)
AUTHOR_TRACK_CTOR(LuaViewAsSkillV2)
AUTHOR_TRACK_CTOR(LuaViewAsSkill)
AUTHOR_TRACK_CTOR(LuaFilterSkill)
AUTHOR_TRACK_CTOR(LuaSkillCard)
AUTHOR_TRACK_CTOR(LuaBasicCard)
AUTHOR_TRACK_CTOR(LuaTrickCard)
AUTHOR_TRACK_CTOR(LuaWeapon)
AUTHOR_TRACK_CTOR(LuaArmor)
AUTHOR_TRACK_CTOR(LuaHorse)
AUTHOR_TRACK_CTOR(LuaOffensiveHorse)
AUTHOR_TRACK_CTOR(LuaDefensiveHorse)
AUTHOR_TRACK_CTOR(LuaTreasure)

struct SkillDialogInfo {
    QString type;
    QString objectName;
    QVariantMap parameters;
    bool isValid() const;
};

class General: public QObject {
public:
	explicit General(Package*package, const char*name, const char*kingdom,
		int max_hp = 4, bool male = true, bool hidden = false, bool never_shown = false, int start_hp = pow(2, 31) - 1, int start_hujia = 0);

	// property getters/setters
	int getMaxHp() const;
    int getDoubleMaxHp() const;
    int getMaxHpHead() const;
    int getMaxHpDeputy() const;
    void setHeadMaxHpAdjustedValue(int adjusted_value = -1);
    void setDeputyMaxHpAdjustedValue(int adjusted_value = -1);
	QString getKingdom() const;
	QString getKingdoms() const;
    QString getSubordinateKingdom() const;
    void setSubordinateKingdom(const QString &kingdom);
    bool isDoubleKingdoms() const;
    QStringList compareKingdomsWith(const General *other) const;
	bool isMale() const;
	bool isFemale() const;
	bool isNeuter() const;
	bool isSexless() const;
	bool isLord() const;
	bool isHidden() const;
	bool isTotallyHidden() const;
	void setStartHp(int hp);
	int getStartHp() const;
	void setStartHujia(int hujia);
	int getStartHujia() const;

	enum Gender { Sexless, Male, Female, Neuter };
	Gender getGender() const;
	void setGender(Gender gender);

	void addSkill(Skill*skill);
	void addSkill(const char*skill_name);
	bool hasSkill(const char*skill_name, bool related = false) const;
	bool hasHideSkill() const;
	QList<const Skill*> getSkillList() const;
	QList<const Skill*> getVisibleSkillList() const;
	QSet<const Skill*> getVisibleSkills() const;
	QSet<const TriggerSkill*> getTriggerSkills() const;

	void addRelateSkill(const char*skill_name);
	QStringList getRelatedSkillNames() const;

	QString getPackage() const;
	QString getSkillDescription(bool include_name = false) const;
	QString getBriefName() const;

	void setAudioType(const char*filename, const char*types);
	void setImage(const char*general_name);
	QString getImage() const;

	void addCompanion(const char*name);
	bool isCompanionWith(const char*name) const;
	QString getCompanions() const;

	void lastWord() const;
};

%extend General {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}
};

namespace MaxCardsType {
    enum MaxCardsCount { Max = 1, Normal = 0, Min = -1 };
}

enum SkillStateVisibility {
    SkillStatePrivate,
    SkillStatePublic
};

%{
// Re-evaluate visibility per read. Never carry a viewer grant or a card
// across an AI callback. Most hidden hands have no card flags at all.
static QList<const Card *> qsgsKnownHandcards(const Player *player, const Player *viewer)
{
    QList<const Card *> known;
    if (!viewer) return known;
    const auto hand = player->getHandcards();
    if (hand.isEmpty() || viewer->canSeeHandcard(player)) return hand;
    QString flag;
    for (const Card *card : hand) {
        if (card->Card::getFlags().isEmpty()) continue;
        if (card->hasFlag(QStringLiteral("visible"))) {
            known.append(card);
            continue;
        }
        if (flag.isNull())
            flag = QStringLiteral("visible_") + viewer->objectName() + QLatin1Char('_') + player->objectName();
        if (card->hasFlag(flag)) known.append(card);
    }
    return known;
}
// The public list query always returns a fresh array. The estimate query can
// return two facts instead when the viewer has no cards to classify. Never
// fetch the final count early when a view-as callback could change the hand.
struct QsgsKnownCards {
    QList<const Card *> cards;
    QList<int> followingHiddenHands;
    int hiddenHandSize = -1;
    bool viewerDying = false;
};

static QsgsKnownCards qsgsKnownHandAndEquip(const Player *player, const Player *viewer,
                                           bool summarizeEmpty)
{
    QsgsKnownCards result;
    result.cards = qsgsKnownHandcards(player, viewer);
    if (viewer && player->hasEquip()) result.cards.append(player->getEquips());
    if (summarizeEmpty && viewer && result.cards.isEmpty()) {
        result.hiddenHandSize = player->getHandcardNum();
        result.viewerDying = viewer->hasFlag(QStringLiteral("Global_Dying"));
    }
    return result;
}

// Borrow this argument only while the wrapper is on the stack. Resolve each
// player through the usual SWIG lifetime checks, never a saved native pointer.
struct QsgsPlayerOrder {
    lua_State *state;
    int argument;
};
%}

struct QsgsPlayerOrder;
%typemap(in, checkfn = "lua_istable") QsgsPlayerOrder
%{
    $1 = {L, $input};
%}

struct QsgsKnownCards;
%typemap(out) QsgsKnownCards
%{
{
    if ($1.hiddenHandSize >= 0) {
        lua_pushinteger(L, $1.hiddenHandSize);
        lua_pushboolean(L, $1.viewerDying);
        SWIG_arg += 2;
        if (!$1.followingHiddenHands.isEmpty()) {
            lua_createtable(L, $1.followingHiddenHands.size(), 0);
            int index = 1;
            for (int size : $1.followingHiddenHands) {
                lua_pushinteger(L, size);
                lua_rawseti(L, -2, index++);
            }
            SWIG_arg++;
        }
    } else {
        // Same borrowed wrappers and nil filtering as CardList::at.
        const QList<const Card *> &cards = $1.cards;
        lua_createtable(L, cards.size(), 0);
        int next = 1;
        for (const Card *card : cards) {
            SWIG_NewPointerObj(L, card, SWIGTYPE_p_Card, 0);
            if (lua_isnil(L, -1)) lua_pop(L, 1);
            else lua_rawseti(L, -2, next++);
        }
        SWIG_arg++;
    }
}
%}

struct EffectiveEquip;
%typemap(out) QList<EffectiveEquip> Player::getEffectiveEquips
%{
{
    const QList<EffectiveEquip> &equips = $1;
    lua_createtable(L, equips.size(), 0);
    for (int i = 0; i < equips.size(); ++i) {
        const EffectiveEquip &equip = equips.at(i);
        const QByteArray owner = equip.areaOwner->objectName().toUtf8();
        const QByteArray beneficiary = equip.beneficiary->objectName().toUtf8();
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, equip.cardId);
        lua_setfield(L, -2, "card_id");
        lua_pushlstring(L, owner.constData(), owner.size());
        lua_setfield(L, -2, "area_owner");
        lua_pushlstring(L, beneficiary.constData(), beneficiary.size());
        lua_setfield(L, -2, "beneficiary");
        lua_rawseti(L, -2, i + 1);
    }
    SWIG_arg++;
}
%}

class Player: public QObject {
public:
	enum Phase { RoundStart, Start, Judge, Draw, Play, Discard, Finish, NotActive, PhaseNone };
	enum Place { PlaceHand, PlaceEquip, PlaceDelayedTrick, PlaceJudge, PlaceSpecial, DiscardPile, DrawPile, PlaceTable, PlaceUnknown, PlaceWuGu, DrawPileBottom };
	enum Role { UnknownRole = -1, Lord, Loyalist, Rebel, Renegade };

	explicit Player(QObject*parent);

	void setScreenName(const char*screen_name);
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

	int getMaxCards() const;
	int getMaxCards(MaxCardsType::MaxCardsCount type) const;

	QString getKingdom() const;
	void setKingdom(const char*kingdom);
    // Public faction only; hidden pairing authority stays outside the Lua binding.
    QString getSeemingKingdom() const;

	void setRole(const char*role);
	QString getRole() const;
	Role getRoleEnum() const;

	void setGeneral(const General*general);
	void setGeneralName(const char*general_name);
	QString getGeneralName() const;

	void setGeneral2Name(const char*general_name);
	QString getGeneral2Name() const;
	const General*getGeneral2() const;
    const General *getActualGeneral1() const;
    const General *getActualGeneral2() const;
    QString getActualGeneral1Name() const;
    QString getActualGeneral2Name() const;

	void setState(const char*state);
	QString getState() const;

	int getSeat() const;
	void setSeat(int seat);
	int getPlayerSeat() const;
	void setPlayerSeat(int player_seat);
	bool isAdjacentTo(const Player*another) const;
	QString getPhaseString() const;
	void setPhaseString(const char*phase_str);
	Phase getPhase() const;
	void setPhase(Phase phase);

	int getAttackRange(bool include_weapon = true) const;
	bool inMyAttackRange(const Player*other, int distance_fix = 0, bool chengwu = true) const;
	bool inMyAttackRange(const Player*other, QList<int> card_ids, bool chengwu = true) const;

	bool isAlive() const;
	bool isDead() const;
	bool isRest() const;
	void setAlive(bool alive);


	QString getFlags() const;
	QStringList getFlagList() const;
	void setFlags(const char*flag);
	bool hasFlag(const char*flag) const;
	void clearFlags();

	bool faceUp() const;
	void setFaceUp(bool face_up);

	virtual int aliveCount() const = 0;
	int distanceTo(const Player*other, int distance_fix = 0) const;
	void setFixedDistance(const Player*player, int distance);
	void removeFixedDistance(const Player*player, int distance);
	void insertAttackRangePair(const Player*player);
	void removeAttackRangePair(const Player*player);
	const General*getAvatarGeneral() const;
	const General*getGeneral() const;

	bool isLord() const;
    const Player *getLord(bool include_death = false) const;
    bool ownSkill(const QString &skill_name) const;
    bool ownSkill(const Skill *skill) const;
	int acquireSkill(const char*skill_name, bool head = true, int instanceId = -1);
	void detachSkill(const char*skill_name);
	void detachAllSkills();
	virtual void addSkill(const char*skill_name);
	virtual void loseSkill(const char*skill_name);
	bool hasSkill(const char*skill_name, bool include_lose = false) const;
	bool hasSkill(const Skill*skill, bool include_lose = false) const;
	bool hasSkills(const char*skill_name, bool include_lose = false) const;
	bool hasSkillFamily(const char*family, bool include_lose = false) const;
	bool hasSkillInstance(const char*skill_name, int instanceID) const;
	bool hasLordSkill(const char*skill_name, bool include_lose = false) const;
	bool hasLordSkill(const Skill*skill, bool include_lose = false) const;
	bool hasInnateSkill(const char*skill_name) const;
	bool hasInnateSkill(const Skill*skill) const;
	virtual QString getGameMode() const = 0;

	void setEquip(Card*equip);
	void removeEquip(Card*equip);
	bool hasEquip(const Card*card) const;
	bool hasEquip() const;

	QList<const Card*> getJudgingArea() const;
	QList<int> getJudgingAreaID() const;
	void addDelayedTrick(const Card*trick);
	void removeDelayedTrick(const Card*trick);

	virtual int getHandcardNum() const;
	virtual void removeCard(int id, Place place);
	virtual void addCard(int id, Place place);
	virtual QList<const Card*> getHandcards() const;
	QList<int> handCards() const;

	WrappedCard*getWeapon() const;
	WrappedCard*getArmor() const;
	WrappedCard*getDefensiveHorse() const;
	WrappedCard*getOffensiveHorse() const;
	WrappedCard*getTreasure() const;
	QList<const Card*> getEquips(int index = -1) const;
	QList<int> getEquipsId() const;
	QList<EffectiveEquip> getEffectiveEquips() const;
	const EquipCard*getEquip(int index) const;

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

	bool viewAsEquip(const char*equip_name) const;
	bool hasWeapon(const char*weapon_name, const Player*sourcePlayer = nullptr, bool need_area = true) const;
	bool hasArmorEffect(const char*armor_name, const Player*sourcePlayer = nullptr, bool need_area = true) const;
	bool hasDefensiveHorse(const char*horse_name, bool need_area = true) const;
	bool hasOffensiveHorse(const char*horse_name, bool need_area = true) const;
	bool hasTreasure(const char*treasure_name, bool need_area = true) const;

	bool isKongcheng() const;
	bool isNude() const;
	bool isAllNude() const;

	bool canDiscard(const Player*to, const char*flags) const;
	bool canDiscard(const Player*to, int card_id) const;
    bool canDiscard(const char*flags, const Player*to = nullptr) const;
    bool canDiscard(int card_id, const Player*to = nullptr) const;

	void addMark(const char*mark, int add_num = 1);
	void removeMark(const char*mark, int remove_num = 1);
	virtual void setMark(const char*mark, int value);
	int getMark(const char*mark) const;
	int getHujia() const;
	QStringList getMarkNames() const;
	QStringList getMarkNamesContaining(const char *part) const;
	bool hasMarkWithPrefix(const char *prefix) const;

	bool hasClub(const char *club_name) const;
	bool hasClub() const;
	QString getClubName() const;

	void setChained(bool chained);
	bool isChained() const;
    bool canBeChainedBy(const Player *source = nullptr) const;

	bool canSlash(const Player*other, const Card*slash, bool distance_limit = true,
				int rangefix = 0, const QList<const Player*>&others = QList<const Player*>()) const;
	bool canSlash(const Player*other, bool distance_limit = true,
				int rangefix = 0, const QList<const Player*>&others = QList<const Player*>()) const;
	int getCardCount(bool include_equip = true, bool include_judging = false) const;

	QList<int> getPile(const char*pile_name);
	QStringList getPileNames() const;
	QString getPileName(int card_id) const;
	bool pileOpen(const char*pile_name, const char*player) const;
	void setPileOpen(const char*pile_name, const char*player);
	// Read-only general-pile queries used by the HEG viewer-scoped AI facade.
	QStringList getGeneralPile(const QString &pile_name) const;
	QStringList getGeneralPileNames() const;
	QString getGeneralPileName(const QString &general_name) const;
	bool generalPileOpen(const QString &pile_name, const QString &player) const;

	QList<int> getHandPile() const;

	void addHistory(const char*name, int times = 1);
	void clearHistory(const char*name = "");
	bool hasUsed(const char*card_class, bool actual = false) const;
	int usedTimes(const char*card_class, bool actual = false) const;
	int getSlashCount() const;

	bool hasEquipSkill(const char*skill_name) const;
	QSet<const TriggerSkill*> getTriggerSkills() const;
	QSet<const Skill*> getSkills(bool include_equip = false, bool visible_only = true) const;
	QList<const Skill*> getSkillList(bool include_equip = false, bool visible_only = true) const;
	QSet<const Skill*> getVisibleSkills(bool include_equip = false) const;
	QList<const Skill*> getVisibleSkillList(bool include_equip = false) const;
	QStringList getAcquiredSkills() const;
	QStringList getSkillNames() const;
	bool hasAcquiredSkill(const char*skill_name) const;
	bool isSkillInvalid(const Skill *skill, int instanceId = 0) const;
	bool isSkillInvalid(const char *skill_name, int instanceId = 0) const;
	int getSkillInstanceId(const char*skill_name) const;
	QList<int> getSkillInstanceIds(const char*skill_name) const;
	QList<int> getValidSkillInstanceIds(const char*skill_name) const;
    bool isSkillInstanceEffectAvailable(const char *skillName, int instanceID,
                                       const Player *targetModPreviewOwner = nullptr) const;
	QVariant getSkillInstanceCorrectStateValue(const char *skillName, int instanceID, const char *key, const QVariant &defaultValue = QVariant()) const;
	QList<SkillInstanceKey> getChildSkillInstanceKeys(const SkillInstanceKey &parent) const;
	QString getSkillDescription() const;

	virtual bool isProhibited(const Player*to, const Card*card, const QList<const Player*>&others = QList<const Player*>()) const;
	virtual bool isPindianProhibited(const Player*to) const;
	bool canSlashWithoutCrossbow(const Card*slash = nullptr) const;
	virtual bool isLastHandCard(const Card*card, bool contain = false) const;

	bool hasEquipArea(int i) const;
	bool hasEquipArea() const;
	QList<int> getEquipRealSlots(int card_id) const;
	void setEquipArea(int i, bool flag);
	void addEquipArea(int i);
	int getEquipArea(int i = -1);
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
	bool canPindian(const Player*target = nullptr, bool except_self = true) const;
	/*bool canPindian(bool except_self = true) const;*/
	bool canBePindianed(bool except_self = true) const;
	bool isYourFriend(const Player*fri) const;
	bool isWeidi() const;
	int getChangeSkillState(const char*skill_name) const;
	bool hasCard(const Card*card) const;
	bool hasCard(int id) const;
	QList<int> getdrawPile() const;
	QList<int> getdiscardPile() const;
	QString getDeathReason() const;
	bool isJieGeneral() const;
	bool isJieGeneral(const char*name, const char*except_name = nullptr) const;
	bool hasHideSkill(int general = 1) const;
	bool inYinniState() const;
	bool canSeeHandcard(const Player*player) const;
	void addEquipsNullified(char* pattern, const char* reason = "", bool single_turn = true);
	void removeEquipsNullified(char* pattern, const char* reason = "", bool single_turn = true);
	bool isEquipsNullified(const Card*card, const Player*sourcePlayer = nullptr) const;
    bool hasTurn() const;

	QList<int> getShownHandcards() const;
	bool isShownHandcard(int id) const;
	QList<int> getBrokenEquips() const;
	bool isBrokenEquip(int id) const;
	bool isAbnormal() const;

	bool isJilei(const Card*card, bool isHandcard = false) const;
	bool isLocked(const Card*card, bool isHandcard = false) const;

	bool canMove(const Player*to, const char*flags) const;
	bool canMove(const Player*to, int card_id) const;

	bool canGet(const Player*to, const char*flags) const;
	bool canGet(const Player*to, int card_id) const;

	void setCardLimitation(const char*limit_list, const char*pattern, const char*reason = "", bool single_turn = false);
	void removeCardLimitation(const char*limit_list, const char*pattern, const char*reason = "");
	void removeCardLimitationByReason(const char*reason);
	void clearCardLimitation(bool single_turn = false);
	bool isCardLimited(const Card*card, Card::HandlingMethod method, bool isHandcard = false) const;
	QStringList getCardLimitationReasons(Card::HandlingMethod method) const;
	QString getLogName() const;
	void sortHandCards(const char*hands);
	void sortHandCards(QList<int>hands);

	// just for convenience
	void addQinggangTag(const Card*card);
	void removeQinggangTag(const Card*card);

	void copyFrom(Player*p);

	QList<const Player*> getSiblings(bool include_self = false) const;
	QList<const Player*> getAliveSiblings(bool include_self = false) const;
	void setSkillDescriptionSwap(const char*skill_name, const char*key, const char*value, int instanceId = 0);
	QHash<QString, QString> getSkillDescriptionSwap(const char*skill_name, int instanceId = 0) const;

	void setSkillInstanceStateValue(const char*skill_name, int instanceID, const char*key, const QVariant &value,
	                                SkillStateVisibility visibility = SkillStatePrivate);
	SkillStateVisibility getSkillInstanceStateVisibility(const char*skill_name, int instanceID, const char*key) const;
	QVariant getSkillInstanceStateValue(const char*skill_name, int instanceID, const char*key, const QVariant &defaultValue = QVariant()) const;
	void removeSkillInstanceStateValue(const char*skill_name, int instanceID, const char*key);
	QStringList getSkillInstanceStateStringList(const char *skillName, int instanceID, const char *key) const;
	bool setSkillInstanceStateStringList(const char *skillName, int instanceID, const char *key, QStringList stateStrings,
	                                     SkillStateVisibility visibility = SkillStatePrivate);
	int removeSkillInstanceStateKeys(const char *skillName, int instanceID, QStringList stateStrings);

static bool isNostalGeneral(const Player*p, const char*general_name);
    bool hasLordSkillKingdom(const char*kingdom, const Player*player = nullptr) const;

    bool isFriendWith(const Player *player, bool considerAnjiang = false) const;
    bool willBeFriendWith(const Player *player) const;
    QList<const Player *> getFormation() const;
    bool hasShownOneGeneral() const;
    bool hasShownGeneral() const;
    bool hasShownGeneral1() const;
    bool hasShownAllGenerals() const;
    bool isHegemonyLord() const;
    virtual int getPlayerNumWithSameKingdom(const QString &reason,
        const QString &kingdom = QString(), MaxCardsType::MaxCardsCount type = MaxCardsType::Max) const;
    virtual QStringList getBigKingdoms(const QString &reason,
        MaxCardsType::MaxCardsCount type = MaxCardsType::Min) const;
    bool hasShownGeneral2() const;
    void setGeneralShowed(bool showed);
    void setGeneral2Showed(bool showed);
    bool canShowGeneral(const QString &position) const;
    QStringList disableShow(bool head = true) const;
    QStringList getDisableShow() const;
    bool cheakSkillLocation(const QString &skill_name, bool head) const;
    bool cheakSkillLocation(const QString &skill_name, const QVariant &shown) const;
    bool inHeadSkills(const QString &skill_name) const;
    bool inDeputySkills(const QString &skill_name) const;
    void setSkillPreshowed(const QString &skill, bool preshowed = true);
    void setSkillsPreshowed(const QString &flag = "hd", bool preshowed = true);
    bool hasPreshowedSkill(const QString &name) const;
    bool hasPreshowedSkill(const Skill *skill) const;
    bool hasShownSkill(const QString &skill_name) const;
    bool hasShownSkill(const Skill *skill) const;
    bool isHidden(bool head_general) const;

    bool isRemoved() const;
    void setRemoved(bool removed);

    void drawCard(const Card*card);
	int getRandomHandCardId() const;
	const Card*getRandomHandCard() const;
};

%extend Player {
    bool containsTrick(const char *trick_name) const {
        // Opening rosters are mostly empty. Delay the UTF-8 conversion until
        // there is a name to compare. Preserve the engine's exact spelling.
        return !$self->getJudgingArea().isEmpty() && $self->containsTrick(trick_name);
    }
    QList<const Card *> knownHandcardsFor(const Player *viewer) const {
        return qsgsKnownHandcards($self, viewer);
    }
    QsgsKnownCards knownHandAndEquipCardsFor(const Player *viewer) const {
        return qsgsKnownHandAndEquip($self, viewer, false);
    }
    QsgsKnownCards knownHandAndEquipForEstimate(const Player *viewer) const {
        return qsgsKnownHandAndEquip($self, viewer, true);
    }
    QsgsKnownCards knownHandAndEquipRun(const Player *viewer, QsgsPlayerOrder order, int index) const {
        auto result = qsgsKnownHandAndEquip($self, viewer, true);
        if (result.hiddenHandSize < 0 || index < 1) return result;
        // Stop before the first possible view-as callback. Its effects must be
        // observed before projecting ANY of the remaining players.
        lua_State *state = order.state;
        const size_t count = lua_rawlen(state, order.argument);
        for (size_t i = static_cast<size_t>(index); i < count; ++i) {
            lua_rawgeti(state, order.argument, i + 1);
            void *ptr = nullptr;
            const bool ok = lua_type(state, -1) == LUA_TUSERDATA
                && SWIG_IsOK(SWIG_ConvertPtr(state, -1, &ptr, SWIGTYPE_p_Player, 0));
            lua_pop(state, 1);
            if (!ok || !ptr) break;
            const auto *seat = static_cast<const Player *>(ptr);
            if (seat->hasEquip() || !qsgsKnownHandcards(seat, viewer).isEmpty()) break;
            result.followingHiddenHands.append(seat->getHandcardNum());
        }
        return result;
    }
    bool hasTagWithPrefix(const char *name) const {
        const QString prefix = QString::fromUtf8(name);
        const auto tags = $self->getAllTags();
        const auto it = tags.lowerBound(prefix);
        return it != tags.cend() && it.key().startsWith(prefix);
    }
    // A negative raw lookup excludes all living siblings, irrespective of
    // whether the source itself is dead. Lua still checks status and validity.
    bool anyLivingSiblingOwns(const char *baseName) const {
        const auto living = $self->getAliveSiblings(true);
        const auto owners = SkillOwnerIndex::forPlayers<SkillOwnerIndex::Roster::Living>($self->parent(), living);
        return owners.byName.contains(QString::fromUtf8(baseName));
    }
    SkillInstanceRef getSkillInstanceParentRef(const char *skillName, int instanceID) const {
        // Return a value snapshot, never a mutable pointer into the instance registry.
        const SkillInstance *instance = $self->findSkillInstance(skillName, instanceID);
        return instance ? instance->parentRef : SkillInstanceRef();
    }
	void setTag(const char*key, QVariant&value) {
		$self->setTag(key, value);
	}

	QVariant getTag(const char*key) {
		return $self->getTag(key);
	}

	void removeTag(const char*tag_name) {
		$self->removeTag(tag_name);
    }

	// Bind Lua directly to Player* to avoid SWIG casts through QObject properties.
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool setProperty(const char*name, const QVariant&value) {
		return $self->setProperty(name, value);
	}
};

class ServerPlayer: public Player {
public:
    ServerPlayer(Room*room);

	void setSocket(ClientSocket*socket);
	void kick();
	QString reportHeader() const;
	Room*getRoom() const;
	void setOnsoleOwner(ServerPlayer*onsole_owner);
	ServerPlayer*getOnsoleOwner() const;
	void broadcastSkillInvoke(const Card*card) const;
	void broadcastSkillInvoke(const char*card_name) const;
	void peiyin(const Skill*skill, int type = -1);
	void peiyin(const char*skillName, int type = -1);
	void obtainCard(const Card*card, bool visible = true);
	void throwAllEquips(const char*reason = "");
	void throwAllHandCards(const char*reason = "");
	void throwAllHandCardsAndEquips(const char*reason = "");
	void throwAllCards(const char*reason = "");
	void bury();
	void throwAllMarks(bool visible_only = true);
	void clearOnePrivatePile(const char*pile_name);
	void clearPrivatePiles();
	QList<int> drawCardsList(int n, const char*reason = nullptr, bool isTop = true, bool visible = false);
	void drawCards(int n, const char*reason = nullptr, bool isTop = true, bool visible = false);
	bool askForSkillInvoke(const char*skill_name, const QVariant&data = QVariant(), bool notify = true);
	bool askForSkillInvoke(const Skill*skill, const QVariant&data = QVariant(), bool notify = true);
	bool askForSkillInvoke(const char*skill_name, ServerPlayer*player, bool notify = true);
	bool askForSkillInvoke(const Skill*skill, ServerPlayer*player, bool notify = true);
	
	QList<int> forceToDiscard(int discard_num, bool include_equip, bool is_discard = true, const char*pattern = ".");
	QList<const Card*> getCards(const char*flags) const;
	DummyCard*wholeHandCards() const;
	bool hasNullification() const;
	bool pindian(ServerPlayer*target, const char*reason, const Card*card1 = nullptr);
    PindianStruct *pindianSelect(ServerPlayer *target, const QString &reason, const Card *card = nullptr);
    bool pindian(PindianStruct *selection);
	int pindianInt(ServerPlayer*target, const char*reason, const Card*card1 = nullptr);
	PindianStruct*PinDian(ServerPlayer*target, const char*reason, const Card*card1 = nullptr);
	void turnOver();
	void play(QList<Player::Phase> set_phases = QList<Player::Phase>());
	bool changePhase(Player::Phase from, Player::Phase to);

	QList<Player::Phase>&getPhases();
	void skip(Player::Phase phase, bool isCost = false);
	void insertPhase(Player::Phase phase);
	bool isSkipped(Player::Phase phase);

	void gainMark(const char*mark, int n = 1);
	void loseMark(const char*mark, int n = 1);
	void loseAllMarks(const char*mark_name);
	
	void gainHujia(int n = 1, int max_num = 5);
	void loseHujia(int n = 1);
	void loseAllHujias();

	void setAI(AI*ai);
	AI*getAI() const;
	AI*getSmartAI() const;
	bool isOnline() const;

	virtual int aliveCount() const;
	virtual void removeCard(int id, Place place);
	virtual void addCard(int id, Place place);

	void addVictim(ServerPlayer*victim);
	QList<ServerPlayer*> getVictims() const;

	void startRecord();
	void saveRecord(const char*filename);

	void setNext(ServerPlayer*next);
	ServerPlayer*getNext() const;
	ServerPlayer*getNextAlive(int n = 1) const;
	ServerPlayer*getNextGamePlayer(int n = 1) const;
	ServerPlayer*getPreviousAlive(int n = 1) const;

	// 3v3 methods
	void addToSelected(const char*general);
	QStringList getSelected() const;
	QString findReasonable(QStringList generals, bool no_unreasonable = false);
	void clearSelected();

	int getGeneralMaxHp() const;
	int getGeneralStartHp() const;
	int getGeneralStartHujia() const;
	virtual QString getGameMode() const;

	QString getIp() const;
	void introduceTo(ServerPlayer*player);
	void marshal(ServerPlayer*player) const;

	void addToPile(const char*pile_name, const Card*card, bool open = true, QList<ServerPlayer*> open_players = QList<ServerPlayer*>());
	void addToPile(const char*pile_name, int card_id, bool open = true, QList<ServerPlayer*> open_players = QList<ServerPlayer*>());
	void addToPile(const char*pile_name, QList<int> card_ids, bool open = true, QList<ServerPlayer*> open_players = QList<ServerPlayer*>());
	void addToPile(const char*pile_name, QList<int> card_ids, bool open, QList<ServerPlayer*> open_players, CardMoveReason reason);
	void addToRenPile(const Card*card, const char*skill_name = "");
	void addToRenPile(int card_id, const char*skill_name = "");
	void addToRenPile(QList<int> card_ids, const char*skill_name = "");
	void exchangeFreelyFromPrivatePile(const char*skill_name, const char*pile_name, int upperlimit = 1000, bool include_equip = false);
	void addGeneralToPile(const char*pile_name, const char*general_name, bool open = true, QList<ServerPlayer*> open_players = QList<ServerPlayer*>());
	void addGeneralToPile(const char*pile_name, QStringList &general_names, bool open = true, QList<ServerPlayer*> open_players = QList<ServerPlayer*>());
	void removeGeneralFromPile(const char*pile_name, const char*general_name);
	void clearOneGeneralPile(const char*pile_name);
	void clearGeneralPiles();
	void gainAnExtraTurn(QList<Player::Phase> phases = QList<Player::Phase>());

	void throwEquipArea(int i);
	void throwEquipArea(QList<int> list);
	void throwEquipArea();
	void addEquipArea(int i);
	void obtainEquipArea(QList<int> list);
	void obtainEquipArea(int i);
	void obtainEquipArea();
	void throwJudgeArea();
	void obtainJudgeArea();
	ServerPlayer*getSaver() const;
	bool isLowestHpPlayer(bool only = false);
	void ViewAsEquip(const char*equip_name, bool can_duplication = false);
	void removeViewAsEquip(const char*equip_name, bool all_duplication = true);
	bool canUse(const Card*card, QList<ServerPlayer*> players = QList<ServerPlayer*>(), bool player_must_be_target = false);
	bool canUse(const Card*card, ServerPlayer*player, bool player_must_be_target = false);
	void endPlayPhase(bool sendLog = true);
	void breakYinniState();
	void enterYinniState(int type = 0);
	int getDerivativeCard(const char*card_name, Player::Place place = Player::PlaceEquip, bool visible = true) const;
	void setCanWake(const char*skill_name, const char*waked_skill_name);
	bool canWake(const char*waked_skill_name);
	QList<int> getHandPile() const;
	void copyFrom(ServerPlayer*sp);
	void startNetworkDelayTest();
	qint64 endNetworkDelayTest();
	QList<ServerPlayer*> assignmentCards(QList<int>&cards, const char*prompt = "", QList<ServerPlayer*> players = QList<ServerPlayer*>(), int max_num = -1, int min_num = 0, bool visible = false);
	void skillInvoked(const char*skill_name, int type = -1, ServerPlayer*owner = nullptr);
	void skillInvoked(const Skill*skill, int type = -1, ServerPlayer*owner = nullptr);
	QList<ServerPlayer*> getRandomTargets(const Card*card, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	void setSkillDescriptionSwap(const char*skill_name, const char*key, const char*value, int instanceId = 0);
	void setCardDescriptionSwap(const char*card_name, const char*key, const char*value);
	void setAvatarIcon(const char*avatar_name, bool small = false);
bool damageRevises(QVariant&data, int n);

    void summonFriends(const QString &type);
    bool inSiegeRelation(const ServerPlayer *skill_owner, const ServerPlayer *victim) const;
    bool inFormationRalation(ServerPlayer *teammate) const;
    int startCommand(const QString &reason, ServerPlayer *target = nullptr);
    bool askCommandto(const QString &reason, ServerPlayer *target);
    void fillHandCards(int n, const QString &reason = QString());
    bool doCommand(const QString &reason, int index, ServerPlayer *source);
    void changeToLord();
    void askForGeneralShow();
    void showHiddenSkill(const QString &skill_name);
    void showGeneral(bool head_general = true, bool trigger_event = true, bool sendLog = true);
    void hideGeneral(bool head_general);
    void removeGeneral(bool head_general);

    ServerPlayer *getLastAlive(int n = 1) const;

    QString getClientReplyString();
	const QVariant&getClientReply() const;
};

%extend ServerPlayer {
	void speak(const char*msg) {
		QString str = QByteArray(msg).toBase64();
		$self->getRoom()->speakCommand($self, str);
	}

	void removePileByName(const char*pile_name) {
		$self->clearOnePrivatePile(pile_name);
	}

	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool setProperty(const char*name, const QVariant&value) {
		return $self->setProperty(name, value);
	}
};

class CardMoveReason {
public:
	int m_reason;
	QString m_playerId; // the cause (not the source) of the movement, such as "lusu" when "dimeng", or "zhanghe" when "qiaobian"
	QString m_targetId; // To keep this structure lightweight, currently this is only used for UI purpose.
						// It will be set to empty if multiple targets are involved. NEVER use it for trigger condition
						// judgement!!! It will not accurately reflect the real reason.
	QString m_skillName; // skill that triggers movement of the cards, such as "longdang", "dimeng"
	QString m_eventName; // additional arg such as "lebusishu" on top of "S_REASON_JUDGE"
	QVariant m_extraData; // additional data and will not be parsed to clients
	CardUseStruct m_useStruct;

	CardMoveReason();
	CardMoveReason(int moveReason, char*playerId);
	CardMoveReason(int moveReason, char*playerId, char*skillName, char*eventName);
	CardMoveReason(int moveReason, char*playerId, char*targetId, char*skillName, char*eventName);

	static const int S_REASON_UNKNOWN = 0x00;
	static const int S_REASON_USE = 0x01;
	static const int S_REASON_RESPONSE = 0x02;
	static const int S_REASON_DISCARD = 0x03;
	static const int S_REASON_RECAST = 0x04;          // ironchain etc.
	static const int S_REASON_PINDIAN = 0x05;
	static const int S_REASON_DRAW = 0x06;
	static const int S_REASON_GOTCARD = 0x07;
	static const int S_REASON_SHOW = 0x08;
	static const int S_REASON_TRANSFER = 0x09;
	static const int S_REASON_PUT = 0x0A;

	//subcategory of use
	static const int S_REASON_LETUSE = 0x11;           // use a card when self is not current

	//subcategory of response
	static const int S_REASON_RETRIAL = 0x12;

	//subcategory of discard
	static const int S_REASON_RULEDISCARD = 0x13;       //  discard at one's Player::Discard for gamerule
	static const int S_REASON_THROW = 0x23;             /*  gamerule(dying or punish)
															as the cost of some skills  */
	static const int S_REASON_DISMANTLE = 0x33;         //  one throw card of another

	//subcategory of gotcard
	static const int S_REASON_GIVE = 0x17;              // from one hand to another hand
	static const int S_REASON_EXTRACTION = 0x27;        // from another's place to one's hand
	static const int S_REASON_GOTBACK = 0x37;           // from placetable to hand
	static const int S_REASON_RECYCLE = 0x47;           // from discardpile to hand
	static const int S_REASON_ROB = 0x57;               // got a definite card from other's hand
	static const int S_REASON_PREVIEWGIVE = 0x67;       // give cards after previewing, i.e. Yiji& Miji
	static const int S_REASON_EXCLUSIVE = 0x68;         // get exclusive cards

	//subcategory of show
	static const int S_REASON_TURNOVER = 0x18;          // show n cards  from drawpile
	static const int S_REASON_JUDGE = 0x28;             // show a card  from drawpile for judge
	static const int S_REASON_PREVIEW = 0x38;           // Not done yet, plan for view some cards for self only(guanxing yiji miji)
	static const int S_REASON_DEMONSTRATE = 0x48;       // show a card which copy one to move to table

	//subcategory of transfer
	static const int S_REASON_SWAP = 0x19;              // exchange card for two players
	static const int S_REASON_OVERRIDE = 0x29;          // exchange cards from cards in game
	static const int S_REASON_EXCHANGE_FROM_PILE = 0x39;// exchange cards from cards moved out of game (for qixing only)

	//subcategory of put
	static const int S_REASON_NATURAL_ENTER = 0x1A;     //  a card with no-owner move into discardpile
	static const int S_REASON_REMOVE_FROM_PILE = 0x2A;  //  cards moved out of game go back into discardpile
	static const int S_REASON_JUDGEDONE = 0x3A;         //  judge card move into discardpile
	static const int S_REASON_CHANGE_EQUIP = 0x4A;      //  replace existed equip
	static const int S_REASON_SHUFFLE = 0x5A;           //  shuffle cards into drawpile
	static const int S_REASON_PUT_END = 0x6A;           //  move cards to end of drawpile

	static const int S_MASK_BASIC_REASON = 0x0F;
};

struct DamageStruct {
	DamageStruct();
	DamageStruct(const Card*card, ServerPlayer*from, ServerPlayer*to, int damage = 1, DamageStruct::Nature nature = Normal);
	DamageStruct(const char*reason, ServerPlayer*from, ServerPlayer*to, int damage = 1, DamageStruct::Nature nature = Normal);

	enum Nature {
		Normal, // normal slash, duel and most damage caused by skill
		Fire,  // fire slash, fire attack and few damage skill (Yeyan, etc)
		Thunder, // lightning, thunder slash, and few damage skill (Leiji, etc)
		Ice, //ice slash
		God, //for godlailailai
		Poison //for diy
	};

	ServerPlayer*from;
	ServerPlayer*to;
	const Card*card;
	int damage;
	Nature nature;
	bool chain;
	bool transfer;
	bool by_user;
	QString reason;
	QString transfer_reason;
	QStringList tips;
	bool prevented;
	bool ignore_hujia;

	QString getReason() const;
};

struct HpLostStruct {
	HpLostStruct();
	HpLostStruct(ServerPlayer*to, int lose = 1, const char*reason = nullptr, ServerPlayer*from = nullptr, bool ignore_hujia = true);
	ServerPlayer*from;
	ServerPlayer*to;
	QString reason;
	int lose;
	bool ignore_hujia;
};

struct CardEffectStruct {
	CardEffectStruct();

	const Card*card;
	
	const Card*offset_card;// Card that cancels the pending card.
	int offset_num;// Number of cards required to cancel it.

	ServerPlayer*from;
	ServerPlayer*to;

	bool multiple;
	bool nullified;
	bool no_respond;
	bool no_offset;
    int extra_effect;
};

struct SlashEffectStruct {
	SlashEffectStruct();

	int jink_num;

	const Card*slash;
	const Card*jink;

	ServerPlayer*from;
	ServerPlayer*to;

	int drank;

	DamageStruct::Nature nature;
	
	bool multiple;
	bool nullified;
	bool no_respond;
	bool no_offset;
};

struct CardUseStruct {
	enum CardUseReason {
		CARD_USE_REASON_UNKNOWN = 0x00,
		CARD_USE_REASON_PLAY = 0x01,
		CARD_USE_REASON_RESPONSE = 0x02,
		CARD_USE_REASON_RESPONSE_USE = 0x12
	};

	CardUseStruct();
	CardUseStruct(const Card*card, ServerPlayer*from, QList<ServerPlayer*> to, bool isOwnerUse = true,
				const Card*whocard = nullptr, ServerPlayer*who = nullptr);
	CardUseStruct(const Card*card, ServerPlayer*from, ServerPlayer*target = nullptr, bool isOwnerUse = true,
				const Card*whocard = nullptr, ServerPlayer*who = nullptr);
	bool isValid(const char*pattern) const;
	void parse(const char*str, Room*room);
	void clientReply();
	void changeCard(Card*newcard);

	const Card*card;
	ServerPlayer*from;
	QList<ServerPlayer*> to;
	bool m_isOwnerUse;
	bool m_addHistory;
	bool m_isHandcard;
	QStringList nullified_list;
	const Card*whocard;  // Card that causes the current card use, such as Collateral.
	ServerPlayer*who;  // Player who caused the current card use.
	QStringList no_respond_list; // Cannot be responded to.
	QStringList no_offset_list; // Cannot be nullified.
    int extra_use;
    bool bypass_cost;
};

struct CardsMoveStruct {
	CardsMoveStruct();
	CardsMoveStruct(const QList<int>&ids, Player*from, Player*to, Player::Place from_place, Player::Place to_place, CardMoveReason reason);
	CardsMoveStruct(const QList<int>&ids, Player*to, Player::Place to_place, CardMoveReason reason);
	CardsMoveStruct(int id, Player*from, Player*to, Player::Place from_place, Player::Place to_place, CardMoveReason reason);
	CardsMoveStruct(int id, Player*to, Player::Place to_place, CardMoveReason reason);

	QList<int> card_ids;
	Player::Place from_place, to_place;
	QString from_player_name, to_player_name;
	QString from_pile_name, to_pile_name;
	Player*from,*to;
	CardMoveReason reason;
	bool open;
	bool is_last_handcard;
	QStringList last_hand_suits;
};

struct CardsMoveOneTimeStruct {
	QList<int> card_ids;
	QList<Player::Place> from_places;
	Player::Place to_place;
	CardMoveReason reason;
	Player*from,*to;
	QStringList from_pile_names;
	QString to_pile_name;

	QList<bool> open; // helper to prevent sending card_id to unrelevant clients
	bool is_last_handcard;
	QStringList last_hand_suits;

	void removeCardIds(const QList<int>&to_remove);
};

struct DyingStruct {
	DyingStruct();

	ServerPlayer*who; // who is ask for help
	DamageStruct*damage; // if it is nullptr that means the dying is caused by losing hp
	HpLostStruct*hplost;
};

struct DeathStruct {
	DeathStruct();

	ServerPlayer*who; // who is ask for help
	DamageStruct*damage; // if it is nullptr that means the dying is caused by losing hp
	HpLostStruct*hplost;
};

struct RecoverStruct {
	RecoverStruct(ServerPlayer*who = nullptr, const Card*card = nullptr, int recover = 1, const char*reason = nullptr);
	RecoverStruct(const char*reason, ServerPlayer*who = nullptr, int recover = 1);
	
	int recover;
	ServerPlayer*who;
	const Card*card;
	QString reason;
};

struct MaxHpStruct {
	MaxHpStruct();
	MaxHpStruct(ServerPlayer*who, int change, const char*reason = nullptr);

	ServerPlayer*who;
	int change;
	QString reason;
};

struct JudgeStruct {
	JudgeStruct();
	bool isGood() const;
	bool isBad() const;
	bool isEffected() const;
	void updateResult();

	bool isGood(const Card*card) const; // For AI

	bool negative;
	bool play_animation;
	ServerPlayer*who;
	const Card*card;
	QString pattern;
	bool good;
	QString reason;
	bool time_consuming;
	bool throw_card;// Whether to place the judgment card in the discard pile.
	ServerPlayer*retrial_by_response; // record whether the current judge card is provided by a response retrial
};

struct PindianStruct {
	PindianStruct();

	ServerPlayer*from;
	ServerPlayer*to;
	const Card*from_card;
	const Card*to_card;
	int from_number;
	int to_number;
	QString reason;
	bool success;
};

struct PhaseChangeStruct {
	PhaseChangeStruct();

	Player::Phase from;
	Player::Phase to;
};

struct CardResponseStruct {
	CardResponseStruct();

	void changeCard(Card*newcard);

	const Card*m_card;
	ServerPlayer*m_who;
	bool m_isUse;
	bool m_isRetrial;
	bool m_isHandcard;
	const Card*m_toCard;  // Card that caused the current use or response.
	bool nullified;// Response is invalid.
};

struct PlayerNumStruct {
    PlayerNumStruct(int num = 0, const QString &toCalculate = QString(),
        MaxCardsType::MaxCardsCount type = MaxCardsType::Max, const QString &reason = QString());
    MaxCardsType::MaxCardsCount m_type;
    int m_num;
    QString m_toCalculate;
    QString m_reason;
};

struct MarkStruct {
	MarkStruct();
	ServerPlayer*who;
	QString name;
	int count;
	int gain;
};

struct DrawStruct {
	DrawStruct();
	ServerPlayer*who;// Player who draws cards.
	QString reason;// Draw metadata.
	int num;// Number of cards to draw.
	bool top;// Draw from the top of the draw pile.
	bool visible;// Whether the cards are visible.
	QList<int> card_ids;// IDs of drawn cards.
};

struct ShownCardChangedStruct {
	ShownCardChangedStruct();
	ServerPlayer *player;
	QList<int> ids;
	bool shown;
	bool moveFromHand;
};

struct BrokenEquipChangedStruct {
	BrokenEquipChangedStruct();
	ServerPlayer *player;
	QList<int> ids;
	bool broken;
	bool moveFromEquip;
};

struct YishiStruct {
	YishiStruct();
	YishiStruct(ServerPlayer *initiator, const QList<ServerPlayer *> &participants, const char *reason);
	ServerPlayer *initiator;
	QList<ServerPlayer *> participants;
	QString reason;
	QList<int> card_counts;
	QList<int> card_ids;
	QList<int> opinion_counts;
	QStringList opinions;
	QString result;
	QString forced_result;
	bool started;
	bool containsParticipant(ServerPlayer *player) const;
	void removeParticipant(ServerPlayer *player);
	int getCardCount(ServerPlayer *player) const;
	void setCardCount(ServerPlayer *player, int count);
	QList<int> getCards(ServerPlayer *player) const;
	void setCards(ServerPlayer *player, const QList<int> &ids);
	QStringList getOpinions(ServerPlayer *player) const;
	QString getOpinionString(ServerPlayer *player) const;
	// Use the existing Lua-table typemap for QStringList input.
	void setOpinions(ServerPlayer *player, QStringList values);
	void setOpinion(ServerPlayer *player, const char *opinion);
	bool hasOpinion(ServerPlayer *player, const char *opinion) const;
	bool sharesOpinion(ServerPlayer *first, ServerPlayer *second) const;
	bool allOpinionsSame() const;
	int opinionCount(const char *opinion) const;
};

enum TriggerEvent {
	NonTrigger,

	GameReady,
	GameStart,
	TurnStart,
	TurnStarted,
	EventPhaseStart,
	EventPhaseProceeding,
	EventPhaseEnd,
	EventPhaseChanging,
	EventPhaseSkipping,
	EventPhaseSkipped,
	EventPlayPhaseLoop,

	DrawNCards,
	AfterDrawNCards,
	DrawInitialCards,// Deprecated; retained for compatibility.
	AfterDrawInitialCards,// Deprecated; retained for compatibility.

	StartHpRecover,
	PreHpRecover,
	HpRecover,
	PreHpLost,
	HpLost,
	HpChanged,
	MaxHpChange,
	MaxHpChanged,

	EventLoseSkill,
	EventAcquireSkill,
	EventSkillAmountChanging,
	EventSkillAmountChanged,

	StartJudge,
	AskForRetrial,
	AfterRetrial,
	FinishRetrial,
	FinishJudge,

	AskforPindianCard,
	PindianVerifying,
	Pindian,

	TurnOver,
	TurnedOver,
	ChainStateChange,
	ChainStateChanged,

	ConfirmDamage,    // confirm the damage's count and damage's nature
	Predamage,        // trigger the certain skill -- jueqing
	DamageForseen,    // the first event in a damage -- kuangfeng dawu
	DamageCaused,     // the moment for -- qianxi..
	DamageInflicted,  // the moment for -- tianxiang..
	PreDamageDone,    // Before HP loss (deprecated).
	DamageDone,       // it's time to do the damage
	Damage,           // the moment for -- lieren..
	Damaged,          // the moment for -- yiji..
	DamageComplete,   // the moment for trigger iron chain

	EnterDying,
	Dying,
	QuitDying,
	AskForPeaches,
	AskForPeachesDone,
	Death,
	BuryVictim,
	BeforeGameOverJudge,
	GameOverJudge,
	GameOver,
	GameFinished,
	PreventPeach,
	AfterPreventPeach,

	Revive,
	Revived,

	KingdomChange,
	KingdomChanged,

	GeneralChange,
	GeneralChanged,

	PreChangeSlash,
	ChangeSlash,
	SlashEffected,// Deprecated; retained for compatibility.
	SlashProceed,// Deprecated; retained for compatibility.
	SlashHit,// Deprecated; retained for compatibility.
	SlashMissed,// Deprecated; retained for compatibility.

	JinkEffect,// Deprecated; retained for compatibility.
	NullificationEffect,// Deprecated; retained for compatibility.

	CardAsked,
	PreCardResponded,
	CardResponded,
	PostCardResponded,

	BeforeCardsMove, // sometimes we need to record cards before the move
	CardsMoveOneTime,

	PreCardUsed, // for AI to filter events only.
	CardUsed,
	TargetSpecifying,
	TargetConfirming,
	TargetSpecified,
	TargetConfirmed,
	CardEffect, // for AI to filter events only
	CardEffected,
	PostCardEffected,
	CardFinished,
	TrickCardCanceling,
	TrickEffect,// Deprecated; retained for compatibility.
	CardOnEffect,
	CardOffset,

	ChoiceMade,

	MarkChange,
	MarkChanged,

	GainHujia,
	GainedHujia,
	LoseHujia,
	LostHujia,

	RoundStart,
	RoundEnd,

	ThrowEquipArea,
	ObtainEquipArea,
	ThrowJudgeArea,
	ObtainJudgeArea,

	Appear, // For yinni only

	SwapPile,
	SwappedPile,

	InvokeSkill,
	SkillTriggered,

	ShowCards,

	StageChange, // For hulao pass only
	FetchDrawPileCard, // For miniscenarios only
	ActionedReset, // For 3v3 only
	Debut, // For 1v1 only

	TurnBroken, // For the skill 'DanShou'. Do not use it to trigger events

	GeneralChoosing,
	GeneralChosen,

	EventForDiy, // For lua or diy to trigger special event

	YishiStart,
	YishiBeforeReveal,
	YishiResultDetermining,
	YishiResultConfirmed,
	YishiFinished,

	EventSkillInvalidated,
	EventSkillValidityRestored,

	EventAskForChoice,
	EventSkillWillInvoke,
	EventSkillPay,
	EventSkillTargetConfirming,
	EventSkillInvoking,
	EventSkillEffect,
	EventSkillEffectTarget,
	EventSkillEffectFinished,

	EventShimingSuccess,
	EventShimingFail,

	ShownCardChanged,
	BrokenEquipChanged,

    // Keep appended events in the same order as structs.h.
    GeneralShown,
    GeneralHidden,
    GeneralRemoved,
    ConfirmPlayerNum,
    RemoveStateChanged,
    DFDebut,
    GeneralShowed,
    GeneralTransforming,
    GeneralTransformed,
    CommandVerifying,

    BeforeCardsMoveBatch,
    PreCardsMoveBatch,
    CardsMoveBatch,

    TargetCanceled,
    EventLosingSkill,

	NumOfEvents
};

class Card: public QObject {
public:
	// enumeration type
	enum Suit {
		Spade, Club, Heart, Diamond,
		NoSuitBlack, NoSuitRed, NoSuit, SuitToBeDecided
		};
	enum HandlingMethod {
		MethodNone, MethodUse, MethodResponse,
		MethodDiscard, MethodRecast, MethodPindian,
		MethodIgnore, MethodEffect, MethodPlay,
		MethodMove, MethodGet
		};
	enum Color { Red, Black, Colorless };
	static const Suit AllSuits[4];

	// card types
	enum CardType { TypeSkill, TypeBasic, TypeTrick, TypeEquip };

	// constructor
	Card(Suit suit, int number, bool target_fixed = false, bool damage_card = false, bool is_gift = false, bool single_target = false);
	quint64 lifetimeGeneration() const;
	bool lifetimeIsLive() const;

	virtual QString objectName(bool different_slash = true) const;

	// property getters/setters
	QString getSuitString() const;
	bool isRed() const;
	bool isBlack() const;
	int getId() const;
	void setId(int id);
	int getEffectiveId() const;

	int getNumber() const;
	void setNumber(int number);
	QString getNumberString() const;

	Suit getSuit() const;
	void setSuit(Suit suit);

	bool sameColorWith(const Card*other) const;
	bool sameNameWith(const Card*card, bool different_slash = false) const;
	bool sameNameWith(const char*card_name, bool different_slash = false) const;
	Color getColor() const;
	QString getColorString() const;
	bool hasSuit() const;
	bool isEquipped() const;

	QString getPackage() const;
	QString getFullName(bool include_suit = false) const;
	QString getLogName() const;
	QString getName() const;
	int nameLength() const;
	QString getSkillName(bool removePrefix = true) const;
	QStringList getSkillNames(bool removePrefix = true) const;
	void setSkillName(const char*skill_name);
	int getSkillInstanceId() const;
	void setSkillInstanceId(int id);
	void setSourceSkill(const char *name, int instanceID);
	QString getSourceSkillName() const;
	int getSourceSkillInstanceId() const;
	void setActivationSkill(const char *name, int instanceID);
	QString getActivationSkillName() const;
	int getActivationSkillInstanceId() const;
	void addCharTag(const char*tag);
	QString getDescription() const;
	bool isGift() const;
	void setGift(bool flag);
	bool isDamageCard() const;
	void setDamageCard(bool flag);
	bool isSingleTargetCard() const;
	void setSingleTargetCard(bool flag);

	bool isVirtualCard(bool include_filter = false) const;
	bool isLinkedCard() const;
	virtual bool match(const char*pattern) const;

	void addSubcard(int card_id);
	void addSubcard(const Card*card);
	QList<int> getSubcards() const;
	void clearSubcards();
	QString subcardString() const;
	void addSubcards(const QList<const Card*>&cards);
	void addSubcards(const QList<int>&subcards_list);
	int subcardsLength() const;

	virtual QString getType() const = 0;
	virtual QString getSubtype() const = 0;
	virtual CardType getTypeId() const = 0;
	virtual QString toString(bool hidden = false) const;
	bool isNDTrick() const;

	// card target selection
	bool targetFixed() const;
	virtual bool targetsFeasible(const QList<const Player*>&targets, const Player*self) const;
	virtual bool targetFilter(const QList<const Player*>&targets, const Player*to_select, const Player*self) const;
	virtual bool targetFilter(const QList<const Player*>&targets, const Player*to_select, const Player*self, int&maxVotes) const;
	virtual bool isAvailable(const Player*player) const;
    virtual bool isTransferable() const;
	virtual const Card*validate(CardUseStruct&card_use) const;
	virtual const Card*validateInResponse(ServerPlayer*user) const;

	bool isMute() const;
	void setMute(bool flag);
	bool willThrow() const;
	bool canRecast() const;
	bool hasPreAction() const;
	Card::HandlingMethod getHandlingMethod() const;
	void setCanRecast(bool can);

	void addMark(const char*mark, int add_num = 1) const;
	void removeMark(const char*mark, int remove_num = 1) const;
	void setMark(const char*mark, int value) const;
	int getMark(const char*mark) const;
	QStringList getMarkNames() const;

	void setFlags(const char*flag) const;
	bool hasFlag(const char*flag) const;
	void clearFlags() const;
	virtual QStringList getTips(bool split = true) const;
	bool hasTip(const char*tip, bool split = true) const;

	void setTag(const char*key, const QVariant&data) const;
	void removeTag(const char*key) const;

	virtual void onUse(Room*room, CardUseStruct&card_use) const;
	virtual void use(Room*room, ServerPlayer*source, QList<ServerPlayer*>&targets) const;
	virtual void onEffect(CardEffectStruct&effect) const;
	virtual bool isCancelable(const CardEffectStruct&effect) const;
	virtual bool isZhinangCard() const;

	virtual bool isKindOf(const char*cardType) const;
	virtual QStringList getFlags() const;
	virtual bool isModified() const;
	virtual QString getClassName() const;
	virtual const Card*getRealCard() const;

	// static functions
	static bool CompareByNumber(const Card*a, const Card*b);
	static bool CompareBySuit(const Card*a, const Card*b);
	static bool CompareByType(const Card*a, const Card*b);
	static const Card*Parse(const char*str);
	static Card*Clone(const Card*card);
	static QString Suit2String(Suit suit);
};

%extend Card {
	EquipCard*toEquipCard() {
		return qobject_cast<EquipCard*>($self);
	}

	Weapon*toWeapon() {
		return qobject_cast<Weapon*>($self);
	}

	Horse*toHorse() {
		return qobject_cast<Horse*>($self);
	}

	WrappedCard*toWrapped() {
		return qobject_cast<WrappedCard*>($self);
	}

	TrickCard*toTrick() {
		return qobject_cast<TrickCard*>($self);
	}

	DelayedTrick*toDelayedTrick() {
		return qobject_cast<DelayedTrick*>($self);
	}

	void cardOnUse(Room*room, CardUseStruct&card_use) const{
		$self->Card::onUse(room, card_use);
	}

	bool cardIsAvailable(const Player*player) const{
		return $self->Card::isAvailable(player);
	}

	QVariant getTag(const char*key) const{
		return $self->getTag(key);
	}

	void deleteLater() {
		QByteArray error;
		if (!globalCardLifetimeManager().requestLuaDelete($self, &error))
			throw std::runtime_error(error.constData());
	}

	bool inherits(const char*class_name) {
		return $self->inherits(class_name);
	}
};

%typemap(out) Card *
%{
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_Card, 0);
SWIG_arg++;
%}

// The C++ header section follows SWIG's generated type table.
%wrapper %{
extern "C++" {
/* Card exposure policy is layered after SWIG's stock Lua helpers.  The
 * relation follows SWIG's resolved base metadata, never a class-name guess.
 * Conversions between different types use SWIG's cast table. */
static bool qsgsCardClass(const swig_lua_class *klass)
{
    if (!klass)
        return false;
    if (klass->name && strcmp(klass->name, "Card") == 0)
        return true;
    for (int i = 0; klass->base_names && klass->base_names[i]; ++i) {
        if (strcmp(klass->base_names[i], "Card *") == 0)
            return true;
        if (klass->bases && klass->bases[i] && qsgsCardClass(klass->bases[i]))
            return true;
    }
    return false;
}

static bool qsgsCardExposure(swig_type_info *type)
{
    return type && type->clientdata
        && qsgsCardClass(static_cast<const swig_lua_class *>(type->clientdata));
}

static bool qsgsQObjectExposure(swig_type_info *type)
{
    return type && type->clientdata
        && static_cast<const swig_lua_class *>(type->clientdata)->name
        && strcmp(static_cast<const swig_lua_class *>(type->clientdata)->name,
                  "QObject") == 0;
}

static bool qsgsCardListExposure(swig_type_info *type)
{
    const char *name = type ? type->name : nullptr;
    if (!name)
        return false;
    static const char *const cardListTypes[] = {
        "_p_QListT_Card_const_p_t",
        "_p_QListT_DelayedTrick_const_p_t",
        "_p_QListT_EquipCard_const_p_t",
        nullptr
    };
    for (int i = 0; cardListTypes[i]; ++i) {
        if (strcmp(name, cardListTypes[i]) == 0)
            return true;
    }
    return false;
}

enum class QsgsPointerKind { Other, Card, QObject };

static QsgsPointerKind qsgsPointerKind(swig_type_info *type)
{
    if (qsgsQObjectExposure(type))
        return QsgsPointerKind::QObject;
    if (qsgsCardExposure(type) && !qsgsCardListExposure(type))
        return QsgsPointerKind::Card;
    return QsgsPointerKind::Other;
}

static Card *qsgsDynamicCard(void *pointer, QsgsPointerKind kind)
{
    if (!pointer)
        return nullptr;
    if (kind == QsgsPointerKind::Card)
        return static_cast<Card *>(pointer);
    if (kind == QsgsPointerKind::QObject)
        return qobject_cast<Card *>(static_cast<QObject *>(pointer));
    return nullptr;
}

static void qsgsCardNewPointerObj(lua_State *state, void *pointer,
                                  swig_type_info *type, int owner)
{
    const bool authorConstructed = AuthorLuaSandbox::takePendingDefinition(pointer);
    Card *dynamicCard = qsgsDynamicCard(pointer, qsgsPointerKind(type));
    if (!dynamicCard) {
        SWIG_Lua_NewPointerObj(state, pointer, type, owner);
        if ((owner || authorConstructed) && AuthorLuaSandbox::isAuthorLuaCall(state)) {
            QObject *object = nullptr;
            SWIG_Lua_ConvertPtr(state, -1, reinterpret_cast<void **>(&object), SWIGTYPE_p_QObject, 0);
            AuthorLuaSandbox::trackNewObject(state, object);
        }
        return;
    }
    Card *card = dynamicCard;
    CardLifetimeManager &manager = globalCardLifetimeManager();
    const bool borrowedDefinition = owner == 0 && card && card->parent();
    const auto token = !card ? std::shared_ptr<const CardLifetimeToken>()
        : borrowedDefinition ? manager.observeLive(card, true)
                             : manager.observeCard(card);
    if (!token || !card->lifetimeIsLive()) {
        lua_pushnil(state);
        return;
    }
    if (owner != 0)
        manager.recordOwningFactoryResult(token);
    SWIG_Lua_NewPointerObj(state, pointer, type, 0);
    manager.retainWrapper(token);
    manager.bindWrapper(lua_touserdata(state, -1), token, owner != 0);
    if ((owner || authorConstructed) && AuthorLuaSandbox::isAuthorLuaCall(state))
        AuthorLuaSandbox::trackNewObject(state, card);
}

/* SWIG_TypeCheck() moves every hit to the front of the type's cast list.  That
 * list is process-global while each RoomThread runs its own Lua state, so two
 * rooms converting pointers at once corrupt it (crash, endless walk, or a valid
 * object rejected).  Look the cast up without writing and hand SWIG a private
 * one-entry list: the hit is already at the front, so nothing is moved and the
 * shared lists stay immutable once the first Lua state has been initialised. */
static int qsgsSharedConvertPtr(lua_State *state, int index, void **pointer,
                                swig_type_info *type, int flags)
{
    const swig_lua_userdata *userdata = type && lua_isuserdata(state, index)
            && !lua_islightuserdata(state, index)
        ? static_cast<const swig_lua_userdata *>(lua_touserdata(state, index))
        : nullptr;
    if (!userdata)
        return SWIG_Lua_ConvertPtr(state, index, pointer, type, flags);

    swig_type_info view = *type;
    swig_cast_info match;
    view.cast = nullptr;
    for (const swig_cast_info *cast = type->cast; cast; cast = cast->next) {
        if (cast->type == userdata->type
            || strcmp(cast->type->name, userdata->type->name) == 0) {
            match = *cast;
            match.next = nullptr;
            match.prev = nullptr;
            view.cast = &match;
            break;
        }
    }
    return SWIG_Lua_ConvertPtr(state, index, pointer, &view, flags);
}

static int qsgsCardConvertPtr(lua_State *state, int index, void **pointer,
                              swig_type_info *type, int flags)
{
    const QsgsPointerKind kind = qsgsPointerKind(type);
    const int argumentType = lua_type(state, index);
    const bool fullUserdata = argumentType == LUA_TUSERDATA;
    void *storage = fullUserdata || argumentType == LUA_TLIGHTUSERDATA
        ? lua_touserdata(state, index) : nullptr;
    // Bindings are only registered for Card and QObject exposures. An exact
    // non-Card SWIG argument needs neither a lease lookup nor a base conversion.
    if (type && kind == QsgsPointerKind::Other && flags == 0 && fullUserdata && storage
        && lua_rawlen(state, index) == sizeof(swig_lua_userdata)) {
        const auto *userdata = static_cast<const swig_lua_userdata *>(storage);
        if (userdata->type == type) {
            *pointer = userdata->ptr;
            return SWIG_OK;
        }
    }
    const auto boundToken = storage ? globalCardLifetimeManager().wrapperBinding(storage)
                                    : std::shared_ptr<const CardLifetimeToken>();
    if (boundToken && !globalCardLifetimeManager().isLive(boundToken)) {
        *pointer = nullptr;
        return SWIG_ERROR;
    }
    if (kind != QsgsPointerKind::Other && argumentType == LUA_TLIGHTUSERDATA) {
        *pointer = nullptr;
        return SWIG_ERROR;
    }
    const int result = qsgsSharedConvertPtr(state, index, pointer, type, flags);
    if (SWIG_IsOK(result) && kind != QsgsPointerKind::Other && pointer) {
        if (Card *card = qsgsDynamicCard(*pointer, kind); card && !globalCardLifetimeManager().isLive(card)) {
            *pointer = nullptr;
            return SWIG_ERROR;
        }
    }
    return result;
}

static void *qsgsCardMustGetPtr(lua_State *state, int index,
                                swig_type_info *type, int flags, int argnum,
                                const char *functionName)
{
    void *pointer = nullptr;
    if (!SWIG_IsOK(qsgsCardConvertPtr(state, index, &pointer, type, flags))) {
        if (qsgsCardExposure(type) && !qsgsCardListExposure(type))
            luaL_error(state, "Lua error: attempt to use deleted Card");
        luaL_error(state, "Error in %s, expected a %s at argument number %d\n",
                   functionName, (type && type->str) ? type->str : "void*",
                   argnum);
    }
    return pointer;
}

static int stageReturnedAuthorPackage(lua_State *state, int index)
{
    Package *package = nullptr;
    if (!lua_isuserdata(state, index)
        || !SWIG_IsOK(SWIG_Lua_ConvertPtr(state, index, reinterpret_cast<void **>(&package),
                                         SWIGTYPE_p_Package, 0))
        || !package || !AuthorLuaSandbox::ownsDefinition(state, package))
        return luaL_error(state, "Author extension must return packages it created");
    Sanguosha->addPackage(package);
    return 0;
}

static int StageAuthorPackage(lua_State *state)
{
    if (!AuthorLuaSandbox::isAuthorLuaCall(state))
        return luaL_error(state, "Author loader is inactive");
    if (lua_isnil(state, 1))
        return 0;
    if (!lua_istable(state, 1))
        return stageReturnedAuthorPackage(state, 1);
    lua_pushliteral(state, "hidden");
    lua_rawget(state, 1);
    const bool hidden = lua_toboolean(state, -1);
    lua_pop(state, 1);
    if (hidden)
        return 0;

    const size_t count = lua_rawlen(state, 1);
    if (!count) {
        lua_pushliteral(state, "extension");
        lua_rawget(state, 1);
        return stageReturnedAuthorPackage(state, -1);
    }
    for (size_t i = 1; i <= count; ++i) {
        lua_rawgeti(state, 1, i);
        stageReturnedAuthorPackage(state, -1);
        lua_pop(state, 1);
    }
    return 0;
}

} // extern "C++"
%}

%typemap(out) const Card *
%{
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_Card, 0);
SWIG_arg++;
%}

%typemap(in) Card *
%{
if (lua_islightuserdata(L, $input)) {
    luaL_error(L, "expected Card userdata");
}
void *cardPointer;
cardPointer = nullptr;
if (!SWIG_IsOK(SWIG_ConvertPtr(L, $input, &cardPointer, SWIGTYPE_p_Card, 0)) || cardPointer == nullptr) {
    lua_pushliteral(L, "expected Card userdata");
    SWIG_fail;
}
$1 = ($1_ltype)cardPointer;
if (!globalCardLifetimeManager().observeLive($1) || !$1->lifetimeIsLive()) {
    lua_pushliteral(L, "Lua error: attempt to use deleted Card");
    SWIG_fail;
}
%}

%typemap(in) const Card *
%{
if (lua_islightuserdata(L, $input)) {
    lua_pushliteral(L, "Lua error: attempt to use deleted Card");
    SWIG_fail;
}
void *cardPointer;
cardPointer = nullptr;
if (!SWIG_IsOK(SWIG_ConvertPtr(L, $input, &cardPointer, SWIGTYPE_p_Card, 0)) || cardPointer == nullptr) {
    lua_pushliteral(L, "expected Card userdata");
    SWIG_fail;
}
$1 = ($1_ltype)cardPointer;
if (!globalCardLifetimeManager().observeLive($1) || !$1->lifetimeIsLive()) {
    lua_pushliteral(L, "Lua error: attempt to use deleted Card");
    SWIG_fail;
}
%}

// Rejecting nil above is deliberate: many engine hooks dereference the card,
// and Lua scripts rely on the error instead of a null crash. whocard is the
// exception: it is optional (askForUseCard*/askForUseSlashTo* check it for
// null) and extensions pass nil to reach the trailing flag argument.
%typemap(in) const Card *whocard
%{
if (lua_isnil(L, $input)) {
    $1 = nullptr;
} else {
    if (lua_islightuserdata(L, $input)) {
        lua_pushliteral(L, "Lua error: attempt to use deleted Card");
        SWIG_fail;
    }
    void *cardPointer;
    cardPointer = nullptr;
    if (!SWIG_IsOK(SWIG_ConvertPtr(L, $input, &cardPointer, SWIGTYPE_p_Card, 0)) || cardPointer == nullptr) {
        lua_pushliteral(L, "expected Card userdata");
        SWIG_fail;
    }
    $1 = ($1_ltype)cardPointer;
    if (!globalCardLifetimeManager().observeLive($1) || !$1->lifetimeIsLive()) {
        lua_pushliteral(L, "Lua error: attempt to use deleted Card");
        SWIG_fail;
    }
}
%}

class WrappedCard: public Card {
public:
	void takeOver(Card*card);
	void copyEverythingFrom(Card*card);
	void setModified(bool modified);
};

class SkillCard: public Card {
public:
	SkillCard();
	void setUserString(const char*user_string);
	QString getUserString() const;

	void setSkillInstanceId(int id);
	int getSkillInstanceId() const;
	void setSkillOwner(ServerPlayer *owner);
	ServerPlayer *getSkillOwner() const;

	virtual QString getSubtype() const;
	virtual QString getType() const;
	virtual CardType getTypeId() const;
	virtual QString toString(bool hidden = false) const;

protected:
	QString user_string;
};

class ActiveSkillCard: public SkillCard {
public:
	ActiveSkillCard();
};

class DummyCard: public SkillCard {
public:
	DummyCard();
	DummyCard(const QList<int>&subcards);
};

class Package: public QObject {
public:
	enum Type { GeneralPack, CardPack, SpecialPack };

	Package(const char*name, Type pack_type = GeneralPack);
	void insertRelatedSkills(const char*main_skill, const char*related_skill);
	void insertConvertPairs(const char*from, const char*to);
	void addSkills(const Skill*skill);
};

%extend Package {
	QString objectName() const {
		return $self->objectName();
	}
};

class Scenario : public QObject {
public:
	Scenario(const char*name);
	TriggerSkill*getRule() const;
	void setRule(TriggerSkill*scenario_rule);

	void setScenarioLord(const char*lord);
	void addScenarioLoyalists(const char*loyalist);
	void addScenarioRebels(const char*rebel);
	void addScenarioRenegades(const char*renegade);

	virtual bool exposeRoles() const;
	void setExposeRoles(bool expose);
	virtual void assign(QStringList&generals, QStringList&roles) const;
	virtual int getPlayerCount() const;
	virtual QString getRoles() const;
};

class LuaScenario : public Scenario {
public:
	LuaScenario(const char*name);
};

class Engine: public QObject {
public:
	void addTranslationEntry(const char*key, const char*value);
	QString getAiData() const;
	bool setAiData(const char *json) const;
	QString translate(const char*to_translate, bool initial = false) const;
	bool isGameLuaRuntime() const;
	bool isLuaDefinitionsLoaded() const;
	void finishLuaDefinitions();
	bool addModes(const char*key, const char*value, const char*roles = "");
	void setGameModeShuffleSeats(const char *mode_id, bool shuffle_seats);
	void setGameModeLordWelfare(const char *mode_id, bool lord_welfare);
	void setGameModeRewardPolicy(const char *mode_id, const char *reward_policy);
	void setGameModeWinPolicy(const char *mode_id, const char *win_policy);

	void addModeGroup(const char *groupName, QStringList modeIds);
	QStringList getGroupModes(const char *groupName) const;
	QString getModeGroup(const char *modeId) const;

	bool hasSkipGeneralSelection(const char *mode) const;
	void addSkipGeneralMode(const char *mode);
	void removeSkipGeneralMode(const char *mode);
	bool hasShowRoleMode(const char *mode) const;
	void addShowRoleMode(const char *mode);
	void removeShowRoleMode(const char *mode);

	QString getModeName(const char*mode) const;
	int getPlayerCount(const char*mode) const;
	QString getRoles(const char*mode) const;
	QString getRolesSingle(const char*mode) const;
	QStringList getRoleList(const char*mode) const;
	int getRoleIndex() const;

	bool addRoleMapping(const char* roleName, const char* abbreviation);
	QString getRoleAbbreviation(const char* roleName) const;
	QString getRoleByAbbreviation(const char* targetValue, const char* defaultKey = "") const;
	QStringList getAllRegisteredRoles() const;

	void addPackage(Package*package);
	void addBanPackage(const char*package_name);
	Package*getPackage(const char*package_name);
	void setPackage(Package*package);
	QStringList getBanPackages() const;
	bool isPackageBanned(const char*package) const;
	QStringList getZhinangCards() const;
	void setZhinangCard(const char*flag);
	Card*cloneCard(const Card*card) const;
	Card*cloneCard(const char*name, Card::Suit suit = Card::NoSuit, int number = 0, const QStringList&flags = QStringList()) const;
	SkillCard*cloneSkillCard(const char*name) const;
	QString getVersion() const;
	QString getVersionName() const;
	QStringList getExtensions() const;
	QStringList getKingdoms() const;
	QString getKingdomColor(const char*kingdom) const;
	QString getSetupString() const;

	const CardPattern*getPattern(const char*name) const;
	bool matchPattern(const char*pattern, const Player*player, const Card*card) const;
	bool matchExpPattern(const char*pattern, const Player*player, const Card*card) const;
	Card::HandlingMethod getCardHandlingMethod(const char*method_name) const;
	QList<const Skill*> getRelatedSkills(const char*skill_name) const;
	const Skill*getMainSkill(const char*skill_name) const;

	QStringList getModScenarioNames() const;
	void addScenario(Scenario*scenario);
	const Scenario*getScenario(const char*name) const;

	const General*getGeneral(const char*name) const;
	int getGeneralCount(bool include_banned = false, const char*kingdom = "") const;
	const Skill*getSkill(const char*skill_name) const;
	QStringList getSkillNames() const;
	Skill*getRealSkill(const char*skill_name);
	const TriggerSkill*getTriggerSkill(const char*skill_name) const;
	const ViewAsSkill*getViewAsSkill(const char*skill_name) const;
	const ViewAsEquipSkill*getViewAsEquipSkill(const char*skill_name) const;
	const CardLimitSkill*getCardLimitSkill(const char*skill_name) const;
	
	QList<const ProhibitSkill*> getProhibitSkills() const;
	QList<const DistanceSkill*> getDistanceSkills() const;
	QList<const MaxCardsSkill*> getMaxCardsSkills() const;
	QList<const TargetModSkill*> getTargetModSkills() const;
	QList<const InvaliditySkill*> getInvaliditySkills() const;
	QList<const TriggerSkill*> getGlobalTriggerSkills() const;
	QList<const AttackRangeSkill*> getAttackRangeSkills() const;
	QList<const ViewAsEquipSkill*> getViewAsEquipSkills() const;
	QList<const CardLimitSkill*> getCardLimitSkills() const;
	QList<const ProhibitPindianSkill*> getProhibitPindianSkills() const;
	void addSkills(QList<const Skill*> all_skills);

	int getCardCount() const;
	const Card*getEngineCard(int cardId) const;
	Card*getCard(int cardId);
	WrappedCard*getWrappedCard(int cardId);

	QStringList getLords(bool contain_banned = false) const;
	QStringList getRandomLords() const;
	QStringList getRandomGenerals(int count, const QSet<QString>&ban_set = QSet<QString>(), const char*kingdom = "") const;
	QList<int> getRandomCards(bool derivative = false) const;
	QString getRandomGeneralName() const;
	QStringList getLimitedGeneralNames(const char*kingdom = "", bool available = true) const;
	QStringList getSlashNames() const;
	QStringList getCardNames(const char*pattern = ".") const;
	bool hasCard(const char*name) const;
	QList<const General*> getAllGenerals() const;
	bool sameNameWith(const char*name1, const char*name2) const;

	bool playSystemAudioEffect(const char*name, bool superpose = true) const;
	bool playAudioEffect(const char*filename, bool superpose = true) const;
	void setAudioType(const char*general_name, const char*filename, const char*types);
	int revisesAudioType(const char*general_name, const char*filename, int type) const;
	void playSkillAudioEffect(const char*skill_name, int index, bool superpose = true) const;

	const ProhibitSkill*isProhibited(const Player*from, const Player*to, const Card*card, const QList<const Player*>&others = QList<const Player*>()) const;
	const ProhibitPindianSkill*isPindianProhibited(const Player*from, const Player*to) const;
	const CardLimitSkill*isCardLimited(const Player*player, const Card*card, Card::HandlingMethod method, bool isHandcard = false) const;
	int correctDistance(const Player*from, const Player*to, bool fixed = false) const;
	int correctMaxCards(const Player*target, bool fixed = false) const;
	int correctCardTarget(const TargetModSkill::ModType type, const Player*from, const Card*card, const Player*to = nullptr) const;
	bool hasResidueUnlimited(const Player*from, const Card*card, const Player*to = nullptr) const;
	bool correctSkillValidity(const Player*player, const Skill*skill) const;
	int correctAttackRange(const Player*target, bool include_weapon = true, bool fixed = false) const;

	Room*currentRoom();

	const Player*getCardOwner(int card_id);
	Player::Place getCardPlace(int card_id);

	QString getCurrentCardUsePattern();
	CardUseStruct::CardUseReason getCurrentCardUseReason();
	QString getDyingSaveTarget(const Player *saver);

	QString findConvertFrom(const char*general_name) const;
	bool isGeneralHidden(const char*general_name) const;
	
	QString removeNumberInQString(const char*str) const;

	// Resource Alias System
	void addResourceAlias(const char*category, const char*original, const char*alias);
	QString getResourceAlias(const char*category, const char*original) const;
	// QML mark binding: the mark is drawn by qmlPath on its seat (see docs/qml-table-elements.md).
	void addQmlMark(const char*pattern, const char*qmlPath, const char*anchor = "mark-area");
};

%extend Engine {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}
};

extern Engine*Sanguosha;

struct ActiveSkillRequest {
	CardUseStruct::CardUseReason getReason() const;
	QString getPattern() const;
	const Player *getInitiator() const;
	QString getActivationSkillName() const;
	int getActivationInstanceId() const;
	QList<int> getSelectedCardIds() const;
	QStringList getSelectedTargetNames() const;
	QString getUserString() const;
};

struct AiSkillActionContext {
	bool isValid() const;
	QString getActivationOwner() const;
	QString getActivationSkillName() const;
	int getActivationInstanceId() const;
	QString getSourceOwner() const;
	QString getSourceSkillName() const;
	int getSourceInstanceID() const;
	bool isActivationQuotaAvailable() const;
	bool isSourceQuotaAvailable() const;
};

struct AiLegacyRequestView {
	bool isValid() const;
	QString getDecisionId() const;
	QString getStateRevision() const;
	int getDecisionKind() const;
	CardUseStruct::CardUseReason getReason() const;
	QString getPattern() const;
	QString getPrompt() const;
	Card::HandlingMethod getHandlingMethod() const;
	ServerPlayer *getInitiator() const;
	QString getActivationOwner() const;
	QString getActivationSkillName() const;
	int getActivationInstanceId() const;
	QString getSourceOwner() const;
	QString getSourceSkillName() const;
	int getSourceInstanceID() const;
	bool isActivationQuotaAvailable() const;
	bool isSourceQuotaAvailable() const;
};

struct SkillInstanceRef;

struct SkillContext {
	SkillContext();
	QString skill_name;
	ServerPlayer* invoker;
	ServerPlayer* owner;
	QList<ServerPlayer*> targets;
	QList<ServerPlayer*> updated_targets;
	const Card* use_card;
	const Card* updated_card;
	QVariant* original_data;
	int instanceID;

	ServerPlayer* preferredTarget;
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
	SkillInstanceRef getSourceRef() const;
	SkillInstanceRef getActivationRef() const;
	void setModifiedAmount(int value);
	void clearModifiedAmount();
	bool hasModifiedAmount() const;
};

enum SkillInstanceSource {
	SourceInnate,
	SourceAcquired,
	SourceHelper,
	SourceAttached
};

struct SkillInstanceKey {
	SkillInstanceKey();
	SkillInstanceKey(const char*name, int id);
	QString skillName;
	int instanceID;
	bool isValid() const;
	QString toString() const;
};

struct SkillInstanceRef {
	SkillInstanceRef();
	SkillInstanceRef(const char *owner, const SkillInstanceKey &instance);
	QString ownerObjectName;
	SkillInstanceKey key;
	bool isValid() const;
};

struct SkillInstance {
	SkillInstance();
	QString skillName;
	int instanceID;
	SkillInstanceSource source;
	SkillInstanceKey parent;
	bool visible;
	bool hasAmountOverride;
	int amountOverride;
	QVariantMap correctState;
	int bindHead;
};

struct SkillAmountChangeStruct {
	SkillAmountChangeStruct();
	ServerPlayer *source;
	SkillInstanceRef skillRef;
	int oldAmount;
	int newAmount;
	QString reason;
	bool canceled;
	bool resetToBase;
};

enum CorrectSkillHolderSelector {
	CorrectSkill_Primary,
	CorrectSkill_Secondary,
	CorrectSkill_Participants,
	CorrectSkill_AllHolders,
	CorrectSkill_System
};

struct CorrectSkillContext {
	CorrectSkillContext();
	SkillInstanceRef getInstanceRef() const;
	const Player *getHolder() const;
	const Player *getPrimary() const;
	const Player *getSecondary() const;
	const Card *getCard() const;
	int getModType() const;
	MaxCardsType::MaxCardsCount getMaxCardsType() const;
	bool includesWeapon() const;
	int getCurrentAmount() const;
	QVariant getStateValue(const QString &key, const QVariant &defaultValue = QVariant()) const;
};

struct ProhibitSkillContext {
	ProhibitSkillContext();
	SkillInstanceRef getInstanceRef() const;
	const Player *getHolder() const;
	const Player *getFrom() const;
	const Player *getTo() const;
	const Card *getCard() const;
	QList<const Player *> getOtherTargets() const;
	QVariant getStateValue(const QString &key, const QVariant &defaultValue = QVariant()) const;
};

struct CorrectSkillResult {
	CorrectSkillResult(bool isApplicable = false, int amount = 0, bool isUnlimited = false);
	static CorrectSkillResult noEffect();
	static CorrectSkillResult useAmount(int amount);
	static CorrectSkillResult unlimitedResidue();
	bool applies;
	int value;
	bool unlimited;
};

struct SkillChangeStruct {
	SkillChangeStruct();
	SkillChangeStruct(const char*name, int id);
	QString skillName;
	int instanceID;
	SkillInstanceSource source;
	QString parentSkillName;
	int parentInstanceID;
	bool visible;
	QString toString() const;
};

class Skill: public QObject {
public:
	enum Frequency { Frequent, NotFrequent, Compulsory, Limited, Wake, NotCompulsory, }; //Change
	enum LimitScope { Limit_None, Limit_Round, Limit_Turn, Limit_Phase, Limit_Game, Limit_Custom };

	explicit Skill(const char*name, Frequency frequent = NotFrequent);
	bool isLordSkill() const;
	bool isAttachedLordSkill() const;
	bool isChangeSkill() const;
	bool isLimitedSkill() const;
bool isHideSkill() const;
    bool isShiMingSkill() const;
    virtual bool canPreshow() const;
    virtual bool relateToPlace(bool head = true) const;
    void setRelateToPlace(const QString &place);
    virtual bool shouldBeVisible(const Player*Self) const;
	QString getDescription(const Player*target = nullptr) const;
	QString getNotice(int index) const;
	bool isVisible() const;
	bool setTargetTipRules(const QString &json);
	void addFamily(const QString &family);
	bool inFamily(const QString &family) const;
	QStringList familyList() const;

	virtual int getEffectIndex(const ServerPlayer*player, const Card*card) const;
	virtual SkillDialogInfo getDialogInfo() const;

	void initMediaSource();
	void playAudioEffect(int index = -1, bool superpose = true) const;
	virtual Frequency getFrequency(const Player*target = nullptr) const;
	QStringList getSources() const;
	QString getLimitMark() const;
	QString getWakedSkills() const;
	bool setProperty(const char*name, const QVariant&value);

	virtual LimitScope getLimitScope() const;
	virtual SkillInstanceRef getUsageRef(const SkillContext& ctx) const;
	virtual int getMaxUsageLimit(const SkillContext& ctx) const;
	virtual bool isUsable(const SkillContext& ctx) const;
	virtual void addUsage(const SkillContext& ctx) const;
	virtual void resetUsage(const SkillContext& ctx) const;
	virtual void resetUsage(ServerPlayer* owner, ServerPlayer* target = nullptr) const;
	virtual bool checkCustomUsage(const SkillContext& ctx) const;
};

%extend Skill {
	const TriggerSkill*toTriggerSkill() const{
		return qobject_cast<const TriggerSkill*>($self);
	}
};

class TriggerSkill: public Skill {
public:
	TriggerSkill(const char*name);
	const ViewAsSkill*getViewAsSkill() const;
	QList<TriggerEvent> getTriggerEvents() const;

	virtual int getPriority(TriggerEvent event) const;
	virtual bool triggerable(ServerPlayer*target, Room*room, TriggerEvent event, ServerPlayer*owner, QVariant&data) const;
	virtual bool triggerable(const ServerPlayer*target, Room*room, TriggerEvent event) const;
	virtual bool triggerable(const ServerPlayer*target) const;
	virtual bool trigger(TriggerEvent event, Room*room, ServerPlayer*player, QVariant&data, ServerPlayer*owner) const;
	virtual bool trigger(TriggerEvent event, Room*room, ServerPlayer*player, QVariant&data) const = 0;
	virtual bool hasEvent(TriggerEvent event) const;
	virtual bool hasCan(ServerPlayer*target, ServerPlayer*owner) const;
	virtual bool canWake(TriggerEvent event, ServerPlayer*player, QVariant&data, Room*room) const;

	bool isGlobal() const;
};

class TriggerSkillV2: public TriggerSkill {
public:
	TriggerSkillV2(const char*name);

	virtual TriggerList triggerable(TriggerEvent triggerEvent, Room*room,
	                                 ServerPlayer*player, QVariant&data) const;
	virtual void record(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                   SkillContext&ctx) const;
	virtual bool cost(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                  SkillContext&ctx) const;
	virtual bool pay(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                 SkillContext&ctx) const;
	virtual bool effect(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                    SkillContext&ctx) const;
	virtual bool effectTarget(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                          SkillContext&ctx, ServerPlayer*target) const;
	virtual bool trigger(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                     QVariant&data, ServerPlayer*owner) const;

	bool skillEffect(TriggerEvent triggerEvent, Room*room, ServerPlayer*player,
	                 SkillContext&ctx, ServerPlayer*target) const;

	virtual void willInvoke(SkillContext&ctx) const;
	virtual void targetConfirming(SkillContext&ctx) const;
	virtual void invoking(SkillContext&ctx) const;
	virtual void effect(SkillContext&ctx) const;
	virtual void effectFinished(SkillContext&ctx) const;

	virtual int getBaseAmount() const;
	int getEffectiveAmount(const SkillContext&ctx) const;
};

class QThread: public QObject {
};

struct LogMessage {
	LogMessage();

	QString type;
	ServerPlayer*from;
	QList<ServerPlayer*> to;
	QString card_str;
	QString arg;
	QString arg2;
	QString arg3;
	QString arg4;
	QString arg5;
};

class RoomThread: public QThread {
public:
	explicit RoomThread(Room*room);
	void constructTriggerTable();
	bool trigger(TriggerEvent event, Room*room, ServerPlayer*target, QVariant&data);
	bool trigger(TriggerEvent event, Room*room, ServerPlayer*target);

	void addPlayerSkills(ServerPlayer*player, bool invoke_game_start = false);

	void addTriggerSkill(const TriggerSkill*skill);
	void delay(unsigned long msecs = 1000);
};

// Declare history result helpers before SWIG emits Room's extension bodies.
%include "resolution-history.i"
%include "qml-element.i"

%typemap(out) quint64 Room::setEquipAreaOccupier, quint64 Room::grantEquipAreaOccupier
%{
    lua_pushinteger(L, static_cast<lua_Integer>($1));
    SWIG_arg++;
%}
%typemap(in, checkfn = "lua_isinteger") quint64 equipAreaGeneration
%{
    $1 = static_cast<quint64>(lua_tointeger(L, $input));
%}
%typemap(typecheck, precedence = SWIG_TYPECHECK_INTEGER) quint64 equipAreaGeneration
%{
    $1 = lua_isinteger(L, $input);
%}

class Room: public QThread {
public:
	enum GuanxingType { GuanxingUpOnly = 1, GuanxingBothSides = 0, GuanxingDownOnly = -1 };

	explicit Room(QObject*parent, const char*mode);
	ServerPlayer*addSocket(ClientSocket*socket);
	bool isFull() const;
	bool isFinished() const;
	int getLack() const;
	QString getMode() const;
	const Scenario*getScenario() const;
	RoomThread*getThread() const;
	ServerPlayer*getCurrent() const;
	void setCurrent(ServerPlayer*current);
	int scheduleExtraTurn(ServerPlayer *player, const char *reason = "",
	                      QList<Player::Phase> phases = QList<Player::Phase>(), int times = 1);
	int scheduleExtraTurn(ServerPlayer *player, const SkillInstanceRef &sourceRef,
	                      QList<Player::Phase> phases = QList<Player::Phase>(), int times = 1);
	bool isCurrentExtraTurn() const;
	QString getCurrentExtraTurnReason() const;
	SkillInstanceRef getCurrentExtraTurnSourceRef() const;
	int alivePlayerCount() const;
	QList<ServerPlayer*> getOtherPlayers(ServerPlayer*except, bool include_dead = false) const;
	QList<ServerPlayer*> getPlayers() const;
	QList<ServerPlayer*> getAllPlayers(bool include_dead = false) const;
	QList<ServerPlayer*> getAlivePlayers() const;
	QList<ServerPlayer*> getPathBetween(ServerPlayer*from, ServerPlayer*to, bool include_from = false, bool include_to = false) const;
	QList<ServerPlayer*> getClockwisePath(ServerPlayer*from, ServerPlayer*to, bool include_from = false, bool include_to = false) const;
	QList<ServerPlayer*> getCounterclockwisePath(ServerPlayer*from, ServerPlayer*to, bool include_from = false, bool include_to = false) const;
	void enterDying(ServerPlayer*player, DamageStruct*reason, HpLostStruct*hplost = nullptr);
	ServerPlayer*getCurrentDyingPlayer() const;
	ServerPlayer*getCardUser(const Card*card) const;
	void killPlayer(ServerPlayer*victim, DamageStruct*reason = nullptr, HpLostStruct*hplost = nullptr);
	void revivePlayer(ServerPlayer*player, bool sendlog = true, bool throw_mark = true, bool visible_only = false);
	quint64 setEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *occupier, const QString &reason = QString());
	quint64 grantEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *occupier, const QString &reason = QString());
	bool clearEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *expectedOccupier, quint64 equipAreaGeneration = 0);
	ServerPlayer *getEquipAreaBeneficiary(const Player *areaOwner) const;
	void restPlayer(ServerPlayer*player, const char*reason = nullptr, bool discard_cards = false);
	void attachReihouCard(ServerPlayer *player, const QString &generalName, bool isYaodao = false);
	void removeReihouCard(ServerPlayer *player, bool isYaodao = false);
	void directRestPlayer(ServerPlayer*player, const char*reason = nullptr, bool discard_cards = false);
	void unrestPlayer(ServerPlayer*player, bool restore_full_hp = true, bool restore_original_skills = false);
	bool isRest(ServerPlayer*player) const;
	QList<ServerPlayer*> getRestPlayers() const;
	QStringList aliveRoles(ServerPlayer*except = nullptr) const;
	void gameOver(const char*winner);
	void slashEffect(const SlashEffectStruct&effect);
	void slashResult(const SlashEffectStruct&effect, const Card*jink);
	void attachSkillToPlayer(ServerPlayer*player, const char*skill_name);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const char *skillName,
                                        const SkillInstanceRef &parentRef);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const char *skillName,
                                        const SkillInstanceRef &parentRef, bool visible);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const QString &skill_name,
                                        const SkillInstanceRef &parent_ref);
    bool detachAttachedSkill(const SkillInstanceRef &ref);
	int detachSkillFromPlayer(ServerPlayer*player, const char*skill_name, bool is_equip = false, bool acquire_only = false, bool event_and_log = true);
	int discardSkillInstance(ServerPlayer*chooser, ServerPlayer*owner, const char*skill_name, bool event_and_log = true);
	void handleAcquireDetachSkills(ServerPlayer*player, const char*skill_names, bool acquire_only = false, bool getmark = true, bool event_and_log = true);
	void acquireOneTurnSkills(ServerPlayer*player, const char*skill_name, const char*skill_names);
	void acquireNextTurnSkills(ServerPlayer*player, const char*skill_name, const char*skill_names);
	void setPlayerFlag(ServerPlayer*player, const char*flag);
	void setPlayerProperty(ServerPlayer*player, const char*property_name, const QVariant&value);
	void setPlayerMark(ServerPlayer*player, const char*mark, int value, QList<ServerPlayer*> only_viewers = QList<ServerPlayer*>());
	void addPlayerMark(ServerPlayer*player, const char*mark, int add_num = 1, QList<ServerPlayer*> only_viewers = QList<ServerPlayer*>());
	void removePlayerMark(ServerPlayer*player, const char*mark, int remove_num = 1);
	void setPlayerCardLimitation(ServerPlayer*player, const char*limit_list, const char*pattern, bool single_turn, const char*reason = "");
	void removePlayerCardLimitation(ServerPlayer*player, const char*limit_list, const char*pattern, const char*reason = "");
	void removePlayerCardLimitationByReason(ServerPlayer*player, const char*reason);
	void clearPlayerCardLimitation(ServerPlayer*player, bool single_turn);
	void setPlayerEquipsNullified(ServerPlayer*player, const char*pattern, const char*reason, bool single_turn);
	void removePlayerEquipsNullified(ServerPlayer*player, const char*pattern, const char*reason);
	void addCardMark(int card_id, const char*mark, int add_num = 1, ServerPlayer*who = nullptr);
	void addCardMark(const Card*card, const char*mark, int add_num = 1, ServerPlayer*who = nullptr);
	void removeCardMark(int card_id, const char*, int remove_num = 1);
	void removeCardMark(const Card*card, const char*mark, int remove_num = 1);
	void setCardMark(const Card*card, const char*mark, int value, ServerPlayer*who = nullptr);
	void setCardMark(int card_id, const char*mark, int value, ServerPlayer*who = nullptr);
	void setCardFlag(const Card*card, const char*flag, ServerPlayer*who = nullptr);
	void setCardFlag(int card_id, const char*flag, ServerPlayer*who = nullptr);
	void clearCardFlag(const Card*card, ServerPlayer*who = nullptr);
	void clearCardFlag(int card_id, ServerPlayer*who = nullptr);
	void setCardTip(int card_id, const char*tip);
	bool setCardLinked(int card_id, bool linked);
	bool toggleCardLinked(int card_id);
	void clearCardTip(int card_id);
	bool setYingBianEffectsForCard(ServerPlayer *player, const Card *card,
	                             const QList<int> &materialIds = QList<int>());
	bool setYingBianEffectsForCard(ServerPlayer *player, const Card *card,
	                             const QList<int> &materialIds, bool directly);
	CardUseStruct getUseStruct(const Card*card);
	bool useCard(CardUseStruct&use, bool add_history = false);
	void damage(DamageStruct damage);
	void loseHp(ServerPlayer*victim, int lose = 1, bool ignore_hujia = true, ServerPlayer*from = nullptr, const char*reason = nullptr);
	void loseHp(const HpLostStruct&data);
	void changePlayerMaxHp(ServerPlayer*player, int change = 1, const char*reason = nullptr);
	void loseMaxHp(ServerPlayer*victim, int lose = 1, const char*reason = nullptr);
	void gainMaxHp(ServerPlayer*player, int gain = 1, const char*reason = nullptr);
	bool changeMaxHpForAwakenSkill(ServerPlayer*player, int magnitude = -1, const char*reason = nullptr);
	void recover(ServerPlayer*player, const RecoverStruct&recover, bool set_emotion = false);
	void changeKingdom(ServerPlayer*player, const char*kingdom);
	ServerPlayer*getSaver(ServerPlayer*player) const;
	bool cardEffect(const Card*card, ServerPlayer*from, ServerPlayer*to, bool multiple = false);
	bool cardEffect(CardEffectStruct&effect);
	bool isJinkEffected(ServerPlayer*user, const Card*jink);
	void judge(JudgeStruct&judge_struct);
	void sendJudgeResult(const JudgeStruct*judge);
	QList<int> getNCards(int n, bool update_pile_number = true, bool isTop = true);
	ServerPlayer*getLord() const;
    ServerPlayer *getLord(const QString &kingdom, bool includeDeath = false) const;
    QStringList getLimitedGeneralNames() const;
    QList<int> getCardIdsOnTable(const QList<int> &ids) const;
    QList<int> getCardIdsOnTable(const Card *card) const;
    void cancelTarget(CardUseStruct &use, ServerPlayer *player);
    void setPlayerDisableShow(ServerPlayer *player, const QString &flags, const QString &reason);
    void removePlayerDisableShow(ServerPlayer *player, const QString &reason);
	QList<int> askForGuanxing(ServerPlayer*zhuge, const QList<int>&cards, GuanxingType guanxing_type = GuanxingBothSides, bool sendLod = true);
	void returnToTopDrawPile(QList<int> cards);
	void returnToEndDrawPile(QList<int> cards);
	int doGongxin(ServerPlayer*shenlvmeng, ServerPlayer*target, QList<int> enabled_ids = QList<int>(), const char*skill_name = "gongxin");
	int drawCard(bool isTop = true);
	void fillAG(const QList<int>&card_ids, ServerPlayer*who = nullptr, const QList<int>&disabled_ids = QList<int>());
	void takeAG(ServerPlayer*player, int card_id, bool move_cards = true, QList<ServerPlayer*> to_notify = QList<ServerPlayer*>());
	void clearAG(ServerPlayer*player = nullptr);
	void provide(const Card*card, QList<ServerPlayer*> tos = QList<ServerPlayer*>());
	QList<ServerPlayer*> getLieges(const char*kingdom, ServerPlayer*lord) const;
	void sendLog(const LogMessage&log, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	void sendLog(const LogMessage&log, ServerPlayer*player);
	void sendCompulsoryTriggerLog(ServerPlayer*player, const char*skill_name, bool notify_skill = true, bool broadcast = false, int type = -1);
	void sendCompulsoryTriggerLog(ServerPlayer*player, const Skill*skill, int type = -1);
	bool sendShimingLog(const SkillInstanceRef &ref, bool finish_or_failed = true, int index = -1);
	bool setShimingStatus(const SkillInstanceRef &ref, int status, int index = -1);
	int getShimingStatus(const SkillInstanceRef &ref) const;
    void showCard(ServerPlayer*player, QList<int> card_ids, ServerPlayer*only_viewer , bool self_can_see = true);
    void showCard(ServerPlayer*player, int card_id, ServerPlayer*only_viewer , bool self_can_see = true);
    void showCard(ServerPlayer*player, int card_id, QList<ServerPlayer*> players = QList<ServerPlayer*>(), const QString &reason = QString());
    void showCard(ServerPlayer*player, QList<int> card_ids, QList<ServerPlayer*> players = QList<ServerPlayer*>(), const QString &reason = QString());
    void showAllCards(ServerPlayer*player, ServerPlayer*to);
    void showAllCards(ServerPlayer*player, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	void retrial(const Card*card, ServerPlayer*player, JudgeStruct*judge, const char*skill_name, bool exchange = false);
	void notifySkillInvoked(ServerPlayer*player, const char*skill_name);
	void broadcastSkillInvoke(const char*skillName, const ServerPlayer*player = nullptr);
	void broadcastSkillInvoke(const char*skillName, const char*category);
	void broadcastSkillInvoke(const char*skillName, int type, const ServerPlayer*player = nullptr);
	void broadcastSkillInvoke(const char*skillName, bool isMale, int type);
	void broadcastSkillInvoke(const Skill*skill, int type = -1, const ServerPlayer*player = nullptr);
	void doLightbox(const char*lightboxName, int duration = 2000, int pixelSize = 0);
	void doAnimate(int type, const char*arg1 = nullptr, const char*arg2 = nullptr, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	void setPlayerChained(ServerPlayer*player);
	void setPlayerChained(ServerPlayer*player, bool is_chained);
    void setPlayerChained(ServerPlayer *player, bool is_chained, ServerPlayer *source);
	void moveCardsToEndOfDrawpile(ServerPlayer*player, QList<int> card_ids, const char*skill_name, bool visible = false, bool guanxing = false);
	void moveCardsInToDrawpile(ServerPlayer*player, const Card*card, const char*skill_name, int n = 0, bool visible = false);
	void moveCardsInToDrawpile(ServerPlayer*player, int card_id, const char*skill_name, int n = 0, bool visible = false);
	void moveCardsInToDrawpile(ServerPlayer*player, QList<int> card_ids, const char*skill_name, int n = 0, bool visible = false);  // card_ids order is preserved.
	void shuffleIntoDrawPile(ServerPlayer*player, QList<int> card_ids, const char*skill_name, bool visible = false);  // card_ids order is randomized.
	void removeDerivativeCards();
	void giveCard(ServerPlayer*from, ServerPlayer*to, const Card*card, const char*skill_name, bool visible = false);
	void giveCard(ServerPlayer*from, ServerPlayer*to, QList<int> give_ids, const char*skill_name, bool visible = false);
	void swapCards(ServerPlayer*first, ServerPlayer*second, const char*flags = "h", const char*reason = "", bool visible = false);
	void swapCards(ServerPlayer*first, ServerPlayer*second, QList<int> first_ids, QList<int> second_ids, const char*reason = "", bool visible = false);

	void doSuperLightbox(const char*heroName, const char*skillName);
	void doSuperLightbox(ServerPlayer*player, const char*skillName);

	bool notifyMoveCards(bool isLostPhase, QList<CardsMoveStruct>&cards_moves, bool forceVisible, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	bool notifyUpdateCard(ServerPlayer*player, int cardId, const Card*newCard);
	bool broadcastUpdateCard(const QList<ServerPlayer*>&players, int cardId, const Card*newCard);
	bool notifyResetCard(ServerPlayer*player, int cardId);
	bool broadcastResetCard(const QList<ServerPlayer*>&players, int cardId);
	void resetCard(int cardId) const;

	void changePlayerGeneral(ServerPlayer*player, const char*new_general);
	void changePlayerGeneral2(ServerPlayer*player, const char*new_general);
	void filterCards(ServerPlayer*player, QList<const Card*> cards, bool refilter);
	//const Card*filterCard(ServerPlayer*owner, const Card*card, Player::Place place, bool refilter);

	int acquireSkill(ServerPlayer*player, const Skill*skill, bool open = true, bool getmark = true, bool event_and_log = true);
	int acquireSkill(ServerPlayer*player, const char*skill_name, bool open = true, bool getmark = true, bool event_and_log = true);
	int getAiSkillActionInstanceId(ServerPlayer *player, const char *skillName) const;
	AiLegacyRequestView getAiSkillActionContext(ServerPlayer *player, const char *skillName) const;
	AiLegacyRequestView getAiSkillActionContext(ServerPlayer *player, const char *skillName,
		CardUseStruct::CardUseReason reason, const char *pattern, const char *prompt,
		Card::HandlingMethod method) const;
	int getSkillInstanceAmount(const SkillInstanceRef &ref) const;
    bool setSkillEffectDescription(ServerPlayer *target, const char *id, const char *description,
                                  const SkillInstanceRef &sourceRef, const char *expiry = "",
                                  const char *activeMark = "", bool publicEffect = false);
    void removeSkillEffectDescription(ServerPlayer *target, const char *id);
	bool setSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int amount, const char *reason = "");
	bool addSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int delta, const char *reason = "");
	bool resetSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, const char *reason = "");
	bool setSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
	                                  const char *key, const QVariant &value);
	bool removeSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
	                                     const char *key);
	bool clearSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref);
	int setChildSkillInstanceCorrectState(ServerPlayer *owner, const char *parentSkillName,
	                                      int parentInstanceID, const char *childSkillName,
	                                      const char *key, const QVariant &value);
	int removeChildSkillInstanceCorrectState(ServerPlayer *owner, const char *parentSkillName,
	                                         int parentInstanceID, const char *childSkillName,
	                                         const char *key);
	void addSkillInvalidity(ServerPlayer *target, const char *skillName,
	                       const char *sourceName, const char *reason, int instanceId = 0);
	void removeSkillInvalidity(ServerPlayer *target, const char *skillName,
	                          const char *sourceName, const char *reason, int instanceId = 0);
	void adjustSeats();
	void swapPile();
	QList<int> getDiscardPile();
	QList<int>&getDrawPile();
	int getCardFromPile(const char*card_name);
	ServerPlayer*findPlayer(const char*general_name, bool include_dead = false) const;
	ServerPlayer*findPlayerBySkillName(const char*skill_name, bool include_lose = false) const;
	ServerPlayer*findPlayerWithFlag(const char*flag, bool partial = false) const;
	ServerPlayer*findPlayerWithMark(const char*mark) const;
    bool hasAlivePlayerMark(const char *mark) const;
    ServerPlayer *firstRawSkillHolder(const char *skillName) const;
    ServerPlayer *firstValidSkillHolder(const char *skillName, bool allInActionOrder = false) const;
	ServerPlayer*findPlayerByObjectName(const char*objectName, bool include_dead = false) const;
	QList<ServerPlayer*> findPlayersBySkillName(const char*skill_name) const;
	void installEquip(ServerPlayer*player, const char*equip_name);
	void resetAI(ServerPlayer*player);
    void transformDeputyGeneral(ServerPlayer *player, const QString &name = QString(), bool show = true);
	void changeHero(ServerPlayer*player, const char*new_general, bool full_state, bool invokeStart = true, bool isSecondaryHero = false, bool sendLog = true, int start_hp = 0);
	void swapSeat(ServerPlayer*a, ServerPlayer*b);
	void askForNonLordSeatOrder(ServerPlayer *player, const char *reason, const char *prompt);
	lua_State*getLuaState() const;
	void setFixedDistance(Player*from, const Player*to, int distance);
	void removeFixedDistance(Player*from, const Player*to, int distance);
	void insertAttackRangePair(Player*from, const Player*to);
	void removeAttackRangePair(Player*from, const Player*to);
	void reverseFor3v3(const Card*card, ServerPlayer*player, QList<ServerPlayer*>&list);
	bool hasWelfare(const ServerPlayer*player) const;
	ServerPlayer*getFront(ServerPlayer*a, ServerPlayer*b) const;
	void requestSummonBetween(ServerPlayer*before, ServerPlayer*after, const char*general_name, const char*role = "");
	void signup(ServerPlayer*player, const char*screen_name, const char*avatar, bool is_robot);
	ServerPlayer*getOwner() const;

	void sortByActionOrder(QList<ServerPlayer*>&players);

	const ProhibitSkill*isProhibited(const Player*from, const Player*to, const Card*card, const QList<const Player*>&others = QList<const Player*>()) const;
	const ProhibitPindianSkill*isPindianProhibited(const Player*from, const Player*to) const;

	void setTag(const char*key, const QVariant&value);
	QVariant getTag(const char*key) const;
	void removeTag(const char*key);

	void setEmotion(ServerPlayer*target, const char*emotion);
	void setLoopEmotion(ServerPlayer*target, const char*emotion);
	void akarinPlayer(ServerPlayer*player, ServerPlayer*to = nullptr);
	void removeAkarinEffect(ServerPlayer*player, ServerPlayer*to = nullptr);
	bool isAkarin(ServerPlayer*player, ServerPlayer*to = nullptr) const;
	void changeTableBg(const char*tableBg);
	void setUiElement(const char*kind, const char*id, const char*value, ServerPlayer*player = nullptr);
	void setUiSlot(const char*slot, const char*path, ServerPlayer*player = nullptr);
	void setUiColor(const char*colorId, const char*color, ServerPlayer*player = nullptr);
	void setUiFile(const char*imagePath, const char*path, ServerPlayer*player = nullptr);
	void setUiThemePack(const char*packId, bool enabled = true, ServerPlayer*player = nullptr);
	void resetUi(ServerPlayer*player = nullptr);
	void addQmlElement(const char*id, const char*qmlPath, const char*anchor, const QVariantMap &qmlData = QVariantMap(), ServerPlayer*player = nullptr);
	void updateQmlElement(const char*id, const QVariantMap &qmlData, ServerPlayer*player = nullptr);
	void removeQmlElement(const char*id, ServerPlayer*player = nullptr);
	void clearQmlElements(ServerPlayer*player = nullptr);
	void changeBackground(const char*name, QList<ServerPlayer*> players = QList<ServerPlayer*>());
	void reversePlayOrder();
	bool isPlayOrderReversed() const;

	Player::Place getCardPlace(int card_id) const;
	ServerPlayer*getCardOwner(int card_id) const;
	void setCardMapping(int card_id, ServerPlayer*owner, Player::Place place);

	QList<int> drawCardsList(ServerPlayer*player, int n, const char*reason = nullptr, bool isTop = true, bool visible = false);
	void drawCards(ServerPlayer*player, int n, const char*reason = nullptr, bool isTop = true, bool visible = false);
	void drawCards(QList<ServerPlayer*> players, int n, const char*reason = nullptr, bool isTop = true, bool visible = false);
	void drawCards(QList<ServerPlayer*> players, QList<int> n_list, const char*reason = nullptr, bool isTop = true, bool visible = false);
	void obtainCard(ServerPlayer*target, const Card*card, bool visible = true);
	void obtainCard(ServerPlayer*target, int card_id, bool visible = true);
	void obtainCard(ServerPlayer*target, const Card*card, const CardMoveReason&reason, bool visible = true);
	void obtainCard(ServerPlayer*target, const Card*card, const char*skill_name, bool visible = true);
	void obtainCard(ServerPlayer*target, int card_id, const char*skill_name, bool visible = true);

	void throwCard(int card_id, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(const Card*card, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(const Card*card, const CardMoveReason&reason, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(int card_id, const char*skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(const Card*card, const char*skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(QList<int> card_ids, const char*skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void throwCard(QList<int> card_ids, const CardMoveReason&reason, ServerPlayer*who, ServerPlayer*thrower = nullptr);
	void recastCard(ServerPlayer*player, const Card*card, const char*skill_name = nullptr);
	void recastCard(ServerPlayer*player, int card_id, const char*skill_name = nullptr);
	void recastCards(ServerPlayer*player, const QList<int>&card_ids, const char*skill_name = nullptr);
	void recastCardWithDraw(ServerPlayer*player, const Card*card, int draw_count, const char*skill_name = nullptr);
	void recastCardWithDraw(ServerPlayer*player, int card_id, int draw_count, const char*skill_name = nullptr);
	void recastCardsWithDraw(ServerPlayer*player, const QList<int>&card_ids, int draw_count, const char*skill_name = nullptr);
	
	void moveCardTo(const Card*card, ServerPlayer*dstPlayer, Player::Place dstPlace, bool visible = false, bool guanxin = false);
	void moveCardTo(const Card*card, ServerPlayer*dstPlayer, Player::Place dstPlace, const CardMoveReason&reason,
					bool visible = false, bool guanxin = false);
	void moveCardTo(const Card*card, ServerPlayer*srcPlayer, ServerPlayer*dstPlayer, Player::Place dstPlace, const CardMoveReason&reason,
					bool visible = false, bool guanxin = false);
	void moveCardTo(const Card*card, ServerPlayer*srcPlayer, ServerPlayer*dstPlayer, Player::Place dstPlace, const char*pileName,
					const CardMoveReason&reason, bool visible = false, bool guanxin = false);
	void moveCardsAtomic(QList<CardsMoveStruct> cards_move, bool visible, bool guanxin = false);
	void moveCardsAtomic(CardsMoveStruct cards_move, bool visible, bool guanxin = false);
    // Keep donor batch edits on the authoritative movement pipeline.
    QVariant moveCardsSub(QList<CardsMoveStruct> moves, bool visible, bool guanxing = false);
    QVariant moveCardsSub(CardsMoveStruct move, bool visible, bool guanxing = false);
    QVariant changeMoveData(const QVariant &data, const QList<CardsMoveStruct> &moves);
    QVariant changeMoveData(const QVariant &data, const QList<int> &ids);
    void moveCards(QList<CardsMoveStruct> moves, bool visible = false, bool enforceOrigin = true);

	// interactive methods
	void activate(ServerPlayer*player, CardUseStruct&card_use);
	void askForLuckCard(QList<CardsMoveStruct>&cards_moves);
	Card::Suit askForSuit(ServerPlayer*player, const char*reason);
	QString askForKingdom(ServerPlayer*player, const char*reason = "", const char*kingdoms = "", bool send_log = true);
	bool askForSkillInvoke(ServerPlayer*player, const char*skill_name, const QVariant&data = QVariant(), bool notify = true);
	QString askForChoice(ServerPlayer*player, const char*skill_name, const char*choices, const QVariant&data = QVariant(),
						const char*except_choices = nullptr, const char*tip = nullptr);
	Card*askForDiscard(ServerPlayer*target, const char*reason, int discard_num, int min_num,
					bool optional = false, bool include_equip = false, const char*prompt = nullptr, const char*pattern = ".", const char*skill_name = nullptr);
	Card*askForExchange(ServerPlayer*player, const char*reason, int exchange_num, int min_num,
							bool include_equip = false, const char*prompt = nullptr, bool optional = false, const char*pattern = ".");
	YishiStruct askForYishi(ServerPlayer *initiator, const QList<ServerPlayer *> &participants,
		const char *reason, int minimum_participants = 2);
	bool askForNullification(const Card*trick, ServerPlayer*from, ServerPlayer*to, bool positive);
	bool useNullified(const Card*use_card);
	const Card*isCanceled(const CardEffectStruct&effect);
	int askForCardChosen(ServerPlayer*player, ServerPlayer*who, const char*flags, const char*reason,
						bool handcard_visible = false, Card::HandlingMethod method = Card::MethodNone, const QList<int>&disabled_ids = QList<int>(), bool can_cancel = false);
	QList<int> askForCardsChosen(ServerPlayer*player, ServerPlayer*target, const char*flags, const char*reason,
						int minimum, int maximum, bool handcardVisible = false, Card::HandlingMethod method = Card::MethodNone,
						const QList<int>&disabledIds = QList<int>(), bool optional = true);
	const Card*askForCard(ServerPlayer*player, const char*pattern, const char*prompt, const QVariant&data, const char*skill_name);
	const Card*askForCard(ServerPlayer*player, const char*pattern, const char*prompt, const QVariant&data = QVariant(),
		Card::HandlingMethod method = Card::MethodDiscard, ServerPlayer*to = nullptr, bool isRetrial = false,
		const char*skill_name = nullptr, bool isProvision = false, const Card*m_toCard = nullptr);
	const Card*askForUseCard(ServerPlayer*player, const char*pattern, const char*prompt, int notice_index = -1,
		Card::HandlingMethod method = Card::MethodUse, bool addHistory = true, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	const Card*askForUseCardWithBorrowedSkill(ServerPlayer*player, const char*skill_name, const char*grant_skill,
		const char*prompt, int notice_index = -1, Card::HandlingMethod method = Card::MethodUse, bool addHistory = true);
	CardUseStruct askForUseCardStruct(ServerPlayer*player, const char*pattern, const char*prompt, int notice_index = -1,
		Card::HandlingMethod method = Card::MethodUse, bool addHistory = true, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	const Card*askForUseSlashTo(ServerPlayer*slasher, ServerPlayer*victim, const char*prompt,
		bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	const Card*askForUseSlashTo(ServerPlayer*slasher, QList<ServerPlayer*> victims, const char*prompt,
		bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	CardUseStruct askForUseSlashToStruct(ServerPlayer*slasher, ServerPlayer*victim, const char*prompt,
		bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	CardUseStruct askForUseSlashToStruct(ServerPlayer*slasher, QList<ServerPlayer*> victims, const char*prompt,
		bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr, const char*flag = nullptr);
	int askForAG(ServerPlayer*player, const QList<int>&card_ids, bool refusable, const char*reason, const char*prompt = nullptr);
	const Card*askForCardShow(ServerPlayer*player, ServerPlayer*requestor, const char*reason);
	ServerPlayer*askForYiji(ServerPlayer*guojia, QList<int>&cards, const char*skill_name = nullptr,
					bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
					QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
					const char*prompt = nullptr, bool notify_skill = false);
	QList<int> askForyiji(ServerPlayer*guojia, QList<int>&cards, const char*skill_name = nullptr,
					bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
					QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
					const char*prompt = nullptr, bool notify_skill = false);
	CardsMoveStruct askForYijiStruct(ServerPlayer*guojia, QList<int>&cards, const char*skill_name = nullptr,
					bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
					QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
					const char*prompt = nullptr, bool notify_skill = false, bool get = true);
	const Card*askForPindian(ServerPlayer*player, ServerPlayer*from, const char*reason);
	QList<const Card*> askForPindianRace(ServerPlayer*from, ServerPlayer*to, const char*reason);
	ServerPlayer*askForPlayerChosen(ServerPlayer*player, const QList<ServerPlayer*>&targets, const char*reason,
									const char*prompt = nullptr, bool optional = false, bool notify_skill = false);
	QList<ServerPlayer*> askForPlayersChosen(ServerPlayer*player, const QList<ServerPlayer*>&targets,
		const char*reason, int min_num = 0, int max_num = 2, const char*prompt = "",
		bool notify_skill = false, bool sort_ActionOrder = true);
	QString askForGeneral(ServerPlayer*player, const char*generals, const char*default_choice = "", const char*reason = "");
    QString askForGeneral(ServerPlayer *player, const QStringList &generals,
                          const QString &default_choice = "", const QString &reason = QString());
    QString askForGeneral(ServerPlayer *player, const QStringList &generals, const QString &defaultChoice,
                          bool singleResult, const QString &reason, const QVariant &data = QVariant());
    QString askForGeneral(ServerPlayer *player, const QString &generals, const QString &defaultChoice,
                          bool singleResult, const QString &reason, const QVariant &data = QVariant());
	const Card*askForSinglePeach(ServerPlayer*player, ServerPlayer*dying);
	void addPlayerHistory(ServerPlayer*player, const char*key, int times = 1);
	bool changeBGM(const char*bgm_name, bool reset = false, QList<ServerPlayer*> to_assign = QList<ServerPlayer*>());
	void playAudioEffect(const char*filename, bool superpose = true);

	void addMaxCards(ServerPlayer*player, int num, bool one_turn = false, const QString& reason = "", ServerPlayer* source = nullptr);
	void addAttackRange(ServerPlayer*player, int num, bool one_turn = true);
	void addSlashCishu(ServerPlayer*player, int num, bool one_turn = true);
	void addSlashJuli(ServerPlayer*player, int num, bool one_turn = true);
	void addSlashMubiao(ServerPlayer*player, int num, bool one_turn = true);
	void addSlashBuff(ServerPlayer*player, const char*flags, int num, bool one_turn = true);
	void addDistance(ServerPlayer*player, int num, bool player_isfrom = true, bool one_turn = true);
	QList<int> getAvailableCardList(ServerPlayer*player, const char*flags = "basic", const char*skill_name = nullptr, const Card*card = nullptr, bool except_delayedtrick = true);
	QList<ServerPlayer*> getCardTargets(ServerPlayer*from, const Card*card, QList<ServerPlayer*> except_players = QList<ServerPlayer*>());
	bool canMoveField(const char*flags = "ej", QList<ServerPlayer*> froms = QList<ServerPlayer*>(),
						QList<ServerPlayer*> tos = QList<ServerPlayer*>());
	bool moveField(ServerPlayer*player, const char*reason, bool optional = false, const char*flags = "ej", QList<ServerPlayer*> froms = QList<ServerPlayer*>(),
					QList<ServerPlayer*> tos = QList<ServerPlayer*>());
	void swapEquips(ServerPlayer*first, ServerPlayer*second, const char*skill_name = "");
	void changeTranslation(ServerPlayer*player, const char*skill_name, const char*new_translation, int num = 0, int instanceId = 0);
	void changeTranslation(ServerPlayer*player, const char*skill_name, int num = 1, int instanceId = 0);
	int getChangeSkillState(ServerPlayer*player, const char*skill_name);
	void setChangeSkillState(ServerPlayer*player, const char*skill_name, int n);
	bool CardInPlace(const Card*card, Player::Place place);
	bool CardInTable(const Card*card);
	bool hasCurrent(bool need_alive = false);
	QList<int> showDrawPile(ServerPlayer*player, int num, const char*skill_name, bool liangchu = true, bool isTop = true);
	void ignoreCards(ServerPlayer*player, QList<int> ids);
	void ignoreCards(ServerPlayer*player, int id);
	void ignoreCards(ServerPlayer*player, const Card*card);
	void breakCard(QList<int> ids, ServerPlayer*player = nullptr);
	void breakCard(int id, ServerPlayer*player = nullptr);
	void breakCard(const Card*card, ServerPlayer*player = nullptr);
	void notifyMoveToPile(ServerPlayer*player, const QList<int>&cards, const char*reason, Player::Place place = Player::PlaceUnknown, bool in = true, bool visible = true);
	QString ZhizheCardViewAsEquip(const Card*card);
	void notifyWeaponRange(const char*weapon_name, int range = 1);
	QVariant askForQml(ServerPlayer *player, const char*qmlPath, const QVariantMap &params, int timeout = 30000);

	ServerPlayer*getActualController(ServerPlayer *player) const;
	void setPlayerController(ServerPlayer *target, ServerPlayer *controller = nullptr);
	bool doNotify(ServerPlayer*player, int command, const char*arg);
	bool doBroadcastNotify(int command, const char*arg);
	bool doBroadcastNotify(const QList<ServerPlayer*>&players, int command, const char*arg);
	
	bool doNotify(ServerPlayer*player, int command, const QVariant&arg);
	bool doBroadcastNotify(int command, const QVariant&arg);
	bool doBroadcastNotify(const QList<ServerPlayer*>&players, int command, const QVariant&arg);

	void setCurrentCardUse(const char*newPattern, CardUseStruct::CardUseReason reason);

	void updateStateItem();
	bool notifyProperty(ServerPlayer*playerToNotify, const ServerPlayer*propertyOwner, const char*propertyName, const char*value = nullptr);
	bool broadcastProperty(ServerPlayer*player, const char*property_name, const char*value = nullptr);
	bool isRoleRevealed(const ServerPlayer *player) const;
	bool canSeeRole(const ServerPlayer *viewer, const ServerPlayer *target) const;
	void revealRole(ServerPlayer *player);
	void revealRoleTo(ServerPlayer *viewer, ServerPlayer *target);
	void syncRole(ServerPlayer *viewer, const ServerPlayer *target);
	AIWorldView buildAIWorldView(ServerPlayer *viewer) const;
	QString aiStateRevision() const;

	int getBossModeExpMult(int level) const;

	bool hasAura();
	bool hasAura(const char *aura);
	QString getAura();
	void clearAura();
	bool doAura(ServerPlayer* player, const char *aura);
	ServerPlayer *getAuraPlayer();
};

%extend Room {
    int aliveSeatCountBetween(int from, int to) const {
        return RoomRoster::seatCountBetween($self->getAlivePlayers(), from, to);
    }
    QStringList aliveNamesBetweenSeats(int from, int to) const {
        return RoomRoster::namesBetweenSeats($self->getAlivePlayers(), from, to);
    }
    // GameStart runs once per seat. Intervening callbacks can change any HP.
    void syncPlayerHpTags(const char *tagName) {
        const QString key = QString::fromUtf8(tagName);
        const auto seats = $self->getAllPlayers(true);
        for (ServerPlayer *seat : seats) {
            const int hp = seat->getHp();
            const auto previous = seat->getTag(key);
            if (previous.userType() != QMetaType::Int || previous.toInt() != hp)
                seat->setTag(key, hp);
        }
    }
    bool hasPlayerTag(const char *tagName) const {
        return Player::hasTagInSeats($self->getAllPlayers(), QString::fromUtf8(tagName));
    }
	ServerPlayer*nextPlayer() const{
		return $self->getCurrent()->getNextGamePlayer();
	}
	void updateCardDescription(const char*card_name, const QVariant&placeholders) {
		$self->updateCardDescription(card_name, placeholders.toMap());
	}
	void output(const char*msg) {
		if(Config.value("DebugOutput", false).toBool())
			$self->output(msg);
	}
	void outputEventStack() {
		if(Config.value("DebugOutput", false).toBool())
			$self->outputEventStack();
	}
	void writeToConsole(const char*msg) {
		$self->output(msg);
		qWarning("%s", msg);
	}
	void registerTestOverride(ServerPlayer *player, const char *queryType, const char *key, const QVariant &answer) {
		$self->registerTestOverride(player, QString::fromUtf8(queryType), QString::fromUtf8(key), answer);
	}
	void clearTestOverrides() {
		$self->clearTestOverrides();
	}
	void throwEvent(const TriggerEvent event) {
		Q_UNUSED($self);
		throw event;
	}
};

%{

void Room::doScript(const QString&script)
{
	lua_State *L = getLuaState();
	SWIG_NewPointerObj(L, this, SWIGTYPE_p_Room, 0);
	lua_setglobal(L, "R");

	SWIG_NewPointerObj(L, current, SWIGTYPE_p_ServerPlayer, 0);
	lua_setglobal(L, "P");

	int err = luaL_dostring(L, script.toLatin1());
	if (err) {
		QString err_str = lua_tostring(L, -1);
		lua_pop(L, 1);
		output(err_str);
	}
}

%}

%include "card.i"

/* These clone results are fresh native Cards owned by their Lua wrappers.
 * Keep the typemaps before luaskills.i: SWIG applies them while parsing each
 * clone declaration, and qsgsCardNewPointerObj records this original-own bit. */
%typemap(out) LuaSkillCard *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaSkillCard, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaBasicCard *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaBasicCard, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaTrickCard *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaTrickCard, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaWeapon *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaWeapon, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaArmor *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaArmor, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaHorse *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaHorse, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaOffensiveHorse *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaOffensiveHorse, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaDefensiveHorse *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaDefensiveHorse, SWIG_POINTER_OWN);
SWIG_arg++;
%}
%typemap(out) LuaTreasure *
%{
globalCardLifetimeManager().recordFactoryClone($1);
SWIG_NewPointerObj(L, (void *)$1, SWIGTYPE_p_LuaTreasure, SWIG_POINTER_OWN);
SWIG_arg++;
%}

// Access to callback fields from Lua cannot export trusted closures into an
// author environment. Native dispatch still uses LuaCallbackRef directly.
%typemap(out) LuaFunction
%{
if (AuthorLuaSandbox::isAuthorLuaCall(L)
    && ($1.authorEntryId().isEmpty() || $1.authorEntryId() != AuthorLuaSandbox::currentEntryId(L)))
    lua_pushnil(L);
else
    $1.push(L);
SWIG_arg++;
%}

%include "luaskills.i"
%include "ai.i"

/* Skill callbacks read the engine's current player through sgs.Self. */
%rename(Self) QSanEngine::Self;
%immutable QSanEngine::Self;
namespace QSanEngine {
	extern Player *Self;
}

%extend LuaTriggerSkill {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool inherits(const char*class_name) {
		return $self->inherits(class_name);
	}
}

%extend LuaTriggerSkillV2 {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool inherits(const char*class_name) {
		return $self->inherits(class_name);
	}
}

%extend LuaViewAsSkill {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool inherits(const char*class_name) {
		return $self->inherits(class_name);
	}
}

%extend LuaViewAsSkillV2 {
	QString objectName() const {
		return $self->objectName();
	}

	QVariant property(const char*name) const {
		return $self->property(name);
	}

	bool inherits(const char*class_name) {
		return $self->inherits(class_name);
	}
}

// Read the room's frozen value histories without exposing retained Card pointers.
%inline %{
int getHegemonyCardUsedTimes(const ServerPlayer *player, const QString &pattern) {
    return player->getRoom()->countHistoryCards(player, QStringLiteral("turn"), pattern);
}
int getHegemonyCardRespondedTimes(const ServerPlayer *player, const QString &pattern) {
    return player->getRoom()->countHistoryCards(player, QStringLiteral("turn"), pattern, true);
}
%}
