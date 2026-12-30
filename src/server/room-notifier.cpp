#include "room-notifier.h"

#include "card.h"
#include "json.h"
#include "protocol.h"
#include "protocol/skill-instance-message.h"
#include "protocol/state/player-ui-state.h"
#include "room.h"
#include "roomthread.h"
#include "server.h"
#include "serverplayer.h"
#include "skill-instance-types.h"
#include "skill-runtime-coordinator.h"
#include "settings.h"

#include <QSet>
#include <QVarLengthArray>

using namespace QSanProtocol;

RoomNotifier::RoomNotifier(Room &room)
    : m_room(room)
{
}

QList<ServerPlayer *> RoomNotifier::resolveRecipients(const QList<ServerPlayer *> &players, bool observedOnly) const
{
    QList<ServerPlayer *> recipients;
    // A controller may be outside this list. Its normal resolution also
    // repairs broken links, so retain that walk while the roster has links.
    const bool checkControllers = ServerPlayer::hasControllerLinks(players);
    // A stable full roster is already in delivery order. Only reuse it after
    // proving that this exact list contains neither nulls nor duplicates.
    static thread_local QList<ServerPlayer *> uniqueSeats;
    if (!checkControllers) {
        if (players.size() <= 1) {
            if (!players.isEmpty() && players.first()
                && (!observedOnly || players.first()->hasNotificationConsumer())) return players;
            return {};
        }
        if (observedOnly) {
            if (!ServerPlayer::anyNotificationConsumer(players)) return {};
        } else if (uniqueSeats.isSharedWith(players) && uniqueSeats.size() == players.size()) {
            return players;
        }
    }
    QSet<ServerPlayer *> delivered;
    foreach (ServerPlayer *player, players) {
        if (player == nullptr)
            continue;
        if ((!observedOnly || player->hasNotificationConsumer()) && !delivered.contains(player)) {
            delivered.insert(player);
            recipients << player;
        }

        if (!checkControllers) continue;
        ServerPlayer *controller = m_room.getActualController(player);
        if (controller != nullptr && controller != player && controller->isOnline()
            && (!observedOnly || controller->hasNotificationConsumer())
            && !delivered.contains(controller)) {
            delivered.insert(controller);
            recipients << controller;
        }
    }
    if (!checkControllers && !observedOnly && recipients.size() == players.size()) {
        uniqueSeats = players;
        return players;
    }
    return recipients;
}

bool RoomNotifier::sendPacket(const QList<ServerPlayer *> &receivers, int command,
                              const QVariant &body)
{
    ProtocolMessage message;
    message.type = ProtocolMessageType::Notification;
    message.source = ProtocolEndpoint::Room;
    message.destination = ProtocolEndpoint::Client;
    message.command = command;
    message.hasPayload = !body.isNull();
    message.payload = body;
    // sendProtocolMessage still allocates the per-connection id under its
    // outbound lock. No request, numbering callback or replay is coalesced.
    if (receivers.size() == 1) receivers.first()->sendProtocolMessage(message);
    else if (!receivers.isEmpty())
        ServerPlayer::forEachNotificationRecipient(receivers, [&](ServerPlayer *receiver) {
            receiver->sendProtocolMessage(message);
        });
    return true;
}

bool RoomNotifier::broadcast(const QList<ServerPlayer *> &players, int command,
                             const QVariant &body)
{
    const bool observedOnly = m_room.property("to_test").toString() == QLatin1String("headless");
    return sendPacket(resolveRecipients(players, observedOnly), command, body);
}

bool RoomNotifier::doNotify(ServerPlayer *player, int command, const char *arg)
{
    JsonDocument doc = JsonDocument::fromJson(arg);
    if (!doc.isValid()) {
        m_room.output(QString("Fail to parse the Json Value %1").arg(arg));
        return true;
    }
    return doNotify(player, command, doc.toVariant());
}

bool RoomNotifier::doNotify(ServerPlayer *player, int command, const QVariant &arg)
{
    return broadcast(QList<ServerPlayer *>() << player, command, arg);
}

bool RoomNotifier::doBroadcastNotify(const QList<ServerPlayer *> &players, int command,
                                     const char *arg)
{
    JsonDocument doc = JsonDocument::fromJson(arg);
    if (!doc.isValid()) {
        m_room.output(QString("Fail to parse the Json Value %1").arg(arg));
        return true;
    }
    return doBroadcastNotify(players, command, doc.toVariant());
}

bool RoomNotifier::doBroadcastNotify(int command, const char *arg)
{
    return doBroadcastNotify(m_room.getPlayers(), command, arg);
}

