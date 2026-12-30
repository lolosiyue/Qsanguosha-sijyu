#include "roomthreadxmode.h"
#include "ai-decision-coordinator.h"
#include "room.h"
#include "engine.h"
#include "settings.h"
#include <QMutexLocker>
//#include "generalselector.h"
//#include "json.h"
//#include "package.h"
//#include "util.h"

using namespace QSanProtocol;

RoomThreadXMode::RoomThreadXMode(Room *room)
    : room(room)
{
    room->getRoomState()->reset();
}

void RoomThreadXMode::run()
{
    LuaRuntime::Binding luaBinding(room->roomRuntime()->lua());
    GameRng::Binding rngBinding(room->roomRuntime()->rng());
    EngineRuntimeContextScope contextScope(*Sanguosha, room);
    QString scheme = Config.value("XMode/RoleChooseX", "Normal").toString();
    assignRoles(scheme);
    room->adjustSeats();
    const QList<ServerPlayer *> players = room->getPlayers();
    foreach (ServerPlayer *player, players) {
        switch (player->getRoleEnum()) {
        case Player::Lord: warm_leader = player; break;
        case Player::Renegade: cool_leader = player; break;
        default:
            break;
        }
    }
    QStringList xmode_gens;
    xmode_gens = GetConfigFromLuaState(room->getLuaState(), "xmode_generals").toStringList();
    foreach (QString gen_name, xmode_gens) {
        if (gen_name.startsWith("-")) { // means banned generals
            general_names.removeOne(gen_name.mid(1));
        } else if (gen_name.startsWith("package:")) {
            const Package *pack = Sanguosha->findChild<const Package *>(gen_name.split(":").last());
            if (pack) {
                foreach (const General *general, pack->findChildren<const General *>()) {
                    if (general->isTotallyHidden()||general_names.contains(general->objectName())) continue;
                    general_names << general->objectName();
                }
            }
        } else if (!general_names.contains(gen_name)) {
            general_names << gen_name;
        }
    }
    qsanShuffle(general_names);
    int index = 0;
    QList<QStringList> all_names;
	for (int i = 0; i < players.length(); i++) {
		QStringList names;
        for (int j = 0; j < 5; j++) {
            names << general_names.at(index);
            index++;
        }
        all_names << names;
    }
    startArrange(players, all_names);
    QStringList warm_backup, cool_backup;
    foreach (ServerPlayer *player, players) {
        if (player->getRole().startsWith("r")) {
            // Fixed by using setTag.
            player->setTag("XModeLeader", QVariant::fromValue(cool_leader));
            cool_backup.append(player->getTag("XModeBackup").toStringList());
        }
        else {
            player->setTag("XModeLeader", QVariant::fromValue(warm_leader));
            warm_backup.append(player->getTag("XModeBackup").toStringList());
        }
        player->removeTag("XModeBackup");
    }
    startArrange(QList<ServerPlayer *>() << warm_leader << cool_leader, QList<QStringList>() << warm_backup << cool_backup);
}

void RoomThreadXMode::startArrange(QList<ServerPlayer *> players, QList<QStringList> to_arrange)
{
    room->tryPause();
    QList<int> online_index;
    QList<ServerPlayer *> online;
    for (int i = 0; i < players.length(); i++) {
        ServerPlayer *player = players.at(i);
        if (player->isOnline()) {
            online << player;
            online_index << i;
        } else {
            const QString reason = player->hasFlag("Global_XModeGeneralSelected")
                ? QStringLiteral("for_xmode_backup") : QStringLiteral("for_xmode_arrange");
            QStringList selection;
            if (!room->m_aiDecisions->decidePersonaGeneralDraft(player, to_arrange.at(i), reason, 3, selection)) {
                selection = to_arrange.at(i);
                qsanShuffle(selection);
                selection = selection.mid(0, 3);
            }
            arrange(player, selection);
        }
    }
    if (online.isEmpty()) return;
    for (int i = 0; i < online.length(); i++) {
        online[i]->m_commandArgs = JsonUtils::toJsonArray(to_arrange.at(online_index.at(i)));
    }
    room->doBroadcastRequest(online, S_COMMAND_ARRANGE_GENERAL);
    for (int i = 0; i < online.length(); i++) {
        ServerPlayer *player = online[i];
        JsonArray clientReply = player->getClientReply().value<JsonArray>();
        if (player->m_isClientResponseReady && clientReply.size() == 3) {
            QStringList arranged;
            JsonUtils::tryParse(clientReply, arranged);
            arrange(player, arranged);
        } else {
            QStringList mutable_to_arrange = to_arrange.at(online_index.at(i));
            qsanShuffle(mutable_to_arrange);
            arrange(player, mutable_to_arrange.mid(0, 3));
        }
    }
}

