#include "gamerule.h"
#include "hegemony-mode.h"
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include "room.h"
#include "player-decision-service.h"
#include "engine.h"
#include "structs.h"
#include "settings.h"
#include "roomthread.h"
#include "wrapped-card.h"
#include "crashhandler.h"
#include "card-lifetime-manager.h"
#include "resolution-history.h"
#include "h-strategic-advantage.h"

class LinkedCardRule : public TriggerSkillV2
{
public:
    LinkedCardRule() : TriggerSkillV2(QStringLiteral("#linked-card-rule"))
    {
        global = true;
        frequency = Compulsory;
        events << CardsMoveOneTime;
    }

    bool collectTriggerContexts(TriggerEvent, Room *room, ServerPlayer *player, QVariant &data,
                                QList<SkillContext> &contexts) const override
    {
        if (!linkedOrigins(room, player, data.value<CardsMoveOneTimeStruct>()).isEmpty()) {
            SkillContext context;
            context.skill_name = objectName();
            context.owner = context.invoker = context.initiator = player;
            context.original_data = &data;
            contexts << context;
        }
        return true;
    }

    bool effect(TriggerEvent, Room *room, ServerPlayer *, SkillContext &context) const override
    {
        if (!context.original_data) return false;
        ServerPlayer *source = context.owner;
        const QStringList origins = linkedOrigins(room, source, context.original_data->value<CardsMoveOneTimeStruct>());
        if (origins.isEmpty()) return false;

        QScopedValueRollback<bool> resolving(room->m_resolvingLinkedCards, true);
        QStringList sections{QStringLiteral("link_card_dis"), source->objectName() + '=' + origins.join('+')};
        QList<CardsMoveStruct> moves;
        for (ServerPlayer *player : room->getAllPlayers()) {
            QList<int> ids;
            QStringList names;
            for (const Card *card : player->getHandcards()) {
                if (!card->isLinkedCard() || !player->canDiscard(player, card->getId())) continue;
                ids << card->getId();
                names << QString::number(card->getId());
            }
            if (ids.isEmpty()) continue;

            const CardMoveReason reason(CardMoveReason::S_REASON_DISCARD, player->objectName(),
                                        QStringLiteral("link_card"), QString());
            moves << CardsMoveStruct(ids, nullptr, Player::DiscardPile, reason);
            LogMessage log;
            log.type = QStringLiteral("$link_card_dis");
            log.from = player;
            log.card_str = names.join('+');
            sections << (player->objectName() + '=' + log.card_str);
            room->sendLog(log);
        }
        if (!moves.isEmpty()) room->moveCardsAtomic(moves, true);
        QVariant eventData = sections.join(':');
        room->getThread()->trigger(EventForDiy, room, source, eventData);
        return false;
    }

private:
    static QStringList linkedOrigins(Room *room, ServerPlayer *player, const CardsMoveOneTimeStruct &move)
    {
        if (!player || move.from != player || room->m_resolvingLinkedCards
            || move.reason.m_skillName == QLatin1String("link_card")) return {};
        const int reason = move.reason.m_reason;
        if ((reason & CardMoveReason::S_MASK_BASIC_REASON) != CardMoveReason::S_REASON_DISCARD
            && reason != CardMoveReason::S_REASON_USE && reason != CardMoveReason::S_REASON_RESPONSE)
            return {};

        QStringList ids;
        for (int i = 0; i < move.card_ids.size() && i < move.from_places.size(); ++i) {
            if (move.from_places.at(i) != Player::PlaceHand) continue;
            const int id = move.card_ids.at(i);
            const Card *card = id >= 0 ? room->getCard(id) : nullptr;
            if (card && card->isLinkedCard()) ids << QString::number(id);
        }
        return ids;
    }
};

const Skill *createLinkedCardRule(QObject *parent)
{
    auto *rule = new LinkedCardRule;
    rule->setParent(parent);
    return rule;
}

static void restoreSkillExecutionIdentity(Room *room, qint64 executionID,
                                          SkillContext &context, ServerPlayer *acceptedInvoker)
{
	SkillExecutionRegistry::Entry *entry = room ? room->findSkillExecution(executionID) : nullptr;
	if (!entry) return;
	const SkillContext identity = entry->immutableContextData.value<SkillContext>();
	context.skill_name = identity.skill_name;
	context.sourceRef = identity.sourceRef;
	context.activationRef = identity.activationRef;
	context.initiator = identity.initiator;
	context.instanceID = identity.instanceID;
	context.invoker = acceptedInvoker;
}

namespace {

enum class YingBianStage { Use, Targets, Response };

QString yingBianTag(const char *prefix, const Card *card)
{
    return QString::fromLatin1(prefix) + card->toString();
}

QStringList yingBianEffects(ServerPlayer *player, const Card *card)
{
    // Converted cards explicitly inherit material effects; ordinary cards keep
    // the engine-card identity check, so unrelated view-as skills gain nothing.
    QStringList effects = player->getTag(yingBianTag("YingBian_Effects_", card))
        .toString().split(',', Qt::SkipEmptyParts);
    const Card *original = Sanguosha->getEngineCard(card->getId());
    if (original && original->objectName() == card->objectName())
        effects << original->property("YingBianEffects").toString().split(',', Qt::SkipEmptyParts);

    // Retain the legacy composite ordering and execute each inherited entry once.
    static const QStringList order{"yb_canqu2", "yb_canqu1", "yb_kongchao3",
        "yb_kongchao2", "yb_kongchao1", "yb_fujia2", "yb_fujia1",
        "yb_zhuzhan2", "yb_zhuzhan1"};
    QStringList result;
    for (const QString &effect : order)
        if (effects.contains(effect)) result << effect;
    return result;
}

bool yingBianDirectlyEffective(ServerPlayer *player, const Card *card)
{
    return player->getMark("YingBianDirectlyEffective") > 0
        || player->getMark("YingBianDirectlyEffective" + card->objectName()) > 0
        || player->getTag(yingBianTag("YingBian_Direct_", card)).toBool();
}

bool askYingBianAssist(Room *room, const CardUseStruct &use, const QString &effect)
{
    QString pattern = use.card->isKindOf("TrickCard") ? "TrickCard"
        : use.card->isKindOf("EquipCard") ? "EquipCard" : "BasicCard";
    if (use.from->getMark("YingBian_Ext_zhuzhan_no_type") > 0) pattern = ".";
    QList<ServerPlayer *> helpers = room->getOtherPlayers(use.from);
    if (use.from->getMark("YingBian_Ext_zhuzhan_self") > 0) helpers.prepend(use.from);
    const QString reason = effect.startsWith("yb_zhuzhan") ? effect : "yb_zhuzhan1";
    for (ServerPlayer *helper : helpers) {
        if ((helper != use.from && use.to.contains(helper)) || !helper->canDiscard(helper, "h")) continue;
        // ChoiceMade is emitted inside askForDiscard. Publish both historical
        // names on the actual helper before that event, and restore nested asks.
        const QVariant oldAssist = helper->getTag("yb_zhuzhan_data");
        const QVariant oldTarget = helper->getTag("yb_zhuzhan2_data");
        const auto restore = qScopeGuard([helper, oldAssist, oldTarget] {
            if (oldAssist.isValid()) helper->setTag("yb_zhuzhan_data", oldAssist);
            else helper->removeTag("yb_zhuzhan_data");
            if (oldTarget.isValid()) helper->setTag("yb_zhuzhan2_data", oldTarget);
            else helper->removeTag("yb_zhuzhan2_data");
        });
        helper->setTag("yb_zhuzhan_data", QVariant::fromValue(use));
        helper->setTag("yb_zhuzhan2_data", QVariant::fromValue(use));
        if (room->askForDiscard(helper, reason, 1, 1, true, false,
                "yb_zhuzhan-discard:" + use.card->objectName(), pattern)) return true;
    }
    return false;
}

void addYingBianTarget(Room *room, CardUseStruct &use, const QString &effect)
{
    if (!use.from->isAlive()) return;
    QList<ServerPlayer *> candidates = room->getCardTargets(use.from, use.card, use.to);
    if (candidates.isEmpty()) return;
    use.from->setTag(effect + "_data", QVariant::fromValue(use));
    ServerPlayer *target = nullptr;
    if (use.card->isKindOf("Collateral")) {
        QStringList targets{use.card->toString()};
        for (ServerPlayer *existing : use.to) targets << existing->objectName();
        room->setPlayerProperty(use.from, "extra_collateral", targets.join('+'));
        room->askForUseCard(use.from, "@@extra_collateral", "@qiaoshui-add:::collateral");
        target = use.from->getTag("ExtraCollateralTarget").value<ServerPlayer *>();
        use.from->removeTag("ExtraCollateralTarget");
    } else {
        target = room->askForPlayerChosen(use.from, candidates, effect,
            effect + "-add:" + use.card->objectName(), true);
    }
    if (!target) return;
    LogMessage log;
    log.type = "#QiaoshuiAdd";
    log.from = use.from;
    log.to << target;
    log.card_str = use.card->toString();
    log.arg = effect;
    room->sendLog(log);
    room->doAnimate(QSanProtocol::S_ANIMATE_INDICATE, use.from->objectName(), target->objectName());
    use.to << target;
    room->sortByActionOrder(use.to);
}

void applyYingBianEffect(Room *room, CardUseStruct &use, const QString &effect)
{
    if (effect == "yb_fujia1") {
        LogMessage log;
        log.type = "#FuJia1NoRespond";
        log.from = use.from;
        log.card_str = use.card->toString();
        log.arg = effect;
        room->sendLog(log);
        if (!use.no_respond_list.contains("_ALL_TARGETS")) use.no_respond_list << "_ALL_TARGETS";
    } else if (effect == "yb_fujia2") {
        if (use.to.size() <= 1) return;
        use.from->setTag("yb_fujia2_data", QVariant::fromValue(use));
        ServerPlayer *target = room->askForPlayerChosen(use.from, use.to, effect,
            effect + "-reduce:" + use.card->objectName(), true);
        if (!target) return;
        LogMessage log;
        log.type = "#QiaoshuiRemove";
        log.from = use.from;
        log.to << target;
        log.card_str = use.card->toString();
        log.arg = effect;
        room->sendLog(log);
        room->doAnimate(QSanProtocol::S_ANIMATE_INDICATE, use.from->objectName(), target->objectName());
        use.to.removeOne(target);
    } else if (effect == "yb_kongchao1") {
        use.from->drawCards(1, effect);
    } else if (effect == "yb_kongchao2") {
        if (use.whocard && use.whocard->getTypeId() > 0
            && !use.whocard->isKindOf("DelayedTrick") && room->CardInPlace(use.whocard, Player::PlaceTable))
            room->obtainCard(use.from, use.whocard);
    } else if (effect == "yb_canqu1") {
        room->setCardFlag(use.card, "yb_canqu1_add_damage");
    } else if (effect == "yb_zhuzhan1") {
        room->setCardFlag(use.card, "yb_zhuzhan1_buff");
    } else {
        addYingBianTarget(room, use, effect);
    }
}

void resolveYingBianEffects(Room *room, CardUseStruct &use, YingBianStage stage)
{
    if (!use.from || !use.card || use.card->isKindOf("SkillCard")) return;
    const QStringList effects = yingBianEffects(use.from, use.card);
    if (effects.isEmpty()) return;
    const bool directly = yingBianDirectlyEffective(use.from, use.card);
    const bool allAssist = use.from->getMark("YingBian_Ext_all_as_zhuzhan") > 0;
    // Conditions belong to this resolution point; an earlier inherited draw
    // must not change whether a later effect met the same card's condition.
    const bool kongchao = use.from->isKongcheng();
    const bool canqu = use.from->getHp() == 1;
    bool fujia = false;
    if (!directly && !allAssist && stage == YingBianStage::Use
        && (effects.contains("yb_fujia1") || effects.contains("yb_fujia2"))) {
        fujia = true;
        for (ServerPlayer *other : room->getAlivePlayers())
            if (other->getHandcardNum() > use.from->getHandcardNum()) { fujia = false; break; }
    }
    bool assistAsked = false;
    bool assisted = false;
    for (const QString &effect : effects) {
        const bool needsAssist = allAssist || effect.startsWith("yb_zhuzhan");
        if (stage == YingBianStage::Response) {
            // Pure response-use has no mutable target list; retain its existing
            // draw/obtain effects, including explicitly inherited material data.
            if (effect != "yb_kongchao1" && effect != "yb_kongchao2") continue;
        } else if (needsAssist != (stage == YingBianStage::Targets)) {
            continue;
        }
        if (!use.from->isAlive()) break;
        bool eligible = directly;
        if (!eligible && needsAssist) {
            // A composite card is assisted once; replacing its conditions must
            // preserve every original effect rather than turn them into one buff.
            if (!assistAsked) {
                assistAsked = true;
                assisted = askYingBianAssist(room, use, effect);
            }
            eligible = assisted;
        } else if (!eligible && effect.startsWith("yb_fujia")) {
            eligible = fujia;
        } else if (!eligible && effect.startsWith("yb_kongchao")) {
            eligible = kongchao;
        } else if (!eligible && effect.startsWith("yb_canqu")) {
            eligible = canqu;
        }
        if (eligible) applyYingBianEffect(room, use, effect);
    }
}

void clearYingBianEffects(Room *room, ServerPlayer *player, const Card *card)
{
    if (!player || !card) return;
    const QString effectsTag = yingBianTag("YingBian_Effects_", card);
    if (player->getTag(effectsTag).isValid()
        && player->getMark("YingBianDirectlyEffective" + card->objectName()) > 0)
        room->removePlayerMark(player, "YingBianDirectlyEffective" + card->objectName());
    player->removeTag(effectsTag);
    player->removeTag(yingBianTag("YingBian_Direct_", card));
}

} // namespace

bool GameRule::setYingBianEffectsForCard(ServerPlayer *player, const Card *card,
                                       const QList<int> &materialIds, bool directly)
{
    if (!player || !card) return false;
    QList<int> ids;
    QSet<int> seenIds;
    const auto appendId = [&ids, &seenIds](int id) {
        if (id < 0 || seenIds.contains(id)) return;
        seenIds.insert(id);
        ids << id;
    };
    for (int id : materialIds) appendId(id);
    if (ids.isEmpty())
        for (int id : card->getSubcards()) appendId(id);
    if (ids.isEmpty()) appendId(card->getEffectiveId());

    // Material lookup, composition and per-use state are rules, not Lua glue.
    // Preserve metadata order here; the shared resolver owns effect support
    // and execution order, so callers do not maintain a second effect table.
    QStringList effects;
    QSet<QString> seenEffects;
    for (int id : ids) {
        const Card *material = Sanguosha->getEngineCard(id);
        if (!material) continue;
        const QStringList inherited = material->property("YingBianEffects")
            .toString().split(',', Qt::SkipEmptyParts);
        for (const QString &effect : inherited) {
            if (seenEffects.contains(effect)) continue;
            seenEffects.insert(effect);
            effects << effect;
        }
    }
    if (effects.isEmpty()) return false;
    player->setTag(yingBianTag("YingBian_Effects_", card), effects.join(','));
    player->setTag(yingBianTag("YingBian_Direct_", card), directly);
    return true;
}

