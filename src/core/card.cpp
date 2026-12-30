#include "card.h"
#include "skill.h"
#include "settings.h"
#include "engine.h"
//#include "client.h"
#include "room.h"
#include "room-state.h"
//#include "structs.h"
#include "lua-wrapper.h"
//#include "standard.h"
#if !defined(QSAN_ENGINE_BUILD)
#include "clientplayer.h"
#endif
#include "wrapped-card.h"
#include "card-lifetime-manager.h"
#include "roomthread.h"
#include <src/util/ThreadSafeHelper.h>
#include <QEvent>
#include <QRegularExpression>
#include <cstring>
#include <utility>

const int Card::S_UNKNOWN_CARD_ID = -1;

const Card::Suit Card::AllSuits[4] = {
	Card::Spade,
	Card::Club,
	Card::Heart,
	Card::Diamond
};

static unsigned int cardId = 0;

static const Card *roomOrEngineCard(int id)
{
    if (Sanguosha == nullptr)
        return nullptr;
    const Card *card = Sanguosha->getCard(id);
    return card != nullptr ? card : Sanguosha->getEngineCard(id);
}

static void restoreSkillExecutionIdentity(Room *room, qint64 executionID,
                                          SkillContext &context, ServerPlayer *acceptedInvoker)
{
    SkillExecutionRegistry::Entry *entry = room ? room->findSkillExecution(executionID) : nullptr;
    if (!entry) return;
    const SkillContext identity = entry->immutableContextData.value<SkillContext>();
    context.skill_name = identity.skill_name;
    context.sourceRef = identity.sourceRef;
    context.physicalEquipSource = identity.physicalEquipSource;
    context.activationRef = identity.activationRef;
    context.initiator = identity.initiator;
    context.instanceID = identity.instanceID;
    context.invoker = acceptedInvoker;
}

Card::Card(Suit suit, int number, bool target_fixed, bool damage_card, bool is_gift, bool single_target)
	:target_fixed(target_fixed), mute(false), will_throw(true), has_preact(false), can_recast(false),
	m_suit(suit), m_number(number), m_id(--cardId), is_gift(is_gift), is_transferable(false), damage_card(damage_card),
	single_target(single_target),handling_method(MethodUse), m_skillInstanceId(0),
	m_sourceSkillInstanceId(0), m_activationSkillInstanceId(0)
{
}

Card::~Card()
{
    globalCardLifetimeManager().removeChangeEdges(this);
	globalCardLifetimeManager().releaseTags(this);
	CardLifetimeManager::invalidateObservedCard(this);
	change_cards.clear();
}

void Card::deleteLater()
{
    CardLifetimeManager &manager = globalCardLifetimeManager();
    const auto token = manager.observeCard(this);
    if (manager.mode() == CardLifetimeMode::ObserveOnly) {
        manager.requestNativeDelete(token);
        QObject::deleteLater();
        return;
    }
    manager.requestNativeDelete(token);
    manager.drain();
}

bool Card::event(QEvent *event)
{
    if (event && event->type() == QEvent::DeferredDelete)
        globalCardLifetimeManager().recordDeferredDelete(this);
    return QObject::event(event);
}

QString Card::objectName(bool different_slash) const
{
    // Non-virtual: Card* calls with different_slash=false must not assert.
    // Match Slash::objectName and normalize Slash kinds to "slash".
    if (!different_slash && isKindOf("Slash"))
        return QStringLiteral("slash");
    return QObject::objectName();
}

QString Card::getSuitString() const
{
	return Suit2String(getSuit());
}

QString Card::Suit2String(Suit suit)
{
	switch (suit) {
	case Spade: return "spade";
	case Heart: return "heart";
	case Club: return "club";
	case Diamond: return "diamond";
	case NoSuitBlack: return "no_suit_black";
	case NoSuitRed: return "no_suit_red";
	default: return "no_suit";
	}
}

bool Card::isRed() const
{
	return getColor() == Red;
}

bool Card::isBlack() const
{
	return getColor() == Black;
}

int Card::getId() const
{
    return m_id;
}

quint64 Card::lifetimeGeneration() const
{
    const auto token = globalCardLifetimeManager().observeLive(this, false,
                                                               const_cast<Card *>(this));
    return token ? token->generation : 0;
}

bool Card::lifetimeIsLive() const
{
    return globalCardLifetimeManager().isLive(this);
}

void Card::setId(int id)
{
	this->m_id = id;
	if (id>=0){
		subcards.clear();
		subcards << id;
	}
}

int Card::getEffectiveId() const
{
	if (isVirtualCard()&&subcards.size()>0)
		return subcards.first();
	return m_id;
}

QString Card::getClassName() const
{
    const QString className = QString::fromLatin1(metaObject()->className());
    // Imported physical cards retain canonical history/AI names; skill-card
    // factories keep their isolated H names to avoid identity-mode collisions.
    return getTypeId() != TypeSkill && isHegemonyCardClassName(className)
        ? className.mid(1) : className;
}

bool Card::isKindOf(const char *cardType) const
{
    if (!cardType)
        return false;
    if (inherits(cardType))
        return true;
    // isHegemonyCardClassName() on the raw class name; every pattern miss lands here.
    const char *className = metaObject()->className();
    if (getTypeId() == TypeSkill || className[0] != 'H' || className[1] < 'A' || className[1] > 'Z')
        return false;
    return inherits((QByteArray("H") + cardType).constData());
}

QStringList Card::getKindOfNames() const
{
    QStringList names;
    const bool originalHegemonyCard = getTypeId() != TypeSkill
        && isHegemonyCardClassName(QString::fromLatin1(metaObject()->className()));
    const QMetaObject *meta = metaObject();
    while (meta) {
        const QString name = QString::fromLatin1(meta->className());
        if (name == QStringLiteral("QObject"))
            break;
        names << name;
        // Value-only AI snapshots must agree with the native isKindOf aliases.
        if (originalHegemonyCard && isHegemonyCardClassName(name))
            names << name.mid(1);
        if (name == QStringLiteral("Card"))
            break;
        meta = meta->superClass();
    }
    names.removeDuplicates();
    return names;
}

int Card::getNumber() const
{
	/*foreach (QString flag, getFlags()) {
		if (flag.startsWith("CardInformationHelper|")){
			QStringList info = flag.split("|");
			if (info.length() == 3)
				return info.last().toInt();
		}
	}*/
	if(m_number>0) return m_number;
	if(isVirtualCard()&&subcards.size()==1) {
		const Card *sub = roomOrEngineCard(subcards.first());
		if (sub != nullptr)
			return sub->getNumber();
	}
	if(objectName().contains("_zhizhe_")){
		const Card*zhizhe = Sanguosha->getCard(m_id);
		// Unused Zhizhe placeholders resolve to themselves until replaced.
		if(zhizhe && zhizhe != this) return zhizhe->getNumber();
	}
	return 0;
}

void Card::setNumber(int number)
{
	this->m_number = number;
}