void RoomThreadXMode::arrange(ServerPlayer* player, QStringList arranged)
{
    if (player->hasFlag("Global_XModeGeneralSelected")) {
        player->setFlags("-Global_XModeGeneralSelected");
        player->setTag("XModeBackup", QVariant::fromValue(arranged));
    }
    else {
        player->setGeneralName(arranged.first());
        player->setFlags("Global_XModeGeneralSelected");
        arranged.removeAt(0);
        player->setTag("XModeBackup", QVariant::fromValue(arranged));
    }
}

void RoomThreadXMode::assignRoles(const QStringList &roles, const QString &scheme)
{
    QStringList all_roles = roles, roleChoices = roles;
    roleChoices.removeDuplicates();
    QList<ServerPlayer *> new_players, abstained;
    for (int i = 0; i < 6; i++)
        new_players << nullptr;
    foreach (ServerPlayer *player, room->getPlayers()) {
        if (player->isOnline()) {
            QString role = room->askForRole(player, roleChoices, scheme);
            if (role != "abstain") {
                player->setRole(role);
                all_roles.removeOne(role);
                if (!all_roles.contains(role))
                    roleChoices.removeAll(role);
                for (int i = 0; i < 6; i++) {
                    if (roles[i] == role && new_players[i] == nullptr) {
                        new_players[i] = player;
                        break;
                    }
                }
                continue;
            }
        }
        abstained << player;
    }
    if (!abstained.isEmpty()) {
        qsanShuffle(abstained);
        for (int i = 0; i < 6; i++) {
            if (new_players[i] == nullptr) {
                new_players[i] = abstained.takeFirst();
                new_players[i]->setRole(roles[i]);
            }
        }
    }
    room->replacePlayerOrder(new_players);
}

// there are 3 scheme
// Normal: choose team1 or team2
// Random: assign role randomly
// AllRoles: select roles directly
void RoomThreadXMode::assignRoles(const QString &scheme)
{
    QStringList roles;
    roles << "lord" << "loyalist" << "rebel"
        << "renegade" << "rebel" << "loyalist";

    if (scheme == "Random") {
        qsanShuffle(roles);
        const QList<ServerPlayer *> players = room->getPlayers();
        for (int i = 0; i < roles.length(); i++)
            players.at(i)->setRole(roles.at(i));
    } else if (scheme == "AllRoles") {
        assignRoles(roles, scheme);
    } else {
        QStringList all_roles;
        all_roles << "leader1" << "guard1" << "guard2"
            << "leader2" << "guard2" << "guard1";
        assignRoles(all_roles, scheme);
        QMap<QString, QString> map;
        if (qsanRandomBounded(2) == 0) {
            map["leader1"] = "lord";
            map["guard1"] = "loyalist";
            map["leader2"] = "renegade";
            map["guard2"] = "rebel";
        } else {
            map["leader1"] = "renegade";
            map["guard1"] = "rebel";
            map["leader2"] = "lord";
            map["guard2"] = "loyalist";
        }
        foreach(ServerPlayer *player, room->getPlayers())
            player->setRole(map[player->getRole()]);
    }

    bool valid = true;
    QList<ServerPlayer *> players = room->getPlayers();
    do {
        qsanShuffle(players);
        valid = true;
        int total = players.length();
        for (int i = 0; i < total; i++) {
            int next = (i + 1) % total;
            int next2 = (next + 1) % total;
            if (players.at(i)->getRole().at(0) == players.at(next)->getRole().at(0)
                && players.at(i)->getRole().at(0) == players.at(next2)->getRole().at(0)) {
                valid = false;
                break;
            }
        }
    } while (!valid);
    room->replacePlayerOrder(players);

    foreach(ServerPlayer *player, players)
        room->revealRole(player);
}

