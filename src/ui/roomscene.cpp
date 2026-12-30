#include "author-session.h"
#include "runtime/client-target-tip.h"
#include "roomscene.h"
#include "game-view.h"
#include "runtime-paths.h"
#include "skill-dialog-registry.h"
#include "special-skill-dialogs.h"
#include "choosetriggerorderbox.h"
#include "photo.h"
#include "room-layout-engine.h"
#include "room-debug-dialogs.h"
#include "kof-arrange-controller.h"
#include "room-replay-controller.h"
#include "dashboard.h"
#include "general-info-card.h"
#include "table-pile.h"
#include "table-decks.h"
#include "ui-rng.h"
#include "carditem.h"
#include "engine.h"
#include "room.h"
#include "client.h"
#include "settings.h"
#include "theme-pack.h"
#include "cardcontainer.h"
#include "guhuo-box.h"
#include "choosegeneralbox.h"
#include "standard.h"
#include "clientplayer.h"
#include "generic-cardcontainer-ui.h"
#include "qsanbutton.h"
#include "window.h"
#include "button.h"
#include "playercardbox.h"
#include "cardcontainer.h"
#include "recorder.h"
#include "desktop-game-presentation.h"
#include "room-overlay-host.h"
#include "large-room-overview.h"
#include "indicatoritem.h"
#if !defined(QSAN_XP_LEGACY)
#include "video-emotion.h"
#include "video-indicator-line.h"
#endif
#include "generaloverview.h"
#include "pixmapanimation.h"
#include "audio.h"
#include "skill-instance-utils.h"
#include "record-analysis.h"
#include "protocol/session/session-payloads.h"
#include "mountain.h"
#include "wind.h"
#include "ol.h"
#include "bubblechatbox.h"
#include "clientstruct.h"
#include "aux-skills.h"
#include "clientlogbox.h"
#include "chatwidget.h"
#include "room-input-router.h"
#include <QPushButton>
#include <QVBoxLayout>
#if QSAN_CONTROLLER_ENABLED
#include "controller-router.h"
#include "controller-custom-dialog.h"
#endif
#include "room-chat-controller.h"
#include "emotionpanel.h"
#include "gifchatbox.h"
#include "giftitem.h"
#include "sprite.h"
#if QSAN_ENABLE_QML
#include "EmbeddedQmlLoader.h"
#include "qml-table-layer.h"
#endif
#if QSAN_ENABLE_SPINE
#include "SpineGlItem.h"
#endif
#include <QRegularExpression>
#include <QAbstractAnimation>
#include "graphicspixmaphoveritem.h"
#include "choosegeneraldialog.h"
#include "cardoverview.h"
#include "distanceviewdialog.h"
#include "maxcardsviewdialog.h"
#include "oracle_helper.h"
#include "lua-wrapper.h"
#include "crashhandler.h"
#include "effects/effects-completion.h"
#include "effects/effects-policy.h"
#include "lua.hpp"
#if QSAN_ENABLE_SPINE
#include <QOpenGLWidget>
#endif
#include <QMutexLocker>
#include <QSet>
#include <QShortcut>
#include <QMenu>
#include <QToolTip>
#include <QCoreApplication>
#include <QMovie>
#include <algorithm>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QTextStream>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QApplication>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QMessageBox>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QGraphicsProxyWidget>
#include "client-live-session.h"

static QDialog *dialogForSkill(const Skill *skill, QWidget *parent = nullptr)
{
    if (skill == nullptr)
        return nullptr;

    // Skill metadata is the engine/UI boundary; GUI-specific widget factories stay in this target.

    return SkillDialogRegistry::create(skill->getDialogInfo(), parent);
}

// Automated mode responds to general-selection and starting-player prompts when --auto-robots or --test-general is set.
static bool isAutoTestClient()
{
    return Config.AutoAddRobots || !Config.AutoPickGeneral.isEmpty();
}

static void setPortraitAnimationVisible(PlayerCardContainer *container, bool visible)
{
    // Canonical Photos retain selection state at zero opacity; their animation visibility must follow presentation state separately.

    if (auto *avatar = container->getAvartarItem()) avatar->setPresentationVisible(visible);
    if (auto *avatar = container->getSmallAvartarItem()) avatar->setPresentationVisible(visible);
}

static ClientPlayer *getControlRootPlayer(const ClientPlayer *player)
{
	ClientPlayer *current = const_cast<ClientPlayer *>(player);
	if (current == nullptr)
		return nullptr;

	QSet<QString> visited;
	while (current != nullptr) {
		QString currentName = current->objectName();
		if (visited.contains(currentName))
			return current;

		visited.insert(currentName);
		QString controllerName = current->getTag("Controller_Name").toString();
		if (controllerName.isEmpty())
			return current;

		ClientPlayer *next = ClientInstance != nullptr ? ClientInstance->getPlayer(controllerName) : nullptr;
		if (next == nullptr)
			return current;

		current = next;
	}

	return const_cast<ClientPlayer *>(player);
}

#include "testing/network-ui-smoke-responder.h"
#include "ui-utils.h"

using namespace QSanProtocol;

RoomScene*RoomSceneInstance = nullptr;

static const ClientPlayer *getCurrentOperationPlayer(const Dashboard *dashboard)
{
	if (dashboard != nullptr && dashboard->getPlayer() != nullptr)
		return dashboard->getPlayer();
	return Self;
}

static ClientPlayer *getCurrentOperationPlayer(Dashboard *dashboard)
{
	return const_cast<ClientPlayer *>(getCurrentOperationPlayer(static_cast<const Dashboard *>(dashboard)));
}

static bool isSkillButtonVisible(const Skill *skill, const Player *player)
{
    if (!skill) return false;
    if (skill->isVisibleForPlayer(player)) return true;
    const QString response = skill->property("VisibilityResponsePattern").toString();
    if (response.isEmpty()
        || (ClientInstance->getStatus() & Client::ClientStatusBasicMask) != Client::Responding)
        return false;
    const QString pattern = ClientInstance->getRoomState()->getCurrentCardUsePattern();
    return pattern == response || pattern == response + QLatin1Char('!');
}

// Mirrors the server's unnamed phase scope: the phase of whoever is acting.
static QString actingPhaseClearSuffix(const Player *self)
{
    QList<const Player *> players{self};
    foreach (const Player *p, self->getAliveSiblings())
        players << p;
    foreach (const Player *p, players) {
        switch (p->getPhase()) {
        case Player::RoundStart: return "-RoundStartClear";
        case Player::Start: return "-StartClear";
        case Player::Judge: return "-JudgeClear";
        case Player::Draw: return "-DrawClear";
        case Player::Play: return "-PlayClear";
        case Player::Discard: return "-DiscardClear";
        case Player::Finish: return "-FinishClear";
        default: break;
        }
    }
    return "-Clear";
}

static bool isSkillButtonAvailable(const QSanSkillButton *button, const ClientPlayer *activePlayer,
    CardUseStruct::CardUseReason reason, const QString &pattern)
{
    if (!button || !activePlayer || !button->isSkillValid()) return false;
    const ViewAsSkill *viewAsSkill = button->getViewAsSkill();
    if (!viewAsSkill) return false;

    const ViewAsSkillV2 *activeSkill = dynamic_cast<const ViewAsSkillV2 *>(viewAsSkill);
    if (!activeSkill)
        return viewAsSkill->isAvailable(activePlayer, reason, pattern);

    QString baseName;
    const int instanceID = SkillInstanceUtils::parseName(button->objectName(), baseName);
    Q_UNUSED(baseName);
    const bool continuesViewAsEffect = activePlayer->getMark(
        "ViewAsSkill_" + activeSkill->objectName() + "Effect") > 0;
    if (instanceID > 0) {
        const bool hasActivationInstance = activePlayer->hasSkillInstance(
            activeSkill->objectName(), instanceID);
        if ((!hasActivationInstance && !continuesViewAsEffect)
            || (hasActivationInstance
                && activePlayer->isSkillInvalid(activeSkill->objectName(), instanceID)))
            return false;
    } else if (!activeSkill->isEquipSkill()
               && !activePlayer->hasSkill(activeSkill->objectName()) && !continuesViewAsEffect) {
        return false;
    }

    ActiveSkillRequest request;
    request.reason = reason;
    request.pattern = pattern;
    request.initiator = activePlayer;
    request.activationRef = SkillInstanceRef(activePlayer->objectName(),
        SkillInstanceKey(activeSkill->objectName(), instanceID));
    if (!activeSkill->canActivateRequest(request))
        return false;
    // ClientPlayer cannot call Skill::isUsable(), which requires ServerPlayer/Room; read the synchronized usage mark instead.
    const Skill::LimitScope limitScope = activeSkill->getLimitScope();
    if (limitScope != Skill::Limit_None && limitScope != Skill::Limit_Custom) {
        QString suffix;
        switch (limitScope) {
        case Skill::Limit_Turn: suffix = "-Clear"; break;
        case Skill::Limit_Round: suffix = "_lun"; break;
        case Skill::Limit_Phase:
            suffix = activeSkill->getPhaseName().isEmpty()
                ? actingPhaseClearSuffix(activePlayer) : "-" + activeSkill->getPhaseName() + "Clear";
            break;
        case Skill::Limit_Game: suffix = "_game"; break;
        default: break;
        }
        if (!suffix.isEmpty() && instanceID > 0) {
            SkillContext limitCtx;
            const int maxUsage = activeSkill->getMaxUsageLimit(limitCtx);
            const QString usageKey = SkillInstanceUtils::formatUsageMarkKey(
                activeSkill->objectName(), instanceID, suffix);
            if (maxUsage > 0 && activePlayer->getMark(usageKey) >= maxUsage)
                return false;
        }
    }
    return true;
}

template <typename DialogType>
static void collectDialogPresenterOptions(DialogType *dialog, QStringList &optionNames,
	QStringList &enabledOptions, QMap<QString, QString> &tooltips)
{
	optionNames = dialog->getOptionNames();
	foreach (const QString &optionName, optionNames) {
		if (dialog->isButtonEnabled(optionName))
			enabledOptions << optionName;

		const Card *card = dialog->getOptionCard(optionName);
		if (card != nullptr)
			tooltips.insert(optionName, card->getDescription());
	}
}

void RoomScene::resetPiles()
{

}

#include "qsanbutton.h"


RoomScene::RoomScene(QMainWindow*main_window)
	: main_window(main_window),m_tableBgPixmap(1,1),m_tableBgPixmapOrig(1,1),game_started(false),
	  m_presentedDialogSkillButton(nullptr), m_presentedDialog(nullptr)
{
	// Apply a skin chosen during the previous game before any room item reads it.
	QSanSkinFactory::getInstance().switchSkin(Config.value("RoomSkin").toString());
	setParent(main_window);
    auto *requestFocusShortcut = new QShortcut(QKeySequence(Qt::Key_F6), main_window);
    requestFocusShortcut->setContext(Qt::ApplicationShortcut);
    requestFocusShortcut->setAutoRepeat(false);
    connect(this, &QObject::destroyed, requestFocusShortcut, &QObject::deleteLater);
    connect(requestFocusShortcut, &QShortcut::activated, this, [this]() {
        // Restore request focus without changing the current option or selection draft.
        QWidget *window = QApplication::activeModalWidget();
        if (!window && m_presentedDialog && m_presentedDialog->isVisible())
            window = m_presentedDialog;
        if (!window && m_choiceDialog && m_choiceDialog->isVisible())
            window = m_choiceDialog;
        if (window) {
            QWidget *focus = window->focusWidget();
            window->raise();
            window->activateWindow();
            if (focus) focus->setFocus(Qt::ShortcutFocusReason);
        } else if (!views().isEmpty()) {
            this->main_window->raise();
            this->main_window->activateWindow();
            views().first()->setFocus(Qt::ShortcutFocusReason);
        }
    });
	m_inputRouter = new RoomInputRouter({
		[this]() { return chat_edit != nullptr && chat_edit->hasFocus(); },
		[this]() { trust(); }, [this]() { chooseSkillButton(); }, [this]() {
			if (m_emotionPanel != nullptr) {
				if (m_emotionPanel->isVisible()) m_emotionPanel->hidePanel();
				else m_emotionPanel->showPanel();
			}
		}, [this]() { dashboard->beginSorting(); }, [this]() { dashboard->reverseSelection(); },
		[this]() { adjustItems(); }, [this](bool control) {
			if (control) { if (add_robot && add_robot->isVisible()) ClientInstance->addRobot(1); }
			else if (ClientInstance && ClientInstance->canStartManagedRewindGame())
				ClientInstance->requestManagedRewindGameStart();
			else if (start_game && start_game->isVisible())
				ClientInstance->addRobot(Sanguosha->getPlayerCount(ServerInfo.GameMode)
					- ClientInstance->getPlayers().length());
		}, [this](const QString &key) { dashboard->selectCard(key); },
		[this](bool right, bool control) { dashboard->selectCard(".", right, control); },
		[this]() { doOkButton(); }, [this]() { doCancelButton(); }, [this]() { doDiscardButton(); },
		[this]() {
			dashboard->unselectAll();
			if (ClientInstance->getStatus() == Client::Playing)
				enableTargets(nullptr);
		},
		[this](int order, bool control) { selectTarget(order, control); },
		[this](int position) { dashboard->selectEquip(position); },
		[this]() { showGeneralPileHotkey(); },
		[this]() { if (Self != nullptr) for (Photo *photo : photos)
			if (photo->getPlayer() && photo->getPlayer()->isAlive()) photo->showDistance(); },
		[this]() { if (dashboard != nullptr) {
			m_skillButtonSank = !m_skillButtonSank;
			dashboard->updateSkillButton();
		} },
		[this]() { return ClientInstance->getStatus() == Client::Playing; },
		[this]() { return cancel_button != nullptr && cancel_button->isEnabled(); },
		[this]() { return discard_button != nullptr && discard_button->isEnabled(); },
		[this]() { return m_choiceDialog != nullptr && m_choiceDialog->isVisible()
			&& m_choiceDialog->objectName() == QLatin1String("cancel"); },
		[this]() { if (m_choiceDialog != nullptr) m_choiceDialog->reject(); }
	});
	m_chatController = new RoomChatController({
		[this]() { return game_started && ServerInfo.DisableChat; },
		[this]() { return chat_edit != nullptr ? chat_edit->text() : QString(); },
		[this]() { if (chat_edit != nullptr) chat_edit->clear(); },
		[this](const QString &text) { ClientInstance->speakToServer(text); },
		[this](const QString &html) { if (chat_box != nullptr)
			chat_box->append(QString("<p style=\"margin:3px 2px;\">%1</p>").arg(html)); },
		[this]() {
			if (Self == nullptr) return QString();
			QString title = Sanguosha->translate(Self->getGeneralName());
			title.append(QString("(%1)").arg(Self->screenName()));
			return QString("<b>%1</b>").arg(title);
		},
		[this](bool enabled, const QString &path, bool updatePath) {
			_m_bgEnabled = enabled;
			if (updatePath) _m_bgMusicPath = path;
		}
	});
	m_replay = new RoomReplayController(this, main_window);
	connect(m_replay, &RoomReplayController::takeoverRequested,
		this, &RoomScene::takeoverRequested);
	connect(m_replay, &RoomReplayController::perspectiveRequested,
		this, &RoomScene::replayPerspectiveRequested);

	m_choiceDialog = nullptr;
    m_playerCardBox = nullptr;
	RoomSceneInstance = this;
	_m_last_front_item = nullptr;
	_m_last_front_ZValue = 0;

	_m_roomSkin =&(QSanSkinFactory::getInstance().getCurrentSkinScheme().getRoomSkin());
	_m_roomLayout =&(G_ROOM_SKIN.getRoomLayout());
	_m_photoLayout =&(G_ROOM_SKIN.getPhotoLayout());
	m_photoWidth = _m_photoLayout->m_normalWidth;
	m_photoHeight = _m_photoLayout->m_normalHeight;
	m_photoScale = 1.0;
	_m_commonLayout =&(G_ROOM_SKIN.getCommonLayout());

	m_skillButtonSank = false;
	m_ShefuAskState = ShefuAskNecessary;
	guhuo_log = "";
	gift_selection_mode = false;
	current_gift_type = QString();

	// create photos
	for (int i = 1;i < Sanguosha->getPlayerCount(ServerInfo.GameMode);i++){
		Photo*photo = new Photo;
		photo->setZValue(1);
		photos << photo;
		addItem(photo);
	}

	// create table pile
	m_tablePile = new TablePile;
	//m_tablePile->setZValue(0);
	addItem(m_tablePile);
	connect(ClientInstance,SIGNAL(card_used()),m_tablePile,SLOT(clear()));
	// Draw pile, discard pile, processing tray and public table zones around m_tablePile.
	m_tableDecks = new TableDecks;
	m_tableDecks->setZValue(-0.5);
	addItem(m_tableDecks);
	m_tablePile->setDecks(m_tableDecks);
	m_tableDecks->setTablePile(m_tablePile);
	connect(m_tablePile,&TablePile::cardsSettled,m_tableDecks,&TableDecks::refreshTopDiscard);
	connect(ClientInstance,&Client::pile_num_changed,m_tableDecks,[this](int drawCount){
		m_tableDecks->setDrawCount(drawCount);
		m_tableDecks->setDiscard(ClientInstance->discarded_list);
	});
	connect(m_tableDecks,&TableDecks::discardPileClicked,this,&RoomScene::toggleDiscards);
	connect(m_tableDecks,&TableDecks::zoneClicked,this,[this](const QString&name){
		showPile(m_tableZones.value(name),name);
	});

	// create dashboard
	dashboard = new Dashboard(createDashboardButtons());
	dashboard->setObjectName("dashboard");
	dashboard->setZValue(2);
	addItem(dashboard);

	dashboard->setPlayer(Self);
	connect(Self,SIGNAL(general_changed()),dashboard,SLOT(updateAvatar()));
	connect(Self,SIGNAL(general2_changed()),dashboard,SLOT(updateSmallAvatar()));
	connect(Self,SIGNAL(general2_changed()),dashboard,SLOT(refreshLayout()));
	connect(dashboard,SIGNAL(card_selected(const Card*)),this,SLOT(enableTargets(const Card*)));
	connect(dashboard,SIGNAL(card_to_use()),this,SLOT(doOkButton()));
	connect(dashboard,SIGNAL(dialogOptionSelectionChanged(bool)),this,SLOT(onDialogOptionSelectionChanged(bool)));
	connect(dashboard,SIGNAL(cardActionButtonClicked(QString,int)),this,SLOT(onCardActionButtonClicked(QString,int)));
	connect(dashboard, &Dashboard::markCardActivated, this, [this](const QString &name, int instanceId) {
		if (!dashboard->canActivateMarkCard(name, instanceId)) return;
		clearPresentedDialogSkill(true);
		dashboard->stopPending();
		activateSkill(Sanguosha->getViewAsSkill(name), instanceId);
	});
	connect(ClientInstance, &Client::move_cards_got, dashboard, &Dashboard::updateMarkCards, Qt::QueuedConnection);
	connect(ClientInstance, &Client::move_cards_lost, dashboard, &Dashboard::updateMarkCards, Qt::QueuedConnection);
	connect(dashboard,SIGNAL(cardPreviewRequested(CardItem *)),this,SLOT(showTouchCardPreview(CardItem *)));
	//connect(dashboard,SIGNAL(add_equip_skill(const Skill*,bool)),this,SLOT(addSkillButton(const Skill*,bool)));
	//connect(dashboard,SIGNAL(remove_equip_skill(QString)),this,SLOT(detachSkill(QString)));

	connect(Self,SIGNAL(pile_changed(QString)),dashboard,SLOT(updatePile(QString)));

	// add role ComboBox
	connect(Self,SIGNAL(role_changed(QString)),dashboard,SLOT(updateRole(QString)));

	if(ClientInstance->getReplayer()){
		dashboard->hideControlButtons();
		CrashHandler::setGamePhase(CrashHandler::PhaseReplay);
		m_replay->createPlaybackUi(dashboard);
	} else {
		CrashHandler::setGamePhase(CrashHandler::PhasePlaying);
	}

	response_skill = new ResponseSkill;
	response_skill->setParent(this);
	showorpindian_skill = new ShowOrPindianSkill;
	showorpindian_skill->setParent(this);
	discard_skill = new DiscardSkill;
	discard_skill->setParent(this);
	yiji_skill = new NosYijiViewAsSkill;
	yiji_skill->setParent(this);
	choose_skill = new ChoosePlayerSkill;
	choose_skill->setParent(this);

	miscellaneous_menu = new QMenu(main_window);

	change_general_menu = new QMenu(main_window);

	m_add_robot_menu = new QMenu(main_window);

	// do signal-slot connections
	connect(ClientInstance,SIGNAL(player_added(ClientPlayer*)),SLOT(addPlayer(ClientPlayer*)));
	connect(ClientInstance, &Client::managedTimelineSnapshotStarting,
		this, &RoomScene::resetManagedTimelinePresentation);
	connect(ClientInstance, &Client::equipAreaOccupancyChanged, this, &RoomScene::refreshEquipOccupancy,
		Qt::QueuedConnection);
	// An occupied area that gains or loses a card changes what its occupier borrows.
	auto refreshOccupiedAreas = [this]() {
		if (ClientInstance->hasEquipAreaOccupancy()) refreshEquipOccupancy();
	};
	connect(ClientInstance, &Client::move_cards_got, this, refreshOccupiedAreas, Qt::QueuedConnection);
	connect(ClientInstance, &Client::move_cards_lost, this, refreshOccupiedAreas, Qt::QueuedConnection);
	connect(ClientInstance, &Client::managedRewindStateChanged, this, [this]() {
		if (managed_start_game) showOwnerButtons(Self && Self->isOwner());
	});
	connect(ClientInstance, &Client::gamePresentationStateChanged, this, [this]() {
		if (managed_start_game) showOwnerButtons(Self && Self->isOwner());
	});
	connect(ClientInstance,SIGNAL(player_removed(QString)),SLOT(removePlayer(QString)));
	connect(ClientInstance,SIGNAL(generals_got(QStringList)),this,SLOT(chooseGeneral(QStringList)));
	connect(ClientInstance, &Client::hegemony_generals_got, this, &RoomScene::chooseHegemonyGenerals);
	connect(ClientInstance,SIGNAL(generals_viewed(QString,QStringList)),this,SLOT(viewGenerals(QString,QStringList)));
	connect(ClientInstance,SIGNAL(suits_got(QStringList)),this,SLOT(chooseSuit(QStringList)));
	connect(ClientInstance,SIGNAL(options_got(QString,QStringList,QString,QString)),this,
			SLOT(chooseOption(QString,QStringList,QString,QString)));
	connect(ClientInstance,SIGNAL(cards_got(const ClientPlayer*,QString,QString,bool,Card::HandlingMethod,QList<int>,bool)),
		this,SLOT(chooseCard(const ClientPlayer*,QString,QString,bool,Card::HandlingMethod,QList<int>,bool)));
	connect(ClientInstance,SIGNAL(roles_got(QString,QStringList)),this,SLOT(chooseRole(QString,QStringList)));
	connect(ClientInstance,SIGNAL(directions_got()),this,SLOT(chooseDirection()));
	connect(ClientInstance,SIGNAL(orders_got(QSanProtocol::Game3v3ChooseOrderCommand)),this,SLOT(chooseOrder(QSanProtocol::Game3v3ChooseOrderCommand)));
	connect(ClientInstance,SIGNAL(trigger_order_got(QVariantList,bool)),this,SLOT(chooseTriggerOrder(QVariantList,bool)));
	connect(ClientInstance,SIGNAL(kingdoms_got(QStringList)),this,SLOT(chooseKingdom(QStringList)));
	connect(ClientInstance,SIGNAL(seats_arranged(QList<const ClientPlayer*>)),SLOT(arrangeSeats(QList<const ClientPlayer*>)));
	connect(ClientInstance,SIGNAL(status_changed(Client::Status,Client::Status)),this,SLOT(updateStatus(Client::Status,Client::Status)));
	connect(ClientInstance,SIGNAL(avatars_hiden()),this,SLOT(hideAvatars()));
	connect(ClientInstance,SIGNAL(hp_changed(QString,int,int,int)),SLOT(changeHp(QString,int,int,int)));
	connect(ClientInstance,SIGNAL(maxhp_changed(QString,int)),SLOT(changeMaxHp(QString,int)));
	connect(ClientInstance,SIGNAL(pile_reset()),this,SLOT(resetPiles()));
	connect(ClientInstance,SIGNAL(update_areas(QString)),this,SLOT(updateAreas(QString)));
	connect(ClientInstance,SIGNAL(update_handcards(QString)),this,SLOT(updateHandcards(QString)));
	//connect(ClientInstance,SIGNAL(round_add()),this,SLOT(addRound()));
	connect(ClientInstance,SIGNAL(player_killed(QString)),this,SLOT(killPlayer(QString)));
	connect(ClientInstance,SIGNAL(player_revived(QString)),this,SLOT(revivePlayer(QString)));
	connect(ClientInstance,SIGNAL(card_shown(QString,QList<int>)),this,SLOT(showCard(QString,QList<int>)));
	connect(ClientInstance,SIGNAL(virtual_card_shown(QString,QString,QString,int,QString,QList<int>,QString)),
		this,SLOT(showVirtualCard(QString,QString,QString,int,QString,QList<int>,QString)));
	connect(ClientInstance,SIGNAL(gongxin(QList<int>,bool,QList<int>)),this,SLOT(doGongxin(QList<int>,bool,QList<int>)));
	connect(ClientInstance,SIGNAL(focus_moved(QStringList,QSanProtocol::Countdown,int)),this,SLOT(moveFocus(QStringList,QSanProtocol::Countdown,int)));
	connect(ClientInstance,SIGNAL(emotion_set(QString,QString)),this,SLOT(setEmotion(QString,QString)));
	connect(ClientInstance,SIGNAL(change_table_bg(QString)),this,SLOT(changeTableBg(QString)));
	connect(ClientInstance, &Client::ui_theme_changed, this, &RoomScene::refreshThemedElements);
	connect(ClientInstance,SIGNAL(skill_invoked(QString,QString)),this,SLOT(showSkillInvocation(QString,QString)));
	connect(ClientInstance,SIGNAL(skill_acquired(const ClientPlayer*,QString)),this,SLOT(acquireSkill(const ClientPlayer*,QString)));
	connect(ClientInstance,SIGNAL(animated(int,QStringList)),this,SLOT(doAnimation(int,QStringList)));
	connect(ClientInstance,SIGNAL(role_state_changed(QString)),this,SLOT(updateRoles(QString)));
	connect(ClientInstance,SIGNAL(switch_control_context(QString)),this,SLOT(switchControlContext(QString)));
	connect(ClientInstance,SIGNAL(event_received(const QVariant)),this,SLOT(handleGameEvent(const QVariant)));
#if QSAN_ENABLE_QML
	connect(ClientInstance,&Client::qml_interact,this,&RoomScene::onQmlInteract);
#endif

	connect(ClientInstance,SIGNAL(game_started()),this,SLOT(onGameStart()));
	connect(ClientInstance,SIGNAL(game_over()),this,SLOT(onGameOver()));
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	connect(ClientInstance, &Client::characterGrowthProgressChanged, this, [this](const QStringList &directions) {
		m_characterGrowthDirections = directions;
	});
#endif
	connect(ClientInstance,SIGNAL(standoff()),this,SLOT(onStandoff()));

	connect(ClientInstance,SIGNAL(move_cards_lost(int,QList<CardsMoveStruct>)),this,SLOT(loseCards(int,QList<CardsMoveStruct>)));
	connect(ClientInstance,SIGNAL(move_cards_got(int,QList<CardsMoveStruct>)),this,SLOT(getCards(int,QList<CardsMoveStruct>)));

	connect(ClientInstance,SIGNAL(nullification_asked(bool)),dashboard,SLOT(controlNullificationButton(bool)));
	connect(ClientInstance,SIGNAL(card_tip()),dashboard,SLOT(cardTip()));

	connect(ClientInstance,SIGNAL(assign_asked()),this,SLOT(startAssign()));
	connect(ClientInstance,SIGNAL(start_in_xs()),this,SLOT(startInXs()));

	connect(ClientInstance,&Client::skill_updated,this,&RoomScene::updateSkill);
	connect(ClientInstance, &Client::skill_instances_reset, this, [this]() { updateSkillButtons(); });
	connect(ClientInstance, &Client::skill_instance_amount_changed, this,
		[this](const ClientPlayer *, const QString &, int) {
			updateSkillButtons();
			enableTargets(dashboard->getSelected());
			updateSelectedTargets();
		});
	connect(ClientInstance, &Client::skill_instance_correct_state_changed, this,
		[this](const ClientPlayer *, const QString &, int, const QString &) {
			updateSkillButtons();
			enableTargets(dashboard->getSelected());
			updateSelectedTargets();
		});
	connect(ClientInstance, &Client::skill_instance_state_changed, this,
		[this](const ClientPlayer *, const QString &, int, const QString &) {
			updateSkillButtons();
			enableTargets(dashboard->getSelected());
			updateSelectedTargets();
		});
	connect(ClientInstance, &Client::skill_preshow_changed, this,
		[this](const ClientPlayer *player, const QVariantMap &changedStates) {
			if (player != Self)
				return;
			for (QSanSkillButton *button : m_skillButtons) {
				if (button == nullptr)
					continue;
				const auto it = changedStates.constFind(button->objectName());
				if (it == changedStates.constEnd())
					continue;
				const QString &skillName = it.key();
				const bool preshowed = it.value().toBool();
				const bool canPreshow = ServerInfo.EnableHegemony && player == Self
					&& player->canPreshowSkill(skillName);
				button->setPreshowEnabled(skillName, canPreshow, preshowed);
				const Skill *skill = button->getSkill();
				QString baseName;
				const int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
				if (skill != nullptr && canPreshow)
					button->setToolTip(buildOracleTooltip(
						skill->getOracleText(Self), skill->getDescription(Self, instanceId)) + QLatin1String("\n")
						+ (preshowed ? tr("Pre-shown. Click to cancel.")
						             : tr("Click to pre-show this skill.")));
				else if (skill != nullptr)
					button->setToolTip(buildOracleTooltip(
						skill->getOracleText(Self), skill->getDescription(Self, instanceId)));
			}
		});
	connect(ClientInstance,&Client::card_description_updated,this,&RoomScene::updateCardDescription);

	m_guanxingBox = new GuanxingBox;
	m_guanxingBox->hide();
	addItem(m_guanxingBox);
	m_guanxingBox->setZValue(20000.0);

	connect(ClientInstance, &Client::guanxing, m_guanxingBox, &GuanxingBox::doGuanxing);
	connect(ClientInstance, &Client::mirror_guanxing_start, m_guanxingBox, &GuanxingBox::mirrorGuanxingStart);
	connect(ClientInstance, &Client::mirror_guanxing_move, m_guanxingBox, &GuanxingBox::mirrorGuanxingMove);
	connect(ClientInstance, &Client::mirror_guanxing_finish, m_guanxingBox, &GuanxingBox::clear);
	m_guanxingBox->moveBy(-120, 0);

	m_guhuoBox = new GuhuoBox;
	m_chooseGeneralBox = new ChooseGeneralBox;
	addItem(m_chooseGeneralBox);
	m_chooseGeneralBox->setZValue(20002.0);
	if (ClientCore *core = ClientInstance->interactionCore()) {
		// Replacing or cancelling a request retires its previous draft and countdown.

		connect(core, &ClientCore::requestStarted, m_chooseGeneralBox, &ChooseGeneralBox::clear);
		connect(core, &ClientCore::requestCancelled, m_chooseGeneralBox, &ChooseGeneralBox::clear);
		connect(core, &ClientCore::responseAccepted, m_chooseGeneralBox, &ChooseGeneralBox::clear);
	}
	m_guhuoBox->hide();
	m_guhuoBox->setZValue(20001.0);
	addItem(m_guhuoBox);
	connect(ClientInstance, &Client::guhuoBox, m_guhuoBox, &GuhuoBox::doGuhuoBox);

	m_chooseTriggerOrderBox = new ChooseTriggerOrderBox();
	m_chooseTriggerOrderBox->hide();
	addItem(m_chooseTriggerOrderBox);
	m_chooseTriggerOrderBox->setZValue(21);

	card_container = new CardContainer();
	card_container->hide();
	addItem(card_container);
	card_container->setZValue(12);

	connect(card_container,SIGNAL(item_chosen(int)),ClientInstance,SLOT(onPlayerChooseAG(int)));
	connect(card_container,SIGNAL(item_gongxined(int)),ClientInstance,SLOT(onPlayerReplyGongxin(int)));
	connect(ClientInstance->interactionCore(), &ClientCore::requestStarted, this, [this]() {
		// A replacement can retain the same Client status; do not reuse the old request's skill choices.

		if (m_presentedDialog && m_presentedDialogRequest != ClientInstance->interactionCore()->activeRequestId())
			clearPresentedDialogSkill(true);
	});
	connect(ClientInstance->interactionCore(), &ClientCore::requestCancelled, this, [this]() {
		if (m_presentedDialog) clearPresentedDialogSkill(true);
		if (card_container->gongxinActive()) card_container->clear();
		if (m_chooseTriggerOrderBox->hasActiveChoice()) m_chooseTriggerOrderBox->clear();
	});

	connect(ClientInstance,SIGNAL(ag_filled(QList<int>,QList<int>)),this,SLOT(fillCards(QList<int>,QList<int>)));
	connect(ClientInstance,SIGNAL(ag_taken(ClientPlayer*,int,bool)),this,SLOT(takeAmazingGrace(ClientPlayer*,int,bool)));
	connect(ClientInstance,SIGNAL(ag_cleared()),card_container,SLOT(clear()));

	card_container->moveBy(-120,0);

	pileContainer = new PileContainer();
	pileContainer->hide();
	addItem(pileContainer);
	pileContainer->setZValue(12);

	connect(ClientInstance,SIGNAL(skill_attached(const ClientPlayer*,QString)),this,SLOT(attachSkill(const ClientPlayer*,QString)));
	connect(ClientInstance,SIGNAL(skill_detached(const ClientPlayer*,QString)),this,SLOT(detachSkill(const ClientPlayer*,QString)));

	enemy_box = nullptr;
	self_box = nullptr;
	m_kofArrange = nullptr;

	if(ServerInfo.GameMode=="06_3v3"||ServerInfo.GameMode=="02_1v1"||ServerInfo.GameMode=="06_XMode"){
		m_kofArrange = new KofArrangeController(this,this);
		connect(m_kofArrange,SIGNAL(touchPreviewRequested(CardItem *)),this,SLOT(showTouchCardPreview(CardItem *)));

		if(ServerInfo.GameMode!="06_XMode"){
			connect(ClientInstance,SIGNAL(generals_filled(QStringList)),m_kofArrange,SLOT(fillGenerals(QStringList)));
			connect(ClientInstance,SIGNAL(general_asked()),m_kofArrange,SLOT(startGeneralSelection()));
			connect(ClientInstance,SIGNAL(general_taken(QString,QString,QString)),m_kofArrange,SLOT(takeGeneral(QString,QString,QString)));
			connect(ClientInstance,SIGNAL(general_recovered(int,QString)),m_kofArrange,SLOT(recoverGeneral(int,QString)));
		}
		connect(ClientInstance,SIGNAL(arrange_started(QString)),m_kofArrange,SLOT(startArrange(QString)));

		QAction*action = change_general_menu->addAction(tr("Change general ..."));
		// Keep the optional general editor lazy so large catalogues do not block other requests.

		connect(action, &QAction::triggered, this,
			[this, generalChanger = QPointer<FreeChooseDialog>()]() mutable {
				if (!generalChanger) {
					generalChanger = new FreeChooseDialog("", this->main_window);
					connect(generalChanger, &FreeChooseDialog::general_chosen,
						m_kofArrange, &KofArrangeController::changeGeneral);
				}
				generalChanger->exec();
			});

		if(ServerInfo.GameMode=="02_1v1"){
			enemy_box = new KOFOrderBox(false,this);
			self_box = new KOFOrderBox(true,this);

			enemy_box->hide();
			self_box->hide();

			connect(ClientInstance,SIGNAL(general_revealed(bool,QString)),this,SLOT(revealGeneral(bool,QString)));
		}
	}

	// chat box
	chat_box = new GifChatBox;
	chat_box->setObjectName("chat_box");
	chat_box_widget = addWidget(chat_box);
	chat_box_widget->setObjectName("chat_box_widget");
	chat_box_widget->setZValue(7);
	chat_box->setReadOnly(true);
	connect(ClientInstance,SIGNAL(line_spoken(QString)),chat_box,SLOT(append(QString)));
	connect(ClientInstance,SIGNAL(player_speak(const QString&,const QString&)),
		this,SLOT(showBubbleChatBox(const QString&,const QString&)));

	QScrollBar*bar = chat_box->verticalScrollBar();
	QFile file("qss/scroll.qss");
	if(file.open(QIODevice::ReadOnly)){
		QTextStream stream(&file);
		bar->setStyleSheet(stream.readAll());
	}

	// chat edit
	chat_edit = new QLineEdit;
	chat_edit->setObjectName("chat_edit");
	chat_edit->setMaxLength(500);
	chat_edit_widget = addWidget(chat_edit);
	chat_edit_widget->setObjectName("chat_edit_widget");
	chat_edit_widget->setZValue(8);
	connect(chat_edit,SIGNAL(returnPressed()),this,SLOT(speak()));
	chat_edit->setPlaceholderText(tr("Please enter text to chat ... "));

	chat_widget = new ChatWidget();
	chat_widget->setZValue(8);
	addItem(chat_widget);
	connect(chat_widget,SIGNAL(return_button_click()),this,SLOT(speak()));
	connect(chat_widget,SIGNAL(chat_widget_msg(QString)),this,SLOT(appendChatEdit(QString)));
	connect(chat_widget, SIGNAL(gift_mode_activated(QString)), this, SLOT(onGiftModeActivated(QString)));

	// The emotion icons are artwork; without it the panel stays unset and its shortcut does nothing.
	if (QSanSkinFactory::isArtworkInstalled()) {
		m_emotionPanel = new EmotionPanel();
		connect(m_emotionPanel, SIGNAL(emotionSelected(int)), this, SLOT(onEmotionIconSelected(int)));
	}

	if(ServerInfo.DisableChat)
		chat_edit_widget->hide();

	// log box
	log_box = new ClientLogBox;
	log_box->setObjectName("log_box");
	applyThemedText();

	log_box_widget = addWidget(log_box);
	log_box_widget->setZValue(8);
	log_box_widget->setParent(this);
	log_box_widget->setObjectName("log_box_widget");
	connect(ClientInstance,SIGNAL(log_received(QStringList)),log_box,SLOT(appendLog(QStringList)));

	m_timerLabel = new TimerLabel(this);
	m_timerLabel->resize(60,30);
	m_timerLabel->setStyleSheet("background-color:transparent");

	/*prompt_box = new Window(nullptr,QSize(480,200));
	prompt_box->setOpacity(0);
	prompt_box->setFlag(QGraphicsItem::ItemIsMovable);
	prompt_box->shift();
	prompt_box->setZValue(11);
	prompt_box->keepWhenDisappear();

	prompt_box_widget = new PromptInfoItem();
	prompt_box_widget->setParent(prompt_box);
	addItem(prompt_box_widget);
	prompt_box_widget->setDocument(ClientInstance->getPromptDoc());*/

	prompt_box = new Window("提示",QSize(650,200));
	prompt_box->setFlag(QGraphicsItem::ItemIsMovable);
	prompt_box->setOpacity(0);
	prompt_box->shift();
	prompt_box->setZValue(13);
	prompt_box->keepWhenDisappear();

	prompt_box_widget = new QGraphicsTextItem(prompt_box);
	prompt_box_widget->setParent(prompt_box);
	prompt_box_widget->setPos(15,30);
	// The text skin paints the prompt box cream (skins/fulltextSkin.image.json, tip.png), where
	// yellow is unreadable (about 1.2:1); use dark brown text and a dark green title there.
	const QSanSkinFactory &skinFactory = QSanSkinFactory::getInstance();
	if (skinFactory.getCurrentSkinName() == skinFactory.S_TEXT_SKIN_NAME) {
		prompt_box->setTitleColor(QColor(0x28, 0x5e, 0x2a));
		prompt_box_widget->setDefaultTextColor(QColor(0x3b, 0x2a, 0x14));
	} else {
		prompt_box_widget->setDefaultTextColor(Qt::yellow);
	}

	QTextDocument*prompt_doc = ClientInstance->getPromptDoc();
	prompt_doc->setTextWidth(630);//(prompt_box->boundingRect().width());
	prompt_box_widget->setDocument(prompt_doc);

	QFont qf = UiConfig.SmallFont;
	qf.setPixelSize(21);
	qf.setStyleStrategy(QFont::PreferAntialias);
	qf.setFamily("KaiTi");
	qf.setBold(true);
	prompt_box_widget->setFont(qf);

	addItem(prompt_box);

	m_tableBg = new QGraphicsPixmapItem;
	m_tableBg->setZValue(-1);
	m_tableBg->setTransformationMode(Qt::SmoothTransformation);
	m_pixmapDeviceScale = 1.0;

	addItem(m_tableBg);

	QHBoxLayout*skill_dock_layout = new QHBoxLayout;
	QMargins margins = skill_dock_layout->contentsMargins();
	margins.setTop(0);
	margins.setBottom(5);
	skill_dock_layout->setContentsMargins(margins);
	skill_dock_layout->addStretch();

	m_rolesBoxBackgroundOrig = G_ROOM_SKIN.getPixmapFromFileName("image/system/state.png", true);
	m_rolesBoxBackground = m_rolesBoxBackgroundOrig;
	m_rolesBox = new QGraphicsPixmapItem;
	m_rolesBox->setTransformationMode(Qt::SmoothTransformation);
	addItem(m_rolesBox);
	QString roles = Sanguosha->getRoles(ServerInfo.GameMode);
	m_pileCardNumInfoTextBox = addText("");
	m_pileCardNumInfoTextBox->setParentItem(m_rolesBox);
	m_pileCardNumInfoTextBox->setDocument(ClientInstance->getLinesDoc());
	m_pileCardNumInfoTextBox->setDefaultTextColor(UiConfig.TextEditColor);
	connect(ClientInstance->getLinesDoc(), &QTextDocument::contentsChanged, this, &RoomScene::fitPileInfoText);
	updateRoles(roles);

	control_panel = addRect(0,0,500,150,Qt::NoPen);
	//control_panel->hide();

	add_robot = nullptr;
	start_game = nullptr;
	return_to_main_menu = nullptr;
	if(ServerInfo.EnableAI){
		add_robot = new Button(tr("Add robots"));
		add_robot->setParentItem(control_panel);
		add_robot->setTransform(QTransform::fromTranslate(-add_robot->boundingRect().width()/2,-add_robot->boundingRect().height()/2),true);
		add_robot->setPos(0,-add_robot->boundingRect().height()-10);
		add_robot->hide();

		start_game = new Button(tr("Start new game"));
		start_game->setParentItem(control_panel);
		start_game->setToolTip(tr("Fill robots and start a new game"));
		start_game->setTransform(QTransform::fromTranslate(-start_game->boundingRect().width()/2,-start_game->boundingRect().height()/2),true);
		start_game->setPos(0,0);
		start_game->hide();

		connect(add_robot,SIGNAL(clicked()),this,SLOT(addRobot()));
		connect(start_game,SIGNAL(clicked()),this,SLOT(fillRobots()));
		connect(Self,SIGNAL(owner_changed(bool)),this,SLOT(showOwnerButtons(bool)));
	}

	managed_start_game = new Button(tr("Start restricted game"));
	managed_start_game->setObjectName(QStringLiteral("managedStartGame"));
	managed_start_game->setParentItem(control_panel);
	managed_start_game->setTransform(QTransform::fromTranslate(-managed_start_game->boundingRect().width()/2,
		-managed_start_game->boundingRect().height()/2), true);
	managed_start_game->setPos(0,0);
	managed_start_game->hide();
	connect(managed_start_game, &Button::clicked, this, [this]() {
		if (ClientInstance) ClientInstance->requestManagedRewindGameStart();
	});
	showOwnerButtons(Self && Self->isOwner());

	return_to_main_menu = new Button(tr("Return to main menu"));
	return_to_main_menu->setParentItem(control_panel);
	return_to_main_menu->setTransform(QTransform::fromTranslate(-return_to_main_menu->boundingRect().width()/2,-return_to_main_menu->boundingRect().height()/2),true);
	return_to_main_menu->setPos(0,return_to_main_menu->boundingRect().height()+10);
	return_to_main_menu->show();

	connect(return_to_main_menu,SIGNAL(clicked()),this,SIGNAL(return_to_start()));
	//control_panel->show();

	animations = new EffectAnimation();
	animations->setParent(this);

	// Use QGraphicsSceneLinearIndex: synchronous deletion of embedded widgets can leave stale BSP entries.
	// The scene also has many moving items, so avoiding repeated BSP rebuilds suits this workload.












	setItemIndexMethod(QGraphicsScene::NoIndex);

	// Do not create a Spine controller when effects are disabled; every caller handles the absent controller.


	// call site already null-guards, so semantics are unchanged.
#if QSAN_ENABLE_SPINE
	if (G_EFFECTS.spineEnabled()) {
		_spineActionController = new CharacterSpineActionController(this, this);
		_spineActionController->setAssetPathPrefix("image");
		connect(_spineActionController, &CharacterSpineActionController::actionStarted,
			this, [](const QString &, ActionType) {});
		connect(_spineActionController, &CharacterSpineActionController::actionFinished,
			this, [](const QString &, ActionType) {});
		connect(_spineActionController, &CharacterSpineActionController::skinBackgroundChanged,
			this, [this](const QString &playerId, const QString &bgPath) {
			// Find the matching Photo or Dashboard and set its dynamic background
			if (Self && playerId == Self->objectName()) {
				if (dashboard) dashboard->setDynamicBackground(bgPath);
			} else if (name2photo.contains(playerId)) {
				name2photo[playerId]->setDynamicBackground(bgPath);
			}
		});
		connect(_spineActionController, &CharacterSpineActionController::actionUnavailable,
			this, [](const QString &, ActionType) {});
	}
#endif

	pausing_item = new QGraphicsRectItem;
	pausing_text = new QGraphicsSimpleTextItem(tr("Paused ..."));
	addItem(pausing_item);
	addItem(pausing_text);

	pausing_item->setOpacity(0.36);
	pausing_item->setZValue(33);

	QFont font = UiConfig.BigFont;
	font.setPixelSize(100);
	pausing_text->setFont(font);
	pausing_text->setBrush(Qt::white);
	pausing_text->setZValue(34);

	pausing_item->hide();
	pausing_text->hide();

	pindian_box = new Window(tr("pindian"),QSize(255,200),"image/system/pindian.png");
	pindian_box->setFlag(QGraphicsItem::ItemIsMovable);
	pindian_box->setOpacity(0);
	pindian_box->shift();
	pindian_box->setZValue(15);
	pindian_box->keepWhenDisappear();
	addItem(pindian_box);

	pindian_from_card = nullptr;
	pindian_to_card = nullptr;

	_m_bgEnabled = false;

	_m_isInDragAndUseMode = false;
	_m_superDragStarted = false;

	// Decode common card and result PNGs off the GUI thread; synchronous first-use decoding can block for hundreds of milliseconds.
	if (G_EFFECTS.animationsEnabled())
		PixmapAnimation::PrewarmEmotions(this, QStringList()
			<< "slash_red" << "slash_black" << "slash" << "jink" << "peach" << "analeptic"
			<< "damage" << "fire_slash" << "thunder_slash" << "chain" << "success" << "no-success"
			<< "judgegood" << "judgebad" << "nullification" << "duel" << "skill_nullify"
			<< "ex_nihilo" << "snatch" << "dismantlement" << "savage_assault" << "archery_attack"
			<< "amazing_grace" << "god_salvation" << "collateral" << "indulgence"
			<< "supply_shortage" << "lightning" << "iron_chain" << "fire_attack");/*

#ifndef QT_DEBUG
	_m_animationEngine = new QQmlEngine(this);
	_m_animationContext = new QQmlContext(_m_animationEngine->rootContext(),this);
	_m_animationComponent = new QQmlComponent(_m_animationEngine,QUrl::fromLocalFile("ui-script/animation.qml"),this);
#endif*/
}

const ClientPlayer *RoomScene::getDashboardPlayer() const
{
	return dashboard != nullptr ? dashboard->getPlayer() : nullptr;
}

QString RoomScene::currentOnsoleTarget() const
{
	ClientPlayer *controller = nullptr;
	if (!onsole_owner.isEmpty())
		controller = ClientInstance->getPlayer(onsole_owner);
	if (controller == nullptr && Self != nullptr) {
		QString ownerName = Self->getTag("onsoleFrom").toString();
		if (!ownerName.isEmpty())
			controller = ClientInstance->getPlayer(ownerName);
	}
	if (controller == nullptr)
		controller = Self;
	return controller != nullptr ? controller->property("onsole_target").toString() : QString();
}

void RoomScene::enterOnsoleContext(const QString &target_name)
{
	if (target_name.isEmpty() || Self == nullptr)
		return;

	ClientPlayer *controller = nullptr;
	if (!onsole_owner.isEmpty())
		controller = ClientInstance->getPlayer(onsole_owner);
	if (controller == nullptr) {
		QString ownerName = Self->getTag("onsoleFrom").toString();
		if (!ownerName.isEmpty())
			controller = ClientInstance->getPlayer(ownerName);
	}
	if (controller == nullptr)
		controller = Self;

	ClientPlayer *target = ClientInstance->getPlayer(target_name);
	if (target == nullptr || target == Self)
		return;

	if (Self != controller)
		Self->removeTag("onsoleFrom");

	onsole_owner = controller->objectName();
	target->setTag("onsoleFrom", onsole_owner);
	Self = target;
	switchControlContext(target->objectName());
}

void RoomScene::exitOnsoleContext()
{
	QString controllerName = onsole_owner;
	if (controllerName.isEmpty() && Self != nullptr)
		controllerName = Self->getTag("onsoleFrom").toString();

	ClientPlayer *controlled = Self;
	ClientPlayer *controller = ClientInstance->getPlayer(controllerName);
	if (controlled != nullptr)
		controlled->removeTag("onsoleFrom");
	onsole_owner.clear();

	if (controller == nullptr || controller == controlled)
		return;

	Self = controller;
	switchControlContext(controller->objectName());
}

RoomScene::~RoomScene()
{
    stopTransientAnimations();
    delete m_resultDialog.data();
    delete m_chatController;
    m_chatController = nullptr;
    delete m_inputRouter;
    m_inputRouter = nullptr;
    // Detach the secondary document views before their scene-owned sources die.
    delete m_overlayHost;
    delete m_largeRoomOverview;
	delete m_gamePresentation;
	m_gamePresentation = nullptr;
	delete m_replay;
	m_replay = nullptr;

	if(RoomSceneInstance==this)
		RoomSceneInstance = nullptr;

#if QSAN_ENABLE_SPINE
	_activeSpineItems.clear();
	if (_spineActionController) {
		delete _spineActionController;
		_spineActionController = nullptr;
	}
#endif
}

void RoomScene::trackTransientAnimation(QAbstractAnimation *animation)
{
    if (!animation)
        return;
    m_transientAnimations.erase(std::remove_if(m_transientAnimations.begin(), m_transientAnimations.end(),
        [](const QPointer<QAbstractAnimation> &entry) { return entry.isNull(); }), m_transientAnimations.end());
    m_transientAnimations.append(animation);
    connect(animation, &QObject::destroyed, this, [this, animation]() {
        m_transientAnimations.erase(std::remove_if(m_transientAnimations.begin(), m_transientAnimations.end(),
            [animation](const QPointer<QAbstractAnimation> &entry) {
                return entry.isNull() || entry.data() == animation;
            }), m_transientAnimations.end());
    });
}

void RoomScene::stopTransientAnimations()
{
    QList<QPointer<QAbstractAnimation> > animations;
    animations.swap(m_transientAnimations);
    for (const QPointer<QAbstractAnimation> &animation : animations) {
        if (!animation)
            continue;
        // Preserve the completion guard while the animation's graphics target still exists.
        QObject::disconnect(animation.data(), nullptr, this, nullptr);
        animation->stop();
        delete animation.data();
    }
}

void RoomScene::handleGameEvent(const QVariant&args)
{
	const QVariantMap event = args.toMap();
	if(event.isEmpty()) return;

	switch ((GameEventType)event.value(QStringLiteral("event")).toInt()){
	case S_GAME_EVENT_PLAYER_DYING: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->setSaveMeIcon(true);
		Photo*photo = qobject_cast<Photo*>(container);
		if(photo) photo->setFrame(Photo::S_FRAME_SOS);
		break;
	}
	case S_GAME_EVENT_PLAYER_QUITDYING: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->setSaveMeIcon(false);
		Photo*photo = qobject_cast<Photo*>(container);
		if(photo) photo->setFrame(Photo::S_FRAME_NO_FRAME);
		break;
	}
	case S_GAME_EVENT_HUASHEN: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		QString huashenGeneral = event.value(QStringLiteral("general_name")).toString();
		QString huashenSkill = event.value(QStringLiteral("skill_name")).toString();
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->startHuaShen(huashenGeneral,huashenSkill);
		break;
	}
	case S_GAME_EVENT_PLAY_EFFECT: {
		int type = event.value(QStringLiteral("audio_type")).toInt();
		if(type==0) break;
		QString skillName = event.value(QStringLiteral("skill_name")).toString();

		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		const QString category = event.value(QStringLiteral("category")).toString();

		if(player){
			QString generalName;
			int skinIndex = 0;
			const General*general = player->getGeneral();
			if(general && general->hasSkill(skillName, true)){
				generalName = general->objectName();
				skinIndex = Config.value(QString("HeroSkin/%1").arg(generalName), 0).toInt();
				type = Sanguosha->revisesAudioType(generalName, skillName, type);
			}
			if(generalName.isEmpty()){
				general = player->getGeneral2();
				if(general && general->hasSkill(skillName, true)){
					generalName = general->objectName();
					skinIndex = Config.value(QString("HeroSkin/%1").arg(generalName), 0).toInt();
					type = Sanguosha->revisesAudioType(generalName, skillName, type);
				}
			}
			if(!generalName.isEmpty()){
				Sanguosha->playAudioEffect(G_ROOM_SKIN.getPlayerAudioEffectPathWithGeneral(
					skillName, category, type, generalName, skinIndex));
				break;
			}
		}

		Sanguosha->playAudioEffect(G_ROOM_SKIN.getPlayerAudioEffectPath(skillName,category,type));
		break;
	}
	case S_GAME_EVENT_JUDGE_RESULT: {
		int cardId = event.value(QStringLiteral("card_id")).toInt();
		bool takeEffect = event.value(QStringLiteral("take_effect")).toBool();
		m_tablePile->showJudgeResult(cardId,takeEffect);
		break;
	}
	case S_GAME_EVENT_DETACH_SKILL: {
		QString player_name = event.value(QStringLiteral("player_name")).toString();
		QString skill_name = event.value(QStringLiteral("skill_name")).toString();

		ClientPlayer*player = ClientInstance->getPlayer(player_name);
		player->detachSkill(skill_name);
		if(player==Self) detachSkill(skill_name);

		if(event.contains(QStringLiteral("translation_suffix")))
			Sanguosha->addTranslationEntry(":"+skill_name,Sanguosha->translate(":"+skill_name+event.value(QStringLiteral("translation_suffix")).toString()));

		// stop huashen animation
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		if(skill_name.contains("huashen")) container->stopHuaShen();
		// Refresh the hand-count display when inovation_fengbi is gained or lost.
		if(skill_name=="inovation_fengbi"&&container) container->updateHandcardNum();
		//container->updateAvatarTooltip();
		break;
	}
	case S_GAME_EVENT_ACQUIRE_SKILL: {
		QString player_name = event.value(QStringLiteral("player_name")).toString();
		QString skill_name = event.value(QStringLiteral("skill_name")).toString();

		ClientPlayer*player = ClientInstance->getPlayer(player_name);
		player->acquireSkill(skill_name);
		if(player==Self) acquireSkill(player,skill_name);/*

		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateAvatarTooltip();*/
		if(skill_name=="inovation_fengbi"){
			PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
			if(container) container->updateHandcardNum();
		}
		break;
	}
	case S_GAME_EVENT_ADD_SKILL: {
		QString player_name = event.value(QStringLiteral("player_name")).toString();
		QString skill_name = event.value(QStringLiteral("skill_name")).toString();

		ClientPlayer*player = ClientInstance->getPlayer(player_name);
		player->addSkill(skill_name);/*

		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateAvatarTooltip();*/
		if(skill_name=="inovation_fengbi"){
			PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
			if(container) container->updateHandcardNum();
		}
		break;
	}
	case S_GAME_EVENT_LOSE_SKILL: {
		QString player_name = event.value(QStringLiteral("player_name")).toString();
		QString skill_name = event.value(QStringLiteral("skill_name")).toString();

		ClientPlayer*player = ClientInstance->getPlayer(player_name);
		player->loseSkill(skill_name);/*

		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateAvatarTooltip();*/
		if(skill_name=="inovation_fengbi"){
			PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
			if(container) container->updateHandcardNum();
		}
		break;
	}
	case S_GAME_EVENT_PREPARE_SKILL:
		updateSkillButtons(true);
	case S_GAME_EVENT_UPDATE_SKILL: {
		break;
	}
	case S_GAME_EVENT_CHANGE_GENDER: {
		QString player_name = event.value(QStringLiteral("player_name")).toString();
		General::Gender gender = (General::Gender)event.value(QStringLiteral("gender")).toInt();

		ClientPlayer*player = ClientInstance->getPlayer(player_name);
		player->setGender(gender);

		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateAvatar();// For Lu Boyan
		break;
	}
	case S_GAME_EVENT_AVATAR_ICON: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		if(event.value(QStringLiteral("secondary")).toBool()) container->updateSmallAvatar();
		else container->updateAvatar();
		break;
	}
	case S_GAME_EVENT_CHANGE_HERO: {
		QString playerName = event.value(QStringLiteral("player_name")).toString();
		QString newHeroName = event.value(QStringLiteral("general_name")).toString();
		bool isSecondaryHero = event.value(QStringLiteral("secondary")).toBool();
		bool sendLog = event.value(QStringLiteral("send_log")).toBool();
		qDebug() << "S_GAME_EVENT_CHANGE_HERO - playerName:" << playerName << "newHeroName:" << newHeroName << "isSecondaryHero:" << isSecondaryHero;
		const General*hero = Sanguosha->getGeneral(newHeroName);
		ClientPlayer*player = ClientInstance->getPlayer(playerName);
		qDebug() << "S_GAME_EVENT_CHANGE_HERO - player:" << (player ? player->objectName() : "null") << "Self:" << (Self ? Self->objectName() : "null") << "player==Self:" << (player == Self);
		if (isSecondaryHero && newHeroName.isEmpty()) {
			if (player) {
				const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
				const General *oldGeneral = player->getGeneral2();
				if (player == activePlayer && oldGeneral) {
					foreach (const Skill *skill, oldGeneral->getVisibleSkills())
						detachSkill(skill->objectName());
				}
				player->setGeneral2Name("");
				PlayerCardContainer *container = qobject_cast<PlayerCardContainer *>(
					_getGenericCardContainer(Player::PlaceHand, player));
				if (container)
					container->updateSmallAvatar();
			}
			break;
		}
		if(hero==nullptr) break;
		qDebug() << "S_GAME_EVENT_CHANGE_HERO - hero:" << hero->objectName() << "visibleSkills:" << hero->getVisibleSkillList().length();
		PlayerCardContainer *container = qobject_cast<PlayerCardContainer *>(
			_getGenericCardContainer(Player::PlaceHand, player));
		if (container) {
			if (isSecondaryHero || player->getGeneral2())
				container->updateSmallAvatar();
			else
				container->updateAvatar();
		}
		if(sendLog){
			QString arg2,type = "#Transfigure";
			if(player->getGeneral2()||isSecondaryHero){
				type = "#TransfigureDual";
				if(isSecondaryHero) arg2 = "GeneralB";
				else arg2 = "GeneralA";
			}
			log_box->appendLog(type,playerName,QStringList(),"",newHeroName,arg2);
		}
		if(player->getMark("secondMode")>0&&player->getGeneralName()=="shenlvbu1"&&(newHeroName.startsWith("shenlvbu")))
			Sanguosha->playSystemAudioEffect("stagechange");

		// Register and preload the new hero's configured dynamic skin before its entrance animation.


#if QSAN_ENABLE_SPINE
		if (_spineActionController && player) {
			bool isPrimary = !isSecondaryHero;
			int skinIndex = Config.value(QString("HeroSkin/%1").arg(newHeroName), 0).toInt();
			QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", newHeroName);
			registerDynamicSkinForPlayer(player->objectName(), newHeroName, isPrimary);
			if (_spineActionController->hasDynamicSkin(resolvedGeneral, skinIndex)) {
				_spineActionController->preloadPlayer(player->objectName());
				bool isLocal = (player == Self);
				_spineActionController->triggerAction(
					player->objectName(), ActionType::Entrance,
					QList<QPointF>(), isLocal);
			}
		}
#endif

		if(player!=Self) break;
		qDebug() << "S_GAME_EVENT_CHANGE_HERO - processing for Self, isSecondaryHero:" << isSecondaryHero << "player->getGeneral2():" << (player->getGeneral2() ? player->getGeneral2()->objectName() : "null");
		const General*ghero = isSecondaryHero ? player->getGeneral2() : player->getGeneral();
		qDebug() << "S_GAME_EVENT_CHANGE_HERO - ghero:" << (ghero ? ghero->objectName() : "null");
		if(ghero){
			foreach(const Skill*skill,ghero->getVisibleSkills()){
				qDebug() << "S_GAME_EVENT_CHANGE_HERO - detaching skill:" << skill->objectName();
				detachSkill(skill->objectName());
				if(skill->objectName().contains("huashen"))
					dashboard->stopHuaShen();
			}
		}
		foreach(const Skill*skill,hero->getVisibleSkills()){
			qDebug() << "S_GAME_EVENT_CHANGE_HERO - attaching skill:" << skill->objectName();
			attachSkill(skill->objectName());
		}
		break;
	}
	case S_GAME_EVENT_PLAYER_REFORM: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateReformState();
		break;
	}
	case S_GAME_EVENT_SKILL_INVOKED: {
		QString skill_name = event.value(QStringLiteral("skill_name")).toString();/*
		const Skill*skill = Sanguosha->getSkill(skill_name);
		if(skill&&(skill->isAttachedLordSkill()||skill->inherits("SPConvertSkill"))) return;*/

		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		if(player&&player!=Self){
			Photo*photo = (Photo*)_getGenericCardContainer(Player::PlaceHand,player);
			if(photo) photo->showSkillName(skill_name);
		}
		break;
	}
	case S_GAME_EVENT_PAUSE: {
		bool paused = event.value(QStringLiteral("paused")).toBool();
		if(pausing_item->isVisible()!=paused){
			if(paused){
				m_timerLabel->pause();
				QBrush pausing_brush(QColor(UiRng::bounded(256),UiRng::bounded(256),UiRng::bounded(256)));
				pausing_item->setBrush(pausing_brush);
				bringToFront(pausing_item);
				bringToFront(pausing_text);
			}else
				m_timerLabel->resume();
			pausing_item->setVisible(paused);
			if(ServerInfo.GameMode=="04_boss")
				pausing_text->setText(tr("Boss Mode Level %1").arg(ClientInstance->m_bossLevel+1));
			else
				pausing_text->setText(tr("Paused ..."));
			pausing_text->setVisible(paused);
		}
		break;
	}
	case S_GAME_EVENT_REVEAL_PINDIAN: {
		QString from_name = event.value(QStringLiteral("from_player")).toString();
		QString to_name = event.value(QStringLiteral("to_player")).toString();
		int from_id = event.value(QStringLiteral("from_card_id")).toInt();
		int to_id = event.value(QStringLiteral("to_card_id")).toInt();
		bool success = event.value(QStringLiteral("success")).toBool();
		pindian_success = success;
		QString reason = event.value(QStringLiteral("reason")).toString();

		if(Config.value("EnablePindianBox",true).toBool())
			showPindianBox(from_name,from_id,to_name,to_id,reason);
		else
			setEmotion(from_name,success ? "success" : "no-success");
		break;
	}
	case S_GAME_EVENT_CHANGE_BGM: {
		if(Config.BGMVolume<=0) break;

#ifdef AUDIO_SUPPORT
		if(event.value(QStringLiteral("stop_current")).toBool()) Audio::stopBGM();
		Audio::playBGM(event.value(QStringLiteral("path")).toString());
		Audio::setBGMVolume(Config.BGMVolume);
#endif
		break;
	}
	case S_GAME_EVENT_SORT_HAND: {
		ClientPlayer*player = ClientInstance->getPlayer(event.value(QStringLiteral("player_name")).toString());
		QList<int> cardIds;
		if (!JsonUtils::tryParse(event.value(QStringLiteral("card_ids")), cardIds))
			break;
		if(player==Self)
			dashboard->sortHandCards(cardIds);
		player->sortHandCards(cardIds);
		break;
	}
	case S_GAME_EVENT_AKARIN: {
		Photo *photo = name2photo.value(
			event.value(QStringLiteral("player_name")).toString(), nullptr);
		if (photo)
			photo->setVisible(!event.value(QStringLiteral("hidden")).toBool());
		break;
	}
	default:
		break;
	}
}

QGraphicsPixmapItem*RoomScene::createDashboardButtons()
{
	QGraphicsPixmapItem*widget = new QGraphicsPixmapItem(G_ROOM_SKIN.getPixmap(QSanRoomSkin::S_SKIN_KEY_DASHBOARD_BUTTON_SET_BG)
		.scaled(G_DASHBOARD_LAYOUT.m_buttonSetSize));

	ok_button = new QSanButton("platter","confirm",widget);
	ok_button->setCellRect(G_DASHBOARD_LAYOUT.m_confirmButtonArea);
	cancel_button = new QSanButton("platter","cancel",widget);
	cancel_button->setCellRect(G_DASHBOARD_LAYOUT.m_cancelButtonArea);
	discard_button = new QSanButton("platter","discard",widget);
	discard_button->setCellRect(G_DASHBOARD_LAYOUT.m_discardButtonArea);
	connect(ok_button,SIGNAL(clicked()),this,SLOT(doOkButton()));
	connect(cancel_button,SIGNAL(clicked()),this,SLOT(doCancelButton()));
	connect(discard_button,SIGNAL(clicked()),this,SLOT(doDiscardButton()));

	trust_button = new QSanButton("platter","trust",widget);
	trust_button->setStyle(QSanButton::S_STYLE_TOGGLE);
	trust_button->setCellRect(G_DASHBOARD_LAYOUT.m_trustButtonArea);
	connect(trust_button,SIGNAL(clicked()),this,SLOT(trust()));
	connect(Self,SIGNAL(state_changed()),this,SLOT(updateTrustButton()));

	// set them all disabled
	ok_button->setEnabled(false);
	cancel_button->setEnabled(false);
	discard_button->setEnabled(false);
	trust_button->setEnabled(false);
	return widget;
}

void RoomScene::switchReplayPerspective(const QString &player_name)
{
	if (!ClientInstance->getReplayer())
		return;
	// A different source stream has different hidden information. Recreate the
	// Client from that stream rather than relabeling the current visible hand.
	emit replayPerspectiveRequested(player_name);
}

RoomLayoutEngine::Input RoomScene::layoutInput(const QRectF &viewport, bool clampScene) const
{
    RoomLayoutEngine::Input input;
    input.viewport = viewport;
    input.clampScene = clampScene;
    input.photoCount = photos.size();
    input.selfSeat = Self ? Self->getSeat() : 0;
    input.gameStarted = game_started;
    if (ServerInfo.GameMode == "04_1v3")
        input.mode = RoomLayoutEngine::Mode::Hulao;
    else if (ServerInfo.GameMode == "04_boss")
        input.mode = RoomLayoutEngine::Mode::Boss;
    else if (ServerInfo.GameMode == "06_3v3")
        input.mode = RoomLayoutEngine::Mode::ThreeVThree;

    input.minimumSceneSize = photos.size() >= 8
        ? _m_roomLayout->m_minimumSceneSize10Player : _m_roomLayout->m_minimumSceneSize;
    input.maximumSceneSize = photos.size() >= 8
        ? _m_roomLayout->m_maximumSceneSize10Player : _m_roomLayout->m_maximumSceneSize;
    auto &skin = input.skin;
    skin.scenePadding = _m_roomLayout->m_scenePadding;
    skin.photoRoomPadding = _m_roomLayout->m_photoRoomPadding;
    skin.photoDashboardPadding = _m_roomLayout->m_photoDashboardPadding;
    skin.roleBoxHeight = _m_roomLayout->m_roleBoxHeight;
    skin.infoPlaneWidthPercentage = _m_roomLayout->m_infoPlaneWidthPercentage;
    skin.logBoxHeightPercentage = _m_roomLayout->m_logBoxHeightPercentage;
    skin.chatBoxHeightPercentage = _m_roomLayout->m_chatBoxHeightPercentage;
    skin.chatTextBoxHeight = _m_roomLayout->m_chatTextBoxHeight;
    skin.photoHDistance = _m_roomLayout->m_photoHDistance;
    skin.photoVDistance = _m_roomLayout->m_photoVDistance;
    skin.discardPilePadding = _m_roomLayout->m_discardPilePadding;
    skin.discardPileMinWidth = _m_roomLayout->m_discardPileMinWidth;
    skin.dashboardNormalHeight = G_DASHBOARD_LAYOUT.m_normalHeight;
    skin.dashboardFloatingAreaHeight = G_DASHBOARD_LAYOUT.m_floatingAreaHeight;
    skin.cardNormalHeight = _m_commonLayout->m_cardNormalHeight;

    input.dashboardHeight = dashboard->boundingRect().height();
    input.avatarSceneHeight = dashboard->getAvatarAreaSceneBoundingRect().height();
    input.chatButtonSize = chat_widget->boundingRect().size();
    if (self_box)
        input.selfBoxSize = self_box->boundingRect().size();
    if (enemy_box)
        input.enemyBoxSize = enemy_box->boundingRect().size();
    const auto photoSize = [](const QSanRoomSkin::PhotoLayout &layout) {
        return QSize(layout.m_normalWidth, layout.m_normalHeight);
    };
    input.smallPhotoSize = photoSize(G_ROOM_SKIN.getPhotoLayout(QSanRoomSkin::PhotoSizeSmall));
    input.normalPhotoSize = photoSize(G_ROOM_SKIN.getPhotoLayout(QSanRoomSkin::PhotoSizeNormal));
    input.bigPhotoSize = photoSize(G_ROOM_SKIN.getPhotoLayout(QSanRoomSkin::PhotoSizeBig));
    // Responsive layouts apply UIScale through their own photo size.
    input.uiScale = m_responsiveEnabled ? 1.0 : qBound<qreal>(1.0, Config.UIScale, 2.0);
    return input;
}

void RoomScene::adjustItems(const QSizeF &viewportSize)
{
    if (viewportSize.isEmpty())
        return;
    // FitView passes its usable viewport, after safe-area/keyboard margins.
    setSceneRect(QRectF(QPointF(0, 0), viewportSize));
    adjustItems();
}

DesktopGamePresentation *RoomScene::gamePresentation()
{
    if (!m_gamePresentation)
        m_gamePresentation = new DesktopGamePresentation(this);
    return m_gamePresentation;
}

void RoomScene::attachOverlay(RoomOverlayHost *overlay)
{
    m_overlayHost = overlay;
    overlay->setPresentation(gamePresentation());
}

void RoomScene::attachQmlLayer(QmlTableLayer *layer)
{
#if QSAN_ENABLE_QML
    m_qmlLayer = layer;
    QPointer<RoomScene> self(this);
    layer->setGeometryProvider([self](QList<QmlSeatGeometry> *seats, QmlTableGeometry *table) {
        if (self && ClientInstance)
            self->collectQmlGeometry(seats, table);
    });
    // Scene changes fire every animation frame; follow them only while an element is mounted.
    QObject::disconnect(m_qmlSceneChanged);
    connect(layer, &QmlTableLayer::activeChanged, this, [this, layer](bool active) {
        if (layer != m_qmlLayer)
            return; // A retired layer that is still waiting for deletion.
        QObject::disconnect(m_qmlSceneChanged);
        if (active)
            m_qmlSceneChanged = connect(this, &QGraphicsScene::changed, layer, &QmlTableLayer::scheduleRelayout);
    });
    connect(this, &RoomScene::responsiveGeometryChanged, layer, &QmlTableLayer::scheduleRelayout);
    if (ClientInstance) {
        connect(ClientInstance, &Client::qml_element_received, layer, &QmlTableLayer::handleElement);
        connect(ClientInstance, &Client::qml_mark_changed, layer, &QmlTableLayer::setMark);
        // Marks that arrived before this layer existed (reconnect, rebuilt scene).
        for (const ClientPlayer *player : ClientInstance->getPlayers()) {
            for (const QString &mark : player->getMarkNames()) {
                if (Sanguosha->isQmlMark(mark))
                    layer->setMark(player->objectName(), mark, player->getMark(mark));
            }
        }
    }
    emit qmlLayerAttached();
#else
    Q_UNUSED(layer)
#endif
}

void RoomScene::collectQmlGeometry(QList<QmlSeatGeometry> *seats, QmlTableGeometry *table) const
{
#if QSAN_ENABLE_QML
    if (seats) {
        const auto snapshotOf = [](const ClientPlayer *player, bool self) {
            return QVariantMap{
                {QStringLiteral("objectName"), player->objectName()},
                {QStringLiteral("general"), player->getGeneralName()},
                {QStringLiteral("seat"), player->getSeat()},
                {QStringLiteral("kingdom"), player->getKingdom()},
                {QStringLiteral("alive"), player->isAlive()},
                {QStringLiteral("self"), self}};
        };
        // Paged-out seats keep isVisible() but drop to opacity 0.
        const auto shown = [](const QGraphicsItem *item) {
            return item->isVisible() && item->effectiveOpacity() > 0.0;
        };
        if (dashboard && dashboard->getPlayer()) {
            const ClientPlayer *player = dashboard->getPlayer();
            QmlSeatGeometry seat;
            seat.player = player->objectName();
            // The avatar area, not the whole dashboard: in portrait the dashboard spans the hand row.
            seat.sceneRect = dashboard->getAvatarAreaSceneBoundingRect();
            seat.itemScale = dashboard->sceneTransform().m11();
            seat.visible = shown(dashboard);
            seat.self = true;
            seat.snapshot = snapshotOf(player, true);
            seats->append(seat);
        }
        for (Photo *photo : photos) {
            const ClientPlayer *player = photo->getPlayer();
            if (!player)
                continue;
            QmlSeatGeometry seat;
            seat.player = player->objectName();
            seat.sceneRect = photo->sceneBoundingRect();
            seat.itemScale = photo->sceneTransform().m11();
            seat.visible = shown(photo);
            seat.snapshot = snapshotOf(player, false);
            seats->append(seat);
        }
    }
    if (m_responsiveEnabled && m_responsiveLayout.valid) {
        const auto &layout = m_responsiveLayout;
        table->mainRect = layout.mainRect;
        table->headerRect = layout.headerRect;
        table->interactionRect = layout.interactionRect;
        table->tableCenter = layout.tableCenter;
        table->profile = layout.profile;
        table->compactSeats = layout.seatPresentation == RoomLayoutEngine::SeatPresentation::Ribbon;
    } else {
        table->mainRect = sceneRect();
        table->interactionRect = dashboard ? dashboard->sceneBoundingRect() : QRectF();
        table->tableCenter = m_tablePile ? m_tablePile->sceneBoundingRect().center() : sceneRect().center();
    }
#else
    Q_UNUSED(seats)
    Q_UNUSED(table)
#endif
}

QmlTableLayer *RoomScene::qmlLayer() const
{
#if QSAN_ENABLE_QML
    return m_qmlLayer.data();
#else
    return nullptr;
#endif
}

void RoomScene::setResponsiveLayout(const RoomLayoutEngine::ResponsiveInput &input, bool enabled)
{
    m_responsiveInput = input;
    if (enabled && input.largeRoom && !m_largeRoomOverview) {
        m_largeRoomOverview = new LargeRoomOverview(gamePresentation());
        addItem(m_largeRoomOverview);
    }
    if (m_largeRoomOverview) m_largeRoomOverview->setVisible(enabled && input.largeRoom);
    gamePresentation()->setLiveConsumer(this, enabled && input.largeRoom);
    if (m_responsiveEnabled == enabled)
        return;
    m_responsiveEnabled = enabled;
    // Keep the canonical selection and eligibility intact while hiding the Photo.

    const qreal opacity = enabled ? 0.0 : 1.0;
    dashboard->setOpacity(1.0);
    log_box_widget->setOpacity(opacity);
    chat_box_widget->setOpacity(opacity);
    chat_edit_widget->setOpacity(opacity);
    chat_widget->setOpacity(opacity);
    m_rolesBox->setOpacity(opacity);
    if (enabled) {
        prompt_box->resetTransform();
        m_tablePile->setScale(1.0);
        control_panel->setScale(1.0);
        if (self_box) self_box->setScale(1.0);
        if (enemy_box) enemy_box->setScale(1.0);
    }
    if (!enabled) {
        dashboard->setResponsiveGeometry(QSizeF(), RoomLayoutEngine::Handedness::None);
        prompt_box->setScale(1.0);
        prompt_box->shift();
        m_timerLabel->setStyleSheet(QStringLiteral("background-color:transparent"));
        m_timerLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        for (Photo *photo : photos) {
            photo->setOpacity(1.0);
            photo->setSeatTrim(false);
            setPortraitAnimationVisible(photo, true);
        }
        m_responsiveLayout = RoomLayoutEngine::ResponsiveResult();
    }
    gamePresentation()->requestRefresh();
}

void RoomScene::applyResponsiveLayout()
{
    auto legacy = layoutInput(sceneRect(), false);
    auto input = m_responsiveInput;
    input.photoCount = photos.size();
    input.selfSeat = Self ? Self->getSeat() : 0;
    input.promptHeight = prompt_box->boundingRect().height() + 16.0;
    const qreal scale = qBound<qreal>(1.0, Config.UIScale, 2.0);
    const bool tenFoot = RoomLayoutEngine::selectsTenFoot(input);
    QSize photoBaseSize = legacy.smallPhotoSize;
    qreal photoScale = scale;
    input.smallPhotoSize = photoBaseSize * photoScale;
    // Keeps the table band tall enough that boxes centred on it, up to the two-row
    // card container, clear both the seat row and the dashboard.
    if (tenFoot) input.interactionHeightFraction = 0.29;
    const bool portrait = input.stableRect.height() > input.stableRect.width();
    const bool nativeChrome = input.largeRoom
        && !portrait;
    RoomLayoutEngine::Result nativeFrame;
    if (nativeChrome) {
        // Restore the original skin before measuring its avatar and right column.
        dashboard->setResponsiveGeometry(QSizeF(), RoomLayoutEngine::Handedness::None);
        dashboard->setScale(1.0);
        nativeFrame = RoomLayoutEngine::compute(legacy);
        dashboard->setWidth(int(nativeFrame.dashboardRect.width()));
        legacy.dashboardHeight = dashboard->boundingRect().height();
        legacy.avatarSceneHeight = dashboard->getAvatarAreaSceneBoundingRect().height();
        nativeFrame = RoomLayoutEngine::compute(legacy);
        dashboard->setPos(nativeFrame.dashboardRect.topLeft());
        m_responsiveLayout = RoomLayoutEngine::computeLargeRoom(input, nativeFrame);
    } else {
        // Measure the selected fold/split pane before reserving the skin's native footer.
        const auto measured = RoomLayoutEngine::computeResponsive(input);
        const qreal interactionWidth = measured.interactionRect.width();
        // A wide portrait viewport still needs the portrait dashboard, not a
        // scaled landscape footer (Android logical widths vary with density).
        input.minimumInteractionHeight = portrait || interactionWidth < 700.0
            ? dashboard->responsiveHeight(interactionWidth) : legacy.skin.dashboardNormalHeight;
        if (tenFoot) {
            // The seat ribbon spans the whole band; the log column only narrows the table below it.
            const auto seat = RoomLayoutEngine::chooseTenFootSeat(photos.size(), measured.mainRect.width(),
                input.gap, legacy.smallPhotoSize, legacy.normalPhotoSize);
            photoBaseSize = seat.baseSize;
            photoScale = seat.scale;
            input.smallPhotoSize = seat.placedSize;
            // The header only hosts the ribbon's pager; without one it wastes TV height.
            if (seat.allVisible) input.headerHeight = 0.0;
        }
        m_responsiveLayout = RoomLayoutEngine::computeResponsive(input);
        chat_box_widget->setOpacity(0.0);
        chat_edit_widget->setOpacity(0.0);
        chat_widget->setOpacity(0.0);
        m_rolesBox->setOpacity(0.0);
    }
    const auto &layout = m_responsiveLayout;
    if (!layout.valid) {
        // A transient zero-sized viewport must not leave native input invisible.
        dashboard->setOpacity(1.0);
        for (Photo *photo : photos) {
            photo->setOpacity(1.0);
            setPortraitAnimationVisible(photo, true);
        }
        emit responsiveGeometryChanged();
        return;
    }
    m_pixmapDeviceScale = qBound<qreal>(1.0, main_window->devicePixelRatioF() * input.viewScale, 4.0);
    // Legacy UI scaling pivots around the footer's bottom centre. Responsive
    // positions are top-left coordinates; retaining that pivot shifts scaled
    // dashboards right/down and can push the footer outside the viewport.
    dashboard->setTransformOriginPoint(QPointF());

    // Reflow the canonical native items; rotation must not replace cards or clear a draft.
    if (nativeChrome) {
        applyLayout(nativeFrame);
        for (QGraphicsItem *item : {static_cast<QGraphicsItem *>(log_box_widget),
                static_cast<QGraphicsItem *>(chat_box_widget), static_cast<QGraphicsItem *>(chat_edit_widget),
                static_cast<QGraphicsItem *>(chat_widget), static_cast<QGraphicsItem *>(m_rolesBox)})
            item->setOpacity(1.0);
        updateRoles(m_roleState);
        setChatBoxVisible(chat_box_widget->isVisible());
    } else if (portrait || layout.interactionRect.width() < 700.0) {
        dashboard->setScale(1.0);
        dashboard->setPos(layout.interactionRect.topLeft());
        dashboard->setResponsiveGeometry(layout.interactionRect.size(), input.handedness);
    } else {
        dashboard->setResponsiveGeometry(QSizeF(), RoomLayoutEngine::Handedness::None);
        const int nativeWidth = qMax(int(legacy.minimumSceneSize.width()), int(layout.interactionRect.width()));
        const qreal dashboardScale = layout.interactionRect.width() / nativeWidth;
        dashboard->setWidth(nativeWidth);
        dashboard->setScale(dashboardScale);
        dashboard->setPos(layout.interactionRect.left(),
            layout.interactionRect.bottom() - legacy.skin.dashboardNormalHeight * dashboardScale);
    }

    RoomLayoutEngine::Result table;
    table.valid = table.seatsValid = true;
    table.tableCenter = layout.tableCenter;
    table.photoBaseSize = photoBaseSize;
    table.photoScale = nativeChrome
        ? qreal(input.smallPhotoSize.width()) / legacy.smallPhotoSize.width() : photoScale;
    table.floatingArea = QRect(QPoint(0, 0), layout.tableRect.size().toSize());
    // The ten-foot table sits under the legend strip and beside the log column, so
    // its band is shorter; a third of it would drop the pile decks below their minimum.
    const qreal pileShare = layout.profile == RoomLayoutEngine::Profile::TenFoot ? 2.5 : 3.0;
    table.discardPileSize = QSize(qMax(1, int(layout.tableRect.width() / 2)),
                                  qMax(1, int(layout.tableRect.height() / pileShare)));
    // Ten-foot rooms head the log column with the timer (light on a dark pill, readable
    // over any table art); other profiles keep the table corner and the plain label.
    m_timerLabel->setStyleSheet(layout.timerRect.isValid()
        ? QStringLiteral("background-color: rgba(20, 12, 6, 170); color: rgb(245, 230, 195); border-radius: 6px;")
        : QStringLiteral("background-color:transparent"));
    m_timerLabel->setAlignment(layout.timerRect.isValid() ? Qt::AlignCenter : Qt::Alignment(Qt::AlignLeft | Qt::AlignVCenter));
    table.timerPosition = layout.timerRect.isValid()
        ? QPointF(layout.timerRect.center().x() - m_timerLabel->width() / 2.0,
                  layout.timerRect.center().y() - m_timerLabel->height() / 2.0)
        : layout.tableRect.topLeft();
    for (int i = 0; i < photos.size(); ++i) {
        RoomLayoutEngine::PhotoPlacement place;
        place.position = i < layout.photos.size() ? layout.photos[i].center : layout.seatsRect.center();
        place.floatingArea = table.floatingArea;
        photos[i]->setScale(1.0);
        bool visible = i < layout.photos.size() && layout.photos[i].visible;
        // Canonical Photos own drafts and eligibility; the overview is a separate value projection.
        // Ten-foot sessions trim decorative frame art; public seat state stays.
        photos[i]->setSeatTrim(layout.profile == RoomLayoutEngine::Profile::TenFoot
                               && input.bigPicture);

        if (input.largeRoom) visible = false;
        table.photos.append(place);
        photos[i]->setOpacity(visible ? 1.0 : 0.0);
        setPortraitAnimationVisible(photos[i], visible);
    }
    applyTableLayout(table);
    if (m_largeRoomOverview && input.largeRoom) m_largeRoomOverview->setLayout(layout);
    // Keep the original ClientLogBox permanently on the right in large landscape
    // rooms; portrait opens this same document, links and scroll state from the menu.
    const bool showLog = (input.logVisible || layout.logAlwaysVisible) && layout.logRect.isValid();
    log_box_widget->setOpacity(showLog ? 1.0 : 0.0);
    if (showLog && !nativeChrome) {
        log_box_widget->setScale(1.0);
        log_box_widget->setPos(layout.logRect.topLeft());
        log_box->resize(layout.logRect.size().toSize());
    }
    // Floating marks and countdown stay immediately above the native hand row.
    dashboard->setFloatingArea(QRect(0, -50, qRound(layout.interactionRect.width()), 50));
    const qreal promptScale = qMin(1.0, qMax(0.1, (layout.mainRect.width() - 24.0)
        / prompt_box->boundingRect().width()));
    prompt_box->setScale(promptScale);
    prompt_box->setPos(layout.mainRect.center().x() - prompt_box->boundingRect().width() * promptScale / 2.0,
        qMax(layout.mainRect.top(), layout.interactionRect.top() - prompt_box->boundingRect().height() * promptScale - 8.0));
    if (layout.profile == RoomLayoutEngine::Profile::TenFoot && layout.tableRect.isValid()) {
        // The TV table band is too short for the prompt under the pile, so it sits at
        // the top of the table and stops above the pile labels (counts stay readable).
        const QRectF box = prompt_box->boundingRect();
        const qreal top = layout.tableRect.top() + 4.0;
        qreal bottom = layout.interactionRect.top() - 8.0;
        if (m_tableDecks->isVisible())
            bottom = qMin(bottom, m_tableDecks->labelsSceneRect().top() - 4.0);
        const qreal tvScale = qBound<qreal>(0.1, qMin((layout.tableRect.width() - 16.0) / box.width(),
            (bottom - top) / box.height()), 1.0);
        prompt_box->setScale(tvScale);
        prompt_box->setPos(layout.tableRect.center().x() - box.width() * tvScale / 2.0, top);
    }
    m_chooseTriggerOrderBox->setPos(layout.tableRect.center());
    if (self_box) self_box->setPos(layout.tableRect.bottomLeft());
    if (enemy_box) enemy_box->setPos(layout.tableRect.topRight() - QPointF(enemy_box->boundingRect().width(), 0));
    if (nativeChrome) {
        // applyLayout already restored the original backdrop and its cached pixmap.
        emit responsiveGeometryChanged();
        return;
    }
    m_tablew = qMax(1, int(layout.mainRect.width()));
    // Ten-foot keeps the desktop contract that the backdrop covers the whole
    // usable scene; other responsive profiles keep the table-band sizing.
    m_tableh = qMax(1, layout.profile == RoomLayoutEngine::Profile::TenFoot
        ? int(layout.mainRect.height()) : int(layout.tableRect.height()));
    if (m_tableBgPixmapOrig.width() <= 1 || m_tableBgPixmapOrig.height() <= 1)
        m_tableBgPixmapOrig = G_ROOM_SKIN.getPixmap(QSanRoomSkin::S_SKIN_KEY_TABLE_BG);
    m_tableBg->setPixmap(scaledPixmapForDevice(m_tableBgPixmapOrig, layout.mainRect.size().toSize(), m_pixmapDeviceScale));
    m_tableBg->setPos(layout.mainRect.topLeft());
    // Portrait has one continuous backdrop; do not paint the landscape table strip over it.
    m_tableBg->setVisible(input.stableRect.height() <= input.stableRect.width());
    emit responsiveGeometryChanged();
}

void RoomScene::applyLayout(const RoomLayoutEngine::Result &layout)
{
    m_tableBg->setVisible(true);
    _m_infoPlane = layout.infoRect;
    m_logSizeWithChat = layout.logSizeWithChat;
    m_logSizeWithoutChat = layout.logSizeWithoutChat;
    m_rolesBoxBackground = scaledPixmapForDevice(m_rolesBoxBackgroundOrig,
        QSize(qRound(_m_infoPlane.width()), _m_roomLayout->m_roleBoxHeight), m_pixmapDeviceScale);
    m_rolesBox->setPixmap(m_rolesBoxBackground);
    m_rolesBox->setPos(layout.roleBoxPosition);

    log_box_widget->setPos(layout.logRect.topLeft());
    log_box->resize(m_logSizeWithChat);
    chat_box_widget->setPos(layout.chatBoxPosition);
    // QWidget takes ints here: QSizeF::toSize() would round instead of preserving truncation.
    chat_box->resize(int(layout.chatRect.width()), int(layout.chatRect.height()));
    chat_edit_widget->setPos(layout.chatEditPosition);
    chat_edit->resize(int(layout.chatEditSize.width()), int(layout.chatEditSize.height()));
    chat_widget->setPos(layout.chatButtonPosition);
    if (self_box)
        self_box->setPos(layout.selfBoxPosition);
    if (enemy_box)
        enemy_box->setPos(layout.enemyBoxPosition);

    m_tablew = layout.backgroundSize.width();
    m_tableh = layout.backgroundTableHeight;
    if (m_tableBgPixmapOrig.width() == 1 || m_tableBgPixmapOrig.height() == 1)
        m_tableBgPixmapOrig = G_ROOM_SKIN.getPixmap(QSanRoomSkin::S_SKIN_KEY_TABLE_BG);
    m_tableBgPixmap = scaledPixmapForDevice(m_tableBgPixmapOrig, layout.backgroundSize, m_pixmapDeviceScale);
    m_tableBg->setPos(0, 0);
    m_tableBg->setPixmap(m_tableBgPixmap);
    applyTableLayout(layout);
}

void RoomScene::adjustItems()
{
    if (m_responsiveEnabled) {
        applyResponsiveLayout();
        return;
    }
    auto input = layoutInput(sceneRect(), true);
    const auto frame = RoomLayoutEngine::compute(input);
    if (!frame.valid)
        return;
    if (sceneRect() != frame.sceneRect)
        setSceneRect(frame.sceneRect);
    m_pixmapDeviceScale = qBound(1.0, main_window->devicePixelRatioF() / frame.sceneScale, 4.0);

    // Preserve the legacy ordering: setWidth refreshes the right frame. Its scene
    // height (including the existing UIScale) is measured only after that update.
    dashboard->setX(frame.dashboardRect.x());
    dashboard->setWidth(int(frame.dashboardRect.width()));
    dashboard->setY(frame.dashboardRect.y());
    input.dashboardHeight = dashboard->boundingRect().height();
    input.avatarSceneHeight = dashboard->getAvatarAreaSceneBoundingRect().height();
    applyLayout(RoomLayoutEngine::compute(input));

	updateRoles(m_roleState);
	setChatBoxVisible(chat_box_widget->isVisible());

#if QSAN_ENABLE_SPINE
	foreach (SpineGlItem *spineItem, _activeSpineItems) {
		QRectF sr = sceneRect();
		spineItem->setRenderRect(sr);
		float cx = (float)(sr.width() / 2.0);
		float cy = (float)(sr.height() / 2.0);
		spineItem->setSpinePosition(QPointF(cx, cy));
	}
#endif

	QMapIterator<QString,BubbleChatBox*> iter(bubbleChatBoxes);
	while (iter.hasNext()){
		iter.next();
		iter.value()->setArea(getBubbleChatBoxShowArea(iter.key()), getBubbleChatBoxBounds(iter.key()));
	}

	applyUiElementScale(Config.UIScale);
}

void RoomScene::applyUiElementScale(qreal scale)
{
    // Responsive placements already account for the measured UI scale. Scaling
    // every Photo again here would invalidate the ring's no-overlap decision.
    if (m_responsiveEnabled)
        return;
	scale = qBound<qreal>(1.0, scale, 2.0);

	auto scaleAt = [scale](QGraphicsItem *item, const QPointF &origin) {
		if (!item)
			return;
		item->setTransformOriginPoint(origin);
		item->setScale(scale);
	};
	auto scaleCenter = [&](QGraphicsItem *item) {
		if (!item)
			return;
		scaleAt(item, item->boundingRect().center());
	};

	if (dashboard) {
		// The dashboard already spans the table: reserve its scaled width
		// before enlarging controls, otherwise both ends leave the viewport.
		const auto frame = RoomLayoutEngine::compute(layoutInput(sceneRect(), false));
		dashboard->setWidth(qMax(1, int(frame.dashboardRect.width() / scale)));
		const QRectF r = dashboard->boundingRect();
		dashboard->setX(frame.dashboardRect.center().x() - r.center().x());
		scaleAt(dashboard, QPointF(r.center().x(), r.bottom()));
	}
	// Photos are already fitted at this scale by the layout engine.
	scaleCenter(m_tablePile);
	scaleCenter(m_tableDecks);
	scaleCenter(self_box);
	scaleCenter(enemy_box);
	scaleCenter(control_panel);
}

void RoomScene::setTouchUiEnabled(bool enabled)
{
    if (m_touchUiEnabled == enabled)
        return;
    m_touchUiEnabled = enabled;
    if (dashboard)
        dashboard->setTouchUiEnabled(enabled);
    if (dashboard)
        dashboard->refreshLayout();
}

void RoomScene::setSafeAreaMargins(const QMargins &margins)
{
    m_safeAreaMargins = margins;
    for (QGraphicsView *view : views()) {
        if (FitView *fitView = dynamic_cast<FitView *>(view))
            fitView->setSafeAreaMargins(margins);
    }
}

bool RoomScene::touchUiEnabled() const
{
    return m_touchUiEnabled;
}

void RoomScene::setApplicationSuspended(bool suspended, bool offline)
{
    if (m_applicationSuspended == suspended && m_suspendOffline == offline)
        return;

    if (QCoreApplication *app = QCoreApplication::instance()) {
        app->setProperty("qsan.application_suspended", suspended);
        app->setProperty("qsan.application_suspended_offline", offline);
    }

    const bool wasSuspended = m_applicationSuspended;
    if (suspended && !wasSuspended) {
        m_suspendOffline = offline;
        m_timerPausedByApplication = offline && m_timerLabel != nullptr && !m_timerLabel->isPaused();
        m_dashboardEnabledBeforeSuspend = dashboard == nullptr || dashboard->isEnabled();
        m_photoEnabledBeforeSuspend.clear();
        for (Photo *photo : photos)
            m_photoEnabledBeforeSuspend << (photo == nullptr || photo->isEnabled());
        m_appPausedAnimations.clear();
        for (QAbstractAnimation *animation : findChildren<QAbstractAnimation *>()) {
            if (animation->state() == QAbstractAnimation::Running) {
                m_appPausedAnimations << QPointer<QAbstractAnimation>(animation);
                animation->pause();
            }
        }
        m_appPausedMovies.clear();
        for (QMovie *movie : findChildren<QMovie *>()) {
            if (movie->state() == QMovie::Running) {
                m_appPausedMovies << QPointer<QMovie>(movie);
                movie->setPaused(true);
            }
        }
        if (offline && m_timerLabel)
            m_timerLabel->pause();
    }

    m_applicationSuspended = suspended;
    m_suspendOffline = offline;
    if (dashboard) {
        dashboard->setApplicationSuspended(suspended, offline);
        if (suspended || wasSuspended)
            dashboard->setEnabled(suspended ? false : m_dashboardEnabledBeforeSuspend);
    }
    for (int i = 0; i < photos.size(); ++i) {
        Photo *photo = photos.at(i);
        if (photo) {
            photo->setApplicationSuspended(suspended, offline);
            if (suspended || wasSuspended)
                photo->setEnabled(suspended ? false : (i < m_photoEnabledBeforeSuspend.size()
                    ? m_photoEnabledBeforeSuspend.at(i) : true));
        }
    }
    if (suspended) {
        if (m_kofArrange)
            m_kofArrange->cancelTouchPreviews();
    }

    if (!suspended && m_timerPausedByApplication && m_timerLabel) {
        m_timerLabel->resume();
        m_timerPausedByApplication = false;
    }
    if (!suspended) {
        for (const QPointer<QAbstractAnimation> &animation : m_appPausedAnimations)
            if (animation && animation->state() == QAbstractAnimation::Paused) animation->resume();
        for (const QPointer<QMovie> &movie : m_appPausedMovies)
            if (movie && movie->state() == QMovie::Paused) movie->setPaused(false);
        m_appPausedAnimations.clear();
        m_appPausedMovies.clear();
    }
    // Application resume may have restarted a decoder whose Photo became
    // transparent in the meantime. Reapply the presentation gate afterwards.
    for (Photo *photo : photos)
        if (photo) setPortraitAnimationVisible(photo, photo->isVisible() && photo->effectiveOpacity() > 0.0);
}

void RoomScene::refreshTouchTargets(qreal viewportScale)
{
    Q_UNUSED(viewportScale);
    if (!m_touchUiEnabled || dashboard == nullptr)
        return;
    dashboard->setTouchTargetMinimum(48.0);
    for (QSanButton *button : {ok_button, cancel_button, discard_button})
        if (button) button->setTouchTargetMinimum(48.0);
}

void RoomScene::showTouchCardPreview(CardItem *card)
{
#ifdef Q_OS_ANDROID
    if (!m_touchUiEnabled || card == nullptr || card->toolTip().isEmpty() || views().isEmpty())
        return;
    QGraphicsView *view = views().first();
    // FitView already excludes the system/keyboard margins from its viewport.
    const QRect viewportRect = view->viewport()->rect();
    if (viewportRect.isEmpty())
        return;
    QPoint point = view->mapFromScene(card->sceneBoundingRect().center());
    point.setX(qBound(viewportRect.left(), point.x(), viewportRect.right()));
    point.setY(qBound(viewportRect.top(), point.y(), viewportRect.bottom()));
    QToolTip::showText(view->viewport()->mapToGlobal(point), card->toolTip(), view->viewport(), viewportRect);
#else
    Q_UNUSED(card);
#endif
}

void RoomScene::updateTable()
{
    if (m_responsiveEnabled) {
        applyResponsiveLayout();
        return;
    }
    // Seat reordering and control-context switches must not apply the viewport
    // clamp a second time. They consume the already established scene bounds.
    const auto layout = RoomLayoutEngine::compute(layoutInput(sceneRect(), false));
    applyTableLayout(layout);
}

void RoomScene::applyTableLayout(const RoomLayoutEngine::Result &layout)
{
    if (!layout.valid || !layout.seatsValid || layout.photos.size() != photos.size())
        return;
    m_photoWidth = layout.photoBaseSize.width();
    m_photoHeight = layout.photoBaseSize.height();
    m_photoScale = layout.photoScale;
    for (Photo *photo : photos)
        photo->updatePhotoSize(m_photoWidth, m_photoHeight, m_photoScale);

    dashboard->setFloatingArea(layout.floatingArea);
    m_tableCenterPos = layout.tableCenter;
    if (m_kofArrange)
        m_kofArrange->setTableCenter(m_tableCenterPos);
    control_panel->setPos(m_tableCenterPos);
    m_tablePile->setPos(m_tableCenterPos);
    m_tableDecks->setPos(m_tableCenterPos);
    const QSize processingSize = m_tableDecks->setTrayArea(layout.discardPileSize);
    m_tablePile->setSize(processingSize.width(), processingSize.height());
    m_tablePile->adjustCards();
    card_container->setPos(m_tableCenterPos);
    m_guanxingBox->setPos(m_tableCenterPos - QPointF(m_guanxingBox->boundingRect().width() / 2,
        m_guanxingBox->boundingRect().height() / 2));
    m_guhuoBox->setPos(m_tableCenterPos);
    if (m_chooseGeneralBox && m_chooseGeneralBox->isVisible())
        m_chooseGeneralBox->fitToTable(m_tableCenterPos, sceneRect());
    m_timerLabel->setPos(layout.timerPosition);

	QRectF progressBarRect = dashboard->getProgressBarSceneBoundingRect();
	QRectF promptBoxRect = prompt_box_widget->boundingRect();
	int promptBoxWidth = promptBoxRect.width();
	int promptBoxHeight = promptBoxRect.height();
	prompt_box->setPos(progressBarRect.left()+promptBoxWidth/2,progressBarRect.top()-promptBoxHeight/2);

	pausing_text->setPos(m_tableCenterPos-pausing_text->boundingRect().center());
	pausing_item->setRect(sceneRect());
	pausing_item->setPos(0,0);

    for (int i = 0; i < photos.size(); ++i) {
        photos[i]->setFloatingArea(layout.photos[i].floatingArea);
        photos[i]->setPos(layout.photos[i].position);
    }
#if QSAN_ENABLE_SPINE
    updateSpineSeatGeometry();
#endif
}

void RoomScene::addPlayer(ClientPlayer*player)
{
    for (int i = 0;i < photos.length();i++){
        if(photos[i]->getPlayer()==nullptr){
            photos[i]->setPlayer(player);
            name2photo[player->objectName()] = photos[i];
            if(!Self->hasFlag("marshalling"))
                Sanguosha->playSystemAudioEffect("add-player",false);
            return;
        }
    }

    Photo* photo = new Photo;
    photo->setZValue(1);
    addItem(photo);

    photo->setPlayer(player);
    photos << photo;
    emit seatCountChanged();
    name2photo[player->objectName()] = photo;

    item2player.insert(photo, player);
    connect(photo, SIGNAL(selected_changed()), this, SLOT(updateSelectedTargets()));
    connect(photo, SIGNAL(enable_changed()), this, SLOT(onEnabledChange()));

    if(!Self->hasFlag("marshalling"))
        Sanguosha->playSystemAudioEffect("add-player",false);
}

void RoomScene::resetManagedTimelinePresentation()
{
	auto retireCardItems = [](const QList<CardItem *> &items) {
		QSet<CardItem *> retired;
		for (CardItem *item : items) {
			if (!item || retired.contains(item)) continue;
			retired.insert(item);
			if (QAbstractAnimation *animation = item->getCurrentAnimation(false))
				animation->stop();
			item->setEnabled(false);
			item->hide();
			item->deleteLater();
		}
	};

	if (dashboard) {
		QList<int> handIds;
		for (CardItem *item : dashboard->getHandCards())
			if (item && item->getId() >= 0 && !handIds.contains(item->getId()))
				handIds.append(item->getId());
		retireCardItems(dashboard->removeCardItems(handIds, Player::PlaceHand));
		if (Self) {
			retireCardItems(dashboard->removeCardItems(Self->getEquipsId(), Player::PlaceEquip));
			retireCardItems(dashboard->removeCardItems(Self->getJudgingAreaID(), Player::PlaceDelayedTrick));
		}
		dashboard->clearPendings();
		dashboard->unselectAll();
		dashboard->updateRenPileButton(QList<int>());
	}

	for (Photo *photo : photos) {
		const ClientPlayer *player = photo ? photo->getPlayer() : nullptr;
		if (!photo || !player || player == Self) continue;
		retireCardItems(photo->removeCardItems(player->getEquipsId(), Player::PlaceEquip));
		retireCardItems(photo->removeCardItems(player->getJudgingAreaID(), Player::PlaceDelayedTrick));
	}

	for (auto move = _m_cardsMoveStash.begin(); move != _m_cardsMoveStash.end(); ++move)
		for (const QList<CardItem *> &batch : move.value())
			retireCardItems(batch);
	_m_cardsMoveStash.clear();
	m_move_cache.clear();
	RenPile.clear();
	m_tableZones.clear();
	if (m_tableDecks) m_tableDecks->clearZones();
	if (m_tablePile) m_tablePile->resetForManagedSync();
	if (card_container) card_container->clear();
	if (pileContainer) pileContainer->clear();
	if (log_box) log_box->clear();
}

void RoomScene::removePlayer(const QString&player_name)
{
	Photo*photo = name2photo.value(player_name, nullptr);
	if(photo){
		photo->setPlayer(nullptr);
		name2photo.remove(player_name);
		if (ClientInstance->getReplayer() && game_started) {
			// Replay rosters may shrink as well as grow. Empty lobby placeholders
			// must not survive a removed in-game seat and break the next arrangement.
			photos.removeOne(photo);
			item2player.remove(photo);
			delete photo;
			emit seatCountChanged();
			updateTable();
		}
		Sanguosha->playSystemAudioEffect("remove-player",false);
	}

}

void RoomScene::arrangeSeats(const QList<const ClientPlayer*>&seats)
{
	// rearrange the photos
	Q_ASSERT(seats.length()==photos.length());

	for (int i = 0;i < seats.length();i++){
		for (int j = i;j < photos.length();j++){
			if(photos.at(j)->getPlayer()==seats.at(i)){
				photos.swapItemsAt(i,j);
				break;
			}
		}
	}
	game_started = true;
	QParallelAnimationGroup*group = new QParallelAnimationGroup(this);
	updateTable();

	group->start(QAbstractAnimation::DeleteWhenStopped);

	// set item to player mapping
	if(item2player.isEmpty()){
		item2player.insert(dashboard,Self);
		connect(dashboard,SIGNAL(selected_changed()),this,SLOT(updateSelectedTargets()));
		foreach (Photo*photo,photos){
			item2player.insert(photo,photo->getPlayer());
			connect(photo,SIGNAL(selected_changed()),this,SLOT(updateSelectedTargets()));
			connect(photo,SIGNAL(enable_changed()),this,SLOT(onEnabledChange()));
		}
	}else{
		foreach (Photo*photo,photos){
			if(!item2player.contains(photo)){
				item2player.insert(photo,photo->getPlayer());
				connect(photo,SIGNAL(selected_changed()),this,SLOT(updateSelectedTargets()));
				connect(photo,SIGNAL(enable_changed()),this,SLOT(onEnabledChange()));
			}
		}
	}

	bool all_robot = true;
	foreach (const ClientPlayer*p,ClientInstance->getPlayers()){
		if(p!=Self&&p->getState()!="robot"){
			all_robot = false;
			break;
		}
	}
	if(all_robot)
		setChatBoxVisible(false);

	//update the positions of bubbles after setting seats
	foreach (const QString&who,name2photo.keys()){
		if(bubbleChatBoxes.contains(who))
			bubbleChatBoxes[who]->setArea(getBubbleChatBoxShowArea(who), getBubbleChatBoxBounds(who));
	}
}

void RoomScene::mousePressEvent(QGraphicsSceneMouseEvent*event)
{
	QGraphicsScene::mousePressEvent(event);
}

void RoomScene::mouseReleaseEvent(QGraphicsSceneMouseEvent*event)
{
	QGraphicsScene::mouseReleaseEvent(event);

	if(_m_isInDragAndUseMode){
		if((ok_button->isEnabled()||dashboard->currentSkill())
			&&(!dashboard->isUnderMouse()||dashboard->isAvatarUnderMouse())){
			if(ok_button->isEnabled())
				ok_button->click();
			else
				dashboard->adjustCards(true);
		} else {
			enableTargets(nullptr);
			dashboard->unselectAll();
		}
		_m_isInDragAndUseMode = false;
	}
}

void RoomScene::mouseMoveEvent(QGraphicsSceneMouseEvent*event)
{
	QGraphicsScene::mouseMoveEvent(event);

	if(!Config.EnableSuperDrag)
		return;

	QGraphicsObject*obj = static_cast<QGraphicsObject*>(focusItem());
	CardItem*card_item = qobject_cast<CardItem*>(obj);
	if(!card_item||!card_item->isUnderMouse()||!dashboard->hasHandCard(card_item))
		return;

	static bool wasOutsideDashboard = false;
	const bool isOutsideDashboard = !dashboard->isUnderMouse()||dashboard->isAvatarUnderMouse();
	if(isOutsideDashboard!=wasOutsideDashboard){
		wasOutsideDashboard = isOutsideDashboard;
		if(wasOutsideDashboard&&!_m_isInDragAndUseMode){
			if(!_m_superDragStarted&&!dashboard->getPendings().isEmpty())
				dashboard->clearPendings();
			dashboard->selectCard(card_item,true);
			if(dashboard->currentSkill()&&!dashboard->getPendings().contains(card_item)){
				dashboard->addPending(card_item);
				dashboard->updatePending();
			}
			_m_isInDragAndUseMode = true;
			_m_superDragStarted = true;
			if(!dashboard->currentSkill()
				&&(ClientInstance->getStatus()==Client::Playing
				|| ClientInstance->getStatus()==Client::RespondingUse)){
				enableTargets(card_item->getCard());
			}
		}
	}

	PlayerCardContainer*victim = nullptr;

	foreach (Photo*photo,photos){
		if(photo->isUnderMouse())
			victim = photo;
	}

	if(dashboard->isAvatarUnderMouse())
		victim = dashboard;

	if(victim!=nullptr&&victim->canBeSelected()){
		victim->setSelected(true);
		updateSelectedTargets();
	}
}

QString RoomScene::targetTipFor(const ClientPlayer *candidate, bool selectable) const
{
    return ClientRules::targetTip(dashboard->getSelected(), selected_targets,
        getCurrentOperationPlayer(dashboard), candidate, Self, selectable);
}

void RoomScene::enableTargets(const Card*card)
{
    for (Photo *photo : photos) photo->setTargetTip(QString());
    // Receivers queue projection until this draft mutation has completed.
    emit presentationDraftChanged();
	Client::Status status = ClientInstance->getStatus();
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
	if(card!=nullptr){
		bool enabled = true;
		if(status==Client::Playing)
			enabled = activePlayer != nullptr && card->isAvailable(activePlayer);
		else if(status==Client::Responding||status==Client::RespondingUse){
			Card::HandlingMethod method = card->getHandlingMethod();
			if(status==Client::Responding&&method==Card::MethodUse)
				method = Card::MethodResponse;
			enabled = activePlayer != nullptr && !activePlayer->isCardLimited(card,method);
			if(enabled&&status==Client::RespondingUse&&ClientInstance->m_respondingUseFixedTarget)
				enabled = !Sanguosha->isProhibited(activePlayer,ClientInstance->m_respondingUseFixedTarget,card);
		}else if(status==Client::RespondingForDiscard)
			enabled = activePlayer != nullptr && !activePlayer->isCardLimited(card,Card::MethodDiscard);
		if(!enabled){
			ok_button->setEnabled(false);
			return;
		}
	}
	selected_targets.clear();
	// unset avatar and all photo
	foreach(PlayerCardContainer*item,item2player.keys())
		item->setSelected(false);
	if(card==nullptr){
		foreach (PlayerCardContainer*item,item2player.keys()){
			animations->effectOut(item->getMouseClickReceiver());
			item->setFlag(QGraphicsItem::ItemIsSelectable,false);
			item->setEnabled(true);
		}
		ok_button->setEnabled(false);
		return;
	}
	if(card->targetFixedFor(activePlayer)||((status&Client::ClientStatusBasicMask)==Client::Responding
		&&(status==Client::Responding||(card->getTypeId()!=Card::TypeSkill&&status!=Client::RespondingUse)))
		|| status==Client::AskForShowOrPindian){
		foreach (PlayerCardContainer*item,item2player.keys()){
			animations->effectOut(item->getMouseClickReceiver());
			item->setFlag(QGraphicsItem::ItemIsSelectable,false);
		}
		ok_button->setEnabled(true);
		return;
	}
	updateTargetsEnablity(card);
	if(selected_targets.isEmpty()){
		if(card->isKindOf("Slash") && activePlayer != nullptr && activePlayer->hasFlag("slashTargetFixToOne")){
			unselectAllTargets();
			foreach (Photo*photo,photos){
				if(photo->flags()&QGraphicsItem::ItemIsSelectable){
					if(photo->isSelected()) continue;
					photo->setSelected(true);
					break;
				}
			}
		} else if(Config.EnableAutoTarget){
			if(activePlayer != nullptr && !card->targetsFeasibleFor(selected_targets, activePlayer)){
				unselectAllTargets();
				int count = 0;
				foreach(Photo*photo,photos)
					if(photo->flags()&QGraphicsItem::ItemIsSelectable)
						count++;
				if(dashboard->flags()&QGraphicsItem::ItemIsSelectable)
					count++;
				if(count==1)
					selectNextTarget(false);
			}
		}
	}
	ok_button->setEnabled(activePlayer != nullptr && card->targetsFeasibleFor(selected_targets, activePlayer));
}

void RoomScene::updateTargetsEnablity(const Card*card)
{
    emit presentationDraftChanged();
	/*QMapIterator<PlayerCardContainer*,const ClientPlayer*> itor(item2player);
	while (itor.hasNext()){
		itor.next();
		PlayerCardContainer*item = itor.key();
		int maxVotes = 0;
		if(card){
			card->targetFilter(selected_targets,itor.value(),Self,maxVotes);
			item->setMaxVotes(maxVotes);
		}
		if(item->isSelected()) continue;
		QGraphicsItem*animationTarget = item->getMouseClickReceiver();
		if(!card||maxVotes > 0)
			animations->effectOut(animationTarget);
		else if(!animationTarget->graphicsEffect()||!animationTarget->graphicsEffect()->inherits("SentbackEffect"))
			animations->sendBack(animationTarget);
		if(card)
			item->setFlag(QGraphicsItem::ItemIsSelectable,!card||maxVotes > 0);
	}*/
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
	// Candidate players share the same target-modifier values; compute them once for this pass.
	TargetModMemoScope targetModMemo;
	foreach (PlayerCardContainer*item,item2player.keys()){
		int maxVotes = 0;
		if(card){
			card->targetFilterFor(selected_targets,item2player[item],activePlayer,maxVotes);
			item->setMaxVotes(maxVotes);
		}
        if (Photo *photo = qobject_cast<Photo *>(item))
            photo->setTargetTip(card ? targetTipFor(photo->getPlayer(), item->isSelected() || maxVotes > 0) : QString());
		if(item->isSelected()) continue;
		QGraphicsItem*animationTarget = item->getMouseClickReceiver();
		if(!card||maxVotes > 0)
			animations->effectOut(animationTarget);
		else if(!animationTarget->graphicsEffect()||!animationTarget->graphicsEffect()->inherits("SentbackEffect"))
			animations->sendBack(animationTarget);
		if(card)
			item->setFlag(QGraphicsItem::ItemIsSelectable,maxVotes > 0);
	}
}

void RoomScene::updateSelectedTargets()
{
    emit presentationDraftChanged();
	PlayerCardContainer*item = qobject_cast<PlayerCardContainer*>(sender());
	if(item==nullptr) return;
	const Card*card = dashboard->getSelected();
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
	if(card){
		const ClientPlayer*player = item2player.value(item,nullptr);
        const int previousVotes = selected_targets.count(player);
		if(item->isSelected()) {
            // Mouse, keyboard and target chips share one ordered vote draft.
            // Reconcile counts rather than appending on every change signal.
            const int votes = qMax(1, item->getVotes());
            while (selected_targets.count(player) < votes)
                selected_targets.append(player);
            while (selected_targets.count(player) > votes)
                selected_targets.removeAt(selected_targets.lastIndexOf(player));
		} else
			selected_targets.removeAll(player);
        if (selected_targets.count(player) < previousVotes) {
			foreach (const Player*cp,selected_targets){
				QList<const Player*> tempPlayers = QList<const Player*>(selected_targets);
				tempPlayers.removeAll(cp);
				int votes = 0;
				if(card->targetFilterFor(tempPlayers,cp,activePlayer,votes)||votes>0) continue;
				selected_targets.clear();
				unselectAllTargets();
				return;
			}
		}
		ok_button->setEnabled(activePlayer != nullptr && card->targetsFeasibleFor(selected_targets, activePlayer));
	} else
		selected_targets.clear();
	updateTargetsEnablity(card);
}

bool RoomScene::nativeKeyboardAvailable() const
{
    if (!ClientInstance || QApplication::activeModalWidget()) return false;
    const auto visibleOwner = [](const QGraphicsItem *item) {
        return item && item->isVisible() && item->isEnabled() && item->effectiveOpacity() > 0.0;
    };
    if (chat_edit && chat_edit->hasFocus() && visibleOwner(chat_edit_widget)) return false;
    for (QGraphicsItem *item = focusItem(); item; item = item->parentItem()) {
        if (!visibleOwner(item)) continue;
        if (auto *proxy = dynamic_cast<QGraphicsProxyWidget *>(item)) {
            // A view can retain a proxy as its scene focus item without the
            // embedded widget owning keyboard focus (for example the log).
            // Protect actual widget input, not that stale graphics focus.
            QWidget *widget = proxy->widget();
            QWidget *focus = widget ? widget->focusWidget() : nullptr;
            if (widget && (widget->hasFocus() || (focus && focus->hasFocus()))) return false;
        }
        if (auto *text = dynamic_cast<QGraphicsTextItem *>(item))
            if (text->textInteractionFlags() != Qt::NoTextInteraction) return false;
    }
    ClientCore *core = ClientInstance->interactionCore();
    const auto *session = ClientInstance->liveSession();
    return core && core->hasActiveRequest() && !ClientInstance->getReplayer()
        && !ClientInstance->isPresentationStateSyncActive() && session && session->isActive()
        && !session->isStateSyncActive() && !core->activeRequest().isExpired(core->now())
        && core->activeRequest().type != InteractionType::QmlInteract;
}

bool RoomScene::handleNativeKey(QKeyEvent *event)
{
    const int key = event->key();
    if (event->type() == QEvent::KeyRelease) {
        if (!m_nativeKeysDown.contains(key)) return false;
        if (!event->isAutoRepeat()) m_nativeKeysDown.remove(key);
        event->accept();
        return true;
    }
    if (event->type() != QEvent::KeyPress) return false;
    if (m_nativeKeysDown.contains(key) && event->isAutoRepeat()) {
        event->accept(); // One activation per physical key press, even across requests.
        return true;
    }
    if (!nativeKeyboardAvailable()) return false;
    ClientCore *core = ClientInstance->interactionCore();

    // Reserve the key before callbacks: opening a skill dialog may run a nested
    // event loop before this handler returns.
    m_nativeKeysDown.insert(key);
    bool handled = false;
    const int status = ClientInstance->getStatus() & Client::ClientStatusBasicMask;
    if (m_kofArrange && (core->activeRequest().type == InteractionType::AskGeneral
        || core->activeRequest().type == InteractionType::ArrangeGeneral)
        && m_kofArrange->handleKeyPress(event)) handled = true;
    else if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        const int choiceKey = key == Qt::Key_Tab && event->modifiers().testFlag(Qt::ShiftModifier)
            ? Qt::Key_Backtab : key;
        if (status == Client::AskForAG) {
            if (key == Qt::Key_Escape) {
                if (core->activeRequest().cancelable) doCancelButton();
                handled = true;
            } else handled = card_container->handleChooseKey(choiceKey);
        } else if (status == Client::AskForGongxin) {
            // Mandatory inspection may be acknowledged with Enter, never cancelled.
            handled = key == Qt::Key_Escape && !core->activeRequest().cancelable
                ? true : card_container->handleGongxinKey(choiceKey);
        } else if (status == Client::AskForGuanxing) {
            const auto *order = core->activeRequest().payloadAs<RearrangeCardsInteractionPayload>();
            QList<int> actual = m_guanxingBox->topCards() + m_guanxingBox->bottomCards();
            QList<int> expected = order ? order->cardIds : QList<int>();
            std::sort(actual.begin(), actual.end());
            std::sort(expected.begin(), expected.end());
            const bool confirm = key == Qt::Key_Return || key == Qt::Key_Enter;
            if (key == Qt::Key_Escape || !order || order->mirrored || actual != expected) handled = true;
            else if (confirm) {
                const auto top = m_guanxingBox->topCards(), bottom = m_guanxingBox->bottomCards();
                // Preserve the draft until the server-declared pile counts are valid.
                if (top.size() >= order->minTop && top.size() <= order->maxTop
                    && bottom.size() >= order->minBottom && bottom.size() <= order->maxBottom
                    && (order->mode != RearrangementMode::UpOnly || bottom.isEmpty())
                    && (order->mode != RearrangementMode::DownOnly || top.isEmpty())) {
                    if (actual.isEmpty()) {
                        m_guanxingBox->clear();
                        ClientInstance->onPlayerReplyGuanxing(top, bottom);
                    } else m_guanxingBox->handleArrangeKey(choiceKey, event->modifiers());
                }
                handled = true;
            } else handled = m_guanxingBox->handleArrangeKey(choiceKey, event->modifiers());
        } else if (status == Client::AskForTriggerOrder) {
            handled = m_chooseTriggerOrderBox->handleChooseKey(choiceKey);
        } else if (status == Client::ExecDialog && m_chooseGeneralBox && m_chooseGeneralBox->isVisible()) {
            handled = m_chooseGeneralBox->handleChooseKey(choiceKey);
        } else if (status == Client::ExecDialog && m_playerCardBox) {
            handled = m_playerCardBox->handleChooseKey(choiceKey);
        }
    }
    if (!handled) handled = gamePresentation()->handleTableKey(event);
    if (handled) {
        event->accept();
    } else m_nativeKeysDown.remove(key);
    return handled;
}

bool RoomScene::controllerOwnsDialog(const QWidget *dialog) const
{
    return dialog && dialog == m_choiceDialog;
}

void RoomScene::showControllerMenu()
{
    auto *dialog = new QDialog(main_window);
    dialog->setObjectName(QStringLiteral("controllerGameMenu"));
    dialog->setWindowTitle(tr("Controller game menu"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setProperty("controllerLocalDialog", true);
    auto *layout = new QVBoxLayout(dialog);
    const auto add = [this, dialog, layout](const QString &id, const QString &label,
                                         bool enabled, std::function<void()> action) -> QPushButton * {
        auto *button = new QPushButton(label, dialog);
        button->setObjectName(id);
        button->setAutoDefault(false);
        button->setEnabled(enabled);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, dialog, [this, dialog, action]() {
            dialog->close();
            // Defer until the local menu relinquishes focus; never send a key
            // release into a newly opened gameplay request.
            QTimer::singleShot(0, this, action);
        });
        return button;
    };
    const bool connected = ClientInstance && !ClientInstance->getReplayer();
    add("controllerControls", tr("Selections and commands"), connected, [this]() { showGameControlPanel(); });
    add("controllerSnapshot", tr("Cards, skills and game details"), true, [this]() { showGameStateSnapshot(); });
    auto *rewindStatus = new QLabel(dialog);
    rewindStatus->setObjectName(QStringLiteral("controllerManagedRewindStatus"));
    rewindStatus->setTextFormat(Qt::PlainText);
    rewindStatus->setWordWrap(true);
    layout->addWidget(rewindStatus);
    QPushButton *rewindStart = add("controllerManagedStartGame", tr("Start restricted game"), false,
        []() { if (ClientInstance) ClientInstance->requestManagedRewindGameStart(); });
    const auto rewindAction = [this](const QString &operation) {
        if (ClientInstance)
            ClientInstance->requestManagedRewind(operation);
    };
    QPushButton *rewindStep = add("controllerManagedStep", tr("Step one turn"), false,
        [rewindAction]() { rewindAction(QStringLiteral("step")); });
    QPushButton *rewindTurn = add("controllerManagedRewindTurn", tr("Rewind previous player turn"), false,
        [rewindAction]() { rewindAction(QStringLiteral("turn")); });
    QPushButton *rewindRound = add("controllerManagedRewindRound", tr("Rewind previous full round"), false,
        [rewindAction]() { rewindAction(QStringLiteral("round")); });
    QPushButton *rewindCancel = add("controllerManagedRewindCancel", tr("Cancel waiting rewind"), false,
        [this]() { if (ClientInstance) ClientInstance->requestManagedRewindCancel(); });
    rewindCancel->setToolTip(tr(
        "Cancels only a queued request. If execution has started, the server reports status and the rewind continues."));
    const auto refreshManagedRewind = [this, connected, rewindStatus, rewindStart, rewindStep, rewindTurn,
                                       rewindRound, rewindCancel]() {
        if (!rewindStatus || !rewindStep || !rewindTurn || !rewindRound || !rewindCancel)
            return;
        rewindStatus->setText(connected && ClientInstance
            ? ClientInstance->managedRewindStatusText()
            : tr("Managed rewind is not available while viewing a replay."));
        const bool enabled = connected && ClientInstance
            && ClientInstance->canRequestManagedRewind();
        rewindStart->setEnabled(connected && ClientInstance && ClientInstance->canStartManagedRewindGame());
        rewindStep->setEnabled(enabled);
        rewindTurn->setEnabled(enabled);
        rewindRound->setEnabled(enabled);
        rewindCancel->setEnabled(connected && ClientInstance
            && ClientInstance->canRequestManagedRewindCancel());
    };
    refreshManagedRewind();
    if (connected && ClientInstance) {
        connect(ClientInstance, &Client::managedRewindStateChanged,
                dialog, refreshManagedRewind);
        connect(ClientInstance, &Client::gamePresentationStateChanged,
                dialog, refreshManagedRewind);
    }
    const auto *core = connected ? ClientInstance->interactionCore() : nullptr;
    if (core && core->hasActiveRequest()) {
        const auto type = core->activeRequest().type;
        if (type == InteractionType::AmazingGrace || type == InteractionType::ArrangeGeneral
            || type == InteractionType::AskGeneral || type == InteractionType::ChooseCard) {
            add("controllerNativeConfirm", tr("Confirm current choice / arrangement"), true, [this]() {
                QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                handleNativeKey(&press);
                QKeyEvent release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
                handleNativeKey(&release);
            });
        }
        if (type == InteractionType::ArrangeGeneral) {
            for (bool earlier : {true, false})
                add(earlier ? "controllerOrderEarlier" : "controllerOrderLater",
                    earlier ? tr("Move focused general earlier") : tr("Move focused general later"), true,
                    [this, earlier]() {
                        const int key = earlier ? Qt::Key_Left : Qt::Key_Right;
                        QKeyEvent press(QEvent::KeyPress, key, Qt::AltModifier);
                        handleNativeKey(&press);
                        QKeyEvent release(QEvent::KeyRelease, key, Qt::AltModifier);
                        handleNativeKey(&release);
                    });
        }
    }
    for (auto *skillButton : m_skillButtons) {
        if (!skillButton || !skillButton->getSkill() || !skillButton->isVisibleTo(dashboard)
            || (!skillButton->preshowEnabled() && !skillButton->getSkill()->inherits("AnytimeSkill"))) continue;
        const QPointer<QSanSkillButton> button = skillButton;
        add("controllerSkill_" + skillButton->objectName(), Sanguosha->translate(skillButton->objectName()),
            skillButton->isEnabled(), [button]() { if (button && button->isEnabled()) button->click(); });
    }
    add("controllerSort", tr("Sort hand cards"), dashboard != nullptr, [this]() { dashboard->beginSorting(); });
    add("controllerAddOneRobot", tr("Add one robot"), connected && add_robot && add_robot->isVisible(),
        []() { if (ClientInstance) ClientInstance->addRobot(1); });
    add("controllerStartGame", tr("Fill vacant seats and start"), connected && start_game && start_game->isVisible(),
        [this]() { fillRobots(); });
    bool mayPause = connected && Self && Self->isOwner()
        && ClientInstance->getPlayers().size() >= Sanguosha->getPlayerCount(ServerInfo.GameMode);
    if (mayPause) for (const auto *player : ClientInstance->getPlayers())
        if (player != Self && player->isAlive() && player->getState() != "robot") mayPause = false;
    add("controllerPause", tr("Pause / resume"), mayPause, [this]() { pause(); });
    add("controllerSurrender", tr("Surrender..."), connected && game_started, [this]() { surrender(); });
    add("controllerChat", tr("Chat"), connected && chat_edit, [this]() {
        setChatBoxVisible(true); chat_edit->setFocus(Qt::OtherFocusReason);
    });
    add("controllerTrust", tr("Toggle trustee (leaves controller-only play)"),
        connected && trust_button && trust_button->isEnabled(), [this]() { trust(); });
    // Reuse the live application actions, including Android's content manager.
    for (const char *name : {"actionConfigure", "actionAndroidContentManager", "actionReturn_to_Main_Menu"}) {
        const QPointer<QAction> action = main_window->findChild<QAction *>(QString::fromLatin1(name));
        if (action) add(QStringLiteral("controller_") + QString::fromLatin1(name),
            action->text().remove(QLatin1Char('&')), action->isEnabled(),
            [action]() { if (action && action->isEnabled()) action->trigger(); });
    }
    auto *back = new QPushButton(tr("Return to game"), dialog);
    back->setObjectName(QStringLiteral("controllerMenuBack"));
    layout->addWidget(back);
    connect(back, &QPushButton::clicked, dialog, &QDialog::close);
    dialog->open();
}

void RoomScene::keyReleaseEvent(QKeyEvent*event)
{
    if (handleNativeKey(event)) return;
    // Native confirmation happens on press. A QWidget chooser may close on
    // that press, leaving its release targeted at the next table request.
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        event->accept();
        return;
    }
    if (m_inputRouter != nullptr) {
        m_inputRouter->route(event, Config.EnableHotKey);
        return;
    }
}

void RoomScene::contextMenuEvent(QGraphicsSceneContextMenuEvent*event)
{
	QTransform transform;
	QGraphicsScene::contextMenuEvent(event);
	QGraphicsItem*item = itemAt(event->scenePos(),transform);
	if(!item||item->zValue() < 0){
		miscellaneous_menu->clear();
		miscellaneous_menu->setTitle(tr("Miscellaneous"));

		QMenu*pile = miscellaneous_menu->addMenu(tr("Private Piles"));
		pile->setEnabled(false);
		foreach (const ClientPlayer*player,item2player.values()){
			foreach (QString pile_name,player->getPileNames()){
				if(pile_name.startsWith("#")) continue;
				foreach (int id,player->getPile(pile_name)){
					if(id==Card::S_UNKNOWN_CARD_ID) continue;
					QAction*action = pile->addAction(G_ROOM_SKIN.getCardAvatarPixmap(player->getGeneralName()),QString("%1 %2").arg(player->getLogName()).arg(Sanguosha->translate(pile_name)));
					action->setData(QString("%1.%2").arg(player->objectName()).arg(pile_name));
					connect(action,SIGNAL(triggered()),this,SLOT(showPlayerCards()));
					pile->setEnabled(true);
					break;
				}
			}
		}
		miscellaneous_menu->addSeparator();

		pile = miscellaneous_menu->addMenu(tr("Known cards"));
		foreach (const ClientPlayer*player,item2player.values()){
			if(player==Self) continue;
			QList<const Card*> known = player->getKnownCards();
			if(Self->canSeeHandcard(player)){
				known.clear();
				//QStringList handcard = player->property("My_Visible_HandCards").toString().split("+");
				foreach (int id,player->handCards())
					known << Sanguosha->getEngineCard(id);
			}else if(!ServerInfo.EnableCheat)
				known.clear();

			QPixmap ap = G_ROOM_SKIN.getCardAvatarPixmap(player->getGeneralName());
			if(known.isEmpty()){
				pile->addAction(ap,player->getLogName())->setEnabled(false);
			} else {
				QMenu*submenu = pile->addMenu(ap,player->getLogName());
				QAction*action = submenu->addAction(ap,tr("View in new dialog"));
				action->setData(player->objectName());
				connect(action,SIGNAL(triggered()),this,SLOT(showPlayerCards()));

				submenu->addSeparator();
				foreach (const Card*card,known){
					const Card*engine_card = Sanguosha->getEngineCard(card->getId());
					submenu->addAction(G_ROOM_SKIN.getCardSuitPixmap(engine_card->getSuit()),engine_card->getFullName());
				}
			}
		}
		miscellaneous_menu->addSeparator();

		pile = miscellaneous_menu->addMenu(tr("View Maxcards"));
		foreach (const ClientPlayer*player,item2player.values()){
			pile->addAction(G_ROOM_SKIN.getCardAvatarPixmap(player->getGeneralName()),QString("%1：%2").arg(player->getLogName()).arg(player->uiState().handMax));
		}
		//QAction*maxcards = miscellaneous_menu->addAction(tr("View Maxcards"));
		//connect(maxcards,SIGNAL(triggered()),this,SLOT(viewMaxCards()));
		QAction*distance = miscellaneous_menu->addAction(tr("View distance"));
		connect(distance,SIGNAL(triggered()),this,SLOT(viewDistance()));
		QAction*discard = miscellaneous_menu->addAction(tr("View Discard pile"));
		connect(discard,SIGNAL(triggered()),this,SLOT(toggleDiscards()));

		miscellaneous_menu->addSeparator();

		miscellaneous_menu->popup(event->screenPos());
	} else if(ServerInfo.FreeChoose&&m_kofArrange&&m_kofArrange->isArranging()){
		QGraphicsObject*obj = item->toGraphicsObject();
		if(obj&&Sanguosha->getGeneral(obj->objectName())){
			m_kofArrange->setPendingGeneralChange(qobject_cast<CardItem*>(obj));
			change_general_menu->popup(event->screenPos());
		}
	}
}

void RoomScene::chooseHegemonyGenerals(const QStringList &candidates, const QStringList &pairs)
{
    if (!ServerInfo.EnableHegemony || pairs.isEmpty()) return;
    if (NetworkUiSmokeResponder::isActive() && Config.AutoPickGeneral.isEmpty()) {
        ++m_autoPickGeneralAskCount;
        if (NetworkUiSmokeResponder::instance()->answerChooseGeneral(pairs)) return;
    }
    if (!Config.AutoPickGeneral.isEmpty()) {
        QString pick = pairs.first();
        for (const QString &pair : pairs) {
            const QStringList names = pair.split('+');
            if (names.size() == 2 && names.first() == Config.AutoPickGeneral
                && (Config.AutoPickGeneral2.isEmpty() || names.last() == Config.AutoPickGeneral2)) {
                pick = pair;
                break;
            }
        }
        ++m_autoPickGeneralAskCount;
        ClientInstance->onPlayerChooseGeneral(pick);
        return;
    }
    if (m_choiceDialog) {
        delete m_choiceDialog;
        m_choiceDialog = nullptr;
    }
    QApplication::alert(main_window);
    if (!main_window->isActiveWindow()) Sanguosha->playSystemAudioEffect("prelude");
    m_chooseGeneralBox->chooseGeneral(candidates, pairs);
    m_chooseGeneralBox->fitToTable(m_tableCenterPos, sceneRect());
    if (!views().isEmpty()) views().first()->setFocus(Qt::OtherFocusReason);
}

void RoomScene::chooseGeneral(const QStringList&generals)
{
	QApplication::alert(main_window);
	if(!main_window->isActiveWindow())
		Sanguosha->playSystemAudioEffect("prelude");

	// For reproducible network smoke runs, choose from the server-provided list before applying --test-general, which may request an unavailable general.



	if (NetworkUiSmokeResponder::isActive() && Config.AutoPickGeneral.isEmpty()) {
		m_autoPickGeneralAskCount++;
		if (NetworkUiSmokeResponder::instance()->answerChooseGeneral(generals))
			return;
	}

	// Automated --test-general may use any general accepted by FreeChoose(EnableCheat), even when it is absent from the random offer list.


	if (!Config.AutoPickGeneral.isEmpty()) {
		QString pick = Config.AutoPickGeneral;
		m_autoPickGeneralAskCount++;
		// In dual-general mode, use --test-general for the head and --test-general2 for the deputy; otherwise choose the deputy from the offer list.
		if (ServerInfo.Enable2ndGeneral && m_autoPickGeneralAskCount == 2) {
			if (!Config.AutoPickGeneral2.isEmpty()) {
				pick = Config.AutoPickGeneral2;
			} else {
				QStringList candidates;
				foreach (const QString &g, generals) {
					if (g.contains("(lord)") || g == Config.AutoPickGeneral)
						continue;
					candidates << g;
				}
				if (!candidates.isEmpty())
					pick = candidates.at(UiRng::bounded(candidates.size()));
			}
		}
		QStringList selectableGenerals;
		foreach (const QString &general, generals) {
			if (!general.contains("(lord)"))
				selectableGenerals << general;
		}
		if (!ServerInfo.FreeChoose && !selectableGenerals.contains(pick) && !selectableGenerals.isEmpty())
			pick = selectableGenerals.at(UiRng::bounded(selectableGenerals.size()));
		QFile diag(QSanRuntimePaths::userDataPath("client_autotest_diag.log"));
		if (diag.open(QIODevice::Append | QIODevice::Text)) {
			QTextStream(&diag) << QDateTime::currentDateTime().toString("HH:mm:ss.zzz")
				<< " chooseGeneral: ask#=" << m_autoPickGeneralAskCount
				<< " pick='" << pick << "'"
				<< " list=" << generals.join(",") << "\n";
		}
		ClientInstance->onPlayerChooseGeneral(pick);
		return;
	}

	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	if(generals.isEmpty())
		m_choiceDialog = new FreeChooseDialog("",main_window);
	else
		m_choiceDialog = new ChooseGeneralDialog(generals,main_window);
}

void RoomScene::chooseSuit(const QStringList&suits)
{
	QDialog*dialog = new QDialog;
	QVBoxLayout*layout = new QVBoxLayout;

	foreach (QString suit,suits){
		QCommandLinkButton*button = new QCommandLinkButton;
		button->setIcon(QIcon(G_ROOM_SKIN.getPixmapFromFileName(QString("image/system/cardsuit/%1.png").arg(suit))));
		button->setText(Sanguosha->translate(suit));
		button->setObjectName(suit);

		layout->addWidget(button);

		connect(button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerChooseSuit()));
		connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
	}

	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerChooseSuit()));

	dialog->setObjectName(".");
	dialog->setWindowTitle(tr("Please choose a suit"));
	dialog->setLayout(layout);
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

void RoomScene::chooseKingdom(const QStringList&kingdoms)
{
	QDialog*dialog = new QDialog;
	QVBoxLayout*layout = new QVBoxLayout;

	foreach (QString kingdom,kingdoms){
		QCommandLinkButton*button = new QCommandLinkButton;
		QPixmap kingdom_pixmap = G_ROOM_SKIN.getPixmapFromFileName(QString("image/kingdom/icon/%1.png").arg(kingdom));

		button->setIcon(QIcon(kingdom_pixmap));
		button->setIconSize(kingdom_pixmap.size());
		button->setText(Sanguosha->translate(kingdom));
		button->setObjectName(kingdom);

		layout->addWidget(button);

		connect(button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerChooseKingdom()));
		connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
	}
	dialog->setObjectName(".");
	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerChooseKingdom()));

	//dialog->setObjectName(".");
	dialog->setWindowTitle(tr("Please choose a kingdom"));
	dialog->setLayout(layout);
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

QGroupBox*RoomScene::createOptionBox(const QString&skillName,const QStringList&options,QDialog*dialog,bool enabled)
{
	QGroupBox*box = new QGroupBox(tr("Please choose:"));
	QHBoxLayout*layout = new QHBoxLayout;

	QGroupBox*box1 = new QGroupBox("");
	QVBoxLayout*layout1 = new QVBoxLayout;

	foreach (QString option,options){
		QCommandLinkButton*button = new QCommandLinkButton;
		button->setObjectName(option);
		QString src,arg,arg2;
		if(option.contains("=")){
			QStringList _options = option.split("=");
			option = _options.first();
			src = _options.at(1);
			if(_options.length() >= 3)
				arg = _options.at(2);
			if(_options.length() >= 4)
				arg2 = _options.at(3);
		}

		QString text = QString("%1:%2").arg(skillName).arg(option);
		QString translated = Sanguosha->translate(text);
		if(text==translated)
			translated = Sanguosha->translate(option);

		if(!src.isEmpty())
			translated.replace("%src",ClientInstance->getPlayerName(src));
		if(!arg2.isEmpty())
			translated.replace("%arg2",ClientInstance->getPlayerName(arg2));
		if(!arg.isEmpty())
			translated.replace("%arg",ClientInstance->getPlayerName(arg));

		button->setText(translated);

		const Skill*s = Sanguosha->getSkill(option);
		if(s){
			LuaLocker locker;
			QString oracle = s->getOracleText(Self);
			QString oracle_key = "^" + option;
			if(oracle != oracle_key){
				button->setToolTip(buildOracleTooltip(oracle, s->getDescription(Self)));
			}else{
				QString original_tooltip = QString(":%1").arg(text);
				QString tooltip = Sanguosha->translate(original_tooltip);
				if(tooltip==original_tooltip){
					original_tooltip = QString(":%1").arg(option);
					tooltip = Sanguosha->translate(original_tooltip);
				}
				if(tooltip!=original_tooltip)
					button->setToolTip(tooltip);
			}
		}else{
			QString original_tooltip = QString(":%1").arg(text);
			QString tooltip = Sanguosha->translate(original_tooltip);
			if(tooltip==original_tooltip){
				original_tooltip = QString(":%1").arg(option);
				tooltip = Sanguosha->translate(original_tooltip);
			}
			if(tooltip!=original_tooltip)
				button->setToolTip(tooltip);
		}

		if(enabled){
			connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
			connect(button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerMakeChoice()));
		}else
			button->setEnabled(false);

		layout1->addWidget(button);
	}

	box->setLayout(layout);
	box1->setLayout(layout1);

	layout->addWidget(box1);
	return box;
}

void RoomScene::chooseOption(const QString&skillName,const QStringList&options,const QString&except_options,const QString&tip)
{
	QDialog*dialog = new QDialog;
	QVBoxLayout*layout = new QVBoxLayout;
	dialog->setWindowTitle(Sanguosha->translate(skillName));

	if(skillName.startsWith("BossModeExpStore")){
		ClientPlayer*clientplayer = ClientInstance->getPlayer(Self->property("bossmodeexp").toString());
		layout->addWidget(new QLabel(QString("%1 %2").arg(clientplayer->getLogName()).arg(clientplayer->getMark("@bossExp"))));
	}

	if(skillName=="BossModeExpStore"){
		QGroupBox*box = nullptr;
		QGridLayout*gridlayout = nullptr;
		int index = 0,row = 0,column = 0;
		QList<QCommandLinkButton*> buttons;
		QCommandLinkButton*cancel_button = nullptr;
		QStringList acquiredskills = Self->property("bossmodeacquiredskills").toString().split("+");
		foreach (QString option,Self->property("bossmodeexpallchoices").toString().split("+")){
			QCommandLinkButton*button = new QCommandLinkButton;
			QStringList optionlist = option.split("|");
			if(optionlist.length()==2){
				QString text = QString("%1:%2").arg(skillName).arg(optionlist.last());
				QString translated = optionlist.first()+Sanguosha->translate(text);
				button->setObjectName(option);
				button->setText(translated);
				if(!options.contains(option))
					button->setEnabled(false);
				buttons << button;
			} else if(optionlist.length()==3){ // skill names
				if(!box){
					box = new QGroupBox(dialog);
					box->setTitle(Sanguosha->translate("skill"));
					gridlayout = new QGridLayout;
				}
				QString skill = optionlist.last();
				QString translated = optionlist.first()+Sanguosha->translate(skill);
				if(skill.startsWith("nos"))
					translated.append(Sanguosha->translate("nosskill"));
				if(acquiredskills.contains(skill))
					translated.append(Sanguosha->translate("(acquired)"));
				button->setObjectName(option);
				button->setText(translated);
				if(!options.contains(option))
					button->setEnabled(false);

				const Skill *s = Sanguosha->getSkill(skill);
				button->setToolTip(buildOracleTooltip(s ? s->getOracleText(Self) : QString(), Sanguosha->translate(":"+skill)));

				Q_ASSERT(box&&gridlayout);
				row = index/6;
				column = index % 6;
				index++;
				gridlayout->addWidget(button,row,column);
			} else if(option=="cancel"){
				QString text = QString("%1:%2").arg(skillName).arg(option);
				QString translated = Sanguosha->translate(text);

				button->setObjectName(option);
				button->setText(translated);
				cancel_button = button;
			}
			connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
			connect(button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerMakeChoice()));
		}
		if(buttons.length() > 0){
			QHBoxLayout*hlayout = new QHBoxLayout;
			foreach(QCommandLinkButton*button,buttons)
				hlayout->addWidget(button);
			layout->addLayout(hlayout);
		}
		if(box){
			box->setLayout(gridlayout);
			layout->addWidget(box);
		}
		if(cancel_button)
			layout->addWidget(cancel_button);
		dialog->setLayout(layout);
	} else {
		QHBoxLayout*hlayout = new QHBoxLayout;
		QString new_tip = tip;

		if(skillName.contains("guhuo")&&!guhuo_log.isEmpty()&&tip.isEmpty()){
			new_tip = guhuo_log;
			guhuo_log = "";
		}

		if(!new_tip.isEmpty()){
			QString tip_text = QString("%1:%2").arg(skillName).arg(new_tip);
			QString tip_translated = Sanguosha->translate(tip_text);
			if(tip_text==tip_translated)
				tip_translated = Sanguosha->translate(new_tip);
			QLabel*tip_lab = new QLabel(tip_translated,dialog);
			tip_lab->setObjectName("tip_text");
			tip_lab->setMaximumWidth(240);
			tip_lab->setWordWrap(true);
			hlayout->addWidget(tip_lab);
		}

		int x = 0;
		for (int i = 1;i < options.length();i++){
			x = options.length()/i;
			if(x<10) break;
		}
		QStringList options1;
		for (int i = 0;i < options.length();i++){
			options1 << options.at(i);
			if(options1.length()>x||i==options.length()-1){
				hlayout->addWidget(createOptionBox(skillName,options1,dialog));
				options1.clear();
			}
		}
		if(!except_options.isEmpty())
			hlayout->addWidget(createOptionBox(skillName,except_options.split("+"),dialog,false));

		dialog->setLayout(hlayout);
	}

	dialog->setObjectName("cancel");
	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerMakeChoice()));

	Sanguosha->playSystemAudioEffect("pop-up");
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

void RoomScene::chooseCard(const ClientPlayer*player,const QString&flags,const QString&reason,
    bool handcard_visible,Card::HandlingMethod method,QList<int> disabled_ids,bool can_cancel)
{
    if (m_playerCardBox) {
        m_playerCardBox->clear();
        m_playerCardBox->deleteLater();
        m_playerCardBox = nullptr;
    }
    if (m_choiceDialog) {
        m_choiceDialog->hide();
        delete m_choiceDialog;
        m_choiceDialog = nullptr;
    }
    m_playerCardBox = new PlayerCardBox();
    addItem(m_playerCardBox);
    m_playerCardBox->chooseCard(reason, player, flags, handcard_visible, method, disabled_ids, can_cancel);
}

void RoomScene::chooseOrder(QSanProtocol::Game3v3ChooseOrderCommand reason)
{
	// Automated mode selects the starting player; the Client chooses randomly between warm and cool.
	if (isAutoTestClient()) {
		ClientInstance->onPlayerChooseOrder();
		return;
	}

	QDialog*dialog = new QDialog;
	if(reason==S_REASON_CHOOSE_ORDER_SELECT)
		dialog->setWindowTitle(tr("The order who first choose general"));
	else if(reason==S_REASON_CHOOSE_ORDER_TURN)
		dialog->setWindowTitle(tr("The order who first in turn"));

	QLabel*prompt = new QLabel(tr("Please select the order"));
	OptionButton*warm_button = new OptionButton("image/system/3v3/warm.png",tr("Warm"));
	warm_button->setObjectName("warm");
	OptionButton*cool_button = new OptionButton("image/system/3v3/cool.png",tr("Cool"));
	cool_button->setObjectName("cool");

	QHBoxLayout*hlayout = new QHBoxLayout;
	hlayout->addWidget(warm_button);
	hlayout->addWidget(cool_button);

	QVBoxLayout*layout = new QVBoxLayout;
	layout->addWidget(prompt);
	layout->addLayout(hlayout);
	dialog->setLayout(layout);

	connect(warm_button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerChooseOrder()));
	connect(cool_button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerChooseOrder()));
	connect(warm_button,SIGNAL(clicked()),dialog,SLOT(accept()));
	connect(cool_button,SIGNAL(clicked()),dialog,SLOT(accept()));
	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerChooseOrder()));
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

void RoomScene::chooseRole(const QString&scheme,const QStringList&roles)
{
	QDialog*dialog = new QDialog;
	dialog->setWindowTitle(tr("Select role"));

	QLabel*prompt = new QLabel(tr("Please select a role"));
	QVBoxLayout*layout = new QVBoxLayout;

	layout->addWidget(prompt);

	static QMap<QString,QString> jargon;
	if(jargon.isEmpty()){
		jargon["lord"] = tr("Warm leader");
		jargon["loyalist"] = tr("Warm guard");
		jargon["renegade"] = tr("Cool leader");
		jargon["rebel"] = tr("Cool guard");

		jargon["leader1"] = tr("Leader of Team 1");
		jargon["guard1"] = tr("Guard of Team 1");
		jargon["leader2"] = tr("Leader of Team 2");
		jargon["guard2"] = tr("Guard of Team 2");
	}

	foreach (QString role,roles){
		QCommandLinkButton*button = new QCommandLinkButton(jargon[role]);
		if(scheme=="AllRoles")
			button->setIcon(QIcon(G_ROOM_SKIN.getPixmapFromFileName(QString("image/system/roles/%1.png").arg(role))));
		layout->addWidget(button);
		button->setObjectName(role);
		connect(button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerChooseRole3v3()));
		connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
	}

	QCommandLinkButton*abstain_button = new QCommandLinkButton(tr("Abstain"));
	connect(abstain_button,SIGNAL(clicked()),dialog,SLOT(reject()));
	layout->addWidget(abstain_button);

	dialog->setObjectName("abstain");
	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerChooseRole3v3()));

	dialog->setLayout(layout);
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

void RoomScene::chooseDirection()
{
	QDialog*dialog = new QDialog;
	dialog->setWindowTitle(tr("Please select the direction"));

	QLabel*prompt = new QLabel(dialog->windowTitle());

	OptionButton*cw_button = new OptionButton("image/system/3v3/cw.png",tr("CW"));
	cw_button->setObjectName("cw");

	OptionButton*ccw_button = new OptionButton("image/system/3v3/ccw.png",tr("CCW"));
	ccw_button->setObjectName("ccw");

	QHBoxLayout*hlayout = new QHBoxLayout;
	hlayout->addWidget(cw_button);
	hlayout->addWidget(ccw_button);

	QVBoxLayout*layout = new QVBoxLayout;
	layout->addWidget(prompt);
	layout->addLayout(hlayout);
	dialog->setLayout(layout);

	dialog->setObjectName("ccw");
	connect(ccw_button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerMakeChoice()));
	connect(ccw_button,SIGNAL(clicked()),dialog,SLOT(accept()));
	connect(cw_button,SIGNAL(clicked()),ClientInstance,SLOT(onPlayerMakeChoice()));
	connect(cw_button,SIGNAL(clicked()),dialog,SLOT(accept()));
	connect(dialog,SIGNAL(rejected()),ClientInstance,SLOT(onPlayerMakeChoice()));
	if(m_choiceDialog!=nullptr)
		delete m_choiceDialog;
	m_choiceDialog = dialog;
}

void RoomScene::chooseTriggerOrder(const QVariantList &options, bool optional)
{
    m_chooseTriggerOrderBox->chooseOption(options, optional);
}

void RoomScene::toggleDiscards()
{
	CardOverview*overview = new CardOverview;
	overview->setWindowTitle(tr("Discarded pile"));
	QList<const Card*> cards;
	foreach(int id,ClientInstance->discarded_list)
		cards << Sanguosha->getEngineCard(id);
	overview->loadFromList(cards);
	overview->show();
}

GenericCardContainer*RoomScene::_getGenericCardContainer(Player::Place place,const Player*player)
{
	// WuGu also presents faction tricks returning to or leaving the edict reservoir.
	if(place==Player::DiscardPile||place==Player::PlaceJudge||place==Player::DrawPile||place==Player::PlaceTable
		||place==Player::PlaceWuGu)
		return m_tablePile;// TODO: AG should use a named pile instead of the special-pile name.
	if(player==Self) return dashboard;
	if(player){
		Photo *photo = name2photo.value(player->objectName(), nullptr);
		if (photo != nullptr)
			return photo;
		for (int i = 0; i < photos.length(); i++) {
			if (photos[i]->getPlayer() == player)
				return photos[i];
		}
	}
	if(place==Player::PlaceSpecial) return card_container;
	Q_ASSERT(false);
	return nullptr;
}

QString RoomScene::_describeMoveForDiagnostics(const CardsMoveStruct&move) const
{
	int seated = 0;
	foreach (Photo*photo,photos)
		if(photo->getPlayer()!=nullptr) seated++;
	return QStringLiteral("from=%1(%2) to=%3(%4) from_place=%5 to_place=%6 ids=%7 reason=%8 skill=%9 self=%10 photos=%11/%12")
		.arg(move.from_player_name).arg(move.from?"found":"null")
		.arg(move.to_player_name).arg(move.to?"found":"null")
		.arg(int(move.from_place)).arg(int(move.to_place))
		.arg(ListI2S(move.card_ids).join("+")).arg(move.reason.m_reason).arg(move.reason.m_skillName)
		.arg(Self?Self->objectName():QString()).arg(seated).arg(photos.length());
}

bool RoomScene::_shouldIgnoreDisplayMove(CardsMoveStruct&movement)
{
	if(movement.to_pile_name.startsWith('#')||movement.from_pile_name.startsWith('#'))
		return true;
	if(movement.to_place==Player::DiscardPile)
		return movement.from_place==Player::PlaceTable||movement.from_place==Player::PlaceJudge;
	//static QList<Player::Place> ignore_place;
	//if(ignore_place.isEmpty()) ignore_place << Player::DiscardPile << Player::PlaceTable << Player::PlaceJudge;
	return false;//movement.reason.m_skillName!="manjuan"&&ignore_place.contains(movement.from_place)&&ignore_place.contains(movement.to_place);
}

bool RoomScene::_processCardsMove(CardsMoveStruct&move,bool isLost)
{
	// Public table zones (ren_pile and any other named PlaceTable pile) shown on the table.
	if(isLost&&move.from_place==Player::PlaceTable){
		for(auto it = m_tableZones.begin();it!=m_tableZones.end();){
			bool changed = false;
			foreach(int id,move.card_ids)
				changed = it.value().removeAll(id)>0||changed;
			if(changed) m_tableDecks->setZone(it.key(),it.value());
			if(it.value().isEmpty()) it = m_tableZones.erase(it);
			else ++it;
		}
	}else if(!isLost&&move.to_place==Player::PlaceTable&&!move.to_pile_name.isEmpty()
		&&!move.to_pile_name.startsWith('#')){
		m_tableZones[move.to_pile_name] << move.card_ids;
		m_tableDecks->setZone(move.to_pile_name,m_tableZones.value(move.to_pile_name));
	}
	if(isLost){
		if(move.from_place==Player::PlaceTable&&RenPile.length()>0){
			QList<int> ids;
			foreach(int id,move.card_ids){
				if(RenPile.contains(id)){
					RenPile.removeAll(id);
					ids << id;
				}
			}
			if(ids.length()>0){
				dashboard->updateRenPileButton(RenPile);
				log_box->appendLog("$removeRenPile","",QStringList(),ListI2S(ids).join("+"),QString::number(ids.length()),"ren_pile");
			}
		}
	}else{
		if(move.to_place==Player::PlaceTable&&move.to_pile_name=="ren_pile"){
			RenPile << move.card_ids;
			dashboard->updateRenPileButton(RenPile);
			log_box->appendLog("$addRenPile",move.reason.m_playerId,QStringList(),ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()),"ren_pile");
		}
	}
	/*_MoveCardsClassifier cls(move);
	// delayed trick processed;
	if(move.from_place==Player::PlaceDelayedTrick&&move.to_place==Player::PlaceTable){
		if(isLost) m_move_cache[cls] = move;
		return true;
	}
	CardsMoveStruct tmpMove = m_move_cache.value(cls,CardsMoveStruct());
	if(tmpMove.from_place!=Player::PlaceUnknown){
		move.from_pile_name = tmpMove.from_pile_name;
		move.from_place = tmpMove.from_place;
		move.from = tmpMove.from;
	}
	if(!isLost) m_move_cache.remove(cls);*/
	return false;
}

void RoomScene::getCards(int moveId,QList<CardsMoveStruct> card_moves)
{
	for (int i = 0;i < card_moves.length();i++){
		_processCardsMove(card_moves[i],false);
		if(_shouldIgnoreDisplayMove(card_moves[i])) continue;
		card_container->m_currentPlayer = (ClientPlayer*)card_moves[i].to;
		// An unmatched GET (moveId=-1) leaves the stash empty; guard takeFirst(), which can crash on an empty QList in Qt 6 Release.
		if(!_m_cardsMoveStash.contains(moveId)||_m_cardsMoveStash[moveId].isEmpty())
			continue;
		QList<CardItem*> cards = _m_cardsMoveStash[moveId].takeFirst();
		foreach (CardItem*card,cards){
			card->setFlag(QGraphicsItem::ItemIsMovable,false);
			if(card_moves[i].card_ids.contains(card->getId())){
				card->setFootnote(_translateMovement(card_moves[i]));
				card->setEnabled(true);
				card->hideFootnote();
			}else{
				cards.removeOne(card);
				card->setVisible(false);
				card->deleteLater();
			}
		}
		keepGetCardLog(card_moves[i]);
		GenericCardContainer*to_container = _getGenericCardContainer(card_moves[i].to_place,card_moves[i].to);
		if(to_container==nullptr){
			// Drop the animation when the destination player has no seat in this scene.

			qWarning().noquote() << "RoomScene::getCards: no container for" << _describeMoveForDiagnostics(card_moves[i]);
			foreach (CardItem*card,cards){
				card->setVisible(false);
				card->deleteLater();
			}
			continue;
		}
		if(card_moves[i].from||card_moves[i].from_place==Player::PlaceTable){
			foreach (Photo*photo,photos)
				photo->setZValue(to_container==photo?2:1);
		}
		bringToFront(to_container);
		//if(card_moves[i].reason.m_skillName=="zhizhe") continue;
		to_container->addCardItems(cards,card_moves[i]);
	}
}

void RoomScene::loseCards(int moveId,QList<CardsMoveStruct> card_moves)
{
	for (int i = 0;i < card_moves.length();i++){
		// Cards leaving a pile that is not on the processing area start from that pile.
		// Resolve before _processCardsMove drops the ids from the table zones.
		QHash<int,QPointF> pileAnchors;
		const Player::Place fromPlace = card_moves[i].from_place;
		if(m_tableDecks&&(fromPlace==Player::DrawPile||fromPlace==Player::DiscardPile||fromPlace==Player::PlaceTable)){
			foreach(int id,card_moves[i].card_ids){
				QPointF anchor;
				// Hidden draws carry unknown ids, so the draw pile never asks the processing area.
				if((fromPlace==Player::DrawPile||!m_tablePile->isShowingCard(id))
					&&m_tableDecks->sourceAnchor(fromPlace,id,&anchor))
					pileAnchors.insert(id,anchor);
			}
		}
		_processCardsMove(card_moves[i],true);
		if(_shouldIgnoreDisplayMove(card_moves[i])) continue;
		card_container->m_currentPlayer = (ClientPlayer*)card_moves[i].to;
		GenericCardContainer*from_container = _getGenericCardContainer(card_moves[i].from_place,card_moves[i].from);
		if(from_container==nullptr){
			qWarning().noquote() << "RoomScene::loseCards: no container for" << _describeMoveForDiagnostics(card_moves[i]);
			_m_cardsMoveStash[moveId].append(QList<CardItem*>());
			continue;
		}
		QList<CardItem*> cards = from_container->removeCardItems(card_moves[i].card_ids,card_moves[i].from_place);
		foreach(CardItem*card,cards){
			card->setEnabled(false);
			if(pileAnchors.contains(card->getId())){
				// CardItem's pos is its centre, but addCardItems re-bases cards through scenePos(),
				// which includes CardItem's centring transform and moves them up-left by half a card.
				card->setPos(from_container->mapFromScene(pileAnchors.value(card->getId()))
					+QPointF(G_COMMON_LAYOUT.m_cardNormalWidth/2.0,G_COMMON_LAYOUT.m_cardNormalHeight/2.0));
				card->setOpacity(1.0);
			}
		}
		_m_cardsMoveStash[moveId].append(cards);
		keepLoseCardLog(card_moves[i]);
	}
}

QString RoomScene::_translateMovement(const CardsMoveStruct&move)
{
	if(move.reason.m_reason==CardMoveReason::S_REASON_UNKNOWN) return "";

	QString playerName,targetName;

	if(move.reason.m_playerId==Self->objectName())
		playerName = QString("%1(%2)").arg(Self->getGeneral()->getBriefName()).arg(Sanguosha->translate("yourself"));
	else{
		Photo*srcPhoto = name2photo.value(move.reason.m_playerId, nullptr);
		if(srcPhoto) playerName = srcPhoto->getPlayer()->getGeneral()->getBriefName();
	}

	if(move.reason.m_targetId==Self->objectName())
		targetName = QString("%1%2(%3)").arg(Sanguosha->translate("use upon")).arg(Self->getGeneral()->getBriefName()).arg(Sanguosha->translate("yourself"));
	else{
		Photo*dstPhoto = name2photo.value(move.reason.m_targetId, nullptr);
		if(dstPhoto) targetName = Sanguosha->translate("use upon").append(dstPhoto->getPlayer()->getGeneral()->getBriefName());
	}

	QString result(playerName+targetName);
	result.append(Sanguosha->translate(move.reason.m_skillName));
	result.append(Sanguosha->translate(move.reason.m_eventName));
	if((move.reason.m_reason&CardMoveReason::S_MASK_BASIC_REASON)==CardMoveReason::S_REASON_USE&&move.reason.m_skillName.isEmpty()){
		result.append(Sanguosha->translate("use"));
	} else if((move.reason.m_reason&CardMoveReason::S_MASK_BASIC_REASON)==CardMoveReason::S_REASON_RESPONSE){
		if(move.reason.m_reason==CardMoveReason::S_REASON_RETRIAL)
			result.append(Sanguosha->translate("retrial"));
		else if(move.reason.m_skillName.isEmpty())
			result.append(Sanguosha->translate("response"));
	} else if((move.reason.m_reason&CardMoveReason::S_MASK_BASIC_REASON)==CardMoveReason::S_REASON_DISCARD){
		if(move.reason.m_reason==CardMoveReason::S_REASON_RULEDISCARD)
			result.append(Sanguosha->translate("discard"));
		else if(move.reason.m_reason==CardMoveReason::S_REASON_THROW||move.reason.m_reason==CardMoveReason::S_REASON_DISMANTLE)
			result.append(Sanguosha->translate("throw"));
		else if(move.reason.m_reason==CardMoveReason::S_REASON_CHANGE_EQUIP)
			result.append(Sanguosha->translate("change equip"));
	} else if(move.reason.m_reason==CardMoveReason::S_REASON_RECAST){
		result.append(Sanguosha->translate("recast"));
	} else if(move.reason.m_reason==CardMoveReason::S_REASON_PINDIAN){
		result.append(Sanguosha->translate("pindian"));
	} else if((move.reason.m_reason&CardMoveReason::S_MASK_BASIC_REASON)==CardMoveReason::S_REASON_SHOW){
		if(move.reason.m_reason==CardMoveReason::S_REASON_JUDGE)
			result.append(Sanguosha->translate("judge"));
		else if(move.reason.m_reason==CardMoveReason::S_REASON_TURNOVER)
			result.append(Sanguosha->translate("turnover"));
		else if(move.reason.m_reason==CardMoveReason::S_REASON_DEMONSTRATE)
			result.append(Sanguosha->translate("show"));
		else if(move.reason.m_reason==CardMoveReason::S_REASON_PREVIEW)
			result.append(Sanguosha->translate("preview"));
	} else if((move.reason.m_reason&CardMoveReason::S_MASK_BASIC_REASON)==CardMoveReason::S_REASON_PUT){
		if(move.reason.m_reason==CardMoveReason::S_REASON_PUT){
			result.append(Sanguosha->translate("put"));
			if(move.to_place==Player::DiscardPile)
				result.append(Sanguosha->translate("discardPile"));
			else if(move.to_place==Player::DrawPile)
				result.append(Sanguosha->translate("drawPileTop"));
		} else if(move.reason.m_reason==CardMoveReason::S_REASON_NATURAL_ENTER){
			result.append(Sanguosha->translate("enter"));
			if(move.to_place==Player::DiscardPile)
				result.append(Sanguosha->translate("discardPile"));
			else if(move.to_place==Player::DrawPile)
				result.append(Sanguosha->translate("drawPileTop"));
		} else if(move.reason.m_reason==CardMoveReason::S_REASON_JUDGEDONE){
			result.append(Sanguosha->translate("judgedone"));
		} else if(move.reason.m_reason==CardMoveReason::S_REASON_REMOVE_FROM_PILE){
			result.append(Sanguosha->translate("backinto"));
		} else if(move.reason.m_reason==CardMoveReason::S_REASON_PUT_END){
			result.append(Sanguosha->translate("put"));
			result.append(Sanguosha->translate("drawPileEnd"));
		} else if(move.reason.m_reason==CardMoveReason::S_REASON_SHUFFLE){
			result.append(Sanguosha->translate("shuffle"));
			result.append(Sanguosha->translate("drawPile"));
		}
	}
	return result;
}

void RoomScene::keepLoseCardLog(const CardsMoveStruct&move)
{
	if(move.from_place==Player::DrawPile){
		if(move.to_place==Player::PlaceHand){
			for (int i = 0;i < move.card_ids.length();i++){
				Sanguosha->playSystemAudioEffect(QString("draw%1").arg(UiRng::bounded(2)+1));
				if(i>1) break;
			}
		}else
			Sanguosha->playSystemAudioEffect("judge");
	}else if(move.from_place==Player::PlaceEquip)
		log_box->appendLog("#Uninstall",move.from_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
}

void RoomScene::keepGetCardLog(const CardsMoveStruct&move)
{
	// Give moves name the giver without changing card visibility or move order.
	const bool isGive = move.reason.m_reason==CardMoveReason::S_REASON_GIVE
		&&move.from&&move.from!=move.to;
	if(move.to_place==Player::PlaceHand){
		if(move.from_place==Player::DrawPile){
			/*if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID))
				log_box->appendLog("#DrawNCards",move.to_player_name,QStringList()<<move.to_player_name,"",QString::number(move.card_ids.length()));
			else*/
				log_box->appendLog("$DrawCards",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()));
		}else if(move.from_place==Player::DiscardPile)
			log_box->appendLog("$RecycleCard",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
		else if(move.from_place==Player::PlaceSpecial){//&&move.reason.m_reason==CardMoveReason::S_REASON_EXCHANGE_FROM_PILE
			//if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID))
				log_box->appendLog("#GotNCardFromPile",move.to_player_name,QStringList()<<move.from_player_name,ListI2S(move.card_ids).join("+"),move.from_pile_name,QString::number(move.card_ids.length()));
			//else log_box->appendLog("$GotCardFromPile",move.to_player_name,QStringList()<<move.from_player_name,ListI2S(move.card_ids).join("+"),move.from_pile_name);
		}else if(move.from_place==Player::PlaceTable||move.from_place==Player::PlaceJudge){
			if(move.reason.m_reason!=CardMoveReason::S_REASON_PREVIEW&&!move.card_ids.contains(Card::S_UNKNOWN_CARD_ID)){
				if(move.reason.m_reason==CardMoveReason::S_REASON_EXCLUSIVE)
					log_box->appendLog("$TakeAG",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
				else log_box->appendLog("$GotCardBack",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
			}
		}else if(move.from){
			if(move.from==move.to&&move.from_place==Player::PlaceEquip){
				log_box->appendLog("$GotCardBack",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
			}else{
				if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID))
					log_box->appendLog(isGive?"#GiveNCards":"#MoveNCards",move.from_player_name,QStringList()<<move.to_player_name,"",QString::number(move.card_ids.length()));
				else log_box->appendLog(isGive?"$GiveCards":"$MoveCard",move.from_player_name,QStringList()<<move.to_player_name,ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()));
			}
		}
	}else if(move.to_place==Player::PlaceSpecial){
		if(!move.to_pile_name.startsWith('#')){// private pile
			if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID)) log_box->appendLog("#RemoveFromGame",move.to_player_name,QStringList(),"",move.to_pile_name,QString::number(move.card_ids.length()));
			else log_box->appendLog("$AddToPile",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"),move.to_pile_name);
		}
	}else if(move.from){
		if(move.to_place==Player::PlaceDelayedTrick){
			QString type = "$LightningMove";// both src and dest are player
			if(move.from_place!=Player::PlaceDelayedTrick&&move.reason.m_reason!=CardMoveReason::S_REASON_TRANSFER)
				type = "$PasteCard";
			if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID)) type = "#LightningMove";
			log_box->appendLog(type,move.from_player_name,QStringList()<<move.to_player_name,ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()));
		}else if(move.to_place==Player::DrawPile){
			if(move.reason.m_reason==CardMoveReason::S_REASON_PUT&&move.reason.m_skillName=="luck_card") return;
			QString type = "$PutCard";
			if(move.reason.m_reason==CardMoveReason::S_REASON_SHUFFLE)
				type = "$ShuffleCard";
			else if(move.reason.m_reason==CardMoveReason::S_REASON_PUT_END)
				type = "$PutCardEnd";
			log_box->appendLog(type,move.from_player_name,QStringList(),ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()));
		}
	}
	if(move.to_place==Player::PlaceEquip){
		if(move.from&&move.from!=move.to){
			if(move.card_ids.contains(Card::S_UNKNOWN_CARD_ID)) log_box->appendLog(isGive?"#GiveNCards":"#MoveNCards",move.from_player_name,QStringList()<<move.to_player_name,"",QString::number(move.card_ids.length()));
			else log_box->appendLog(isGive?"$GiveCards":"$MoveCard",move.from_player_name,QStringList()<<move.to_player_name,ListI2S(move.card_ids).join("+"),QString::number(move.card_ids.length()));
		}
		log_box->appendLog("#Install",move.to_player_name,QStringList(),ListI2S(move.card_ids).join("+"));
	}
	if(move.reason.m_reason==CardMoveReason::S_REASON_TURNOVER)
		log_box->appendLog("$TurnOver",move.reason.m_playerId,QStringList(),ListI2S(move.card_ids).join("+"));
}

bool RoomScene::isPrimarySkill(const Skill *skill) const
{
    const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
    if (!skill || !activePlayer) return true;
    
    return activePlayer->inHeadSkills(skill->objectName());
}

void RoomScene::addSkillButton(const Skill*skill)
{
	if (!skill) return;
	addSkillButton(skill->objectName());
}

void RoomScene::addSkillButton(const QString &skillInstanceName)
{
	QString baseName = SkillInstanceUtils::baseName(skillInstanceName);
	const Skill *skill = Sanguosha->getSkill(baseName);
	if(!skill || skill->isHideSkill()) return;
	if (!isSkillButtonVisible(skill, getCurrentOperationPlayer(dashboard))) return;
	foreach(QSanSkillButton*button,m_skillButtons) {
		if(button->objectName() == skillInstanceName) {
			const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
			button->setSkillValid(activePlayer == nullptr
				|| activePlayer->uiState().skillValidity.value(skillInstanceName, true).toBool());
			const bool canPreshow = ServerInfo.EnableHegemony && activePlayer != nullptr
				&& activePlayer == Self
				&& activePlayer->canPreshowSkill(skillInstanceName);
			button->setPreshowEnabled(skillInstanceName, canPreshow,
				activePlayer != nullptr && activePlayer->hasPreshowedSkill(skillInstanceName));
			if (canPreshow) {
				const QString status = activePlayer->hasPreshowedSkill(skillInstanceName)
					? tr("Pre-shown. Click to cancel.")
					: tr("Click to pre-show this skill.");
				QString ignoredBaseName;
				const int instanceId = SkillInstanceUtils::parseName(skillInstanceName, ignoredBaseName);
				button->setToolTip(buildOracleTooltip(skill->getOracleText(activePlayer),
					skill->getDescription(activePlayer, instanceId)) + QLatin1String("\n") + status);
			} else if (skill != nullptr) {
				QString ignoredBaseName;
				const int instanceId = SkillInstanceUtils::parseName(skillInstanceName, ignoredBaseName);
				button->setToolTip(buildOracleTooltip(skill->getOracleText(activePlayer),
					skill->getDescription(activePlayer, instanceId)));
			}
			if (activePlayer != nullptr) {
				foreach (const Card *equip, activePlayer->getEquips()) {
					if (equip != nullptr && equip->objectName() == baseName) {
						dashboard->addSkillButton(baseName);
						break;
					}
				}
			}
			return;
		}
	}
	
	bool isPrimary = isPrimarySkill(skill);
	QString parsedName;
	int instanceId = SkillInstanceUtils::parseName(skillInstanceName, parsedName);
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (activePlayer && instanceId > 0) {
		const SkillInstance *instance = activePlayer->findSkillInstance(baseName, instanceId);
		if (instance && instance->bindHead == 2)
			isPrimary = false;
	}
	qDebug() << "RoomScene::addSkillButton - skill:" << skillInstanceName << "isPrimary:" << isPrimary;
	QString dashboardSkillName = skillInstanceName;
	if (activePlayer) {
		foreach (const Card *equip, activePlayer->getEquips()) {
			if (equip != nullptr && equip->objectName() == baseName) {
				dashboardSkillName = baseName;
				break;
			}
		}
	}
	QSanSkillButton*btn = dashboard->addSkillButton(dashboardSkillName, isPrimary);
	qDebug() << "RoomScene::addSkillButton - btn created:" << (btn != nullptr);
	if(!btn||m_skillButtons.contains(btn)) return;
	connect(btn, SIGNAL(destroyed(QObject*)), this, SLOT(onSkillButtonDestroyed(QObject*)));
	if(!m_replay->isPlayingBack()){
		if(btn->getViewAsSkill()){
			connect(btn,SIGNAL(skill_activated()),dashboard,SLOT(skillButtonActivated()));
			connect(btn,SIGNAL(skill_activated()),this,SLOT(onSkillActivated()));
			connect(btn,SIGNAL(skill_deactivated()),dashboard,SLOT(skillButtonDeactivated()));
			connect(btn,SIGNAL(skill_deactivated()),this,SLOT(onSkillDeactivated()));
		}

		QDialog*dialog = dialogForSkill(skill, main_window);
		if(dialog){
			wireSkillDialog(btn, dialog);
		} else if (skill->inherits("AnytimeSkill")) {
			connect(btn, SIGNAL(skill_activated()), this, SLOT(onAnytimeSkillActivated()));
			connect(ClientInstance, SIGNAL(anytime_skill_done(QString)), this, SLOT(onAnytimeSkillDone(QString)), Qt::UniqueConnection);
		}
	}
	btn->setToolTip(buildOracleTooltip(skill->getOracleText(activePlayer),
									 skill->getDescription(activePlayer, instanceId)));
	const bool canPreshow = ServerInfo.EnableHegemony && activePlayer != nullptr
		&& activePlayer == Self
		&& activePlayer->canPreshowSkill(skillInstanceName);
	btn->setPreshowEnabled(skillInstanceName, canPreshow,
		activePlayer != nullptr && activePlayer->hasPreshowedSkill(skillInstanceName));
	btn->setSkillValid(activePlayer == nullptr
		|| activePlayer->uiState().skillValidity.value(skillInstanceName, true).toBool());
	if (canPreshow) {
		btn->setToolTip(btn->toolTip() + QLatin1String("\n")
			+ (activePlayer->hasPreshowedSkill(skillInstanceName)
				? tr("Pre-shown. Click to cancel.")
				: tr("Click to pre-show this skill.")));
	}
	connect(btn, &QSanSkillButton::skill_preshow_toggled, ClientInstance,
		&Client::requestSkillPreshow);
	m_skillButtons << btn;
	refreshSkillInstanceButtonLabels(baseName);
}

void RoomScene::refreshSkillInstanceButtonLabels(const QString &baseName)
{
	QList<QSanSkillButton *> matching;
	foreach (QSanSkillButton *button, m_skillButtons) {
		if (button && SkillInstanceUtils::baseName(button->objectName()) == baseName)
			matching << button;
	}
	bool showId = matching.length() > 1;
	foreach (QSanSkillButton *button, matching) {
		QString name;
		int instanceId = SkillInstanceUtils::parseName(button->objectName(), name);
		QString display = Sanguosha->translate(baseName);
		if (showId && instanceId > 0)
			display += " #" + QString::number(instanceId);
		button->setDisplayName(display);
	}
}

bool RoomScene::shouldUseDashboardDialogPresenter(QDialog *dialog) const
{
#if !defined(QSAN_XP_LEGACY)
	if (qobject_cast<GuhuoDialog *>(dialog) || qobject_cast<TiansuanDialog *>(dialog)) return true;
#endif
	return qobject_cast<JuguanDialog *>(dialog) != nullptr;
}

void RoomScene::wireSkillDialog(QSanSkillButton *button, QDialog *dialog)
{
	if (button == nullptr || dialog == nullptr)
		return;
	// Reuse the existing resolver result, including legacy getDialog-only skills; do not instantiate dialogs to classify actions.

	button->setProperty("gamePresentationNeedsDialog", true);

	if (dialog->parent() != main_window)
		dialog->setParent(main_window, Qt::Dialog);

	disconnect(button, SIGNAL(skill_activated()), dialog, SLOT(popup()));
	disconnect(button, SIGNAL(skill_deactivated()), dialog, SLOT(reject()));
	disconnect(button, SIGNAL(skill_activated()), this, SLOT(onSkillActivated()));
	disconnect(button, SIGNAL(skill_activated()), this, SLOT(onPresentedDialogSkillActivated()));
	disconnect(dialog, SIGNAL(onButtonClick()), this, SLOT(onSkillActivated()));
	disconnect(dialog, SIGNAL(onButtonClick()), dashboard, SLOT(selectAll()));

	if (shouldUseDashboardDialogPresenter(dialog)) {
		connect(button, SIGNAL(skill_activated()), this, SLOT(onPresentedDialogSkillActivated()), Qt::UniqueConnection);
		return;
	}

	connect(button, SIGNAL(skill_activated()), dialog, SLOT(popup()), Qt::UniqueConnection);
	connect(button, SIGNAL(skill_deactivated()), dialog, SLOT(reject()), Qt::UniqueConnection);
	connect(dialog, SIGNAL(onButtonClick()), this, SLOT(onSkillActivated()), Qt::UniqueConnection);
	if (dialog->objectName() == "qice")
		connect(dialog, SIGNAL(onButtonClick()), dashboard, SLOT(selectAll()), Qt::UniqueConnection);
}

void RoomScene::presentSkillDialog(QSanSkillButton *button, QDialog *dialog)
{
	if (button == nullptr || dialog == nullptr)
		return;

	clearPresentedDialogSkill(false);

	const ViewAsSkill *skill = button->getViewAsSkill();
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	QString sourceSkill;
	int instanceId = SkillInstanceUtils::parseName(button->objectName(), sourceSkill);
	if (skill && activePlayer) {
		const int scopedId = activePlayer->getMark(ViewAsSkillV2::borrowedActivationMarkName(skill->objectName()));
		if (scopedId > 0) instanceId = scopedId;
	}
	const SkillInstanceRef activationRef = skill && activePlayer
		? SkillInstanceRef(activePlayer->objectName(), SkillInstanceKey(skill->objectName(), instanceId))
		: SkillInstanceRef();
	QStringList optionNames, enabledOptions;
	QMap<QString, QString> tooltips;
	bool activateDirectly = false;

	if (GuhuoDialog *guhuoDialog = qobject_cast<GuhuoDialog *>(dialog)) {
		guhuoDialog->prepareOptions(activationRef);
		if (!guhuoDialog->shouldPopup())
			activateDirectly = true;
		else
			collectDialogPresenterOptions(guhuoDialog, optionNames, enabledOptions, tooltips);
	} else if (JuguanDialog *juguanDialog = qobject_cast<JuguanDialog *>(dialog)) {
		juguanDialog->prepareOptions(activationRef);
		if (!juguanDialog->shouldPopup())
			activateDirectly = true;
		else
			collectDialogPresenterOptions(juguanDialog, optionNames, enabledOptions, tooltips);
	} else if (TiansuanDialog *tiansuanDialog = qobject_cast<TiansuanDialog *>(dialog)) {
		tiansuanDialog->prepareOptions(activationRef);
		optionNames = tiansuanDialog->getOptionNames();
		foreach (const QString &option, optionNames) {
			if (tiansuanDialog->isButtonEnabled(option)) enabledOptions << option;
			tooltips.insert(option, Sanguosha->translate(option));
		}
	} else {
		return;
	}

	if (activateDirectly || (enabledOptions.isEmpty() && !qobject_cast<TiansuanDialog *>(dialog))) {
		activateSkill(skill);
		return;
	}

	m_presentedDialogSkillButton = button;
	m_presentedDialog = dialog;
	m_presentedDialogRequest = ClientInstance->interactionCore()->activeRequestId();
	if (!optionNames.isEmpty())
		dashboard->showDialogOptions(dialog->objectName(), optionNames, enabledOptions, tooltips,
			qobject_cast<TiansuanDialog *>(dialog) != nullptr);
	ok_button->setEnabled(false);
	cancel_button->setEnabled(true);
}

void RoomScene::clearPresentedDialogSkill(bool resetButtonState)
{
    emit presentationDraftChanged();
	if (dashboard->isShowingDialogOptions())
		dashboard->hideDialogOptions();

	if (resetButtonState && m_presentedDialogSkillButton != nullptr && m_presentedDialogSkillButton->isDown())
		m_presentedDialogSkillButton->setState(QSanButton::S_STATE_UP);

	m_presentedDialogSkillButton = nullptr;
	m_presentedDialog = nullptr;
	m_presentedDialogRequest = 0;
}

void RoomScene::activateSkill(const ViewAsSkill *skill, int instanceId)
{
    emit presentationDraftChanged();
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (!skill)
		return;

	dashboard->startPending(skill, instanceId);
	cancel_button->setEnabled(true);

	QString prompt = skill->objectName() + "-click";
	if (Sanguosha->translate(prompt) != prompt) {
		prompt_box->disappear();
		prompt_box_widget->setHtml(Sanguosha->translate(prompt));
		showPromptBox();
	}

	const Card *card = dashboard->pendingCard();
	if (card && activePlayer != nullptr && card->targetFixedFor(activePlayer) && card->isAvailable(activePlayer)) {
		if (!skill->inherits("ZeroCardViewAsSkill")) {
			foreach (const Card *c, activePlayer->getKnownCards()) {
				if (skill->viewFilter(QList<const Card *>(), c))
					return;
			}
			foreach (const Card *c, activePlayer->getEquips()) {
				if (skill->viewFilter(QList<const Card *>(), c))
					return;
			}
			foreach (const QString &name, dashboard->getPileExpanded()) {
				foreach (int id, activePlayer->getPile(name)) {
					if (skill->viewFilter(QList<const Card *>(), Sanguosha->getCard(id)))
						return;
				}
			}
		}
		useSelectedCard();
	} else if (skill->inherits("OneCardViewAsSkill") && Config.EnableIntellectualSelection && !dialogForSkill(skill))
		dashboard->selectOnlyCard(ClientInstance->getStatus() == Client::Playing);
}

bool RoomScene::applyPresentedDialogOption(const QString &optionName)
{
	if (!isPresentedDialogOptionEnabled(optionName))
		return false;

	if (GuhuoDialog *guhuoDialog = qobject_cast<GuhuoDialog *>(m_presentedDialog))
		return guhuoDialog->applyOption(optionName);
	if (JuguanDialog *juguanDialog = qobject_cast<JuguanDialog *>(m_presentedDialog))
		return juguanDialog->applyOption(optionName);
	if (TiansuanDialog *tiansuanDialog = qobject_cast<TiansuanDialog *>(m_presentedDialog))
		return tiansuanDialog->applyOption(optionName);
	return false;
}

bool RoomScene::isPresentedDialogOptionEnabled(const QString &optionName) const
{
	if (optionName.isEmpty() || !m_presentedDialog) return false;
	const ClientCore *core = ClientInstance->interactionCore();
	if (!core->hasActiveRequest() || core->activeRequestId() != m_presentedDialogRequest) return false;
	if (core->activeRequest().deadlineMs > 0 && core->now() >= core->activeRequest().deadlineMs) return false;
	if (auto *dialog = qobject_cast<GuhuoDialog *>(m_presentedDialog)) return dialog->isButtonEnabled(optionName);
	if (auto *dialog = qobject_cast<JuguanDialog *>(m_presentedDialog)) return dialog->isButtonEnabled(optionName);
	if (auto *dialog = qobject_cast<TiansuanDialog *>(m_presentedDialog)) return dialog->isButtonEnabled(optionName);
	return false;
}

void RoomScene::acquireSkill(const ClientPlayer *player, const QString &skill_name)
{
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (player == nullptr || activePlayer == nullptr || player != activePlayer)
		return;
	/*log_box->appendLog("#AcquireSkill", player->objectName(), QStringList(), "", skill_name);*/
	addSkillButton(skill_name);
}

void RoomScene::updateSkillButtons(bool isPrepare)
{
    dashboard->updateMarkCards();
    emit presentationDraftChanged();
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	QStringList desired_skill_names;
	QStringList equip_view_as_skills;
	if(activePlayer != nullptr && isPrepare){
		QList<const Skill *> skillList;
		if(activePlayer->getGeneral())
			skillList << activePlayer->getGeneral()->getVisibleSkillList();
		if(activePlayer->getGeneral2())
			skillList << activePlayer->getGeneral2()->getVisibleSkillList();
		foreach (const Skill *skill, skillList) {
			if (skill && !skill->isHideSkill() && !desired_skill_names.contains(skill->objectName()))
				desired_skill_names << skill->objectName();
		}
	} else if(activePlayer != nullptr) {
		foreach (const QString &instanceName, activePlayer->getSkillNames()) {
			QString baseName;
			int instanceId = SkillInstanceUtils::parseName(instanceName, baseName);
			const Skill *skill = Sanguosha->getSkill(baseName);
			const SkillInstance *instance = activePlayer->findSkillInstance(baseName, instanceId);
			if (!skill || !instance || !instance->visible || !isSkillButtonVisible(skill, activePlayer) || skill->isHideSkill()) continue;
			if (skill->isLordSkill() && !activePlayer->hasLordSkill(skill, true)) continue;
			desired_skill_names << instanceName;
		}
	}
	if (activePlayer != nullptr) {
		foreach (const Card *equip, activePlayer->getEquips()) {
			if (equip == nullptr)
				continue;
			const Skill *skill = Sanguosha->getSkill(equip->objectName());
			if (skill == nullptr)
				continue;
			if (ViewAsSkill::parseViewAsSkill(skill) == nullptr)
				continue;
			equip_view_as_skills << skill->objectName();
			if (!desired_skill_names.contains(skill->objectName())) {
				desired_skill_names << skill->objectName();
			}
		}
	}

	QList<QSanSkillButton*> existing_buttons = m_skillButtons;
	foreach(QSanSkillButton*button, existing_buttons){
		if (button == nullptr) continue;
		QString skillName = button->objectName();
		if (skillName.isEmpty()) continue;
		bool keepButton = activePlayer != nullptr && desired_skill_names.contains(skillName);
		if (keepButton && !equip_view_as_skills.contains(skillName)) {
			const Skill *buttonSkill = button->getSkill();
			bool isDockButton = dashboard->isPrimarySkillButton(button) || dashboard->isSecondarySkillButton(button);
			bool shouldBePrimary = isPrimarySkill(buttonSkill);
			QString baseName;
			int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
			const SkillInstance *instance = activePlayer->findSkillInstance(baseName, instanceId);
			if (instance && instance->bindHead == 2)
				shouldBePrimary = false;
			if (buttonSkill == nullptr || buttonSkill->isHideSkill()
				|| (isDockButton && dashboard->isPrimarySkillButton(button) != shouldBePrimary))
				keepButton = false;
		}
		if (keepButton)
			button->setEnabled(false);
		else
			detachSkill(skillName);
	}

	foreach (const QString &instanceName, desired_skill_names)
		addSkillButton(instanceName);
}

void RoomScene::useSelectedCard()
{
	switch (ClientInstance->getStatus()&Client::ClientStatusBasicMask){
	case Client::Playing: {
		const Card*card = dashboard->getSelected();
		if(card) useCard(card);
		break;
	}
	case Client::Responding:
	case Client::AskForShowOrPindian: {
		const Card*card = dashboard->getSelected();
		if(card){
			prompt_box->disappear();
			ClientInstance->onPlayerResponseCard(card,selected_targets);
		}
		dashboard->unselectAll();
		break;
	}
	case Client::Discarding:
	case Client::Exchanging: {
		const Card*card = dashboard->pendingCard();
		if(card){
			dashboard->stopPending();
			prompt_box->disappear();
			ClientInstance->onPlayerDiscardCards(card);
		}
		break;
	}
	case Client::NotActive: {
		QMessageBox::warning(main_window,tr("Warning"),
			tr("The OK button should be disabled when client is not active!"));
		return;
	}
	case Client::AskForAG: {
		prompt_box->disappear();
		ClientInstance->onPlayerChooseAG(-1);
		return;
	}
	case Client::ExecDialog: {
		QMessageBox::warning(main_window,tr("Warning"),
			tr("The OK button should be disabled when client is in executing dialog"));
		return;
	}
	case Client::AskForSkillInvoke: {
		prompt_box->disappear();
		dashboard->highlightEquip(ClientInstance->getSkillNameToInvoke(),false);
		ClientInstance->onPlayerInvokeSkill(true);
		break;
	}
	case Client::AskForPlayerChoose: {
		prompt_box->disappear();
		ClientInstance->onPlayerChoosePlayer(selected_targets);
		break;
	}
	case Client::AskForYiji: {
		const Card*card = dashboard->pendingCard();
		if(card && !selected_targets.isEmpty()){
			const Player* target = selected_targets.first();
			dashboard->stopPending();
			prompt_box->disappear();
			ClientInstance->onPlayerReplyYiji(card, target);
		}
		break;
	}
	case Client::AskForGuanxing: {
		m_guanxingBox->reply();
		break;
	}
	case Client::AskForGongxin: {
		card_container->submitGongxin(card_container->selectedGongxinCard());
		break;
	}
	case Client::AskForTriggerOrder: {
		m_chooseTriggerOrderBox->reply();
		break;
	}
	}

	if(dashboard->currentSkill())
		dashboard->stopPending();
	else{
		const Player *activePlayer = getCurrentOperationPlayer(dashboard);
		if (activePlayer == nullptr)
			return;
		foreach (const QString&pile,activePlayer->getHandPileNames())
			dashboard->retractPileCards(pile);
	}
}

void RoomScene::onEnabledChange()
{
    emit presentationDraftChanged();
	QGraphicsItem*photo = qobject_cast<QGraphicsItem*>(sender());
	if(!photo) return;
	if(photo->isEnabled())
		animations->effectOut(photo);
	else
		animations->sendBack(photo);
}

void RoomScene::useCard(const Card*card)
{
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
	if(activePlayer != nullptr && (card->targetFixedFor(activePlayer)||card->targetsFeasibleFor(selected_targets,activePlayer)))
		ClientInstance->onPlayerResponseCard(card,selected_targets);
	enableTargets(nullptr);
}

void RoomScene::callViewAsSkill()
{
	const Card*card = dashboard->pendingCard();
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
	if(card && activePlayer != nullptr && card->isAvailable(activePlayer)){
		// use card
		dashboard->stopPending();
		useCard(card);
	}
}

void RoomScene::cancelViewAsSkill()
{
	dashboard->stopPending();
	Client::Status status = ClientInstance->getStatus();
	updateStatus(status,status);
}

void RoomScene::selectTarget(int order,bool multiple)
{
	if(!multiple) unselectAllTargets();

	QGraphicsItem*to_select = nullptr;
	if(order==0)
		to_select = dashboard;
	else if(order > 0&&order <= photos.length())
		to_select = photos.at(order-1);

	if(!to_select) return;
	if(!(to_select->isSelected()
		|| (!to_select->isSelected()&&(to_select->flags()&QGraphicsItem::ItemIsSelectable))))
		return;

	to_select->setSelected(!to_select->isSelected());
}

void RoomScene::selectNextTarget(bool multiple)
{
	if(!multiple)
		unselectAllTargets();

	QList<QGraphicsItem*> targets;
	foreach (Photo*photo,photos){
		if(photo->flags()&QGraphicsItem::ItemIsSelectable)
			targets << photo;
	}

	if(dashboard->flags()&QGraphicsItem::ItemIsSelectable)
		targets << dashboard;

	for (int i = 0;i < targets.length();i++){
		if(targets.at(i)->isSelected()){
			for (int j = i+1;j < targets.length();j++){
				if(!targets.at(j)->isSelected()){
					targets.at(j)->setSelected(true);
					return;
				}
			}
		}
	}

	foreach (QGraphicsItem*target,targets){
		if(!target->isSelected()){
			target->setSelected(true);
			break;
		}
	}
}

void RoomScene::unselectAllTargets(const QGraphicsItem*except)
{
	if(dashboard!=except) dashboard->setSelected(false);

	foreach (Photo*photo,photos){
		if(photo!=except&&photo->isSelected())
			photo->setSelected(false);
	}
}

void RoomScene::doTimeout()
{
	switch (ClientInstance->getStatus()&Client::ClientStatusBasicMask){
	case Client::Playing: {
		discard_button->click();
		break;
	}
	case Client::Responding:
	case Client::ExecDialog:
	case Client::AskForShowOrPindian: {
		doCancelButton();
		break;
	}
	case Client::Discarding:
	case Client::Exchanging: {
		const ClientCore *core = ClientInstance->interactionCore();
		const InteractionType type = (ClientInstance->getStatus() & Client::ClientStatusBasicMask) == Client::Exchanging
			? InteractionType::ExchangeCard : InteractionType::DiscardCard;
		// Mandatory requests use the server's existing timeout selection. Preserve
		// the local draft until the server advances instead of submitting an illegal Cancel.
		if (core != nullptr && core->hasActiveRequest(type) && !core->activeRequest().cancelable)
			break;
		doCancelButton();
		break;
	}
	case Client::AskForPlayerChoose: {
		ClientInstance->onPlayerChoosePlayer(QList<const Player*>());
		dashboard->stopPending();
		prompt_box->disappear();
		break;
	}
	case Client::AskForAG: {
		prompt_box->disappear();
		int card_id = card_container->getFirstEnabled();
		ClientInstance->onPlayerChooseAG(card_id);
		break;
	}
	case Client::AskForSkillInvoke: {
		cancel_button->click();
		break;
	}
	case Client::AskForYiji: {
		if(cancel_button->isEnabled())
			cancel_button->click();
		else
			doCancelButton();
		break;
	}
	case Client::AskForGongxin: {
		// A selection draft does not authorize submission on timeout.
		card_container->submitGongxin();
		break;
	}
	case Client::AskForGuanxing: {
		ok_button->click();
		break;
	}
	case Client::AskForGeneralTaken: {
		break;
	}
	case Client::AskForArrangement: {
		if(m_kofArrange)
			m_kofArrange->autoCompleteArrangement();
	}
	default:
		break;
	}
}

void RoomScene::showPromptBox()
{
	bringToFront(prompt_box);
	prompt_box->appear();
}

void RoomScene::closeAllDialogs()
{
	dashboard->skillButtonDeactivated();
	dashboard->stopPending();
	dashboard->unselectAll();
	if (m_choiceDialog != nullptr && m_choiceDialog->isVisible())
		m_choiceDialog->reject();
	foreach (QDialog *dialog, main_window->findChildren<QDialog *>()) {
		if (dialog == nullptr || dialog == m_choiceDialog)
			continue;
		if (dialog->isVisible())
			dialog->reject();
	}
}

void RoomScene::switchControlContext(const QString &target_name)
{
	ClientPlayer *target = ClientInstance->getPlayer(target_name);
	if (target == nullptr)
		target = Self;
	setEngineSelf(target);

	ClientPlayer *previous = const_cast<ClientPlayer *>(dashboard->getPlayer());
	ClientPlayer *previousController = getControlRootPlayer(previous);
	closeAllDialogs();

	if (previous != nullptr && previous != Self) {
		disconnect(previous, SIGNAL(owner_changed(bool)), this, SLOT(showOwnerButtons(bool)));
		disconnect(previous, SIGNAL(state_changed()), this, SLOT(updateTrustButton()));
	}
	if (previousController != nullptr && previousController != previous)
		disconnect(previousController, SIGNAL(state_changed()), this, SLOT(updateTrustButton()));
	connect(Self, SIGNAL(owner_changed(bool)), this, SLOT(showOwnerButtons(bool)), Qt::UniqueConnection);
	connect(Self, SIGNAL(state_changed()), this, SLOT(updateTrustButton()), Qt::UniqueConnection);
	ClientPlayer *controller = getControlRootPlayer(target);
	if (controller != nullptr && controller != Self)
		connect(controller, SIGNAL(state_changed()), this, SLOT(updateTrustButton()), Qt::UniqueConnection);

	if (previous != nullptr && previous != target) {
		for (int i = 0; i < photos.length(); i++) {
			if (photos[i]->getPlayer() != target)
				continue;
			photos[i]->setPlayer(previous);
			item2player.insert(photos[i], previous);
			photos[i]->repaintAll(true);
			break;
		}
	}

	name2photo.clear();
	for (int i = 0; i < photos.length(); i++) {
		const ClientPlayer *photoPlayer = photos[i]->getPlayer();
		if (photoPlayer != nullptr)
			name2photo[photoPlayer->objectName()] = photos[i];
	}

	dashboard->bindPlayer(target);
	item2player.insert(dashboard, target);
	dashboard->repaintAll(true);
	dashboard->controlNullificationButton(ClientInstance->m_noNullificationTrickName != ".");

	while (!m_skillButtons.isEmpty())
		detachSkill(m_skillButtons.first()->objectName());
	updateSkillButtons();
	updateTrustButton();
	showOwnerButtons(Self->isOwner());

	QList<Photo *> reordered;
	int seenSelf = -1;
	foreach (const ClientPlayer *cp, ClientInstance->getPlayers()) {
		if (cp == Self) seenSelf = 0;
		else if (seenSelf == 0) {
			for (int i = 0; i < photos.length(); i++) {
				if (photos[i]->getPlayer() == cp)
					reordered << photos[i];
			}
		}
	}
	foreach (const ClientPlayer *cp, ClientInstance->getPlayers()) {
		if (cp == Self) break;
		for (int i = 0; i < photos.length(); i++) {
			if (photos[i]->getPlayer() == cp)
				reordered << photos[i];
		}
	}
	photos = reordered;
	updateTable();

	Client::Status status = ClientInstance->getStatus();
	// Login and reconnect can switch focus before Engine has a registered room.
	const QString pattern = ClientInstance->getRoomState()->getCurrentCardUsePattern();
	CardUseStruct::CardUseReason reason = CardUseStruct::CARD_USE_REASON_UNKNOWN;
	ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (status == Client::Playing) {
		reason = CardUseStruct::CARD_USE_REASON_PLAY;
		dashboard->enableCards();
	} else if ((status & Client::ClientStatusBasicMask) == Client::Responding) {
		if (status == Client::RespondingUse)
			reason = CardUseStruct::CARD_USE_REASON_RESPONSE_USE;
		else {
			static const QRegularExpression rx(
				QStringLiteral("^@@?([_A-Za-z]+)(\\d+)?!?$"),
				QRegularExpression::UseUnicodePropertiesOption);
			if (rx.match(pattern).hasMatch() || status == Client::Responding)
				reason = CardUseStruct::CARD_USE_REASON_RESPONSE;
		}
	}

	foreach (QSanSkillButton *button, m_skillButtons) {
		button->setSkillValid(activePlayer == nullptr
			|| activePlayer->uiState().skillValidity.value(button->objectName(), true).toBool());
		const ViewAsSkill *vsSkill = button->getViewAsSkill();
		if (vsSkill != nullptr) {
			button->setEnabled(isSkillButtonAvailable(button, activePlayer, reason, pattern));
		} else {
			button->setEnabled(activePlayer != nullptr
				&& button->getSkill()->getFrequency(activePlayer) == Skill::Wake
				&& activePlayer->getMark(button->objectName()) > 0);
		}
	}
}

void RoomScene::updateStatus(Client::Status oldStatus,Client::Status newStatus)
{
    for (Photo *photo : photos) photo->setTargetTip(QString());
	ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	ClientCore *interactionCore = ClientInstance->interactionCore();
	const InteractionRequest *activeRequest = interactionCore != nullptr
		&& interactionCore->hasActiveRequest() ? &interactionCore->activeRequest() : nullptr;
	QString requestOnsoleTarget = currentOnsoleTarget();
	if(requestOnsoleTarget != onsole_target){
		onsole_target = requestOnsoleTarget;
		if(onsole_target.isEmpty())
			exitOnsoleContext();
		else
			enterOnsoleContext(onsole_target);
	}

	dashboard->updateTransferButtons();

	// Keep request-only selectors for the named V2 activation, then remove them.

	if (activePlayer) {
		for (const SkillInstance &instance : activePlayer->getSkillInstances()) {
			const Skill *skill = Sanguosha->getSkill(instance.skillName);
			if (!skill || !instance.visible
				|| !skill->property("VisibilityResponsePattern").isValid()) continue;
			const QString name = SkillInstanceUtils::formatName(instance.skillName, instance.instanceID);
			if (isSkillButtonVisible(skill, activePlayer)) addSkillButton(name);
			else detachSkill(name);
		}
	}

	// General selection may refresh skill buttons before GAME_START registers a thread-local Engine room; request state belongs to Client.

	const QString skillPattern = ClientInstance->getRoomState()->getCurrentCardUsePattern();
	foreach (QSanSkillButton*button,m_skillButtons){
		button->setSkillValid(activePlayer == nullptr
			|| activePlayer->uiState().skillValidity.value(button->objectName(), true).toBool());
		const ViewAsSkill*vsSkill = button->getViewAsSkill();
		if(vsSkill){
			const QString &pattern = skillPattern;
			CardUseStruct::CardUseReason reason = CardUseStruct::CARD_USE_REASON_UNKNOWN;
			if(newStatus==Client::Playing){
				reason = CardUseStruct::CARD_USE_REASON_PLAY;
				QDialog*dialog = dialogForSkill(button->getSkill(), main_window);
				if(dialog)
					wireSkillDialog(button, dialog);
			} else if((newStatus&Client::ClientStatusBasicMask)==Client::Responding){
				if(newStatus==Client::RespondingUse)
					reason = CardUseStruct::CARD_USE_REASON_RESPONSE_USE;
				else{
					static const QRegularExpression rx(
						QStringLiteral("^@@?([_A-Za-z]+)(\\d+)?!?$"),
						QRegularExpression::UseUnicodePropertiesOption);
					if(rx.match(pattern).hasMatch()||newStatus==Client::Responding)
						reason = CardUseStruct::CARD_USE_REASON_RESPONSE;
				}
			}
			button->setEnabled(isSkillButtonAvailable(button, activePlayer, reason, pattern));
		} else
			button->setEnabled(activePlayer != nullptr
				&& button->getSkill()->getFrequency(activePlayer)==Skill::Wake
				&& activePlayer->getMark(button->objectName())>0);
	}

	_m_superDragStarted = false;

	switch (newStatus&Client::ClientStatusBasicMask){
	case Client::NotActive: {
		if (m_chooseGeneralBox) m_chooseGeneralBox->clear();
		if (oldStatus == Client::AskForTriggerOrder) m_chooseTriggerOrderBox->clear();
		if(oldStatus==Client::ExecDialog){
			if(m_playerCardBox){
				m_playerCardBox->clear();
				m_playerCardBox->deleteLater();
				m_playerCardBox = nullptr;
			}
			if(m_choiceDialog!=nullptr&&m_choiceDialog->isVisible())
				m_choiceDialog->hide();
		} else if(oldStatus==Client::AskForGongxin){
			// Cancellation may already have restored an older retained display.
			if (card_container->gongxinActive()) card_container->clear();
		} else if(oldStatus==Client::AskForGuanxing){
			m_guanxingBox->clear();
			if(!card_container->retained())
				card_container->clear();
		}
		prompt_box->disappear();
		ClientInstance->getPromptDoc()->clear();
		clearPresentedDialogSkill(true);

		dashboard->disableAllCards();
		selected_targets.clear();

		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);

		if(dashboard->currentSkill())
			dashboard->stopPending();

		dashboard->hideProgressBar();
		break;
	}
	case Client::Responding: {
		showPromptBox();

		ok_button->setEnabled(false);
		cancel_button->setEnabled(activeRequest != nullptr && activeRequest->cancelable);
		discard_button->setEnabled(false);

		QString pattern = activeRequest != nullptr && activeRequest->payloadAs<CardInteractionPayload>() != nullptr
			? activeRequest->payloadAs<CardInteractionPayload>()->selection.pattern
			: Sanguosha->getCurrentCardUsePattern();
		static const QRegularExpression rx(
			QStringLiteral("^@@?([_A-Za-z]+)(\\d+)?!?$"),
			QRegularExpression::UseUnicodePropertiesOption);
		const QRegularExpressionMatch match = rx.match(pattern);
		if(match.hasMatch()){
			QString skill_name = match.captured(1);
			if(skill_name.endsWith("!")) skill_name.chop(1);
			const ViewAsSkill*skill = Sanguosha->getViewAsSkill(skill_name);
			if(skill){
				CardUseStruct::CardUseReason reason = CardUseStruct::CARD_USE_REASON_RESPONSE;
				if(newStatus==Client::RespondingUse) reason = CardUseStruct::CARD_USE_REASON_RESPONSE_USE;
				if (activePlayer == nullptr) {
					ClientInstance->onPlayerResponseCard(nullptr);
					return;
				}
				const ViewAsSkillV2 *activeSkill = dynamic_cast<const ViewAsSkillV2 *>(skill);
				QSanSkillButton *responseButton = nullptr;
				bool available = false;
				if (activeSkill) {
					// V2 has no legacy response_pattern; resolve the activation instance and let canActivate() validate the request.

					foreach (QSanSkillButton *button, m_skillButtons) {
						if (button->getViewAsSkill() == skill
							&& isSkillButtonAvailable(button, activePlayer, reason, pattern)) {
							responseButton = button;
							available = true;
							break;
						}
					}
					// The asked player may not own this skill; borrow it for the request.
					if (!available) {
						ActiveSkillRequest request;
						request.reason = reason;
						request.pattern = pattern;
						request.initiator = activePlayer;
						const int scopedId = activePlayer->getMark(
							ViewAsSkillV2::borrowedActivationMarkName(activeSkill->objectName()));
						request.activationRef = SkillInstanceRef(activePlayer->objectName(),
							SkillInstanceKey(activeSkill->objectName(), scopedId));
						available = activeSkill->canActivateRequest(request);
					}
				} else {
					activePlayer->addMark("ViewAsSkill_"+skill_name+"Effect");
					available = skill->isAvailable(activePlayer,reason,pattern);
					activePlayer->removeMark("ViewAsSkill_"+skill_name+"Effect");
					if (available) {
						foreach (QSanSkillButton *button, m_skillButtons) {
							if (button->getViewAsSkill() == skill) {
								responseButton = button;
								break;
							}
						}
					}
				}
				if(!available){
					ClientInstance->onPlayerResponseCard(nullptr);
					return;
				}
				bool useDialogPresenter = false;
				if(responseButton){
					QDialog*dialog = dialogForSkill(responseButton->getSkill(), main_window);
					if(dialog){
						wireSkillDialog(responseButton, dialog);
						useDialogPresenter = shouldUseDashboardDialogPresenter(dialog);
					}
					responseButton->click();
				}
				if(!useDialogPresenter){
					dashboard->startPending(skill);
					if(skill->inherits("OneCardViewAsSkill")&&Config.EnableIntellectualSelection)
						dashboard->selectOnlyCard();
				}
			}
		} else {
			if(pattern.endsWith("!")) pattern.chop(1);
			response_skill->setPattern(pattern);
			if(newStatus==Client::RespondingForDiscard)
				response_skill->setRequest(Card::MethodDiscard);
			else if(newStatus==Client::RespondingNonTrigger)
				response_skill->setRequest(Card::MethodNone);
			else if(newStatus==Client::RespondingUse)
				response_skill->setRequest(Card::MethodUse);
			else
				response_skill->setRequest(Card::MethodResponse);
			response_skill->setPlayer(getCurrentOperationPlayer(dashboard));
			dashboard->startPending(response_skill);
			if(Config.EnableIntellectualSelection)
				dashboard->selectOnlyCard();
		}
		break;
	}
	case Client::AskForShowOrPindian: {
		showPromptBox();

		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);

		QString pattern = Sanguosha->currentRoomState()->getCurrentCardUsePattern();
		if (activeRequest != nullptr) {
			if (const CardInteractionPayload *payload
				= activeRequest->payloadAs<CardInteractionPayload>())
				pattern = payload->selection.pattern;
			else if (const PindianInteractionPayload *payload
				= activeRequest->payloadAs<PindianInteractionPayload>())
				pattern = payload->selection.pattern;
		}
		showorpindian_skill->setPattern(pattern);
		showorpindian_skill->setPlayer(getCurrentOperationPlayer(dashboard));
		dashboard->startPending(showorpindian_skill);
		break;
	}
	case Client::Playing: {
		dashboard->enableCards();
		bringToFront(dashboard);
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(true);
		break;
	}
	case Client::Discarding:
	case Client::Exchanging: {
		showPromptBox();
		const CardInteractionPayload *payload = activeRequest != nullptr
			? activeRequest->payloadAs<CardInteractionPayload>() : nullptr;
		const CardSelectionState selection = payload != nullptr
			? payload->selection : CardSelectionState();

		ok_button->setEnabled(false);
		cancel_button->setEnabled(activeRequest != nullptr && activeRequest->cancelable);
		discard_button->setEnabled(false);

		discard_skill->setNum(selection.maxSelection);
		discard_skill->setMinNum(selection.minSelection);
		discard_skill->setIncludeEquip(payload != nullptr && payload->includeEquip);
		discard_skill->setIsDiscard(newStatus!=Client::Exchanging);
		discard_skill->setPattern(selection.pattern);
		discard_skill->setPlayer(getCurrentOperationPlayer(dashboard));
		dashboard->startPending(discard_skill);
		break;
	}
	case Client::ExecDialog: {
		if (m_chooseGeneralBox && m_chooseGeneralBox->isVisible()) {
			ok_button->setEnabled(false);
			cancel_button->setEnabled(false);
			discard_button->setEnabled(false);
		} else if (m_playerCardBox) {

		} else if(m_choiceDialog!=nullptr){
			m_choiceDialog->setParent(main_window,Qt::Dialog);
			m_choiceDialog->show();
			ok_button->setEnabled(false);
			cancel_button->setEnabled(false);
			discard_button->setEnabled(false);
		}
		break;
	}
	case Client::AskForSkillInvoke: {
		QString skill_name = ClientInstance->getSkillNameToInvoke();
		if(skill_name=="shefu_cancel"){
			QString data = ClientInstance->getSkillNameToInvokeData().split(":").last();
			if(m_ShefuAskState==ShefuAskNone||(m_ShefuAskState==ShefuAskNecessary&&Self->getMark("Shefu_"+data)==0)){
				ClientInstance->onPlayerInvokeSkill(false);
				return;
			}
		}
		dashboard->highlightEquip(skill_name,true);
		foreach (QSanSkillButton*button,m_skillButtons){
			if(button->getSkill()->objectName()==skill_name){
				if(button->getStyle()==QSanSkillButton::S_STYLE_TOGGLE
					&&button->isEnabled()&&button->isDown()){
					ClientInstance->onPlayerInvokeSkill(true);
					return;
				}
			}
		}

		showPromptBox();
		ok_button->setEnabled(true);
		cancel_button->setEnabled(true);
		discard_button->setEnabled(false);
		break;
	}
	case Client::AskForPlayerChoose: {
		showPromptBox();

		// Read choice constraints from the structured request as the single source of truth.



		const PlayerInteractionPayload *payload = activeRequest != nullptr
			? activeRequest->payloadAs<PlayerInteractionPayload>() : nullptr;
		const QStringList selectablePlayers = payload != nullptr
			? payload->selection.selectablePlayers : QStringList();
		const int maxNum = payload != nullptr ? payload->selection.maxSelection : 0;
		const int minNum = payload != nullptr ? payload->selection.minSelection : 0;
		const bool cancelable = activeRequest != nullptr && activeRequest->cancelable;

		ok_button->setEnabled(false);
		cancel_button->setEnabled(cancelable);
		discard_button->setEnabled(false);

		choose_skill->setPlayerNames(selectablePlayers,maxNum,minNum);
		dashboard->startPending(choose_skill);
		break;
	}
	case Client::AskForAG: {
		dashboard->disableAllCards();

		ok_button->setEnabled(false);
		cancel_button->setEnabled(activeRequest != nullptr && activeRequest->cancelable);
		discard_button->setEnabled(false);

		showPromptBox();

		card_container->startChoose();
		break;
	}
	case Client::AskForYiji: {
		ok_button->setEnabled(false);
		const YijiInteractionPayload *payload = activeRequest != nullptr
			? activeRequest->payloadAs<YijiInteractionPayload>() : nullptr;
		cancel_button->setEnabled(activeRequest != nullptr && activeRequest->cancelable);
		discard_button->setEnabled(false);

		QStringList cardIds;
		if (payload != nullptr) {
			for (int cardId : payload->cardIds)
				cardIds << QString::number(cardId);
		}
		yiji_skill->setPlayerNames(payload != nullptr ? payload->targetPlayers : QStringList(),
			payload != nullptr ? payload->maxCards : 0, cardIds.join("+"));
		dashboard->startPending(yiji_skill);

		showPromptBox();
		break;
	}
	case Client::AskForGuanxing: {
		ok_button->setEnabled(true);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);
		break;
	}
	case Client::AskForGongxin: {
		ok_button->setEnabled(true);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);
		break;
	}
	case Client::AskForGeneralTaken:
	case Client::AskForArrangement: {
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);
		break;
	}
	case Client::AskForTriggerOrder: {
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		discard_button->setEnabled(false);
		break;
	}
	}
	if(newStatus!=oldStatus&&newStatus!=Client::Playing&&newStatus!=Client::NotActive)
		QApplication::alert(QApplication::focusWidget());

	if(ServerInfo.OperationTimeout<1)
		return;


	if(newStatus!=Client::NotActive&&newStatus!=oldStatus){
		QApplication::alert(main_window);
		connect(dashboard,SIGNAL(progressBarTimedOut()),this,SLOT(doTimeout()),Qt::UniqueConnection);
		dashboard->showProgressBar(ClientInstance->getCountdown());
	}
}

void RoomScene::onSkillDeactivated()
{
	if (m_presentedDialog != nullptr) {
		clearPresentedDialogSkill(false);
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		return;
	}

	const ViewAsSkill*current = dashboard->currentSkill();
	if(current) cancel_button->click();
}

void RoomScene::onSkillActivated()
{
	QSanSkillButton*button = qobject_cast<QSanSkillButton*>(sender());
	const ViewAsSkill*skill = nullptr;
	if(button)
		skill = button->getViewAsSkill();
	else {
		QDialog*dialog = qobject_cast<QDialog*>(sender());
		if(dialog) skill = Sanguosha->getViewAsSkill(dialog->objectName());
	}

	activateSkill(skill);
}

void RoomScene::onPresentedDialogSkillActivated()
{
	QSanSkillButton *button = qobject_cast<QSanSkillButton *>(sender());
	if (button == nullptr || button->getSkill() == nullptr)
		return;

	QDialog *dialog = dialogForSkill(button->getSkill(), main_window);
	if (dialog == nullptr) {
		activateSkill(button->getViewAsSkill());
		return;
	}

	presentSkillDialog(button, dialog);
}

void RoomScene::onAnytimeSkillActivated()
{
	QSanSkillButton *button = qobject_cast<QSanSkillButton *>(sender());
	if (button == nullptr)
		return;

	const Skill *skill = button->getSkill();
	if (skill == nullptr)
		return;

	QString skill_name = skill->objectName();
	if (ClientInstance->isAnytimeSkillPending(skill_name)) {
		button->setEnabled(false);
		return;
	}

	ClientInstance->triggerAnytimeSkill(skill_name);
	button->setEnabled(false);
}

void RoomScene::onAnytimeSkillDone(const QString &skill_name)
{
	foreach (QSanSkillButton *button, m_skillButtons) {
		if (button != nullptr && button->getSkill() != nullptr && button->getSkill()->objectName() == skill_name) {
			button->setEnabled(true);
			break;
		}
	}
}

#if QSAN_ENABLE_QML
void RoomScene::onQmlInteract(const QString &qmlPath, const QVariantMap &params)
{
#if QSAN_CONTROLLER_ENABLED
    QString coverageError;
    if (presentControllerCustomInteraction(this, params, &coverageError)) return;
    if (ControllerRouter::isControllerOnlyRun() || ControllerRouter::hasConnectedController()) {
        if (coverageError.isEmpty()) coverageError = tr("Missing controller_ui version 1 descriptor: %1").arg(qmlPath);
        showControllerCoverageFailure(this, coverageError);
        return;
    }
#endif
	EmbeddedQmlLoader *loader = new EmbeddedQmlLoader(this);
	connect(loader, &EmbeddedQmlLoader::qmlResultReady, this, &RoomScene::onQmlResultReady);

	int timeout = params.value("timeout", 30000).toInt();
	QTimer::singleShot(timeout, loader, SLOT(timeout()));

	QWidget *central = main_window->centralWidget();
	if (central == nullptr)
		central = main_window;
	loader->loadQmlOverlay(central, qmlPath, central->width(), central->height(), params, false);
}

void RoomScene::onQmlResultReady(const QVariant &result)
{
	ClientInstance->replyQml(result);
}
#endif

void RoomScene::onDialogOptionSelectionChanged(bool hasSelection)
{
	if (dashboard->isShowingDialogOptions())
		ok_button->setEnabled(hasSelection);
}

void RoomScene::updateTrustButton()
{
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	for (QSanSkillButton *button : m_skillButtons) {
		const bool valid = activePlayer == nullptr
			|| activePlayer->uiState().skillValidity.value(button->objectName(), true).toBool();
		const bool restored = valid && !button->isSkillValid();
		button->setSkillValid(valid);
		if (restored && button->getViewAsSkill()) {
			const Client::Status status = ClientInstance->getStatus();
			const bool interactive = status == Client::Playing
				|| (status & Client::ClientStatusBasicMask) == Client::Responding;
			button->setEnabled(interactive && isSkillButtonAvailable(button, activePlayer,
				ClientInstance->getRoomState()->getCurrentCardUseReason(),
				ClientInstance->getRoomState()->getCurrentCardUsePattern()));
		}
	}
	if(!ClientInstance->getReplayer()){
		ClientPlayer *trustPlayer = getControlRootPlayer(dashboard->getPlayer());
		if (trustPlayer == nullptr)
			trustPlayer = Self;
		bool trusting = trustPlayer != nullptr && trustPlayer->getState()=="trust";
		trust_button->update();
		dashboard->setTrust(trusting);
	}
}

void RoomScene::doOkButton()
{
	if(!ok_button->isEnabled()) return;
	if (m_presentedDialog != nullptr) {
		const ViewAsSkill *skill = m_presentedDialogSkillButton != nullptr ? m_presentedDialogSkillButton->getViewAsSkill() : nullptr;
		QString optionName = dashboard->selectedDialogOption();
		if (!applyPresentedDialogOption(optionName))
			return;
		const bool selectAll = m_presentedDialog->objectName() == "qice";
		clearPresentedDialogSkill(false);
		activateSkill(skill);
		if (selectAll) dashboard->selectAll();
		return;
	}
	if(card_container->retained() && ClientInstance->getStatus() != Client::AskForGongxin) card_container->clear();
	useSelectedCard();
	if(onsole_target!=""){
		onsole_target = "";
		exitOnsoleContext();
	}
}

void RoomScene::doCancelButton()
{
	if(card_container->retained()) card_container->clear();
	if (m_presentedDialog != nullptr) {
		dashboard->skillButtonDeactivated();
		clearPresentedDialogSkill(true);
		dashboard->enableCards();
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
		return;
	}
	switch (ClientInstance->getStatus()&Client::ClientStatusBasicMask){
	case Client::Playing: {
		dashboard->skillButtonDeactivated();
		const ViewAsSkill*skill = dashboard->currentSkill();
		dashboard->unselectAll();
		if(skill) cancelViewAsSkill();
		else dashboard->stopPending();
		dashboard->enableCards();
		break;
	}
	case Client::Responding: {
		dashboard->skillButtonDeactivated();
		QString pattern = Sanguosha->currentRoomState()->getCurrentCardUsePattern();
		if(pattern.isEmpty()) break;
		dashboard->unselectAll();
		if(!pattern.startsWith("@")){
			const ViewAsSkill*skill = dashboard->currentSkill();
			if(skill&&!skill->inherits("ResponseSkill")){
				cancelViewAsSkill();
				break;
			}
		}
		prompt_box->disappear();
		dashboard->stopPending();
		ClientInstance->onPlayerResponseCard(nullptr);
		break;
	}
	case Client::AskForShowOrPindian: {
		// Show and pindian requests are mandatory. If nothing is selected, submit a local hand card so the server receives an immediate reply.





		const Card *fallback = dashboard->getSelected();
		if (fallback == nullptr && Self != nullptr) {
			const QList<const Card *> handcards = Self->getHandcards();
			if (!handcards.isEmpty())
				fallback = handcards.first();
		}
		dashboard->unselectAll();
		prompt_box->disappear();
		dashboard->stopPending();
		ClientInstance->onPlayerResponseCard(fallback);
		break;
	}
	case Client::Discarding:
	case Client::Exchanging: {
		prompt_box->disappear();
		dashboard->unselectAll();
		dashboard->stopPending();
		ClientInstance->onPlayerDiscardCards(nullptr);
		break;
	}
	case Client::ExecDialog: {
		if (m_playerCardBox) {
			m_playerCardBox->cancel();
		} else if (m_choiceDialog) {
			m_choiceDialog->reject();
		}
		break;
	}
	case Client::AskForSkillInvoke: {
		prompt_box->disappear();
		dashboard->highlightEquip(ClientInstance->getSkillNameToInvoke(),false);
		ClientInstance->onPlayerInvokeSkill(false);
		break;
	}
	case Client::AskForYiji: {
		prompt_box->disappear();
		dashboard->stopPending();
		ClientInstance->onPlayerReplyYiji(nullptr,nullptr);
		break;
	}
	case Client::AskForPlayerChoose: {
		prompt_box->disappear();
		dashboard->stopPending();
		ClientInstance->onPlayerChoosePlayer(QList<const Player*>());
		break;
	}
	case Client::AskForAG: {
		prompt_box->disappear();
		ClientInstance->onPlayerChooseAG(-1);
		break;
	}
	case Client::AskForTriggerOrder: {
		m_chooseTriggerOrderBox->reply();
		break;
	}
	default:
		break;
	}
	if(onsole_target!=""){
		onsole_target = "";
		exitOnsoleContext();
	}
}

void RoomScene::doDiscardButton()
{
	dashboard->stopPending();
	dashboard->unselectAll();
	if(card_container->retained()) card_container->clear();
	if(ClientInstance->getStatus()==Client::Playing)
		ClientInstance->onPlayerResponseCard(nullptr);
	if(onsole_target!=""){
		onsole_target = "";
		exitOnsoleContext();
	}
}

void RoomScene::hideAvatars()
{
	if(control_panel) control_panel->hide();
}

void RoomScene::startInXs()
{
	if(add_robot) add_robot->hide();
	if(start_game) start_game->hide();
	if(managed_start_game) managed_start_game->hide();
	if(return_to_main_menu) return_to_main_menu->hide();
}

void RoomScene::changeHp(const QString&who,int delta,int nature,int losthj)
{

	Photo*photo = name2photo.value(who,nullptr);
	if(photo) photo->updateHp();
	else dashboard->update();
	ClientPlayer*player = ClientInstance->getPlayer(who);
	if(delta <= 0){
		if(losthj>0)
			Sanguosha->playSystemAudioEffect("hujia");
		if(nature<0){
			if(losthj<=0)
				Sanguosha->playSystemAudioEffect("hplost");
			log_box->appendLog("#LoseHp",who,QStringList(),"",QString::number(-delta));
		}else{
			QString damage_effect = "injure3";
			if(delta>=-1)
				damage_effect = "injure1";
			else if(delta==-2)
				damage_effect = "injure2";
			if(losthj<=0)
				Sanguosha->playSystemAudioEffect(damage_effect);
			if(nature==DamageStruct::Fire){
				doAnimation(S_ANIMATE_FIRE,QStringList() << who);
				damage_effect.append("_fire");
			}else if(nature==DamageStruct::Thunder){
				doAnimation(S_ANIMATE_LIGHTNING,QStringList() << who);
				damage_effect.append("_thunder");
			}else if(nature==DamageStruct::Ice){
				doAnimation(S_ANIMATE_ICE,QStringList() << who);
				damage_effect.append("_ice");
			}
			Sanguosha->playSystemAudioEffect(damage_effect);
			if(photo){
				setEmotion(who,"damage");
				photo->tremble();
			}
		}
	} else {
		if(nature!=0)
			Sanguosha->playSystemAudioEffect("recover");
		log_box->appendLog("#Recover",who,QStringList(),"",QString::number(delta));
	}
	log_box->appendLog("#GetHp",who,QStringList(),"",QString::number(player->getHp()+delta+losthj),QString::number(player->getMaxHp()));
}

void RoomScene::changeMaxHp(const QString&who,int delta)
{
	if(delta < 0)
		Sanguosha->playSystemAudioEffect("maxhplost");

	ClientPlayer*player = ClientInstance->getPlayer(who);

	log_box->appendLog("#GetHp",who,QStringList(),"",QString::number(player->getHp()),QString::number(player->getMaxHp()));
}

void RoomScene::onStandoff()
{
    if (AuthorSession::isActive())
        return;
	log_box->append(QString(tr("<font color='%1'>---------- Game Finish ----------</font>").arg(ThemePacks::color(QStringLiteral("log-text"), UiConfig.TextEditColor).name())));

	freeze();
	Sanguosha->playSystemAudioEffect("standoff");

	QDialog*dialog = new QDialog(main_window);
	dialog->resize(500,600);
	dialog->setWindowTitle(tr("Standoff"));

	QVBoxLayout*layout = new QVBoxLayout;

	QTableWidget*table = new QTableWidget;
	fillTable(table,ClientInstance->getPlayers());

	layout->addWidget(table);
	dialog->setLayout(layout);

	addRestartButton(dialog);

	dialog->exec();
}

QDialog *RoomScene::prepareResultDialog()
{
	if (m_resultDialog) return m_resultDialog;
	QDialog*dialog = new QDialog(main_window);
	dialog->resize(800,600);
	dialog->setStyleSheet(QString(
		"QGroupBox{font-weight:bold;border:1px solid palette(mid);border-radius:6px;margin-top:14px;padding-top:6px;}"
		"QGroupBox::title{subcontrol-origin:margin;left:12px;padding:0 6px;}"
		"QGroupBox#winner_box{border:2px solid #c9a45c;}"
		"QGroupBox#winner_box::title{color:#b8913f;}"
		"QTableWidget#winner_table QHeaderView::section{background:#c9a45c;color:#2a2114;font-weight:bold;border:none;padding:4px;}"));

	QLabel*banner = new QLabel(tr("Victory"), dialog);
	banner->setObjectName("result_banner");
	banner->setAlignment(Qt::AlignCenter);
	// QSS has no letter-spacing property; set it on QFont.
	QFont banner_font = banner->font();
	banner_font.setPixelSize(30);
	banner_font.setBold(true);
	banner_font.setLetterSpacing(QFont::AbsoluteSpacing,12);
	banner->setFont(banner_font);

	QGroupBox*winner_box = new QGroupBox(tr("Winner(s)"), dialog);
	QGroupBox*loser_box = new QGroupBox(tr("Loser(s)"), dialog);
	winner_box->setObjectName("winner_box");

	QTableWidget*winner_table = new QTableWidget(winner_box);
	QTableWidget*loser_table = new QTableWidget(loser_box);
	loser_table->setObjectName("loser_table");
	winner_table->setObjectName("winner_table");

	QVBoxLayout*winner_layout = new QVBoxLayout;
	winner_layout->addWidget(winner_table);
	winner_box->setLayout(winner_layout);

	QVBoxLayout*loser_layout = new QVBoxLayout;
	loser_layout->addWidget(loser_table);
	loser_box->setLayout(loser_layout);

	QVBoxLayout*layout = new QVBoxLayout;
	layout->setSpacing(10);
	layout->addWidget(banner);
	layout->addWidget(winner_box,1);
	layout->addWidget(loser_box,1);
	dialog->setLayout(layout);
	// Polish the existing widgets while the game is running, before the result is needed.
	fillTable(winner_table, {}, {});
	fillTable(loser_table, {}, {});
	dialog->ensurePolished();
	for (QWidget *child : dialog->findChildren<QWidget*>()) child->ensurePolished();
	dialog->layout()->activate();
	m_resultDialog = dialog;
	return dialog;
}

void RoomScene::onGameOver()
{
    if (AuthorSession::isActive())
        return;
	const bool traceResult = qEnvironmentVariableIntValue("QSAN_WINNER_DIALOG_TRACE") != 0;
	QElapsedTimer resultTimer;
	if (traceResult) resultTimer.start();
	qint64 previousResultMs = 0;
	const auto traceStage = [&](const char *stage) {
		if (!traceResult) return;
		const qint64 elapsed = resultTimer.elapsed();
		qInfo().noquote() << "WINNER_DIALOG" << QJsonDocument(QJsonObject{
			{"stage", QString::fromLatin1(stage)}, {"total_ms", static_cast<int>(elapsed)},
			{"duration_ms", static_cast<int>(elapsed - previousResultMs)}}).toJson(QJsonDocument::Compact);
		previousResultMs = elapsed;
	};
	log_box->append(QString(tr("<font color='%1'>---------- Game Finish ----------</font>").arg(ThemePacks::color(QStringLiteral("log-text"), UiConfig.TextEditColor).name())));

	freeze();
	traceStage("freeze");

	bool victory = Self->property("win").toBool();
	QString win_effect = "audio/system/lose.ogg";
	if(victory){
		win_effect = "audio/system/win.ogg";
		foreach (const Player*player,ClientInstance->getPlayers()){
			if(!(player->isAlive()&&player->property("win").toBool())) continue;
			if(Sanguosha->playAudioEffect("audio/win/"+player->getGeneralName()+".ogg")){
#ifdef AUDIO_SUPPORT
				Audio::stop();
				showBubbleChatBox(player->objectName(),Sanguosha->translate("$"+player->getGeneralName()));
				break;
			}else if(player->getGeneral2()&&Sanguosha->playAudioEffect("audio/win/"+player->getGeneral2Name()+".ogg")){
				Audio::stop();
#endif
				showBubbleChatBox(player->objectName(),Sanguosha->translate("$"+player->getGeneral2Name()));
				break;
			}
		}
	}
	Sanguosha->playAudioEffect(win_effect);
	traceStage("audio");
	QDialog *dialog = prepareResultDialog();
	// Consume the prepared dialog once; replaying another ending needs fresh navigation.
	m_resultDialog.clear();
	connect(dialog, &QDialog::finished, dialog, &QObject::deleteLater);
	dialog->setWindowTitle(victory ? tr("Victory") : tr("Failure"));
	QLabel *banner = dialog->findChild<QLabel*>("result_banner");
	banner->setText(victory ? tr("Victory") : tr("Failure"));
	// Only the banner depends on victory; the tables retain their pre-polished style.
	banner->setStyleSheet(QString(
		"QLabel{color:%1;padding:14px;border-radius:8px;border:1px solid %2;"
		"background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 %3,stop:0.5 %4,stop:1 %3);}")
		.arg(victory ? "#fff4dc" : "#ffe3dc",victory ? "#e0bd73" : "#a8645c",
			victory ? "#4a3818" : "#2e1c1e",victory ? "#8a6a2e" : "#5e3432"));
	QTableWidget *winner_table = dialog->findChild<QTableWidget*>("winner_table");
	QTableWidget *loser_table = dialog->findChild<QTableWidget*>("loser_table");
	QList<const ClientPlayer*> winner_list, loser_list;
	for (const ClientPlayer *player : ClientInstance->getPlayers()) {
		if (player->property("win").toBool()) winner_list << player;
		else loser_list << player;
	}
	QVBoxLayout *layout = qobject_cast<QVBoxLayout*>(dialog->layout());
	layout->setStretch(1, winner_list.length() + 1);
	layout->setStretch(2, loser_list.length() + 1);
	traceStage("widgets");

	// Snapshot the accumulated statistics once for both result tables.
	RecAnalysis record(ClientInstance->getReplayPath());
	const QMap<QString,PlayerRecordStruct*> record_map = record.getRecordMap();
	traceStage("analysis");
	fillTable(winner_table,winner_list,record_map);
	fillTable(loser_table,loser_list,record_map);
	traceStage("tables");

	m_replay->recorderAutoSave();
	traceStage("autosave");

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (!AuthorSession::isActive() && !m_characterGrowthDirections.isEmpty()) {
		const QStringList directions = m_characterGrowthDirections;
		m_characterGrowthDirections.clear();
		emit characterGrowthResultDialogCreated(dialog, directions);
	}
#endif
	addRestartButton(dialog);
	connect(dialog,SIGNAL(rejected()),this,SIGNAL(game_over_dialog_rejected()));
	traceStage("ready");
	{
		// Let the result paint before the frozen room spends time redrawing behind it.
		class ResultPaintGuard final : public QObject {
		public:
			ResultPaintGuard(QDialog *resultDialog, const QElapsedTimer &timer,
				bool trace, const QList<QGraphicsView*> &sceneViews)
				: QObject(resultDialog), m_timer(timer), m_trace(trace) {
				for (QGraphicsView *view : sceneViews) {
					QWidget *viewport = view->viewport();
					if (!viewport->updatesEnabled()) continue;
					m_backdrops.append(viewport);
					viewport->setUpdatesEnabled(false);
				}
				resultDialog->installEventFilter(this);
			}
			~ResultPaintGuard() override { restoreBackdrops(); }
		protected:
			bool eventFilter(QObject *watched, QEvent *event) override {
				if (event->type() != QEvent::Paint) return false;
				if (m_trace) {
					const qint64 elapsed = m_timer.elapsed();
					qInfo().noquote() << "WINNER_DIALOG" << QJsonDocument(QJsonObject{
						{"stage", "first_paint"}, {"total_ms", static_cast<int>(elapsed)}}).toJson(QJsonDocument::Compact);
					for (QTableWidget *table : watched->findChildren<QTableWidget*>()) {
						for (int row = 0; row < table->rowCount(); ++row) {
							QJsonArray cells;
							for (int col = 0; col < table->columnCount(); ++col)
								cells.append(table->item(row, col) ? table->item(row, col)->text() : QString());
							qInfo().noquote() << "WINNER_DIALOG_ROW" << QJsonDocument(QJsonObject{
								{"winner", table->objectName() == QLatin1String("winner_table")},
								{"cells", cells}}).toJson(QJsonDocument::Compact);
						}
					}
				}
				// Restoring updates schedules the room repaint after this result frame.
				restoreBackdrops();
				watched->removeEventFilter(this);
				deleteLater();
				return false;
			}
		private:
			void restoreBackdrops() {
				for (const QPointer<QWidget> &viewport : m_backdrops)
					if (viewport) viewport->setUpdatesEnabled(true);
				m_backdrops.clear();
			}
			QElapsedTimer m_timer;
			bool m_trace;
			QList<QPointer<QWidget>> m_backdrops;
		};
		new ResultPaintGuard(dialog, resultTimer, traceResult, views());
	}
	dialog->setWindowModality(Qt::ApplicationModal);
	dialog->show();
	traceStage("shown");
	dialog->exec();
}

void RoomScene::addRestartButton(QDialog*dialog)
{
	if (property("scenarioWork").toBool()) {
		emit scenarioWorkResultDialogCreated(dialog);
		return;
	}
	dialog->resize(main_window->width()/2,dialog->height());
	bool goto_next = false;
	if(ServerInfo.GameMode.contains("_mini_")&&Self->property("win").toBool())
		goto_next = (_m_currentStage < Sanguosha->getMiniSceneCounts());

	QPushButton*restart_button = new QPushButton(goto_next ? tr("Next Stage") : tr("Restart Game"));
	QPushButton*return_button = new QPushButton(tr("Return to main menu"));
	restart_button->setDefault(true);
	QHBoxLayout*hlayout = new QHBoxLayout;
	hlayout->addStretch();
	hlayout->addWidget(restart_button);

	QPushButton*save_button = new QPushButton(tr("Save record"));
	hlayout->addWidget(save_button);
	hlayout->addWidget(return_button);

	QVBoxLayout*layout = qobject_cast<QVBoxLayout*>(dialog->layout());
	if(layout) layout->addLayout(hlayout);

	connect(restart_button,SIGNAL(clicked()),dialog,SLOT(accept()));
	connect(return_button,SIGNAL(clicked()),dialog,SLOT(accept()));

	connect(save_button,SIGNAL(clicked()),this,SLOT(saveReplayRecord()));
	connect(restart_button,SIGNAL(clicked()),this,SIGNAL(restart()));
	connect(return_button,SIGNAL(clicked()),this,SIGNAL(return_to_start()));
}

void RoomScene::saveReplayRecord()
{
	m_replay->saveReplayRecord();
}

void RoomScene::FillPlayerNames(QComboBox*ComboBox,bool add_none)
{
	RoomDebugDialogs::fillPlayerNames(ComboBox,add_none);
}

void RoomScene::makeDamage()
{
	RoomDebugDialogs::makeDamage(main_window);
}

void RoomScene::changeState()
{
	RoomDebugDialogs::changeState(main_window);
}

void RoomScene::makeKilling()
{
	RoomDebugDialogs::makeKilling(main_window);
}

void RoomScene::makeReviving()
{
	RoomDebugDialogs::makeReviving(main_window);
}

void RoomScene::doScript()
{
	RoomDebugDialogs::doScript(main_window);
}

void RoomScene::viewGenerals(const QString&reason,const QStringList&names)
{
	QDialog*dialog = new ChooseGeneralDialog(names,main_window,true,Sanguosha->translate(reason));
	connect(dialog,SIGNAL(rejected()),dialog,SLOT(deleteLater()));
	dialog->setParent(main_window,Qt::Dialog);
	dialog->show();
}

void RoomScene::fillTable(QTableWidget*table,const QList<const ClientPlayer*>&players)
{
	RecAnalysis record(ClientInstance->getReplayPath());
	fillTable(table,players,record.getRecordMap());
}

void RoomScene::fillTable(QTableWidget*table,const QList<const ClientPlayer*>&players,
	const QMap<QString,PlayerRecordStruct*>&record_map)
{
	table->setColumnCount(10);
	table->setRowCount(players.length());
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);

	static QStringList labels;
	if(labels.isEmpty()){
		labels << tr("General") << tr("Name");// << tr("Alive");
		if(ServerInfo.EnableHegemony)
			labels << tr("Nationality");
		else
			labels << tr("Role");

		labels << tr("TurnCount");
		labels << tr("Recover") << tr("Damage") << tr("Damaged") << tr("Kill") << tr("Designation");
		labels << tr("Handcards");

	}
	table->setHorizontalHeaderLabels(labels);
	table->setSelectionBehavior(QTableWidget::SelectRows);
	table->setAlternatingRowColors(true);
	table->setShowGrid(false);
	table->setIconSize(G_COMMON_LAYOUT.m_tinyAvatarSize);
	table->verticalHeader()->hide();
	table->verticalHeader()->setDefaultSectionSize(G_COMMON_LAYOUT.m_tinyAvatarSize.height()+8);
	table->verticalHeader()->setMinimumSectionSize(G_COMMON_LAYOUT.m_tinyAvatarSize.height()+8);
	// Fit the table to the dialog: the short columns keep their content width and the
	// free-text columns (designation, hand cards) share the rest and wrap, so nothing
	// is pushed past the right edge behind a horizontal scrollbar.
	table->setWordWrap(true);
	table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	table->horizontalHeader()->setStretchLastSection(false);
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(8,QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(9,QHeaderView::Stretch);
	table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);

	for (int i = 0;i < players.length();i++){
		const ClientPlayer*player = players[i];

		QTableWidgetItem*item = new QTableWidgetItem;
		item->setText(player->getLogName());
		if(player->getGeneral())
			item->setIcon(QIcon(G_ROOM_SKIN.getGeneralPixmap(player->getGeneralName(),QSanRoomSkin::S_GENERAL_ICON_SIZE_TINY)));
		item->setTextAlignment(Qt::AlignVCenter|Qt::AlignLeft);
		table->setItem(i,0,item);

		item = new QTableWidgetItem;
		item->setText(player->screenName());
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,1,item);/*

		item = new QTableWidgetItem;
		if(player->isAlive())
			item->setText(tr("Alive"));
		else
			item->setText(tr("Dead"));
		table->setItem(i,2,item);*/

		item = new QTableWidgetItem;

		if(ServerInfo.EnableHegemony){
			QIcon icon(G_ROOM_SKIN.getPixmapFromFileName(QString("image/kingdom/icon/%1.png").arg(player->getKingdom())));
			item->setIcon(icon);
			item->setText(Sanguosha->translate(player->getKingdom()));
		} else {
			QIcon icon(G_ROOM_SKIN.getPixmapFromFileName(QString("image/system/roles/%1.png").arg(player->getRole())));
			item->setIcon(icon);
			QString role = player->getRole();
			if(ServerInfo.GameMode.startsWith("06_")){
				if(role=="lord"||role=="renegade")
					role = "leader";
				else
					role = "guard";
			} else if(ServerInfo.GameMode=="04_1v3"){
				int seat = player->getSeat();
				switch (seat){
				case 1: role = "lvbu";break;
				case 2: role = "vanguard";break;
				case 3: role = "mainstay";break;
				case 4: role = "general";break;
				}
			} else if(ServerInfo.GameMode=="02_1v1"){
				if(role=="lord")
					role = "defensive";
				else
					role = "offensive";
			}
			item->setText(Sanguosha->translate(role));
		}
		if(!player->isAlive())
			item->setFlags(item->flags()&~Qt::ItemIsEnabled);
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,2,item);

		item = new QTableWidgetItem;
		item->setText(QString::number(player->getMark("Global_TurnCount")));
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,3,item);

		PlayerRecordStruct*rec = record_map.value(player->objectName());
		if(!rec) return;
		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_recover));
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,4,item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_damage));
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,5,item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_damaged));
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,6,item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_kill));
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,7,item);

		item = new QTableWidgetItem;
		item->setText(rec->m_designation.join(","));
		item->setToolTip(item->text());
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,8,item);

		item = new QTableWidgetItem;
		QStringList handcards;
		foreach(const Card*h,player->getHandcards())
			handcards << h->getLogName();
		QString handcard = handcards.join(",");
		handcard.replace("<img src='image/system/log/spade.png' height=12/>",tr("Spade"));
		handcard.replace("<img src='image/system/log/heart.png' height=12/>",tr("Heart"));
		handcard.replace("<img src='image/system/log/club.png' height=12/>",tr("Club"));
		handcard.replace("<img src='image/system/log/diamond.png' height=12/>",tr("Diamond"));
		item->setText(handcard);
		item->setToolTip(handcard);
		item->setTextAlignment(Qt::AlignCenter);
		table->setItem(i,9,item);
	}
}

void RoomScene::refreshEquipOccupancy()
{
    if (dashboard && dashboard->getPlayer()) {
        dashboard->_updateEquips();
        dashboard->updateAvatarTooltip();
    }
    foreach (Photo *photo, photos) {
        if (photo && photo->getPlayer()) {
            photo->_updateEquips();
            photo->updateAvatarTooltip();
        }
    }
}

void RoomScene::updateCardDescription(const QString &player_name, const QString &card_name)
{
    if (dashboard && dashboard->getPlayer() && dashboard->getPlayer()->objectName() == player_name) {
        dashboard->_updateEquips();
        dashboard->refreshHandCardTooltips();
    }

    foreach (Photo *photo, photos) {
        if (photo && photo->getPlayer() && photo->getPlayer()->objectName() == player_name) {
            photo->_updateEquips();
        }
    }
}

void RoomScene::updateAreas(const QString&who)
{
	ClientPlayer*player = ClientInstance->getPlayer(who);
	if(player){
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->_updateEquips();
		container->updateDelayedTricks();
	}
}

void RoomScene::updateHandcards(const QString&who)
{
	ClientPlayer*player = ClientInstance->getPlayer(who);
	if(player){
		PlayerCardContainer*container = (PlayerCardContainer*)_getGenericCardContainer(Player::PlaceHand,player);
		container->updateHandcardNum();
	}
}

void RoomScene::killPlayer(const QString&who)
{
	const General*general = nullptr;
	if(who==Self->objectName()){
		// Outside replay, the local player's death transfers control to AI.
		if(!ClientInstance->getReplayer())
			CrashHandler::setGamePhase(CrashHandler::PhaseDeadFastForward);
		dashboard->stopHuaShen();
		dashboard->killPlayer();
		dashboard->update();
		general = Self->getGeneral();
		item2player.remove(dashboard);
		if(ServerInfo.GameMode=="02_1v1" && !Self->property("HideDeathIcon").toBool())
			self_box->killPlayer(general->objectName());/*
		foreach (const Skill*skill,Self->getVisibleSkills())
			detachSkill(skill->objectName());*/
	} else {
		Photo*photo = name2photo.value(who, nullptr);
		if(photo==nullptr){
			qWarning().noquote() << "RoomScene::killPlayer: no photo for" << who;
			return;
		}
		photo->stopHuaShen();
		photo->killPlayer();
		photo->setFrame(Photo::S_FRAME_NO_FRAME);
		photo->update();
		item2player.remove(photo);
		general = photo->getPlayer()->getGeneral();
		const ClientPlayer*deadPlayer = photo->getPlayer();
		if(ServerInfo.GameMode=="02_1v1" && !(deadPlayer && deadPlayer->property("HideDeathIcon").toBool()))
			enemy_box->killPlayer(general->objectName());
	}
	if(Config.EnableEffects&&Config.EnableLastWord&&!Self->hasFlag("marshalling"))
		general->lastWord();


#if QSAN_ENABLE_SPINE
	if (_spineActionController)
		_spineActionController->setPlayerAlive(who, false);
#endif
}

void RoomScene::revivePlayer(const QString&who)
{
	if(who==Self->objectName()){
		// Reviving the local player returns control to the player.
		if(!ClientInstance->getReplayer())
			CrashHandler::setGamePhase(CrashHandler::PhasePlaying);
		dashboard->revivePlayer();
		item2player.insert(dashboard,Self);
		updateSkillButtons();
		//dashboard->updateAvatarTooltip();
	} else {
		Photo*photo = name2photo.value(who, nullptr);
		if(photo==nullptr){
			qWarning().noquote() << "RoomScene::revivePlayer: no photo for" << who;
			return;
		}
		photo->revivePlayer();
		item2player.insert(photo,photo->getPlayer());
		//photo->updateAvatarTooltip();
	}


#if QSAN_ENABLE_SPINE
	if (_spineActionController) {
		qWarning("[RoomScene] revivePlayer '%s': marking alive + triggering entrance", qPrintable(who));
		_spineActionController->setPlayerAlive(who, true);

		bool isLocal = (who == Self->objectName());
		_spineActionController->triggerAction(who, ActionType::Entrance,
		                                      QList<QPointF>(), isLocal);
	}
#endif
}

void RoomScene::takeAmazingGrace(ClientPlayer*taker,int card_id,bool move_cards)
{
	m_tablePile->clear();

	card_container->m_currentPlayer = taker;
	QList<CardItem*>copys = card_container->removeCardItems(QList<int>()<<card_id,Player::PlaceHand);
	if(copys.isEmpty()) return;

	if(taker){
		GenericCardContainer*container = _getGenericCardContainer(Player::PlaceHand,taker);
		bringToFront(container);
		if(move_cards){
			log_box->appendLog("$TakeAG",taker->objectName(),QStringList(),QString::number(card_id));
			CardsMoveStruct move;
			move.card_ids.append(card_id);
			move.from_place = Player::PlaceWuGu;
			move.to_place = Player::PlaceHand;
			move.to = taker;
			container->addCardItems(copys,move);
			return;
		}
	}
	delete copys.last();
}

void RoomScene::showCard(const QString&player_name,QList<int> card_ids)
{
	Player*player = ClientInstance->getPlayer(player_name);

	GenericCardContainer*container = _getGenericCardContainer(Player::PlaceHand,player);
	QList<CardItem*> card_items = container->cloneCardItems(card_ids);
	bringToFront(m_tablePile);
	CardsMoveStruct move;
	move.from_place = Player::PlaceHand;
	move.to_place = Player::PlaceTable;
	move.reason = CardMoveReason(CardMoveReason::S_REASON_DEMONSTRATE,player_name);
	foreach (CardItem*card_item,card_items)
		card_item->setFootnote(_translateMovement(move));
	m_tablePile->addCardItems(card_items,move);

	log_box->appendLog("$ShowCard",player_name,QStringList(),ListI2S(card_ids).join("+"));
}

void RoomScene::showVirtualCard(const QString &player_name, const QString &card_name,
	const QString &suit, int number, const QString &skill_name, const QList<int> &subcard_ids,
	const QString &target_name)
{
	if (!subcard_ids.isEmpty()) {
		m_tablePile->setConvertedSubcardName(subcard_ids, card_name, Sanguosha->translate(card_name));
		return;
	}

	Card *card = Sanguosha->cloneCard(card_name);
	if (card == nullptr)
		return;

	static QMap<QString, Card::Suit> suit_map;
	if (suit_map.isEmpty()) {
		suit_map.insert("spade", Card::Spade);
		suit_map.insert("club", Card::Club);
		suit_map.insert("heart", Card::Heart);
		suit_map.insert("diamond", Card::Diamond);
		suit_map.insert("no_suit_red", Card::NoSuitRed);
		suit_map.insert("no_suit_black", Card::NoSuitBlack);
	}

	card->setSuit(suit_map.value(suit, Card::NoSuit));
	card->setNumber(number);
	card->setSkillName(skill_name);

	CardItem *card_item = new CardItem(card);
	card_item->setParentItem(m_tablePile);
	card->deleteLater();

	bringToFront(m_tablePile);
	CardsMoveStruct move;
	move.from_place = Player::PlaceUnknown;
	move.to_place = Player::PlaceTable;
	move.reason = CardMoveReason(CardMoveReason::S_REASON_USE, player_name, QString(), skill_name, QString());
	move.reason.m_targetId = target_name;
	card_item->setFootnote(_translateMovement(move));
	QList<CardItem*> card_items;
	card_items << card_item;
	m_tablePile->addCardItems(card_items,move);
}

void RoomScene::chooseSkillButton()
{
	QList<QSanSkillButton*> enabled_buttons;
	foreach (QSanSkillButton*btn,m_skillButtons){
		if(btn->isEnabled()) enabled_buttons << btn;
	}

	if(enabled_buttons.isEmpty()) return;

	QDialog*dialog = new QDialog(main_window);
	dialog->setWindowTitle(tr("Select skill"));

	QVBoxLayout*layout = new QVBoxLayout;

	foreach (QSanSkillButton*btn,enabled_buttons){
		QCommandLinkButton*button = new QCommandLinkButton(Sanguosha->translate(btn->getSkill()->objectName()));
		connect(button,SIGNAL(clicked()),btn,SLOT(click()));
		connect(button,SIGNAL(clicked()),dialog,SLOT(accept()));
		layout->addWidget(button);
	}

	dialog->setLayout(layout);
	dialog->exec();
}

void RoomScene::attachSkill(const QString&skill_name)
{
	const Skill*skill = Sanguosha->getSkill(skill_name);

	if(skill){
		const Player *activePlayer = getCurrentOperationPlayer(dashboard);
		if(skill->isLordSkill() && (activePlayer == nullptr || !activePlayer->isLord())) return;
		addSkillButton(skill);
	}
}

void RoomScene::attachSkill(const ClientPlayer *player, const QString &skill_name)
{
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (player != nullptr && activePlayer != nullptr && player != activePlayer)
		return;
	attachSkill(skill_name);
}

void RoomScene::detachSkill(const QString&skill_name)
{
	// Keep view-as skill buttons available while the corresponding temporary effect mark is active.

	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	QString baseName = SkillInstanceUtils::baseName(skill_name);
	if(activePlayer != nullptr && activePlayer->getMark("ViewAsSkill_"+baseName+"Effect")>0) return;
	QSanSkillButton*btn = dashboard->removeSkillButton(skill_name);
	if(!btn) return;
	m_skillButtons.removeAll(btn);
	btn->deleteLater();
	refreshSkillInstanceButtonLabels(baseName);
}

void RoomScene::onSkillButtonDestroyed(QObject *button)
{
	if (button == m_presentedDialogSkillButton) {
		clearPresentedDialogSkill(false);
		ok_button->setEnabled(false);
		cancel_button->setEnabled(false);
	}
	m_skillButtons.removeAll(static_cast<QSanSkillButton *>(button));
}

void RoomScene::detachSkill(const ClientPlayer *player, const QString &skill_name)
{
	const ClientPlayer *activePlayer = getCurrentOperationPlayer(dashboard);
	if (player != nullptr && activePlayer != nullptr && player != activePlayer)
		return;
	detachSkill(skill_name);
}

void RoomScene::updateSkill(const QString&skill_name)
{
	dashboard->updateMarkCards();
	const Player *activePlayer = getCurrentOperationPlayer(dashboard);
    QString baseName;
    int instanceId = SkillInstanceUtils::parseName(skill_name, baseName);
    const Skill *updatedSkill = Sanguosha->getSkill(baseName);
    if (activePlayer && updatedSkill && updatedSkill->property("VisibilityMark").isValid()) {
        // Update this rule action while preserving unrelated selections and buttons.
        for (const SkillInstance &instance : activePlayer->getSkillInstances()) {
            if (instance.skillName != baseName || !instance.visible) continue;
            const QString name = SkillInstanceUtils::formatName(baseName, instance.instanceID);
            if (updatedSkill->isVisibleForPlayer(activePlayer)) addSkillButton(name);
            else detachSkill(name);
        }
        const Client::Status status = ClientInstance->getStatus();
        const bool interactive = status == Client::Playing
            || (status & Client::ClientStatusBasicMask) == Client::Responding;
        for (QSanSkillButton *button : m_skillButtons) {
            if (SkillInstanceUtils::baseName(button->objectName()) == baseName)
                button->setEnabled(interactive && isSkillButtonAvailable(button,
                    getCurrentOperationPlayer(dashboard),
                    ClientInstance->getRoomState()->getCurrentCardUseReason(),
                    ClientInstance->getRoomState()->getCurrentCardUsePattern()));
        }
    }
    foreach(QSanSkillButton*button,m_skillButtons){
		QString buttonBase;
		int buttonInstanceId = SkillInstanceUtils::parseName(button->objectName(), buttonBase);
		if(buttonBase == baseName && (instanceId == 0 || instanceId == buttonInstanceId))
		{
			LuaLocker locker;
			const Skill *s = button->getSkill();
			button->setToolTip(buildOracleTooltip(s->getOracleText(activePlayer), s->getDescription(activePlayer, buttonInstanceId)));
			// Keep the hidden skill's action hint when its description is refreshed.
			if (ServerInfo.EnableHegemony && activePlayer == Self && Self
				&& Self->canPreshowSkill(button->objectName())) {
				button->setToolTip(button->toolTip() + QLatin1String("\n")
					+ (Self->hasPreshowedSkill(button->objectName())
						? tr("Pre-shown. Click to cancel.")
						: tr("Click to pre-show this skill.")));
			}
		}
	}/*
	bool effectMark = false;
	QString effectMarkName = "ViewAsSkill_"+skill_name+"Effect";// Be care!! Before using RoomScene::detachSkill to remove the skill button,we should guarentee this mark doesn't exist
	if(Self&&Self->getMark(effectMarkName) > 0){
		Self->setMark(effectMarkName,0);
		effectMark = true;
	}
	detachSkill(skill_name);
	attachSkill(skill_name);

	if(effectMark)
		Self->setMark(effectMarkName,1);*/
}

void RoomScene::viewDistance()
{
	DistanceViewDialog*dialog = new DistanceViewDialog(main_window);
	dialog->show();
}

void RoomScene::viewMaxCards()
{
	MaxCardsViewDialog*dialog = new MaxCardsViewDialog(main_window);
	dialog->show();
}

void RoomScene::speak()
{
    if (m_chatController != nullptr) {
        m_chatController->submit();
        return;
    }
}

void RoomScene::onEmotionIconSelected(int emotionId)
{
	QString emotionText = QString("<#%1#>").arg(emotionId);
	ClientInstance->speakToServer(emotionText);
}

void RoomScene::fillCards(const QList<int>&card_ids,const QList<int>&disabled_ids)
{
	bringToFront(card_container);
	card_container->fillCards(card_ids,disabled_ids);
	card_container->show();
}

void RoomScene::doGongxin(const QList<int>&card_ids,bool enable_heart,QList<int> enabled_ids)
{
	if (card_container->gongxinActive()) card_container->clear();
	fillCards(card_ids);
	card_container->startGongxin(enable_heart ? enabled_ids : QList<int>());
	if(!enable_heart){
		card_container->addCloseButton();
		//QTimer::singleShot(6666,this,SLOT(hideContainer()));
	}
}

void RoomScene::hideContainer()
{
    card_container->clear();
}

void RoomScene::showPile(const QList<int> &card_ids, const QString &pile_name)
{
    if (card_ids.isEmpty())
        return;

    pileContainer->clear();
    pileContainer->setPileName(pile_name);
    pileContainer->fillCards(card_ids);
    pileContainer->setPos(m_tableCenterPos - QPointF(pileContainer->boundingRect().width() / 2, pileContainer->boundingRect().height() / 2));
    pileContainer->show();
}

void RoomScene::hidePile()
{
    pileContainer->clear();
}

void RoomScene::showOwnerButtons(bool owner)
{
	if (managed_start_game)
		managed_start_game->setVisible(owner && !game_started && ClientInstance
			&& ClientInstance->canStartManagedRewindGame());
	if(add_robot&&start_game&&!game_started&&ServerInfo.EnableAI){
		add_robot->setVisible(owner);
		start_game->setVisible(owner);
	}
}

void RoomScene::showPlayerCards()
{
	QAction*action = qobject_cast<QAction*>(sender());
	if(action){
		QStringList names = action->data().toString().split(".");
		const ClientPlayer*player = ClientInstance->getPlayer(names.first());
		if(names.length() > 1){
			QList<const Card*> cards;
			foreach (int id,player->getPile(names.last())){
				const Card*card = Sanguosha->getEngineCard(id);
				if(card) cards << card;
			}

			CardOverview*overview = new CardOverview;
			overview->setWindowTitle(QString("%1 %2").arg(player->getLogName()).arg(Sanguosha->translate(names.last())));
			overview->loadFromList(cards);
			overview->show();
		} else {
			QList<const Card*> known = player->getKnownCards();

			if(Self->canSeeHandcard(player))
				known = player->getHandcards();
				//QStringList handcard = player->property("My_Visible_HandCards").toString().split("+");
			CardOverview*overview = new CardOverview;
			overview->setWindowTitle(QString("%1 %2").arg(player->getLogName()).arg(tr("Known cards")));
			overview->loadFromList(known);
			overview->show();
		}
	}
}

KOFOrderBox::KOFOrderBox(bool self,QGraphicsScene*scene)
{
	QString basename = self ? "self" : "enemy";
	QString path = QString("image/system/1v1/%1.png").arg(basename);
	setPixmap(G_ROOM_SKIN.getPixmapFromFileName(path));
	scene->addItem(this);

	for (int i = 0;i < 3;i++){
		avatars[i] = new QSanSelectableItem;
		avatars[i]->load("image/system/1v1/unknown.png",QSize(122,50));
		avatars[i]->setParentItem(this);
		avatars[i]->setPos(5,23+62*i);
		avatars[i]->setObjectName("unknown");
	}

	revealed = 0;
}

void KOFOrderBox::revealGeneral(const QString&name)
{
	if(revealed < 3){
		avatars[revealed]->setPixmap(G_ROOM_SKIN.getGeneralPixmap(name,QSanRoomSkin::S_GENERAL_ICON_SIZE_KOF));
		avatars[revealed]->setObjectName(name);
		const General*general = Sanguosha->getGeneral(name);
		if(general)
			avatars[revealed]->setToolTip(GeneralInfoCard::forGeneral(general));
		revealed++;
	}
}

void KOFOrderBox::killPlayer(const QString&general_name)
{
	for (int i = 0;i < revealed;i++){
		if(avatars[i]->isEnabled()&&avatars[i]->objectName()==general_name){
			QPixmap pixmap = G_ROOM_SKIN.getPixmapFromFileName("image/system/death/unknown.png");
			QGraphicsPixmapItem*death = new QGraphicsPixmapItem(pixmap,avatars[i]);
			death->setScale(0.5);
			death->moveBy(15,0);
			avatars[i]->makeGray();
			avatars[i]->setEnabled(false);
			return;
		}
	}
}

void RoomScene::onGameStart()
{
	QTimer::singleShot(0, this, [this]() { prepareResultDialog(); });
	main_window->activateWindow();
	if(ServerInfo.GameMode.contains("_mini_")){
		QString id = Config.GameMode.mode_id;
		id.replace("_mini_","");
		_m_currentStage = id.toInt();
	} else if(ServerInfo.GameMode=="06_3v3"||ServerInfo.GameMode=="06_XMode"||ServerInfo.GameMode=="02_1v1"){
		log_box->show();

		if(self_box&&enemy_box){
			self_box->show();
			enemy_box->show();
		}
	}

	if(!ClientInstance->isReplayState())
		m_timerLabel->start();

	if(control_panel)
		control_panel->hide();

	if(Self&&!Self->hasFlag("marshalling"))
		log_box->append(QString(tr("<font color='%1'>---------- Game Start ----------</font>").arg(ThemePacks::color(QStringLiteral("log-text"), UiConfig.TextEditColor).name())));

	trust_button->setEnabled(true);

	// Automated games enable trustee from the start so missing human input cannot stall the room.

	// The network smoke leaves trustee off until its stall watchdog fires so requests reach the client UI.


	if (isAutoTestClient() && !NetworkUiSmokeResponder::isActive()
#if QSAN_CONTROLLER_ENABLED
        && !ControllerRouter::isControllerOnlyRun()
#endif
		&& Self && Self->getState() != "trust") {
		QTimer::singleShot(500, this, [this]() {
			if (Self && Self->getState() != "trust")
				trust();
		});
	}

	// Reset the automated general-selection count for each game; dual-general mode asks twice.
	m_autoPickGeneralAskCount = 0;

	game_started = true;


	// Register and preload only players whose configuration contains dynamic skins.

#if QSAN_ENABLE_SPINE
	registerDynamicSkinsForAllPlayers();
	updateSpineSeatGeometry();
	// Preload only players with a registered skin.
	if (_spineActionController) {
		foreach (Photo *photo, photos) {
			const ClientPlayer *p = photo->getPlayer();
			if (!p) continue;
			const General *g = p->getGeneral();
			if (!g) continue;
			int skinIndex = Config.value(QString("HeroSkin/%1").arg(g->objectName()), 0).toInt();
			QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", g->objectName());
			if (_spineActionController->hasDynamicSkin(resolvedGeneral, skinIndex))
				_spineActionController->preloadPlayer(p->objectName());
		}
		if (Self) {
			const General *g = Self->getGeneral();
			if (g) {
				int skinIndex = Config.value(QString("HeroSkin/%1").arg(g->objectName()), 0).toInt();
				QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", g->objectName());
				if (_spineActionController->hasDynamicSkin(resolvedGeneral, skinIndex))
					_spineActionController->preloadPlayer(Self->objectName());
			}
		}

		// Trigger entrance animations only for players with an entrance action
		foreach (Photo *photo, photos) {
			const ClientPlayer *p = photo->getPlayer();
			if (!p) continue;
			const General *g = p->getGeneral();
			if (!g) continue;
			int skinIndex = Config.value(QString("HeroSkin/%1").arg(g->objectName()), 0).toInt();
			QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", g->objectName());
			if (_spineActionController->hasDynamicSkin(resolvedGeneral, skinIndex))
				_spineActionController->triggerAction(
					p->objectName(), ActionType::Entrance);
		}
		if (Self) {
			const General *g = Self->getGeneral();
			if (g) {
				int skinIndex = Config.value(QString("HeroSkin/%1").arg(g->objectName()), 0).toInt();
				QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", g->objectName());
				if (_spineActionController->hasDynamicSkin(resolvedGeneral, skinIndex))
					_spineActionController->triggerAction(
						Self->objectName(), ActionType::Entrance, QList<QPointF>(), true);
			}
		}
	}
#endif

	// for tablebg change
	if(Config.EnableAutoBackgroundChange&&Self){
		QString kingdom = Self->getKingdom();
		if(isNormalGameMode(ServerInfo.GameMode)){
			foreach (const Player*p,Self->getSiblings()){
				if(p->isLord()){
					kingdom = p->getKingdom();
					break;
				}
			}
		}
		if(Sanguosha->getKingdoms().contains(kingdom)){
			QPixmap pixmap = G_ROOM_SKIN.getPixmap("tableBg"+kingdom);
			if(pixmap.width()==1||pixmap.height()==1){
				// we treat this condition as error and do not use it
			} else {
				m_tableBgPixmapOrig = pixmap;
				m_tableBgPixmap = scaledPixmapForDevice(pixmap,
					QSize(m_tablew, m_tableh + _m_roomLayout->m_photoDashboardPadding),
					m_pixmapDeviceScale);
				m_tableBg->setPixmap(m_tableBgPixmap);
			}
		}
	}
	// end
	if(Config.BGMVolume>0){
		// start playing background music
		_m_bgMusicPath = Config.value("BackgroundMusic","audio/system/background.ogg").toString();
#ifdef AUDIO_SUPPORT
		Audio::stopBGM();
		Audio::playBGM(_m_bgMusicPath);
		Audio::setBGMVolume(Config.BGMVolume);
#endif
		_m_bgEnabled = true;
	} else
		_m_bgEnabled = false;
}

void RoomScene::freeze()
{
	dashboard->setEnabled(false);
	dashboard->stopHuaShen();
	foreach (Photo*photo,photos){
		photo->hideProgressBar();
		photo->stopHuaShen();
		photo->setEnabled(false);
	}
	m_timerLabel->stop();
	item2player.clear();
	chat_edit->setEnabled(false);
#ifdef AUDIO_SUPPORT
	Audio::stopBGM();
#endif
	dashboard->hideProgressBar();
	main_window->setStatusBar(nullptr);

	// ── Spine pop-out: cancel all running actions on game freeze ──
#if QSAN_ENABLE_SPINE
	if (_spineActionController) {
		if (Self) _spineActionController->cancelAction(Self->objectName());
		foreach (Photo *photo, photos) {
			const ClientPlayer *p = photo->getPlayer();
			if (p) _spineActionController->cancelAction(p->objectName());
		}
	}
#endif
}

void RoomScene::_cancelAllFocus()
{
	foreach (Photo*photo,photos){
		photo->hideProgressBar();
		if(photo->getPlayer()->getPhase()==Player::NotActive)
			photo->setFrame(Photo::S_FRAME_NO_FRAME);
	}
}

void RoomScene::moveFocus(const QStringList&players,Countdown countdown,int command)
{
	_cancelAllFocus();
	foreach (QString player,players){
		Photo*photo = name2photo.value(player, nullptr);
		if(photo){
			if(ServerInfo.OperationTimeout>0&&command!=S_COMMAND_NULLIFICATION)
				photo->showProgressBar(countdown);
			else if(photo->getPlayer()->getPhase()==Player::NotActive)
				photo->setFrame(Photo::S_FRAME_RESPONDING);
		}else
			Q_ASSERT(player==Self->objectName());
	}
}

void RoomScene::setEmotion(const QString&who,const QString&emotion)
{
	if(emotion=="chain")
		Sanguosha->playAudioEffect(G_ROOM_SKIN.getPlayerAudioEffectPath(emotion,QString("common")),true);
	else if(emotion.startsWith("weapon/")||emotion.startsWith("armor/")){
		if(Config.value("NoEquipAnim").toBool()) return;
		Sanguosha->playAudioEffect(G_ROOM_SKIN.getPlayerAudioEffectPath(emotion.split("/").last(),QString("equip")));
	}

	Photo*photo = name2photo.value(who, nullptr);
	if(photo){
		photo->setEmotion(emotion,emotion.contains("question"));
	}else if(G_EFFECTS.animationsEnabled()){
		auto showArt = [this,emotion](){
			PixmapAnimation*pma = PixmapAnimation::GetPixmapAnimation(dashboard,emotion);
			if(pma){
				pma->moveBy(0,-dashboard->boundingRect().height()/1.5);
				pma->setZValue(20);
			}
		};
#if !defined(QSAN_XP_LEGACY)
		// FULL plays the emotion's clip when the theme has one; it falls back to the art if it fails.
		if(EmotionVideoItem*video = EmotionVideoItem::play(dashboard,emotion,showArt)){
			video->moveBy(0,-dashboard->boundingRect().height()/1.5);
			video->setZValue(20);
			return;
		}
#endif
		showArt();
	}else{
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
	}
}

void RoomScene::changeTableBg(const QString&tableBg)
{
	QPixmap pixmap = G_ROOM_SKIN.getPixmap(tableBg);
	if(pixmap.width()==1||pixmap.height()==1){
		// we treat this condition as error and do not use it
	} else {
		m_tableBgPixmapOrig = pixmap;
		m_tableBgPixmap = scaledPixmapForDevice(pixmap,
			QSize(m_tablew, m_tableh + _m_roomLayout->m_photoDashboardPadding),
			m_pixmapDeviceScale);
		m_tableBg->setPixmap(m_tableBgPixmap);
	}
}

void RoomScene::applyThemedText()
{
	chat_box->setStyleSheet(QString("QTextEdit { color: %1;}").arg(ThemePacks::color(QStringLiteral("table-text"), UiConfig.TextEditColor).name()));
	log_box->setTextColor(ThemePacks::color(QStringLiteral("log-text"), UiConfig.TextEditColor));
	// Without a "log-box-bg" theme slot or skin key the log keeps the global QTextEdit border.
	const QString logBorder = G_ROOM_SKIN.getSlotFileName(QStringLiteral("log-box-bg"));
	log_box->setStyleSheet(logBorder.isEmpty() ? QString()
		: QStringLiteral("QTextEdit#log_box { border-image: url(\"%1\") 10 10 10 10; }").arg(logBorder));
}

void RoomScene::refreshThemedElements(const QString &kind, const QString &id)
{
	applyThemedText();

	// Kingdom and skill backdrops replace tableBg during a game; only take it back when
	// the theme really speaks about the table, or undoes an earlier themed table.
	const bool tableSlotThemed = !ThemePacks::overrideForSlot(QStringLiteral("table-bg")).isEmpty();
	const bool tableTouched = (kind == QLatin1String("slot") && id == QLatin1String("table-bg"))
		|| (kind == QLatin1String("file") && id.startsWith(QLatin1String("image/system/backdrop/"), Qt::CaseInsensitive))
		|| ((kind == QLatin1String("pack") || kind == QLatin1String("reset")) && (m_themedTableBg || tableSlotThemed));
	if (tableTouched) {
		changeTableBg(QSanRoomSkin::S_SKIN_KEY_TABLE_BG);
		m_themedTableBg = tableSlotThemed;
	}

	// Seats, the dashboard and their buttons cache their art; repaint them from the
	// new tables. Cards, emotions and indicator lines pick it up on their next paint.
	if (dashboard)
		dashboard->repaintAll();
	foreach (Photo *photo, photos)
		photo->repaintAll();
	foreach (QSanSkillButton *button, m_skillButtons)
		button->refreshArt();
	update();
}

void RoomScene::showSkillInvocation(const QString&who,const QString&skill_name)
{
	//ClientPlayer*player = ClientInstance->getPlayer(who);
	//if(player&&(player->hasSkill(skill_name,true)||player->hasEquipSkill(skill_name))){
		//const Skill*skill = Sanguosha->getSkill(skill_name);
		//if(skill&&skill->inherits("SPConvertSkill")) return;
		log_box->appendLog("#InvokeSkill",who,QStringList(),"",skill_name);
	//}

	// ── Spine pop-out: trigger Special action on non-attack skill invocation ──
#if QSAN_ENABLE_SPINE
	if (_spineActionController && game_started) {
		bool isLocal = (who == Self->objectName());
		_spineActionController->triggerAction(who, ActionType::Special,
		                                      QList<QPointF>(), isLocal);
	}
#endif
}

void RoomScene::removeLightBox()
{
	PixmapAnimation*pma = qobject_cast<PixmapAnimation*>(sender());
	if(pma){
		removeItem(pma->parentItem());
	} else {
		QPropertyAnimation*animation = qobject_cast<QPropertyAnimation*>(sender());
		QGraphicsTextItem*line = qobject_cast<QGraphicsTextItem*>(animation->targetObject());
		if(line){
			removeItem(line->parentItem());
		} else {
			QSanSelectableItem*line = qobject_cast<QSanSelectableItem*>(animation->targetObject());
			removeItem(line->parentItem());
		}
	}
}

QGraphicsObject*RoomScene::getAnimationObject(const QString&name) const
{
	if(name=="tablePile")
		return m_tablePile;
	if(name==Self->objectName())
		return dashboard;
	return name2photo.value(name);
}

void RoomScene::doMovingAnimation(const QString&name,const QStringList&args)
{
	// The flying Nullification icon is decoration; NONE skips it and the game flow does not wait for it.

	if (!G_EFFECTS.animationsEnabled()) {
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
		return;
	}

	QSanSelectableItem*item = new QSanSelectableItem(QString("image/system/animation/%1.png").arg(name));
	item->setZValue(16);
	addItem(item);

	QGraphicsObject*fromItem = getAnimationObject(args.at(0));
	QGraphicsObject*toItem = getAnimationObject(args.at(1));

	QPointF from = fromItem->scenePos();
	QPointF to = toItem->scenePos();
	if(fromItem==dashboard)
		from.setX(fromItem->boundingRect().width()/2);
	if(toItem==dashboard)
		to.setX(toItem->boundingRect().width()/2);

	QSequentialAnimationGroup*group = new QSequentialAnimationGroup;

	QPropertyAnimation*move = new QPropertyAnimation(item,"pos");
	move->setStartValue(from);
	move->setEndValue(to);
	move->setDuration(G_EFFECTS.scaledDuration(1000));

	QPropertyAnimation*disappear = new QPropertyAnimation(item,"opacity");
	disappear->setEndValue(0.0);
	disappear->setDuration(G_EFFECTS.scaledDuration(1000));

	group->addAnimation(move);
	group->addAnimation(disappear);

	G_EFFECTS.note(VisualEffectsPolicy::AnimationsStarted);
	trackTransientAnimation(group);
	group->start(QAbstractAnimation::DeleteWhenStopped);
	// Always remove the item exactly once, whether it finishes, is destroyed, or its scene closes.
	EffectsCompletion::whenFinished(group, item, [item]() { item->deleteLater(); });
}

void RoomScene::doAppearingAnimation(const QString&name,const QStringList&args)
{
	if (!G_EFFECTS.animationsEnabled()) {
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
		return;
	}

	QSanSelectableItem*item = new QSanSelectableItem(QString("image/system/animation/%1.png").arg(name));
	item->setZValue(16);
	addItem(item);

	QGraphicsObject*fromItem = getAnimationObject(args.at(0));
	QPointF from = fromItem->scenePos();
	if(fromItem==dashboard)
		from.setX(fromItem->boundingRect().width()/2);
	item->setPos(from);

	QPropertyAnimation*disappear = new QPropertyAnimation(item,"opacity");
	disappear->setEndValue(0.0);
	disappear->setDuration(G_EFFECTS.scaledDuration(1000));

	G_EFFECTS.note(VisualEffectsPolicy::AnimationsStarted);
	trackTransientAnimation(disappear);
	disappear->start(QAbstractAnimation::DeleteWhenStopped);
	EffectsCompletion::whenFinished(disappear, item, [item]() { item->deleteLater(); });
}

void RoomScene::doLightboxAnimation(const QString&,const QStringList&args)
{
	// The lightbox is removed when the animation finishes; do not create it under NONE, when no animation can clear it.


	if (!G_EFFECTS.animationsEnabled()) {
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
		return;
	}

	QString word = args.first();
	word = Sanguosha->translate(word);
	QStringList disp_arg = args.value(1,"2000:0").split(":");
	int duration = G_EFFECTS.scaledDuration(disp_arg.first().toInt());
	int pixelSize = disp_arg.last().toInt();

	// Dynamic argument format: duration:pixelSize:arg1:arg2:...
	if (disp_arg.size() > 2) {
		for (int i = 2; i < disp_arg.size(); ++i) {
			QString arg = disp_arg.at(i);
			QString translatedArg = Sanguosha->translate(arg);
			word = word.arg(translatedArg);
		}
	}

	// Image and frame lightboxes only show artwork; text lightboxes still play.
	if ((word.startsWith("image=") || word.startsWith("anim=") || word.startsWith("lani="))
		&& !QSanSkinFactory::isArtworkInstalled())
		return;

	// This hollow outline is only a clipping boundary; extend it beyond
	// sceneRect so its default 1px pen cannot show at high DPI.
	QRectF rect = sceneRect();
	rect.adjust(-50, -50, 50, 50);
	QGraphicsRectItem*lightbox = addRect(rect);

    if(!word.startsWith("skill=")&&!word.startsWith("ghost=")&&!word.startsWith("background=")&&!word.startsWith("spine=")&&!word.startsWith("lani=")){
		lightbox->setBrush(QColor(32,32,32,204));
		lightbox->setZValue(21);
		word = Sanguosha->translate(word);
	}

	if(word.startsWith("lani=")){
		lightbox->setBrush(QColor(32,32,32,100));
	}

	if(word.startsWith("image=")){
		QSanSelectableItem*line = new QSanSelectableItem(word.mid(6));
		addItem(line);

		QRectF line_rect = line->boundingRect();
		line->setParentItem(lightbox);
		line->setPos(m_tableCenterPos-line_rect.center());

		QPropertyAnimation*appear = new QPropertyAnimation(line,"opacity");
		appear->setStartValue(0.0);
		appear->setKeyValueAt(0.7,1.0);
		appear->setEndValue(0.0);

		appear->setDuration(duration);
		trackTransientAnimation(appear);
		appear->start(QAbstractAnimation::DeleteWhenStopped);

		connect(appear,SIGNAL(finished()),line,SLOT(deleteLater()));
		connect(appear,SIGNAL(finished()),this,SLOT(removeLightBox()));
	} else if(word.startsWith("anim=") || word.startsWith("lani=")){
		PixmapAnimation*pma = PixmapAnimation::GetPixmapAnimation(lightbox,word.mid(5));
		if(pma){
			pma->setZValue(22);
			pma->moveBy(-sceneRect().width()*_m_roomLayout->m_infoPlaneWidthPercentage/2,0);
			connect(pma,SIGNAL(finished()),this,SLOT(removeLightBox()));
		} else {
			// If the effect image is missing, there is no animation to remove this
			// translucent lightbox. Clear the box immediately so the table remains visible.





			// nullptr. Only after setPath() became a while loop does this branch actually run.
			qWarning("[RoomScene] lightbox animation '%s' has no frames; removing the lightbox",
				qPrintable(word.mid(5)));
			removeItem(lightbox);
			delete lightbox;
		}
	}
#ifndef Q_OS_WINRT
#if QSAN_ENABLE_QML
    else if(word.startsWith("skill=")){
        // Full-screen QML skill effects run only under FULL. REDUCED / NONE clears the lightbox directly:
        // this rect exists to be covered by the QML overlay; without the overlay it must not remain.
        if (!G_EFFECTS.qmlEffectsEnabled()) {
            G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
            removeItem(lightbox);
            delete lightbox;
            return;
        }
        QString hero = word.mid(6);
        const QString skill = args.value(1,QString());


        QString heroName = hero;
        int skinId = 0;
        if (hero.contains("/")) {
            int lastSlash = hero.lastIndexOf("/");
            QString fileName = hero.mid(lastSlash + 1);
            int dotPos = fileName.lastIndexOf(".");
            if (dotPos > 0) fileName = fileName.left(dotPos);
            int underscorePos = fileName.lastIndexOf("_");
            if (underscorePos > 0) {
                QString suffix = fileName.mid(underscorePos + 1);
                bool isNumber = false;
                int num = suffix.toInt(&isNumber);
                if (isNumber) {
                    skinId = num;
                    fileName = fileName.left(underscorePos);
                }
            }
            heroName = fileName;
        }


        QString qmlPath = "ui-script/animation.qml";
        // This overlay is a viewport widget, so it follows the view's zoom.
        int effectWidth = sceneRect().width() * m_responsiveLayout.viewScale;
        int effectHeight = sceneRect().height() * m_responsiveLayout.viewScale;


        QVariantMap params;
        params.insert("hero",hero);
        params.insert("heroName",Sanguosha->translate(hero));
        params.insert("skinId", skinId);
        params.insert("heroName",Sanguosha->translate(heroName));
        params.insert("skill",Sanguosha->translate(skill));
        params.insert("sceneWidth",effectWidth);
        params.insert("sceneHeight",effectHeight);
        params.insert("tableWidth",m_tableCenterPos.x()*2*m_responsiveLayout.viewScale);




        EmbeddedQmlLoader*embeddedLoader = new EmbeddedQmlLoader(this);
        G_EFFECTS.note(VisualEffectsPolicy::QmlOverlaysCreated);


        connect(embeddedLoader,&EmbeddedQmlLoader::effectFinished,[embeddedLoader,this](){
#ifdef Q_OS_ANDROID

            QPointer<Dashboard> safeDashboard = dashboard;
            if(safeDashboard){
                QTimer::singleShot(300,[safeDashboard](){

                    if(safeDashboard){

                    }
                });
            }
#endif

        });

        connect(embeddedLoader,&EmbeddedQmlLoader::effectError,[embeddedLoader](const QString&){
            embeddedLoader->deleteLater();
        });


        QWidget*parentWidget = nullptr;
        if(!this->views().isEmpty()){
            parentWidget = this->views().first();
        } else {
            parentWidget = main_window;
        }

        bool success = embeddedLoader->loadQmlOverlay(
            parentWidget,
            qmlPath,
            effectWidth,
            effectHeight,
            params
        );

        if(!success)
			embeddedLoader->deleteLater();


        removeItem(lightbox);
        delete lightbox;
    }
    else if(word.startsWith("ghost=")){
        if (!G_EFFECTS.qmlEffectsEnabled()) {
            G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
            removeItem(lightbox);
            delete lightbox;
            return;
        }
        const QString hero = word.mid(6);
        const QString skill = args.value(1,QString());


        QString qmlPath = "ui-script/animation.qml";


        // This overlay is a viewport widget, so it follows the view's zoom.
        int effectWidth = sceneRect().width() * m_responsiveLayout.viewScale;
        int effectHeight = sceneRect().height() * m_responsiveLayout.viewScale;


        QVariantMap params;
        params.insert("hero",hero);
        params.insert("heroName",Sanguosha->translate(hero));
        params.insert("skill",Sanguosha->translate(skill));
        params.insert("sceneWidth",effectWidth);
        params.insert("sceneHeight",effectHeight);
        params.insert("tableWidth",m_tableCenterPos.x()*2*m_responsiveLayout.viewScale);




        EmbeddedQmlLoader*embeddedLoader = new EmbeddedQmlLoader(this);
        G_EFFECTS.note(VisualEffectsPolicy::QmlOverlaysCreated);


        connect(embeddedLoader,&EmbeddedQmlLoader::effectFinished,[embeddedLoader,this](){
#ifdef Q_OS_ANDROID

            QPointer<Dashboard> safeDashboard = dashboard;
            if(safeDashboard){
                QTimer::singleShot(300,[safeDashboard](){

                    if(safeDashboard){

                    }
                });
            }
#endif

        });

        connect(embeddedLoader,&EmbeddedQmlLoader::effectError,[embeddedLoader](const QString&){
            embeddedLoader->deleteLater();
        });


        QWidget*parentWidget = nullptr;
        if(!this->views().isEmpty()){
            parentWidget = this->views().first();
        } else {
            parentWidget = main_window;
        }

        bool success = embeddedLoader->loadQmlOverlay(
            parentWidget,
            qmlPath,
            effectWidth,
            effectHeight,
            params,
            true
        );

        if(!success)
            embeddedLoader->deleteLater();


        removeItem(lightbox);
        delete lightbox;
    }
#else
    else if (word.startsWith("skill=") || word.startsWith("ghost=")) {
        G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
        removeItem(lightbox);
        delete lightbox;
        return;
    }
#endif
#if QSAN_ENABLE_SPINE
    else if(word.startsWith("spine=")){
        // Render Spine full-screen effects as QGraphicsItems; FitView already uses QOpenGLWidget, and Qt 5 does not support nested QOpenGLWidgets.



        // REDUCED and NONE skip Spine item creation, resource loading and animation waits.

        if (!G_EFFECTS.spineEnabled()) {
            G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
            removeItem(lightbox);
            delete lightbox;
            return;
        }
        QString spineArg = word.mid(6);
        QString animName;
		QString runtimeVersion;

		int atPos = spineArg.lastIndexOf('@');
		if (atPos > 0) {
			runtimeVersion = spineArg.mid(atPos + 1).trimmed();
			spineArg = spineArg.left(atPos);
		}

        if(spineArg.contains(":")){
            QStringList parts = spineArg.split(":");
            spineArg = parts.at(0);
            animName = parts.at(1);
        }

		qWarning("[RoomScene] spine= branch: spineArg='%s' animName='%s' runtime='%s'",
				 qPrintable(spineArg), qPrintable(animName), qPrintable(runtimeVersion));

        // Make the viewport's GL context current before loading atlas textures.

        QOpenGLWidget *glViewport = nullptr;
        if(!this->views().isEmpty()){
            QGraphicsView *gv = this->views().first();
            glViewport = qobject_cast<QOpenGLWidget*>(gv->viewport());
            if(glViewport){
                glViewport->makeCurrent();
                qWarning("[RoomScene] GL viewport context made current for texture loading");
            }
        }

        if (!glViewport) {
            qWarning("[RoomScene] OpenGL viewport unavailable; skipping Spine animation");
            delete lightbox;
            return;
        }

        SpineGlItem *spineItem = new SpineGlItem();
        G_EFFECTS.note(VisualEffectsPolicy::SpineItemsCreated);
		if (!runtimeVersion.isEmpty())
			spineItem->setRuntimeVersionHint(runtimeVersion);
        addItem(spineItem);
		spineItem->setZValue(9999);

        bool loaded = spineItem->loadSpine(spineArg, animName);

        if(glViewport)
            glViewport->doneCurrent();

        if(loaded){
            _activeSpineItems.append(spineItem);

            QRectF sr = sceneRect();
            spineItem->setRenderRect(sr);
            float cx = (float)(sr.width()  / 2.0);
            float cy = (float)(sr.height() / 2.0);
            spineItem->setSpinePosition(QPointF(cx, cy));

            spineItem->play(false);
            qWarning("[RoomScene] SpineGlItem playing, duration=%.3f",
                     spineItem->animationDuration());

            connect(spineItem, &SpineGlItem::animationFinished, this, [this, spineItem](){
                qWarning("[RoomScene] SpineGlItem animation finished, removing");
                _activeSpineItems.removeAll(spineItem);
                spineItem->stop();
                if(spineItem->scene())
                    spineItem->scene()->removeItem(spineItem);
                spineItem->deleteLater();
            });

            float dur = spineItem->animationDuration();
            if(dur > 0){
                QTimer::singleShot((int)(dur * 1000) + 1000, this, [this, spineItem](){
                    if(spineItem->isPlaying()){
                        qWarning("[RoomScene] SpineGlItem safety timer fired, removing");
                        _activeSpineItems.removeAll(spineItem);
                        spineItem->stop();
                        if(spineItem->scene())
                            spineItem->scene()->removeItem(spineItem);
                        spineItem->deleteLater();
                    }
                });
            }
        } else {
            qWarning("[RoomScene] SpineGlItem loadSpine FAILED for '%s'", qPrintable(spineArg));
            if(spineItem->scene())
                spineItem->scene()->removeItem(spineItem);
            delete spineItem;
        }


        delete lightbox;
        return;
    }
#else
    else if (word.startsWith("spine=")) {
        G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
        removeItem(lightbox);
        delete lightbox;
        return;
    }
#endif
    else if (word.startsWith("background=")) {
        QString bg = word.mid(11);
        QPixmap pixmap = G_ROOM_SKIN.getPixmap("image/system/backdrop/" + bg);
        if (pixmap.width() > 1 && pixmap.height() > 1) {
            m_tableBgPixmapOrig = pixmap;
			m_tableBgPixmap = scaledPixmapForDevice(pixmap,
				QSize(m_tablew, m_tableh + _m_roomLayout->m_photoDashboardPadding),
				m_pixmapDeviceScale);
            m_tableBg->setPixmap(m_tableBgPixmap);
        }
        removeItem(lightbox);
        delete lightbox;
        return;
    }
#endif
	else {
		QFont font = UiConfig.BigFont;
		if(pixelSize > 0) font.setPixelSize(pixelSize);
		QGraphicsTextItem*line = addText(word,font);
		line->setDefaultTextColor(Qt::white);

		QRectF line_rect = line->boundingRect();
		line->setParentItem(lightbox);
		line->setPos(m_tableCenterPos-line_rect.center());

		QPropertyAnimation*appear = new QPropertyAnimation(line,"opacity");
		appear->setStartValue(0.0);
		appear->setKeyValueAt(0.7,1.0);
		appear->setEndValue(0.0);

		appear->setDuration(duration);
		trackTransientAnimation(appear);
		appear->start(QAbstractAnimation::DeleteWhenStopped);

		connect(appear,SIGNAL(finished()),this,SLOT(removeLightBox()));
	}
}

void RoomScene::doHuashen(const QString&,const QStringList&args)
{
	Q_ASSERT(args.length() >= 2);

	QList<CardItem*> generals;
	foreach (QString arg,args.last().split(":")){
		CardItem*item = new CardItem(arg);
		item->setPos(m_tableCenterPos);
		addItem(item);
		generals.append(item);
	}
	CardsMoveStruct move;
	move.to = ClientInstance->getPlayer(args.first());
	move.from_place = Player::DrawPile;
	move.to_place = Player::PlaceSpecial;
	move.to_pile_name = "huashen";

	GenericCardContainer*container = _getGenericCardContainer(Player::PlaceHand,move.to);
	container->addCardItems(generals,move);
}

void RoomScene::showIndicator(const QString&from,const QString&to)
{
	if(from==to||Config.value("NoIndicator").toBool())
		return;

	QGraphicsObject*obj1 = getAnimationObject(from);
	QGraphicsObject*obj2 = getAnimationObject(to);

	if(!obj1||!obj2)
		return;

	QPointF start = obj1->sceneBoundingRect().center();
	QPointF finish = obj2->sceneBoundingRect().center();

	// REDUCED keeps shortened indicator lines so players can see the target; NONE skips these decorative effects.

	if (G_EFFECTS.animationsEnabled()) {
		IndicatorItem*indicator = nullptr;
#if !defined(QSAN_XP_LEGACY)
		// FULL draws the theme's clip along the line; without one it is the plain line.
		if (IndicatorVideoSource *video = indicatorVideo())
			indicator = new VideoIndicatorItem(start,finish,ClientInstance->getPlayer(from),video);
#endif
		if (!indicator)
			indicator = new IndicatorItem(start,finish,ClientInstance->getPlayer(from));
		indicator->setPos(qMin(start.x(),finish.x()),qMin(start.y(),finish.y()));
		indicator->setZValue(INT_MAX);

		addItem(indicator);
		indicator->doAnimation();
	} else {
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
	}


#if QSAN_ENABLE_SPINE
	if (_spineActionController && game_started) {
		bool isLocal = (from == Self->objectName());
		QList<QPointF> targets;
		targets << finish;
		QPointF dir = finish - start;
		double len = qSqrt(dir.x() * dir.x() + dir.y() * dir.y());
		if (len > 0.001) dir /= len;
		_spineActionController->triggerAction(from, ActionType::Attack,
		                                      targets, isLocal, dir);
	}
#endif
}

#if !defined(QSAN_XP_LEGACY)
IndicatorVideoSource *RoomScene::indicatorVideo()
{
	const QString clip = G_EFFECTS.effectVideoEnabled() ? IndicatorVideoSource::clipFile() : QString();
	if (m_indicatorVideo && m_indicatorVideo->fileName() != clip) {
		// The profile dropped below FULL or the theme changed: the old decoder goes away;
		// lines still drawing from it fall back to the plain line.
		m_indicatorVideo->deleteLater();
		m_indicatorVideo = nullptr;
	}
	if (clip.isEmpty())
		return nullptr;
	if (!m_indicatorVideo)
		m_indicatorVideo = new IndicatorVideoSource(clip, this);
	// A clip that failed stays failed: retrying it would reopen the file on every line.
	return m_indicatorVideo->failed() ? nullptr : m_indicatorVideo.data();
}
#endif

void RoomScene::doIndicate(const QString&,const QStringList&args)
{
	showIndicator(args.first(),args.last());
}

void RoomScene::doAnimation(int name,const QStringList&args)
{
	static QMap<AnimateType,AnimationFunc> map;
	if(map.isEmpty()){
		map[S_ANIMATE_NULLIFICATION] =&RoomScene::doMovingAnimation;

		map[S_ANIMATE_FIRE] =&RoomScene::doAppearingAnimation;
		map[S_ANIMATE_LIGHTNING] =&RoomScene::doAppearingAnimation;
		map[S_ANIMATE_ICE] =&RoomScene::doAppearingAnimation;

		map[S_ANIMATE_LIGHTBOX] =&RoomScene::doLightboxAnimation;
		map[S_ANIMATE_HUASHEN] =&RoomScene::doHuashen;
		map[S_ANIMATE_INDICATE] =&RoomScene::doIndicate;
		map[S_ANIMATE_FLOWER] =&RoomScene::doGiftAnimation;
		map[S_ANIMATE_EGG] =&RoomScene::doGiftAnimation;
	}

	static QMap<AnimateType,QString> anim_name;
	if(anim_name.isEmpty()){
		anim_name[S_ANIMATE_NULLIFICATION] = "nullification";

		anim_name[S_ANIMATE_FIRE] = "fire";
		anim_name[S_ANIMATE_LIGHTNING] = "lightning";
		anim_name[S_ANIMATE_ICE] = "ice";

		anim_name[S_ANIMATE_LIGHTBOX] = "lightbox";
		anim_name[S_ANIMATE_HUASHEN] = "huashen";
		anim_name[S_ANIMATE_INDICATE] = "indicate";
		anim_name[S_ANIMATE_FLOWER] = "flower";
		anim_name[S_ANIMATE_EGG] = "egg";
	}

	// These animations only show artwork (gifts and the flying effect images).
	static const QSet<int> artworkOnly = {S_ANIMATE_NULLIFICATION, S_ANIMATE_FIRE, S_ANIMATE_LIGHTNING,
		S_ANIMATE_ICE, S_ANIMATE_FLOWER, S_ANIMATE_EGG};
	if (artworkOnly.contains(name) && !QSanSkinFactory::isArtworkInstalled()) return;

	AnimationFunc func = map.value((AnimateType)name,nullptr);
	if(func) (this->*func)(anim_name.value((AnimateType)name,""),args);
}

void RoomScene::doGiftAnimation(const QString &gift_type, const QStringList &args)
{
	if (args.size() < 2) return;

	QString from = args.first();
	QString to = args.last();

	if (from == to || Config.value("NoIndicator", false).toBool())
		return;

	QGraphicsObject *obj1 = getAnimationObject(from);
	QGraphicsObject *obj2 = getAnimationObject(to);

	if (!obj1 || !obj2)
		return;

	QPointF start = obj1->sceneBoundingRect().center();
	QPointF finish = obj2->sceneBoundingRect().center();

	if (!G_EFFECTS.animationsEnabled()) {
		G_EFFECTS.note(VisualEffectsPolicy::AnimationsSkipped);
		return;
	}

	GiftItem *gift = new GiftItem(start, finish, gift_type, ClientInstance->getPlayer(from));
	gift->setPos(start);
	gift->setZValue(INT_MAX);

	addItem(gift);
	gift->doAnimation();
}

void RoomScene::onGiftModeActivated(const QString &gift_type)
{
	if (gift_selection_mode) {
		exitGiftSelectionMode();
	}

	gift_selection_mode = true;
	current_gift_type = gift_type;

	gift_highlighted_photos.clear();
	foreach (Photo *photo, photos) {
		const ClientPlayer *player = photo->getPlayer();
		if (player && player != Self) {
			photo->setGiftHighlight(true);
			gift_highlighted_photos.append(photo);
		}
	}

	static bool gift_signals_connected = false;
	if (!gift_signals_connected) {
		foreach (Photo *photo, photos) {
			connect(photo, SIGNAL(giftClicked()), this, SLOT(onPlayerSelectedForGift()));
		}
		gift_signals_connected = true;
	}
}

void RoomScene::onPlayerSelectedForGift()
{
	if (!gift_selection_mode) return;

	Photo *photo = qobject_cast<Photo *>(sender());
	if (!photo) return;

	handleGiftSelection(photo);
}

void RoomScene::handleGiftSelection(Photo *photo)
{
	if (!gift_selection_mode || !photo) return;

	const ClientPlayer *target = photo->getPlayer();
	if (!target || target == Self) return;

	if (!gift_highlighted_photos.contains(photo)) return;

	QString command = QString(".%1 %2").arg(current_gift_type).arg(target->objectName());
	chat_edit->setText(command);
	speak();

	exitGiftSelectionMode();
}

void RoomScene::exitGiftSelectionMode()
{
	if (!gift_selection_mode) return;

	gift_selection_mode = false;
	current_gift_type = QString();

	foreach (Photo *photo, gift_highlighted_photos) {
		if (photo) {
			photo->setGiftHighlight(false);
		}
	}
	gift_highlighted_photos.clear();
}

void RoomScene::showServerInformation()
{
	QDialog*dialog = new QDialog(main_window);
	dialog->setWindowTitle(tr("Server information"));

	QHBoxLayout*layout = new QHBoxLayout;
	ServerInfoWidget*widget = new ServerInfoWidget;
	widget->fill(ServerInfo,Config.HostAddress);
	layout->addWidget(widget);
	dialog->setLayout(layout);

	dialog->show();
}

void RoomScene::surrender()
{
	// Offline games allow voting against AI outside the play phase; network games keep the original timing.
	bool singlePlayer = true;
	foreach(const ClientPlayer *p, ClientInstance->getPlayers()){
		if(p!=Self && p->getState()!="robot"){ singlePlayer=false; break; }
	}
	if(!singlePlayer && Self->getPhase()!=Player::Play){
		QMessageBox::warning(main_window,tr("Warning"),tr("You can only initiate a surrender poll at your play phase!"));
		return;
	}

	QMessageBox::StandardButton button;
	button = QMessageBox::question(main_window,tr("Surrender"),tr("Are you sure to surrender ?"));
	if(button==QMessageBox::Ok||button==QMessageBox::Yes)
		ClientInstance->requestSurrender();
}

void RoomScene::bringToFront(QGraphicsItem*front_item)
{
	if(_m_last_front_item!=nullptr)
		_m_last_front_item->setZValue(_m_last_front_ZValue);
	_m_last_front_item = front_item;
	_m_last_front_ZValue = front_item->zValue();
	if(pindian_box&&front_item!=pindian_box&&pindian_box->isVisible()){
		bringToFront(pindian_box);
		front_item->setZValue(9);
	} else
		front_item->setZValue(10);
}

void RoomScene::revealGeneral(bool self,const QString&general)
{
	if(self)
		self_box->revealGeneral(general);
	else
		enemy_box->revealGeneral(general);
}

void RoomScene::trust()
{
	if(Self->getState()!="trust")
		doCancelButton();
	ClientInstance->trust();
}

void RoomScene::showPindianBox(const QString&from_name,int from_id,const QString&to_name,int to_id,const QString&reason)
{
	pindian_box->setOpacity(0.0);
	pindian_box->setPos(m_tableCenterPos);

	if(reason.isEmpty()) pindian_box->setTitle(tr("pindian"));
	else pindian_box->setTitle(Sanguosha->translate(reason));

	if(pindian_from_card){
		delete pindian_from_card;
		pindian_from_card = nullptr;
	}
	if(pindian_to_card){
		delete pindian_to_card;
		pindian_to_card = nullptr;
	}

	pindian_from_card = new CardItem(Sanguosha->getEngineCard(from_id));
	pindian_from_card->setParentItem(pindian_box);
	pindian_from_card->setPos(QPointF(77.5, 112));
	//pindian_from_card->setFlag(QGraphicsItem::ItemIsMovable,false);
	pindian_from_card->setHomePos(pindian_from_card->pos());
	pindian_from_card->setFootnote(ClientInstance->getPlayerName(from_name));
	//pindian_to_card->showAvatar(ClientInstance->getPlayer(from_name)->getGeneralName());

	pindian_to_card = new CardItem(Sanguosha->getEngineCard(to_id));
	pindian_to_card->setParentItem(pindian_box);
	pindian_to_card->setPos(QPointF(174.5, 112));
	//pindian_to_card->setFlag(QGraphicsItem::ItemIsMovable,false);
	pindian_to_card->setHomePos(pindian_to_card->pos());
	pindian_to_card->setFootnote(ClientInstance->getPlayerName(to_name));
	//pindian_to_card->showAvatar(ClientInstance->getPlayer(to_name)->getGeneralName());

	bringToFront(pindian_box);
	pindian_box->appear();
	// The 444ms is purely presentation time: "wait for the secondary card to flip
	// before reporting the result". NONE uses 0ms directly: the result is still delivered via the event loop, no reentry here.
	QTimer::singleShot(G_EFFECTS.scaledDelay(444),this,SLOT(doPindianAnimation()));
}

void RoomScene::doPindianAnimation()
{
	if(pindian_box->isVisible()&&pindian_from_card){
		QString emotion = pindian_success ? "success" : "no-success";
		// Whether animations are disallowed (NONE) or assets are missing, both paths
		// must still collect the box - this is the spot where "completion callback waits for the animation to finish" is most likely to hang.
		PixmapAnimation*pma = G_EFFECTS.animationsEnabled()
			? PixmapAnimation::GetPixmapAnimation(pindian_from_card,emotion)
			: nullptr;
		if(pma) connect(pma,SIGNAL(finished()),pindian_box,SLOT(disappear()));
		else EffectsCompletion::completeNow(pindian_box,[this](){ pindian_box->disappear(); });
	}
}

static void AddRoleIcon(QMap<QChar,QPixmap>&map,QChar abbreviation,const QString&role)
{
	QPixmap pixmap;
	if (!G_ROOM_SKIN.loadPixmap(pixmap, QString("image/system/roles/small-%1.png").arg(role))) {
		qWarning("Role icon for '%s' is missing; abbreviation '%s' will be skipped.",
			qPrintable(role), qPrintable(QString(abbreviation)));
		return;
	}

	map[abbreviation.toUpper()] = pixmap;

	QSanUiUtils::makeGray(pixmap);
	map[abbreviation.toLower()] = pixmap;
}

void RoomScene::updateRoles(const QString&roles)
{
	m_roleState = roles;
	foreach(QGraphicsItem*item,role_items)
		removeItem(item);

	role_items.clear();
	if(ServerInfo.EnableHegemony) return;

	static QMap<QChar,QPixmap> map;
	// The icons outlive the room, so rebuild them when a later room switched skins.
	static QString mapSkin;
	const QString &skin = QSanSkinFactory::getInstance().getCurrentSkinName();
	if (mapSkin != skin) {
		map.clear();
		mapSkin = skin;
	}
	if(map.isEmpty()){
		foreach (const QString &role, Sanguosha->getAllRegisteredRoles()) {
			QString abbreviation = Sanguosha->getRoleAbbreviation(role);
			if (!abbreviation.isEmpty())
				AddRoleIcon(map, abbreviation.at(0), role);
		}
	}

	const qreal availableWidth = qMax<qreal>(0, m_rolesBox->boundingRect().width() - 12);
	int iconCount = 0;
	foreach (QChar c, roles) {
		if (map.contains(c))
			++iconCount;
	}

	if (iconCount * 21 > availableWidth) {
		QString roleOrder;
		foreach (QChar c, Sanguosha->getRoles(ServerInfo.GameMode)) {
			QChar abbreviation = c.toUpper();
			if (map.contains(abbreviation) && !roleOrder.contains(abbreviation))
				roleOrder.append(abbreviation);
		}
		foreach (QChar c, roles) {
			QChar abbreviation = c.toUpper();
			if (map.contains(abbreviation) && !roleOrder.contains(abbreviation))
				roleOrder.append(abbreviation);
		}

		foreach (QChar abbreviation, roleOrder) {
			int aliveCount = 0;
			foreach (QChar c, roles) {
				if (c == abbreviation)
					++aliveCount;
			}

			// When space is limited, show one icon per role and gray it out if no players remain.
			QGraphicsPixmapItem *item = addPixmap(map.value(aliveCount > 0 ? abbreviation : abbreviation.toLower()));
			qreal itemWidth = item->boundingRect().width();
			if (aliveCount > 1) {
				QGraphicsSimpleTextItem *count = new QGraphicsSimpleTextItem(QString("x%1").arg(aliveCount), item);
				count->setBrush(Qt::white);
				count->setPos(itemWidth - 1, 0);
				itemWidth += count->boundingRect().width() - 1;
			}
			item->setData(0, itemWidth);
			item->setData(1, true);
			role_items << item;
		}
	} else {
		foreach (QChar c,roles){
			if(map.contains(c)){
				QGraphicsPixmapItem*item = addPixmap(map.value(c));
				role_items << item;
			}
		}
	}
	updateRolesBox();
}

void RoomScene::updateRolesBox()
{
	if (!role_items.isEmpty() && role_items.first()->data(1).toBool()) {
		qreal totalWidth = 0;
		foreach (QGraphicsPixmapItem *item, role_items)
			totalWidth += item->data(0).toReal();

		qreal x = (m_rolesBox->boundingRect().width() - totalWidth) / 2;
		foreach (QGraphicsPixmapItem *item, role_items) {
			item->setParentItem(m_rolesBox);
			item->setPos(x, 6);
			x += item->data(0).toReal();
		}
	} else {
	double centerX = m_rolesBox->boundingRect().width()/2;
	int n = role_items.length();
	for (int i = 0;i < n;i++){
		QGraphicsPixmapItem*item = role_items[i];
		item->setParentItem(m_rolesBox);
		item->setPos(21*(i-n/2)+centerX,6);
	}
	}
	m_pileCardNumInfoTextBox->setPos(0,35);
	fitPileInfoText();
}

// The roles box has room for one text line; a wrapped tail (e.g. 「第N轮」) would sit under the log box.
// Shrink the text until its first line fits the box width.
void RoomScene::fitPileInfoText()
{
	const qreal boxWidth = m_rolesBox->boundingRect().width();
	QTextDocument *doc = m_pileCardNumInfoTextBox->document();
	qreal scale = 1.0;
	doc->setTextWidth(-1);
	(void)doc->size(); // forces the layout so the first line can be measured
	const QTextLayout *layout = doc->firstBlock().layout();
	if (boxWidth > 0 && layout && layout->lineCount() > 0) {
		const qreal needed = layout->lineAt(0).naturalTextWidth() + 2 * doc->documentMargin() + 1;
		if (needed > boxWidth)
			scale = qMax<qreal>(0.6, boxWidth / needed);
	}
	m_pileCardNumInfoTextBox->setScale(scale);
	m_pileCardNumInfoTextBox->setTextWidth(boxWidth / scale);
}

void RoomScene::appendChatEdit(QString txt)
{
	chat_edit->setText(chat_edit->text()+txt);
	chat_edit->setFocus();
}

void RoomScene::showBubbleChatBox(const QString&who,const QString&line)
{
	if(Config.BubbleChatBoxKeepTime==0) return;
	if(!bubbleChatBoxes.keys().contains(who)){
		BubbleChatBox*bubbleChatBox = new BubbleChatBox(getBubbleChatBoxShowArea(who));
		bubbleChatBox->setArea(getBubbleChatBoxShowArea(who), getBubbleChatBoxBounds(who));
		addItem(bubbleChatBox);
		bubbleChatBox->setZValue(INT_MAX);
		bubbleChatBoxes.insert(who,bubbleChatBox);
	}
	bubbleChatBoxes[who]->setText(line);
}

QRect RoomScene::getBubbleChatBoxShowArea(const QString&who) const
{
	Photo*photo = name2photo.value(who,nullptr);
	if(photo){
		QRectF rect = photo->sceneBoundingRect();
		QPoint center = rect.center().toPoint();
		return QRect(QPoint(center.x(),center.y()-90),G_COMMON_LAYOUT.m_bubbleChatBoxShowAreaSize);
	} else {
		QRectF rect = dashboard->getAvatarAreaSceneBoundingRect();
		return QRect(QPoint(rect.left()+45,rect.top()-20),G_COMMON_LAYOUT.m_bubbleChatBoxShowAreaSize);
	}
}

QRectF RoomScene::getBubbleChatBoxBounds(const QString&who) const
{
	// Bubbles stay inside the room, off its padding frame.
	const int padding = _m_roomLayout->m_scenePadding;
	QRectF bounds = sceneRect().adjusted(padding, padding, -padding, -padding);
	if(!name2photo.contains(who)){
		// The self bubble sits on the portrait. The chat input row is right above the portrait,
		// so the bubble starts below it instead of covering 发/表/语/花/蛋.
		bounds.setTop(qMax(bounds.top(), dashboard->getAvatarAreaSceneBoundingRect().top()));
	}
	return bounds;
}

void RoomScene::setChatBoxVisible(bool show)
{
	if(show){
		chat_box_widget->show();
		chat_edit->show();
		chat_widget->show();
		log_box->resize(m_logSizeWithChat);
	} else {
		chat_box_widget->hide();
		chat_edit->hide();
		chat_widget->hide();
		log_box->resize(m_logSizeWithoutChat);
	}
	// The ten-foot log column has no chat under it; keep its own height, or the
	// legacy "without chat" height runs it down over the dashboard.
	if (m_responsiveEnabled && m_responsiveLayout.valid
		&& m_responsiveLayout.profile == RoomLayoutEngine::Profile::TenFoot
		&& m_responsiveLayout.logRect.isValid())
		log_box->resize(m_responsiveLayout.logRect.size().toSize());
}

void RoomScene::setChatBoxVisibleSlot()
{
	setChatBoxVisible(!chat_box_widget->isVisible());
}

void RoomScene::pause()
{
	if(!Self||!Self->isOwner()||ClientInstance->getPlayers().length() < Sanguosha->getPlayerCount(ServerInfo.GameMode)) return;
	foreach (const ClientPlayer*p,ClientInstance->getPlayers()){
		if(p!=Self&&p->isAlive()&&p->getState()!="robot")
			return;
	}
	bool paused = pausing_text->isVisible();
	QSanProtocol::PausePayload payload;
	payload.paused = !paused;
	ClientInstance->notifyServer(S_COMMAND_PAUSE, payload.toVariant());
}

void RoomScene::addRobot()
{
	int left = Sanguosha->getPlayerCount(ServerInfo.GameMode)-ClientInstance->getPlayerCount();
	if(left==1){
		ClientInstance->addRobot(1);
	} else {
		QMenu*menu = m_add_robot_menu;
		menu->clear();
		menu->setTitle(tr("Add robots"));

		for (int i = 1;i <= left;i++){
			QAction*action = menu->addAction(tr("%1 robots").arg(i));
			action->setData(i);
			connect(action,SIGNAL(triggered()),this,SLOT(doAddRobotAction()));
		}

		QPointF posf = QCursor::pos();
		menu->popup(QPoint(posf.x(),posf.y()));
	}
}

void RoomScene::doAddRobotAction()
{
	int num = 1;
	QAction*action = qobject_cast<QAction*>(sender());
	if(action) num = action->data().toInt();

	ClientInstance->addRobot(num);
}

void RoomScene::fillRobots()
{
	ClientInstance->addRobot(-1);
}

void RoomScene::updateVolumeConfig()
{
	if(!game_started) return;
	if(Config.BGMVolume>0){
		// start playing background music
		QString bgMusicPath = Config.value("BackgroundMusic","audio/system/background.ogg").toString();
#ifdef AUDIO_SUPPORT
		bool modified = bgMusicPath!=_m_bgMusicPath;
		if(modified){
			_m_bgMusicPath = bgMusicPath;
			Audio::stopBGM();
		}
		if(modified||!_m_bgEnabled)
			Audio::playBGM(_m_bgMusicPath);
		Audio::setBGMVolume(Config.BGMVolume);
#endif
		_m_bgEnabled = true;
	} else {
#ifdef AUDIO_SUPPORT
		Audio::stopBGM();
#endif
		_m_bgEnabled = false;
	}
}

void RoomScene::redrawDashboardButtons()
{
    for (QSanButton *button : {ok_button, cancel_button, discard_button, trust_button})
        button->setActionText(QString());
	ok_button->redraw();
	ok_button->setCellRect(G_DASHBOARD_LAYOUT.m_confirmButtonArea);

	cancel_button->redraw();
	cancel_button->setCellRect(G_DASHBOARD_LAYOUT.m_cancelButtonArea);

	discard_button->redraw();
	discard_button->setCellRect(G_DASHBOARD_LAYOUT.m_discardButtonArea);

	trust_button->redraw();
	trust_button->setCellRect(G_DASHBOARD_LAYOUT.m_trustButtonArea);
}

void RoomScene::layoutDashboardButtons(const RoomLayoutEngine::DashboardGeometry &geometry)
{
    // Reuse the canonical buttons: eligibility, timeout and keyboard actions are unchanged.
    ok_button->setActionText(tr("確定"));
    cancel_button->setActionText(tr("取消"));
    ok_button->setRect(geometry.confirmRect.toRect());
    cancel_button->setRect(geometry.cancelRect.toRect());
    discard_button->setActionText(tr("結束"));
    trust_button->setActionText(tr("托管"));
    discard_button->setRect(geometry.finishRect.toRect());
    trust_button->setRect(geometry.trustRect.toRect());
}

PromptInfoItem::PromptInfoItem(QGraphicsItem*parent)
	: QGraphicsTextItem(parent)
{
}

void PromptInfoItem::setHtml(const QString&painter)
{
	QGraphicsTextItem::setHtml(painter);
	setPos(325-boundingRect().width()/2,30);
	setDocument(ClientInstance->getPromptDoc());
}

/*QRectF PromptInfoItem::boundingRect() const
{
	return QRectF(0,0,G_COMMON_LAYOUT.m_promptInfoSize.width(),
		G_COMMON_LAYOUT.m_promptInfoSize.height());
}

void PromptInfoItem::paint(QPainter*painter,const QStyleOptionGraphicsItem*,QWidget*)
{
	// Trim leading and trailing whitespace.
	QString text = toPlainText();
	if(!text.isEmpty()){
		QStringList texts;
		foreach (const QString&plainText,text.split("\n"))
			texts.append(plainText.trimmed());
		text = texts.join("\n");

		// Replace suit glyphs with text because the TTF font cannot render them.
		text.replace(Sanguosha->translate("spade_char"),Sanguosha->translate("spade"));
		text.replace(Sanguosha->translate("club_char"),Sanguosha->translate("club"));
		text.replace(Sanguosha->translate("heart_char"),Sanguosha->translate("heart"));
		text.replace(Sanguosha->translate("diamond_char"),Sanguosha->translate("diamond"));

		if(!text.isEmpty()){
			G_COMMON_LAYOUT.m_promptInfoFont.paintText(painter,boundingRect().toRect(),
				(Qt::AlignmentFlag)((int)Qt::AlignHCenter | Qt::AlignBottom | Qt::TextWrapAnywhere),text);
		}
	}
}*/





#if QSAN_ENABLE_SPINE
void RoomScene::registerDynamicSkinForPlayer(const QString &playerName,
                                              const QString &generalName,
                                              bool isPrimary)
{
	if (!_spineActionController || generalName.isEmpty())
		return;

	int skinIndex = Config.value(QString("HeroSkin/%1").arg(generalName), 0).toInt();
	QString resolvedGeneral = Sanguosha->getResourceAlias("heroskin", generalName);

	_spineActionController->registerDynamicSkin(playerName, resolvedGeneral, skinIndex, isPrimary);
}

void RoomScene::registerDynamicSkinsForAllPlayers()
{
	if (!_spineActionController) return;

	// Dashboard (self)
	if (Self) {
		const General *g1 = Self->getGeneral();
		const General *g2 = Self->getGeneral2();
		if (g1) registerDynamicSkinForPlayer(Self->objectName(), g1->objectName(), true);
		if (g2) registerDynamicSkinForPlayer(Self->objectName(), g2->objectName(), false);
	}

	// All photo players (remote)
	foreach (Photo *photo, photos) {
		const ClientPlayer *player = photo->getPlayer();
		if (!player) continue;
		const General *g1 = player->getGeneral();
		const General *g2 = player->getGeneral2();
		if (g1) registerDynamicSkinForPlayer(player->objectName(), g1->objectName(), true);
		if (g2) registerDynamicSkinForPlayer(player->objectName(), g2->objectName(), false);
	}
}

void RoomScene::updateSpineSeatGeometry()
{
	if (!_spineActionController) return;

	// Dashboard (self) — use the avatar area (right frame), not the entire dashboard
	if (Self && dashboard) {
		QRectF rect = dashboard->getAvatarAreaSceneBoundingRect();
		_spineActionController->updateSeatGeometry(
			Self->objectName(), rect.topLeft(), rect.size());
	}

	// Photo players — use the avatar icon rect if available, else photo rect
	foreach (Photo *photo, photos) {
		const ClientPlayer *player = photo->getPlayer();
		if (!player) continue;
		QRectF rect;
		GraphicsPixmapHoverItem *avatarIcon = photo->getAvartarItem();
		if (avatarIcon) {
			rect = avatarIcon->sceneBoundingRect();
		} else {
			rect = photo->sceneBoundingRect();
		}
		_spineActionController->updateSeatGeometry(
			player->objectName(), rect.topLeft(), rect.size());
	}
}
#endif

void RoomScene::showGeneralPileHotkey()
{
    if (Self == nullptr)
        return;
    QStringList available;
    QList<QByteArray> properties = Self->dynamicPropertyNames();
    const QMetaObject *meta = Self->metaObject();
    for (int i = 0; meta != nullptr && i < meta->propertyCount(); ++i)
        properties.append(meta->property(i).name());
    for (const QByteArray &property : properties) {
        const QString tag = QString::fromLatin1(property);
        if (!tag.endsWith(QStringLiteral("_general"), Qt::CaseInsensitive)
            || tag == QLatin1String("yinni_general") || available.contains(tag))
            continue;
        const QStringList generals = Self->property(property).toString()
            .split(QLatin1Char('+'), Qt::SkipEmptyParts);
        if (!generals.isEmpty() && std::all_of(generals.cbegin(), generals.cend(),
                [](const QString &name) { return Sanguosha->getGeneral(name) != nullptr; }))
            available.append(tag);
    }
    if (available.isEmpty())
        return;
    if (available.size() == 1) {
        showGeneralPile(available.first());
        return;
    }
    auto *dialog = new QDialog(main_window);
    dialog->setWindowTitle(tr("Select skill"));
    auto *layout = new QVBoxLayout(dialog);
    for (const QString &tag : available) {
        const QString skill = tag.left(tag.length() - 8);
        auto *button = new QCommandLinkButton(Sanguosha->translate(skill));
        connect(button, &QCommandLinkButton::clicked, this, [this, tag]() {
            showGeneralPile(tag);
        });
        connect(button, &QCommandLinkButton::clicked, dialog, &QDialog::accept);
        layout->addWidget(button);
    }
    dialog->exec();
}

void RoomScene::showGeneralPile(const QString &tag_name) {
	if (Self == nullptr || tag_name.isEmpty())
		return;
	HuashenDialog *dialog = new HuashenDialog(tag_name);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->popup();
}

void RoomScene::onCardActionButtonClicked(const QString &buttonId, int cardId)
{
	CardItem *cardItem = nullptr;
	foreach (CardItem *item, dashboard->getHandCards()) {
		if (item->getId() == cardId) {
			cardItem = item;
			break;
		}
	}

	if (!cardItem)
		return;

	CardActionButton *button = nullptr;
	foreach (CardActionButton *btn, cardItem->getActionButtons()) {
		if (btn->getButtonId() == buttonId) {
			button = btn;
			break;
		}
	}

	if (!button)
		return;

	if (buttonId == "transfer") {
		// Recheck the card action when clicked; a response may have started
		// since the button was rendered during the play phase.
		const Player *player = getCurrentOperationPlayer(dashboard);
		if (ClientInstance->getStatus() != Client::Playing
			|| !Sanguosha->getTransfer()->isAvailable(player, cardItem->getCard())) return;
		int instanceId = 0;
		for (const SkillInstance &instance : player->getSkillInstances()) {
			if (instance.skillName == Sanguosha->getTransfer()->objectName()) {
				instanceId = instance.instanceID;
				break;
			}
		}
		if (instanceId <= 0) return;
		foreach (CardItem *item, dashboard->getHandCards()) {
			foreach (CardActionButton *btn, item->getActionButtons()) {
				if (btn->getButtonId() == "transfer" && btn != button && btn->isDown())
					btn->setState(QSanButton::S_STATE_UP);
			}
		}

		dashboard->startPending(Sanguosha->getTransfer(), instanceId);
		dashboard->unselectAll();
		dashboard->addPending(cardItem);
		dashboard->selectCard(cardItem, true);
		dashboard->updatePending();
		dashboard->adjustCards();
		cancel_button->setEnabled(true);
		return;
	}

	CardActionButton::ActionMode mode = button->getActionMode();
	int luaCallback = button->getLuaCallback();
	QString callbackKey = button->getCallbackKey();

	if (luaCallback != 0) {
		lua_State *L = ClientInstance->getLuaState();
		if (L) {
			LuaLocker locker;
			lua_rawgeti(L, LUA_REGISTRYINDEX, luaCallback);
			lua_pushstring(L, buttonId.toUtf8().constData());
			lua_pushinteger(L, cardId);
			lua_pushinteger(L, mode);
			if (lua_pcall(L, 3, 0, 0) != 0) {
				const QString error = luaErrorWithTraceback(L);
				lua_pop(L, 1);
				qWarning("CardActionButton callback error: %s", qUtf8Printable(error));
			}
		}
	} else if (!callbackKey.isEmpty()) {
		lua_State *L = ClientInstance->getLuaState();
		if (L) {
			LuaLocker locker;
			lua_getglobal(L, "sgs");
			lua_getfield(L, -1, "GetCardActionButtonCallback");
			lua_remove(L, -2);
			lua_pushstring(L, callbackKey.toUtf8().constData());
			if (lua_pcall(L, 1, 1, 0) == 0 && lua_isfunction(L, -1)) {
				lua_pushstring(L, buttonId.toUtf8().constData());
				lua_pushinteger(L, cardId);
				lua_pushinteger(L, mode);
				if (lua_pcall(L, 3, 0, 0) != 0) {
					const QString error = luaErrorWithTraceback(L);
					lua_pop(L, 1);
					qWarning("GetCardActionButtonCallback error: %s", qUtf8Printable(error));
				}
			} else {
				lua_pop(L, 1);
			}
		}
	}
}