QString Card::getNumberString() const
{
	int num = getNumber();
	if (num == 10) return "10";
	if (num > 13) return "JOKER";
	static const char*number_string = "0A23456789-JQK";
	return QString(number_string[num]);
}

Card::Suit Card::getSuit() const
{
	/*foreach (QString flag, getFlags()) {
		if (flag.startsWith("CardInformationHelper|")){
			QString suit_str = flag.split("|").at(1);
			if (suit_str == "spade") return Spade;
			if (suit_str == "heart") return Heart;
			if (suit_str == "club") return Club;
			if (suit_str == "diamond") return Diamond;
			if (suit_str == "no_suit_black") return NoSuitBlack;
			if (suit_str == "no_suit_red") return NoSuitRed;
			return NoSuit;
		}
	}*/
	if(m_suit>-1&&m_suit<6) return m_suit;

	if(isVirtualCard()&&subcards.length()>0){
		const Card *first = roomOrEngineCard(subcards.first());
		if (first == nullptr)
			return NoSuit;
		if(subcards.length()==1) return first->getSuit();
		Color color = first->getColor();
		for (int i = 1; i < subcards.length(); i++) {
			const Card *sub = roomOrEngineCard(subcards[i]);
			if (sub == nullptr || color != sub->getColor())
				return NoSuit;
		}
		if(color == Red) return NoSuitRed;
		else if(color == Black) return NoSuitBlack;
	}
	if(objectName().contains("_zhizhe_")){
		const Card*zhizhe = Sanguosha->getCard(m_id);
		if(zhizhe && zhizhe != this) return zhizhe->getSuit();
	}
	return NoSuit;
}

void Card::setSuit(Suit suit)
{
	this->m_suit = suit;
}

bool Card::sameColorWith(const Card*other) const
{
	return other && getColor() == other->getColor();
}

Card::Color Card::getColor() const
{
	switch (getSuit()) {
	case Spade:
	case Club:
	case NoSuitBlack:
		return Black;
	case Heart:
	case Diamond:
	case NoSuitRed:
		return Red;
	default:
		return Colorless;
	}
}

QString Card::getColorString() const
{
	switch (getColor()) {
	case Black:
		return "black";
	case Red:
		return "red";
	default:
		return "no_color";
	}
}

bool Card::hasSuit() const
{
	return getSuit() <= 3;
}

#if defined(QSAN_ENGINE_BUILD)
// The client keeps the engine-side Self in sync through setEngineSelf() (player-self.cpp).
namespace QSanEngine {
extern Player *Self;
}
using QSanEngine::Self;
#endif

bool Card::isEquipped() const
{
	return Self && Self->hasEquip(this);
}

bool Card::match(const QString &pattern) const
{
	foreach(QString ptn, pattern.split("+"))
		if (objectName() == ptn || getType() == ptn || getSubtype() == ptn)
			return true;
	return false;
}

bool Card::CompareByNumber(const Card*a, const Card*b)
{
	if (a->m_number != b->m_number)
		return a->m_number < b->m_number;
	static Suit new_suits[] = { Spade, Heart, Club, Diamond, NoSuitBlack, NoSuitRed, NoSuit };
	return new_suits[a->getSuit()] < new_suits[b->getSuit()];
}

bool Card::CompareBySuit(const Card*a, const Card*b)
{
	static Suit new_suits[] = { Spade, Heart, Club, Diamond, NoSuitBlack, NoSuitRed, NoSuit };
	Suit suit1 = new_suits[a->getSuit()];
	Suit suit2 = new_suits[b->getSuit()];

	if (suit1 != suit2) return suit1 < suit2;
	return a->m_number < b->m_number;
}

bool Card::CompareByType(const Card*a, const Card*b)
{
	int order1 = a->getTypeId();
	int order2 = b->getTypeId();
	if (order1 != order2)
		return order1 < order2;
	else {
		switch (a->getTypeId()) {
		case TypeBasic: {
			static QStringList basic;
			if (basic.isEmpty()) basic << "slash" << "thunder_slash" << "fire_slash" << "jink" << "peach" << "analeptic";
			foreach (QString object_name, basic) {
				if (a->objectName() == object_name) {
					if (b->objectName() == object_name)
						return CompareBySuit(a, b);
					return true;
				}
				if (b->objectName() == object_name)
					return false;
			}
			return CompareBySuit(a, b);
			break;
		}
		case TypeTrick: {
			if (a->objectName() == b->objectName())
				return CompareBySuit(a, b);
			return a->objectName() < b->objectName();
			break;
		}
		case TypeEquip: {
			const EquipCard*eq_a = qobject_cast<const EquipCard*>(a->getRealCard());
			const EquipCard*eq_b = qobject_cast<const EquipCard*>(b->getRealCard());
			if (eq_a->location() == eq_b->location()) {
				if (eq_a->isKindOf("Weapon")) {
					const Weapon*wep_a = qobject_cast<const Weapon*>(eq_a);
					const Weapon*wep_b = qobject_cast<const Weapon*>(eq_b);
					if (wep_a->getRange() == wep_b->getRange())
						return CompareBySuit(a, b);
					return wep_a->getRange() < wep_b->getRange();
				} else {
					if (a->objectName() == b->objectName())
						return CompareBySuit(a, b);
					return a->objectName() < b->objectName();
				}
			} else
				return eq_a->location() < eq_b->location();
			break;
		}
		default:
			return CompareBySuit(a, b);
		}
	}
}

bool Card::isNDTrick() const
{
	return getTypeId() == TypeTrick && !isKindOf("DelayedTrick");
}

QString Card::getPackage() const
{
	if (parent())
		return parent()->objectName();
	return "";
}

QString Card::getFullName(bool include_suit) const
{
	if (include_suit)
		return QString("%1%2 %3").arg(Sanguosha->translate(getSuitString())).arg(getNumberString()).arg(getName());
	return QString("%1 %2").arg(getNumberString()).arg(getName());
}

QString Card::getLogName() const
{
	QString suit_char, number_string;

	switch (getSuit()) {
	case Spade:
	case Heart:
	case Club:
	case Diamond: {
		suit_char = QString("<img src='image/system/log/%1.png' height=12/>").arg(getSuitString());
		break;
	}
	case NoSuitRed:
	case NoSuitBlack:
	case NoSuit:
		suit_char = Sanguosha->translate(getSuitString());
		break;
	default:
		break;
	}

	int num = getNumber();
	if (num > 0 && num <= 13)
		number_string = getNumberString();

	return QString("%1[%2%3]").arg(getName()).arg(suit_char).arg(number_string);
}

QString Card::getCommonEffectName() const
{
	return "";
}

QString Card::getName() const
{
	if(objectName().isEmpty())
		return Sanguosha->translate(getClassName());
	return Sanguosha->translate(objectName());
}

int Card::nameLength() const
{
	if(isKindOf("Slash")) return 1;
	return getName().length();
}