bool GameRule::beginsNormalRound(Room *room, ServerPlayer *player)
{
    return room && player && !room->getAlivePlayers().isEmpty()
        && !room->getTag("Global_ExtraTurn" + player->objectName()).toBool()
        && player == room->getAlivePlayers().first()
        && player->getMark("TurnLengthCount") < room->getTag("TurnLengthCount").toInt() + 1;
}

GameRule::GameRule(QObject *)
    : TriggerSkill("game_rule")
{
    //@todo: this setParent is illegitimate in QT and is equivalent to calling
    // setParent(nullptr). So taking it off at the moment until we figure out
    // a way to do it.
    //setParent(parent);

    events << GameReady
		<< TurnStart << EventPhaseStart << EventPhaseProceeding << EventPhaseChanging
        << ChangeSlash
        << PreCardUsed << CardUsed << TargetSpecifying << CardFinished << CardEffected
        << PreCardResponded << CardResponded << PostCardResponded
        << TrickCardCanceling
        << HpChanged
        << EventLoseSkill << EventAcquireSkill
        << AskForPeaches << AskForPeachesDone << Death << BuryVictim << GameOverJudge
        << SlashHit << SlashEffected << SlashProceed
        << ConfirmDamage << DamageCaused << DamageDone << DamageComplete
        << StartJudge << FinishRetrial << FinishJudge
        << ChoiceMade
        << BeforeCardsMove
        << CardsMoveOneTime;
}

bool GameRule::triggerable(const ServerPlayer *) const
{
    return true;
}

int GameRule::getPriority(TriggerEvent) const
{
    return -1;
}

void GameRule::onPhaseProceed(ServerPlayer *player,Room *room) const
{
    switch (player->getPhase()) {
    case Player::PhaseNone: {
        //Q_ASSERT(false);
    }
    case Player::RoundStart:{
        break;
    }
    case Player::Start: {
        break;
    }
    case Player::Judge: {
		QList<const Card *> tricks = player->getJudgingArea();
        while (tricks.length()>0&&player->isAlive()) {
            const Card *trick = tricks.takeLast();
			if(room->getCardPlace(trick->getId())!=Player::PlaceDelayedTrick) continue;
            CardMoveReason reason(CardMoveReason::S_MASK_BASIC_REASON,player->objectName(),trick->getSkillName(),"delayed_effect");
			reason.m_extraData = QVariant::fromValue(trick);
            room->moveCardTo(trick,nullptr,Player::PlaceTable,reason,true);
            room->getThread()->delay(Config.S_JUDGE_LONG_DELAY);
            if (!room->cardEffect(trick, nullptr, player))
                trick->onNullified(player);
            // XXY freeChain boundary: finish the whole delayed trick first.
            room->flushHegemonyReveals();
        }
        break;
    }
    case Player::Draw: {
        int num = 2;
        if(player->getMark("@extra_turn")<1) {
            if(room->getMode()=="02_1v1"||room->getMode()=="04_2v2"){
				if(!room->getTag("Global_FirstRound").toBool()) num--;
				room->setTag("Global_FirstRound",true);
			}
        }
		player->drawCards(num,"draw_phase");
		room->flushHegemonyReveals();
		/*QVariant data = num;
        room->getThread()->trigger(DrawNCards,room,player,data);
        if(data.toInt()>0) player->drawCards(data.toInt(),"draw_phase");
        room->getThread()->trigger(AfterDrawNCards,room,player,data);*/
        break;
    }
    case Player::Play: {
        const bool sample = room->getThread() && room->getThread()->m_sampleOpening;
        if (sample) qInfo() << "OPENING_PLAY_BEGIN" << player->getSeat();
		player->removeTag("AI_FailedUse");
		for (int i = 0; i < 9; i++){// Prevent unbounded prompting.
            if(!player->isAlive()) break;
			CardUseStruct card_use;
            bool personalSlash = false;
            room->m_playerDecisions->activate(player, card_use, &personalSlash);
            if (sample) qInfo() << "OPENING_ACTIVATE" << player->getSeat() << "selected" << bool(card_use.card);
            if(card_use.card==nullptr) break;
            Room::PersonalStyleUse styleUse;
            if (personalSlash)
                styleUse = {player, card_use.card->getRealCard(), card_use.to};
            QScopedValueRollback<Room::PersonalStyleUse *> styleScope(room->m_personalStyleSlash,
                personalSlash ? &styleUse : nullptr);
			if(room->useCard(card_use,true)) {
                if (sample) qInfo() << "OPENING_USE_RETURNED" << player->getSeat();
				i = 0;
			} else {
				// Activate supplies only turnUse[0]; if areCardTargetsLegal/validate rejects it, retries waste nine attempts before discarding.
				QStringList failed = player->getTag("AI_FailedUse").toStringList();
				const QString key = card_use.card->toString();
				if (!failed.contains(key))
					failed << key;
				player->setTag("AI_FailedUse", failed);
				if (!card_use.card->isVirtualCard())
					room->setCardFlag(card_use.card, "AI_FailedUse");
			}
			// Grant reveal rewards before the next play request, after useCard returns.
			room->flushHegemonyReveals();
		}
		player->removeTag("AI_FailedUse");
        if (sample) qInfo() << "OPENING_PLAY_END" << player->getSeat();
        break;
    }
    case Player::Discard: {
        // Resolve the authoritative hand limit once for this discard phase.
        const int maximum = Config.EnableHegemony ? player->getMaxCards(MaxCardsType::Normal) : player->getMaxCards();
        int num = player->getHandcardNum() - maximum;
        if (Config.EnableHegemony) {
            const QList<QPair<QString, QString>> markers{{"@halfmaxhp", "heg_halfmaxhp"}, {"@careerist", "heg_careerman"}};
            for (const auto &marker : markers) {
                if (num <= 0 || player->getMark(marker.first) <= 0) continue;
                if (room->askForChoice(player, marker.second, "yes+no", QVariant(), QString(),
                                       marker.second == "heg_careerman" ? "@careerman-use" : "@halfmaxhp-use") == "yes") {
                    room->removePlayerMark(player, marker.first);
                    room->addMaxCards(player, 2, true, marker.second, player);
                    num -= 2;
                }
            }
        }
		foreach (const Card *c,player->getHandcards()) {
			if(num>0&&player->isCardLimited(c,Card::MethodIgnore))
				num--;
		}
        if(num>0) room->askForDiscard(player,"gamerule",num,num);
        break;
    }
    case Player::Finish: {
        break;
    }
    case Player::NotActive:{
        break;
    }
    }
}

