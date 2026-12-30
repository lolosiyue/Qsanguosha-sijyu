#include "player-state-service.h"

#include "ai-decision-coordinator.h"
#include "card-movement-service.h"
#include "event-dispatcher.h"
#include "engine.h"
#include "json.h"
#include "protocol.h"
#include "room.h"
#include "room-notifier.h"
#include "room-runtime.h"
#include "roomthread.h"
#include "serverplayer.h"
#include "settings.h"
#include "skill-runtime-coordinator.h"
#include "standard.h"

#include <QJsonDocument>
#include <QSet>
#include <QThread>

#include <cstring>

using namespace QSanProtocol;

namespace {

// Same expansion as Player::addEquipsNullified, so the client stores the server's exact pattern.
QString equipsNullifiedPattern(const QString &pattern)
{
	QString normalized = pattern;
	for (int fields = pattern.count('|') + 1; fields < 4; ++fields)
		normalized += "|.";
	return normalized;
}

bool isPrivateHegemonyProperty(const char *name)
{
	// Soul identities and marked hand-card IDs remain owner-only in every mode.
	if (std::strcmp(name, "hegemony_kingdom") == 0
		|| std::strcmp(name, "Huashens") == 0
		|| std::strcmp(name, "heg_jiansu_money") == 0
		|| std::strcmp(name, "heg_@liangfan-turn") == 0
		|| std::strcmp(name, "heg_@wenji-turn") == 0
		|| std::strcmp(name, "heg_consolidate_country_cards") == 0)
		return true;
	return Config.EnableHegemony
		&& (std::strcmp(name, "actual_general1") == 0
			|| std::strcmp(name, "actual_general2") == 0
			|| std::strcmp(name, "hegemony_generals") == 0);
}

QString akarinStatusKey(const ServerPlayer *player)
{
	return QStringLiteral("inovation_akarin_status_") + player->objectName();
}

// Pin the exact name list per reader. Membership does not decide which
// role, skill or private pile the recipient is permitted to see.
struct ViewerIndex {
	QStringList snapshot;
	QSet<QString> names;

	bool matches(const QStringList &viewers) const
	{
		return snapshot.size() == viewers.size() && snapshot.constData() == viewers.constData();
	}

	bool contains(const QStringList &viewers, const QString &name)
	{
		if (viewers.size() < 16) return viewers.contains(name);
		if (!matches(viewers)) {
			snapshot = viewers;
			names = QSet<QString>(viewers.cbegin(), viewers.cend());
		}
		return names.contains(name);
	}
};

thread_local ViewerIndex akarinViewers;

}

PlayerStateService::PlayerStateService(Room &room, RoomRuntime &runtime,
	RoomNotifier &notifier, AiDecisionCoordinator &aiDecisions,
	CardMovementService &cardMovement, EventDispatcher &eventDispatcher)
	: m_room(room), m_runtime(runtime), m_notifier(notifier),
	  m_aiDecisions(aiDecisions), m_cardMovement(cardMovement),
	  m_eventDispatcher(eventDispatcher)
{
}

void PlayerStateService::setPlayerFlag(ServerPlayer *player, const QString &flag)
{
	if (flag.startsWith("-") && !player->hasFlag(flag.mid(1)))
		return;
	player->setFlags(flag);
	broadcastProperty(player, "flags", flag);
}

void PlayerStateService::updateAkarinViewer(const QString &key, QStringList viewers, const QString &name, bool add)
{
	const bool indexed = !viewers.isEmpty() && akarinViewers.matches(viewers);
	if (indexed) akarinViewers.snapshot = QStringList();

	// Preserve the pre-notification list if a receiver replaced the live tag.
	// A native QStringList contains no card references.
	auto *stored = m_room.editTagSnapshot(key, viewers);
	auto &next = stored ? *stored : viewers;
	if (add) next.append(name);
	else if (indexed && akarinViewers.names.size() == next.size() && next.constFirst() == name)
		next.removeFirst(); // Normal expiration follows the original viewer order.
	else next.removeAll(name); // Includes duplicate names in externally supplied lists.
	if (indexed) {
		if (add) akarinViewers.names.insert(name);
		else akarinViewers.names.remove(name);
		akarinViewers.snapshot = next;
	}

	if (next.isEmpty()) m_room.removeTag(key);
	else if (stored) m_room.finishTagSet(key, true);
	else m_room.setTag(key, next);
}