bool RoomNotifier::doBroadcastNotify(const QList<ServerPlayer *> &players, int command,
                                     const QVariant &arg)
{
    return broadcast(players, command, arg);
}

bool RoomNotifier::doBroadcastNotify(int command, const QVariant &arg)
{
    return doBroadcastNotify(m_room.getPlayers(), command, arg);
}

void RoomNotifier::notifyGameOver(ServerPlayer *receiver, const QVariantMap &body,
                                  quint64 personalStyleConnection)
{
    ProtocolMessage message;
    message.type = ProtocolMessageType::Notification;
    message.source = ProtocolEndpoint::Room;
    message.destination = ProtocolEndpoint::Client;
    message.command = S_COMMAND_GAME_OVER;
    message.hasPayload = true;
    message.payload = body;
    receiver->sendProtocolMessage(message, {}, personalStyleConnection);
}

bool RoomNotifier::notifyMoveCards(int moveId, bool isLostPhase,
                                   const QList<CardsMoveStruct> &moves, bool visible,
                                   const QList<ServerPlayer *> &players)
{
    if (players.isEmpty()) return true;
    const int command = isLostPhase ? S_COMMAND_LOSE_CARD : S_COMMAND_GET_CARD;
    if (visible) {
        JsonArray publicArg;
        publicArg.reserve(moves.size() + 1);
        publicArg << moveId;
        for (CardsMoveStruct move : moves) {
            move.open = true;
            publicArg << move.toVariant();
        }
        return sendPacket(players, command, publicArg);
    }
    // Cache only this batch's value conversions. Visibility is a live property
    // of each viewer, and visible flags may change during a nested delivery.
    struct RenderedMove {
        QVariant open;
        QVariant hidden;
        QList<int> maskedIds;
    };
    auto batch = moves;
    QVarLengthArray<RenderedMove, 4> rendered(batch.size());
    for (ServerPlayer *receiver : players) {
        if (!receiver->hasNotificationConsumer()) continue;
        // Pin the input across sends. A caller replacing the list during a
        // synchronous delivery must not reuse another move's visibility.
        if (!batch.isSharedWith(moves) || batch.size() != moves.size()) {
            batch = moves;
            rendered.clear();
            rendered.resize(batch.size());
        }
        JsonArray arg;
        arg.reserve(batch.size() + 1);
        arg << moveId;
        for (qsizetype i = 0; i < batch.size(); ++i) {
            const CardsMoveStruct &move = batch.at(i);
            auto &wire = rendered[i];
            if (move.isRelevant(receiver)) {
                if (!wire.open.isValid()) {
                    CardsMoveStruct visibleMove = move;
                    visibleMove.open = true;
                    wire.open = visibleMove.toVariant();
                }
                arg << wire.open;
                continue;
            }
            const bool checkFlags = move.from_place == Player::PlaceSpecial || move.from_place == Player::DrawPile;
            bool changed = !wire.hidden.isValid();
            if (changed) wire.maskedIds = move.card_ids;
            if (changed || checkFlags) {
                for (qsizetype j = 0; j < move.card_ids.size(); ++j) {
                    const int cardId = move.card_ids.at(j);
                    const Card *card = checkFlags && cardId >= 0 ? m_room.getCard(cardId) : nullptr;
                    const int masked = card && card->hasFlag("visible") ? cardId : Card::S_UNKNOWN_CARD_ID;
                    if (wire.maskedIds.at(j) != masked) {
                        wire.maskedIds[j] = masked;
                        changed = true;
                    }
                }
            }
            if (changed) {
                CardsMoveStruct hiddenMove = move;
                hiddenMove.open = false;
                hiddenMove.card_ids = wire.maskedIds;
                wire.hidden = hiddenMove.toVariant();
            }
            arg << wire.hidden;
        }
        // Already resolved: doNotify would forward the private body again.
        sendPacket({receiver}, command, arg);
    }
    return true;
}

void RoomNotifier::sendLog(const LogMessage &log, const QList<ServerPlayer *> &players)
{
    if (log.type.isEmpty()) return;
    if (Server::isHeadlessMode) {
        QString msg = QString("[LOG] %1").arg(log.type);
        if (!log.arg.isEmpty()) msg += QString(" | %1").arg(log.arg);
        if (!log.arg2.isEmpty()) msg += QString(" | %1").arg(log.arg2);
        if (log.from) msg += QString(" | from: %1").arg(log.from->objectName());
        if (!log.to.isEmpty()) {
            QStringList names;
            foreach (ServerPlayer *p, log.to) {
                if (p) names << p->objectName();
            }
            if (!names.isEmpty()) msg += QString(" | to: %1").arg(names.join(","));
        }
        if (!log.card_str.isEmpty()) msg += QString(" | card: %1").arg(log.card_str);
        Server::writeHeadlessLog(msg);
    }
    if (players.isEmpty())
        doBroadcastNotify(S_COMMAND_LOG_SKILL, log.toVariant());
    else
        doBroadcastNotify(players, S_COMMAND_LOG_SKILL, log.toVariant());
}