bool GameRule::trigger(TriggerEvent triggerEvent,Room *room,ServerPlayer *player,QVariant &data) const
{
    if(room->getTag("SkipGameRule").toInt()==(int)triggerEvent) {
        room->removeTag("SkipGameRule");
        return false;
    }
    HStrategicAdvantagePackage::recordCardRules(triggerEvent, room, player, data);
    switch (triggerEvent) {
    case GameReady: {// Handle global events
		if(player) break;
		// Register the total player count for crash summaries; RoundStart records the round later.
		CrashHandler::setGameStats(room->getPlayers().length(), 0);
		room->initializeReplayRecordPath();
		ServerPlayer *lord = room->getLord();
		if(room->getMode()=="04_boss") {
			int difficulty = Config.value("BossModeDifficulty").toInt();
			if((difficulty & (1 << GameRule::BMDIncMaxHp))>0) {
				foreach (ServerPlayer *p,room->getPlayers()) {
					if(p==lord) continue;
					room->safeSetPlayerProperty(p,"maxhp",p->getMaxHp()+2);
					room->safeSetPlayerProperty(p,"hp",p->getHp()+2);
					room->broadcastProperty(p,"maxhp");
					room->broadcastProperty(p,"hp");
				}
			}
		}else if(room->getMode()=="03_1v2"&&lord)
			room->handleAcquireDetachSkills(lord,"feiyang|bahu");
		foreach (ServerPlayer *p,room->getAlivePlayers()) {
			const General *general = p->getGeneral();
			//Q_ASSERT(general != nullptr);
			if(general->getKingdoms().contains("+"))
				room->setPlayerProperty(p,"kingdom",room->askForKingdom(p,general->objectName() + "_ChooseKingdom")); 
			if(p->getKingdom()=="demon")
				room->setPlayerProperty(p,"kingdom",room->askForKingdom(p,"gamerule_demon"));
			else if(Sanguosha->getBanPackages().contains("Godlailailai")){
				if(p->getKingdom()=="god"&&p->getGeneralName() != "anjiang"
					&& !p->getGeneralName().startsWith("boss_")&&!room->getScenario())
					room->setPlayerProperty(p,"kingdom",room->askForKingdom(p,"gamerule_god"));
			}
			foreach (const Skill *skill,p->getVisibleSkillList()) {
				// Hegemony reward marks are granted by rewardReveal(), not at
				// GameReady.  Initialising them here creates a spendable token
				// before the corresponding reveal milestone has happened.
				const bool deferredHegemonyReward = Config.EnableHegemony
					&& (skill->objectName() == QLatin1String("heg_firstshow")
						|| skill->objectName() == QLatin1String("heg_halfmaxhp")
						|| skill->objectName() == QLatin1String("heg_companion")
						|| skill->objectName() == QLatin1String("heg_careerman"));
				if(!deferredHegemonyReward && skill->isLimitedSkill()&&(!skill->isLordSkill()||p->hasLordSkill(skill,true))) {
					QList<ServerPlayer *> viewers;
					if (Config.EnableHegemony && !p->hasShownSkill(skill)) viewers << p;
					room->setPlayerMark(p,skill->getLimitMark(),1,viewers);
				}
                if(skill->getFrequency() == Skill::Club && !skill->getClubName().isEmpty()
                    && (!skill->isLordSkill() || p->hasLordSkill(skill->objectName())))
                    p->addClub(skill->getClubName());
			}
		}
		if(room->getMode()=="06_ol") {
			foreach (ServerPlayer *p,room->getAlivePlayers()) {
				foreach (int id,room->getDrawPile()) {
					const Card *c = Sanguosha->getCard(id);
					if((c->objectName()=="god_horse"&&p->getGeneralName().endsWith("shencaocao"))
						|| (c->objectName()=="god_sword"&&p->getGeneralName().endsWith("shenzhaoyun"))
						|| (c->objectName()=="god_hat"&&p->getGeneralName().endsWith("shensimayi"))
						|| (c->objectName()=="god_diagram"&&p->getGeneralName().endsWith("shenzhugeliang"))
						|| (c->objectName()=="god_qin"&&p->getGeneralName().endsWith("shenzhouyu"))
						|| (c->objectName()=="god_pao"&&p->getGeneralName().endsWith("shenlvmeng"))
						|| (c->objectName()=="god_halberd"&&p->getGeneralName().endsWith("shenlvbu"))
						|| (c->objectName()=="god_double_sword"&&p->getGeneralName().endsWith("shenliubei"))
						|| (c->objectName()=="god_deer"&&p->getGeneralName().endsWith("shenluxun"))
						|| (c->objectName()=="god_bow"&&p->getGeneralName().endsWith("shenganning"))
						|| (c->objectName()=="god_axe"&&p->getGeneralName().endsWith("shenzhangliao"))
						|| (c->objectName()=="god_edict"&&p->getGeneralName().endsWith("shencaopi"))
						|| (c->objectName()=="god_ship"&&p->getGeneralName().endsWith("shensunquan"))
						|| (c->objectName()=="god_headdress"&&p->getGeneralName().endsWith("shenzhenji"))
						|| (c->objectName()=="god_blade"&&p->getGeneralName().endsWith("shenguanyu"))) {
						room->moveCardTo(c,p,Player::PlaceEquip,CardMoveReason(CardMoveReason::S_REASON_PUT,p->objectName(),"gamerule",""));
					}
				}
			}
			/*int n = 1;
			foreach (ServerPlayer *p,room->getPlayers()) {
				Player *peo = (Player *)p;
				if(n>1) {
					peo->setSeat(n);
					++n;
				} else if(p->getRole()=="rebel") {
					peo->setSeat(n);
					++n;
				} else
					room->addPlayerMark(p,"stop");
			}
			foreach (ServerPlayer *p,room->getPlayers()) {
				Player *peo = (Player *)p;
				if(n==7) {
					break;
				} else if(n>1) {
					peo->setSeat(n);
					++n;
				}
			}*/
		}
		/*if(room->getMode()=="05_ol") {
			int n = 1;
			foreach (ServerPlayer *p,room->getPlayers()) {
				Player *peo = (Player *)p;
				if(n>1) {
					peo->setSeat(n);
					++n;
				} else if(p->getRole()=="rebel") {
					peo->setSeat(n);
					++n;
				} else
					room->addPlayerMark(p,"stop");
			}
			foreach (ServerPlayer *p,room->getPlayers()) {
				Player *peo = (Player *)p;
				if(n==6) {
					break;
				} else if(n>1) {
					peo->setSeat(n);
					++n;
				}
			}
		}*/
		QList<int> n_list;
		room->setTag("FirstRound",true);
		bool kof_mode = room->getMode()=="02_1v1"&&Config.value("1v1/Rule","2013").toString() != "Classical";
		foreach (ServerPlayer *p,room->getAlivePlayers()) {
			QVariant draw_data = kof_mode ? p->getMaxHp() : 4;
			if(room->getMode()=="06_ol"&&p->isLord())
				draw_data = 8;
			else if((room->getMode()=="05_ol"&&p->getRole()=="rebel")||(room->getMode()=="04_2v2"&&p==room->getAlivePlayers().last()))
				draw_data = 5;
			//room->getThread()->trigger(DrawInitialCards,room,p,draw_data);
			n_list << draw_data.toInt();
		}
		room->drawCards(room->getAlivePlayers(),n_list,"InitialHandCards");

		kof_mode = Config.value("EnableSPConvert",true).toBool()&&isNormalGameMode(Config.GameMode.mode_id);
		foreach (ServerPlayer *p,room->getAlivePlayers()){
			//p->setProperty("InitialHandCards",ListI2V(p->handCards()));
			if(kof_mode&&Sanguosha->spConvertPairs().contains(p->getGeneralName())){
				QStringList choicelist;
				foreach (QString to_gen,Sanguosha->spConvertPairs().values(p->getGeneralName())) {
					if(Config.value("Banlist/Roles").toStringList().contains(to_gen)) continue;
					const General *gen = Sanguosha->getGeneral(to_gen);
					if(gen&&!Sanguosha->getBanPackages().contains(gen->getPackage()))
						choicelist << to_gen;
				}
				if(choicelist.isEmpty()) continue;/*
				QString choice = choicelist.join("\\,\\");
				if(choicelist.length() >= 2)
					choice.replace("\\,\\" + choicelist.last(),"\\or\\" + choicelist.last());*/
				if(p->askForSkillInvoke("sp_convert","sp:"+choicelist.last(),false)) {
					QString to_cv = room->askForGeneral(p,choicelist);
					room->changeHero(p,to_cv,true,false,false);
				}
			}
		}

		/*int i = 0;
		foreach (ServerPlayer *p,room->getAlivePlayers()) {
			QVariant _nlistati = n_list.at(i);
			room->getThread()->trigger(AfterDrawInitialCards,room,p,_nlistati);
			i++;
		}*/
		room->setTag("FirstRound",false);
        int started = 0;
        const auto startingSeats = room->getAllPlayers();
        auto *thread = room->getThread();
        RoomThread::SeatBroadcast start(thread, GameStart, startingSeats.size());
        for (ServerPlayer *p : startingSeats) {
            QVariant startData;
            start.notify(p, startData);
            if (thread->m_sampleOpening && !thread->suppressOptionalDispatch() && !thread->isCascadeCancelled()
                && (++started == 1 || started % 50 == 0))
                qInfo() << "OPENING_GAME_START" << started << "steps" << thread->m_dispatchBudget.steps();
            QString activeSkills = p->property("preselection_active_skills").toString();
            if (!activeSkills.isEmpty()) {
                foreach (QString skName, activeSkills.split(",")) {
                    const TriggerSkill *skill = Sanguosha->getTriggerSkill(skName);
                    if (skill) {
                        room->getThread()->addTriggerSkill(skill);
                    }
                }
            }
		}
		//room->getThread()->trigger(GameStart,room,room->getCurrent());
		foreach (int id,room->getDrawPile())
			room->setCardFlag(id,"-visible");
        break;
    }
    case TurnStart: {
        LogMessage log;
        log.type = "$AppendSeparator";
		room->sendLog(log);
        // Open before Global_TurnCount grows, so a clear epoch derived from the count
        // never runs ahead of the clears. The guard closes a turned-over or broken turn.
        player->setTurnLifecycle(true, true);
        const auto closeTurn = qScopeGuard([player] { player->setTurnLifecycle(false, false); });
        room->addPlayerMark(player,"Global_TurnCount");
        room->setPlayerMark(player,"damage_point_round",0);

        if(room->getTag("Global_ExtraTurn" + player->objectName()).toBool())
			room->addPlayerMark(player,"@extra_turn");
		else if(player==room->getAlivePlayers().first()) {
			QVariant rsdata = room->getTag("TurnLengthCount").toInt()+1;
            if(beginsNormalRound(room, player)){
				room->setTag("TurnLengthCount",rsdata);
				room->doBroadcastNotify(QSanProtocol::S_COMMAND_ADD_ROUND,rsdata);
				// Register the number of rounds played.
				CrashHandler::setGameStats(room->getPlayers().length(), rsdata.toInt());
				if (room->historyRecordingEnabled()) {
					room->resolutionHistory().beginRound({
						{QStringLiteral("round"), rsdata.toInt()},
						{QStringLiteral("first_player"), player->objectName()}
					});
				}
				foreach (ServerPlayer *p,room->getAllPlayers()){
					p->setMark("TurnLengthCount",rsdata.toInt());
					room->getThread()->trigger(RoundStart,room,p,rsdata);
				}
				//room->getThread()->trigger(RoundStart,room,room->getCurrent(),rsdata);
			}
			if(room->getMode()=="04_boss"&&player->isLord()) {
				int rs = rsdata.toInt(),level = room->getTag("BossModeLevel").toInt();
				if(level+rs==1) room->doLightbox("BossLevelA\\ 1 \\BossLevelB",2000,100);
				room->addPlayerMark(player,"BossTurnCount");
				rs = player->getMark("BossTurnCount");
				log.type = "#BossTurnCount";
				log.from = player;
				log.arg = QString::number(rs);
				room->sendLog(log);
				if(level < Config.BossLevel&&rs>Config.value("BossModeTurnLimit",70).toInt())
					room->gameOver("lord");
			}
        }
        if(player->faceUp()) {
            room->addPlayerMark(player,"Global_TurnCount2");  // This counts actual turns; being turned over does not increment it.
			QVariant rsdata = room->getTag("TurnLengthCount");
            room->getThread()->trigger(TurnStarted,room,player,rsdata);
            player->play();
        } else
            player->turnOver();

		room->processScheduledExtraTurns();

        if(room->getTag("Global_ExtraTurn"+player->objectName()).toBool())
            room->removePlayerMark(player,"@extra_turn");
		else if(player->getNextAlive()==room->getAlivePlayers().first()) {
			QVariant rsdata = room->getTag("TurnLengthCount");
			if(player->getMark("TurnLengthCount")==rsdata.toInt()){
				foreach (ServerPlayer *p,room->getAllPlayers())
					room->getThread()->trigger(RoundEnd,room,p,rsdata);
				if (room->historyRecordingEnabled())
					room->resolutionHistory().endRound(QStringLiteral("completed"));
				//room->getThread()->trigger(RoundEnd,room,room->getCurrent(),rsdata);
				foreach (ServerPlayer *p,room->getAlivePlayers()) {
					foreach (QString mark,p->getMarkNames()) {
						if(mark.endsWith("_lun"))
							room->setPlayerMark(p,mark,0);
					}
					foreach (const Card *c,p->getHandcards() + p->getEquips()) {
						foreach (QString flag,c->getFlags()) {
							if(flag.endsWith("_lun"))
								room->setCardTip(c->getId(),"-" + flag);
						}
					}
				}
			}
		}
        break;
    }
    case EventPhaseStart: {
        if(player->getPhase()==Player::RoundStart)
            player->breakYinniState();
		else if(player->getPhase()==Player::NotActive){
			
		}
        break;
    }
    case EventPhaseProceeding: {
        onPhaseProceed(player,room);
        break;
    }
    case EventPhaseChanging: {
        PhaseChangeStruct change = data.value<PhaseChangeStruct>();
		//ServerPlayer *current = room->getCurrent();
        if(change.to==Player::RoundStart) {
            QStringList lose;
			foreach (QString str,player->getTag("NextTurnSkill").toStringList()) {
				foreach (QString sk,player->getTag(str).toStringList()) {
					if(player->hasSkill(sk,true)) lose << "-" + sk;
				}
				player->removeTag(str);
			}
			player->removeTag("NextTurnSkill");
            room->handleAcquireDetachSkills(player,lose);
		}else if(change.to==Player::NotActive) {
        player->setTurnLifecycle(false, false);
        for (ServerPlayer *target : room->getPlayers()) {
            if (target->getMark("command4_effect") > 0) {
                room->setPlayerMark(target, "command4_effect", 0);
                room->removeSkillInvalidity(target, "all", target->objectName(), "heg_command4");
                room->removePlayerCardLimitationByReason(target, "heg_command4");
                for (ServerPlayer *other : room->getAlivePlayers()) {
                    room->filterCards(other, other->getCards("he"), true);
                    other->refreshUIState(true);
                }
            }
            if (target->getMark("command5_effect") > 0) room->setPlayerMark(target, "command5_effect", 0);
        }
            room->setPlayerFlag(player,".");
            room->clearPlayerCardLimitation(player,true);
			LogMessage log;
			foreach (ServerPlayer *p,room->getAllPlayers()) {
				room->addPlayerHistory(p,".");
				if(p->getMark("drank")>0) {
					room->setPlayerMark(p,"drank",0);
					if(p->getMark("drank")<1)
						log.to << p;
				}
                foreach (QString mark,p->getMarkNames()) {
                    if(mark.endsWith("-Clear")||mark.endsWith("-PlayClear")
						||(player==p&&(mark.endsWith("-SelfClear")||mark.endsWith("-SelfPlayClear"))))
                        room->setPlayerMark(p,mark,0);
                }
				if(p->property("Suijiyingbian").toString()!="")
					room->setPlayerProperty(p,"Suijiyingbian","");
                foreach (const Card *c,p->getHandcards() + p->getEquips()) {
                    foreach (QString flag,c->getFlags()) {
                        if(flag.endsWith("-Clear")||(player==p&&flag.endsWith("-SelfClear")))
                            room->setCardFlag(c,"-"+flag);
                    }
                    if(c->getSkillName()=="suijiyingbian"||(p==player&&c->getSkillName()=="wangmeizhike"))
						room->filterCards(p,QList<const Card*>() << c,true);
                }
            }
            if(log.to.length()>0){
				log.from = player;
				log.type = "#UnsetDrankEndOfTurn";
				room->sendLog(log);
			}
			foreach (QString sk,player->getTag("god_speelSkills").toStringList()){
				room->removePlayerMark(player,"&god_speel+:+"+sk);
				room->removePlayerMark(player,"Qingcheng"+sk);
			}
			player->removeTag("god_speelSkills");

			QStringList lose;
			foreach (QString str,player->getTag("OneTurnSkill").toStringList()) {
				foreach (QString sk,player->getTag(str).toStringList())
					if(player->hasSkill(sk,true)) lose << "-" + sk;
				player->removeTag(str);
			}
			player->removeTag("OneTurnSkill");
			room->handleAcquireDetachSkills(player,lose);
        } else if(change.from==Player::Play||change.to==Player::Play) {
            int ana = player->usedTimes("Analeptic");
            room->addPlayerHistory(player,".");
            if(ana>0) room->addPlayerHistory(player,"Analeptic",ana);
            if(change.to==Player::Play)
				room->setPlayerMark(player,"damage_point_play_phase",0);
			else{
				player->setTurnLifecycle(player->isTurnOpen(), false);
				foreach (ServerPlayer *p,room->getAlivePlayers()) {
					foreach (QString mark,p->getMarkNames()) {
						if(mark.endsWith("-PlayClear")||(player==p&&mark.endsWith("-SelfPlayClear")))
							room->setPlayerMark(p,mark,0);
					}
				}
			}
        }
        static const QMap<Player::Phase, QString> phaseClearMap = {
            {Player::RoundStart, "RoundStartClear"},
            {Player::Start, "StartClear"},
            {Player::Judge, "JudgeClear"},
            {Player::Draw, "DrawClear"},
            {Player::Play, "PlayClear"},
            {Player::Discard, "DiscardClear"},
            {Player::Finish, "FinishClear"}
        };
        QString phaseClear = phaseClearMap.value(change.from);
        if (!phaseClear.isEmpty()) {
            foreach (ServerPlayer *p,room->getAlivePlayers()) {
                foreach (QString mark,p->getMarkNames()) {
                    if(mark.endsWith("-"+phaseClear)||(player==p&&mark.endsWith("-Self"+phaseClear)))
                        room->setPlayerMark(p,mark,0);
                }
            }
        }
        break;
    }
    case ChangeSlash: {
        if (Config.EnableHegemony) break; // Hidden faction is god; it must not produce identity-mode god cards.
		CardUseStruct card_use = data.value<CardUseStruct>();
		if(card_use.from->getKingdom()=="god"&&card_use.card->objectName()=="slash"&&!Sanguosha->getBanPackages().contains("Godlailailai")){
			Card *gs = Sanguosha->cloneCard("_god_slash");
			gs->setSkillName("_god_effect");
			gs->addSubcard(card_use.card);
			gs->deleteLater();
			card_use.changeCard(gs);
			data.setValue(card_use);
		}/*
		int n = card_use.from->getMark("drank");
		if(n>0) {
			card_use.card->setTag("drank",n);
			room->setCardFlag(card_use.card,"drank");
			room->setPlayerMark(card_use.from,"drank",0);
		}*/
        break;
    }
    case PreCardUsed: {
		CardUseStruct card_use = data.value<CardUseStruct>();
		if(card_use.from->hasFlag("Global_ForbidSurrender")) {
			card_use.from->setFlags("-Global_ForbidSurrender");
			room->doNotify(card_use.from,QSanProtocol::S_COMMAND_ENABLE_SURRENDER,true);
		}
		QString cardName = card_use.card->objectName();
		
		if(card_use.card->hasFlag("JINGYIN")){}
		else if(card_use.card->hasFlag("YUANBEN")) card_use.from->broadcastSkillInvoke(cardName);
		else card_use.from->broadcastSkillInvoke(card_use.card);
		
		if(player->hasFlag("CurrentPlayer")&&(card_use.card->isKindOf("BasicCard")||card_use.card->isNDTrick())){
			foreach (int id,((Player*)player)->getHandPile()+player->handCards()) {
				if(card_use.card->getSubcards().contains(id)) continue;
				const Card *c = Sanguosha->getCard(id);
				if(c->isKindOf("Suijiyingbian")||c->getSkillName()=="suijiyingbian"){
					Card *clone = Sanguosha->cloneCard(cardName,c->getSuit(),c->getNumber());
					clone->setSkillName("suijiyingbian");
					WrappedCard *w_card = Sanguosha->getWrappedCard(id);
					w_card->takeOver(clone);
					room->notifyUpdateCard(player,id,w_card);
				}
			}
			room->setPlayerProperty(player,"Suijiyingbian",cardName);
		}
		
		if(cardName=="slash"){
			if(card_use.card->isRed()) cardName = "slash_red";
			else if(card_use.card->isBlack()) cardName = "slash_black";
		}
		if(QFile::exists("image/system/emotion/"+cardName+"/0.png"))
			room->setEmotion(player,cardName);
		else if(cardName.contains("slash"))
			room->setEmotion(player,"slash");
        break;
    }
    case CardUsed: {
		CardUseStruct card_use = data.value<CardUseStruct>();
        const bool donorSlash = Config.EnableHegemony && card_use.from && card_use.card->isKindOf("Slash");
        const QString jinkKey = QStringLiteral("Jink_") + card_use.card->toString();
        const QVariant jinkBackup = donorSlash ? card_use.from->getTag(jinkKey) : QVariant();
        auto restoreDonorJink = qScopeGuard([&]() {
            if (!donorSlash) return;
            if (jinkBackup.isValid()) card_use.from->setTag(jinkKey, jinkBackup);
            else card_use.from->removeTag(jinkKey);
        });
        if (donorSlash) card_use.from->removeTag(jinkKey);

		if(card_use.m_isOwnerUse&&card_use.from->hasSkill(card_use.card->getSkillName(false),true))
			room->notifySkillInvoked(card_use.from,card_use.card->getSkillName(false));

		if(card_use.card->hasPreAction())
			card_use.card->doPreAction(room,card_use);

		// ComboMoves belongs to identity content, not the imported HEG rules.
		// Do not retain identity-only card copies in a hegemony room.
		if(!Config.EnableHegemony && card_use.card->getTypeId()>0){
			if(player->getTag("ComboMovesCard").isValid()){
				const CardTagOwner owner = player->getTag("ComboMovesCard").value<CardTagOwner>();
				if (owner.card)
					owner.card->deleteLater();
				player->removeTag("ComboMovesCard");
			}
			if(!card_use.card->hasFlag("ComboMoves"))
				player->setTag("ComboMovesCard", QVariant::fromValue(CardTagOwner{Sanguosha->cloneCard(card_use.card)}));
		}

        resolveYingBianEffects(room, card_use, YingBianStage::Use);
		data.setValue(card_use);
		if(card_use.to.length()>0) {
			room->getThread()->trigger(TargetSpecifying,room,card_use.from,data);
			QList<ServerPlayer *> triggers,aps = room->getAllPlayers();
			card_use = data.value<CardUseStruct>();
			for (int i=0;i<aps.length();i++){
				if(card_use.to.contains(aps[i])&&!triggers.contains(aps[i])) {
					room->getThread()->trigger(TargetConfirming,room,aps[i],data);
					card_use = data.value<CardUseStruct>();
					triggers << aps[i];
					i = 0;
				}
			}
		}
		if(card_use.to.length()>0) {
			if(card_use.card->isKindOf("Slash")) {
				QVariantList jink_list = card_use.from->getTag("Jink_"+card_use.card->toString()).toList();
				for (int i=jink_list.length();i<card_use.to.length();i++) jink_list << 1;
				card_use.from->setTag("Jink_"+card_use.card->toString(), jink_list);
			}
			room->getThread()->trigger(TargetSpecified,room,card_use.from,data);
			room->getThread()->broadcastTargetConfirmed(room, data);
			card_use = data.value<CardUseStruct>();
		}
		room->setTag("UseHistory"+card_use.card->toString(),data);
		for (int i=0;i<=card_use.extra_use;i++){
			if (!card_use.skipSkillEffect)
				card_use.card->use(room,card_use.from,card_use.to);
			foreach(ServerPlayer *p,card_use.to){
				if(p->isAlive()) continue;
				card_use.to.removeOne(p);
			}
			if(card_use.to.isEmpty()) break;
		}
        break;
    }
    case TargetSpecifying: {
        CardUseStruct use = data.value<CardUseStruct>();
        resolveYingBianEffects(room, use, YingBianStage::Targets);
        data.setValue(use);
        if(use.card->isKindOf("Slash")) {
            if(use.card->hasFlag("SlashIgnoreArmor")) {
                foreach (ServerPlayer *p,use.to)
                    p->addQinggangTag(use.card);
            }
            if(use.card->hasFlag("SlashNoRespond")) {
                use.no_respond_list << "_ALL_TARGETS";
                data.setValue(use);
            }
            if(use.card->hasFlag("SlashNoOffset")) {
                use.no_offset_list << "_ALL_TARGETS";
                data.setValue(use);
            }
        }
        break;
    }
    case CardFinished: {
        CardUseStruct use = data.value<CardUseStruct>();
        clearYingBianEffects(room, use.from, use.card);
        // Pending offsets belong to this card use, regardless of the content package.
        room->removeTag(use.card->toString() + QStringLiteral("PendingNullification"));
        room->clearCardFlag(use.card);
		
        if(use.card->isKindOf("TrickCard")&&use.to.length()>1) {
            foreach(ServerPlayer *p,room->getPlayers())
                room->doNotify(p,QSanProtocol::S_COMMAND_NULLIFICATION_ASKED,QVariant("."));
        }
        foreach (ServerPlayer *p,room->getAlivePlayers()) {
            foreach (QString flag,p->getFlagList()) {
                if(flag.endsWith("Failed"))
                    room->setPlayerFlag(p,"-" + flag);
            }
        }
        break;
    }
    case PreCardResponded: {
        CardResponseStruct resp = data.value<CardResponseStruct>();
		QString cardName = resp.m_card->objectName();
		if(player->hasFlag("CurrentPlayer")&&(resp.m_card->isKindOf("BasicCard")||resp.m_card->isNDTrick())){
			foreach (int id,((Player*)player)->getHandPile()+player->handCards()) {
				if(resp.m_card->getSubcards().contains(id)) continue;
				const Card *c = Sanguosha->getCard(id);
				if(c->isKindOf("Suijiyingbian")||c->getSkillName()=="suijiyingbian"){
					Card *clone = Sanguosha->cloneCard(cardName,c->getSuit(),c->getNumber());
					clone->setSkillName("suijiyingbian");
					WrappedCard *w_card = Sanguosha->getWrappedCard(id);
					w_card->takeOver(clone);
					room->notifyUpdateCard(player,id,w_card);
				}
			}
			room->setPlayerProperty(player,"Suijiyingbian",cardName);
		}
		if(resp.m_isRetrial) break;
		if(resp.m_card->hasFlag("JINGYIN")){}
		else if(resp.m_card->hasFlag("YUANBEN")) player->broadcastSkillInvoke(cardName);
		else player->broadcastSkillInvoke(resp.m_card);
		
		if(cardName=="slash"){
			if(resp.m_card->isRed()) cardName = "slash_red";
			else if(resp.m_card->isBlack()) cardName = "slash_black";
		}
		if(QFile::exists("image/system/emotion/"+cardName+"/0.png"))
			room->setEmotion(player,cardName);
		else if(cardName.contains("slash"))
			room->setEmotion(player,"slash");
		
		cardName = resp.m_card->getSkillName(false);
		if(!cardName.isEmpty()&&player->hasSkill(cardName,true))
			room->notifySkillInvoked(player,cardName);
        break;
    }
    case CardResponded: {
        CardResponseStruct resp = data.value<CardResponseStruct>();
        if (resp.m_isUse) {
            CardUseStruct use(resp.m_card, player, QList<ServerPlayer *>(), true, resp.m_toCard);
            resolveYingBianEffects(room, use, YingBianStage::Response);
        }
        foreach (ServerPlayer *p,room->getAlivePlayers()) {
            foreach (QString flag,p->getFlagList()) {
                if(flag.endsWith("Failed"))
                    room->setPlayerFlag(p,"-" + flag);
            }
        }
        break;
    }
    case PostCardResponded: {
        const CardResponseStruct response = data.value<CardResponseStruct>();
        clearYingBianEffects(room, player, response.m_card);
        break;
    }
    case TrickCardCanceling: {
        CardEffectStruct effect = data.value<CardEffectStruct>();
        if (effect.no_respond || effect.no_offset || (effect.card && effect.card->hasFlag("TrickCardCanceling")))
            return true;

        break;
    }
    case EventAcquireSkill:{
		room->filterCards(player,player->getCards("he"),false);
        break;
	}
    case EventLoseSkill: {
        QString skill_name = data.toString();
		foreach (const Card*c,player->getCards("he")) {
			if(c->getSkillName()==skill_name)
				room->filterCards(player,QList<const Card*>() << c,true);
		}
		QString st = Sanguosha->getSkill(skill_name)->getLimitMark();
		if(st!="") room->setPlayerMark(player,st,0);
		QStringList lose,skilllist = player->getTag("OneTurnSkill").toStringList();
		st = "OneTurnSkill_"+skill_name;
		if(skilllist.contains(st)) {
			foreach (QString str,player->getTag(st).toStringList()) {
				if(player->hasSkill(str,true)) lose << "-"+str;
			}
			player->removeTag(st);
			skilllist.removeOne(st);
			player->setTag("OneTurnSkill", skilllist);
		}
		skilllist = player->getTag("NextTurnSkill").toStringList();
		st = "NextTurnSkill_"+skill_name;
		if(skilllist.contains(st)) {
			foreach (QString str,player->getTag(st).toStringList()) {
				if(player->hasSkill(str,true)) lose << "-"+str;
			}
			player->removeTag(st);
			skilllist.removeOne(st);
			player->setTag("NextTurnSkill", skilllist);
		}
		room->handleAcquireDetachSkills(player,lose);
        break;
    }
    case HpChanged: {
        player->breakYinniState();
		if(room->getMode()=="06_ol"&&player->isLord()&&player->getHp()<player->getMaxHp()/2&&!player->getTag("BossWake").toBool()){
			player->setTag("BossWake", true);
            foreach (QString skillName,player->getGeneral()->getRelatedSkillNames()) {
                const Skill *skill = Sanguosha->getSkill(skillName);
                if(skill&&skill->isVisible())
                    room->acquireSkill(player,skill,true,true,false);
            }
		}
        if(player->getHp()>0||data.canConvert<RecoverStruct>())
            break;
        if(data.canConvert<DamageStruct>()){
			DamageStruct damage = data.value<DamageStruct>();
            room->enterDying(player,&damage);
		}else if(data.canConvert<HpLostStruct>()){
			HpLostStruct hplost = data.value<HpLostStruct>();
            room->enterDying(player,nullptr,&hplost);
		}
        break;
    }
    case AskForPeaches: {
        DyingStruct dying = data.value<DyingStruct>();
        // An unusable card (for example, one of Xiangsi's top three without a Peach) changes no state and leaves the dying flag set;
        // submitting it again fails again. Repeating a failed card during the same round counts as passing.
        QSet<QString> failedPeaches;
        while (dying.who->hasFlag("Global_Dying")) {
            room->getThread()->settlementStepCheckpoint(dying.who);
            //room->getThread()->trigger(PreventPeach,room,player,data);
			bool personalPeach = false;
			const Card *peach = room->m_playerDecisions->askForSinglePeach(player, dying.who, &personalPeach);
            //room->getThread()->trigger(AfterPreventPeach,room,player,data);
            if(!peach) break;
            const QString key = peach->toString();
            if (failedPeaches.contains(key)) break;
            Room::PersonalStyleUse styleUse{player, peach->getRealCard(), {dying.who}};
            QScopedValueRollback<Room::PersonalStyleUse *> styleScope(room->m_personalStylePeach,
                personalPeach ? &styleUse : nullptr);
            if (!room->useCard(CardUseStruct(peach,player,dying.who)))
                failedPeaches.insert(key);
        }
        break;
    }
    case AskForPeachesDone: {
        if(player->hasFlag("Global_Dying")) {
            DyingStruct dying = data.value<DyingStruct>();
            room->killPlayer(player,dying.damage,dying.hplost);
        }
        break;
    }
    case ConfirmDamage: {
        DamageStruct damage = data.value<DamageStruct>();
        if(damage.card) {
			if(damage.card->hasFlag("drank")){
				LogMessage log;
				log.type = "#AnalepticBuff";
				log.from = damage.from;
				log.to << damage.to;
				log.card_str = damage.card->toString();
				log.arg = "+"+damage.card->getTag("drank").toString();
				room->sendLog(log);
				damage.damage += damage.card->getTag("drank").toInt();
				data.setValue(damage);
			}
			if(damage.card->hasFlag("yb_canqu1_add_damage")){
				LogMessage log;
				log.type = "#CanQu1AddDamage";
				log.from = damage.from;
				log.to << damage.to;
				log.arg = "yb_canqu1";
				room->sendLog(log);
				damage.damage++;
				data.setValue(damage);
			}
        }
        break;
    }
    case DamageCaused: {
        DamageStruct damage = data.value<DamageStruct>();
        if(damage.from&&!damage.chain){
			if(damage.nature==DamageStruct::Ice) {
				if(damage.from->canDiscard(damage.to,"he")){
					damage.from->setTag("IceDamageData", data);
					LogMessage log;
					log.arg2 = QString("info:%1::%2").arg(damage.to->objectName()).arg(damage.damage);
					if(damage.from->askForSkillInvoke("IceDamagePrevent",log.arg2,false)) {
						log.type = "#IceDamageEffect";
						log.from = damage.from;
						log.to << damage.to;
						log.arg = "ice_nature";
						room->sendLog(log);
						for (int i=0;i<2;i++){
							if(i==0||damage.from->canDiscard(damage.to,"he")){
								int id = room->askForCardChosen(damage.from,damage.to,"he","IceDamagePrevent",false,Card::MethodDiscard);
								room->throwCard(id,"IceDamagePrevent",damage.to,damage.from);
							}
						}
						return true;
					}
				}
			} else if(damage.nature==DamageStruct::God){
				if(damage.from->isAlive()&&damage.to->isAlive()){
					LogMessage log;
					log.arg2 = QString("info:%1::%2").arg(damage.to->objectName()).arg(damage.damage);
					if(damage.from->askForSkillInvoke("GodDamage",log.arg2,false)){
						log.type = "#GodDamage";
						log.from = damage.from;
						log.to << damage.to;
						log.arg = "god_nature";
						log.arg2 = QString::number(damage.damage);
						room->sendLog(log);
						room->loseMaxHp(damage.to,damage.damage,"GodDamage");
						return true;
					}
				}
			}
		}
        break;
    }
    case DamageDone: {
        DamageStruct damage = data.value<DamageStruct>();

        if(damage.damage<1||!damage.to->isAlive()) break;
		else if(damage.card) {
            room->setCardFlag(damage.card,"DamageDone");
            room->setCardFlag(damage.card,"DamageDone_" + damage.to->objectName());
			damage.to->removeQinggangTag(damage.card);
        }

        LogMessage log;
		log.type = "#DamageNoSource";
        if(damage.from) {
            log.from = damage.from;
            if(damage.from->isAlive())
				log.type = "#Damage";
			else{
                damage.tips << "DamageFrom:"+damage.from->objectName();
				damage.from = nullptr;
				data.setValue(damage);
			}
        }
		if(damage.card){
			log.type += "Card";
			log.card_str = damage.card->toString();
		}
        log.to << damage.to;
        log.arg = QString::number(damage.damage);
		log.arg2 = "normal_nature";
        switch (damage.nature) {
        case DamageStruct::Fire: log.arg2 = "fire_nature"; break;
        case DamageStruct::Thunder: log.arg2 = "thunder_nature"; break;
        case DamageStruct::Ice: log.arg2 = "ice_nature"; break;
        case DamageStruct::God: log.arg2 = "god_nature"; break;
        case DamageStruct::Poison: log.arg2 = "poison_nature"; break;
        default: break;
        }
        room->sendLog(log);

        if(damage.nature != DamageStruct::Normal&&player->isChained()) {
            room->setPlayerChained(player);
            if(!damage.chain) {
                damage.tips << "need_chain_damage";
                data.setValue(damage);
            }
        }

        int hujia = damage.ignore_hujia?0:damage.to->getHujia();
		int actualAbsorbed = 0;
		if(hujia>0){
			hujia = qMin(hujia,damage.damage);
			// Keep the nominal hujia for the existing HP arithmetic, while
			// recording only the amount that survived LoseHujia rules and was
			// actually removed before LostHujia observers run.
			damage.to->loseHujia(hujia, [room, &damage, &actualAbsorbed](int applied){
				actualAbsorbed = applied;
				if (applied > 0)
					room->recordDamageComponent(damage, QStringLiteral("armor"), applied);
			});
		}
		const int hpLoss = damage.damage - hujia;
		// Full armor absorption has no hp setter callback; only a real armor
		// mutation may produce the completed actual_damage fact.
		if (hpLoss == 0 && actualAbsorbed > 0)
			room->recordAppliedDamage(damage, actualAbsorbed, 0);

        JsonArray arg;
        arg << damage.to->objectName() << -damage.damage << damage.nature << hujia;
        room->doBroadcastNotify(QSanProtocol::S_COMMAND_CHANGE_HP,arg);

		int actualHpLoss = 0;
		if(hpLoss>0){
		    room->setTag("HpChangedData",data);
            // Commit the authoritative damage fact inside the hp mutation,
            // before PlayerStateService dispatches HpChanged observers.
			actualHpLoss = room->applyDamageHp(damage.to, damage, actualAbsorbed, hpLoss);
		}
		damage.actualDamage = actualAbsorbed + actualHpLoss;
		data.setValue(damage);
        room->getThread()->delay(Config.AIDelay/3);
        break;
    }
    case DamageComplete: {
        DamageStruct damage = data.value<DamageStruct>();
        if(damage.prevented) break;
        if(damage.tips.contains("need_chain_damage")) {
			QList<ServerPlayer *> chains;// iron chain effect
			foreach (ServerPlayer *p,room->getOtherPlayers(player)) {
				if(p->isChained()) chains << p;
			}
			LogMessage log;
			log.type = "#IronChainDamage";
			log.arg = QString::number(damage.damage);
			damage.chain = true;
			damage.transfer = false;
			damage.transfer_reason = "";
			damage.tips.removeAll("need_chain_damage");
			foreach (ServerPlayer *p,chains) {
				if(p->isAlive()&&p->isChained()) {
					log.from = p;
					room->sendLog(log);
					room->getThread()->delay();
					damage.to = p;
					room->damage(damage);
				}
			}
        }
        if(room->getMode()=="02_1v1"||room->getMode()=="06_XMode") {
            foreach (ServerPlayer *p,room->getAllPlayers()) {
                if(p->hasFlag("Global_DebutFlag")) {
                    p->setFlags("-Global_DebutFlag");
                    if(room->getMode()=="02_1v1")
                        room->getThread()->trigger(Debut,room,p);
                }
            }
        }
        if (Config.EnableHegemony) {
            for (ServerPlayer *revived : room->getAllPlayers()) {
                if (!revived->hasFlag("Global_DFDebut")) continue;
                revived->setFlags("-Global_DFDebut");
                room->getThread()->trigger(DFDebut, room, revived);
            }
        }
        break;
    }
    case CardEffected: {
		CardEffectStruct effect = data.value<CardEffectStruct>();
		if(effect.nullified) {
			LogMessage log;
			log.type = "#CardNullified";
			log.from = effect.to;
			log.card_str = effect.card->toString();
			room->sendLog(log);
			return true;
		}else if(effect.card->getTypeId()>0){
			if(effect.offset_card==nullptr){
				effect.offset_card = room->isCanceled(effect);
				data.setValue(effect);
			}
			if(effect.offset_card) {
				if(!room->getThread()->trigger(CardOffset,room,effect.from,data)){
					effect.to->setFlags("Global_NonSkillNullify");
					return true;
				}
			}
			room->getThread()->trigger(CardOnEffect,room,effect.to,data);
		}

		bool skipThisTarget = false;
		bool isSkillCard = effect.card->isKindOf("SkillCard");
		bool isViewAsCard = !effect.isAcceptedSkillEffectCard() && !isSkillCard && effect.card->isVirtualCard()
							&& !effect.card->getSkillName().isEmpty();

		if (isSkillCard || isViewAsCard) {
			const SkillCard *skillCard = isSkillCard ? qobject_cast<const SkillCard*>(effect.card->getRealCard()) : nullptr;
			QString skillName = effect.card->getSkillName().isEmpty()
								? effect.card->objectName() : effect.card->getSkillName();
			QString prefix = isViewAsCard ? "ViewAsContext_" : "SkillCardContext_";

			int instanceId = 0;
			if (isSkillCard) {
				instanceId = skillCard ? skillCard->getSkillInstanceId() : 0;
			} else {
				instanceId = 0;
			}

			QString tagKey = prefix + skillName + "_" + QString::number(instanceId);

			SkillContext ctx = effect.skillExecutionID > 0
				? room->getSkillExecutionContext(effect.skillExecutionID)
				: room->getTag(tagKey).value<SkillContext>();
			ServerPlayer *acceptedInvoker = ctx.invoker;
			ctx.current_event = EventSkillEffectTarget;

			QVariant ctxData = QVariant::fromValue(ctx);
			skipThisTarget = room->getThread()->trigger(EventSkillEffectTarget, room, effect.to, ctxData);

			ctx = ctxData.value<SkillContext>();
			if (effect.skillExecutionID > 0) {
				restoreSkillExecutionIdentity(room, effect.skillExecutionID, ctx, acceptedInvoker);
				room->setSkillExecutionContext(effect.skillExecutionID, ctx);
			} else
				room->setTag(tagKey, QVariant::fromValue(ctx));
		}

		for (int i=0;i<=effect.extra_effect;i++){
			if(effect.to->isAlive()) {
				if (!skipThisTarget) {
					const Room::PersonalStyleUse *styleUse = room->m_personalStyleSlash;
					const bool tracked = styleUse && styleUse->payer == effect.from
						&& styleUse->card == effect.card->getRealCard() && styleUse->selectedTargets.contains(effect.to);
					QScopedValueRollback<ServerPlayer *> styleTarget(room->m_personalStyleSlashTarget,
						tracked ? effect.to : nullptr);
					effect.card->onEffect(effect);
				}
			} else
				break;
		}
        break;
    }
    case SlashEffected: {
        SlashEffectStruct effect = data.value<SlashEffectStruct>();
        if(effect.nullified) {
            LogMessage log;
            log.type = "#CardNullified";
            log.from = effect.to;
            log.arg = effect.slash->objectName();
            room->sendLog(log);
            if(effect.from&&effect.to)
                room->setCardFlag(effect.slash,QString("NonSkillNullify_%1").arg(effect.to->objectName()));
            return true;
        }
        if(effect.no_respond||effect.no_offset) {
            room->slashResult(effect,nullptr);
        } else {
            if(effect.jink_num>0)
                room->getThread()->trigger(SlashProceed,room,effect.from,data);
            else
                room->slashResult(effect,nullptr);
        }
        break;
    }
    case SlashProceed: {
        SlashEffectStruct effect = data.value<SlashEffectStruct>();
        QString slasher = effect.from->objectName();
        if(!effect.to->isAlive())
            break;
        if(effect.jink_num==1) {
            const Card *jink = room->askForCard(effect.to,"jink","slash-jink:" + slasher,data,Card::MethodUse,effect.from,false,"",false,effect.slash);
            room->slashResult(effect,room->isJinkEffected(effect.to,jink) ? jink : nullptr);
        } else {
            DummyCard *jink = new DummyCard;
            for (int i = effect.jink_num; i>0; i--) {
                QString prompt = QString("@multi-jink%1:%2::%3").arg(i==effect.jink_num ? "-start" : "").arg(slasher).arg(i);
				const Card *asked_jink = room->askForCard(effect.to,"jink",prompt,data,Card::MethodUse,effect.from,false,"",false,effect.slash);
                if(!room->isJinkEffected(effect.to,asked_jink)) {
                    jink->deleteLater();
                    room->slashResult(effect,nullptr);
                    return false;
                } else {
                    jink->addSubcard(asked_jink->getEffectiveId());
                }
            }
            room->slashResult(effect,jink);
        }
        break;
    }
    case SlashHit: {
        SlashEffectStruct effect = data.value<SlashEffectStruct>();
        if(effect.drank>0) effect.to->setMark("SlashIsDrank",effect.drank);
        room->damage(DamageStruct(effect.slash,effect.from,effect.to,1,effect.nature));
        break;
    }
    case GameOverJudge: {
        if (room->workOwnsVictory()) break;
        if(room->getMode()=="04_boss"&&player->isLord()&&(Config.value("BossModeEndless").toBool()||room->getTag("BossModeLevel").toInt() < Config.BossLevel - 1))
            break;
        else if(room->getMode()=="02_1v1") {
            QStringList list = player->getTag("1v1Arrange").toStringList();
            QString rule = Config.value("1v1/Rule","2013").toString();
            if(list.length()>((rule=="2013") ? 3 : 0)) break;
        }
        QString winner = getWinner(player,room);
        if(winner.isEmpty()) break;
		room->gameOver(winner);
		return true;
    }
case BuryVictim: {
        DeathStruct death = data.value<DeathStruct>();
        player->bury();
        if(room->getTag("SkipNormalDeathProcess").toBool())
            return false;
        room->clearSkillInvalidityBySource(player);
        ServerPlayer *killer = death.damage ? death.damage->from : nullptr;
        // ikai-sui iktianzuoyounai: its owner's kills carry no reward or penalty.
        if(!killer || !killer->hasSkill("iktianzuoyounai"))
            rewardAndPunish(killer,player);
		if(room->getMode()=="06_ol"){
			if(player->getGeneralName()=="zhuyin"&&killer&&killer->getRole()=="rebel"){
				killer->drawCards(3,"gamerule");
				room->recover(killer,RecoverStruct(killer));
			}
		}else if(room->getMode()=="05_ol"){
			if(player->getRole()=="rebel"){
				foreach (ServerPlayer *p,room->getAlivePlayers()) {
					if(p->getRole()=="rebel")
						p->drawCards(3,"gamerule");
				}
			}
		}else if(room->getMode()=="02_1v1") {
            QStringList list = player->getTag("1v1Arrange").toStringList();
            QString rule = Config.value("1v1/Rule","2013").toString();
            if(list.length() <= ((rule=="2013") ? 3 : 0)) break;
            if(rule=="Classical") {
                player->setTag("1v1ChangeGeneral", list.takeFirst());
                player->setTag("1v1Arrange", list);
            } else
                player->setTag("1v1ChangeGeneral", list.first());
            changeGeneral1v1(player);
            if(death.damage)
                player->setFlags("Global_DebutFlag");
            else
                room->getThread()->trigger(Debut,room,player);
        } else if(room->getMode()=="06_XMode") {
            changeGeneralXMode(player);
            if(death.damage) player->setFlags("Global_DebutFlag");
        } else if(room->getMode()=="04_boss"&&player->isLord()) {
            int level = room->getTag("BossModeLevel").toInt()+1;
            room->setTag("BossModeLevel",level);
            doBossModeDifficultySettings(player);
            changeGeneralBossMode(player,room);
            if(death.damage) player->setFlags("Global_DebutFlag");
            room->doLightbox(QString("BossLevelA\\ %1 \\BossLevelB").arg(level + 1),2000,100);
        }
        break;
    }
    case StartJudge: {
        JudgeStruct *judge = data.value<JudgeStruct *>();
		if(judge->card==nullptr)
			judge->card = Sanguosha->getCard(room->drawCard());
        LogMessage log;
        log.type = "$InitialJudge";
        log.from = player;
        log.card_str = QString::number(judge->card->getEffectiveId());
        room->sendLog(log);
        room->moveCardTo(judge->card,judge->who,Player::PlaceJudge,CardMoveReason(CardMoveReason::S_REASON_JUDGE,judge->who->objectName(),judge->reason,""),true);
        judge->updateResult();
		data.setValue(judge);
        break;
    }
    case FinishRetrial: {
        JudgeStruct *judge = data.value<JudgeStruct *>();
        LogMessage log;
        log.type = "$JudgeResult";
        log.from = player;
        log.card_str = QString::number(judge->card->getEffectiveId());
        room->sendLog(log);
        int delay = Config.AIDelay;
        if(judge->time_consuming) delay /= 1.25;
        room->getThread()->delay(delay);
        if(judge->play_animation) {
            room->sendJudgeResult(judge);
            room->getThread()->delay(Config.S_JUDGE_LONG_DELAY);
        }
		judge->card = Sanguosha->cloneCard(judge->card);
		room->retainJudgeSnapshot(const_cast<Card *>(judge->card));
		data.setValue(judge);// Clone the judgement card to preserve its details.
        break;
    }
    case FinishJudge: {
        JudgeStruct *judge = data.value<JudgeStruct *>();
        if(judge->throw_card&&room->getCardPlace(judge->card->getEffectiveId())==Player::PlaceJudge) {
            CardMoveReason reason(CardMoveReason::S_REASON_JUDGEDONE,judge->who->objectName(),judge->reason,"");
            if(judge->retrial_by_response) reason.m_extraData = QVariant::fromValue(judge->retrial_by_response);
            reason.m_useStruct.card = judge->card;// This identifies the card as the one produced by the resolved judgement.
            room->moveCardTo(judge->card,nullptr,Player::DiscardPile,reason,true);
        }
		if(judge->card->parent()) break;
		room->releaseJudgeSnapshot(const_cast<Card *>(judge->card));
		((Card*)judge->card)->deleteLater();
        break;
    }
    case ChoiceMade: {
        foreach (ServerPlayer *p,room->getAlivePlayers()) {
            foreach (QString flag,p->getFlagList()) {
                if(flag.endsWith("Failed"))
                    room->setPlayerFlag(p,"-" + flag);
            }
        }
        break;
    }
    case BeforeCardsMove: {
        CardsMoveOneTimeStruct move = data.value<CardsMoveOneTimeStruct>();
        ServerPlayer *player = qobject_cast<ServerPlayer *>(move.from);
        if (player != nullptr) {
            QList<int> shownIds;
            foreach (int id, move.card_ids) {
                if (player->isShownHandcard(id))
                    shownIds << id;
            }
            if (!shownIds.isEmpty()) {
                player->removeShownHandCards(shownIds, false, true);
                move.shown_ids = shownIds;
                data = QVariant::fromValue(move);
            }

            QList<int> brokenIds;
            foreach (int id, move.card_ids) {
                if (player->isBrokenEquip(id))
                    brokenIds << id;
            }
            if (!brokenIds.isEmpty()) {
                player->removeBrokenEquips(brokenIds, false, true);
                move.broken_ids = brokenIds;
                data = QVariant::fromValue(move);
            }
        }
        break;
    }
    case CardsMoveOneTime: {
        CardsMoveOneTimeStruct move = data.value<CardsMoveOneTimeStruct>();/*
        if((!move.from&&move.from_places.contains(Player::DrawPile))||(!move.to&&move.to_place==Player::DrawPile)) {
            foreach (ServerPlayer *p,room->getAllPlayers(true))
                room->setPlayerProperty(p,"PlayerWantToGetDrawPile",ListI2S(room->getDrawPile()).join("+"));
        }
        if((!move.from&&move.from_places.contains(Player::DiscardPile))||(!move.to&&move.to_place==Player::DiscardPile)) {
            foreach (ServerPlayer *p,room->getAllPlayers(true))
                room->setPlayerProperty(p,"PlayerWantToGetDiscardPile",ListI2S(room->getDiscardPile()).join("+"));
        }
        if((move.from==player&&move.from_places.contains(Player::PlaceHand))||(move.to==player&&move.to_place==Player::PlaceHand)){
            room->setPlayerProperty(player,"My_Visible_HandCards",ListI2S(player->handCards()).join("+"));
		}*/
		if(move.to==player&&move.to_place==Player::PlaceHand){
			QString name = player->property("Suijiyingbian").toString();
			if(name.isEmpty()) break;
			foreach (const Card *h,player->getHandcards()) {
				if(!move.card_ids.contains(h->getId())) continue;
				if(h->isKindOf("Suijiyingbian")||h->getSkillName()=="suijiyingbian"){
					Card *clone = Sanguosha->cloneCard(name,h->getSuit(),h->getNumber());
					clone->setSkillName("suijiyingbian");
					WrappedCard *w_card = Sanguosha->getWrappedCard(h->getId());
					w_card->takeOver(clone);
					room->notifyUpdateCard(player,h->getId(),w_card);
				}
			}
		}else if(move.from==player&&move.from_places.contains(Player::PlaceHand)) {
            QVariantList hands = player->property("InitialHandCards").toList();
			if(hands.isEmpty()) break;
            foreach (int id,move.card_ids) {
                if(hands.contains(QVariant(id)))
					hands.removeOne(id);
			}
            room->safeSetPlayerProperty(player,"InitialHandCards",hands);
        }
        break;
    }
    default:
        break;
    }
    return false;
}