void PlayerStateService::akarinPlayer(ServerPlayer *player, ServerPlayer *to)
{
	if (!player) return;

	const QString tagName = akarinStatusKey(player);
	QStringList viewers = m_room.getTag(tagName).toStringList();
	if (to && akarinViewers.contains(viewers, to->objectName())) return;

	m_room.setEmotion(player, QStringLiteral("akarin"));
	LogMessage log;
	log.type = to ? QStringLiteral("$AkarinPlayer")
	              : QStringLiteral("$AkarinPlayerToAll");
	log.from = player;

	QList<ServerPlayer *> recipients;
	QString name;
	if (to) {
		log.to << to;
		recipients << to;
		name = to->objectName();
	} else {
		recipients = m_room.getOtherPlayers(player);
		QSet<QString> seen(viewers.cbegin(), viewers.cend());
		for (ServerPlayer *other : std::as_const(recipients)) {
			if (!other) continue;
			const QString otherName = other->objectName();
			if (seen.contains(otherName)) continue;
			seen.insert(otherName);
			viewers << otherName;
		}
	}
	m_notifier.sendLog(log, to ? recipients : QList<ServerPlayer *>());
	m_notifier.notifyAkarinVisibility(player, true, recipients);
	if (to) updateAkarinViewer(tagName, std::move(viewers), name, true);
	else m_room.setTag(tagName, viewers);
}

void PlayerStateService::removeAkarinEffect(ServerPlayer *player, ServerPlayer *to)
{
	if (!player) return;

	const QString tagName = akarinStatusKey(player);
	QStringList viewers;
	{
		const QVariant stored = m_room.getTag(tagName);
		if (!stored.isValid()) return;
		viewers = stored.toStringList();
	}
	const QString name = to ? to->objectName() : QString();
	if (to && !akarinViewers.contains(viewers, name)) return;

	LogMessage log;
	log.type = to ? QStringLiteral("$RemoveAkarin")
	              : QStringLiteral("$RemoveAkarinToAll");
	log.from = player;
	QList<ServerPlayer *> recipients;
	if (to) {
		log.to << to;
		recipients << to;
	} else {
		recipients = m_room.getOtherPlayers(player);
	}
	m_notifier.sendLog(log, to ? recipients : QList<ServerPlayer *>());
	m_notifier.notifyAkarinVisibility(player, false, recipients);

	if (to) updateAkarinViewer(tagName, std::move(viewers), name, false);
	else m_room.removeTag(tagName);
}

bool PlayerStateService::isAkarin(ServerPlayer *player, ServerPlayer *to) const
{
	if (!player || !to) return false;
	return akarinViewers.contains(m_room.getTag(akarinStatusKey(player)).toStringList(), to->objectName());
}

bool PlayerStateService::isRoleRevealed(const ServerPlayer *player) const
{
	return player && player->getRoom() == &m_room && player->hasShownRole();
}

