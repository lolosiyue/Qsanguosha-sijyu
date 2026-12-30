#if defined(QSAN_SERVER_CORE_ONLY)
#include "author-session.h"
#include "server-core.h"
#else
#include "server.h"
#endif
#include "protocol/rules-bundle-identity.h"
#include "rules-bundle-exporter.h"
#include "settings.h"
#include "firebase-id-token-verify.h"
#include "room.h"
#include "game-session-controller.h"
#include "game-snapshot-service.h"
#include "headless-replay-session.h"
#include "record-buffer.h"
#include "runtime-paths.h"
#include "card-lifetime-manager.h"
#include "roomthread.h"
#include "engine.h"
#include "build-features.h"
#include "qt-collection-utils.h"
#include "nativesocket.h"
#include "managed-rewind-lab.h"
#include "websocket-gateway.h"
#include "banpair.h"
#include "server-info.h"
#include "server-connection-context.h"
#include "protocol/session/session-payloads.h"
//#include "scenario.h"
#if !defined(QSAN_SERVER_CORE_ONLY)
#include "choosegeneraldialog.h"
#include "collapsible-section.h"
#include "customassigndialog.h"
#include "package.h"
#include "serversetupsession.h"
#endif
#include "miniscenarios.h"
#if !defined(QSAN_SERVER_CORE_ONLY)
#include "skin-bank.h"
#endif
//#include "json.h"
#include "gamerule.h"
#include "game-rng.h"
#if !defined(QSAN_SERVER_CORE_ONLY)
#include "clientstruct.h"
#endif
#include "qtupnpportmapping.h"
#include "defines.h"

#include <memory>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QHashSeed>
#include <QTimer>
#include <QPointer>
#include <QThread>
#include <QCoreApplication>
#include <QElapsedTimer>
#if !defined(QSAN_SERVER_CORE_ONLY)
#include <QScrollArea>
#endif

#include <algorithm>
#include <cstdlib>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

using namespace QSanProtocol;

namespace
{
static bool shutdownTraceEnabled()
{
	return qEnvironmentVariableIsSet("QSAN_XP_SHUTDOWN_TRACE");
}

// A finished Room frees its card clones, Lua states and AI runtime, but glibc keeps
// that heap on its free lists, so each game leaves the process a room's worth larger
// (05p: in-use stays flat while RSS settles near 1.7 GB, versus ~0.8 GB when trimmed).
// Hand it back once the Room is gone.
static void releaseFreedRoomHeap()
{
#if defined(__GLIBC__)
	malloc_trim(0);
#endif
}

// A winner is published before worker-side Lua/statistics cleanup has finished.
// Keep main processing events until every worker stops: deleting the Room on a
// deadline makes its destructor join while a worker can still be waiting on main.
template <typename OnDisposed, typename OnSlowStop>
void disposeRoomWhenStopped(QObject *owner, QPointer<Room> room,
                            OnDisposed onDisposed, OnSlowStop onSlowStop,
                            const std::function<void(Room *)> &beforeDispose = {})
{
    const auto dispose = [owner, onDisposed, beforeDispose](const QPointer<Room> &finishedRoom) {
        if (!finishedRoom) {
            onDisposed();
            return;
        }
        if (beforeDispose) beforeDispose(finishedRoom.data());
        QObject::connect(finishedRoom.data(), &QObject::destroyed, owner,
            [owner, onDisposed]() {
                // destroyed precedes QObject child destruction. Continue only
                // after that whole destructor has returned to the event loop.
                QTimer::singleShot(0, owner, onDisposed);
            });
        finishedRoom->deleteLater();
    };
    // Preserve the existing inter-game settling delay.
    QTimer::singleShot(500, owner, [owner, room, dispose, onSlowStop]() {
        if (!room || room->allGameThreadsStopped()) {
            dispose(room);
            return;
        }
        QTimer *pollTimer = new QTimer(owner);
        pollTimer->setInterval(100);
        QObject::connect(pollTimer, &QTimer::timeout, owner,
            [room, pollTimer, dispose, onSlowStop, elapsedMs = 0, warned = false]() mutable {
                if (room && !room->allGameThreadsStopped()) {
                    elapsedMs += pollTimer->interval();
                    if (!warned && elapsedMs >= 10000) {
                        warned = true;
                        onSlowStop();
                    }
                    return;
                }
                pollTimer->stop();
                pollTimer->deleteLater();
                dispose(room);
            });
        pollTimer->start();
    });
}

// A QAbstractSocket may only be touched from the thread that owns it. Server
// and the sockets it accepts both live on the main thread today, so this is a
// direct call in practice; routing every teardown through it keeps the rule the
// same one ServerPlayer::disconnectSocketFromOwnerThread() enforces, so a
// caller arriving from a room thread cannot corrupt the socket's notifiers.
void disconnectSocketFromOwnerThread(ClientSocket *socket)
{
	if (socket == nullptr)
		return;
	if (QThread::currentThread() == socket->thread())
		socket->disconnectFromHost();
	else
		QMetaObject::invokeMethod(socket, "disconnectFromHost", Qt::QueuedConnection);
}

class RoomInitializationThread final : public QThread
{
public:
	RoomInitializationThread(RoomRuntime *runtime, QThread *returnThread, QObject *parent)
		: QThread(parent), m_runtime(runtime), m_returnThread(returnThread)
	{
		// Shutdown diagnostics must identify the thread holding the card-lifetime scope.
		setObjectName(QStringLiteral("RoomInitializationThread"));
	}

	bool runtimeReady() const { return m_runtimeReady; }
	QString errorString() const { return m_error; }

protected:
	void run() override
	{
		QElapsedTimer totalTimer;
		totalTimer.start();
		m_runtime->logInitializationPhase("worker_total", "begin");
		GameRng::Binding rngBinding(m_runtime->rng());
		m_runtimeReady = m_runtime->initialize(&m_error);

		m_runtime->logInitializationPhase("handoff", "begin");
		QElapsedTimer handoffTimer;
		handoffTimer.start();
		QString handoffError;
		if (!m_runtime->definitions().moveOwnedObjectsToThread(m_returnThread, &handoffError)) {
			m_runtime->logInitializationPhase("handoff", "failed", handoffTimer.elapsed());
			qFatal("Room definition QObject handoff failed: %s", qUtf8Printable(handoffError));
		}
		// Definitions have returned to the canonical owner; transfer remaining
		// Lua-held Cards and refresh their lifetime-manager affinity snapshots.
		if (!globalCardLifetimeManager().handoffInitializedDomain(
			m_runtime, m_returnThread, &handoffError)) {
			m_runtime->logInitializationPhase("handoff", "failed", handoffTimer.elapsed());
			qFatal("Room initialization Card handoff failed: %s", qUtf8Printable(handoffError));
		}
		m_runtime->logInitializationPhase("handoff", "end", handoffTimer.elapsed());
		m_runtime->logInitializationPhase("worker_total", m_runtimeReady ? "end" : "failed",
			totalTimer.elapsed());
	}

private:
	RoomRuntime *m_runtime;
	QThread *m_returnThread;
	bool m_runtimeReady = false;
	QString m_error;
};

SetupPayload currentSetupPayload()
{
	SetupPayload payload;
	payload.serverName = Config.ServerName;
	payload.gameMode = Config.GameMode.mode_id;
	if (payload.gameMode == QLatin1String("02_1v1"))
		payload.gameRuleMode = Config.value("1v1/Rule", "2013").toString();
	else if (payload.gameMode == QLatin1String("06_3v3"))
		payload.gameRuleMode = Config.value("3v3/OfficialRule", "2013").toString();
	payload.operationTimeout = Config.OperationNoLimit ? 0 : Config.OperationTimeout;
	payload.nullificationCountdown = Config.NullificationCountDown;
	payload.serverTimeoutGraciousPeriod = Settings::S_SERVER_TIMEOUT_GRACIOUS_PERIOD;
	payload.banPackages = Sanguosha->getBanPackages();
	payload.randomSeat = Config.RandomSeat;
	payload.enableCheat = Config.EnableCheat;
	payload.freeChoose = Config.EnableCheat && Config.FreeChoose;
	payload.enableSecondGeneral = Config.Enable2ndGeneral;
	payload.enableHegemony = Config.EnableHegemony;
	payload.enableMeleeMode = Config.EnableMeleeMode;
	payload.enableAi = Config.EnableAI;
	payload.disableChat = Config.DisableChat;
	payload.maxHpScheme = Config.MaxHpScheme;
	payload.scheme0Subtraction = Config.Scheme0Subtraction;
	payload.playerCount = Config.GameMode.player_count;
	return payload;
}

}

#if !defined(QSAN_SERVER_DIALOGS_ONLY)
bool Server::sendSetup(ServerPlayer *player, QString *error, RecordBuffer *recordOnly)
{
	if (player == nullptr)
		return false;
	ProtocolMessage message;
	message.type = ProtocolMessageType::Notification;
	message.source = ProtocolEndpoint::Lobby;
	message.destination = ProtocolEndpoint::Client;
	message.command = S_COMMAND_SETUP;
	message.hasPayload = true;
	SetupPayload payload = currentSetupPayload();
	if (Room *room = player->getRoom()) {
		payload.gameMode = room->getMode();
		payload.playerCount = qMax(Sanguosha->getPlayerCount(payload.gameMode), int(room->getPlayers().size()));
	}
	message.payload = payload.toVariant();
	if (recordOnly)
		return recordOnly->recordMessage(message, error);
	if (player->sendProtocolMessage(message) == 0) {
		if (error != nullptr)
			*error = QStringLiteral("Unable to send typed V2 SETUP");
		return false;
	}
	return true;
}
#endif

#if !defined(QSAN_SERVER_CORE_ONLY)
static QLayout *HLay(QWidget *left, QWidget *right)
{
	QHBoxLayout *layout = new QHBoxLayout;
	layout->addWidget(left);
	layout->addWidget(right);
	return layout;
}

ServerDialog::ServerDialog(QWidget *parent)
	: QDialog(parent), boss_mode_button(nullptr), accept_type(0)
{
	setWindowTitle(tr("Start server"));

#ifdef Q_OS_ANDROID
    // Android: Adjust dialog size based on device type
    QScreen *screen = QApplication::primaryScreen();
    if (screen) {
        QRect screenGeometry = screen->availableGeometry();

        // Detect device type
        bool isTablet = (screenGeometry.width() >= 800 && screenGeometry.height() >= 600) ||
                       (screenGeometry.width() >= 600 && screenGeometry.height() >= 800);

        int width, height;
        if (isTablet) {
            // Tablet: Use 85% of screen
            width = screenGeometry.width() * 0.85;
            height = screenGeometry.height() * 0.85;
        } else {
            // Phone: Use 95% of screen
            width = screenGeometry.width() * 0.95;
            height = screenGeometry.height() * 0.95;
        }

        resize(width, height);
        setMinimumSize(300, 600); // Increased minimum height for package selection tab
        qDebug() << "ServerDialog size:" << QSize(width, height) << "Device:" << (isTablet ? "Tablet" : "Phone");
    } else {
        setMinimumWidth(300);
    }
#else
    setMinimumWidth(300);
#endif

	QTabWidget *tab_widget = new QTabWidget;
	tab_widget->addTab(createBasicTab(), tr("Basic"));
	tab_widget->addTab(createPackageTab(), tr("Game Pacakge Selection"));
	tab_widget->addTab(createAdvancedTab(), tr("Advanced"));
	tab_widget->addTab(createMiscTab(), tr("Miscellaneous"));

#ifdef Q_OS_ANDROID
    // Android: Ensure tab widget uses full width
    tab_widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
#endif

    QVBoxLayout *layout = new QVBoxLayout;
    layout->addWidget(tab_widget);
    layout->addLayout(createButtonLayout());

#ifdef Q_OS_ANDROID
    // Android: Minimize margins to use more space
    layout->setContentsMargins(5, 5, 5, 5);
    layout->setSpacing(5);
#endif

    setLayout(layout);
}

QWidget *ServerDialog::createBasicTab()
{
	server_name_edit = new QLineEdit;
	server_name_edit->setText(Config.ServerName);

	timeout_spinbox = new QSpinBox;
	timeout_spinbox->setMinimum(5);
	timeout_spinbox->setMaximum(60);
	timeout_spinbox->setValue(Config.OperationTimeout);
	timeout_spinbox->setSuffix(tr(" seconds"));
	nolimit_checkbox = new QCheckBox(tr("No limit"));
	nolimit_checkbox->setChecked(Config.OperationNoLimit);
	connect(nolimit_checkbox, SIGNAL(toggled(bool)), timeout_spinbox, SLOT(setDisabled(bool)));

	QHBoxLayout *lay = new QHBoxLayout;
	lay->addWidget(timeout_spinbox);
	lay->addWidget(nolimit_checkbox);
	// add 1v1 banlist edit button
	QPushButton *edit_button = new QPushButton(tr("Banlist ..."));
	edit_button->setFixedWidth(100);
	connect(edit_button, SIGNAL(clicked()), this, SLOT(edit1v1Banlist()));
	lay->addWidget(edit_button);
	QFormLayout *form_layout = new QFormLayout;
	form_layout->addRow(tr("Server name"), server_name_edit);
	form_layout->addRow(tr("Operation timeout"), lay);
	form_layout->addRow(createGameModeBox());

	QWidget *widget = new QWidget;
	widget->setLayout(form_layout);
	return widget;
}

QWidget *ServerDialog::createPackageTab()
{
	disable_lua_checkbox = new QCheckBox(tr("Disable Lua"));
	disable_lua_checkbox->setChecked(Config.DisableLua);
	disable_lua_checkbox->setToolTip(tr("The setting takes effect after reboot"));

	extension_group = new QButtonGroup;
	extension_group->setExclusive(false);

	auto makeCheckbox = [this](const Package *package) {
		QCheckBox *checkbox = new QCheckBox;
		checkbox->setObjectName(package->objectName());
		checkbox->setText(Sanguosha->translate(package->objectName()));
		checkbox->setChecked(
			!Config.BanPackages.contains(package->objectName()) && !package->isForbid());
		checkbox->setEnabled(!package->isForbid());

		QString contents;
		foreach (const General *general, package->findChildren<const General *>()) {
			if (general->isTotallyHidden())
				continue;
			const QString translatedName = general->getBriefName();
			if (contents.contains(translatedName))
				continue;
			contents.append(contents.isEmpty() ? "<b>武将</b>：" : "，");
			contents.append(translatedName);
		}
		if (!contents.isEmpty())
			contents += "<br/><br/>";
		foreach (const Card *card, package->findChildren<const Card *>()) {
			const QString translatedName = Sanguosha->translate(card->objectName());
			if (contents.contains(translatedName))
				continue;
			contents.append(contents.contains("<b>卡牌</b>：") ? "，" : "<b>卡牌</b>：");
			contents.append(translatedName);
		}
		checkbox->setToolTip(contents);
		extension_group->addButton(checkbox);
		return checkbox;
	};

	QVBoxLayout *sectionsLayout = new QVBoxLayout;
	QHash<QString, const Package *> packagesByAdder;
	foreach (const Package *package, Sanguosha->getPackages()) {
		if (!package->adderName().isEmpty())
			packagesByAdder.insert(package->adderName(), package);
	}

	const QMap<QString, QStringList> packageMap = Sanguosha->getPackageMap();
	for (auto it = packageMap.cbegin(); it != packageMap.cend(); ++it) {
		if (it.key() == QStringLiteral("g_special_play"))
			continue;
		CollapsibleSection *section =
			new CollapsibleSection(Sanguosha->translate(it.key()));
		foreach (const QString &adderName, it.value()) {
			const Package *package = packagesByAdder.value(adderName, nullptr);
			if (!package)
				continue;
			section->addPackageCheckbox(makeCheckbox(package));
		}
		if (section->isEmpty())
			delete section;
		else
			sectionsLayout->addWidget(section);
	}

	CollapsibleSection *luaGeneralSection =
		new CollapsibleSection(Sanguosha->translate(QStringLiteral("lua_package")));
	CollapsibleSection *luaCardSection =
		new CollapsibleSection(Sanguosha->translate(QStringLiteral("lua_card")));
	const QStringList luaPackages = Config.value("LuaPackages").toString()
		.split("+", Qt::SkipEmptyParts);
	foreach (const QString &packageName, luaPackages) {
		const Package *package =
			Sanguosha->findChild<const Package *>(packageName);
		if (!package)
			continue;
		QCheckBox *checkbox = makeCheckbox(package);
		if (package->getType() == Package::CardPack)
			luaCardSection->addPackageCheckbox(checkbox);
		else
			luaGeneralSection->addPackageCheckbox(checkbox);
	}
	if (luaGeneralSection->isEmpty())
		delete luaGeneralSection;
	else
		sectionsLayout->addWidget(luaGeneralSection);
	if (luaCardSection->isEmpty())
		delete luaCardSection;
	else
		sectionsLayout->addWidget(luaCardSection);
	sectionsLayout->addStretch();

	QWidget *sectionsContainer = new QWidget;
	sectionsContainer->setLayout(sectionsLayout);

	QScrollArea *scroll = new QScrollArea;
	scroll->setWidget(sectionsContainer);
	scroll->setWidgetResizable(true);
#ifndef Q_OS_ANDROID
	scroll->setMinimumWidth(sectionsContainer->sizeHint().width() + 24);
#endif

	add_god_general = new QCheckBox("加入神将");
	add_god_general->setChecked(Config.AddGodGeneral);
	add_god_general->setToolTip("不启用此项则游戏中不会加入神势力武将");

	general_version_dedup = new QCheckBox("同名武将只保留高版本");
	general_version_dedup->setChecked(Config.GeneralVersionDedup);
	general_version_dedup->setToolTip(
		"三版 > 二版 > 谋攻篇 > 界·OL > 十周年 > 新版 > 手杀 > OL > 翼 > 怀旧 > 基础");

	QHBoxLayout *optionRow = new QHBoxLayout;
	optionRow->addWidget(disable_lua_checkbox);
	optionRow->addWidget(add_god_general);
	optionRow->addWidget(general_version_dedup);
	optionRow->addStretch();

	QVBoxLayout *layout = new QVBoxLayout;
	layout->addLayout(optionRow);
	layout->addWidget(scroll);

	QWidget *widget = new QWidget;
	widget->setLayout(layout);
	return widget;
}