QString Card::getSkillName(bool removePrefix) const
{
	QString skillName = m_skillName;
	if (skillName.isEmpty() && getTypeId() == TypeSkill) {
		const QString className = QString::fromLatin1(metaObject()->className());
		if (isHegemonyCardClassName(className) && className.endsWith("Card")) {
			// Donor view-as cards often only declare show_skill. Native creation
			// and @H...Card parsing must resolve the same _p general skill.
			skillName = show_skill.isEmpty()
				? className.mid(1, className.size() - 5).toLower() + "_p" : show_skill;
		}
	}
	if (removePrefix && skillName.startsWith(QLatin1Char('_')))
		return skillName.mid(1);
	return skillName;
}

void Card::setSkillName(const QString &name)
{
    this->m_skillName = name;
}

QString Card::showSkill() const
{
    return show_skill;
}

void Card::setShowSkill(const QString &skillName)
{
    show_skill = skillName;
}

bool Card::isGift() const
{
	return getRealCard()->is_gift;
}

void Card::setGift(bool flag)
{
	if (this->is_gift != flag)
		this->is_gift = flag;
}

bool Card::isTransferable() const
{
	return getRealCard()->is_transferable;
}

void Card::setTransferable(bool flag)
{
	if (this->is_transferable != flag)
		this->is_transferable = flag;
}

bool Card::isDamageCard() const
{
	return getRealCard()->damage_card;
}

void Card::setDamageCard(bool flag)
{
	if (this->damage_card != flag)
		this->damage_card = flag;
}

bool Card::isSingleTargetCard() const
{
	return isKindOf("EquipCard") || isKindOf("DelayedTrick")
	|| (isKindOf("SingleTargetTrick") && !isKindOf("Nullification"))
	|| getRealCard()->single_target;
}

void Card::setSingleTargetCard(bool flag)
{
	if (this->single_target != flag)
		this->single_target = flag;
}

bool Card::isZhinangCard() const
{
	foreach (QString name, Sanguosha->getZhinangCards()) {
		if (getClassName().contains(name))
			return true;
	}
	return false;
}

void Card::addCharTag(QString tag)
{
	// Do not access dynamic properties before the Qt application exists during static initialization.
	if (QCoreApplication::instance() == nullptr) {
		qWarning() << "Warning: addCharTag called before QCoreApplication is ready. Tag:" << tag;
		return;
	}
	QStringList CharTag = property("CharTag").toStringList();
	CharTag << tag;
	setProperty("CharTag", CharTag);
}

QString Card::getDescription(const Player *owner) const
{
	QString desc = Sanguosha->translate(":" + objectName());
	const Card *realCard = getRealCard();
	if (getTypeId() != TypeSkill && realCard
		&& isHegemonyCardClassName(QString::fromLatin1(realCard->metaObject()->className()))) {
		// The shared physical name stays canonical while its donor rules text
		// uses an isolated translation key, including when accessed via a wrapper.
		QString key = ":heg_" + objectName();
		if (!Config.EnableHegemony) {
			const QString identityKey = key + "_p";
			const QString identityDescription = Sanguosha->translate(identityKey);
			if (!identityDescription.isEmpty() && identityDescription != identityKey) key = identityKey;
		}
		const QString originalDescription = Sanguosha->translate(key);
		if (!originalDescription.isEmpty() && originalDescription != key)
			desc = originalDescription;
	}
	QString schar = property("YingBianEffects").toString();
	if(!schar.isEmpty())
		desc.append(QString("<br/><font color=red><b>%1</b></font>").arg(Sanguosha->translate(":" + schar)));
	foreach (QString t, property("CharTag").toStringList())
		desc.append(QString("<br/><font color=red><b>%1</b></font>").arg(Sanguosha->translate(":" + t)));
	if (m_id>0&&Sanguosha->getEngineCard(m_id)->objectName().contains("_zhizhe_"))
		desc.append("<br/><br/>").append(Sanguosha->translate("zhizhe_card"));
	if (desc.startsWith("[NoAutoRep]"))
		desc = desc.mid(11);
	else {
		if (Config.value("AutoSkillTypeColorReplacement").toBool()) {
			QMap<QString, QString> color_map = Sanguosha->getSkillTypeColorMap();
			foreach (QString skill_type, color_map.keys()) {
				schar = Sanguosha->translate(skill_type);
				if(desc.contains(schar))
				desc.replace(schar, QString("<font color=%1><b>%2</b></font>").arg(color_map[skill_type]).arg(schar));
			}
		}
		if (Config.value("AutoSuitReplacement").toBool()) {
			for (int i = 0; i < 4; i++) {
				QString suit = Card::Suit2String((Card::Suit)i);
				schar = Sanguosha->translate(suit + "_char");
				QString red_char = schar;
				if (i > 1){
					red_char = QString("<font color=red>%1</font>").arg(schar);
					desc.replace(schar, red_char);
				}
				desc.replace(Sanguosha->translate(suit), red_char);
			}
		}
	}
	desc.replace("\n", "<br/>");

	if (owner) {
		QHash<QString, QString> swap = owner->getCardDescriptionSwap(objectName());
		foreach (QString key, swap.keys())
			desc.replace(key, swap[key]);
	}

	if(Config.EnableCardDescription)
		return QString("<b>【%1】</b> %2 %3").arg(getName()).arg(getClassName()).arg(desc);
	return QString("<b>【%1】</b> %2").arg(getName()).arg(desc);
}

QString Card::toString(bool hidden) const
{
	Q_UNUSED(hidden);
	if (isVirtualCard())
		return QString("%1:%2[%3:%4]=%5").arg(objectName()).arg(m_skillName)
		.arg(getSuitString()).arg(getNumberString()).arg(subcardString());
	return QString::number(m_id);
}

QString Card::subcardString() const
{
	if (subcards.isEmpty())
		return ".";

	QStringList str;
	foreach(int id, subcards)
		str << QString::number(id);

	return str.join("+");
}

void Card::addSubcards(const QList<const Card*> &cards)
{
	foreach(const Card*card, cards)
		subcards << card->getEffectiveId();
}

void Card::addSubcards(const QList<int> &subcards_list)
{
	subcards << subcards_list;
}

int Card::subcardsLength() const
{
	return subcards.length();
}

bool Card::isVirtualCard(bool include_filter) const
{
	return m_id < 0 || (include_filter && Sanguosha->getWrappedCard(m_id)->isModified());
}