void GameRule::changeGeneral1v1(ServerPlayer *player) const
{
    Config.AIDelay = Config.OriginAIDelay;

    Room *room = player->getRoom();
    bool classical = (Config.value("1v1/Rule","2013").toString()=="Classical");
    QString new_general;
    if(classical) {
        new_general = player->getTag("1v1ChangeGeneral").toString();
        player->removeTag("1v1ChangeGeneral");
    } else {
        QStringList list = player->getTag("1v1Arrange").toStringList();
        if(player->getAI()) new_general = list.first();
        else new_general = room->askForGeneral(player,list);
        list.removeOne(new_general);
        player->setTag("1v1Arrange", list);
    }

    if(player->getPhase() != Player::NotActive)
        player->changePhase(player->getPhase(),Player::NotActive);

    room->revivePlayer(player);
    room->changeHero(player,new_general,true,true);

    room->addPlayerHistory(player,".");

    //if(player->getKingdom() != player->getGeneral()->getKingdom())
        //room->setPlayerProperty(player,"kingdom",player->getGeneral()->getKingdom());

    QList<ServerPlayer *> notified = classical ? room->getOtherPlayers(player,true) : room->getPlayers();
    room->doBroadcastNotify(notified,QSanProtocol::S_COMMAND_REVEAL_GENERAL,JsonArray() << player->objectName() << new_general);

    if(!player->faceUp())
        player->turnOver();

    if(player->isChained())
        room->setPlayerChained(player);

    player->obtainEquipArea();
    player->obtainJudgeArea();

    room->setTag("FirstRound",true); //For Manjuan
    int draw_num = classical ? 4 : player->getMaxHp();/*
    QVariant data = draw_num;
    room->getThread()->trigger(DrawInitialCards,room,player,data);
    draw_num = data.toInt();*/
    try {
        player->drawCards(draw_num,"InitialHandCards");
        room->setTag("FirstRound",false);
        //player->setProperty("InitialHandCards",ListI2V(player->handCards()));
    }catch (TriggerEvent triggerEvent) {
        if(triggerEvent==TurnBroken||triggerEvent==StageChange)
            room->setTag("FirstRound",false);
        throw triggerEvent;
    }/*
    QVariant _drawnum = draw_num;
    room->getThread()->trigger(AfterDrawInitialCards,room,player,_drawnum);*/
}