void ServerDialog::setMaxHpSchemeBox()
{
	if (!second_general_checkbox->isChecked()) {
		prevent_awaken_below3_checkbox->setVisible(false);

		scheme0_subtraction_label->setVisible(false);
		scheme0_subtraction_spinbox->setVisible(false);

		return;
	}
	int index = max_hp_scheme_ComboBox->currentIndex();
	if (index == 0) {
		prevent_awaken_below3_checkbox->setVisible(false);

		scheme0_subtraction_label->setVisible(true);
		scheme0_subtraction_spinbox->setVisible(true);
		scheme0_subtraction_spinbox->setValue(Config.value("Scheme0Subtraction", 3).toInt());
		scheme0_subtraction_spinbox->setEnabled(true);
	} else {
		prevent_awaken_below3_checkbox->setVisible(true);
		prevent_awaken_below3_checkbox->setChecked(Config.value("PreventAwakenBelow3", false).toBool());
		prevent_awaken_below3_checkbox->setEnabled(true);

		scheme0_subtraction_label->setVisible(false);
		scheme0_subtraction_spinbox->setVisible(false);
	}
}

QWidget *ServerDialog::createAdvancedTab()
{
	QVBoxLayout *layout = new QVBoxLayout;

	random_seat_checkbox = new QCheckBox(tr("Arrange the seats randomly"));
	random_seat_checkbox->setChecked(Config.RandomSeat);

	enable_cheat_checkbox = new QCheckBox(tr("Enable cheat"));
	enable_cheat_checkbox->setToolTip(tr("This option enables the cheat menu"));
	enable_cheat_checkbox->setChecked(Config.EnableCheat);

	restricted_rewind_lab_checkbox = new QCheckBox(tr("Enable restricted rewind lab (02p; native AI/basic cards only)"));
	restricted_rewind_lab_checkbox->setChecked(false);
	restricted_rewind_lab_checkbox->setToolTip(tr(
		"Opt in to the owner-controlled restricted profile. It uses native AI and standard physical cards, with no general skills or ordinary room modes. It requires 02p, cheat enabled, and AI disabled. Previously revealed information cannot be forgotten; use only in an authorized debug room."));

	free_choose_checkbox = new QCheckBox(tr("Choose generals and cards freely"));
	free_choose_checkbox->setChecked(Config.FreeChoose);
	free_choose_checkbox->setVisible(Config.EnableCheat);

	free_assign_checkbox = new QCheckBox(tr("Assign role and seat freely"));
	free_assign_checkbox->setChecked(Config.value("FreeAssign").toBool());
	free_assign_checkbox->setVisible(Config.EnableCheat);

	free_assign_self_checkbox = new QCheckBox(tr("Assign only your own role"));
	free_assign_self_checkbox->setChecked(Config.FreeAssignSelf);
	free_assign_self_checkbox->setEnabled(free_assign_checkbox->isChecked());
	free_assign_self_checkbox->setVisible(Config.EnableCheat);

	connect(enable_cheat_checkbox, SIGNAL(toggled(bool)), free_choose_checkbox, SLOT(setVisible(bool)));
	connect(enable_cheat_checkbox, SIGNAL(toggled(bool)), free_assign_checkbox, SLOT(setVisible(bool)));
	connect(enable_cheat_checkbox, SIGNAL(toggled(bool)), free_assign_self_checkbox, SLOT(setVisible(bool)));
	connect(free_assign_checkbox, SIGNAL(toggled(bool)), free_assign_self_checkbox, SLOT(setEnabled(bool)));

	pile_swapping_label = new QLabel(tr("Pile-swapping limitation"));
	pile_swapping_label->setToolTip(tr("-1 means no limitations"));
	pile_swapping_spinbox = new QSpinBox;
	pile_swapping_spinbox->setRange(-1, 15);
	pile_swapping_spinbox->setValue(Config.value("PileSwappingLimitation", 5).toInt());

	without_lordskill_checkbox = new QCheckBox(tr("Without Lordskill"));
	without_lordskill_checkbox->setChecked(Config.value("WithoutLordskill", false).toBool());

	sp_convert_checkbox = new QCheckBox(tr("Enable SP Convert"));
	sp_convert_checkbox->setChecked(Config.value("EnableSPConvert", true).toBool());

	maxchoice_spinbox = new QSpinBox;
	maxchoice_spinbox->setRange(3, 21);
	maxchoice_spinbox->setValue(Config.value("MaxChoice", 5).toInt());

	lord_maxchoice_label = new QLabel(tr("Upperlimit for lord"));
	lord_maxchoice_label->setToolTip(tr("-1 means that all lords are available"));
	lord_maxchoice_spinbox = new QSpinBox;
	lord_maxchoice_spinbox->setRange(-1, 15);
	lord_maxchoice_spinbox->setValue(Config.value("LordMaxChoice", -1).toInt());

	nonlord_maxchoice_spinbox = new QSpinBox;
	nonlord_maxchoice_spinbox->setRange(0, 15);
	nonlord_maxchoice_spinbox->setValue(Config.value("NonLordMaxChoice", 2).toInt());

	forbid_same_ip_checkbox = new QCheckBox(tr("Forbid same IP with multiple connection"));
	forbid_same_ip_checkbox->setChecked(Config.ForbidSIMC);

	disable_chat_checkbox = new QCheckBox(tr("Disable chat"));
	disable_chat_checkbox->setChecked(Config.DisableChat);

	second_general_checkbox = new QCheckBox(tr("Enable second general"));
	second_general_checkbox->setChecked(Config.Enable2ndGeneral);

	max_hp_label = new QLabel(tr("Max HP scheme"));
	max_hp_scheme_ComboBox = new QComboBox;
	max_hp_scheme_ComboBox->addItem(tr("Sum - X"));
	max_hp_scheme_ComboBox->addItem(tr("Minimum"));
	max_hp_scheme_ComboBox->addItem(tr("Maximum"));
	max_hp_scheme_ComboBox->addItem(tr("Average"));
	max_hp_scheme_ComboBox->setCurrentIndex(Config.MaxHpScheme);

	prevent_awaken_below3_checkbox = new QCheckBox(tr("Prevent maxhp being less than 3 for awaken skills"));
	prevent_awaken_below3_checkbox->setChecked(Config.PreventAwakenBelow3);
	prevent_awaken_below3_checkbox->setEnabled(max_hp_scheme_ComboBox->currentIndex() != 0);

	scheme0_subtraction_label = new QLabel(tr("Subtraction for scheme 0"));
	scheme0_subtraction_label->setVisible(max_hp_scheme_ComboBox->currentIndex() == 0);
	scheme0_subtraction_spinbox = new QSpinBox;
	scheme0_subtraction_spinbox->setRange(-5, 12);
	scheme0_subtraction_spinbox->setValue(Config.Scheme0Subtraction);
	scheme0_subtraction_spinbox->setVisible(max_hp_scheme_ComboBox->currentIndex() == 0);

	connect(max_hp_scheme_ComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(setMaxHpSchemeBox()));

	hegemony_checkbox = new QCheckBox(tr("Enable Hegemony"));
	hegemony_checkbox->setChecked(Config.EnableHegemony);
	updateButtonEnablility(mode_group->checkedButton());
	connect(mode_group, SIGNAL(buttonClicked(QAbstractButton *)), this, SLOT(updateButtonEnablility(QAbstractButton *)));

	melee_mode_checkbox = new QCheckBox(tr("Enable Melee Mode (Peach as Slash/Jink in late game)"));
	melee_mode_checkbox->setChecked(Config.EnableMeleeMode);

	hegemony_maxchoice_label = new QLabel(tr("Upperlimit for hegemony"));
	hegemony_maxchoice_spinbox = new QSpinBox;
	hegemony_maxchoice_spinbox->setRange(5, 21);
	hegemony_maxchoice_spinbox->setValue(Config.value("HegemonyMaxChoice", 7).toInt());

	reward_first_showing_checkbox = new QCheckBox(tr("Reward the first showing player"));
	reward_first_showing_checkbox->setChecked(Config.value("RewardTheFirstShowingPlayer", true).toBool());

	address_edit = new QLineEdit;
	address_edit->setText(Config.Address);
	address_edit->setPlaceholderText(tr("Public IP or domain"));

	QPushButton *detect_button = new QPushButton(tr("Detect my WAN IP"));
	connect(detect_button, SIGNAL(clicked()), this, SLOT(onDetectButtonClicked()));

	port_edit = new QLineEdit;
	port_edit->setText(QString::number(Config.ServerPort));
	port_edit->setValidator(new QIntValidator(1000, 65535, port_edit));

	checkBoxUpnp = new QCheckBox("启用UPNP端口映射");
	checkBoxUpnp->setChecked(Config.value("serverconfig/upnp",true).toBool());

	checkBoxAddToListServer = new QCheckBox("加入列表服务器");
	checkBoxAddToListServer->setToolTip("让其他人能够通过“查找服务器”功能找到本服务器，只有能被外网访问的服务器才会加入列表中。");
	checkBoxAddToListServer->setChecked(Config.value("serverconfig/addtolistserver",false).toBool());

	layout->addWidget(forbid_same_ip_checkbox);
	layout->addWidget(disable_chat_checkbox);
	layout->addWidget(random_seat_checkbox);
	layout->addLayout(HLay(without_lordskill_checkbox, sp_convert_checkbox));
	layout->addLayout(HLay(lord_maxchoice_label, lord_maxchoice_spinbox));
	layout->addLayout(HLay(new QLabel(tr("Upperlimit for non-lord")), nonlord_maxchoice_spinbox));
	layout->addLayout(HLay(new QLabel(tr("Upperlimit for general")), maxchoice_spinbox));
	layout->addLayout(HLay(pile_swapping_label, pile_swapping_spinbox));
	layout->addWidget(enable_cheat_checkbox);
	layout->addWidget(restricted_rewind_lab_checkbox);
	layout->addWidget(free_choose_checkbox);
	layout->addLayout(HLay(free_assign_checkbox, free_assign_self_checkbox));
	layout->addWidget(second_general_checkbox);
	layout->addLayout(HLay(max_hp_label, max_hp_scheme_ComboBox));
	layout->addLayout(HLay(scheme0_subtraction_label, scheme0_subtraction_spinbox));
	layout->addWidget(prevent_awaken_below3_checkbox);
	layout->addWidget(hegemony_checkbox);
	layout->addWidget(melee_mode_checkbox);
	layout->addLayout(HLay(hegemony_maxchoice_label, hegemony_maxchoice_spinbox));
	layout->addWidget(reward_first_showing_checkbox);
	layout->addLayout(HLay(new QLabel(tr("Address")), address_edit));
	layout->addWidget(detect_button);
	layout->addLayout(HLay(new QLabel(tr("Port")), port_edit));
	layout->addWidget(checkBoxUpnp);
	layout->addWidget(checkBoxAddToListServer);
	layout->addStretch();

	QWidget *widget = new QWidget;
	widget->setLayout(layout);

	max_hp_label->setVisible(Config.Enable2ndGeneral);
	connect(second_general_checkbox, SIGNAL(toggled(bool)), max_hp_label, SLOT(setVisible(bool)));
	max_hp_scheme_ComboBox->setVisible(Config.Enable2ndGeneral);
	connect(second_general_checkbox, SIGNAL(toggled(bool)), max_hp_scheme_ComboBox, SLOT(setVisible(bool)));

	if (Config.Enable2ndGeneral) {
		prevent_awaken_below3_checkbox->setVisible(max_hp_scheme_ComboBox->currentIndex() != 0);
		scheme0_subtraction_label->setVisible(max_hp_scheme_ComboBox->currentIndex() == 0);
		scheme0_subtraction_spinbox->setVisible(max_hp_scheme_ComboBox->currentIndex() == 0);
	} else {
		prevent_awaken_below3_checkbox->setVisible(false);
		scheme0_subtraction_label->setVisible(false);
		scheme0_subtraction_spinbox->setVisible(false);
	}
	connect(second_general_checkbox, SIGNAL(toggled(bool)), this, SLOT(setMaxHpSchemeBox()));

	hegemony_maxchoice_label->setVisible(Config.EnableHegemony);
	connect(hegemony_checkbox, SIGNAL(toggled(bool)), hegemony_maxchoice_label, SLOT(setVisible(bool)));
	hegemony_maxchoice_spinbox->setVisible(Config.EnableHegemony);
	connect(hegemony_checkbox, SIGNAL(toggled(bool)), hegemony_maxchoice_spinbox, SLOT(setVisible(bool)));

	reward_first_showing_checkbox->setVisible(Config.EnableHegemony);
	connect(hegemony_checkbox, SIGNAL(toggled(bool)), reward_first_showing_checkbox, SLOT(setVisible(bool)));

	return widget;
}

QWidget *ServerDialog::createMiscTab()
{
	game_start_spinbox = new QSpinBox;
	game_start_spinbox->setRange(0, 10);
	game_start_spinbox->setValue(Config.CountDownSeconds);
	game_start_spinbox->setSuffix(tr(" seconds"));

	nullification_spinbox = new QSpinBox;
	nullification_spinbox->setRange(5, 15);
	nullification_spinbox->setValue(Config.NullificationCountDown);
	nullification_spinbox->setSuffix(tr(" seconds"));

	minimize_dialog_checkbox = new QCheckBox(tr("Minimize the dialog when server runs"));
	minimize_dialog_checkbox->setChecked(Config.EnableMinimizeDialog);

	surrender_at_death_checkbox = new QCheckBox(tr("Surrender at the time of Death"));
	surrender_at_death_checkbox->setChecked(Config.SurrenderAtDeath);

	luck_card_label = new QLabel(tr("Enable the luck card"));
	//luck_card_label->setToolTip(tr("-1 means no limit"));
	luck_card_spinbox = new QSpinBox;
	luck_card_spinbox->setRange(-1, 10);
	luck_card_spinbox->setValue(Config.value("LuckCardTimes", -1).toInt());
	luck_card_spinbox->setSuffix(QString(" 次"));

	QVBoxLayout *layout = new QVBoxLayout;

	//layout->addLayout(HLay(luck_card_label, luck_card_spinbox));

	QGroupBox *ai_groupbox = new QGroupBox(tr("Artificial intelligence"));
	ai_groupbox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	ai_enable_checkbox = new QCheckBox(tr("Enable AI"));
	ai_enable_checkbox->setChecked(Config.EnableAI);
	jev_persona_ai_checkbox = new QCheckBox(tr("JEV personality for AI seats (max $0.10 per game)"));
	jev_persona_ai_checkbox->setChecked(Config.value("JevPersonaAI", false).toBool());
	jev_persona_ai_checkbox->setToolTip(tr("Lets JEV choose supported robot actions using character and situation. Requires an API key for paid choices. Takes priority over 50-player AI playbooks when both are enabled."));
	jev_persona_ai_checkbox->setEnabled(ai_enable_checkbox->isChecked());
	connect(ai_enable_checkbox, &QCheckBox::toggled, jev_persona_ai_checkbox, &QCheckBox::setEnabled);
	jev_hybrid_50p_checkbox = new QCheckBox(tr("50-player AI playbooks (optional JEV, max $0.10 per game)"));
	jev_hybrid_50p_checkbox->setChecked(Config.value("JevHybrid50P", false).toBool());
	jev_hybrid_50p_checkbox->setToolTip(tr("Runs character playbooks locally. With an API key and HTTPS proxy configured, JEV can assist supported decisions within the per-game budget."));
	jev_style_checkbox = new QCheckBox(tr("Use Markdown play styles with JEV"));
	jev_style_checkbox->setChecked(Config.value("JevUseStrategyMarkdown", false).toBool());
	const auto updateJevHybridAvailability = [this] {
		const auto checked = mode_group->checkedButton();
		jev_hybrid_50p_checkbox->setEnabled(ai_enable_checkbox->isChecked()
			&& checked && checked->objectName() == QStringLiteral("50p"));
		jev_style_checkbox->setEnabled(jev_hybrid_50p_checkbox->isEnabled() && jev_hybrid_50p_checkbox->isChecked());
	};
	connect(jev_hybrid_50p_checkbox, &QCheckBox::toggled, this, updateJevHybridAvailability);
	connect(ai_enable_checkbox, &QCheckBox::toggled, this, updateJevHybridAvailability);
	connect(mode_group, QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked),
		this, updateJevHybridAvailability);
	updateJevHybridAvailability();
	//ai_enable_checkbox->setEnabled(false); // Force to enable AI for disabling it causes crashes!!

	ai_chat_checkbox = new QCheckBox(tr("AI Chat"));
	ai_chat_checkbox->setChecked(Config.value("AIChat", true).toBool());
	ai_chat_checkbox->setEnabled(ai_enable_checkbox->isChecked());
	connect(ai_enable_checkbox, SIGNAL(toggled(bool)), ai_chat_checkbox, SLOT(setEnabled(bool)));

	ai_humanized_checkbox = new QCheckBox("人性化AI");
	ai_humanized_checkbox->setChecked(Config.value("AIHumanized", true).toBool());
	ai_humanized_checkbox->setToolTip(QString("AI开启聊天并出现小概率决策错误，在AI被询问操作时会加入延迟"));
	ai_humanized_checkbox->setEnabled(ai_enable_checkbox->isChecked());
	connect(ai_enable_checkbox, SIGNAL(toggled(bool)), ai_humanized_checkbox, SLOT(setEnabled(bool)));

	ai_delay_spinbox = new QSpinBox;
	ai_delay_spinbox->setMinimum(0);
	ai_delay_spinbox->setMaximum(5000);
	ai_delay_spinbox->setValue(Config.OriginAIDelay);
	ai_delay_spinbox->setSuffix(tr(" millisecond"));
	ai_delay_spinbox->setEnabled(ai_enable_checkbox->isChecked());
	connect(ai_enable_checkbox, SIGNAL(toggled(bool)), ai_delay_spinbox, SLOT(setEnabled(bool)));

	ai_delay_altered_checkbox = new QCheckBox(tr("Alter AI Delay After Death"));
	ai_delay_altered_checkbox->setChecked(Config.AlterAIDelayAD);
	ai_delay_altered_checkbox->setEnabled(ai_enable_checkbox->isChecked());
	connect(ai_enable_checkbox, SIGNAL(toggled(bool)), ai_delay_altered_checkbox, SLOT(setEnabled(bool)));

	ai_delay_ad_spinbox = new QSpinBox;
	ai_delay_ad_spinbox->setMinimum(0);
	ai_delay_ad_spinbox->setMaximum(5000);
	ai_delay_ad_spinbox->setValue(Config.AIDelayAD);
	ai_delay_ad_spinbox->setSuffix(tr(" millisecond"));
	ai_delay_ad_spinbox->setEnabled(ai_delay_altered_checkbox->isChecked());
	connect(ai_delay_altered_checkbox, SIGNAL(toggled(bool)), ai_delay_ad_spinbox, SLOT(setEnabled(bool)));

	//layout->addLayout(HLay(ai_enable_checkbox, ai_chat_checkbox));
	layout->addLayout(HLay(ai_enable_checkbox, ai_humanized_checkbox));
	layout->addWidget(jev_hybrid_50p_checkbox);
	layout->addWidget(jev_persona_ai_checkbox);
	layout->addWidget(jev_style_checkbox);
	layout->addLayout(HLay(new QLabel(tr("AI delay")), ai_delay_spinbox));
	layout->addWidget(ai_delay_altered_checkbox);
	layout->addLayout(HLay(new QLabel(tr("AI delay After Death")), ai_delay_ad_spinbox));

	ai_groupbox->setLayout(layout);

	QVBoxLayout *tablayout = new QVBoxLayout;
	tablayout->addLayout(HLay(new QLabel(tr("Game start count down")), game_start_spinbox));
	tablayout->addLayout(HLay(new QLabel(tr("Nullification count down")), nullification_spinbox));
	tablayout->addLayout(HLay(luck_card_label, luck_card_spinbox));
	tablayout->addWidget(minimize_dialog_checkbox);
	tablayout->addWidget(surrender_at_death_checkbox);
	tablayout->addWidget(ai_groupbox);
	tablayout->addStretch();

	QWidget *widget = new QWidget;
	widget->setLayout(tablayout);
	return widget;
}