bool PlayerStateService::canSeeRole(const ServerPlayer *viewer, const ServerPlayer *target) const
{
	if (!viewer || !target || viewer->getRoom() != &m_room || target->getRoom() != &m_room)
		return false;
	if (viewer == target || isRoleRevealed(target)) return true;
	// JSON-safe private state survives takeover; a grant applies to one identity only.
	const QVariant visibility = target->property("_role_visibility");
	if (!visibility.isValid()) return false;
	const QVariantMap grant = visibility.toMap();
	if (grant.value(QStringLiteral("role")).toString() != target->getRole()) return false;
	const auto viewers = grant.value(QStringLiteral("viewers")).toStringList();
	if (viewers.size() < 16) return viewers.contains(viewer->objectName());

	// World projections alternate targets on every observer. Preserve each
	// target's exact list, but recheck its live role and grant on every read.
	static thread_local QList<ServerPlayer *> roster;
	static thread_local QHash<const ServerPlayer *, ViewerIndex> grants;
	const auto players = m_room.getPlayers();
	if (roster.size() != players.size() || roster.constData() != players.constData()) {
		roster = players;
		grants.clear();
	}
	return grants[target].contains(viewers, viewer->objectName());
}

void PlayerStateService::grantRoleVisibility(ServerPlayer *viewer, const ServerPlayer *target)
{
	if (!viewer || !target || viewer->getRoom() != &m_room || target->getRoom() != &m_room
		|| canSeeRole(viewer, target)) return;
	QVariantMap grant = target->property("_role_visibility").toMap();
	QStringList viewers;
	if (grant.value("role").toString() == target->getRole())
		viewers = grant.value("viewers").toStringList();
	viewers << viewer->objectName();
	grant.insert("role", target->getRole());
	grant.insert("viewers", viewers);
	if (QThread::currentThread() == target->thread())
		const_cast<ServerPlayer *>(target)->setProperty("_role_visibility", grant);
	else
		emit m_room.signalSetProperty(const_cast<ServerPlayer *>(target), "_role_visibility", grant);
	m_runtime.advanceStateRevision(RoomRuntime::PlayerPropertyChanged);
}

void PlayerStateService::revealRole(ServerPlayer *player, const QString &value)
{
	if (!player || player->getRoom() != &m_room) return;
	// Mutation precedes transport; the existing signal advances revision only on change.
	if (QThread::currentThread() == player->thread()) player->setShownRole(true);
	else emit m_room.signalSetProperty(player, "role_shown", true);
	broadcastProperty(player, "role_shown", QString());
	broadcastProperty(player, "role", value);
}

void PlayerStateService::revealRoleTo(ServerPlayer *viewer, ServerPlayer *target)
{
	grantRoleVisibility(viewer, target);
	syncRole(viewer, target);
}

void PlayerStateService::syncRole(ServerPlayer *viewer, const ServerPlayer *target)
{
	if (!viewer || !target || viewer->getRoom() != &m_room || target->getRoom() != &m_room)
		return;
	// Reconnect replays state without creating visibility grants.
	notifyProperty(viewer, target, "role_shown", QString());
	if (canSeeRole(viewer, target)) notifyProperty(viewer, target, "role", QString());
}

void PlayerStateService::setPlayerProperty(ServerPlayer *player,
	const char *propertyName, const QVariant &value)
{
	setPlayerProperty(player, propertyName, value, std::function<void()>());
}