void RoomNotifier::showCard(const QString &playerName, const QString &cardIds,
                            const QList<ServerPlayer *> &players)
{
    JsonArray args;
    args << playerName << cardIds;
    doBroadcastNotify(players, S_COMMAND_SHOW_CARD, args);
}

void RoomNotifier::showVirtualCard(const QString &playerName, const QString &cardName,
                                   const QString &suit, int number, const QString &skillName,
                                   const QString &subcardIds, const QString &targetName)
{
    JsonArray args;
    args << playerName << cardName << suit << number << skillName << subcardIds << targetName;
    doBroadcastNotify(S_COMMAND_SHOW_VIRTUAL_CARD, args);
}

void RoomNotifier::broadcastSkillInvoke(const QString &skillName, const QString &category)
{
    JsonArray args;
    args << S_GAME_EVENT_PLAY_EFFECT << skillName << category << -1 << "";
    doBroadcastNotify(S_COMMAND_LOG_EVENT, args);
}

void RoomNotifier::broadcastSkillInvoke(const QString &skillName, bool isMale, int type,
                                        const QString &playerName)
{
    JsonArray args;
    args << S_GAME_EVENT_PLAY_EFFECT << skillName << isMale << type << playerName;
    doBroadcastNotify(S_COMMAND_LOG_EVENT, args);
}

void RoomNotifier::notifyAkarinVisibility(ServerPlayer *player, bool hidden,
                                          const QList<ServerPlayer *> &viewers)
{
    if (!player || viewers.isEmpty()) return;
    JsonArray args;
    args << S_GAME_EVENT_AKARIN << player->objectName() << hidden;
    doBroadcastNotify(viewers, S_COMMAND_LOG_EVENT, args);
}

void RoomNotifier::broadcastTagProperty(ServerPlayer *owner, const QString &tagKey,
                                        const QVariant &value)
{
    QVariantMap args{{QStringLiteral("schema_version"), 1},
                     {QStringLiteral("action"), QStringLiteral("tag")},
                     {QStringLiteral("player_name"), owner->objectName()},
                     {QStringLiteral("tag_name"), tagKey}};
    if (!value.isValid()) {
        args.insert(QStringLiteral("value_kind"), QStringLiteral("removed"));
    } else if (value.userType() == QMetaType::QStringList) {
        args.insert(QStringLiteral("value_kind"), QStringLiteral("string_list"));
        args.insert(QStringLiteral("value"), value.toStringList());
    } else {
        args.insert(QStringLiteral("value_kind"), QStringLiteral("scalar"));
        args.insert(QStringLiteral("value"), value);
    }
    doBroadcastNotify(S_COMMAND_SET_PROPERTY, args);
}

void RoomNotifier::notifyPlayerUIState(ServerPlayer *owner, const PlayerUIState &state)
{
    if (!owner) return;
    const auto receivers = m_room.getAllPlayers(true);
    const auto control = Player::controllerTagGeneration();
    if (control && owner->hasControllerLink()) {
        for (ServerPlayer *receiver : receivers)
            notifyPlayerUIState(receiver, owner, state);
        return;
    }
    // Only ordinary observers have the same public view. The owner, an
    // attached controller and hidden generals require individual projection.
    PlayerUIState snapshot;
    QString name;
    QVariant publicBody;
    ServerPlayer::forEachNotificationRecipient(receivers, [&](ServerPlayer *receiver) {
        if (receiver == owner || Config.EnableHegemony || control != Player::controllerTagGeneration()) {
            notifyPlayerUIState(receiver, owner, state);
            return;
        }
        // broadcastHandMax can supply a reference to mutable state. A nested
        // notification must not leave later observers with the previous value.
        if (!publicBody.isValid() || name != owner->objectName() || !(snapshot == state)) {
            name = owner->objectName();
            snapshot = state;
            publicBody = PlayerUIStateMessage{name, snapshot.forObserver()}.toVariant();
        }
        sendPacket({receiver}, S_COMMAND_UPDATE_PLAYER_UI_STATE, publicBody);
    }, true);
}