void ServerDialog::updateButtonEnablility(QAbstractButton *button)
{
	if (!button) return;
	if (button->objectName().contains("scenario")
		|| button->objectName().contains("mini")
		|| button->objectName().contains("1v1")
		|| button->objectName().contains("1v3")) {
		hegemony_checkbox->setChecked(false);
		hegemony_checkbox->setEnabled(false);
	} else
		hegemony_checkbox->setEnabled(true);

	if (button->objectName().contains("mini")
		||button->objectName()=="02_1v1"
		||button->objectName()=="06_3v3"
		||button->objectName()=="06_XMode"
		||button->objectName()=="04_1v3") {
		mini_scene_button->setEnabled(true);
		second_general_checkbox->setChecked(false);
		second_general_checkbox->setEnabled(false);
	} else {
		second_general_checkbox->setEnabled(true);
		mini_scene_button->setEnabled(false);
	}
	if (boss_mode_button)
		boss_mode_button->setEnabled(button->objectName() == "04_boss");
}

void ServerDialog::updateModeGroupSelection(int index)
{
	QComboBox *combo = qobject_cast<QComboBox *>(sender());
	if (!combo || index < 0)
		return;

	QRadioButton *button = qobject_cast<QRadioButton *>(
		combo->property("modeGroupButton").value<QObject *>());
	if (!button)
		return;

	button->setObjectName(combo->itemData(index).toString());
	button->setChecked(true);
	updateButtonEnablility(button);
	// Changing a grouped mode does not emit QButtonGroup::buttonClicked.
	jev_hybrid_50p_checkbox->setEnabled(ai_enable_checkbox->isChecked()
		&& button->objectName() == QStringLiteral("50p"));
	jev_style_checkbox->setEnabled(jev_hybrid_50p_checkbox->isEnabled() && jev_hybrid_50p_checkbox->isChecked());
}

void BanlistDialog::switchTo(int item)
{
	this->item = item;
	list = lists.at(item);
	if (add2nd) add2nd->setVisible((list->objectName() == "Pairs"));
}

BanlistDialog::BanlistDialog(QWidget *parent, bool view)
	: QDialog(parent), add2nd(nullptr), card_to_ban(nullptr)
{
	setWindowTitle(tr("Select generals that are excluded"));
	setMinimumWidth(455);

	if (ban_list.isEmpty())
		ban_list << "Roles" << "1v1" << "Doudizhu" << "Happy2v2" << "BossMode"
		<< "Hegemony" << "Pairs" << "Cards" << "05_ol" << "06_ol";
	QVBoxLayout *layout = new QVBoxLayout;

	QTabWidget *tab = new QTabWidget;
	layout->addWidget(tab);
	connect(tab, SIGNAL(currentChanged(int)), this, SLOT(switchTo(int)));

	foreach (QString item, ban_list) {
		QWidget *apage = new QWidget;

		list = new QListWidget;
		list->setObjectName(item);

		if (item == "Pairs") {
			foreach(QString banned, BanPair::getAllBanSet().values())
				addGeneral(banned);
			foreach(QString banned, BanPair::getSecondBanSet().values())
				add2ndGeneral(banned);
			foreach(BanPair pair, BanPair::getBanPairSet().values())
				addPair(pair.first, pair.second);
		} else {
			foreach(QString name,  Config.value("Banlist/"+item).toStringList())
				addGeneral(name);
		}

		lists << list;

		QVBoxLayout *vlay = new QVBoxLayout;
		vlay->addWidget(list);
		if (item == "Cards" && !view) {
			vlay->addWidget(new QLabel(tr("Input card pattern to ban:"), this));
			card_to_ban = new QLineEdit(this);
			vlay->addWidget(card_to_ban);
		}
		apage->setLayout(vlay);

		tab->addTab(apage, Sanguosha->translate(item));
	}

	QPushButton *add = new QPushButton(tr("Add ..."));
	QPushButton *remove = new QPushButton(tr("Remove"));
	if (!view) add2nd = new QPushButton(tr("Add 2nd general ..."));
	QPushButton *ok = new QPushButton(tr("OK"));

	connect(ok, SIGNAL(clicked()), this, SLOT(accept()));
	connect(this, SIGNAL(accepted()), this, SLOT(saveAll()));
	connect(remove, SIGNAL(clicked()), this, SLOT(doRemoveButton()));
	connect(add, SIGNAL(clicked()), this, SLOT(doAddButton()));
	if (!view) connect(add2nd, SIGNAL(clicked()), this, SLOT(doAdd2ndButton()));

	QHBoxLayout *hlayout = new QHBoxLayout;
	hlayout->addStretch();
	if (!view) {
		hlayout->addWidget(add2nd);
		add2nd->hide();
		hlayout->addWidget(add);
		hlayout->addWidget(remove);
		list = lists.first();
	}

	hlayout->addWidget(ok);
	layout->addLayout(hlayout);

	setLayout(layout);

	foreach (QListWidget *alist, lists) {
		if (alist->objectName() == "Pairs" || alist->objectName() == "Cards")
			continue;
		alist->setViewMode(QListView::IconMode);
		alist->setDragDropMode(QListView::NoDragDrop);
		alist->setResizeMode(QListView::Adjust);
	}
}

void BanlistDialog::addGeneral(const QString &name)
{
	if (list->objectName() == "Pairs") {
		if (banned_items["Pairs"].contains(name)) return;
		banned_items["Pairs"].append(name);
		QString text = QString(tr("Banned for all: %1")).arg(Sanguosha->translate(name));
		QListWidgetItem *item = new QListWidgetItem(text);
		item->setData(Qt::UserRole, QVariant::fromValue(name));
		list->addItem(item);
	} else if (list->objectName() == "Cards") {
		if (banned_items["Cards"].contains(name)) return;
		banned_items["Cards"].append(name);
		QListWidgetItem *item = new QListWidgetItem(name);
		item->setData(Qt::UserRole, QVariant::fromValue(name));
		list->addItem(item);
	} else {
		foreach (QString general_name, name.split("+")) {
			if (banned_items[list->objectName()].contains(general_name)) continue;
			banned_items[list->objectName()].append(general_name);
			QIcon icon(G_ROOM_SKIN.getGeneralPixmap(general_name, QSanRoomSkin::S_GENERAL_ICON_SIZE_TINY));
			QString text = Sanguosha->translate(general_name);
			QListWidgetItem *item = new QListWidgetItem(icon, text, list);
			item->setSizeHint(QSize(60, 60));
			item->setData(Qt::UserRole, general_name);
		}
	}
}

void BanlistDialog::add2ndGeneral(const QString &name)
{
	foreach (QString general_name, name.split("+")) {
		if (banned_items["Pairs"].contains("+" + general_name)) continue;
		banned_items["Pairs"].append("+" + general_name);
		QString text = QString(tr("Banned for second general: %1")).arg(Sanguosha->translate(general_name));
		QListWidgetItem *item = new QListWidgetItem(text);
		item->setData(Qt::UserRole, QVariant::fromValue(QString("+%1").arg(general_name)));
		list->addItem(item);
	}
}

void BanlistDialog::addPair(const QString &first, const QString &second)
{
	if (banned_items["Pairs"].contains(QString("%1+%2").arg(first, second))
		|| banned_items["Pairs"].contains(QString("%1+%2").arg(second, first))) return;
	banned_items["Pairs"].append(QString("%1+%2").arg(first, second));
	QString trfirst = Sanguosha->translate(first);
	QString trsecond = Sanguosha->translate(second);
	QListWidgetItem *item = new QListWidgetItem(QString("%1 + %2").arg(trfirst, trsecond));
	item->setData(Qt::UserRole, QVariant::fromValue(QString("%1+%2").arg(first, second)));
	list->addItem(item);
}

void BanlistDialog::doAddButton()
{
	if (list->objectName() == "Cards") {
		QString pattern;
		if (card_to_ban) {
			pattern = card_to_ban->text();
			card_to_ban->clear();
		}
		if (!pattern.isEmpty())
			addGeneral(pattern);
	} else {
		FreeChooseDialog *chooser = new FreeChooseDialog("", this,
			(list->objectName() == "Pairs") ? FreeChooseDialog::Pair : FreeChooseDialog::Multi);
		connect(chooser, SIGNAL(general_chosen(QString)), this, SLOT(addGeneral(QString)));
		connect(chooser, SIGNAL(pair_chosen(QString, QString)), this, SLOT(addPair(QString, QString)));
		chooser->exec();
	}
}

void BanlistDialog::doAdd2ndButton()
{
	static FreeChooseDialog *chooser = new FreeChooseDialog("", this, FreeChooseDialog::Multi);
	connect(chooser, SIGNAL(general_chosen(QString)), this, SLOT(add2ndGeneral(QString)));
	chooser->exec();
}

void BanlistDialog::doRemoveButton()
{
	int row = list->currentRow();
	if (row != -1) {
		banned_items[list->objectName()].removeOne(list->item(row)->data(Qt::UserRole).toString());
		delete list->takeItem(row);
	}
}

void BanlistDialog::save()
{
	QSet<QString> banset;

	for (int i = 0; i < list->count(); i++)
		banset << list->item(i)->data(Qt::UserRole).toString();

	QStringList banlist = banset.values();
	Config.setValue(QString("Banlist/%1").arg(ban_list.at(item)), banlist);
}

void BanlistDialog::saveAll()
{
	for (int i = 0; i < lists.length(); i++) {
		switchTo(i);
		save();
	}
	BanPair::loadBanPairs();
}

void ServerDialog::edit1v1Banlist()
{
	static BanlistDialog *dialog = new BanlistDialog(this);
	dialog->exec();
}

QGroupBox *ServerDialog::create1v1Box()
{
	QGroupBox *box = new QGroupBox(tr("1v1 options"));
	box->setEnabled(Config.GameMode.mode_id == "02_1v1");
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	QVBoxLayout *vlayout = new QVBoxLayout;

	QComboBox *officialComboBox = new QComboBox;
	officialComboBox->addItem(tr("Classical"), "Classical");
	officialComboBox->addItem("2013", "2013");
	officialComboBox->addItem(tr("WZZZ"), "WZZZ");

	official_1v1_ComboBox = officialComboBox;

	QString rule = Config.value("1v1/Rule", "2013").toString();
	if (rule == "2013")
		officialComboBox->setCurrentIndex(1);
	else if (rule == "WZZZ")
		officialComboBox->setCurrentIndex(2);

	kof_using_extension_checkbox = new QCheckBox(tr("General extensions"));
	kof_using_extension_checkbox->setChecked(Config.value("1v1/UsingExtension", false).toBool());

	kof_card_extension_checkbox = new QCheckBox(tr("Card extensions"));
	kof_card_extension_checkbox->setChecked(Config.value("1v1/UsingCardExtension", false).toBool());

	vlayout->addLayout(HLay(new QLabel(tr("Rule option")), official_1v1_ComboBox));

	QHBoxLayout *hlayout = new QHBoxLayout;
	hlayout->addWidget(new QLabel(tr("Extension setting")));
	hlayout->addStretch();
	hlayout->addWidget(kof_using_extension_checkbox);
	hlayout->addWidget(kof_card_extension_checkbox);

	vlayout->addLayout(hlayout);
	box->setLayout(vlayout);

	return box;
}

QGroupBox *ServerDialog::create3v3Box()
{
	QGroupBox *box = new QGroupBox(tr("3v3 options"));
	box->setEnabled(Config.GameMode.mode_id == "06_3v3");
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	QVBoxLayout *vlayout = new QVBoxLayout;

	official_3v3_radiobutton = new QRadioButton(tr("Official mode"));

	QComboBox *officialComboBox = new QComboBox;
	officialComboBox->addItem(tr("Classical"), "Classical");
	officialComboBox->addItem("2012", "2012");
	officialComboBox->addItem("2013", "2013");

	official_3v3_ComboBox = officialComboBox;

	QString rule = Config.value("3v3/OfficialRule", "2013").toString();
	if (rule == "2012")
		officialComboBox->setCurrentIndex(1);
	else if (rule == "2013")
		officialComboBox->setCurrentIndex(2);

	QRadioButton *extend = new QRadioButton(tr("Extension mode"));
	QPushButton *extend_edit_button = new QPushButton(tr("General selection ..."));
	extend_edit_button->setEnabled(false);
	connect(extend, SIGNAL(toggled(bool)), extend_edit_button, SLOT(setEnabled(bool)));
	connect(extend_edit_button, SIGNAL(clicked()), this, SLOT(select3v3Generals()));

	exclude_disaster_checkbox = new QCheckBox(tr("Exclude disasters"));
	exclude_disaster_checkbox->setChecked(Config.value("3v3/ExcludeDisasters", true).toBool());

	QComboBox *roleChooseComboBox = new QComboBox;
	roleChooseComboBox->addItem(tr("Normal"), "Normal");
	roleChooseComboBox->addItem(tr("Random"), "Random");
	roleChooseComboBox->addItem(tr("All roles"), "AllRoles");

	role_choose_ComboBox = roleChooseComboBox;

	QString scheme = Config.value("3v3/RoleChoose", "Normal").toString();
	if (scheme == "Random")
		roleChooseComboBox->setCurrentIndex(1);
	else if (scheme == "AllRoles")
		roleChooseComboBox->setCurrentIndex(2);

	vlayout->addLayout(HLay(official_3v3_radiobutton, official_3v3_ComboBox));
	vlayout->addLayout(HLay(extend, extend_edit_button));
	vlayout->addWidget(exclude_disaster_checkbox);
	vlayout->addLayout(HLay(new QLabel(tr("Role choose")), role_choose_ComboBox));
	box->setLayout(vlayout);

	bool using_extension = Config.value("3v3/UsingExtension", false).toBool();
	if (using_extension)
		extend->setChecked(true);
	else
		official_3v3_radiobutton->setChecked(true);

	return box;
}

QGroupBox *ServerDialog::createXModeBox()
{
	QGroupBox *box = new QGroupBox(tr("XMode options"));
	box->setEnabled(Config.GameMode.mode_id == "06_XMode");
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	QComboBox *roleChooseComboBox = new QComboBox;
	roleChooseComboBox->addItem(tr("Normal"), "Normal");
	roleChooseComboBox->addItem(tr("Random"), "Random");
	roleChooseComboBox->addItem(tr("All roles"), "AllRoles");

	role_choose_xmode_ComboBox = roleChooseComboBox;

	QString scheme = Config.value("XMode/RoleChooseX", "Normal").toString();
	if (scheme == "Random")
		roleChooseComboBox->setCurrentIndex(1);
	else if (scheme == "AllRoles")
		roleChooseComboBox->setCurrentIndex(2);

	box->setLayout(HLay(new QLabel(tr("Role choose")), role_choose_xmode_ComboBox));
	return box;
}