const Card*Card::Parse(const QString &str)
{
	static QMap<QString, Card::Suit> suit_map;
	if (suit_map.isEmpty()) {
		suit_map.insert("spade", Spade);
		suit_map.insert("club", Club);
		suit_map.insert("heart", Heart);
		suit_map.insert("diamond", Diamond);
		suit_map.insert("no_suit_red", NoSuitRed);
		suit_map.insert("no_suit_black", NoSuitBlack);
		//suit_map.insert("no_suit", NoSuit);
		//suit_map.insert("to_be_decided", SuitToBeDecided);
	}
	QString copy = str;
	if (str.contains("->")) copy = copy.split("->").first();
	if (str.startsWith("@")) {// skill card
		static const QRegularExpression pattern("^@(\\w+)=([^:]+)(:.+)?$");
		static const QRegularExpression ex_pattern("^@(\\w*)\\[(\\w+):(.+)\\]=([^:]+)(:.+)?$");
		QString card_name, card_suit, card_number;
		QString subcard_str, user_string;
		QRegularExpressionMatch match = pattern.match(copy);
		if (match.hasMatch()) {
			card_name = match.captured(1);
			subcard_str = match.captured(2);
			user_string = match.captured(3);
		} else {
			match = ex_pattern.match(copy);
			if (!match.hasMatch())
				return nullptr;
			card_name = match.captured(1);
			card_suit = match.captured(2);
			card_number = match.captured(3);
			subcard_str = match.captured(4);
			user_string = match.captured(5);
		}
		SkillCard*card = Sanguosha->cloneSkillCard(card_name);
		if (card){
			// skill name
			// @todo: This is extremely dirty and would cause endless troubles.
			if (card->getSkillName().isEmpty()) card->setSkillName(card_name.remove("Card").toLower());
			if (card_suit!="") card->setSuit(suit_map.value(card_suit, NoSuit));
			if (subcard_str!=".") card->addSubcards(ListS2I(subcard_str.split("+")));
			if (card_number!="") {
				if (card_number == "A") card->setNumber(1);
				else if (card_number == "J") card->setNumber(11);
				else if (card_number == "Q") card->setNumber(12);
				else if (card_number == "K") card->setNumber(13);
				else card->setNumber(card_number.toInt());
			}
			if (user_string!="") {
				user_string.remove(0, 1);
				card->setUserString(user_string);
			}
			if (qobject_cast<ShowDistanceCard *>(card)) {
				// A shared wire card must retain its distance skill, not its class name.
				const QString name = card->getUserString();
				if (!dynamic_cast<const DistanceSkillV2 *>(Sanguosha->getSkill(name))) {
					delete card;
					return nullptr;
				}
				card->setSkillName(name);
			}
			card->deleteLater();
			return card;
		}
	} else if (str.startsWith("$")) {
		DummyCard*dummy = new DummyCard(ListS2I(copy.mid(1).split("+")));
		dummy->deleteLater();
		return dummy;
	} else if (str.startsWith("#")) {
		LuaSkillCard *new_card = LuaSkillCard::Parse(copy);
		if (new_card)
			new_card->deleteLater();
		return new_card;
	} else if (str.contains("=")) {
		static const QRegularExpression pattern("^(\\w+):(\\w*)\\[(\\w+):(.+)\\]=(.+)$");
		QRegularExpressionMatch match = pattern.match(copy);
		if (match.hasMatch()){
			QStringList subcard_ids;
			QString card_name = match.captured(1);
			QString m_skillName = match.captured(2);
			QString suit_string = match.captured(3);
			QString number_string = match.captured(4);
			if (match.captured(5) != ".") subcard_ids = match.captured(5).split("+");
			int number = 0;
			if (number_string == "A") number = 1;
			else if (number_string == "J") number = 11;
			else if (number_string == "Q") number = 12;
			else if (number_string == "K") number = 13;
			else number = number_string.toInt();
			Card*card = Sanguosha->cloneCard(card_name, suit_map.value(suit_string, NoSuit), number);
			if (card){
				card->addSubcards(ListS2I(subcard_ids));
				card->setSkillName(m_skillName);
				card->deleteLater();
				return card;
			}
		}
	} else if(copy != "."){
		bool ok = false;
		int card_id = copy.toInt(&ok);
		if (ok) return Sanguosha->getCard(card_id);//->getRealCard();
	}
	return nullptr;
}

Card*Card::Clone(const Card*card)
{
	Card*card_obj = nullptr;
	if (card->inherits("LuaBasicCard")) card_obj = qobject_cast<const LuaBasicCard*>(card)->clone();
	else if (card->inherits("LuaTrickCard")) card_obj = qobject_cast<const LuaTrickCard*>(card)->clone();
	else if (card->inherits("LuaWeapon")) card_obj = qobject_cast<const LuaWeapon*>(card)->clone();
	else if (card->inherits("LuaArmor")) card_obj = qobject_cast<const LuaArmor*>(card)->clone();
	else if (card->inherits("LuaOffensiveHorse")) card_obj = qobject_cast<const LuaOffensiveHorse*>(card)->clone();
	else if (card->inherits("LuaDefensiveHorse")) card_obj = qobject_cast<const LuaDefensiveHorse*>(card)->clone();
	else if (card->inherits("LuaTreasure")) card_obj = qobject_cast<const LuaTreasure*>(card)->clone();
	else card_obj = qobject_cast<Card*>(card->metaObject()->newInstance(Q_ARG(Card::Suit, card->getSuit()), Q_ARG(int, card->getNumber())));
	if (card_obj) {
		card_obj->setObjectName(card->objectName());
		card_obj->setId(card->getId());
        // Transfer is physical card metadata and must survive RoomState cloning.
        card_obj->setTransferable(card->isTransferable());
		card_obj->setSkillName(card->getSkillName(false));
		card_obj->setSkillInstanceId(card->getSkillInstanceId());
	}
	return card_obj;
}

bool Card::targetFixed() const
{
	return target_fixed;
}

bool Card::targetsFeasible(const QList<const Player*> &targets, const Player*) const
{
	return target_fixed || !targets.isEmpty();
}

bool Card::targetFilter(const QList<const Player*> &targets, const Player*to_select, const Player*Self) const
{
	return targets.isEmpty() && (target_fixed || to_select != Self)
		&& !Self->isProhibited(to_select, this, targets);
}

bool Card::targetFilter(const QList<const Player*> &targets, const Player*to_select, const Player*Self, int &maxVotes) const
{
	bool canSelect = targetFilter(targets, to_select, Self);
	maxVotes = canSelect ? 1 : 0;
	return canSelect;
}

// cardIgnoreLegality: the first target of the user's non-skill card ignores legality and may be
// any character (cardIgnoreLegality:adjacent: a neighbour). A target-fixed card takes only that
// target; any other card picks its further targets by its own rules.
static bool ignoresLegality(const Card *card, const Player *user)
{
	return user && card->getTypeId() != Card::TypeSkill
		&& (user->hasFlag("cardIgnoreLegality") || user->hasFlag("cardIgnoreLegality:adjacent"));
}

bool Card::targetFixedFor(const Player *user) const
{
	return !ignoresLegality(this, user) && targetFixed();
}

bool Card::targetsFeasibleFor(const QList<const Player*> &targets, const Player *user) const
{
	if (ignoresLegality(this, user) && (targets.isEmpty() || targetFixed()))
		return targets.length() == 1;
	return targetsFeasible(targets, user);
}