void PlayerStateService::setPlayerProperty(ServerPlayer *player,
	const char *propertyName, const QVariant &value,
	const std::function<void()> &beforeEventDispatch)
{
	if (!player) return; // Guard against an empty check.

	const quint64 revisionBefore = m_runtime.stateRevision();
	int old = player->getMaxHp();
	bool same = player->property(propertyName).toString() == value.toString();

	// Preserve Room's existing cross-thread write path through BlockingQueuedConnection.
	if (QThread::currentThread() == player->thread()) {
		player->setProperty(propertyName, value);
	}
	else {
		emit m_room.signalSetProperty(player, propertyName, value);
	}
	if (propertyName == "hp" ||
		propertyName == "maxhp" ||
		propertyName == "weapon_area" ||
		propertyName == "armor_area" ||
		propertyName == "defensive_horse_area" ||
		propertyName == "offensive_horse_area" ||
		propertyName == "kingdom" ||
		propertyName == "chained")
	{
		player->refreshUIState();
	}

	if (std::strcmp(propertyName, "role") == 0)
		revealRole(player); // Preserve the public setPlayerProperty(role) contract.
	else
		broadcastProperty(player, propertyName, QString());

	if (same) return;
	if (m_runtime.stateRevision() == revisionBefore)
		m_runtime.advanceStateRevision(RoomRuntime::PlayerPropertyChanged);
	// The property is authoritative now.  Commit any source-specific fact
	// before dispatching HpChanged or other observers that may re-enter Room.
	if (beforeEventDispatch)
		beforeEventDispatch();

	QString property = QString(propertyName);
	if (property == QStringLiteral("hp")) {
		QVariant data = m_room.getTag("HpChangedData");
        // Record the committed HP transition, not an arbitrary interrupted
        // damage event or every pre-existing zero-HP player in the room.
        if (player->getHp() <= 0) m_room.m_cancelledHpCauses.insert(player, data);
        else m_room.m_cancelledHpCauses.remove(player);
		m_eventDispatcher.dispatch(HpChanged, player, data);
	}
	else if (property == QStringLiteral("maxhp")) {
		MaxHpStruct maxhp(player, player->getMaxHp() - old);
		QVariant data = QVariant::fromValue(maxhp);
		m_eventDispatcher.dispatch(MaxHpChanged, player, data);
	}
	else if (property == QStringLiteral("chained")) {
		QVariant data;
		m_eventDispatcher.dispatch(ChainStateChanged, player, data);
	}
    else if (property == QStringLiteral("removed")) {
        QVariant data = value;
        m_eventDispatcher.dispatch(RemoveStateChanged, player, data);
    }
	else if (property == QStringLiteral("kingdom")) {
		QVariant data = value;
		m_eventDispatcher.dispatch(KingdomChanged, player, data);
	}
	else if (property == QStringLiteral("weapon_area")) {
		QVariantList list;
		list << 0;
		QVariant data = list;
		if (value.toBool()) {
			m_eventDispatcher.dispatch(ObtainEquipArea, player, data);
		}
		else {
			if (player->getEquip(0))
				m_cardMovement.throwCard(player->getEquip(0),
					CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
					nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowEquipArea, player, data);
		}
	}
	else if (property == QStringLiteral("armor_area")) {
		QVariantList list;
		list << 1;
		QVariant data = list;
		if (value.toBool()) {
			m_eventDispatcher.dispatch(ObtainEquipArea, player, data);
		}
		else {
			if (player->getEquip(1))
				m_cardMovement.throwCard(player->getEquip(1),
					CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
					nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowEquipArea, player, data);
		}
	}
	else if (property == QStringLiteral("defensive_horse_area")) {
		QVariantList list;
		list << 2;
		QVariant data = list;
		if (value.toBool()) {
			m_eventDispatcher.dispatch(ObtainEquipArea, player, data);
		}
		else {
			// Preserve existing behavior; adjacent equipment-index handling is outside this refactor.
			if (player->getEquip(1))
				m_cardMovement.throwCard(player->getEquip(1),
					CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
					nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowEquipArea, player, data);
		}
	}
	else if (property == QStringLiteral("offensive_horse_area")) {
		QVariantList list;
		list << 3;
		QVariant data = list;
		if (value.toBool()) {
			m_eventDispatcher.dispatch(ObtainEquipArea, player, data);
		}
		else {
			if (player->getEquip(3))
				m_cardMovement.throwCard(player->getEquip(3),
					CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
					nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowEquipArea, player, data);
		}
	}
	else if (property == QStringLiteral("treasure_area")) {
		QVariantList list;
		list << 4;
		QVariant data = list;
		if (value.toBool()) {
			m_eventDispatcher.dispatch(ObtainEquipArea, player, data);
		}
		else {
			if (player->getEquip(4))
				m_cardMovement.throwCard(player->getEquip(4),
					CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
					nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowEquipArea, player, data);
		}
	}
	else if (property == QStringLiteral("hasjudgearea")) {
		QVariant data;
		if (player->hasJudgeArea()) {
			m_eventDispatcher.dispatch(ObtainJudgeArea, player, data);
		}
		else {
			m_cardMovement.throwCard(player->getJudgingAreaID(),
				CardMoveReason(CardMoveReason::S_REASON_THROW, player->objectName()),
				nullptr, nullptr);
			m_eventDispatcher.dispatch(ThrowJudgeArea, player, data);
		}
	}
}