QGroupBox *ServerDialog::createGameModeBox()
{
	QGroupBox *mode_box = new QGroupBox(tr("Game mode"));
	mode_group = new QButtonGroup;

	QObjectList item_list;

	// normal modes
	//QString n = "2";
	//QStringList modenames;
	//QRadioButton *button0;
	QMap<QString, GameModeStruct> modes = Sanguosha->getAvailableModes();
#if defined(Q_OS_ANDROID) || defined(QSAN_XP_LEGACY)
    // M1's large-room presentation is available only in the modern desktop GUI.
    // Keep the shared registry intact for protocol/replay metadata.
    modes.remove(QStringLiteral("50p"));
#endif
	QSet<QString> groupedModes;
	QSet<QString> groupNameSet;
	QMapIterator<QString, GameModeStruct> groupIt(modes);
	while (groupIt.hasNext()) {
		groupIt.next();
		QString groupName = Sanguosha->getModeGroup(groupIt.key());
		if (!groupName.isEmpty())
			groupNameSet.insert(groupName);
	}

	QStringList groupNames = groupNameSet.values();
	groupNames.sort();
	foreach (const QString &groupName, groupNames) {
		QStringList modeIds = Sanguosha->getGroupModes(groupName);
		if (modeIds.isEmpty())
			continue;

		QRadioButton *button = new QRadioButton(groupName);
		QComboBox *combo = new QComboBox;
		int selectedIndex = 0;
		foreach (const QString &modeId, modeIds) {
			if (!modes.contains(modeId))
				continue;
			combo->addItem(Sanguosha->getModeName(modeId), modeId);
			groupedModes.insert(modeId);
			if (modeId == Config.GameMode.mode_id)
				selectedIndex = combo->count() - 1;
		}
		if (combo->count() == 0) {
			delete button;
			delete combo;
			continue;
		}

		combo->setCurrentIndex(selectedIndex);
		button->setObjectName(combo->itemData(selectedIndex).toString());
		combo->setProperty("modeGroupButton", QVariant::fromValue((QObject *)button));
		connect(combo, SIGNAL(currentIndexChanged(int)), this, SLOT(updateModeGroupSelection(int)));
		mode_group->addButton(button);
		item_list << HLay(button, combo);
		if (modeIds.contains(Config.GameMode.mode_id))
			button->setChecked(true);
	}

	QMapIterator<QString, GameModeStruct> itor(modes);
	while (itor.hasNext()) {
		itor.next();
		if (groupedModes.contains(itor.key()))
			continue;

		QRadioButton *button = new QRadioButton(Sanguosha->getModeName(itor.key()));
		button->setObjectName(itor.key());
		mode_group->addButton(button);

		if (itor.key() == "02_1v1") {
			QGroupBox *box = create1v1Box();
			connect(button, SIGNAL(toggled(bool)), box, SLOT(setEnabled(bool)));
			item_list << button << box;
		} else if (itor.key() == "06_3v3") {
			QGroupBox *box = create3v3Box();
			connect(button, SIGNAL(toggled(bool)), box, SLOT(setEnabled(bool)));
			item_list << button << box;
		} else if (itor.key() == "06_XMode") {
			QGroupBox *box = createXModeBox();
			connect(button, SIGNAL(toggled(bool)), box, SLOT(setEnabled(bool)));
			item_list << button << box;
		} else if (itor.key() == "04_boss") {
			boss_mode_button = new QPushButton("自定义驱鬼逐邪");//tr("Custom Boss Mode")
			boss_mode_button->setChecked(itor.key() == Config.GameMode.mode_id);
			connect(boss_mode_button, SIGNAL(clicked()), this, SLOT(doBossModeCustomAssign()));
			item_list << HLay(button, boss_mode_button);/*
		} else if (itor.key() == "08_defense") {
			jiange_ComboBox = new QComboBox;
			for (int i = 0; i < 4; i++) {
				QString js = QString("jiange_seat%1").arg(i);
				jiange_ComboBox->addItem(Sanguosha->translate(js), js);
				if(Config.value("jiange_seat", 0).toInt()==i)
					jiange_ComboBox->setCurrentIndex(i);
			}
			item_list << HLay(button, jiange_ComboBox);*/
		} else {
			item_list << button;/*
			if (itor.key().at(1)==n){
				modenames << itor.key();
				button0 = button;
			}else{
				n = itor.key().at(1);
				item_list << button0;
				prevent_ComboBox = new QComboBox;
				foreach (QString name, modenames) {
					prevent_ComboBox->addItem(itor.value(), name);
				}
				item_list << HLay(button0, prevent_ComboBox);
				modenames.clear();
				button0 = button;
			}*/
		}
		button->setChecked(itor.key() == Config.GameMode.mode_id);
	}

	// add scenario modes
	QRadioButton *scenario_button = new QRadioButton(tr("Scenario mode"));
	scenario_button->setObjectName("scenario");
	mode_group->addButton(scenario_button);

	scenario_ComboBox = new QComboBox;
	QStringList names = Sanguosha->getModScenarioNames();
	foreach (QString name, names) {
		QString scenario_name = Sanguosha->translate(name);
		const Scenario *scenario = Sanguosha->getScenario(name);
		int count = scenario->getPlayerCount();
		QString text = tr("%1 (%2 persons)").arg(scenario_name).arg(count);
		scenario_ComboBox->addItem(text, name);
	}

	if (mode_group->checkedButton() == nullptr) {
		int index = names.indexOf(Config.GameMode.mode_id);
		if (index != -1) {
			scenario_button->setChecked(true);
			scenario_ComboBox->setCurrentIndex(index);
		}
	}

	//mini scenes
	QRadioButton *mini_scenes = new QRadioButton(tr("Mini Scenes"));
	mini_scenes->setObjectName("mini");
	mode_group->addButton(mini_scenes);

	mini_scene_ComboBox = new QComboBox;
	int index = -1, stage = qMin(Sanguosha->getMiniSceneCounts(), Config.value("MiniSceneStage", 1).toInt());

	for (int i = 1; i <= stage; i++) {
		QString name = QString(MiniScene::S_KEY_MINISCENE).arg(i);
		QString scenario_name = Sanguosha->translate(name);
		const Scenario *scenario = Sanguosha->getScenario(name);
		int count = scenario->getPlayerCount();
		QString text = tr("%1 (%2 persons)").arg(scenario_name).arg(count);
		mini_scene_ComboBox->addItem(text, name);

		if (name == Config.GameMode.mode_id) index = i - 1;
	}

	if (index >= 0) {
		mini_scene_ComboBox->setCurrentIndex(index);
		mini_scenes->setChecked(true);
	} else if (Config.GameMode.mode_id == "custom_scenario")
		mini_scenes->setChecked(true);

	mini_scene_button = new QPushButton(tr("Custom Mini Scene"));
	connect(mini_scene_button, SIGNAL(clicked()), this, SLOT(doCustomAssign()));

	mini_scene_button->setEnabled(mode_group->checkedButton() ?
		mode_group->checkedButton()->objectName() == "mini" :
		false);

	item_list << HLay(scenario_button, scenario_ComboBox);
	item_list << HLay(mini_scenes, mini_scene_ComboBox);
	item_list << HLay(mini_scenes, mini_scene_button);

	// ============

	QVBoxLayout *left = new QVBoxLayout;
	QVBoxLayout *middle = new QVBoxLayout;
	QVBoxLayout *right = new QVBoxLayout;

	for (int i = 0; i < item_list.length(); i++) {
		QObject *item = item_list.at(i);

		QVBoxLayout *side = i <= 10 ? left : (i <= 17 ? middle : right); // WARNING: Magic Number

		if (item->isWidgetType()) {
			QWidget *widget = qobject_cast<QWidget *>(item);
			side->addWidget(widget);
		} else {
			QLayout *item_layout = qobject_cast<QLayout *>(item);
			side->addLayout(item_layout);
		}
//         if (i == item_list.length() / 2 - 4)
//             side->addStretch();
	}
	left->addStretch();
	middle->addStretch();
	right->addStretch();

	QHBoxLayout *layout = new QHBoxLayout;
	layout->addLayout(left);
	layout->addLayout(middle);
	layout->addLayout(right);

	mode_box->setLayout(layout);

	return mode_box;
}

QLayout *ServerDialog::createButtonLayout()
{
	QHBoxLayout *button_layout = new QHBoxLayout;
	button_layout->addStretch();

	QPushButton *console_button = new QPushButton(tr("PC Console Start"));
	QPushButton *server_button = new QPushButton(tr("Start Server"));
	QPushButton *cancel_button = new QPushButton(tr("Cancel"));

	button_layout->addWidget(console_button);
	button_layout->addWidget(server_button);
	button_layout->addWidget(cancel_button);

	connect(console_button, SIGNAL(clicked()), this, SLOT(onConsoleButtonClicked()));
	connect(server_button, SIGNAL(clicked()), this, SLOT(onServerButtonClicked()));
	connect(cancel_button, SIGNAL(clicked()), this, SLOT(reject()));

	return button_layout;
}

void ServerDialog::onDetectButtonClicked()
{
	QHostInfo vHostInfo = QHostInfo::fromName(QHostInfo::localHostName());
	foreach (QHostAddress address, vHostInfo.addresses()) {
		if (!address.isNull() && address != QHostAddress::LocalHost
			&& address.protocol() == QAbstractSocket::IPv4Protocol) {
			address_edit->setText(address.toString());
			return;
		}
	}
}

void ServerDialog::onConsoleButtonClicked()
{
	if (restricted_rewind_lab_checkbox->isChecked()) {
		QMessageBox::warning(this, tr("Restricted rewind lab"),
			tr("Restricted rewind lab requires a normal TCP server and two clients. Choose Start Server."));
		return;
	}
	accept_type = -1;
	accept();
}

void ServerDialog::onServerButtonClicked()
{
	const QString profileError = restrictedRewindLabValidationError();
	if (!profileError.isEmpty()) {
		QMessageBox::warning(this, tr("Restricted rewind lab"), profileError);
		return;
	}
	accept_type = 1;
	accept();
}

QString ServerDialog::restrictedRewindLabValidationError() const
{
	if (!restricted_rewind_lab_checkbox->isChecked())
		return QString();
	const QAbstractButton *selectedMode = mode_group ? mode_group->checkedButton() : nullptr;
	if (!selectedMode || selectedMode->objectName() != QLatin1String("02p"))
		return tr("Restricted rewind lab requires the 02p game mode.");
	if (!enable_cheat_checkbox->isChecked())
		return tr("Restricted rewind lab requires Enable cheat.");
	if (ai_enable_checkbox->isChecked())
		return tr("Restricted rewind lab requires AI to be disabled.");
	if (!Sanguosha || Sanguosha->getPlayerCount(QStringLiteral("02p")) != 2)
		return tr("Restricted rewind lab requires a two-player 02p mode.");
	return QString();
}

Select3v3GeneralDialog::Select3v3GeneralDialog(QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle(tr("Select generals in extend 3v3 mode"));
	QStringList gs = Config.value("3v3/ExtensionGenerals").toStringList();
	ex_generals = qsanToSet(gs);
	QVBoxLayout *layout = new QVBoxLayout;
	tab_widget = new QTabWidget;
	fillTabWidget();

	QPushButton *ok_button = new QPushButton(tr("OK"));
	connect(ok_button, SIGNAL(clicked()), this, SLOT(accept()));
	QHBoxLayout *hlayout = new QHBoxLayout;
	hlayout->addStretch();
	hlayout->addWidget(ok_button);

	layout->addWidget(tab_widget);
	layout->addLayout(hlayout);
	setLayout(layout);
	setMinimumWidth(550);

	connect(this, SIGNAL(accepted()), this, SLOT(save3v3Generals()));
}

void Select3v3GeneralDialog::fillTabWidget()
{
    static QList<const Package *> packages = Sanguosha->findChildren<const Package *>();
	foreach (const Package *package, packages) {
		if (package->getType() == Package::GeneralPack) {
			QListWidget *list = new QListWidget;
			list->setViewMode(QListView::IconMode);
			list->setDragDropMode(QListView::NoDragDrop);
			fillListWidget(list, package);

			tab_widget->addTab(list, Sanguosha->translate(package->objectName()));
		}
	}
}

void Select3v3GeneralDialog::fillListWidget(QListWidget *list, const Package *pack)
{
	foreach (const General *general, pack->findChildren<const General *>()) {
		if (Sanguosha->isGeneralHidden(general->objectName())) continue;

		QListWidgetItem *item = new QListWidgetItem(list);
		item->setData(Qt::UserRole, general->objectName());
		item->setIcon(QIcon(G_ROOM_SKIN.getGeneralPixmap(general->objectName(), QSanRoomSkin::S_GENERAL_ICON_SIZE_TINY)));

		bool checked = ex_generals.contains(general->objectName());
		if (ex_generals.isEmpty())
			checked = general->objectName() != "yuji"&&(pack->objectName() == "standard" || pack->objectName() == "wind");

		item->setCheckState(checked?Qt::Checked:Qt::Unchecked);
	}

	QAction *action = new QAction(tr("Check/Uncheck all"), list);
	list->addAction(action);
	list->setContextMenuPolicy(Qt::ActionsContextMenu);
	list->setResizeMode(QListView::Adjust);

	connect(action, SIGNAL(triggered()), this, SLOT(toggleCheck()));
}

void ServerDialog::doCustomAssign()
{
	CustomAssignDialog *dialog = new CustomAssignDialog(this);

	connect(dialog, SIGNAL(scenario_changed()), this, SLOT(setMiniCheckBox()));
	dialog->exec();
}

void ServerDialog::doBossModeCustomAssign()
{
	BossModeCustomAssignDialog *dialog = new BossModeCustomAssignDialog(this);
	dialog->config();
}

void ServerDialog::setMiniCheckBox()
{
	mini_scene_ComboBox->setEnabled(false);
}

void Select3v3GeneralDialog::toggleCheck()
{
	QWidget *widget = tab_widget->currentWidget();
	QListWidget *list = qobject_cast<QListWidget *>(widget);

	if (list == nullptr || list->item(0) == nullptr) return;

	bool checked = list->item(0)->checkState() != Qt::Checked;

	for (int i = 0; i < list->count(); i++)
		list->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
}

void Select3v3GeneralDialog::save3v3Generals()
{
	ex_generals.clear();

	for (int i = 0; i < tab_widget->count(); i++) {
		QWidget *widget = tab_widget->widget(i);
		QListWidget *list = qobject_cast<QListWidget *>(widget);
		if (list) {
			for (int j = 0; j < list->count(); j++) {
				QListWidgetItem *item = list->item(j);
				if (item->checkState() == Qt::Checked)
					ex_generals << item->data(Qt::UserRole).toString();
			}
		}
	}

	QStringList list = ex_generals.values();
	QVariant data = QVariant::fromValue(list);
	Config.setValue("3v3/ExtensionGenerals", data);
}

void ServerDialog::select3v3Generals()
{
	static QDialog *dialog = new Select3v3GeneralDialog(this);
	dialog->exec();
}

BossModeCustomAssignDialog::BossModeCustomAssignDialog(QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle("自定义驱鬼逐邪");//tr("Custom boss mode")

	// Difficulty group box
	QGroupBox *box = new QGroupBox(tr("Difficulty options"));
	box->setEnabled(true);
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	QVBoxLayout *boxvlayout = new QVBoxLayout;

	int difficulty = Config.value("BossModeDifficulty", 0).toInt();

	diff_revive_checkBox = new QCheckBox(tr("BMD Revive"));
	diff_revive_checkBox->setToolTip(tr("Tootip of BMD Revive"));
	diff_revive_checkBox->setChecked((difficulty & (1 << GameRule::BMDRevive)) > 0);

	diff_recover_checkBox = new QCheckBox(tr("BMD Recover"));
	diff_recover_checkBox->setToolTip(tr("Tootip of BMD Recover"));
	diff_recover_checkBox->setChecked((difficulty & (1 << GameRule::BMDRecover)) > 0);

	boxvlayout->addLayout(HLay(diff_revive_checkBox, diff_recover_checkBox));

	diff_draw_checkBox = new QCheckBox(tr("BMD Draw"));
	diff_draw_checkBox->setToolTip(tr("Tootip of BMD Draw"));
	diff_draw_checkBox->setChecked((difficulty & (1 << GameRule::BMDDraw)) > 0);

	diff_reward_checkBox = new QCheckBox(tr("BMD Reward"));
	diff_reward_checkBox->setToolTip(tr("Tootip of BMD Reward"));
	diff_reward_checkBox->setChecked((difficulty & (1 << GameRule::BMDReward)) > 0);

	boxvlayout->addLayout(HLay(diff_draw_checkBox, diff_reward_checkBox));

	diff_incMaxHp_checkBox = new QCheckBox(tr("BMD Inc Max HP"));
	diff_incMaxHp_checkBox->setToolTip(tr("Tootip of BMD Inc Max HP"));
	diff_incMaxHp_checkBox->setChecked((difficulty & (1 << GameRule::BMDIncMaxHp)) > 0);

	diff_decMaxHp_checkBox = new QCheckBox(tr("BMD Dec Max HP"));
	diff_decMaxHp_checkBox->setToolTip(tr("Tootip of BMD Dec Max HP"));
	diff_decMaxHp_checkBox->setChecked((difficulty & (1 << GameRule::BMDDecMaxHp)) > 0);

	boxvlayout->addLayout(HLay(diff_incMaxHp_checkBox, diff_decMaxHp_checkBox));

	box->setLayout(boxvlayout);

	// Other settings
	yanluo_checkBox = new QCheckBox("十殿阎罗模式");
	yanluo_checkBox->setToolTip("将四关中出现的Boss改为十殿阎罗，且不受“削弱Boss”影响");
	yanluo_checkBox->setChecked(Config.value("BossYanluo").toBool());

	experience_checkBox = new QCheckBox(tr("Boss Mode Experience Mode"));
	experience_checkBox->setChecked(Config.value("BossModeExp").toBool());

	optional_boss_checkBox = new QCheckBox(tr("Boss Mode Optional Boss"));
	optional_boss_checkBox->setChecked(Config.value("OptionalBoss").toBool());

	endless_checkBox = new QCheckBox(tr("Boss Mode Endless"));
	endless_checkBox->setChecked(Config.value("BossModeEndless").toBool());

	turn_limit_label = new QLabel(tr("Boss Mode Turn Limitation"));
	turn_limit_spinBox = new QSpinBox(this);
	turn_limit_spinBox->setRange(-1, 200);
	turn_limit_spinBox->setValue(Config.value("BossModeTurnLimit", 70).toInt());

	QVBoxLayout *vlayout = new QVBoxLayout;
	vlayout->addWidget(box);
	if (Sanguosha->getPackage("BossYanluo")!=nullptr)
		vlayout->addWidget(yanluo_checkBox);
	vlayout->addWidget(experience_checkBox);
	vlayout->addWidget(optional_boss_checkBox);
	vlayout->addWidget(endless_checkBox);
	vlayout->addLayout(HLay(turn_limit_label, turn_limit_spinBox));

	QPushButton *okButton = new QPushButton(tr("OK"));
	QPushButton *cancelButton = new QPushButton(tr("Cancel"));
	connect(okButton, SIGNAL(clicked()), this, SLOT(accept()));
	connect(cancelButton, SIGNAL(clicked()), this, SLOT(reject()));
	vlayout->addLayout(HLay(okButton, cancelButton));

	setLayout(vlayout);
}