bool Card::targetFilterFor(const QList<const Player*> &targets, const Player *to_select, const Player *user, int &maxVotes) const
{
	if (ignoresLegality(this, user) && (targets.isEmpty() || targetFixed())) {
		const bool canSelect = targets.isEmpty() && to_select->isAlive()
			&& (user->hasFlag("cardIgnoreLegality") || to_select->isAdjacentTo(user));
		maxVotes = canSelect ? 1 : 0;
		return canSelect;
	}
	return targetFilter(targets, to_select, user, maxVotes);
}

void Card::doPreAction(Room*, const CardUseStruct &) const
{
}

void Card::extraCost(Room *room, const CardUseStruct &use) const
{
    // Donor skill costs leave the owner before revealing the selected general.
    // Only imported throwing cards use this staging; identity cards keep their
    // existing atomic discard and Rende/Zhijian own their transfer costs.
    if (!Config.EnableHegemony || getTypeId() != TypeSkill || !willThrow()
        || subcardsLength() == 0
        || !isHegemonyCardClassName(QString::fromLatin1(getRealCard()->metaObject()->className())))
        return;
    CardMoveReason reason(CardMoveReason::S_REASON_THROW, use.from->objectName(),
                          QString(), getSkillName(), QString());
    room->moveCardTo(this, use.from, nullptr, Player::PlaceTable, reason, true);
}

void Card::prepareUseTargets(Room *, CardUseStruct &) const
{
}

QStringList Card::checkTargetModSkillShow(const CardUseStruct &use) const
{
    QStringList needed;
    if (!use.from || !use.card)
        return needed;
    // Reuse the existing precise-source reveal gate for shared card classes.
    for (const TargetModSkill *skill : Sanguosha->getTargetModSkills()) {
        if (!skill->requiresShowForUse(use))
            continue;
        const Skill *main = Sanguosha->getMainSkill(skill->objectName());
        const QString name = main ? main->objectName() : skill->objectName();
        if (!needed.contains(name))
            needed << name;
    }
    return needed;
}

void Card::finishCardUse(Room *room, CardUseStruct &use)
{
    if (use.cardFinished)
        return;
    const bool effectSkipped = use.skipSkillEffect;
    use.cardFinished = true;
    QVariant data = QVariant::fromValue(use);
    try {
        room->getThread()->trigger(CardFinished, room, use.from, data);
    } catch (...) {
        use = data.value<CardUseStruct>();
        use.cardFinished = true;
        use.skipSkillEffect = use.skipSkillEffect || effectSkipped;
        throw;
    }
    use = data.value<CardUseStruct>();
    use.cardFinished = true;
    use.skipSkillEffect = use.skipSkillEffect || effectSkipped;
}

static bool showRequiredTargetModSkills(Room *room, const CardUseStruct &use)
{
    if (!Config.EnableHegemony || !use.from)
        return true;

    // Freeze concrete instances before prompting: reveal callbacks must not
    // silently redirect a paid use to a newly acquired same-named skill.
    const QList<SkillInstance> instances = use.from->getSkillInstances();
    QList<SkillInstanceRef> shown;
    for (;;) {
        const QStringList needed = use.card->checkTargetModSkillShow(use);
        if (needed.isEmpty())
            return room->showRequiredTargetModSkillsV2(use);
        QMap<QString, SkillInstanceRef> choices;
        foreach (const SkillInstance &instance, instances) {
            if (!needed.contains(instance.skillName) || choices.contains(instance.skillName))
                continue;
            const SkillInstanceRef ref(use.from->objectName(), instance.key());
            if (shown.contains(ref) || !room->canShowGeneralForSkill(ref))
                continue;
            const SkillInstanceRef root = room->resolveSkillInstanceRootRef(ref);
            ServerPlayer *owner = root.isValid()
                ? room->findPlayerByObjectName(root.ownerObjectName, true) : nullptr;
            const SkillInstance *source = owner
                ? owner->findSkillInstance(root.key.skillName, root.key.instanceID) : nullptr;
            if (!source || source->source != SourceInnate
                || (source->bindHead != 1 && source->bindHead != 2)
                || (source->bindHead == 1 ? owner->hasShownGeneral() : owner->hasShownGeneral2()))
                continue;
            choices.insert(instance.skillName, ref);
        }
        if (choices.isEmpty())
            return false;
        const QStringList names = choices.keys();
        const QString choice = names.size() == 1 ? names.first()
            : room->askForChoice(use.from, "tarmod_show", names.join("+"), QVariant::fromValue(use));
        if (!choices.contains(choice))
            return false;
        const SkillInstanceRef ref = choices.value(choice);
        shown << ref;
        if (!room->showGeneralForSkill(ref) || !use.from->isAlive())
            return false;
    }
}

void Card::onUse(Room*room, CardUseStruct &card_use) const
{
    onUseWithLogTargets(room, card_use, nullptr);
}

void Card::sendUseLog(Room *room, const CardUseStruct &use,
                      const QList<ServerPlayer *> *logTargets)
{
	LogMessage log;
	log.from = use.from;
	// A V2 action may already have consumed its effect targets. Its public
	// use still names the accepted recipients without restoring those effects.
	const QList<ServerPlayer *> &displayTargets = logTargets ? *logTargets : use.to;
	if (!use.card->targetFixed()||displayTargets.length()>1||!displayTargets.contains(use.from))
		log.to = displayTargets;
	log.type = "#UseCard";
	foreach (const Card*c, use.card->change_cards) {
		if(c->isVirtualCard(true)){
			log.card_str = c->toString(c->getTypeId()<1&&!c->willThrow());
			room->sendLog(log);
		}
	}
	log.card_str = use.card->toString(use.card->getTypeId()<1&&!use.card->willThrow());
	// The generic V2 proxy's wire class cannot identify its owning skill.
	// Carry the authoritative name separately for every log presentation.
	if (qobject_cast<const ActiveSkillCard *>(use.card->getRealCard()))
		log.arg = use.card->getSkillName();
	room->sendLog(log);
}