void GameRule::changeGeneralXMode(ServerPlayer *player) const
{
    Config.AIDelay = Config.OriginAIDelay;

    Room *room = player->getRoom();
    ServerPlayer *leader = player->getTag("XModeLeader").value<ServerPlayer *>();
    //Q_ASSERT(leader);
    QStringList backup = leader->getTag("XModeBackup").toStringList();
    QString general_name = room->askForGeneral(leader,backup);
    if(backup.contains(general_name)) backup.removeOne(general_name);
    else backup.takeFirst();
    leader->setTag("XModeBackup", backup);

    if(player->getPhase() != Player::NotActive)
        player->changePhase(player->getPhase(),Player::NotActive);

    room->revivePlayer(player);
    room->changeHero(player,general_name,true,true);

    room->addPlayerHistory(player,".");

    //if(player->getKingdom() != player->getGeneral()->getKingdom())
        //room->setPlayerProperty(player,"kingdom",player->getGeneral()->getKingdom());

    if(!player->faceUp())
        player->turnOver();

    if(player->isChained())
        room->setPlayerChained(player);

    player->obtainEquipArea();
    player->obtainJudgeArea();

    room->setTag("FirstRound",true); //For Manjuan
    /*QVariant data(4);
    room->getThread()->trigger(DrawInitialCards,room,player,data);
    int num = data.toInt();*/
    try {
        player->drawCards(4,"InitialHandCards");
        room->setTag("FirstRound",false);
        //player->setProperty("InitialHandCards",ListI2V(player->handCards()));
    }catch (TriggerEvent triggerEvent) {
        if(triggerEvent==TurnBroken||triggerEvent==StageChange)
            room->setTag("FirstRound",false);
        throw triggerEvent;
    }/*

    QVariant _num = num;
    room->getThread()->trigger(AfterDrawInitialCards,room,player,_num);*/
}