void RoomNotifier::notifyPlayerUIState(ServerPlayer *receiver, const ServerPlayer *owner,
                                       const PlayerUIState &state)
{
    if (!receiver || !owner) return;
    PlayerUIStateMessage message;
    message.playerName = owner->objectName();
    // Match the existing private-state channel's authorized controller scope,
    // while sending exactly once to each physical connection.
    const bool controlsOwner = m_room.getActualController(const_cast<ServerPlayer *>(owner)) == receiver
        && receiver->isOnline();
    if (!receiver->hasNotificationConsumer()) return;
    message.state = receiver == owner || controlsOwner ? state : state.forObserver();
    if (Config.EnableHegemony) {
        // A controller inherits the owner's view, including private usage, but
        // neither can learn a hidden external provider through an attachment.
        const ServerPlayer *viewer = controlsOwner ? owner : receiver;
        const auto filterInstances = [&](QVariantMap &values) {
            for (auto it = values.begin(); it != values.end();) {
                QString skillName;
                const int id = SkillInstanceUtils::parseName(it.key(), skillName);
                const SkillInstance *instance = owner->findSkillInstance(skillName, id);
                if (!instance || !SkillRuntimeCoordinator::canReceiveSkillInstance(m_room, viewer, owner, *instance))
                    it = values.erase(it);
                else
                    ++it;
            }
        };
        filterInstances(message.state.skillValidity);
        filterInstances(message.state.skillUsage);
    }
    if (Config.EnableHegemony && receiver != owner && !controlsOwner) {
        // Contribution strings aggregate sources without instance IDs. Publish a
        // source label only when all its matching instances are visible to this viewer.
        const auto sourceVisible = [&](const ServerPlayer *source, const QString &name) {
            if (!source) return false;
            bool found = false;
            for (const SkillInstance &instance : source->getSkillInstances()) {
                if (instance.skillName != name) continue;
                found = true;
                if (!SkillRuntimeCoordinator::canReceiveSkillInstance(m_room, receiver, source, instance))
                    return false;
            }
            return found;
        };
        const auto filterNames = [&](QStringList &names, bool equipment) {
            for (auto it = names.begin(); it != names.end();) {
                const QString name = equipment ? it->section('^', 1, 1) : *it;
                if (!sourceVisible(owner, name)) it = names.erase(it);
                else ++it;
            }
        };
        filterNames(message.state.offensiveSkills, false);
        filterNames(message.state.defensiveSkills, false);
        filterNames(message.state.viewAsEquipSkills, true);
        for (auto it = message.state.maxCardsSkills.begin(); it != message.state.maxCardsSkills.end();) {
            const ServerPlayer *source = m_room.findPlayerByObjectName(it->section('^', 2, 2), true);
            if (!sourceVisible(source, it->section('^', 0, 0))) it = message.state.maxCardsSkills.erase(it);
            else ++it;
        }
        // Declared public effects have no instance provenance with which to prove
        // a concealed source is public. Keep them owner-only in hegemony.
        message.state.skillEffects.clear();
    }
    // Do not re-expand controller recipients after choosing an owner-specific
    // payload (or a later observer copy could overwrite/leak that private cache).
    sendPacket(QList<ServerPlayer *>() << receiver, S_COMMAND_UPDATE_PLAYER_UI_STATE, message.toVariant());
}

void RoomNotifier::notifySkillInstanceState(ServerPlayer *owner, const SkillInstance &instance,
                                            const QString &operation, const QString &key,
                                            const QVariant &value, bool publicStateChanged)
{
    if (!owner) return;
    const QVariantMap publicState = owner->getSkillInstancePublicState(instance.skillName, instance.instanceID);
    const SkillInstanceMessage message = SkillInstanceMessage::makeState(
        owner->objectName(), instance.skillName, instance.instanceID,
        operation, key, value, publicState.keys());
    doNotify(owner, S_COMMAND_SKILL_INSTANCE, message.toVariant());

    if (!publicStateChanged) return;

    // Replace only the public subset, including expiry/removal; never forward private values.
    const SkillInstanceMessage publicMessage = SkillInstanceMessage::makeState(
        owner->objectName(), instance.skillName, instance.instanceID, "replace", QString(),
        publicState, publicState.keys());
    const QList<ServerPlayer *> privateReceivers = resolveRecipients(QList<ServerPlayer *>() << owner);
    QVariant publicBody;
    ServerPlayer::forEachNotificationRecipient(m_room.getPlayers(), [&](ServerPlayer *receiver) {
        if (privateReceivers.contains(receiver)
            || !SkillRuntimeCoordinator::canReceiveSkillInstance(m_room, receiver, owner, instance)) return;
        // Do not expand controllers again after selecting a filtered observer payload.
        if (!publicBody.isValid()) publicBody = publicMessage.toVariant();
        sendPacket({receiver}, S_COMMAND_SKILL_INSTANCE, publicBody);
    });
}