void Card::onUseWithLogTargets(Room *room, CardUseStruct &card_use,
                              const QList<ServerPlayer *> *logTargets) const
{
	const bool deferredHegemonyCost = Config.EnableHegemony
		&& card_use.activationRef.isValid() && card_use.card->isVirtualCard()
		&& !card_use.isAcceptedSkillEffectCard() && card_use.card->needsDeferredHegemonyReveal();
	// Ordinary cards retain target construction before PreCardUsed. A paid
	// conversion may need its revealed allegiance before constructing targets.
	if (!deferredHegemonyCost)
		prepareUseTargets(room, card_use);
	room->sortByActionOrder(card_use.to);

	if (room->getMode() == "06_3v3" && (card_use.card->isKindOf("AOE") || card_use.card->isKindOf("GlobalEffect")))
		room->reverseFor3v3(card_use.card, card_use.from, card_use.to);

	QVariant data = QVariant::fromValue(card_use);
	room->getThread()->trigger(PreCardUsed, room, card_use.from, data);
	card_use = data.value<CardUseStruct>();

	if (!deferredHegemonyCost) sendUseLog(room, card_use, logTargets);

	const bool originalThrowCost = Config.EnableHegemony
		&& card_use.card->getTypeId() == TypeSkill && card_use.card->willThrow()
		&& !card_use.bypass_cost
		&& isHegemonyCardClassName(QString::fromLatin1(card_use.card->getRealCard()->metaObject()->className()));
	const auto discardPaidCost = [&]() {
		if (!originalThrowCost && !deferredHegemonyCost) return;
		const QList<int> ids = room->getCardIdsOnTable(card_use.card);
		if (ids.isEmpty()) return;
		CardMoveReason reason(CardMoveReason::S_REASON_THROW, card_use.from->objectName(),
		                      QString(), card_use.card->getSkillName(), QString());
		room->moveCardsAtomic(CardsMoveStruct(ids, card_use.from, nullptr,
		    Player::PlaceTable, Player::DiscardPile, reason), true);
	};
	if (card_use.card->getTypeId() == TypeSkill && !card_use.bypass_cost)
		card_use.card->extraCost(room, card_use);
	if (Config.EnableHegemony && card_use.card->getTypeId() == TypeSkill
		&& isHegemonyCardClassName(QString::fromLatin1(card_use.card->getRealCard()->metaObject()->className()))) {
		const SkillInstanceRef ref = card_use.activationRef;
		ServerPlayer *owner = ref.isValid()
			? room->findPlayerByObjectName(ref.ownerObjectName, true) : nullptr;
		// Cunsi deliberately removes its own source as cost. Keep its remaining
		// effect, but never replace that vanished source with another instance.
		if (owner && owner->hasSkillInstance(ref.key.skillName, ref.key.instanceID)
			&& !room->showGeneralForSkill(ref)) {
			card_use.skipSkillEffect = true;
			discardPaidCost();
			finishCardUse(room, card_use);
			return;
		}
	}
	if (!showRequiredTargetModSkills(room, card_use)) {
		card_use.skipSkillEffect = true;
		discardPaidCost();
		finishCardUse(room, card_use);
		return;
	}
	CardMoveReason reason(CardMoveReason::S_REASON_USE, card_use.from->objectName(), card_use.card->getSkillName(), "");
	if (card_use.to.size()==1&&card_use.to.first()!=card_use.from) reason.m_targetId = card_use.to.first()->objectName();
	if (card_use.card->subcardsLength()>0){
		reason.m_useStruct = card_use;
		reason.m_extraData = QVariant::fromValue(card_use.card);
		if (card_use.card->getTypeId()!=TypeSkill) {
			room->moveCardsAtomic(CardsMoveStruct(card_use.card->getSubcards(), nullptr, Player::PlaceTable, reason), true);
		} else if (card_use.card->willThrow() && !card_use.bypass_cost){
			reason.m_reason = CardMoveReason::S_REASON_THROW;
			if (originalThrowCost)
				discardPaidCost();
			else
				room->moveCardsAtomic(CardsMoveStruct(card_use.card->getSubcards(), nullptr, Player::DiscardPile, reason), true);
		}
	}

	if (deferredHegemonyCost) {
		const bool revealed = card_use.from && card_use.from->isAlive()
			&& room->canShowGeneralForSkill(card_use.activationRef)
			&& room->showGeneralForSkill(card_use.activationRef);
		ServerPlayer *owner = room->findPlayerByObjectName(card_use.activationRef.ownerObjectName, true);
		// GeneralShown callbacks can invalidate the admitted source after payment.
		if (!revealed || !card_use.from->isAlive() || !owner || !owner->hasSkillInstance(
			card_use.activationRef.key.skillName, card_use.activationRef.key.instanceID)) {
			card_use.skipSkillEffect = true;
			discardPaidCost();
			finishCardUse(room, card_use);
			return;
		}
		prepareUseTargets(room, card_use);
		room->sortByActionOrder(card_use.to);
		sendUseLog(room, card_use, logTargets);
	}

	data = QVariant::fromValue(card_use);
	room->getThread()->trigger(CardUsed, room, card_use.from, data);
	card_use = data.value<CardUseStruct>();

	QList<int> used_cards = card_use.card->getSubcards();
	if (used_cards.length()>0&&reason.m_reason!=CardMoveReason::S_REASON_THROW){
		foreach (int id, used_cards) {
			if (room->getCardPlace(id)!=Player::PlaceTable)
				used_cards.removeAll(id);
		}
		reason.m_useStruct = card_use;
		reason.m_extraData = QVariant::fromValue(card_use.card);
		room->moveCardsAtomic(CardsMoveStruct(used_cards, card_use.from, nullptr, Player::PlaceTable, Player::DiscardPile, reason), true);
	}
	finishCardUse(room, card_use);
}

void Card::use(Room*room, ServerPlayer*source, QList<ServerPlayer*> &targets) const
{
	CardUseStruct cardUse = room->getTag("UseHistory"+toString()).value<CardUseStruct>();
	foreach (ServerPlayer*target, targets) {
		CardEffectStruct effect;
        effect.setSkillUseContext(cardUse);
		effect.nullified = cardUse.nullified_list.contains("_ALL_TARGETS")
			||cardUse.nullified_list.contains(target->objectName());
		if (effect.nullified){
			room->setEmotion(target,"skill_nullify");
			continue;
		}
		effect.no_respond = cardUse.no_respond_list.contains("_ALL_TARGETS")
			||cardUse.no_respond_list.contains(target->objectName());
		effect.no_offset = cardUse.no_offset_list.contains("_ALL_TARGETS")
			||cardUse.no_offset_list.contains(target->objectName());
		effect.multiple = targets.length() > 1;
		effect.from = source;
		effect.to = target;
		effect.card = this;
		room->cardEffect(effect);
	}
}

void Card::onEffect(CardEffectStruct &) const
{
}

bool Card::isCancelable(const CardEffectStruct &) const
{
	return false;
}

void Card::addSubcard(int card_id)
{
	if (card_id < 0)
		qWarning("%s", qPrintable(tr("Subcard must not be virtual card!")));
	else
		subcards << card_id;
}

void Card::addSubcard(const Card*card)
{
	if (card->isVirtualCard())
		addSubcards(card->getSubcards());
	else
		addSubcard(card->getId());
}

QList<int> Card::getSubcards() const
{
	return subcards;
}

void Card::clearSubcards()
{
	subcards.clear();
}

bool Card::isAvailable(const Player*player) const
{
	return (can_recast&&!player->isCardLimited(this,MethodRecast))||!player->isCardLimited(this,handling_method);
}

const Card*Card::validate(CardUseStruct &) const
{
	return this;
}

const Card*Card::validateInResponse(ServerPlayer*) const
{
	return this;
}

bool Card::isMute() const
{
	return mute;
}

void Card::setMute(bool flag)
{
	if (mute != flag)
		this->mute = flag;
}

bool Card::willThrow() const
{
	return will_throw;
}

bool Card::canRecast() const
{
	return can_recast;
}

void Card::setCanRecast(bool can)
{
	can_recast = can;
}

bool Card::hasPreAction() const
{
	return has_preact;
}