void GameRule::changeGeneralBossMode(ServerPlayer *player,Room *room) const
{
	Config.AIDelay = Config.OriginAIDelay;

	QString general;
	int level = room->getTag("BossModeLevel").toInt();
	room->doBroadcastNotify(QSanProtocol::S_COMMAND_UPDATE_BOSS_LEVEL,QVariant(level));
	if(level <= Config.BossLevel - 1) {
		QStringList boss_generals = Config.BossGenerals.at(level).split("+");
		if(Config.value("BossYanluo").toBool()){
			boss_generals.clear();
			if(level==1)
				boss_generals << "yl_chujiang" << "yl_songdi" << "yl_wuguan" << "yl_yanluo";
			else if(level==2)
				boss_generals << "yl_biancheng" << "yl_taishan" << "yl_dushi" << "yl_pingdeng";
			else if(level==3){
				boss_generals << "yl_zhuanlun";
			}
		}
		if(Config.value("OptionalBoss").toBool())
			general = room->askForGeneral(player,boss_generals);
		else
			general = boss_generals.at(qsanRandomBounded(boss_generals.length()));
	} else
		general = (qsanRandomBounded(2)==0) ? "sujiang" : "sujiangf";

	if(player->getPhase() != Player::NotActive)
		player->changePhase(player->getPhase(),Player::NotActive);

	room->revivePlayer(player);
	room->changeHero(player,general,true,true);
	room->setPlayerMark(player,"BossMode_Boss",1);
	int actualmaxhp = player->getMaxHp();
	if(level >= Config.BossLevel)
		actualmaxhp = level * 5 + 5;

	if(!Config.value("BossYanluo").toBool()){
		int difficulty = Config.value("BossModeDifficulty").toInt();
		if((difficulty & (1 << BMDDecMaxHp))>0) {
			if(level==1) actualmaxhp -= 2;
			else if(level==2) actualmaxhp -= 4;
			else if(level>0) actualmaxhp -= 5;
		}
	}

	if(actualmaxhp != player->getMaxHp()) {
		room->safeSetPlayerProperty(player,"maxhp",actualmaxhp);
		room->safeSetPlayerProperty(player,"hp",actualmaxhp);
		room->broadcastProperty(player,"maxhp");
		room->broadcastProperty(player,"hp");
	}
	if(level >= Config.BossLevel)
		acquireBossSkills(player,level);
	room->addPlayerHistory(player,".");

	if(player->getKingdom() != player->getGeneral()->getKingdom())
		room->setPlayerProperty(player,"kingdom",player->getGeneral()->getKingdom());

	if(!player->faceUp()) player->turnOver();
	if(player->isChained()) room->setPlayerChained(player);
	
	room->setTag("FirstRound",true); //For Manjuan
	/*QVariant data(4);
	room->getThread()->trigger(DrawInitialCards,room,player,data);
	int num = data.toInt();*/
	try {
		player->drawCards(4,"InitialHandCards");
		room->setTag("FirstRound",false);
		//player->setProperty("InitialHandCards",ListI2V(player->handCards()));
	}catch (TriggerEvent triggerEvent) {
		if(triggerEvent==TurnBroken||triggerEvent==StageChange)
			room->setTag("FirstRound",false);
		throw triggerEvent;
	}
	//room->getThread()->trigger(AfterDrawInitialCards,room,player,data);
	if(Config.value("BossYanluo").toBool()){
		foreach (ServerPlayer *p,room->getAlivePlayers())
			room->getThread()->trigger(GameStart,room,p);
		//room->getThread()->trigger(GameStart,room,room->getCurrent());
	}
}

void GameRule::acquireBossSkills(ServerPlayer *player,int level) const
{
    QStringList skills = Config.BossEndlessSkills;
    int num = qBound(qMin(5,skills.length()),5 + level - Config.BossLevel,qMin(10,skills.length()));
    for (int i = 0; i < num; i++) {
        QString skill = skills.at(qsanRandomBounded(skills.length()));
        skills.removeOne(skill);
        if(skill.contains("+")) {
            QStringList subskills = skill.split("+");
            skill = subskills.at(qsanRandomBounded(subskills.length()));
        }
        player->getRoom()->acquireSkill(player,skill);
    }
}