void BossModeCustomAssignDialog::config()
{
	exec();

	if (result() != Accepted)
		return;

	int difficulty = 0;
	if (diff_revive_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDRevive);
	if (diff_recover_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDRecover);
	if (diff_draw_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDDraw);
	if (diff_reward_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDReward);
	if (diff_incMaxHp_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDIncMaxHp);
	if (diff_decMaxHp_checkBox->isChecked())
		difficulty |= (1 << GameRule::BMDDecMaxHp);
	Config.setValue("BossModeDifficulty", difficulty);

	Config.setValue("BossYanluo", yanluo_checkBox->isChecked());
	Config.setValue("BossModeExp", experience_checkBox->isChecked());
	Config.setValue("BossModeEndless", endless_checkBox->isChecked());
	Config.setValue("OptionalBoss", optional_boss_checkBox->isChecked());

	Config.setValue("BossModeTurnLimit", turn_limit_spinBox->value());
}

int ServerDialog::config()
{
	exec();

	if (result() != Accepted) {
		restricted_rewind_lab_checkbox->setChecked(false);
		return 0;
	}

	QVariantMap values;
	values.insert("ServerName", server_name_edit->text());
	values.insert("OperationTimeout", timeout_spinbox->value());
	values.insert("OperationNoLimit", nolimit_checkbox->isChecked());
	values.insert("RandomSeat", random_seat_checkbox->isChecked());
	values.insert("EnableCheat", enable_cheat_checkbox->isChecked());
	values.insert("FreeChoose", free_choose_checkbox->isChecked());
	values.insert("FreeAssign", free_assign_checkbox->isChecked());
	values.insert("FreeAssignSelf", free_assign_self_checkbox->isChecked() && free_assign_checkbox->isEnabled());
	values.insert("ForbidSIMC", forbid_same_ip_checkbox->isChecked());
	values.insert("DisableChat", disable_chat_checkbox->isChecked());
	values.insert("Enable2ndGeneral", second_general_checkbox->isChecked());
	values.insert("EnableHegemony", hegemony_checkbox->isChecked() && hegemony_checkbox->isEnabled());
	values.insert("EnableMeleeMode", melee_mode_checkbox->isChecked());
	values.insert("MaxHpScheme", max_hp_scheme_ComboBox->currentIndex());
	values.insert("Scheme0Subtraction", scheme0_subtraction_spinbox->value());
	values.insert("PreventAwakenBelow3", prevent_awaken_below3_checkbox->isChecked());
	values.insert("Address", address_edit->text());
	values.insert("CountDownSeconds", game_start_spinbox->value());
	values.insert("NullificationCountDown", nullification_spinbox->value());
	values.insert("EnableMinimizeDialog", minimize_dialog_checkbox->isChecked());
	values.insert("EnableAI", ai_enable_checkbox->isChecked());
	values.insert("OriginAIDelay", ai_delay_spinbox->value());
	values.insert("AIDelayAD", ai_delay_ad_spinbox->value());
	values.insert("AlterAIDelayAD", ai_delay_altered_checkbox->isChecked());
	values.insert("ServerPort", port_edit->text().toInt());
	values.insert("DisableLua", disable_lua_checkbox->isChecked());
	values.insert("AddGodGeneral", add_god_general->isChecked());
	values.insert("GeneralVersionDedup", general_version_dedup->isChecked());
	values.insert("SurrenderAtDeath", surrender_at_death_checkbox->isChecked());

	// game mode
	if (mode_group->checkedButton()) {
		QString objname = mode_group->checkedButton()->objectName();
		if (objname == "scenario")
			values.insert("GameMode", scenario_ComboBox->itemData(scenario_ComboBox->currentIndex()).toString());
		else if (objname == "mini") {
			if (mini_scene_ComboBox->isEnabled())
				values.insert("GameMode", mini_scene_ComboBox->itemData(mini_scene_ComboBox->currentIndex()).toString());
			else
				values.insert("GameMode", QStringLiteral("custom_scenario"));
		} else
			values.insert("GameMode", objname);
	}

	values.insert("PileSwappingLimitation", pile_swapping_spinbox->value());
	values.insert("WithoutLordskill", without_lordskill_checkbox->isChecked());
	values.insert("EnableSPConvert", sp_convert_checkbox->isChecked());
	values.insert("MaxChoice", maxchoice_spinbox->value());
	values.insert("LordMaxChoice", lord_maxchoice_spinbox->value());
	values.insert("NonLordMaxChoice", nonlord_maxchoice_spinbox->value());
	values.insert("HegemonyMaxChoice", hegemony_maxchoice_spinbox->value());
	values.insert("RewardTheFirstShowingPlayer", reward_first_showing_checkbox->isChecked());
	values.insert("JevHybrid50P", jev_hybrid_50p_checkbox->isChecked());
	values.insert("JevPersonaAI", jev_persona_ai_checkbox->isChecked());
	values.insert("JevUseStrategyMarkdown", jev_style_checkbox->isChecked());
	values.insert("AIChat", ai_chat_checkbox->isChecked());
	values.insert("AIHumanized", ai_humanized_checkbox->isChecked());
	values.insert("LuckCardTimes", luck_card_spinbox->value());
	values.insert("serverconfig/upnp", checkBoxUpnp->isChecked());
	values.insert("serverconfig/addtolistserver", checkBoxAddToListServer->isChecked());

	values.insert("3v3/UsingExtension", !official_3v3_radiobutton->isChecked());
	values.insert("3v3/RoleChoose", role_choose_ComboBox->itemData(role_choose_ComboBox->currentIndex()).toString());
	values.insert("3v3/ExcludeDisasters", exclude_disaster_checkbox->isChecked());
	values.insert("3v3/OfficialRule", official_3v3_ComboBox->itemData(official_3v3_ComboBox->currentIndex()).toString());
	values.insert("1v1/Rule", official_1v1_ComboBox->itemData(official_1v1_ComboBox->currentIndex()).toString());
	values.insert("1v1/UsingExtension", kof_using_extension_checkbox->isChecked());
	values.insert("1v1/UsingCardExtension", kof_card_extension_checkbox->isChecked());
	values.insert("XMode/RoleChooseX", role_choose_xmode_ComboBox->itemData(role_choose_xmode_ComboBox->currentIndex()).toString());

	QStringList enabledPackages;
	QStringList banPackages;
	foreach (QAbstractButton *checkbox, extension_group->buttons()) {
		if (checkbox->isChecked())
			enabledPackages << checkbox->objectName();
		else
			banPackages << checkbox->objectName();
	}
	values.insert("EnabledPackages", enabledPackages);
	values.insert("BanPackages", banPackages);

	ServerSetupSession::commit(values);
	if (qApp)
		qApp->setProperty("restrictedRewindLabRequested", restricted_rewind_lab_checkbox->isChecked());
	restricted_rewind_lab_checkbox->setChecked(false);
	return accept_type;
}

#endif

#if !defined(QSAN_SERVER_DIALOGS_ONLY)

Server::Server(QObject *parent, const GameSessionConfig &initialSessionConfig,
	InitialRoomPolicy initialRoomPolicy, ServerSocket *injectedSocket)
	: QObject(parent), current(nullptr), created_successfully(false),
      m_authorStandalone(AuthorSession::isActive() || initialSessionConfig.authorStandalone)
{
#ifdef QSAN_XP_LEGACY
	// XP hosting is exclusively owned by QSanguoshaXPServer. Catch any missed
	// GUI entry instead of silently recreating an embedded room/AI runtime.
	if (qApp && qApp->inherits("QApplication"))
		qFatal("XP GUI attempted to construct a Server runtime");
	qInfo("XP server runtime created pid=%lld", QCoreApplication::applicationPid());
#endif
    m_restrictedRewindLab = qApp && qApp->property("restrictedRewindLabRequested").toBool();
    if (qApp) qApp->setProperty("restrictedRewindLabRequested", QVariant());
    if (m_restrictedRewindLab) qInfo("Restricted rewind profile explicitly enabled for this server (native AI 02p)");
	m_uptimeTimer.start();
	if (Config.value("FirebaseAuthEnabled", false).toBool())
		m_firebase = new FirebaseIdTokenVerifier(Config.value("FirebaseProjectId").toString().trimmed(), this);
	m_maintenanceMode = !m_authorStandalone && Config.value("MaintenanceMode", false).toBool();
	connect(this, SIGNAL(server_message(QString)), this, SIGNAL(logMessage(QString)));
	if (injectedSocket != nullptr && !m_authorStandalone) {
		server = injectedSocket;
		server->setParent(this);
	} else {
		server = new NativeServerSocket;
		server->setParent(this);
		if (!m_authorStandalone)
			websocketServer = qsanCreateWebSocketServer();
		if (websocketServer != nullptr)
			websocketServer->setParent(this);
	}
	playerCount = 0;
	m_nextGameSeedIndex = 0;
	if (initialSessionConfig.takeover || initialSessionConfig.workLaunch)
		setNextGameSessionConfig(initialSessionConfig);

	upnpPortMapping=nullptr;
	networkReply=nullptr;
	serverListFirstReg=true;

	//synchronize ServerInfo on the server side to avoid ambiguous usage of Config and ServerInfo
	ServerInfo.parse(Sanguosha->getSetupString());

	if (!m_authorStandalone && initialRoomPolicy == InitialRoomPolicy::Immediate)
		created_successfully = createNewRoom()!=nullptr;

	connect(server, SIGNAL(new_connection(ClientSocket *)), this, SLOT(processNewConnection(ClientSocket *)));
	if (websocketServer != nullptr)
		connect(websocketServer, SIGNAL(new_connection(ClientSocket *)), this, SLOT(processNewConnection(ClientSocket *)));
}

Server::~Server()
{
	if (m_roomPreparationThread && m_roomPreparationThread->isRunning()) {
		// Lua initialization is not safely cancellable. Window shutdown waits for
		// the bounded one-shot worker instead of terminating it with live objects.
		m_roomPreparationThread->wait();
	}
}

void Server::broadcast(const QString &msg)
{
	ChatMessagePayload payload;
	payload.speaker = QStringLiteral("server");
	payload.text = msg;
	foreach(Room *room, rooms)
		room->doBroadcastNotify(S_COMMAND_SPEAK, payload.toVariant());
}

ServerStatusSnapshot Server::statusSnapshot() const
{
	ServerStatusSnapshot snapshot;
	snapshot.uptimeMs = m_uptimeTimer.isValid() ? m_uptimeTimer.elapsed() : 0;
	snapshot.bindAddress = server->listeningAddress();
	snapshot.port = server->listeningPort();
	snapshot.websocketPort = websocketServer ? websocketServer->listeningPort() : 0;
	snapshot.gameMode = Config.GameMode.mode_id;

	const QList<RoomStatusSnapshot> roomItems = roomSnapshots();
	snapshot.roomCount = roomItems.size();
	foreach (const RoomStatusSnapshot &room, roomItems) {
		if (room.state == QLatin1String("playing"))
			++snapshot.gamesRunning;
	}

	const QList<PlayerStatusSnapshot> playerItems = playerSnapshots();
	snapshot.playerCount = playerItems.size();
	foreach (const PlayerStatusSnapshot &player, playerItems) {
		if (player.state == QLatin1String("online") || player.state == QLatin1String("trust"))
			++snapshot.onlineCount;
		if (player.state == QLatin1String("robot"))
			++snapshot.robotCount;
	}

	snapshot.aiEnabled = Config.EnableAI;
	snapshot.luaEnabled = !Config.DisableLua;
	snapshot.maintenance = m_maintenanceMode;
	return snapshot;
}

QList<RoomStatusSnapshot> Server::roomSnapshots() const
{
	QList<RoomStatusSnapshot> snapshots;
	QSet<Room *> seen;
	auto appendRoom = [this, &snapshots, &seen](Room *room, bool disposing) {
		if (!room || seen.contains(room))
			return;
		seen.insert(room);

		RoomStatusSnapshot snapshot;
		snapshot.id = room->getId();
		// The game runs on RoomThread, started by GameSessionController::run(); the
		// Room's own QThread finishes soon after the game starts, so isRunning() alone
		// reports a game in progress as waiting. Check the session state as well.
		snapshot.state = disposing || room->isFinished()
			? QStringLiteral("disposing")
			: ((room->isRunning() || room->hasGameStarted())
				? QStringLiteral("playing") : QStringLiteral("waiting"));
		snapshot.gameMode = room->getMode();
		snapshot.playerCount = room->getPlayers().size();
		snapshot.playerCapacity = snapshot.playerCount + room->getLack();
		if (!disposing) {
			const qint64 createdAt = m_roomCreatedAtMs.value(room, m_uptimeTimer.elapsed());
			snapshot.uptimeMs = qMax<qint64>(0, m_uptimeTimer.elapsed() - createdAt);
		}
		snapshots.append(snapshot);
	};

	foreach (Room *room, rooms)
		appendRoom(room, false);
	foreach (const QPointer<Room> &room, m_disposingRooms)
		appendRoom(room.data(), true);

	std::sort(snapshots.begin(), snapshots.end(),
		[](const RoomStatusSnapshot &left, const RoomStatusSnapshot &right) {
			return left.id < right.id;
		});
	return snapshots;
}

QList<PlayerStatusSnapshot> Server::playerSnapshots() const
{
	QList<PlayerStatusSnapshot> snapshots;
	QSet<ServerPlayer *> seen;
	auto appendPlayer = [&snapshots, &seen](ServerPlayer *player) {
		if (!player || player->objectName().isEmpty() || seen.contains(player))
			return;
		seen.insert(player);

		PlayerStatusSnapshot snapshot;
		snapshot.id = player->objectName();
		snapshot.name = player->screenName();
		snapshot.ip = player->getIp();
		Room *room = player->getRoom();
		if (room)
			snapshot.roomId = room->getId();
		snapshot.state = player->getState();
		snapshots.append(snapshot);
	};

	foreach (Room *room, rooms) {
		if (!room)
			continue;
		foreach (ServerPlayer *player, room->getPlayers())
			appendPlayer(player);
	}
	for (auto it = players.cbegin(); it != players.cend(); ++it)
		appendPlayer(it.value());

	std::sort(snapshots.begin(), snapshots.end(),
		[](const PlayerStatusSnapshot &left, const PlayerStatusSnapshot &right) {
			return left.id < right.id;
		});
	return snapshots;
}

bool Server::kickPlayer(const QString &id, int roomId)
{
	ServerPlayer *player = players.value(id, nullptr);
	if (player && roomId >= 0 && player->getRoom()->getId() != roomId)
		player = nullptr;
	if (!player) {
		foreach (Room *room, rooms) {
			if (!room || (roomId >= 0 && room->getId() != roomId))
				continue;
			foreach (ServerPlayer *candidate, room->getPlayers()) {
				if (candidate && candidate->objectName() == id) {
					player = candidate;
					break;
				}
			}
			if (player)
				break;
		}
	}
	if (!player || (roomId >= 0 && player->getIp().isEmpty()))
		return false;
	player->kick();
	emit server_message(tr("Administrator kicked player %1").arg(id));
	return true;
}

void Server::broadcastAdminMessage(const QString &message)
{
	broadcast(message);
	emit server_message(tr("Administrator broadcast: %1").arg(message));
}

bool Server::setMaintenanceMode(bool enabled)
{
	if (m_maintenanceMode == enabled)
		return false;
	m_maintenanceMode = enabled;
	// The listener still accepts; refusal happens at signup so the client gets a meaningful reason.
	emit server_message(enabled
		? tr("Maintenance mode enabled; new signups are refused")
		: tr("Maintenance mode disabled"));
	return true;
}

Room *Server::findRoom(int roomId) const
{
	foreach (Room *room, rooms) {
		if (room && room->getId() == roomId)
			return room;
	}
	return nullptr;
}

Room *Server::resolveWaitingRoom(int roomId, QString *error) const
{
	Room *room = nullptr;
	if (roomId < 0) {
		room = current;
		if (!room) {
			if (error)
				*error = tr("No room is waiting; give a room id");
			return nullptr;
		}
	} else {
		room = findRoom(roomId);
		if (!room) {
			if (error)
				*error = tr("Room not found: %1").arg(roomId);
			return nullptr;
		}
	}
	if (room->isFinished()) {
		if (error)
			*error = tr("Room %1 has ended").arg(room->getId());
		return nullptr;
	}
	if (room->isRunning() || room->hasGameStarted()) {
		if (error)
			*error = tr("Room %1 has a game in progress").arg(room->getId());
		return nullptr;
	}
	return room;
}

void Server::retireRoom(Room *room, bool kickPlayers)
{
	if (!room)
		return;
	rooms.remove(room);

	if (kickPlayers) {
		// Players in a waiting room never leave through gameOver, so disconnect them.
		// Robots have no socket; kick() is a harmless no-op for them.
		foreach (ServerPlayer *player, room->getPlayers()) {
			if (player)
				player->kick();
		}
	}
	foreach (ServerPlayer *player, room->findChildren<ServerPlayer *>()) {
		name2objname.remove(player->screenName(), player->objectName());
		players.remove(player->objectName());
	}

	if (current == room)
		current = nullptr;
	room->abortWaitingRequests();
	scheduleDisposeRoom(room);
}

bool Server::closeRoom(int roomId, QString *error)
{
	Room *room = findRoom(roomId);
	if (!room) {
		if (error)
			*error = tr("Room not found: %1").arg(roomId);
		return false;
	}
	if (room->isRunning() || room->hasGameStarted()) {
		if (error)
			*error = tr("Room %1 has a game in progress; use end-game").arg(roomId);
		return false;
	}
	retireRoom(room, true);
	emit server_message(tr("Administrator closed room %1").arg(roomId));
	return true;
}