Card::HandlingMethod Card::getHandlingMethod() const
{
	return handling_method;
}

void Card::addMark(const QString &mark, int add_num) const
{
	setMark(mark, getMark(mark)+add_num);
}

void Card::removeMark(const QString &mark, int remove_num) const
{
	setMark(mark, qMax(getMark(mark)-remove_num, 0));
}

void Card::setMark(const QString &mark, int value) const
{
	QString m = "cardMark:"+mark+":";
	foreach (QString flag, flags) {
		if (flag.contains(m)){
			flags.removeAll(flag);
			if(value==0) return;
			QStringList ms = flag.split(":");
			ms.takeLast();
			ms << QString::number(value);
			flags << ms.join(":");
			return;
		}
	}
	flags << m+QString::number(value);
}

int Card::getMark(const QString &mark) const
{
	QString m = "cardMark:"+mark+":";
	foreach (QString flag, flags) {
		if (flag.contains(m))
			return flag.split(":").last().toInt();
	}
	return 0;
}

QStringList Card::getMarkNames() const
{
	QStringList ms;
	foreach (QString flag, flags) {
		if (flag.contains("cardMark:"))
			ms << flag.split(":")[1];
	}
	return ms;
}

void Card::addChange(const Card*card)
{
	if (!card)
		return;
	if (globalCardLifetimeManager().addChangeEdge(this, card))
		change_cards << card;
}

QStringList Card::getSkillNames(bool removePrefix) const
{
	QStringList names;
	foreach (const Card*c, change_cards)
		names << c->getSkillName(removePrefix);
	names << getSkillName(removePrefix);
	return names;
}

bool Card::hasSkillName(const QString &name) const
{
    // Same direct change chain and prefix handling as getSkillNames().
    for (const Card *card : std::as_const(change_cards))
        if (card->getSkillName() == name) return true;
    return getSkillName() == name;
}

void Card::setFlags(const QString &flag) const
{
	if(flag == ".") flags.clear();
	else{
		if(flag.startsWith("-")){
			flags.removeAll(flag.mid(1));
		} else if(!flags.contains(flag))
			flags << flag;
	}
}

bool Card::isLinkedCard() const
{
    return !isVirtualCard() && hasFlag(QStringLiteral("link_card"));
}

bool Card::hasFlag(const QString &flag) const
{
	return flags.contains(flag);
}

void Card::clearFlags() const
{
	flags.clear();
}

QStringList Card::getTips(bool split) const
{
	QStringList tips;
	foreach (QString flag, flags) {
		if (flag.contains("cardTip:")){
			flag = flag.split(":").last();
			if(split){
				if (flag.endsWith("Clear"))
					flag = flag.split("-").first();
				else if (flag.endsWith("_lun"))
					flag.remove("_lun");
			}
			tips << flag;
		}
	}
	return tips;
}

bool Card::hasTip(const QString &tip, bool split) const
{
	return getTips(split).contains(tip);
}

void Card::setTag(const QString &key, const QVariant &data) const
{
	Card *tagged = nullptr;
	if (data.canConvert<CardTagOwner>())
		tagged = data.value<CardTagOwner>().card;
	const char *typeName = QMetaType::typeName(data.userType());
	if (!tagged && typeName && (std::strcmp(typeName, "Card*") == 0 ||
		std::strcmp(typeName, "const Card*") == 0))
		tagged = data.value<Card *>();
	globalCardLifetimeManager().releaseTag(this, key.toUtf8());
	if (tagged)
		globalCardLifetimeManager().bindTag(this, key.toUtf8(), tagged);
	tag[key] = data;
}

QVariant Card::getTag(const QString &key, const QVariant &defaultValue) const
{
	return tag.value(key, defaultValue);
}

void Card::removeTag(const QString &key) const
{
	globalCardLifetimeManager().releaseTag(this, key.toUtf8());
	tag.remove(key);
}

bool Card::sameNameWith(const Card*card, bool different_slash) const
{
	if (!different_slash && isKindOf("Slash"))
		return card->isKindOf("Slash");
	return objectName() == card->objectName();
}

bool Card::sameNameWith(const QString &card_name, bool different_slash) const
{
	if (!different_slash && isKindOf("Slash"))
		return card_name.endsWith("slash");
	return objectName() == card_name;
}

bool Card::setProperty(const char* name, const QVariant& value) {
	return ThreadSafeHelper::setProperty(this, name, value);
}

// --------- Skill card ------------------

SkillCard::SkillCard() : Card(NoSuit, 0), m_skillOwner(nullptr)
{
	handling_method = MethodDiscard;
}

ShowDistanceCard::ShowDistanceCard()
{
    // Named products receive V2 conversion tickets instead of bare-proxy treatment.
    setObjectName("show_distance");
    mute = true;
    target_fixed = true;
    will_throw = false;
    handling_method = Card::MethodNone;
}

const Card *ShowDistanceCard::validate(CardUseStruct &use) const
{
    if (!use.from || !use.from->getRoom()) return nullptr;
    Room *room = use.from->getRoom();
    const auto *entry = dynamic_cast<const ShowDistanceSkill *>(
        Sanguosha->getViewAsSkill(use.activationRef.key.skillName));
    ActiveSkillRequest request;
    request.initiator = use.from;
    request.activationRef = use.activationRef;
    request.reason = room->getRoomState()->getCurrentCardUseReason();
    request.setCardSelection(this);
    for (const ServerPlayer *target : use.to) {
        if (!target) return nullptr;
        request.selectedTargetNames << target->objectName();
    }
    if (entry && entry->canActivateRequest(request)) room->showGeneralForSkill(request.activationRef);
    // Reveal only: no history, CardUsed or activation audio, as in the donor.
    return nullptr;
}

ActiveSkillCard::ActiveSkillCard()
    : SkillCard(), m_activeSkill(nullptr)
{
    will_throw = false;
}

static const ViewAsSkillV2 *resolveActiveSkillCardSkill(const ActiveSkillCard *card)
{
    if (!card) return nullptr;
    if (card->getActiveSkill()) return card->getActiveSkill();
    if (!Sanguosha) return nullptr;

    return dynamic_cast<const ViewAsSkillV2 *>(
        Sanguosha->getViewAsSkill(card->getActivationSkillName()));
}

static ActiveSkillRequest buildActiveSkillCardRequest(const ActiveSkillCard *card,
    const Player *initiator, const QList<const Player *> &selectedTargets)
{
    ActiveSkillRequest request;
    request.reason = Sanguosha ? Sanguosha->getCurrentCardUseReason()
                               : CardUseStruct::CARD_USE_REASON_UNKNOWN;
    request.pattern = Sanguosha ? Sanguosha->getCurrentCardUsePattern() : QString();
    request.initiator = initiator;
    if (card) {
        if (initiator) {
            request.activationRef = SkillInstanceRef(initiator->objectName(),
                SkillInstanceKey(card->getActivationSkillName(),
                    card->getActivationSkillInstanceId()));
        }
        request.selectedCardIds = card->getSubcards();
        foreach (const Player *target, selectedTargets) {
            if (target) request.selectedTargetNames << target->objectName();
        }
        request.userString = card->getUserString();
    }
    return request;
}