void PlayerStateService::safeSetPlayerProperty(ServerPlayer *player,
	const char *propertyName, const QVariant &value)
{
	if (!player) return;
	const bool same = player->property(propertyName).toString() == value.toString();
	const quint64 revisionBefore = m_runtime.stateRevision();
	if (QThread::currentThread() == player->thread())
		player->setProperty(propertyName, value);
	else
		emit m_room.signalSetProperty(player, propertyName, value);
	if (!same && m_runtime.stateRevision() == revisionBefore)
		m_runtime.advanceStateRevision(RoomRuntime::PlayerPropertyChanged);
}

void PlayerStateService::setPlayerMark(ServerPlayer *player, const QString &mark,
    int value, QList<ServerPlayer *> onlyViewers)
{
    setPlayerMarkWithReceipt(player, mark, value, {}, {}, onlyViewers);
}

bool PlayerStateService::setPlayerMarkWithReceipt(ServerPlayer *player, const QString &mark,
    int value, const std::function<bool(const QString &, int, int)> &canCommit,
    const std::function<void(const QString &, int, int)> &committed,
    QList<ServerPlayer *> onlyViewers)
{
	const int original = player->getMark(mark);
	if (value == original) return false;

	if (mark.endsWith("Clear") && value != 0 && !m_room.current) return false;

	bool trigger = m_room.hasGameStarted() && !(mark.endsWith("Clear") ||
		mark.endsWith("_lun") || mark.endsWith("-Keep") || mark == "@HuJia" ||
		mark.contains("Global_") || mark.contains("sys_") || mark.contains("ExtraBf") ||
		mark.contains("damage_point_") || (mark.startsWith("&") && mark.endsWith("_num")));

	MarkStruct markStruct;
	markStruct.who = player;
	markStruct.name = mark;
	markStruct.count = value;
	QVariant data;
	if (trigger) {
		markStruct.gain = value - original;
		data = QVariant::fromValue(markStruct);
		if (m_eventDispatcher.dispatch(MarkChange, player, data))
			return false;
		markStruct = data.value<MarkStruct>();
	}
    // Re-read after MarkChange: nested commits may have changed the same mark.
    const int before = trigger ? player->getMark(markStruct.name) : original;
    if (before == markStruct.count
        || (canCommit && !canCommit(markStruct.name, before, markStruct.count))) return false;
	if (Config.EnableHegemony && onlyViewers.isEmpty()) {
		QList<SkillInstance> sources;
		for (const SkillInstance &instance : player->getSkillInstances()) {
			const Skill *skill = Sanguosha->getSkill(instance.skillName);
			if (skill && skill->getLimitMark() == markStruct.name) sources << instance;
		}
		if (!sources.isEmpty()) {
			// Limited marks follow the same per-instance visibility as the skill,
			// even when a legacy cost updates them before the reveal callback.
			onlyViewers << player;
			foreach (ServerPlayer *receiver, m_room.getPlayers()) {
				if (receiver == player) continue;
				for (const SkillInstance &instance : sources) {
					if (SkillRuntimeCoordinator::canReceiveSkillInstance(m_room, receiver, player, instance)) {
						onlyViewers << receiver;
						break;
					}
				}
			}
		}
	}
	m_aiDecisions.setMarkVisibility(player, markStruct.name, markStruct.count, onlyViewers);
	player->setMarkWithReceipt(markStruct.name, markStruct.count, committed);

	player->refreshUIState();

	JsonArray arg;
	arg << player->objectName() << markStruct.name << markStruct.count;
	if (onlyViewers.isEmpty())
		m_notifier.doBroadcastNotify(S_COMMAND_SET_MARK, arg);
	else
		m_notifier.doBroadcastNotify(onlyViewers, S_COMMAND_SET_MARK, arg);

	if (trigger)
		m_eventDispatcher.dispatch(MarkChanged, player, data);
    return true;
}