int Server::openWaitingRoom()
{
	// Provision another joinable room without stealing the quick-join destination
	// from a group that is still assembling in the current waiting room.
	QPointer<Room> previous(current);
	Room *room = createNewRoom();
	if (!room)
		return -1;
	if (previous && rooms.contains(previous.data()) && !previous->isFull()
		&& !previous->isFinished() && !previous->isRunning() && !previous->hasGameStarted())
		current = previous.data();
	return room->getId();
}

int Server::closeWaitingRooms()
{
	QList<Room *> targets;
	foreach (Room *room, rooms) {
		if (room && !room->isRunning() && !room->hasGameStarted())
			targets << room;
	}
	foreach (Room *room, targets) {
		const int roomId = room->getId();
		retireRoom(room, true);
		emit server_message(tr("Administrator closed room %1").arg(roomId));
	}
	return targets.size();
}

bool Server::endRoomGame(int roomId, QString *error)
{
	Room *room = findRoom(roomId);
	if (!room) {
		if (error)
			*error = tr("Room not found: %1").arg(roomId);
		return false;
	}
	if (room->isFinished()) {
		if (error)
			*error = tr("Room %1 has already ended").arg(roomId);
		return false;
	}
	if (!room->isRunning() && !room->hasGameStarted()) {
		if (error)
			*error = tr("Room %1 has no game in progress; use close").arg(roomId);
		return false;
	}
	room->requestAdminTermination();
	emit server_message(tr("Administrator ended the game in room %1").arg(roomId));
	return true;
}

int Server::addRoomRobots(int roomId, int count, QString *error)
{
	Room *room = resolveWaitingRoom(roomId, error);
	if (!room)
		return -1;
	if (count == 0)
		return 0;
	const int lack = room->getLack();
	if (lack <= 0) {
		if (error)
			*error = tr("Room %1 is already full").arg(room->getId());
		return -1;
	}

	const int before = room->getPlayers().size();
	AddRobotPayload payload;
	payload.fillRemaining = count < 0;
	payload.count = count < 0 ? 0 : qMin(count, lack);
	// Same entry point as GUI fillRobots() / TUI /addrobot. nullptr means the admin;
	// addRobotCommand only rejects human requests from non-owners.
	room->addRobotCommand(nullptr, payload.toVariant());
	return room->getPlayers().size() - before;
}

bool Server::startRoomGame(int roomId, QString *error)
{
	Room *room = resolveWaitingRoom(roomId, error);
	if (!room)
		return false;
	if (!room->isFull()) {
		AddRobotPayload payload;
		payload.fillRemaining = true;
		room->addRobotCommand(nullptr, payload.toVariant());
		// Adding the last robot starts the game through signup's ready path; the console sends no READY.
		if (room->isRunning() || room->hasGameStarted())
			return true;
	}
	if (!room->isFull()) {
		if (error)
			*error = tr("Room %1 could not be filled").arg(room->getId());
		return false;
	}
	if (!room->forceStart()) {
		if (error)
			*error = tr("Room %1 refused to start").arg(room->getId());
		return false;
	}
	return true;
}

bool Server::listen()
{
    if (m_authorStandalone)
        return false;
#ifdef Q_OS_ANDROID
	// The mobile first release hosts only the embedded offline room.
	Config.BindAddress = QStringLiteral("127.0.0.1");
#endif
	if (!created_successfully || !server->listen())
		return false;
	// Qt 5.6.3/Windows XP has no WebSockets support; TCP startup must not depend on binding WebSockets.
#if QSAN_ENABLE_WEBSOCKETS
	if (websocketServer == nullptr || !websocketServer->listen())
		return false;
#endif
	return true;
}

quint16 Server::listenOnPrivateLoopback()
{
    auto *native = qobject_cast<NativeServerSocket *>(server);
    if (!native || (!m_authorStandalone && !created_successfully))
        return 0;
    const quint16 port = native->listenOnPrivateLoopback();
    if (!port || native->listeningAddress() != QLatin1String("127.0.0.1"))
        return 0;
    if (m_authorStandalone)
        m_authorLoopbackPort = port;
    return port;
}

QStringList Server::startupMessages() const
{
    QStringList addresses;
#ifndef QT_NO_NETWORKINTERFACE
    foreach (const QHostAddress &address, QNetworkInterface::allAddresses()) {
        const QString item = address.toString();
        const quint32 ipv4 = address.toIPv4Address();
        if (!ipv4)
            continue;

        addresses << item;
    }
#endif

    addresses.sort();
    QStringList items;
    foreach (const QString &item, addresses) {
        bool lanAddress = item.startsWith("192.168.") || item.startsWith("10.");
        if (!lanAddress && item.startsWith("172.")) {
            const QStringList octets = item.split('.');
            bool ok = false;
            const int secondOctet = octets.value(1).toInt(&ok);
            lanAddress = ok && secondOctet >= 16 && secondOctet < 32;
        }

        if (lanAddress)
            items << tr("Your LAN address: %1, this address is available only for hosts that in the same LAN").arg(item);
        else if (item == "127.0.0.1")
            items << tr("Your loopback address %1, this address is available only for your host").arg(item);
        else if (item.startsWith("5.") || item.startsWith("25."))
            items << tr("Your Hamachi address: %1, the address is available for users that joined the same Hamachi network").arg(item);
        else if (!item.startsWith("169.254."))
            items << tr("Your other address: %1, if this is a public IP, that will be available for all cases").arg(item);
    }

    items << tr("Listening on %1:%2")
        .arg(server->listeningAddress())
        .arg(server->listeningPort());
#if QSAN_ENABLE_WEBSOCKETS
    if (websocketServer != nullptr)
        items << tr("WebSocket listening on %1:%2")
            .arg(websocketServer->listeningAddress())
            .arg(websocketServer->listeningPort());
#endif
    items << tr("Game mode is %1").arg(Sanguosha->getModeName(Config.GameMode.mode_id));
    items << tr("Player count is %1").arg(Sanguosha->getPlayerCount(Config.GameMode.mode_id));
    items << (Config.OperationNoLimit ? tr("There is no time limit")
        : tr("Operation timeout is %1 seconds").arg(Config.OperationTimeout));
    items << (Config.EnableCheat ? tr("Cheat is enabled") : tr("Cheat is disabled"));
    if (Config.EnableCheat)
        items << (Config.FreeChoose ? tr("Free choose is enabled") : tr("Free choose is disabled"));

    if (Config.Enable2ndGeneral) {
        QString scheme;
        switch (Config.MaxHpScheme) {
        case 0: scheme = tr("Sum - %1").arg(Config.Scheme0Subtraction); break;
        case 1: scheme = tr("Minimum"); break;
        case 2: scheme = tr("Maximum"); break;
        case 3: scheme = tr("Average"); break;
        }
        items << tr("Secondary general is enabled, max hp scheme is %1").arg(scheme);
    } else {
        items << tr("Seconardary general is disabled");
    }

	items << (Config.EnableHegemony ? tr("Hegemony Mode is enabled") : tr("Hegemony Mode is disabled"));
    if (Config.EnableAI)
        items << tr("This server is AI enabled, AI delay is %1 milliseconds").arg(Config.AIDelay);
    else
        items << tr("This server is AI disabled");
    return items;
}

void Server::daemonize()
{
    if (m_authorStandalone)
        return;
	server->daemonize();
}

Room *Server::createNewRoom()
{
    if (m_authorStandalone)
        return nullptr;
	if (m_shuttingDown)
		return nullptr;
	waitForDisposingRooms();
	// The wait pumps queued events, including a shutdown request.
	if (m_shuttingDown)
		return nullptr;
	const GameSessionConfig sessionConfig = takeNextGameSessionConfig();
	qInfo().noquote() << "Game Seed:" << QString::number(sessionConfig.seed);
    const bool rewind = m_restrictedRewindLab;
    Room *room = new Room(this, Config.GameMode.mode_id, sessionConfig,
        rewind ? Room::RuntimeInitializationPolicy::Deferred : Room::RuntimeInitializationPolicy::Immediate);
    if (rewind) {
        QString error;
        if (!room->prepareRestrictedRewind(&error)) {
            qWarning().noquote() << error;
            delete room;
            return nullptr;
        }
    }
	if (!room->hasLuaRuntime() || !room->isTakeoverReady() || !room->workError().isEmpty()) {
		if (!room->takeoverError().isEmpty())
			qWarning().noquote() << "Cannot create takeover room:" << room->takeoverError();
		delete room;
		return nullptr;
	}
    // Opt-in recording also serves real network clients during replay debugging.
    const auto arguments = QCoreApplication::arguments();
    QString recordDirectory;
    bool recordRequested = false;
    for (int i = 1; i < arguments.size(); ++i) {
        if (arguments.at(i) == QLatin1String("--record-dir")) {
            recordRequested = true;
            recordDirectory = arguments.value(i + 1);
        } else if (arguments.at(i).startsWith(QLatin1String("--record-dir="))) {
            recordRequested = true;
            recordDirectory = arguments.at(i).mid(13);
        }
    }
    if (recordRequested) {
        QString error;
        if (recordDirectory.isEmpty() || recordDirectory.startsWith('-')
            || !room->m_gameSession->enableHeadlessRecording(
                QFileInfo(recordDirectory).absoluteFilePath(), room->getId(), &error)) {
            qWarning().noquote() << "Cannot initialize network replay recording:" << error;
            delete room;
            return nullptr;
        }
    }
	return publishRoom(room);
}

GameSessionConfig Server::takeNextGameSessionConfig()
{
	if (m_hasNextSessionConfig) {
		m_hasNextSessionConfig = false;
		return m_nextSessionConfig;
	}
	return gameSessionConfig(m_nextGameSeedIndex++);
}

Room *Server::publishRoom(Room *room)
{
	if (!room)
		return nullptr;
	current = room;
	rooms.insert(room);
	m_roomCreatedAtMs.insert(room, m_uptimeTimer.elapsed());
	Room *createdRoom = room;
	connect(createdRoom, &QObject::destroyed, this,
		[this, createdRoom]() { m_roomCreatedAtMs.remove(createdRoom); });

	connect(createdRoom, &Room::room_message, this,
		[this, createdRoom](const QString &message) {
			if (isHeadlessMode)
				emit roomLogMessage(createdRoom->getId(), message);
			else
				emit server_message(message);
		});
	connect(createdRoom, SIGNAL(game_over(QString)), this, SLOT(gameOver()));
	connect(createdRoom, &Room::preparation_failed, this,
		[this, createdRoom](const QString &reason) {
			emit server_message(reason);
			retireRoom(createdRoom, true);
		});
	connect(createdRoom, &Room::game_start, this, [this, createdRoom]() {
		emit roomGameStarted(createdRoom->getId(), createdRoom->getMode());
	});
	connect(createdRoom, &Room::game_over, this,
		[this, createdRoom](const QString &winner) {
			emit roomGameOver(createdRoom->getId(), createdRoom->getMode(), winner);
		});
	connect(createdRoom, &Room::takeover_ready,
		this, &Server::takeoverReady);
	connect(createdRoom, &Room::takeover_failed,
		this, &Server::takeoverFailed);
	connect(createdRoom, &Room::workFinished, this,
		&Server::workFinished, Qt::QueuedConnection);

	return room;
}

bool Server::prepareInitialRoomAsync(QString *error)
{
    auto *native = qobject_cast<NativeServerSocket *>(server);
    if (m_authorStandalone && (!AuthorSession::isActive() || !native || m_authorLoopbackPort == 0
        || native->listeningAddress() != QLatin1String("127.0.0.1")
        || native->listeningPort() != m_authorLoopbackPort || m_authorSeatClaimed)) {
        if (error)
            *error = QStringLiteral("Author room requires a bound private IPv4 listener");
        return false;
    }
	if (m_shuttingDown) {
		if (error)
			*error = tr("Server is shutting down");
		return false;
	}
	if (current || m_roomPreparationThread) {
		if (error)
			*error = tr("Initial room preparation is already active");
		return false;
	}

	waitForDisposingRooms();
	if (m_shuttingDown) {
		if (error)
			*error = tr("Server is shutting down");
		return false;
	}
    GameSessionConfig sessionConfig = takeNextGameSessionConfig();
    sessionConfig.authorStandalone = m_authorStandalone;
	qInfo().noquote() << "Game Seed:" << QString::number(sessionConfig.seed);
	Room *room = new Room(this, Config.GameMode.mode_id, sessionConfig,
		Room::RuntimeInitializationPolicy::Deferred);
	if (!room->isTakeoverReady() || !room->workError().isEmpty()) {
		const QString detail = !room->workError().isEmpty() ? room->workError() : room->takeoverError().isEmpty()
			? tr("Initial room validation failed") : room->takeoverError();
		delete room;
		if (error)
			*error = detail;
		return false;
	}

    if (m_restrictedRewindLab) {
        if (!room->prepareRestrictedRewind(error)) { delete room; return false; }
        publishRoom(room);
        created_successfully = true;
        QTimer::singleShot(0, this, &Server::initialRoomReady);
        return true;
    }

	RoomInitializationThread *worker = new RoomInitializationThread(
		room->roomRuntime(), thread(), this);
	QString handoffError;
	if (!room->roomRuntime()->definitions().moveOwnedObjectsToThread(worker, &handoffError)) {
		delete worker;
		delete room;
		if (error)
			*error = handoffError;
		return false;
	}

	m_roomPreparationThread = worker;
	connect(worker, &QThread::finished, this, [this, worker, room]() {
		// finished precedes deferred deletion and thread-local cleanup. Complete
		// that cleanup before exposing the runtime to its canonical owner.
		if (!worker->wait())
			qFatal("Room initialization worker cleanup did not complete");
		m_roomPreparationThread = nullptr;
		worker->deleteLater();

		const QString runtimeError = worker->errorString();
		if (!room->completeRuntimeInitialization(worker->runtimeReady(), runtimeError)) {
			created_successfully = false;
			delete room;
			emit initialRoomFailed(runtimeError.isEmpty()
				? tr("Local room initialization failed") : runtimeError);
			return;
		}

		publishRoom(room);
		created_successfully = true;
		emit initialRoomReady();
	}, Qt::QueuedConnection);
	worker->start(QThread::LowPriority);
	return true;
}

void Server::setNextGameSessionConfig(const GameSessionConfig &config)
{
	// The override is consumed by exactly one room, including a private
	// scenario work or takeover launched outside the ordinary seed sequence.
	m_nextSessionConfig = config;
	m_hasNextSessionConfig = true;
}

ServerAccessPolicy Server::accessPolicy() const
{
    if (m_authorStandalone) {
        ServerAccessPolicy policy;
        policy.authorLoopbackOnly = true;
        return policy;
    }
	if (m_consoleAccessPolicy)
		return *m_consoleAccessPolicy;
	// GUI hosts can edit the persisted ban list while the server is running.
	ServerAccessPolicy policy;
	policy.allowEnabled = Config.value("AllowListEnabled", false).toBool();
	policy.allow = Config.value("AllowedIP").toStringList();
	policy.deny = Config.value("BannedIP").toStringList();
	return policy;
}

void Server::setAccessPolicy(const ServerAccessPolicy &policy)
{
	m_consoleAccessPolicy.reset(new ServerAccessPolicy(policy));
}

Server::RulesHandshake Server::rulesHandshake()
{
	// Rebuilding the identity and content manifest per connection reads and hashes the rules
	// files and stalls the main thread for seconds; a rules drift is noticed up to this late.
	constexpr qint64 lifetimeMs = 120000;
	if (m_rulesHandshakeAge.isValid() && m_rulesHandshakeAge.elapsed() < lifetimeMs)
		return m_rulesHandshake;

	RulesHandshake fresh;
	fresh.bundle = Sanguosha->rulesBundleIdentity();
	const bool sealed = QSanRules::validate(fresh.bundle);
	if (sealed)
		fresh.content = QSanRules::exportContentManifest(*Sanguosha);
	// A pair that cannot be sealed, or whose manifest could not be read, may be transient.
	if (sealed && !fresh.content.isEmpty()) {
		m_rulesHandshake = fresh;
		m_rulesHandshakeAge.start();
	} else {
		m_rulesHandshakeAge.invalidate();
	}
	return fresh;
}

void Server::processNewConnection(ClientSocket *socket)
{
	if (socket == nullptr)
		return;
	if (m_shuttingDown) {
		disconnectSocketFromOwnerThread(socket);
		socket->deleteLater();
		return;
	}
	QString addr = socket->peerAddress();

	if (!accessPolicy().accepts(addr)
        || (m_authorStandalone && (!created_successfully || !current || m_authorSeatClaimed
            || !qobject_cast<NativeClientSocket *>(socket)))) {
		disconnectSocketFromOwnerThread(socket);
		socket->deleteLater();
		emit server_message(tr("Forbid the connection of address %1").arg(addr));
		return;
	}

	if (Config.ForbidSIMC) {
		if (addresses.contains(addr)) {
			disconnectSocketFromOwnerThread(socket);
			socket->deleteLater();
			emit server_message(tr("Forbid the connection of address %1").arg(addr));
			return;
		}
		addresses.insert(addr);
	}

	connect(socket, SIGNAL(disconnected()), this, SLOT(cleanup()));
	const quint64 generation = m_nextConnectionGeneration++;
	ServerConnectionContext *context = new ServerConnectionContext(
		socket, generation == 0 ? m_nextConnectionGeneration++ : generation, this);
	m_connectionContexts.insert(socket, context);

	ServerHelloPayload hello;
	hello.gameVersion = Sanguosha->getVersionNumber();
	hello.modName = Sanguosha->getMODName();
    hello.firebaseAuthRequired = m_firebase != nullptr;
    if (m_firebase) {
        hello.firebase.apiKey = Config.value("FirebaseApiKey").toString().trimmed();
        hello.firebase.authDomain = Config.value("FirebaseAuthDomain").toString().trimmed();
        hello.firebase.googleClientId = Config.value("FirebaseGoogleClientId").toString().trimmed();
        // Browser origins and native loopback redirects can require distinct OAuth clients.
        if (websocketServer && sender() == websocketServer) {
            const auto webId = Config.value("FirebaseGoogleWebClientId").toString().trimmed();
            if (!webId.isEmpty())
                hello.firebase.googleClientId = webId;
        }
        hello.firebase.projectId = Config.value("FirebaseProjectId").toString().trimmed();
    }
    hello.cardCount = Sanguosha->physicalCatalogSize();
    const RulesHandshake handshake = rulesHandshake();
    hello.rulesBundle = handshake.bundle;
    hello.rulesContent = handshake.content;
	QString error;
	if (!context->sendHello(hello, &error)) {
		rejectConnection(context, QStringLiteral("server_hello_failed"), error);
		return;
	}
	playerCount++;

	emit server_message(tr("%1 connected").arg(socket->peerName()));

	connect(socket, SIGNAL(message_got(QByteArray)), this, SLOT(processRequest(QByteArray)));
	socket->timerSignup.start(30000);
}