bool ActiveSkillCard::targetFixed() const
{
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    return activeSkill && activeSkill->targetMode() == ViewAsSkillV2::NoTarget;
}

bool ActiveSkillCard::targetFilter(const QList<const Player *> &targets, const Player *to_select,
                                   const Player *Self) const
{
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    if (!activeSkill || activeSkill->targetMode() != ViewAsSkillV2::SelectTargets
        || !to_select || !Self)
        return false;

    const ActiveSkillRequest request = buildActiveSkillCardRequest(this, Self, targets);
    return activeSkill->canSelectTarget(request, targets, to_select);
}

bool ActiveSkillCard::targetsFeasible(const QList<const Player *> &targets, const Player *Self) const
{
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    if (!activeSkill) return true;
    if (activeSkill->targetMode() == ViewAsSkillV2::NoTarget)
        return targets.isEmpty();
    if (!Self) return false;

    const ActiveSkillRequest request = buildActiveSkillCardRequest(this, Self, targets);
    return activeSkill->targetsFeasible(request, targets);
}

void ActiveSkillCard::onUse(Room *room, CardUseStruct &card_use) const
{
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    QList<ServerPlayer *> logTargets;
    bool targetsHandled = false;
    // The callback may apply manual effects before CardUsed can honor this flag.
    if (activeSkill && card_use.skillExecutionID > 0 && !card_use.skipSkillEffect) {
        logTargets = card_use.to;
        room->sortByActionOrder(logTargets);
        SkillContext context = room->getSkillExecutionContext(card_use.skillExecutionID);
        ServerPlayer *acceptedInvoker = context.invoker;
        context.updated_targets.clear();
        Room::AiSkillContextScope aiContext(*room, context);
        if (activeSkill->effect(context) == ViewAsSkillV2::FinishSkill || context.manual_effect) {
            card_use.to.clear();
            targetsHandled = true;
        } else if (!context.updated_targets.isEmpty()) {
            // As for ordinary conversions, effect() may name the recipients it dispatches to.
            card_use.to = context.updated_targets;
            room->sortByActionOrder(card_use.to);
            context.targets = card_use.to;
        }
        restoreSkillExecutionIdentity(room, card_use.skillExecutionID, context, acceptedInvoker);
        room->setSkillExecutionContext(card_use.skillExecutionID, context);
    }
    if (targetsHandled)
        onUseWithLogTargets(room, card_use, &logTargets);
    else
        SkillCard::onUse(room, card_use);
}

void ActiveSkillCard::use(Room *room, ServerPlayer *source, QList<ServerPlayer *> &targets) const
{
    SkillCard::use(room, source, targets);
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    if (!activeSkill || activeSkill->targetEffectMode() != ViewAsSkillV2::WholeTargetGroup)
        return;

    SkillContext context = room->getSkillExecutionContext(room->getTag("UseHistory" + toString())
        .value<CardUseStruct>().skillExecutionID);
    ServerPlayer *acceptedInvoker = context.invoker;
    // onUse sorted targets by action order; the group keeps the accepted
    // selection order, with targets added after acceptance appended.
    QList<ServerPlayer *> remaining = targets;
    QList<ServerPlayer *> ordered;
    foreach (ServerPlayer *target, context.targets) {
        if (remaining.removeOne(target)) ordered << target;
    }
    ordered << remaining;
    QList<ServerPlayer *> effectiveTargets;
    foreach (ServerPlayer *target, ordered) {
        if (target && target->isAlive()) effectiveTargets << target;
    }
    if (!effectiveTargets.isEmpty()) {
        Room::AiSkillContextScope aiContext(*room, context);
        activeSkill->effectOnTargetGroup(context, effectiveTargets);
    }
    restoreSkillExecutionIdentity(room, context.executionID, context, acceptedInvoker);
    room->setSkillExecutionContext(context.executionID, context);
}

void ActiveSkillCard::onEffect(CardEffectStruct &effect) const
{
    const ViewAsSkillV2 *activeSkill = resolveActiveSkillCardSkill(this);
    if (!activeSkill || effect.skillExecutionID <= 0 || !effect.to) return;
    Room *room = effect.to->getRoom();
    if (!room) return;
    SkillContext context = room->getSkillExecutionContext(effect.skillExecutionID);
    ServerPlayer *acceptedInvoker = context.invoker;
    Room::AiSkillContextScope aiContext(*room, context);
    if (activeSkill->targetEffectMode() == ViewAsSkillV2::EachTarget
        && activeSkill->effectOnTarget(context, effect.to) == ViewAsSkillV2::FinishSkill)
        context.is_canceled = true;
    restoreSkillExecutionIdentity(room, effect.skillExecutionID, context, acceptedInvoker);
    room->setSkillExecutionContext(effect.skillExecutionID, context);
}

void SkillCard::setUserString(const QString &user_string)
{
	this->user_string = user_string;
}

QString SkillCard::getUserString() const
{
	return user_string;
}

QString SkillCard::getType() const
{
	return "skill_card";
}

QString SkillCard::getSubtype() const
{
	return "skill_card";
}

Card::CardType SkillCard::getTypeId() const
{
	return TypeSkill;
}

QString SkillCard::toString(bool hidden) const
{
	QString str;
	if (hidden) str = QString("@%1[no_suit:0]=.").arg(metaObject()->className());
	else str = QString("@%1[%2:%3]=%4").arg(metaObject()->className()).arg(getSuitString()).arg(getNumberString()).arg(subcardString());

	if (hidden||user_string.isEmpty()) return str;

	return QString("%1:%2").arg(str).arg(user_string);
}

// ---------- Dummy card -------------------

DummyCard::DummyCard(const QList<int> &subcards)
 : SkillCard()
{
	target_fixed = true;
	handling_method = MethodNone;
	this->subcards = subcards;
	setObjectName("dummy");
}

QString DummyCard::getType() const
{
	return "dummy_card";
}

QString DummyCard::getSubtype() const
{
	return getType();
}

QString DummyCard::toString(bool) const
{
	return "$" + subcardString();
}

void DummyCard::onUse(Room*, CardUseStruct &) const
{
}

ArraySummonCard::ArraySummonCard(const QString &name)
{
    setObjectName(name);
    m_skillName = name;
    mute = true;
    target_fixed = true;
    handling_method = Card::MethodNone;
}

const Card *ArraySummonCard::validate(CardUseStruct &card_use) const
{
    if (!card_use.from)
        return nullptr;
    const TriggerSkill *triggerSkill = Sanguosha->getTriggerSkill(objectName());
    const BattleArraySkill *skill = qobject_cast<const BattleArraySkill *>(triggerSkill);
    if (skill != nullptr) {
        card_use.from->showHiddenSkill(skill->objectName());
        skill->summonFriends(card_use.from);
    }
    return nullptr;
}