void GameRule::doBossModeDifficultySettings(ServerPlayer *lord) const
{
    Room *room = lord->getRoom();
    QList<ServerPlayer *> unions = room->getOtherPlayers(lord,true);
    int difficulty = Config.value("BossModeDifficulty").toInt();
    if((difficulty & (1 << BMDRevive))>0) {
        foreach (ServerPlayer *p,unions) {
            if(p->isDead()&&p->getMaxHp()>0) {
                room->revivePlayer(p,true);
                room->addPlayerHistory(p,".");
                if(!p->faceUp())
                    p->turnOver();
                if(p->isChained())
                    room->setPlayerChained(p);
                room->safeSetPlayerProperty(p,"hp",qMin(p->getMaxHp(),4));
                room->broadcastProperty(p,"hp");
                QStringList acquired = p->getTag("BossModeAcquiredSkills").toStringList();
                foreach (QString skillname,acquired) {
                    if(p->hasSkill(skillname,true))
                        acquired.removeOne(skillname);
                }
                p->setTag("BossModeAcquiredSkills", QVariant::fromValue(acquired));
                room->handleAcquireDetachSkills(p,acquired,true);
                foreach (const Skill *skill,p->getSkillList()) {
                    if(!skill->getLimitMark().isEmpty())
                        room->setPlayerMark(p,skill->getLimitMark(),1);
                    if(skill->getFrequency() == Skill::Club && !skill->getClubName().isEmpty())
                        p->addClub(skill->getClubName());
                }
            }
        }
    }
    if((difficulty & (1 << BMDRecover))>0) {
        foreach (ServerPlayer *p,unions) {
            if(p->isAlive()&&p->isWounded()) {
                room->safeSetPlayerProperty(p,"hp",p->getMaxHp());
                room->broadcastProperty(p,"hp");
            }
        }
    }
    if((difficulty & (1 << BMDDraw))>0) {
        foreach (ServerPlayer *p,unions) {
            if(p->isAlive()&&p->getHandcardNum() < 4) {
                room->setTag("FirstRound",true); //For Manjuan
                try {
                    p->drawCards(4 - p->getHandcardNum());
                    room->setTag("FirstRound",false);
                }catch (TriggerEvent triggerEvent) {
                    if(triggerEvent==TurnBroken||triggerEvent==StageChange)
                        room->setTag("FirstRound",false);
                    throw triggerEvent;
                }
            }
        }
    }
    if((difficulty & (1 << BMDReward))>0) {
        foreach (ServerPlayer *p,unions) {
            if(p->isAlive()) {
                room->setTag("FirstRound",true); //For Manjuan
                try {
                    p->drawCards(2);
                    room->setTag("FirstRound",false);
                }catch (TriggerEvent triggerEvent) {
                    if(triggerEvent==TurnBroken||triggerEvent==StageChange)
                        room->setTag("FirstRound",false);
                    throw triggerEvent;
                }
            }
        }
    }
    if(Config.value("BossModeExp").toBool()) {
        foreach (ServerPlayer *p,room->getAlivePlayers()) {
            if(p->isLord()||p->isDead()) continue;

            QMap<QString,int> exp_map;
            while (true) {
                QStringList choices,allchoices;
                int exp = p->getMark("@bossExp");
                int level = room->getTag("BossModeLevel").toInt();
                exp_map["drawcard"] = 20 * level;
                exp_map["recover"] = 30 * level;
                exp_map["maxhp"] = p->getMaxHp() * 10 * level;
                exp_map["recovermaxhp"] = (20 + p->getMaxHp() * 10) * level;
                foreach (QString c,exp_map.keys()) {
                    allchoices << QString("[%1]|%2").arg(exp_map[c]).arg(c);
                    if(exp >= exp_map[c]&&(c != "recover"||p->isWounded()))
                        choices << QString("[%1]|%2").arg(exp_map[c]).arg(c);
                }

                QStringList acquired = p->getTag("BossModeAcquiredSkills").toStringList();
                foreach (QString a,acquired) {
                    if(!p->hasAcquiredSkill(a))
                        acquired.removeOne(a);
                }
                int len = qMin(4,acquired.length() + 1);
                foreach (QString skillname,Config.BossExpSkills.keys()) {
                    if(!Sanguosha->getSkill(skillname)) continue;
                    int cost = Config.BossExpSkills[skillname] * len;
                    allchoices << QString("[%1]||%2").arg(cost).arg(skillname);
                    if(p->hasSkill(skillname,true)) continue;
                    if(exp >= cost)
                        choices << QString("[%1]||%2").arg(cost).arg(skillname);
                }
                if(choices.isEmpty()) break;
                allchoices << "cancel";
                choices << "cancel";
                ServerPlayer *choiceplayer = p;
                if(!p->isOnline()) {
                    foreach (ServerPlayer *cp,room->getPlayers()) {
                        if(!cp->isLord()&&cp->isOnline()) {
                            choiceplayer = cp;
                            break;
                        }
                    }
                }
                room->setPlayerProperty(choiceplayer,"bossmodeexp",p->objectName());
                room->setPlayerProperty(choiceplayer,"bossmodeacquiredskills",acquired.join("+"));
                room->setPlayerProperty(choiceplayer,"bossmodeexpallchoices",allchoices.join("+"));
                QString choice = room->askForChoice(choiceplayer,"BossModeExpStore",choices.join("+"));
				LogMessage log;
				log.from = p;
                if(choice=="cancel") break;
                else if(choice.contains("||")) { // skill
                    QStringList skilllist;
                    QString skillattach = choice.split("|").last();
                    if(acquired.length()==4) {
                        QString skilldetach = room->askForChoice(choiceplayer,"BossModeExpStoreSkillDetach",acquired.join("+"));
                        skilllist << "-" + skilldetach;
                        acquired.removeOne(skilldetach);
                    }
                    acquired.append(skillattach);
                    p->setTag("BossModeAcquiredSkills", QVariant::fromValue(acquired));
                    int cost = choice.split("]").first().mid(1).toInt();
                    skilllist.append(skillattach);

                    log.type = "#UseExpPoint";
                    log.arg = QString::number(cost);
                    log.arg2 = "BossModeExpStore:acquireskill";
                    room->sendLog(log);

                    room->removePlayerMark(p,"@bossExp",cost);
                    room->handleAcquireDetachSkills(p,skilllist,true);
                } else {
                    QString type = choice.split("|").last();
                    int cost = choice.split("]").first().mid(1).toInt();
                    room->removePlayerMark(p,"@bossExp",cost);

                    log.type = "#UseExpPoint";
                    log.arg = QString::number(cost);
                    log.arg2 = "BossModeExpStore:" + type;
                    room->sendLog(log);

                    if(type=="drawcard") {
                        room->setTag("FirstRound",true); //For Manjuan
                        try {
                            p->drawCards(1);
                            room->setTag("FirstRound",false);
                        }catch (TriggerEvent triggerEvent) {
                            if(triggerEvent==TurnBroken||triggerEvent==StageChange)
                                room->setTag("FirstRound",false);
                            throw triggerEvent;
                        }
                    } else {
                        int hp = p->getHp();
                        int maxhp = p->getMaxHp();
                        if(type.contains("maxhp")) {
                            room->safeSetPlayerProperty(p,"maxhp",maxhp + 1);
                            room->broadcastProperty(p,"maxhp");
                        }
                        if(type.contains("recover")) {
                            room->safeSetPlayerProperty(p,"hp",hp + 1);
                            room->broadcastProperty(p,"hp");
                        }

                        log.type = "#GetHp";
                        log.arg = QString::number(p->getHp());
                        log.arg2 = QString::number(p->getMaxHp());
                        room->sendLog(log);
                    }
                }
            }
        }
    }
}

void GameRule::rewardAndPunish(ServerPlayer *killer,ServerPlayer *victim) const
{
    Room *room = victim->getRoom();
    if(victim->getMark("wujieNoRewardAndPunish-Keep")>=1)
        return;
    if(tryLuaGameModeReward(room,killer,victim))
        return;

    GameModeStruct gameMode = Sanguosha->getGameMode(room->getMode());
    QString policy = gameMode.reward_policy;
    if(policy.isEmpty())
        policy = QStringLiteral("identity");

    if(policy=="doudizhu") {
        if(victim->getRole()=="rebel") {
            foreach (ServerPlayer *p,room->getOtherPlayers(victim)) {
                if(p->isAlive()&&p->getRole()=="rebel") {
                    QString choices = "draw+cancel";
                    if(p->isWounded()) choices = "draw+recover+cancel";
                    QString choice = room->askForChoice(p,"doudizhu",choices);
                    if(choice=="cancel") continue;
                    if(choice=="draw")
                        p->drawCards(2,"doudizhu");
                    else
                       room->recover(p,RecoverStruct("doudizhu"));
                }
            }
        }
        return;
    }
    if(policy=="happy") {
        foreach (ServerPlayer *p,room->getOtherPlayers(victim)) {
            if(p->getRole()==victim->getRole()) {
                p->drawCards(1,"04_2v2");
                break;
            }
        }
        return;
    }
    if(policy=="none")
        return;
    if(policy=="official3v3") {
        if(killer&&killer->isAlive()) {
            if(Config.value("3v3/OfficialRule","2013").toString().startsWith("201"))
                killer->drawCards(2,"kill");
            else
                killer->drawCards(3,"kill");
        }
        return;
    }
    if(policy!="identity")
        qWarning("Unknown reward_policy '%s' for mode '%s'; falling back to identity.",
                 qPrintable(policy), qPrintable(room->getMode()));
    if(killer&&killer->isAlive()) {
        if(victim->getRole()=="rebel"&&killer != victim)
            killer->drawCards(3,"kill");
        else if(victim->getRole()=="loyalist"&&killer->getRole()=="lord")
            killer->throwAllHandCardsAndEquips("kill");
    }
}

QString GameRule::getWinner(ServerPlayer *victim,Room *room) const
{
    QString winner;
    if(tryLuaGameModeGetWinner(room,victim,&winner))
        return winner;

    GameModeStruct gameMode = Sanguosha->getGameMode(room->getMode());
    QString policy = gameMode.win_policy;
    if(policy.isEmpty())
        policy = QStringLiteral("identity");

    if(policy=="3v3") {
        switch (victim->getRoleEnum()) {
        case Player::Lord: winner = "renegade+rebel"; break;
        case Player::Renegade: winner = "lord+loyalist"; break;
        default:
            break;
        }
        return winner;
    }
    if(policy=="xmode") {
        QString role = victim->getRole();
        ServerPlayer *leader = victim->getTag("XModeLeader").value<ServerPlayer *>();
        if(leader&&leader->getTag("XModeBackup").toStringList().isEmpty()) {
            if(role.startsWith('r'))
                winner = "lord+loyalist";
            else
                winner = "renegade+rebel";
        }
        return winner;
    }
    if(policy=="team") {
        QStringList alive_roles = room->aliveRoles(victim);
        if(!alive_roles.contains("loyalist"))
            winner = "rebel";
        else if(!alive_roles.contains("rebel"))
            winner = "loyalist";
        return winner;
    }
    if(policy!="identity")
        qWarning("Unknown win_policy '%s' for mode '%s'; falling back to identity.",
                 qPrintable(policy), qPrintable(room->getMode()));
    if(Config.EnableHegemony) {
        return HegemonyRule::winner(room);
    } else {
        QStringList alive_roles = room->aliveRoles(victim);
        switch (victim->getRoleEnum()) {
        case Player::Lord: {
            if(alive_roles.length()==1&&alive_roles.first()=="renegade")
                winner = room->getAlivePlayers().first()->objectName();
            else
                winner = "rebel";
            break;
        }case Player::Loyalist: {
            if(alive_roles.length()==1&&alive_roles.first()=="renegade")
                winner = room->getAlivePlayers().first()->objectName();
            else {
                if(!alive_roles.contains("lord")&&!alive_roles.contains("loyalist")&&!alive_roles.contains("renegade"))
                    winner = "rebel";
            }
            break;
        }case Player::Rebel: {
            if(alive_roles.length()==1&&alive_roles.first()=="renegade")
                winner = room->getAlivePlayers().first()->objectName();
            else if(!alive_roles.contains("rebel")&&!alive_roles.contains("renegade"))
                winner = "lord+loyalist";
            break;
        }case Player::Renegade: {
            if(!alive_roles.contains("rebel")&&!alive_roles.contains("renegade"))
                winner = "lord+loyalist";
            break;
        }default:
            break;
        }
    }
    return winner;
}

HulaoPassMode::HulaoPassMode(QObject *parent)
    : GameRule(parent)
{
    setObjectName("hulaopass_mode");
    events << StageChange;
}

bool HulaoPassMode::trigger(TriggerEvent triggerEvent,Room *room,ServerPlayer *player,QVariant &data) const
{
    switch (triggerEvent) {
    case StageChange: {
        ServerPlayer *lord = room->getLord();
        room->setPlayerMark(lord,"secondMode",1);
        QString lvbu = room->askForChoice(lord,"hulaopass_shenlvbu","bnzs+sgwq");
        if(lvbu=="bnzs")
            room->changeHero(lord,"shenlvbu2",true,true,false,false);
        else
            room->changeHero(lord,"shenlvbu3",true,true,false,false);

        LogMessage log;
        log.type = "$AppendSeparator";
        room->sendLog(log);

        log.type = "#HulaoTransfigure";
        log.arg = "#shenlvbu1";
        log.arg2 = lvbu=="bnzs" ? "#shenlvbu2" : "#shenlvbu3";
        room->sendLog(log);

		JsonArray arg;
		arg << QSanProtocol::S_GAME_EVENT_CHANGE_BGM;
		arg << "audio/system/music_danji.ogg";
		arg << true;
		room->doBroadcastNotify(QSanProtocol::S_COMMAND_LOG_EVENT,arg);

        //room->doLightbox("$StageChange",5000);
        if(lvbu=="bnzs")
            room->doSuperLightbox("shenlvbu2","StageChange");
        else
            room->doSuperLightbox("shenlvbu3","StageChange");

		room->throwCard(lord->getJudgingAreaID(),CardMoveReason(CardMoveReason::S_REASON_NATURAL_ENTER,""),nullptr);
        if(!lord->faceUp())
            lord->turnOver();
        if(lord->isChained())
            room->setPlayerChained(lord);
        break;
    }
    case GameReady: {
        // Handle global events
        if(!player) {
			QList<int> n_list;
            room->setTag("FirstRound",true);
            foreach (ServerPlayer *p,room->getAlivePlayers()) {
                if(p->isLord()) n_list << 8;
				else n_list << p->getSeat()+1;
            }
			room->drawCards(room->getAlivePlayers(),n_list,"InitialHandCards");/*
			foreach(ServerPlayer *p,room->getAlivePlayers())
				p->setProperty("InitialHandCards",ListI2V(p->handCards()));*/

			room->setTag("FirstRound",false);
			foreach(ServerPlayer *p,room->getAllPlayers()){
				room->getThread()->trigger(GameStart,room,p);
			}
			//room->getThread()->trigger(GameStart,room,room->getCurrent());
			foreach (int id,room->getDrawPile())
				Sanguosha->getCard(id)->setFlags("-visible");
            return false;
        }
        break;
    }
    case HpChanged: {
        if(player->isLord()&&player->getHp() <= 4&&player->getMark("secondMode") < 1&&player->getGeneralName()=="shenlvbu1")
            throw StageChange;
        break;
    }
    case GameOverJudge: {
        if(player->isLord())
            room->gameOver("rebel");
        else
            if(room->aliveRoles(player).length()==1)
                room->gameOver("lord");

        return false;
    }
    case BuryVictim: {
        if(player->hasFlag("actioned")) room->setPlayerFlag(player,"-actioned");

        LogMessage log;
        log.type = "#Reforming";
        log.from = player;
        room->sendLog(log);

        player->bury();
        room->setPlayerProperty(player,"hp",0);

        foreach (ServerPlayer *p,room->getOtherPlayers(room->getLord())) {
            if(p->isAlive()&&p->askForSkillInvoke("draw_1v3",data,false))
                p->drawCards(1,"draw_1v3");
        }

        return false;
    }
    case TurnStart: {
        if(player->isDead()) {
            JsonArray arg;
            arg << QSanProtocol::S_GAME_EVENT_PLAYER_REFORM << player->objectName();
            room->doBroadcastNotify(QSanProtocol::S_COMMAND_LOG_EVENT,arg);

            QString choice = player->isWounded() ? "recover" : "draw";
            if(player->isWounded()&&player->getHp()>0)
                choice = room->askForChoice(player,"Hulaopass","recover+draw");

			LogMessage log;
			log.from = player;
			log.arg = "1";
            if(choice=="draw") {
                log.type = "#ReformingDraw";
                room->sendLog(log);
                player->drawCards(1,"reform");
            } else {
                log.type = "#ReformingRecover";
                room->sendLog(log);
                room->setPlayerProperty(player,"hp",player->getHp() + 1);
            }

            if(player->getHp() + player->getHandcardNum() >= 6) {
                log.type = "#ReformingRevive";
                room->sendLog(log);
                room->revivePlayer(player);
            }
			return false;
		}
    }
    default:
        break;
    }
    return GameRule::trigger(triggerEvent,room,player,data);
}

HegemonyRule::HegemonyRule(QObject *parent)
    : GameRule(parent)
{
    events << BeforeGameOverJudge << GeneralShown << GeneralShowed << BeforeCardsMoveBatch << CardsMoveBatch;
}

QString HegemonyRule::getMappedRole(const QString &role)
{
    return HegemonyMode::mappedRole(role);
}

namespace {

bool isImperialEdictTrick(const Card *card)
{
    return card && (card->isKindOf("HRuleTheWorld") || card->isKindOf("HConquering")
        || card->isKindOf("HConsolidateCountry") || card->isKindOf("HChaos"));
}

bool isHegemonyLord(const ServerPlayer *player)
{
    const General *general = player->getActualGeneral1();
    // Identity generals also have lord flags; only donor sovereigns override
    // the half-room careerist limit.
    return general && general->isLord()
        && (general->objectName().startsWith(QLatin1String("lord_"))
            || general->objectName().startsWith(QLatin1String("heg_lord_")));
}

void revealHegemonyGenerals(ServerPlayer *player)
{
    // Final/death reveals must not grant first-show or companion rewards.
    player->showGeneral(true, false, false);
    player->showGeneral(false, false, false);
}

}