void PlayerStateService::addPlayerMark(ServerPlayer *player, const QString &mark,
	int addNum, QList<ServerPlayer *> onlyViewers)
{
	setPlayerMark(player, mark, player->getMark(mark) + addNum, onlyViewers);
}

void PlayerStateService::removePlayerMark(ServerPlayer *player, const QString &mark,
	int removeNum)
{
	setPlayerMark(player, mark, qMax(0, player->getMark(mark) - removeNum),
		QList<ServerPlayer *>());
}

void PlayerStateService::setPlayerCardLimitation(ServerPlayer *player,
	const QString &limitList, const QString &pattern, bool singleTurn,
	const QString &reason)
{
	player->setCardLimitation(limitList, pattern,
		reason.isEmpty() ? m_room.objectName() : reason, singleTurn);

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("set")},
		{QStringLiteral("methods"), limitList.split(QLatin1Char(','), Qt::SkipEmptyParts)},
		{QStringLiteral("pattern"), pattern},
		{QStringLiteral("reason"), reason},
		{QStringLiteral("single_turn"), singleTurn}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

void PlayerStateService::removePlayerCardLimitation(ServerPlayer *player,
	const QString &limitList, const QString &pattern, const QString &reason)
{
	player->removeCardLimitation(limitList, pattern,
		reason.isEmpty() ? m_room.objectName() : reason);

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("remove")},
		{QStringLiteral("methods"), limitList.split(QLatin1Char(','), Qt::SkipEmptyParts)},
		{QStringLiteral("pattern"), pattern},
		{QStringLiteral("reason"), reason}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

void PlayerStateService::removePlayerCardLimitationByReason(ServerPlayer *player,
	const QString &reason)
{
	player->removeCardLimitationByReason(reason);

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("remove_by_reason")},
		{QStringLiteral("reason"), reason}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

void PlayerStateService::clearPlayerCardLimitation(ServerPlayer *player, bool singleTurn)
{
	player->clearCardLimitation(singleTurn);

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("clear")},
		{QStringLiteral("single_turn"), singleTurn}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

void PlayerStateService::setPlayerEquipsNullified(ServerPlayer *player,
	const QString &pattern, const QString &reason, bool singleTurn)
{
	player->addEquipsNullified(pattern, reason, singleTurn);

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("set")},
		{QStringLiteral("methods"), QStringList{QStringLiteral("effect")}},
		{QStringLiteral("pattern"), equipsNullifiedPattern(pattern)},
		{QStringLiteral("reason"), reason},
		{QStringLiteral("single_turn"), singleTurn}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

void PlayerStateService::removePlayerEquipsNullified(ServerPlayer *player,
	const QString &pattern, const QString &reason)
{
	player->removeEquipsNullified(pattern, reason);

	// Send the pattern the server removed: removeEquipsNullified defaults to single_turn, so a bare pattern ends in $1.
	QString fullPattern = equipsNullifiedPattern(pattern);
	if (!fullPattern.endsWith("$1") && !fullPattern.endsWith("$0"))
		fullPattern += "$1";

	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("remove")},
		{QStringLiteral("methods"), QStringList{QStringLiteral("effect")}},
		{QStringLiteral("pattern"), fullPattern},
		{QStringLiteral("reason"), reason}};
	m_notifier.doNotify(player, S_COMMAND_CARD_LIMITATION, arg);
}