void Server::processRequest(const QByteArray &request)
{
	ClientSocket *socket = qobject_cast<ClientSocket *>(sender());
	ServerConnectionContext *context = m_connectionContexts.value(socket, nullptr);
	if (socket == nullptr || context == nullptr)
		return;
	if (m_shuttingDown) {
		disconnectSocketFromOwnerThread(socket);
		return;
	}
	SignupRequestPayload signup;
	quint64 requestId = 0;
	QString error;
	if (!context->acceptSignupFrame(request, &signup, &requestId, &error)) {
		rejectConnection(context, QStringLiteral("invalid_signup"), error);
		return;
	}
	socket->disconnect(this, SLOT(processRequest(QByteArray)));
	if (!m_firebase || !accessPolicy().accepts(socket->peerAddress())) {
		finalizeSignup(context, signup, requestId, {}, {});
		return;
	}
	const QString token = signup.firebaseIdToken;
	signup.firebaseIdToken.clear();
	m_firebase->verify(token, context, [this, context, signup, requestId](QString subject, QString error) {
		ClientSocket *socket = context->socket();
		if (!socket || m_connectionContexts.value(socket) != context || m_shuttingDown
			|| !socket->timerSignup.isActive() || !socket->isConnected())
			return;
		finalizeSignup(context, signup, requestId, subject, error);
	});
}

void Server::rejectConnection(ServerConnectionContext *context,
	const QString &code, const QString &detail)
{
	if (context == nullptr)
		return;
	ClientSocket *socket = context->socket();
	DiagnosticPayload diagnostic;
	diagnostic.code = code;
	diagnostic.message = detail;
	diagnostic.fatal = true;
	QString ignored;
	context->sendDiagnostic(diagnostic, &ignored);
	context->fail();
	if (socket == nullptr)
		return;
	emit server_message(tr("Protocol V2 connection failed for %1: %2")
		.arg(socket->peerName(), detail));
	socket->timerSignup.stop();
	QPointer<ClientSocket> guarded(socket);
	QTimer::singleShot(0, this, [guarded]() {
		disconnectSocketFromOwnerThread(guarded);
	});
}

void Server::finalizeSignup(ServerConnectionContext *context,
	const SignupRequestPayload &signup, quint64 requestId,
	const QString &subject, const QString &authError)
{
	if (context == nullptr || context->socket() == nullptr)
		return;
	ClientSocket *socket = context->socket();
	socket->timerSignup.stop();
	auto rejectSignup = [this, context, requestId](const QString &code,
		const QString &message) {
		SignupReplyPayload reply;
		reply.accepted = false;
		reply.errorCode = code;
		reply.message = message;
		QString ignored;
		context->sendSignupReply(reply, requestId, &ignored);
		rejectConnection(context, code, message);
	};

    // The policy may have changed between hello and signup (including reconnect).
    if (!accessPolicy().accepts(socket->peerAddress())) {
        rejectSignup(QStringLiteral("access_denied"), QStringLiteral("Connection refused by server access policy"));
        return;
    }

    if (m_authorStandalone && (!AuthorSession::isActive() || !m_authorLoopbackPort
        || !qobject_cast<NativeClientSocket *>(socket) || !created_successfully || !current
        || m_authorSeatClaimed || signup.reconnectRequested || signup.hasRoomId
        || signup.screenName != AuthorSession::signupIdentity())) {
        rejectSignup(QStringLiteral("access_denied"), QStringLiteral("Private author session admission refused"));
        return;
    }
    const QString screenName = m_authorStandalone ? Config.UserName : signup.screenName;

    if (m_firebase && (subject.isEmpty() || !authError.isEmpty())) {
        const QString code = authError.isEmpty() ? QStringLiteral("firebase_token_invalid") : authError;
        rejectSignup(code, QStringLiteral("Firebase login failed (%1)").arg(code));
        return;
    }

    // WebSocket requires a sealed identity. Native TCP keeps the W2 legacy path:
    // a desktop tree cannot seal declared-v2, so an Engine error stub is omitted
    // rather than treated as a submitted web identity.
    const bool required = socket->requiresRulesBundle();
    QJsonObject clientBundle = signup.hasRulesBundle ? signup.rulesBundle : QJsonObject();
    if (!required && !clientBundle.isEmpty() && !QSanRules::validate(clientBundle))
        clientBundle = QJsonObject();
    const QString rulesError = QSanRules::compatibilityError(
        rulesHandshake().bundle, clientBundle, required);
    if (!rulesError.isEmpty()) {
        const QString message = rulesError == QLatin1String("rules_version_mismatch")
            ? tr("規則版本不相符；請更新至與伺服器相同的版本。")
            : (rulesError == QLatin1String("rules_content_unsupported")
                || rulesError == QLatin1String("rules_interaction_unsupported"))
                ? tr("此內容包不受支援；請使用伺服器支援的規則套件。")
                : tr("需要重新載入；請重新整理頁面以載入配對的規則套件。");
        rejectSignup(rulesError, message);
        return;
    }

	if (signup.reconnectRequested) {
		bool has = false;
		foreach (QString objname, name2objname.values(screenName)) {
			ServerPlayer *player = players.value(objname,nullptr);
			if (player) {
				if (m_firebase && m_firebaseSubjects.value(player) != subject) {
					rejectSignup(QStringLiteral("firebase_subject_mismatch"),
								 QStringLiteral("Firebase account does not own this seat"));
					return;
				}
				has = true;
				QString state = player->getState();
				if (auto *lab = player->getRoom()->restrictedRewind()) {
                    if (lab->isConnected(player)) continue;
                } else if (state != "offline" && state != "robot") continue;
				if (player->getRoom()->isFinished()) continue;
				if (signup.hasMaxPlayers && signup.maxPlayers > 0
					&& Sanguosha->getPlayerCount(player->getRoom()->getMode()) > signup.maxPlayers) {
					rejectSignup(QStringLiteral("frontend_player_limit"),
						QStringLiteral("The room exceeds the frontend player limit"));
					return;
				}
				SignupReplyPayload reply;
				reply.accepted = true;
				reply.reconnected = true;
				reply.playerId = player->objectName();
				reply.roomId = player->getRoom()->getId();
				QString error;
				if (!context->sendSignupReply(reply, requestId, &error)) {
					rejectConnection(context, QStringLiteral("signup_reply_failed"), error);
					return;
				}
				player->adoptProtocolConnectionState(context->releaseProtocolState());
				m_connectionContexts.remove(socket);
				context->deleteLater();
				player->setSocket(socket);
				bool setupSent;
				{
					const auto wireScope = player->reconnectWireScope();
					setupSent = sendSetup(player, &error);
				}
				if (!setupSent) {
					disconnectSocketFromOwnerThread(socket);
					return;
				}
				if (!m_authorStandalone && !required && QHostAddress(socket->peerAddress()).isLoopback())
					if (!m_authorStandalone)
						player->getRoom()->restorePersonalStyleBinding(player, signup.personalStyleBinding);
				player->getRoom()->reconnect(player, nullptr);
				return;
			}
		}
		if (has) {
			rejectSignup(QStringLiteral("reconnect_target_unavailable"),
				QStringLiteral("Matching player is not available for reconnect"));
			return;
		}
		rejectSignup(QStringLiteral("reconnect_target_missing"),
			QStringLiteral("No matching player exists for reconnect"));
		return;
	}
	// Maintenance only blocks new joins. The reconnect branch above has already returned,
	// so games in progress and connected players are unaffected.
	if (m_maintenanceMode) {
		rejectSignup(QStringLiteral("server_maintenance"),
			QStringLiteral("Server is in maintenance mode and is not accepting new players"));
		return;
	}
	if (screenNameInUse(screenName)) {
		rejectSignup(QStringLiteral("name_in_use"),
			QStringLiteral("Screen name is already in use"));
		return;
	}

	Room *target = current;
	if (signup.hasRoomId) {
		target = findRoom(signup.roomId);
		if (target == nullptr) {
			rejectSignup(QStringLiteral("room_not_found"),
				QStringLiteral("Requested room does not exist"));
			return;
		}
		if (target->isFinished()) {
			rejectSignup(QStringLiteral("room_finished"),
				QStringLiteral("Requested room has ended"));
			return;
		}
		if (target->isRunning() || target->hasGameStarted()) {
			rejectSignup(QStringLiteral("room_started"),
				QStringLiteral("Requested room has already started"));
			return;
		}
		if (target->isFull()) {
			rejectSignup(QStringLiteral("room_full"),
				QStringLiteral("Requested room is full"));
			return;
		}
	} else if (!target || target->isFull() || target->isFinished() || target->isRunning() || target->hasGameStarted()) {
		// Manually provisioned rooms remain available to ordinary quick joins.
		target = nullptr;
		for (Room *room : rooms) {
			if (!room->isFull() && !room->isFinished() && !room->isRunning() && !room->hasGameStarted()
				&& (!target || room->getId() < target->getId()))
				target = room;
		}
		if (!target)
			target = createNewRoom();
		if (!target) {
			rejectSignup(QStringLiteral("server_full"),
				QStringLiteral("No room is available"));
			return;
		}
	}
	if (signup.hasMaxPlayers && signup.maxPlayers > 0
		&& Sanguosha->getPlayerCount(target->getMode()) > signup.maxPlayers) {
		rejectSignup(QStringLiteral("frontend_player_limit"),
			QStringLiteral("The room exceeds the frontend player limit"));
		return;
	}

    if (m_authorStandalone)
        m_authorSeatClaimed = true;
	ServerPlayer *player = target->addSocket(socket);
	if (m_firebase) {
		m_firebaseSubjects.insert(player, subject);
		connect(player, &QObject::destroyed, this, [this, player]() {
			m_firebaseSubjects.remove(player);
		});
	}
	// Claim the name for the lobby right away: name2objname is only written
	// when the game starts, so until then nothing else would reject a duplicate.
	m_lobbyScreenNames.insert(socket, screenName);
	SignupReplyPayload reply;
	reply.accepted = true;
	reply.reconnected = false;
	reply.playerId = player->objectName();
	reply.roomId = target->getId();
	QString error;
	if (!context->sendSignupReply(reply, requestId, &error)) {
		rejectConnection(context, QStringLiteral("signup_reply_failed"), error);
		return;
	}
	player->adoptProtocolConnectionState(context->releaseProtocolState());
	m_connectionContexts.remove(socket);
	context->deleteLater();
	if (!sendSetup(player, &error)) {
		disconnectSocketFromOwnerThread(socket);
		return;
	}
	if (!m_authorStandalone && !required && QHostAddress(socket->peerAddress()).isLoopback())
		target->setPersonalStyleBinding(player, signup.personalStyleBinding);
	target->signup(player, screenName, signup.avatar, false);
	emit newPlayer(player);
	emit playerJoined(player->objectName(), player->screenName(), target->getId());
    if (m_authorStandalone) {
        const int roomId = target->getId();
        QTimer::singleShot(0, this, [this, roomId] {
            if (m_shuttingDown)
                return;
            QString error;
            if (!startRoomGame(roomId, &error))
                emit authorStandaloneFailed(error);
        });
    }
}

bool Server::screenNameInUse(const QString &screenName) const
{
	return name2objname.contains(screenName)
		|| m_lobbyScreenNames.key(screenName, nullptr) != nullptr;
}

void Server::cleanup()
{
	ClientSocket *socket = qobject_cast<ClientSocket *>(sender());
	m_lobbyScreenNames.remove(socket);
	if (ServerConnectionContext *context = m_connectionContexts.take(socket)) {
		context->fail();
		context->deleteLater();
		// A rejected or abandoned handshake never transferred ownership to a player.
		socket->deleteLater();
	}
	playerCount--;
	if (Config.ForbidSIMC){
		addresses.remove(socket->peerAddress());
	}
}

void Server::signupPlayer(ServerPlayer *player)
{
	name2objname.insert(player->screenName(), player->objectName());
	players.insert(player->objectName(), player);
}

void Server::registerReplaySession(const QStringList &playerObjectNames,
	const QSharedPointer<GameSnapshotService> &session)
{
	if (!session || playerObjectNames.isEmpty())
		return;
	// The session outlives its Room: gameOver() retires the Room as soon as the
	// game ends, but the result window saves the replay (and its takeover
	// manifest) afterwards. Holding the session here keeps the snapshot files and
	// the manifest writer reachable until a few newer games have replaced it.
	// A dropped entry may be the last owner; it is released after unlocking
	// because the service deletes its unsaved snapshot files when it dies.
	QList<ReplaySessionEntry> dropped;
	{
		QMutexLocker lock(&m_replaySessionMutex);
		for (int i = m_replaySessions.size() - 1; i >= 0; --i) {
			if (m_replaySessions.at(i).session == session)
				dropped << m_replaySessions.takeAt(i);
		}
		ReplaySessionEntry entry;
		entry.playerObjectNames = QSet<QString>(playerObjectNames.cbegin(), playerObjectNames.cend());
		entry.session = session;
		m_replaySessions.append(entry);
		while (m_replaySessions.size() > MaxReplaySessions)
			dropped << m_replaySessions.takeFirst();
	}
}

QSharedPointer<const GameSnapshotService> Server::replaySessionForPlayer(
	const QString &playerObjectName) const
{
	QMutexLocker lock(&m_replaySessionMutex);
	for (int i = m_replaySessions.size() - 1; i >= 0; --i) {
		if (m_replaySessions.at(i).playerObjectNames.contains(playerObjectName))
			return m_replaySessions.at(i).session;
	}
	return QSharedPointer<const GameSnapshotService>();
}

void Server::gameOver()
{
	Room *room = qobject_cast<Room *>(sender());
	if (!room)
		return;
	// Normal ending: players already got GAME_OVER, so do not disconnect them.
	retireRoom(room, false);
}

void Server::beginShutdown()
{
	m_shuttingDown = true;
	const QList<Room *> activeRooms = rooms.values();
	for (Room *room : activeRooms) {
		if (!room)
			continue;
		rooms.remove(room);
		if (current == room)
			current = nullptr;
		foreach (ServerPlayer *player, room->findChildren<ServerPlayer *>()) {
			name2objname.remove(player->screenName(), player->objectName());
			players.remove(player->objectName());
		}
		// Wake request waiters before the existing asynchronous disposal path.
		room->abortWaitingRequests();
		if (!m_disposingRooms.contains(QPointer<Room>(room)))
			scheduleDisposeRoom(room);
	}
}

bool Server::shutdownComplete() const
{
	const bool disposingRunning = disposingRoomStillRunning();
	const bool complete = rooms.isEmpty() && m_disposingRooms.isEmpty()
		&& !disposingRunning && m_roomPreparationThread == nullptr;
	if (shutdownTraceEnabled()) {
		static QString lastState;
		const QString state = QStringLiteral("rooms=%1 disposing=%2 workers=%3 prep=%4 complete=%5")
			.arg(rooms.size()).arg(m_disposingRooms.size()).arg(disposingRunning ? "running" : "stopped")
			.arg(m_roomPreparationThread ? "running" : "stopped").arg(complete ? "true" : "false");
		if (state != lastState) {
			lastState = state;
			qInfo().noquote() << "shutdown_trace server=shutdown_poll" << state;
		}
	}
	return complete;
}

bool Server::disposingRoomStillRunning() const
{
	foreach (const QPointer<Room> &roomPtr, m_disposingRooms) {
		Room *room = roomPtr.data();
		if (!room)
			continue;
		if (!room->allGameThreadsStopped())
			return true;
	}
	return false;
}

void Server::waitForDisposingRooms()
{
	if (!disposingRoomStillRunning())
		return;
	// Room construction runs synchronously on main, which cannot process a leftover RoomThread's
	// BlockingQueuedConnection meanwhile. Pump queued slots until the old worker exits before creating a new Room.
	QElapsedTimer timer;
	timer.start();
	while (disposingRoomStillRunning() && timer.elapsed() < 10000)
		QCoreApplication::processEvents(QEventLoop::ExcludeSocketNotifiers);
	if (disposingRoomStillRunning())
		qWarning("waitForDisposingRooms: leftover RoomThread still running");
}

void Server::scheduleDisposeRoom(Room *room)
{
	if (!room)
		return;
	const QPointer<Room> roomPtr(room);
	if (!m_disposingRooms.contains(roomPtr)) {
		m_disposingRooms.append(roomPtr);
		connect(room, &QObject::destroyed, this, [this, roomPtr]() {
			m_disposingRooms.removeAll(roomPtr);
			// destroyed fires before the Room's QObject children are deleted.
			QTimer::singleShot(0, this, [] { releaseFreedRoomHeap(); });
			if (shutdownTraceEnabled())
				qInfo().noquote() << QStringLiteral("shutdown_trace server=room_destroyed disposing=%1")
					.arg(m_disposingRooms.size());
		});
	}
	room->requestStopGameThreads();
	QTimer::singleShot(500, this, [this, roomPtr]() {
		if (!roomPtr) {
			QList<QPointer<Room> >::iterator it = m_disposingRooms.begin();
			while (it != m_disposingRooms.end()) {
				if (it->isNull())
					it = m_disposingRooms.erase(it);
				else
					++it;
			}
			return;
		}
		const bool workerRunning = !roomPtr->allGameThreadsStopped();
		if (workerRunning) {
			QTimer *pollTimer = new QTimer(this);
			int *elapsedMs = new int(0);
			connect(pollTimer, &QTimer::timeout, this,
				[this, roomPtr, pollTimer, elapsedMs]() {
					*elapsedMs += 100;
					const bool stillRunning = roomPtr && !roomPtr->allGameThreadsStopped();
					if (!stillRunning || *elapsedMs >= 10000) {
						pollTimer->stop();
						pollTimer->deleteLater();
						delete elapsedMs;
						if (roomPtr && !stillRunning)
							roomPtr->deleteLater();
						else if (stillRunning)
							qWarning("scheduleDisposeRoom: worker stop still pending");
					}
				});
			pollTimer->start(100);
			return;
		}
		roomPtr->deleteLater();
	});
}