QString HegemonyRule::winner(Room *room)
{
    const QList<ServerPlayer *> alive = room->getAlivePlayers();
    if (alive.isEmpty())
        return QStringLiteral(".");
    ServerPlayer *survivor = alive.first();
    if (alive.size() > 1) {
        // Compare only authority-side actual generals. This prediction never
        // leaves Room and does not reveal anyone unless the game really ends.
        foreach (ServerPlayer *a, alive) {
            foreach (ServerPlayer *b, alive) {
                if (a == b || a->isFriendWith(b)) continue;
                if (a->hasShownOneGeneral() && b->hasShownOneGeneral()) {
                    if (!a->isFriendWith(b)) return QString();
                } else if (a->hasShownOneGeneral()) {
                    if (!b->willBeFriendWith(a)) return QString();
                } else if (b->hasShownOneGeneral()) {
                    if (!a->willBeFriendWith(b)) return QString();
                } else {
                    const General *ag = a->getActualGeneral1();
                    const General *bg = b->getActualGeneral1();
                    if (!ag || !bg || a->getHegemonyKingdom() != b->getHegemonyKingdom())
                        return QString();
                }
            }
        }

        QSet<QString> livingLords;
        QSet<QString> deadLords;
        foreach (ServerPlayer *p, room->getPlayers()) {
            if (!isHegemonyLord(p)) continue;
            const QString kingdom = p->getActualGeneral1()->getKingdom();
            if (p->isAlive()) livingLords.insert(kingdom);
            else deadLords.insert(kingdom);
        }
        QMap<QString, int> kingdomCounts;
        foreach (ServerPlayer *p, room->getPlayers()) {
            const General *general = p->getActualGeneral1();
            if (!general) return QString();
            if (p->getRole().startsWith("careerist_") && p->hasShownRole()) continue;
            if (!p->hasShownOneGeneral() && !livingLords.isEmpty())
                return QString(); // An unrevealed player can still kill a lord.
            const QString kingdom = p->hasShownOneGeneral()
                ? p->getKingdom() : p->getHegemonyKingdom();
            if (livingLords.contains(kingdom)) continue;
            ++kingdomCounts[kingdom];
            if (p->isAlive() && !p->hasShownOneGeneral()
                && (deadLords.contains(kingdom)
                    || kingdomCounts.value(kingdom) > room->getPlayers().size() / 2))
                return QString();
        }
    }

    if (alive.size() > 1 && room->doCareeristRule()) return QString();
    foreach (ServerPlayer *p, alive)
        revealHegemonyGenerals(p);
    QStringList winners;
    foreach (ServerPlayer *p, room->getPlayers()) {
        if (survivor->isFriendWith(p))
            winners << p->objectName();
    }
    return winners.join(QLatin1Char('+'));
}

void HegemonyRule::rewardAndPunish(ServerPlayer *killer, ServerPlayer *victim) const
{
    if (!killer || killer->isDead() || !killer->hasShownOneGeneral()
        || victim->getMark("wujieNoRewardAndPunish-Keep") > 0)
        return;
    if (killer->isFriendWith(victim)) {
        killer->throwAllHandCardsAndEquips(QStringLiteral("kill"));
        return;
    }
    if (killer->getRole() == "careerist") {
        killer->drawCards(3, QStringLiteral("kill"));
        return;
    }
    int reward = 1;
    foreach (ServerPlayer *p, victim->getRoom()->getOtherPlayers(victim)) {
        if (victim->isFriendWith(p)) ++reward;
    }
    killer->drawCards(reward, QStringLiteral("kill"));
}

void HegemonyRule::rewardReveal(Room *room, ServerPlayer *player) const
{
    if (!player->isAlive()) return;
    if (player->getMark("Global_TheFirstToShowRewarded") > 0) {
        room->setPlayerMark(player, "Global_TheFirstToShowRewarded", 0);
        room->addPlayerMark(player, "@firstshow");
    }
    if (player->hasShownGeneral() && player->getActualGeneral1()
        && player->getActualGeneral1()->getKingdom() == "careerist"
        && player->getMark("HegemonyCareeristRewarded") == 0) {
        room->setPlayerMark(player, "HegemonyCareeristRewarded", 1);
        room->addPlayerMark(player, "@careerist");
    }
    if (!player->hasShownAllGenerals() || player->getMark("Global_hasShownAllGenerals") > 0) return;
    room->setPlayerMark(player, "Global_hasShownAllGenerals", 1);
    // Convert private pair data into spendable public markers exactly once.
    if (player->getMark("CompanionEffect") > 0) {
        room->setPlayerMark(player, "CompanionEffect", 0, QList<ServerPlayer *>{player});
        room->addPlayerMark(player, "@companion");
    }
    if (player->getMark("HalfMaxHpLeft") > 0) {
        room->setPlayerMark(player, "HalfMaxHpLeft", 0, QList<ServerPlayer *>{player});
        room->addPlayerMark(player, "@halfmaxhp");
    }
}

bool HegemonyRule::trigger(TriggerEvent event, Room *room, ServerPlayer *player, QVariant &data) const
{
    if (room->getTag("SkipGameRule").toInt() == int(event)) {
        room->removeTag("SkipGameRule");
        return false;
    }
    switch (event) {
    case GameReady:
        if (!player) {
            foreach (ServerPlayer *p, room->getPlayers()) {
                const QString base = p->getActualGeneral1Name();
                const QString lordName = base.startsWith("heg_") ? "heg_lord_" + base.mid(4) : "heg_lord_" + base;
                const General *lord = Sanguosha->getGeneral(lordName);
                if (lord && !Sanguosha->getBanPackages().contains(lord->getPackage())
                    && room->askForSkillInvoke(p, "changetolord")) p->changeToLord();
                for (const QString &skill : QStringList{"heg_firstshow", "heg_halfmaxhp", "heg_companion",
                                                       "heg_careerman", "heg_commandefect"})
                    if (Sanguosha->getSkill(skill)) room->attachSkillToPlayer(p, skill);
                const General *head = p->getActualGeneral1();
                const General *deputy = p->getActualGeneral2();
                if (!head || !deputy) continue;
                // These marks encode unrevealed pair information and are private.
                p->setMark("HalfMaxHpLeft", (head->getMaxHpHead() + deputy->getMaxHpDeputy()) % 2);
                const bool sovereignPair = p->isHegemonyLord() && head->getKingdom() == deputy->getKingdom();
                p->setMark("CompanionEffect", sovereignPair || head->isCompanionWith(deputy->objectName()) ? 1 : 0);
            }
        }
        break;
    case EventPhaseProceeding:
        if (player && player->isAlive() && player->getPhase() == Player::RoundStart) {
            QStringList choices;
            if (!player->hasShownGeneral() && player->canShowGeneral("h")) choices << "head";
            if (player->getActualGeneral2() && !player->hasShownGeneral2()
                && player->canShowGeneral("d")) choices << "deputy";
            if (choices.size() == 2) choices << "both";
            if (!choices.isEmpty()) {
                choices << "cancel";
                const QString choice = room->askForChoice(player, "HegemonyReveal", choices.join('+'));
                if (choice == "head" || choice == "both") player->showGeneral(true);
                if (player->isAlive() && (choice == "deputy" || choice == "both"))
                    player->showGeneral(false);
            }
        }
        break;
    case BeforeGameOverJudge:
        if (player) revealHegemonyGenerals(player);
        return false;
    case BeforeCardsMoveBatch: {
        QVariantList revised;
        for (const QVariant &item : data.toList()) {
            CardsMoveOneTimeStruct move = item.value<CardsMoveOneTimeStruct>();
            QList<int> special;
            if (move.to_place == Player::DiscardPile)
                for (int id : move.card_ids)
                    if (isImperialEdictTrick(room->getCard(id))) special << id;
            if (special.isEmpty()) { revised << item; continue; }
            CardsMoveOneTimeStruct returned = move;
            QList<int> ordinary = move.card_ids;
            for (int id : special) ordinary.removeAll(id);
            returned.removeCardIds(ordinary);
            returned.to = nullptr;
            // XXY uses WuGu for the off-deck reservoir and its table animation.
            returned.to_place = Player::PlaceWuGu;
            returned.to_pile_name.clear();
            move.removeCardIds(special);
            if (!move.card_ids.isEmpty()) revised << QVariant::fromValue(move);
            revised << QVariant::fromValue(returned);
        }
        data = revised;
        return false;
    }
    case CardsMoveBatch: {
        // Publish reservoir availability only after the authoritative move committed.
        QVariantList available = room->getTag("ImperialEdictTrick").toList();
        for (const QVariant &item : data.toList()) {
            const CardsMoveOneTimeStruct move = item.value<CardsMoveOneTimeStruct>();
            if (move.to_place != Player::PlaceWuGu) continue;
            for (int id : move.card_ids)
                if (isImperialEdictTrick(room->getCard(id))
                    && room->getCardPlace(id) == Player::PlaceWuGu && !available.contains(QVariant(id)))
                    available << id;
        }
        room->setTag("ImperialEdictTrick", available);
        return false;
    }
    case BeforeCardsMove: {
        CardsMoveOneTimeStruct move = data.value<CardsMoveOneTimeStruct>();
        if (move.to_place != Player::DiscardPile || room->getPlayers().isEmpty()) break;
        QList<int> removed;
        for (int id : move.card_ids) {
            const Card *card = room->getCard(id);
            if (!card || !card->isKindOf("ImperialOrder")) continue;
            if (move.reason.m_reason == CardMoveReason::S_REASON_USE
                && move.card_ids.size() == 1 && card->hasFlag("imperial_order_normal_use"))
                continue;
            removed << id;
        }
        if (removed.isEmpty()) break;
        // Remove the redirected cards before nested move triggers run.
        move.removeCardIds(removed);
        data = QVariant::fromValue(move);
        for (int id : removed) {
            const Card *card = room->getCard(id);
            room->moveCardTo(card, nullptr, Player::PlaceTable, true);
            room->getPlayers().first()->addToPile("#imperial_order", card, false);
            LogMessage log;
            log.type = "#RemoveImperialOrder";
            log.arg = "imperial_order";
            room->sendLog(log);
            room->setTag("ImperialOrderInvoke", true);
            QVariantList pending = room->getTag("ImperialOrderCards").toList();
            pending << id;
            room->setTag("ImperialOrderCards", pending);
        }
        break;
    }
    case EventPhaseChanging: {
        const PhaseChangeStruct change = data.value<PhaseChangeStruct>();
        // Sovereigns must reveal their head on entering Start, as in the donor rule.
        // Keep the normal reveal events and leave the deputy's reveal optional.
        if (change.to == Player::Start && player && player->isAlive()
            && player->isHegemonyLord() && !player->hasShownGeneral())
            player->showGeneral(true);
        if (change.to != Player::NotActive) break;
        const bool result = GameRule::trigger(event, room, player, data);
        if (!room->getTag("ImperialOrderInvoke").toBool()) return result;
        // Consume the batch first: nested discards belong to the next batch.
        room->setTag("ImperialOrderInvoke", false);
        const QVariantList pending = room->getTag("ImperialOrderCards").toList();
        room->removeTag("ImperialOrderCards");
        for (const QVariant &id : pending) {
            const Card *order = room->getCard(id.toInt());
            if (!order) continue;
            LogMessage log;
            log.type = "#ImperialOrderEffect";
            log.from = player;
            log.arg = "imperial_order";
            room->sendLog(log);
            const QString key = order->toString();
            const QString historyKey = QStringLiteral("UseHistory") + key;
            const QVariant previousHistory = room->getTag(historyKey);
            // Removed physical cards may retain an earlier use's no-response list.
            // Give this source-less effect its own target snapshot and response scope.
            CardUseStruct deferred(order, nullptr);
            for (ServerPlayer *target : room->getAlivePlayers())
                if (!target->hasShownOneGeneral() && !room->isProhibited(nullptr, target, order))
                    deferred.to << target;
            room->setTag(historyKey, QVariant::fromValue(deferred));
            room->removeTag(key + QStringLiteral("PendingNullification"));
            auto clearNullification = qScopeGuard([&]() {
                room->removeTag(key + QStringLiteral("PendingNullification"));
                if (previousHistory.isValid()) room->setTag(historyKey, previousHistory);
                else room->removeTag(historyKey);
            });
            for (ServerPlayer *target : deferred.to) {
                if (target->isAlive() && !target->hasShownOneGeneral()
                    && !room->isProhibited(nullptr, target, order))
                    room->cardEffect(order, nullptr, target, deferred.to.size() > 1);
            }
        }
        return result;
    }
    case GeneralShown:
    case GameOverJudge: {
        if (!room->workOwnsVictory() && !room->getTag("GlobalCareeristShow").toBool()) {
            const QString result = winner(room);
            if (!result.isEmpty()) {
                room->gameOver(result);
                return true;
            }
        }
        if (event == GeneralShown && player
            && Config.value("RewardTheFirstShowingPlayer", true).toBool()
            && !room->getTag("TheFirstToShowRewarded").toBool()) {
            room->setTag("TheFirstToShowRewarded", true);
            player->setMark("Global_TheFirstToShowRewarded", 1);
        }
        return false;
    }
    case GeneralShowed:
        if (player) rewardReveal(room, player);
        return false;
    case BuryVictim: {
        if (!player) return false;
        const DeathStruct death = data.value<DeathStruct>();
        player->bury();
        if (room->getTag("SkipNormalDeathProcess").toBool()) return false;
        room->clearSkillInvalidityBySource(player);
        rewardAndPunish(death.damage ? death.damage->from : nullptr, player);
        if (isHegemonyLord(player)) {
            const QString kingdom = player->getActualGeneral1()->getKingdom();
            foreach (ServerPlayer *p, room->getOtherPlayers(player, true)) {
                const General *head = p->getActualGeneral1();
                if (!head || p->getHegemonyKingdom() != kingdom || p->getRole().startsWith("careerist_")) continue;
                room->safeSetPlayerProperty(p, "role", QStringLiteral("careerist"));
                if (p->hasShownOneGeneral()) room->revealRole(p);
                else room->notifyProperty(p, p, "role");
            }
        }
        return false;
    }
    default:
        break;
    }
    return GameRule::trigger(event, room, player, data);
}