bool PlayerStateService::notifyProperty(ServerPlayer *player,
	const ServerPlayer *owner, const char *propertyName, const QString &value)
{
	// Apply the same boundary to initial state, live updates and reconnect.
	if (player != owner && isPrivateHegemonyProperty(propertyName)) return false;
	QString propertyValue = value.isEmpty() ? owner->property(propertyName).toString() : value;
	if (Config.EnableHegemony && player == owner) {
		if (std::strcmp(propertyName, "general") == 0 && owner->getActualGeneral1())
			propertyValue = owner->getActualGeneral1Name();
		else if (std::strcmp(propertyName, "general2") == 0 && owner->getActualGeneral2())
			propertyValue = owner->getActualGeneral2Name();
	}
	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("property")},
		{QStringLiteral("player_name"), owner == player
			? QSanProtocol::S_PLAYER_SELF_REFERENCE_ID : owner->objectName()},
		{QStringLiteral("property_name"), QString::fromLatin1(propertyName)},
		{QStringLiteral("string_value"), propertyValue}};
	return m_notifier.doNotify(player, S_COMMAND_SET_PROPERTY, arg);
}

bool PlayerStateService::broadcastProperty(ServerPlayer *owner,
	const char *propertyName, const QString &value)
{
	// Private properties still belong in the reconnect snapshot. notifyProperty
	// enforces the audience again when marshal replays these registered names.
	owner->addProperty(propertyName);
	if (isPrivateHegemonyProperty(propertyName))
		return notifyProperty(owner, owner, propertyName, value);
	if (Config.EnableHegemony
		&& (std::strcmp(propertyName, "general") == 0 || std::strcmp(propertyName, "general2") == 0)) {
		foreach (ServerPlayer *receiver, m_room.getPlayers())
			notifyProperty(receiver, owner, propertyName, value);
		return true;
	}

	const QString property = QString::fromLatin1(propertyName);
	const QString propertyValue = value.isEmpty()
		? owner->property(propertyName).toString() : value;
	QVariantMap arg{{QStringLiteral("schema_version"), 1},
		{QStringLiteral("action"), QStringLiteral("property")},
		{QStringLiteral("player_name"), owner->objectName()},
		{QStringLiteral("property_name"), property},
		{QStringLiteral("string_value"), propertyValue}};
	if (property == QLatin1String("general_pile_changed")) {
		const QVariantMap pile = QJsonDocument::fromJson(propertyValue.toUtf8()).toVariant().toMap();
		const QStringList names = pile.value(QStringLiteral("general_names")).toStringList();
		const QStringList viewers = pile.value(QStringLiteral("open_players")).toStringList();
		arg = QVariantMap{{QStringLiteral("schema_version"), 1},
			{QStringLiteral("action"), QStringLiteral("general_pile")},
			{QStringLiteral("player_name"), owner->objectName()},
			{QStringLiteral("pile_name"), pile.value(QStringLiteral("pile_name"))},
			{QStringLiteral("general_names"), pile.value(QStringLiteral("general_names"))},
			{QStringLiteral("add"), pile.value(QStringLiteral("add"))}};
		// The old packet's open_players is a server-side audience boundary. Do
		// not discard it when normalizing the event into the shared protocol.
		ViewerIndex audience;
		const QStringList hidden(names.size(), QStringLiteral("unknown"));
		for (ServerPlayer *receiver : m_room.getPlayers()) {
			const bool visible = receiver == owner || audience.contains(viewers, receiver->objectName());
			arg[QStringLiteral("general_names")] = visible ? names : hidden;
			m_notifier.doNotify(receiver, S_COMMAND_SET_PROPERTY, arg);
		}
		return true;
	}
	m_notifier.doBroadcastNotify(S_COMMAND_SET_PROPERTY, arg);

	if (std::strcmp(propertyName, "hp") == 0 && owner->getHp() > 0 &&
		owner->hasFlag("Global_Dying")) {
		setPlayerFlag(owner, "-Global_Dying");
		QStringList currentDying = m_room.getTag("CurrentDying").toStringList();
		currentDying.removeOne(owner->objectName());
		m_room.setTag("CurrentDying", currentDying);
	}
	return true;
}