#endif


#if !defined(QSAN_SERVER_DIALOGS_ONLY)

void Server::checkUpnpAndListServer()
{
    if (m_authorStandalone)
        return;
	if(Config.value("serverconfig/upnp",true).toBool()) {
		if(upnpPortMapping) upnpPortMapping->deleteLater();
		upnpPortMapping = new QtUpnpPortMapping();
		connect(upnpPortMapping,SIGNAL(finished()),this,SLOT(upnpFinished()));
		upnpPortMapping->addPortMapping(Config.ServerPort,Config.ServerPort,"Sanguosha",true);
#if QSAN_ENABLE_WEBSOCKETS
		if (Config.WebSocketPort != 0)
			upnpPortMapping->addPortMapping(Config.WebSocketPort, Config.WebSocketPort,
				"SanguoshaWS", true);
#endif
		QTimer::singleShot(10000,this,SLOT(upnpTimeout()));
	} else if(Config.value("serverconfig/addtolistserver").toBool())
		addToListServer();
}

void Server::upnpFinished()
{
	disconnect(upnpPortMapping,0,0,0);
	if(Config.value("serverconfig/addtolistserver").toBool())
		addToListServer();
}

void Server::addToListServer()
{
    if (m_authorStandalone)
        return;
	if(Config.value("OfficialServer").toBool())
		tryTimes=5;
	else
		tryTimes=3;
	sendListServerRequest();
}

void Server::sendListServerRequest()
{
    if (m_authorStandalone)
        return;
	QString regUrl=Config.value("slconfig/regurl",SERVERLIST_URL_DEFAULTREG).toString();
	regUrl+="?p="+QString::number(Config.ServerPort);
	if(!serverListFirstReg)
		regUrl+="&r=1";
	if(networkReply) networkReply->deleteLater();
	networkReply = networkAccessManager.get(QNetworkRequest(QUrl(regUrl)));
	connect(networkReply,SIGNAL(finished()),this,SLOT(listServerReply()));
}

void Server::upnpTimeout()
{
	if(upnpPortMapping) {
		upnpPortMapping->deleteLater();
		upnpPortMapping = nullptr;
	}
}

void Server::listServerReply()
{
	char buf;
	bool isOK = false, isOfficialServer = Config.value("OfficialServer",false).toBool();
	if(networkReply->bytesAvailable()==1) {
		networkReply->read(&buf,1);
		if(buf == '1') {
			emit server_message("加入列表服务器失败 失败原因：外网无法访问此服务器。");
			if(!isOfficialServer) {
				networkReply->deleteLater();
				networkReply = nullptr;
				return;
			}
		} else if(buf == '0') {
			isOK = true;
			serverListFirstReg = false;
			emit server_message("加入“查找服务器”列表成功！");
		}else
			emit server_message("加入列表服务器失败 失败原因：列表服务器异常。");
	} else
		emit server_message("加入列表服务器失败 失败原因：列表服务器异常。");
	if(!isOK) {
		tryTimes--;
		if(tryTimes>0) {
			emit server_message(QString("重新尝试 剩余次数 %1 次").arg(tryTimes));
			QTimer::singleShot(1000,this,SLOT(sendListServerRequest()));
			return;
		} else
			serverListFirstReg = true;
	}
	int time = 3540000;
	if(isOfficialServer) time = 600000;
	QTimer::singleShot(time,Qt::VeryCoarseTimer,this,SLOT(addToListServer()));
	networkReply->deleteLater();
	networkReply = nullptr;
}

bool Server::isHeadlessMode = false;
int Server::headlessGameLimit = 10000;
QString Server::forcedHeadlessGeneral;
QString Server::forcedHeadlessGeneral2;
QString Server::forcedGeneral;
GameSessionConfig Server::headlessTakeover;
bool Server::s_hasGameSeed = false;
quint64 Server::s_gameSeedBase = 0;
static QString s_headlessLogFile;

bool Server::configureGameSeed(const QString &seedText, QString *error)
{
    if (seedText.isEmpty()) {
        if (error) *error = QStringLiteral("--seed requires an unsigned decimal integer");
        return false;
    }
    for (const QChar c : seedText) {
        if (c < QLatin1Char('0') || c > QLatin1Char('9')) {
            if (error) *error = QStringLiteral("Invalid --seed '%1'").arg(seedText);
            return false;
        }
    }
    bool ok = false;
    const quint64 seed = seedText.toULongLong(&ok, 10);
    if (!ok) {
        if (error) *error = QStringLiteral("Invalid --seed '%1'").arg(seedText);
        return false;
    }
    s_gameSeedBase = seed;
    s_hasGameSeed = true;
    qsanSeedRandom(seed);
    QHashSeed::setDeterministicGlobalSeed();
    return true;
}

GameSessionConfig Server::gameSessionConfig(quint64 sessionIndex) const
{
    return s_hasGameSeed ? GameSessionConfig(s_gameSeedBase + sessionIndex)
                         : GameSessionConfig();
}

void Server::setHeadlessLogFile(const QString &path)
{
    s_headlessLogFile = path;
}

void Server::writeHeadlessLog(const QString &msg)
{
    static QFile *logFile = nullptr;
    static QTextStream *logStream = nullptr;

    if (logStream == nullptr) {
        QString filename = s_headlessLogFile;
        if (filename.isEmpty())
            filename = QString("headless_log_%1.txt")
                .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
        logFile = new QFile(filename);
        if (logFile->open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
            logStream = new QTextStream(logFile);
            logStream->setEncoding(QStringConverter::Utf8);
        }
    }

    if (logStream) {
        *logStream << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz")
                    << " " << msg << "\n";
        // Automated tests: buffer writes and flush every 100 lines or second to reduce storage writes.
        // Per-line flushes amplify HDD/SSD writes; a crash may lose at most the last second of ordinary logs,
        // while normal shutdown and startup failure (exit=1) flush through static QFile destruction.
        // Flush marker lines (>>> / [AUTOTEST] / ERROR) immediately: headless shutdown can crash
        // with 0xC0000409, and a buffered completion marker would make the runner report an incomplete game.
        static int pending = 0;
        static QElapsedTimer flushTimer;
        static bool timerStarted = false;
        ++pending;
        const bool markerLine = msg.startsWith(">>>") || msg.startsWith("[AUTOTEST]")
            || msg.startsWith("ERROR");
        if (markerLine || pending >= 100 || (timerStarted && flushTimer.elapsed() >= 1000)) {
            logStream->flush();
            logFile->flush();
            pending = 0;
            flushTimer.restart();
            timerStarted = true;
        }
    }
    qDebug().noquote() << msg;
}

void Server::startHeadlessGame()
{
    isHeadlessMode = true;
    // Headless games use SmartAI even when the saved server settings disable AI.
    // The preparation path creates it after assigning roles, before general choices.
    Config.EnableAI = true;

    static int gameCount = 0;
    const QString mode = Config.GameMode.mode_id;
    const int playerCount = Sanguosha->getPlayerCount(mode);
    const int gameLimit = headlessGameLimit;

    if (gameCount == 0) {
        const QStringList arguments = QCoreApplication::arguments();
        if (!arguments.contains(QStringLiteral("--no-headless-record"))) {
            const int directoryIndex = arguments.indexOf(QStringLiteral("--headless-record-dir"));
            if (directoryIndex >= 0) {
                if (directoryIndex + 1 >= arguments.size() || arguments.at(directoryIndex + 1).startsWith(QLatin1Char('-'))) {
                    writeHeadlessLog(QStringLiteral("ERROR: --headless-record-dir requires a directory"));
                    qApp->exit(1);
                    return;
                }
                m_headlessReplayDirectory = QFileInfo(arguments.at(directoryIndex + 1)).absoluteFilePath();
            } else {
                m_headlessReplayDirectory = QDir(QSanRuntimePaths::recordDir()).filePath(
                    QStringLiteral("headless/%1-%2").arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")))
                        .arg(QCoreApplication::applicationPid()));
            }
            if (QFileInfo::exists(QDir(m_headlessReplayDirectory).filePath(QStringLiteral("index.json")))) {
                writeHeadlessLog(QStringLiteral("ERROR: Replay batch already exists: %1").arg(m_headlessReplayDirectory));
                qApp->exit(1);
                return;
            }
            writeHeadlessLog(QStringLiteral("[AUTOTEST] Replay batch: %1").arg(m_headlessReplayDirectory));
        }
        Server::writeHeadlessLog(QString(">>> Headless stress test started - %1 games, mode %2, %3 players <<<")
            .arg(gameLimit).arg(mode).arg(playerCount));
    }

    gameCount++;
    Server::writeHeadlessLog(QString(">>> Starting headless game %1 <<<").arg(gameCount));

    GameSessionConfig sessionConfig = gameSessionConfig(quint64(gameCount - 1));
    if (headlessTakeover.takeover) {
        sessionConfig.takeover = true;
        sessionConfig.takeoverSnapshotPath = headlessTakeover.takeoverSnapshotPath;
        sessionConfig.takeoverSeatName = headlessTakeover.takeoverSeatName;
        sessionConfig.seed = headlessTakeover.seed;
        Server::writeHeadlessLog(QString("[AUTOTEST] takeover snapshot: %1 seat: %2")
            .arg(sessionConfig.takeoverSnapshotPath, sessionConfig.takeoverSeatName));
    }
    Server::writeHeadlessLog(QString("[AUTOTEST] Game Seed: %1").arg(sessionConfig.seed));
    Room *room = new Room(this, mode, sessionConfig);
    if (!room->hasLuaRuntime()) {
        delete room;
        Server::writeHeadlessLog(QString("Game %1 FAILED - Lua state is null").arg(gameCount));
        qApp->exit(1);
        return;
    }
    if (!room->isTakeoverReady()) {
        Server::writeHeadlessLog(QString("ERROR: Game %1 takeover rejected: %2").arg(gameCount).arg(room->takeoverError()));
        delete room;
        qApp->exit(1);
        return;
    }
    if (!m_headlessReplayDirectory.isEmpty()) {
        QString error;
        if (!room->m_gameSession->enableHeadlessRecording(m_headlessReplayDirectory, gameCount, &error)) {
            writeHeadlessLog(QStringLiteral("ERROR: Cannot initialize replay recording: %1").arg(error));
            delete room;
            qApp->exit(1);
            return;
        }
    }

    // Automated tests: speed up headless runs by skipping AI pacing and the start countdown (see
    // roomthread.cpp delay() and room.cpp run()'s using_countdown), and clear
    // AIDelay (also used by msleep(Config.AIDelay) during 1v1/3v3 general selection).
    room->setProperty("to_test", "headless");
    Config.AIDelay = Config.OriginAIDelay = 0;

    QPointer<Room> roomPtr(room);
    int currentGameCount = gameCount;
    connect(room, &Room::preparation_failed, this, [this, roomPtr, currentGameCount](const QString &reason) {
        Server::writeHeadlessLog(QString("ERROR: Game %1 preparation failed: %2").arg(currentGameCount).arg(reason));
        // Preparation runs in Room itself. Dispose only after its worker has returned.
        auto disposed = std::make_shared<bool>(false);
        auto finishFailure = [roomPtr, disposed, reason]() {
            if (*disposed) return;
            *disposed = true;
            if (!roomPtr) { qApp->exit(1); return; }
            if (auto *replay = roomPtr->m_gameSession->headlessReplay()) {
                QString error;
                if (!replay->finish(QStringLiteral("failed"), QString(), reason, &error))
                    Server::writeHeadlessLog(QStringLiteral("ERROR: Replay save failed: %1").arg(error));
            }
            QObject::connect(roomPtr.data(), &QObject::destroyed, qApp, []() { qApp->exit(1); });
            roomPtr->deleteLater();
        };
        // Connect first so a worker finishing concurrently cannot leave us waiting forever.
        if (roomPtr)
            connect(roomPtr.data(), &QThread::finished, this, finishFailure, Qt::QueuedConnection);
        if (!roomPtr || !roomPtr->isRunning())
            finishFailure();
    });
    // A takeover restore failure throws GameFinished without game_over. Wait for
    // RoomThread without blocking main (see Family C below), then stop the run.
    connect(room, &Room::takeover_failed, this, [this, roomPtr, currentGameCount](const QString &reason) {
        Server::writeHeadlessLog(QString("ERROR: Game %1 takeover failed: %2").arg(currentGameCount).arg(reason));
        QTimer *pollTimer = new QTimer(this);
        connect(pollTimer, &QTimer::timeout, this, [roomPtr, pollTimer, reason]() {
            RoomThread *rt = roomPtr ? roomPtr->getThread() : nullptr;
            if (rt && rt->isRunning())
                return;
            pollTimer->stop();
            pollTimer->deleteLater();
            if (roomPtr && roomPtr->m_gameSession->headlessReplay()) {
                QString error;
                roomPtr->m_gameSession->headlessReplay()->finish(QStringLiteral("failed"), QString(), reason, &error);
            }
            qApp->exit(1);
        });
        pollTimer->start(100);
    }, Qt::QueuedConnection);
    connect(room, &Room::game_over, this, [this, roomPtr, currentGameCount, gameLimit](const QString &winner) {
        Server::writeHeadlessLog(QString(">>> Game %1 finished. Winner: %2 <<<").arg(currentGameCount).arg(winner));

        auto recordingSaved = std::make_shared<bool>(true);
        auto continueAfterRoom = [this, currentGameCount, gameLimit, recordingSaved]() {
            releaseFreedRoomHeap();
            if (!*recordingSaved) { qApp->exit(1); return; }
            if (currentGameCount < gameLimit) {
                startHeadlessGame();
            } else {
                Server::writeHeadlessLog(">>> All games completed. Exiting. <<<");
                qApp->quit();
            }
        };
        disposeRoomWhenStopped(this, roomPtr, continueAfterRoom, [currentGameCount]() {
            Server::writeHeadlessLog("WARNING: Room workers still stopping (game "
                + QString::number(currentGameCount) + "); continuing asynchronous wait");
        }, [recordingSaved, winner](Room *finishedRoom) {
            if (auto *replay = finishedRoom->m_gameSession->headlessReplay()) {
                QString error;
                const QString failure = finishedRoom->getTag(QStringLiteral("HeadlessReplayError")).toString();
                *recordingSaved = replay->finish(failure.isEmpty() ? QStringLiteral("completed") : QStringLiteral("failed"),
                                                winner, failure, &error) && failure.isEmpty();
                Server::writeHeadlessLog(*recordingSaved
                    ? QStringLiteral("[AUTOTEST] Replay saved: %1/index.json").arg(replay->directory())
                    : QStringLiteral("ERROR: Replay save failed: %1 %2").arg(failure, error));
            }
        });
    });

    for (int i = 0; i < playerCount; i++) {
        ServerPlayer *player = room->addAIPlayer();
        if (i == 0)
            player->setOwner(true);
        room->signup(player, QString("AI_Bot_%1").arg(i), "", true);
    }

    if (auto *replay = room->m_gameSession->headlessReplay()) replay->completeBootstrap();
    room->start();
}

void Server::startTestGame(const QString &scenarioFile, bool headless)
{
    Q_UNUSED(scenarioFile);

    if (headless) {
        isHeadlessMode = true;
        writeHeadlessLog(">>> Test Scenario Headless Mode Started <<<");
    }

    if (!headless) {
        if (!listen()) {
            qDebug() << "Failed to start server for test game";
            qApp->quit();
            return;
        }
        qDebug() << "Server listening on port" << Config.ServerPort;
    }

    int playerCount = Sanguosha->getTestScenarioPlayerCount();
    if (playerCount <= 0) {
        qDebug() << "Invalid test scenario: no players defined";
        qApp->quit();
        return;
    }

    qDebug() << "Starting test game with" << playerCount << "players";
    if (headless) {
        writeHeadlessLog(QString("Starting test game with %1 players").arg(playerCount));
    }

    const GameSessionConfig sessionConfig = gameSessionConfig(0);
    if (headless)
        writeHeadlessLog(QString("[AUTOTEST] Game Seed: %1").arg(sessionConfig.seed));
    Room *room = new Room(this, "test_scenario", sessionConfig);
    if (!room->hasLuaRuntime()) {
        delete room;
        qDebug() << "Test game FAILED - Lua state is null";
        qApp->quit();
        return;
    }

    if (headless) {
        // Automated tests: headless acceleration, same as startHeadlessGame.
        room->setProperty("to_test", "headless");
        Config.AIDelay = Config.OriginAIDelay = 0;
    }

    QPointer<Room> roomPtr(room);
    connect(room, &Room::game_over, this, [this, roomPtr, headless](const QString &winner) {
        qDebug() << "Test game finished. Winner:" << winner;

        disposeRoomWhenStopped(this, roomPtr, [headless]() {
            if (headless) {
                qDebug() << "Test completed. Exiting.";
                qApp->quit();
            }
        }, []() {
            qWarning("Test game Room workers still stopping; continuing asynchronous wait");
        });
    });

    for (int i = 0; i < playerCount; i++) {
        ServerPlayer *player = room->addAIPlayer();
        player->setAI(new AI(player));
        if (i == 0) {
            player->setOwner(true);
        }
        QString screenName = (i == 0 && !headless) ? "Player" : QString("TestBot_%1").arg(i);
        room->signup(player, screenName, "", true);
        if (i == 0 && !headless) {
            name2objname.insert(screenName, player->objectName());
            players.insert(player->objectName(), player);
        }
    }

    room->start();
}

#endif
