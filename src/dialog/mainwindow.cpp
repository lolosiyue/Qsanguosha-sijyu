#include "author-session.h"
#include "mainwindow.h"
#include <QScopedValueRollback>
#if !defined(QSAN_XP_LEGACY)
#include "desktop-game-presentation.h"
#include "input/input-mode-tracker.h"
#endif
#include "startscene.h"
#include "roomscene.h"
#include "server.h"
#include "room.h"
#include "correction-inspector.h"
#include "generaloverview.h"
#include "cardoverview.h"
#include "ui_mainwindow.h"
#include "scenario-overview.h"
#include "window.h"
#include "pixmapanimation.h"
#include "theme-pack-dialog.h"
#include "record-analysis.h"
#include "banipdialog.h"
#ifdef Q_OS_ANDROID
#include "android-content-dialog.h"
#include "floatingball.h"
#include "room-overlay-host.h"
#include <QActionGroup>
#endif
#include "recorder.h"
#include "lua.hpp"
#include "engine.h"
#include "connectiondialog.h"
#include "configdialog.h"
#include "settingssession.h"
#include "serversetupsession.h"
#include "clientstruct.h"
#include "client.h"
#ifdef Q_OS_ANDROID
#include "client-live-session.h"
#include "protocol/session/session-payloads.h"
#endif
#include "clientplayer.h"
#include "game-session-config.h"
#include "game-snapshot.h"
#include "replay-takeover-validation.h"
// Automated-test diagnostics and the --asset-root forwarding both use QSanRuntimePaths, not just the XP legacy path.
#include "runtime-paths.h"
#if !defined(QSAN_XP_LEGACY) && !defined(Q_OS_WASM)
#include "auto-update.h"
#endif
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
#include "client/character-growth-profile.h"
#include "package-manager-dialog.h"
#include "update-dialog.h"
#include "update-build.h"
#include "version.h"
#include "scenario-work-dialog.h"
#include "scenario-work-library.h"
#include "work-scenario.h"
#include "scenario-work.h"
#if QSAN_ENABLE_QML
#include "career-run.h"
#include "roguelike-run.h"
#endif
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QGroupBox>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextDocumentFragment>
#include <limits>
#include <QUuid>
#include <QMenu>
#include "package-catalog.h"
#include "rules-content-manifest.h"
#include <QDirIterator>
#include <QJsonArray>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#endif
#ifdef QSAN_XP_LEGACY
#include "local-server-controller.h"
#include <QInputDialog>
#endif
#include "replay-index.h"
#include "settings.h"
#include "button.h"
#include "build-features.h"
#include "android-dialog-fit.h"
#ifdef Q_OS_ANDROID
#include <QDesktopServices>
#endif
#if QSAN_ENABLE_QML
#include "authorcontentlibrary.h"
#include "homecontroller.h"
#include "pointer-effect-overlay.h"
#include "pointer-hover-delivery.h"
#include "socket.h"
#ifndef Q_OS_ANDROID
#include "client-live-session.h"
#endif
#endif
#include "game-view.h"
#include "crashhandler.h"
#if QSAN_ENABLE_QML
#include "skin-image-provider.h"
#endif
#ifdef AUDIO_SUPPORT
#include "audio.h"
#endif
#include <QStackedWidget>
#include <QLabel>
#include <QFrame>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#ifdef Q_OS_ANDROID
#include <QMenu>
#include <QPointer>
#include <QToolButton>
#include <QInputMethod>
#include <QSaveFile>
#include <QStandardPaths>
#include <QWindow>
#endif
#if QSAN_ENABLE_QML
#include <QQuickWidget>
#include <QQuickItem>
#include <QQuickView>
#endif
#include <QTimer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QCryptographicHash>
#include <QTextStream>
#if QSAN_ENABLE_QML
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlError>
#include <QtQml>
#endif
#include <QFile>
#include <QDebug>
#include <algorithm>

namespace {

QString requestedHomeRenderHost()
{
    const QString prefix = QStringLiteral("--home-render-host=");
    const QStringList arguments = QCoreApplication::arguments();
    for (const QString &argument : arguments) {
        if (!argument.startsWith(prefix))
            continue;
        const QString value = argument.mid(prefix.size()).trimmed().toLower();
        if (value == QLatin1String("widget") || value == QLatin1String("view"))
            return value;
        qWarning().noquote() << "Unknown home render host:" << value
                            << "(using widget)";
        break;
    }
    return QStringLiteral("widget");
}

QString localLoadingBackdropPath()
{
	QStringList candidates;
	const QString configuredPath = Config.BackgroundImage.trimmed();
	if (!configuredPath.isEmpty()) {
		candidates << (QDir::isAbsolutePath(configuredPath)
			? configuredPath : QSanRuntimePaths::assetPath(configuredPath));
	}
	candidates << QSanRuntimePaths::assetPath(
		QStringLiteral("image/system/backdrop/default.jpg"));
	candidates << QSanRuntimePaths::assetPath(
		QStringLiteral("image/system/backdrop/new-version.jpg"));

	for (const QString &candidate : candidates) {
		if (QFileInfo(candidate).isFile())
			return candidate;
	}
	return QString();
}

class LocalLoadingPage final : public QWidget
{
public:
	explicit LocalLoadingPage(QWidget *parent = nullptr)
		: QWidget(parent)
	{
		setAttribute(Qt::WA_OpaquePaintEvent);
	}

	void setBackgroundImage(const QString &path)
	{
		if (path == m_backgroundPath)
			return;
		m_backgroundPath = path;
		m_background = QPixmap(path);
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::SmoothPixmapTransform);
		painter.fillRect(rect(), QColor(QStringLiteral("#081321")));

		if (!m_background.isNull() && width() > 0 && height() > 0) {
			const qreal targetRatio = qreal(width()) / qreal(height());
			const qreal imageRatio = qreal(m_background.width())
				/ qreal(m_background.height());
			QRectF sourceRect(QPointF(0, 0), m_background.size());
			if (targetRatio > imageRatio) {
				const qreal sourceHeight = m_background.width() / targetRatio;
				sourceRect.setTop((m_background.height() - sourceHeight) / 2.0);
				sourceRect.setHeight(sourceHeight);
			} else {
				const qreal sourceWidth = m_background.height() * targetRatio;
				sourceRect.setLeft((m_background.width() - sourceWidth) / 2.0);
				sourceRect.setWidth(sourceWidth);
			}
			painter.drawPixmap(QRectF(rect()), m_background, sourceRect);
		}

		QLinearGradient shade(0, 0, width(), height());
		shade.setColorAt(0.0, QColor(3, 10, 19, 220));
		shade.setColorAt(0.55, QColor(8, 20, 33, 168));
		shade.setColorAt(1.0, QColor(3, 10, 18, 205));
		painter.fillRect(rect(), shade);

		QLinearGradient lowerFade(0, height() * 0.35, 0, height());
		lowerFade.setColorAt(0.0, QColor(5, 13, 23, 0));
		lowerFade.setColorAt(1.0, QColor(5, 13, 23, 145));
		painter.fillRect(rect(), lowerFade);
	}

private:
	QString m_backgroundPath;
	QPixmap m_background;
};

}

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
struct ScenarioWorkSessionState
{
    ScenarioWork::WorkLaunch launch;
    ScenarioWork::StageRunResult result;
    bool resultReady = false;
    bool progressSaved = false;
    bool stopping = false;
    bool privateBattle = false;
    bool career = false;
    QString progressError;
    QString privateBattleExitError;
    QPointer<Client> client;
    QList<std::function<void()>> restoreActions;

    // The legacy engine reads Config throughout a game. Keep these overrides
    // in memory for this private session and restore only after its worker exits.
    template<typename T> void overrideValue(T &target, const T &value)
    {
        const T previous = target;
        restoreActions.append([&target, previous]() { target = previous; });
        target = value;
    }
    ~ScenarioWorkSessionState()
    {
        for (int i = restoreActions.size() - 1; i >= 0; --i) restoreActions.at(i)();
    }
};

static QString scenarioWorkLibraryRoot()
{
    return QSanRuntimePaths::userDataPath(QStringLiteral("scenario-works"));
}

static const ScenarioWork::SceneDefinition *scenarioWorkScene(const ScenarioWork::WorkLaunch &launch)
{
    for (const auto &entry : launch.work.entries) {
        if (entry.id != launch.entryId) continue;
        for (const auto &candidate : launch.work.scenes)
            if (candidate.id == entry.sceneId && candidate.revision == entry.sceneRevision) return &candidate;
    }
    return nullptr;
}
#endif

MainWindow::MainWindow(QWidget *parent)
	: QMainWindow(parent), ui(new Ui::MainWindow), server(nullptr)
{
	ui->setupUi(this);
	addAction(ui->actionGeneralAuthorWorkbench);
    installAndroidDialogFit(qApp); // Shared fitting also serves desktop portrait preview.

    QAction *correctionAction = ui->menuOptions->addAction(tr("Skill correction inspector (read-only)"));
    correctionAction->setObjectName(QStringLiteral("actionCorrectionInspector"));
    correctionAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    connect(correctionAction, &QAction::triggered, this, [this] {
        QStringList choices;
        QList<std::shared_ptr<CorrectionTraceStore>> available;
        if (server) for (Room *room : server->findChildren<Room *>()) {
            if (!room->roomRuntime() || room->roomRuntime()->correctionTraces()->closed()) continue;
            available << room->roomRuntime()->correctionTraces();
            choices << tr("Server room %1").arg(room->getId());
        }
        if (ClientInstance && !ClientInstance->correctionTraces()->closed()) {
            available << ClientInstance->correctionTraces();
            choices << tr("Client calculations (visible state)");
        }
        if (available.isEmpty()) {
            QMessageBox::information(this, tr("Corrections"), tr("Start or join a game first."));
            return;
        }
        int index = 0;
        if (available.size() > 1) {
            bool ok = false;
            const QString choice = QInputDialog::getItem(this, tr("Corrections"), tr("Calculation source"), choices, 0, false, &ok);
            if (!ok) return;
            index = choices.indexOf(choice);
        }
        // Bind each window to its store so rematches cannot reopen an old session's view.
        const QString name = QStringLiteral("correctionInspector_%1").arg(quintptr(available.at(index).get()), 0, 16);
        if (auto *existing = findChild<QDialog *>(name)) { existing->show(); existing->raise(); existing->activateWindow(); return; }
        auto *dialog = new CorrectionInspector(available.at(index), choices.at(index), this);
        dialog->setObjectName(name);
        dialog->show();
    });

	// Keep the state shortcut independent of the table's legacy hotkey setting.
	ui->menuOptions->addSeparator();
	QAction *stateAction = ui->menuOptions->addAction(tr("Game State"));
	stateAction->setObjectName(QStringLiteral("actionGameStateSnapshot"));
	stateAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
	// The snapshot and control panel are separate non-modal top-level windows.
	stateAction->setShortcutContext(Qt::ApplicationShortcut);
	connect(stateAction, &QAction::triggered, this, [this]() {
		if (RoomScene *room = qobject_cast<RoomScene *>(scene)) room->showGameStateSnapshot();
	});
	QAction *controlAction = ui->menuOptions->addAction(tr("Game Control Panel"));
	controlAction->setObjectName(QStringLiteral("actionGameControlPanel"));
	connect(controlAction, &QAction::triggered, this, [this]() {
		if (RoomScene *room = qobject_cast<RoomScene *>(scene)) room->showGameControlPanel();
	});
    QAction *inspectorAction = ui->menuOptions->addAction(tr("Player Details"));
    inspectorAction->setObjectName(QStringLiteral("actionRoomPlayerInspector"));
    connect(inspectorAction, &QAction::triggered, this, [this]() {
        if (gameView) gameView->showPlayerInspector();
    });

	setWindowTitle(tr("Sanguosha")+" 岁末 "+Sanguosha->getVersionNumber());

	// Register the lobby window with the crash handler; RoomScene updates it for games and replays.
	CrashHandler::setGamePhase(CrashHandler::PhaseLobby);

	scene = nullptr;

	connection_dialog = new ConnectionDialog(this);
	connect(ui->actionStart_Game, SIGNAL(triggered()), connection_dialog, SLOT(exec()));
	connect(connection_dialog, SIGNAL(accepted()), this, SLOT(startConnection()));

	// Wire the shared settings session once for both settings views.
	settingsSession = new SettingsSession(this);
	config_dialog = new ConfigDialog(settingsSession, this);
	connect(ui->actionConfigure, SIGNAL(triggered()), config_dialog, SLOT(show()));
	connect(settingsSession, &SettingsSession::backgroundChanged, this, &MainWindow::changeBackground);
	connect(settingsSession, &SettingsSession::uiScaleChanged, this, &MainWindow::setUiScale);
#if !defined(QSAN_XP_LEGACY)
	// Queued: the toggle runs inside a QML click handler or a closing dialog.
	connect(settingsSession, &SettingsSession::bigPictureChanged,
		this, &MainWindow::applyBigPictureMode, Qt::QueuedConnection);
#endif
#if !QSAN_ENABLE_QML
	// Without the QML home, "reloading" the home page refits the start scene.
	connect(settingsSession, &SettingsSession::backgroundChanged, this, &MainWindow::reloadHomePage);
#endif
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	// The home works page and the library dialog are views over one library.
	m_scenarioWorkLibrary = new ScenarioWorkLibrary(scenarioWorkLibraryRoot(), this);
	connect(m_scenarioWorkLibrary, &ScenarioWorkLibrary::playRequested, this,
		[this](const ScenarioWork::WorkLaunch &launch) {
			if (auto *library = findChild<ScenarioWorkLibraryDialog *>(QStringLiteral("scenarioWorkLibrary")))
				library->close();
			startScenarioWork(launch);
		}, Qt::QueuedConnection);
#if QSAN_ENABLE_QML
	m_roguelikeRun = new RoguelikeRun(
		QDir(QSanRuntimePaths::userDataRoot()).filePath(QStringLiteral("roguelike/expedition.json")), this);
	connect(m_roguelikeRun, &RoguelikeRun::battleRequested, this,
		[this](const ScenarioWork::WorkLaunch &launch, quint64 seed) {
			startScenarioWork(launch, seed);
		}, Qt::QueuedConnection);
	m_careerRun = new CareerRun(QSanRuntimePaths::userDataPath(QStringLiteral("career/xuzhou.json")), this);
	connect(m_careerRun, &CareerRun::battleRequested, this,
		[this](const ScenarioWork::WorkLaunch &launch, quint64 seed) {
			startScenarioWork(launch, seed, true);
		}, Qt::QueuedConnection);
#endif
#endif

	connect(ui->actionAbout_Qt, SIGNAL(triggered()), qApp, SLOT(aboutQt()));

	pageStack = new QStackedWidget(this);

#if QSAN_ENABLE_QML
	homeController = new HomeController(this);
	m_authorContent = new AuthorContentLibrary(this);
	connect(settingsSession, &SettingsSession::visualModeChanged, homeController, &HomeController::notifyVisualSettings);
	connect(settingsSession, &SettingsSession::themeChanged, homeController, &HomeController::themeChanged);
	connect(settingsSession, &SettingsSession::backgroundChanged, homeController, &HomeController::backgroundChanged);
	// Queued: the home server page starts from inside its own QML click handler.
	serverSetupSession = new ServerSetupSession(this);
	connect(serverSetupSession, &ServerSetupSession::startRequested,
		this, &MainWindow::launchServer, Qt::QueuedConnection);
	m_homeRenderHost = requestedHomeRenderHost();
	if (m_homeRenderHost == QLatin1String("view")) {
		homeWindow = new QQuickView;
		homeWindow->setResizeMode(QQuickView::SizeRootObjectToView);
		// HomeScene has no implicit size. Seed the native window before it is
		// embedded; afterwards the container owns geometry and keeps it synced.
		const QSize initialHomeSize = Config.value(
			QStringLiteral("WindowSize"), QSize(1366, 706)).toSize();
		homeWindow->resize(initialHomeSize.expandedTo(QSize(1, 1)));
		homePageWidget = QWidget::createWindowContainer(homeWindow, pageStack);
		homePageWidget->setObjectName(QStringLiteral("homeQuickViewContainer"));
		homePageWidget->setFocusPolicy(Qt::StrongFocus);
		qsanEnableWidgetPointerHover(homePageWidget);
	} else {
		homeWidget = new QQuickWidget(pageStack);
		homeWidget->setResizeMode(QQuickWidget::SizeRootObjectToView);
		qsanEnableWidgetPointerHover(homeWidget);
		homeWidget->installEventFilter(new PointerHoverForwardFilter(homeWidget));
		homePageWidget = homeWidget;
	}
	homeQmlEngine()->addImageProvider(SkinImageProvider::Id, new SkinImageProvider);
	qInfo().noquote() << "Home render host:" << m_homeRenderHost;
#endif
	gameView = new FitView(nullptr, this);
	connect(settingsSession, &SettingsSession::visualModeChanged, gameView, &FitView::applyVisualMode);

#if QSAN_ENABLE_QML
	setHomeSceneClearColor(QColor(QStringLiteral("#0B1A2E")));
	pageStack->addWidget(homePageWidget);
#endif
	setupLocalLoadingPage();
#ifdef QSAN_XP_LEGACY
	setupLocalServerController();
#endif
	pageStack->addWidget(gameView);

	setCentralWidget(pageStack);
#if QSAN_ENABLE_QML && !defined(Q_OS_LINUX)
	// Linux/WSLg: this tool window covers the room and eats clicks. The table
	// must receive the pointer directly. Windows keeps the click-through effect.
	m_pointerOverlay = new PointerEffectOverlay(this);
#endif
	restoreFromConfig();
#ifdef Q_OS_ANDROID
	setupAndroidUi();
	connect(qGuiApp, &QGuiApplication::applicationStateChanged, this,
		&MainWindow::handleApplicationStateChanged);
#endif

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (!AuthorSession::isActive()) {
        QAction *growthAction = ui->menuGame->addAction(tr("Character Growth"));
        growthAction->setObjectName(QStringLiteral("actionCharacterGrowth"));
        connect(growthAction, &QAction::triggered, this, [this] { openCharacterGrowth(); });
    }
#endif
    if (!AuthorSession::isActive())
        setupHomePage();
#ifdef Q_OS_ANDROID
	restoreAndroidOfflineMarker();
#endif
    if (AuthorSession::isActive())
        showLocalLoadingPage(tr("Initializing local rules and AI..."));
    else
        showHomePage();

	addAction(ui->actionShow_Hide_Menu);
	addAction(ui->actionFullscreen);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	QAction *worksAction = ui->menuGame->addAction(tr("Scenario Works"));
	worksAction->setObjectName(QStringLiteral("actionScenarioWorks"));
	worksAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
	addAction(worksAction);
	connect(worksAction, &QAction::triggered, this, &MainWindow::openScenarioWorks);
	QMenu *packageMenu = menuBar()->addMenu(tr("Packages"));
	packageMenu->addAction(tr("Manage packages..."), this, [this]() {
		PackageManagerDialog::openManager(QSanRuntimePaths::assetRoot(),
			QSanRuntimePaths::userDataRoot(), this);
	});
	packageMenu->addAction(tr("Manage theme packs..."), this, [this]() { ThemePackDialog::openManager(this); });
#endif

	connect(ui->actionRestart_Game, &QAction::triggered, this, [this]() {
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
        if (m_scenarioWork) {
            if (m_scenarioWork->privateBattle) return;
            const auto launch = m_scenarioWork->launch;
            leaveScenarioWork([this, launch]() { startScenarioWork(launch); });
            return;
        }
#endif
        startConnection();
    });
	connect(ui->actionReturn_to_Main_Menu, &QAction::triggered, this, [this]() {
		showHomePage();
	});

	// Big-picture sessions launch fullscreen like Steam Big Picture. The saved
	// WindowState is left untouched; closeEvent skips persisting the forced flag.
	m_bigPictureApplied = qsanBigPictureModeActive();
	if (m_bigPictureApplied) {
		setWindowState(windowState() | Qt::WindowFullScreen);
		// The EWMH hint needs a window manager; without one (bare Xvfb, SteamOS
		// game-mode edge cases) the flag alone leaves the window unresized.
		if (QScreen *screen = QGuiApplication::primaryScreen())
			setGeometry(screen->geometry());
	}

	systray = nullptr;
#if QSAN_ENABLE_QML && !defined(QSAN_XP_LEGACY) && !defined(Q_OS_WASM)
	QSanUpdates::startAutomaticUpdate(this, QSanRuntimePaths::userDataRoot(), [this] {
		return pageStack->currentWidget() == homePageWidget && !server
			&& !QApplication::activeModalWidget();
	});
#endif
}

void MainWindow::setupHomePage()
{
#if QSAN_ENABLE_QML
	const QUrl homeUrl(QStringLiteral("qrc:/QSanguosha/Home/HomeScene.qml"));

	qInfo().noquote() << "Home QRC exists:"
		<< QFile::exists(QStringLiteral(":/QSanguosha/Home/HomeScene.qml"));

	setHomeSceneClearColor(homeController && homeController->isDarkTheme()
		? QColor(QStringLiteral("#0B1A2E"))
		: QColor(QStringLiteral("#DCEEFF")));

	if (homeWidget) {
		connect(homeWidget, &QQuickWidget::statusChanged, this,
			[this](QQuickWidget::Status status) {
				const HomeSceneLoadState state = status == QQuickWidget::Ready
					? HomeSceneLoadState::Ready
					: status == QQuickWidget::Error
						? HomeSceneLoadState::Error
						: status == QQuickWidget::Loading
							? HomeSceneLoadState::Loading : HomeSceneLoadState::Null;
				updateHomeSceneLoadState(state);
			});
	} else if (homeWindow) {
		connect(homeWindow, &QQuickView::statusChanged, this,
			[this](QQuickView::Status status) {
				const HomeSceneLoadState state = status == QQuickView::Ready
					? HomeSceneLoadState::Ready
					: status == QQuickView::Error
						? HomeSceneLoadState::Error
						: status == QQuickView::Loading
							? HomeSceneLoadState::Loading : HomeSceneLoadState::Null;
				updateHomeSceneLoadState(state);
			});
	}

	homeRootContext()->setContextProperty(
		QStringLiteral("homeController"), homeController);
	homeRootContext()->setContextProperty(QStringLiteral("authorContent"), m_authorContent);
	homeRootContext()->setContextProperty(
		QStringLiteral("Config"), &Config);
	homeRootContext()->setContextProperty(
		QStringLiteral("settingsSession"), settingsSession);
	homeRootContext()->setContextProperty(
		QStringLiteral("serverSetup"), serverSetupSession);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	homeRootContext()->setContextProperty(
		QStringLiteral("scenarioWorkLibrary"), m_scenarioWorkLibrary);
	homeRootContext()->setContextProperty(QStringLiteral("roguelikeRun"), m_roguelikeRun);
	homeRootContext()->setContextProperty(QStringLiteral("careerRun"), m_careerRun);
#endif

	// QT_QML_IMPORT_PATH is the build machine's Qt qml/ directory.  A packaged layout
	// ships its own QML modules behind bin/qt.conf; adding the build path there makes the
	// bundle load that machine's QML plugins whenever the Qt happens to exist (e.g. on the
	// packager's own machine), which hides a broken bundle.
	const QString qmlImportPath = QStringLiteral(QT_QML_IMPORT_PATH);
	if (!QSanRuntimePaths::isPackaged() && !qmlImportPath.isEmpty() && QDir(qmlImportPath).exists()) {
		qInfo().noquote() << "QML import path:" << qmlImportPath;
		homeQmlEngine()->addImportPath(qmlImportPath);
	}

	qmlRegisterType<HomePointerFxItem>(
		"QSanguosha.HomeFx", 1, 0, "HomePointerFx");

	updateAuthorContentSession();
	setHomeSceneSource(homeUrl);
	connect(homeController, &HomeController::qmlSceneRequested, this,
		[this](const QUrl &source) {
			setHomeSceneSource(source);
			focusHomeScene();
		});

	connect(homeController, &HomeController::quickJoinRequested,
		this, &MainWindow::startLocalConsoleGame);
#ifdef Q_OS_ANDROID
	connect(homeController, &HomeController::contentManagerRequested, this,
		[this]() { AndroidContentDialog::openManager(this); });
#endif
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	connect(homeController, &HomeController::scenarioWorksRequested,
		this, &MainWindow::openScenarioWorks);
	connect(homeController, &HomeController::roguelikeRequested,
		this, &MainWindow::openRoguelike);
	connect(homeController, &HomeController::careerRequested,
		this, &MainWindow::openCareer);
	connect(homeController, &HomeController::characterGrowthRequested,
		this, [this] { openCharacterGrowth(); });
#endif
	connect(homeController, &HomeController::joinGameRequested,
		ui->actionStart_Game, &QAction::trigger);
	connect(homeController, &HomeController::generalsRequested,
		ui->actionGeneral_Overview, &QAction::trigger);
	connect(homeController, &HomeController::cardsRequested,
		ui->actionCard_Overview, &QAction::trigger);
	connect(homeController, &HomeController::replaysRequested,
		ui->actionReplay, &QAction::trigger);
	connect(homeController, &HomeController::replayFileRequested,
		this, &MainWindow::playReplayFile);
	connect(homeController, &HomeController::aboutRequested,
		ui->actionAbout, &QAction::trigger);
	connect(homeController, &HomeController::updateCheckRequested, this, [this]() {
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
		UpdateDialog dialog(QSanRuntimePaths::assetRoot(), QSanRuntimePaths::userDataRoot(),
			QString::fromLatin1(QSanVersion::Number), QString::fromLatin1(QSAN_UPDATE_COMMIT),
			QSAN_UPDATE_CLEAN_BUILD != 0, &Config, this);
		dialog.exec();
#else
		QMessageBox::information(this, tr("Check for updates"),
			tr("Use the project release page to download a compatible build, then exit and install it using your platform tools. Online material installation is currently available on desktop only."));
		QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/lolosiyue/Qsanguosha-sijyu/releases")));
#endif
	});

	// Queued: the home settings page commits from inside its own QML click handler,
	// and the reload replaces that scene.
	connect(settingsSession, &SettingsSession::committed,
		this, &MainWindow::reloadHomePage, Qt::QueuedConnection);

#else
	m_homeSceneReady = true;
	m_homeSceneError.clear();
	emit homeSceneReady();
#endif

	setUiScale(Config.UIScale);
}

bool MainWindow::isHomeSceneReady() const
{
	return m_homeSceneReady;
}

bool MainWindow::hasHomeSceneError() const
{
	return !m_homeSceneError.isEmpty();
}

QString MainWindow::homeSceneError() const
{
	return m_homeSceneError;
}

QQuickItem *MainWindow::homeSceneRootObject() const
{
#if QSAN_ENABLE_QML
	return homeWidget ? homeWidget->rootObject()
		: homeWindow ? homeWindow->rootObject() : nullptr;
#else
	return nullptr;
#endif
}

QUrl MainWindow::homeSceneSource() const
{
#if QSAN_ENABLE_QML
	return homeWidget ? homeWidget->source()
		: homeWindow ? homeWindow->source() : QUrl();
#else
	return QUrl();
#endif
}

QString MainWindow::homeRenderHostName() const
{
	return m_homeRenderHost;
}

HomeController *MainWindow::homeSceneController() const
{
	return homeController;
}

void MainWindow::reloadHomePage()
{
#if QSAN_ENABLE_QML
	if (pageStack->currentWidget() != homePageWidget)
		return;

	setHomeSceneSource(QUrl());
	setHomeSceneSource(QUrl(QStringLiteral("qrc:/QSanguosha/Home/HomeScene.qml")));
	setUiScale(Config.UIScale);
	focusHomeScene();
#else
	changeBackground();
	refitScene();
#endif
}

void MainWindow::setupLocalLoadingPage()
{
	LocalLoadingPage *loadingPage = new LocalLoadingPage(pageStack);
	loadingPage->setBackgroundImage(localLoadingBackdropPath());
	localLoadingPage = loadingPage;
	localLoadingPage->setObjectName(QStringLiteral("localRoomLoadingPage"));
	localLoadingPage->setStyleSheet(QStringLiteral(
		"QFrame#localLoadingPanel {"
		" background-color: rgba(8, 18, 31, 218);"
		" border: 1px solid rgba(226, 190, 119, 108);"
		" border-radius: 18px;"
		"}"
		"QLabel#localLoadingEyebrow { color: #E6C179; font-size: 12px; font-weight: 700; }"
		"QLabel#localLoadingTitle { color: #FFF8E9; }"
		"QLabel#localLoadingSubtitle { color: #B9C9DA; font-size: 14px; }"
		"QLabel#localLoadingStatus { color: #F7FAFE; font-size: 15px; font-weight: 600; }"
		"QFrame#localLoadingDivider { background: rgba(226, 190, 119, 72); border: none; }"
		"QProgressBar#localLoadingProgress {"
		" min-height: 8px; max-height: 8px; border: none; border-radius: 4px;"
		" background: rgba(226, 236, 247, 35);"
		"}"
		"QProgressBar#localLoadingProgress::chunk {"
		" border-radius: 4px; background: #D9AD5C;"
		"}"
		"QPushButton#localLoadingCancel {"
		" min-width: 150px; padding: 8px 22px; color: #FFF8E9;"
		" border: 1px solid rgba(226, 190, 119, 120); border-radius: 6px;"
		" background: rgba(8, 18, 31, 205);"
		"}"
		"QPushButton#localLoadingCancel:hover { background: rgba(217, 173, 92, 95); }"));

	QVBoxLayout *layout = new QVBoxLayout(localLoadingPage);
	layout->setContentsMargins(42, 36, 42, 36);
	layout->addStretch(2);

	QFrame *panel = new QFrame(localLoadingPage);
	panel->setObjectName(QStringLiteral("localLoadingPanel"));
	panel->setMinimumWidth(520);
	panel->setMaximumWidth(680);
	QVBoxLayout *panelLayout = new QVBoxLayout(panel);
	panelLayout->setContentsMargins(54, 42, 54, 44);

	QLabel *eyebrow = new QLabel(panel);
	const QPixmap maiden(QSanRuntimePaths::assetPath(QStringLiteral("image/system/portrait/praying-maiden.svg")));
	if (!maiden.isNull())
		eyebrow->setPixmap(maiden.scaled(144, 132, Qt::KeepAspectRatio, Qt::SmoothTransformation));
	eyebrow->setObjectName(QStringLiteral("localLoadingEyebrow"));
	eyebrow->setAlignment(Qt::AlignCenter);
	panelLayout->addWidget(eyebrow);
	panelLayout->addSpacing(9);

	QLabel *title = new QLabel(tr("Maiden at prayer"), panel);
	title->setObjectName(QStringLiteral("localLoadingTitle"));
	QFont titleFont = title->font();
	titleFont.setPointSize(qMax(24, titleFont.pointSize() + 12));
	titleFont.setBold(true);
	title->setFont(titleFont);
	title->setAlignment(Qt::AlignCenter);
	title->setWordWrap(true);
	panelLayout->addWidget(title);

	QLabel *subtitle = new QLabel(
		tr("Please wait, the game will begin shortly."), panel);
	subtitle->setObjectName(QStringLiteral("localLoadingSubtitle"));
	subtitle->setAlignment(Qt::AlignCenter);
	subtitle->setWordWrap(true);
	panelLayout->addSpacing(8);
	panelLayout->addWidget(subtitle);

	QFrame *divider = new QFrame(panel);
	divider->setObjectName(QStringLiteral("localLoadingDivider"));
	divider->setFixedHeight(1);
	panelLayout->addSpacing(24);
	panelLayout->addWidget(divider);

	localLoadingStatus = new QLabel(panel);
	localLoadingStatus->setObjectName(QStringLiteral("localLoadingStatus"));
	localLoadingStatus->setAlignment(Qt::AlignCenter);
	localLoadingStatus->setWordWrap(true);
	localLoadingStatus->setMinimumHeight(42);
	panelLayout->addSpacing(18);
	panelLayout->addWidget(localLoadingStatus);

	localLoadingProgress = new QProgressBar(panel);
	localLoadingProgress->setObjectName(QStringLiteral("localLoadingProgress"));
	localLoadingProgress->setRange(0, 0);
	localLoadingProgress->setTextVisible(false);
	localLoadingProgress->setMaximumWidth(500);
	panelLayout->addSpacing(7);
	panelLayout->addWidget(localLoadingProgress);

	layout->addWidget(panel, 0, Qt::AlignHCenter);
	layout->addStretch(3);

#ifndef QSAN_XP_LEGACY
	QPushButton *cancel = new QPushButton(tr("Cancel"), localLoadingPage);
	cancel->setObjectName(QStringLiteral("localLoadingCancel"));
	layout->addWidget(cancel, 0, Qt::AlignHCenter);
	connect(cancel, &QPushButton::clicked, this, [this]() {
		if (m_takeoverInProgress) rollbackTakeover(QString());
		else showHomePage();
	});
#endif

    auto fitLoadingPage = [this, panel, layout, panelLayout] {
        const bool compact = Config.responsiveUiEnabled();
        panel->setMinimumWidth(compact ? 0 : 520);
        layout->setContentsMargins(compact ? 12 : 42, compact ? 12 : 36,
                                   compact ? 12 : 42, compact ? 12 : 36);
        panelLayout->setContentsMargins(compact ? 12 : 54, compact ? 20 : 42,
                                        compact ? 12 : 54, compact ? 20 : 44);
        // A hidden loading page must not impose a landscape minimum on the whole stack.
        localLoadingPage->setSizePolicy(compact ? QSizePolicy::Ignored : QSizePolicy::Preferred,
                                         compact ? QSizePolicy::Ignored : QSizePolicy::Preferred);
    };
    connect(&Config, &Settings::uiLayoutChanged, this, fitLoadingPage);
    fitLoadingPage();
	pageStack->addWidget(localLoadingPage);
}

#if QSAN_ENABLE_QML
void MainWindow::updateAuthorContentSession()
{
	if (!m_authorContent || !m_authorContent->available())
		return;

	const auto binding = server ? server->statusSnapshot() : ServerStatusSnapshot();
	const QHostAddress bindAddress(binding.bindAddress);
	if ((binding.port || binding.websocketPort) && (bindAddress.isNull() || !bindAddress.isLoopback())) {
		m_authorContent->setConnectionContext(QStringLiteral("remote"), QStringLiteral("non_loopback_bind"));
		return;
	}

	if (ClientInstance && !ClientInstance->isReplayState()) {
		auto *live = ClientInstance->liveSession();
		auto *socket = live ? live->findChild<ClientSocket *>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
		const QHostAddress peer(socket && socket->isConnected() ? socket->peerAddress() : QString());
		if (peer.isNull()) {
			m_authorContent->setConnectionContext(QStringLiteral("unknown"), QStringLiteral("unknown_endpoint"));
		} else if (!peer.isLoopback()) {
			m_authorContent->setConnectionContext(QStringLiteral("remote"), QStringLiteral("remote_server"));
		} else if (!binding.port || !live || live->options().port != binding.port) {
			m_authorContent->setConnectionContext(QStringLiteral("loopback"), QStringLiteral("unpaired_loopback"));
		} else {
			m_authorContent->setConnectionContext(QStringLiteral("loopback"));
		}
	} else if (server || (pageStack && pageStack->currentWidget() == localLoadingPage)) {
		m_authorContent->setConnectionContext(binding.port ? QStringLiteral("loopback") : QStringLiteral("unknown"),
			binding.port ? QString() : QStringLiteral("unknown_endpoint"));
	} else {
		m_authorContent->setConnectionContext(QStringLiteral("offline"));
	}
}
#endif

void MainWindow::showLocalLoadingPage(const QString &status)
{
    const bool portrait = Config.responsiveUiEnabled() && height() > width();
    QString backdrop = portrait ? Config.value("UI/PortraitBackgroundImage",
        "image/system/portrait/portrait-background.svg").toString() : localLoadingBackdropPath();
    if (portrait && !QFileInfo(backdrop).isFile())
        backdrop = QStringLiteral("image/system/portrait/portrait-background.svg");
	static_cast<LocalLoadingPage *>(localLoadingPage)->setBackgroundImage(backdrop);
	QString displayStatus = status;
	if (status == QLatin1String("Authenticating local server..."))
		displayStatus = tr("Authenticating local server...");
	else if (status == QLatin1String("Validating shared rules..."))
		displayStatus = tr("Validating shared rules...");
	else if (status == QLatin1String("Initializing rules and extensions..."))
		displayStatus = tr("Initializing rules and extensions...");
	else if (status == QLatin1String("Preparing initial room..."))
		displayStatus = tr("Preparing initial room...");
	if (localLoadingStatus)
		localLoadingStatus->setText(displayStatus);
	if (localLoadingProgress) {
		// The phone party preparation makes the bar determinate; every other caller wants it busy.
		localLoadingProgress->setRange(0, 0);
		localLoadingProgress->show();
	}
	menuBar()->hide();
	pageStack->setCurrentWidget(localLoadingPage);
	// Paint the transition before synchronous client/scene setup can block the GUI.
	localLoadingPage->repaint();
#if QSAN_ENABLE_QML
	updateAuthorContentSession();
	if (m_pointerOverlay)
		m_pointerOverlay->setPageEnabled(false);
#endif
}

#if QSAN_ENABLE_QML
QQmlContext *MainWindow::homeRootContext() const
{
	return homeWidget ? homeWidget->rootContext()
		: homeWindow ? homeWindow->rootContext() : nullptr;
}

QQmlEngine *MainWindow::homeQmlEngine() const
{
	return homeWidget ? homeWidget->engine()
		: homeWindow ? homeWindow->engine() : nullptr;
}

QStringList MainWindow::homeQmlErrors() const
{
	QStringList errorTexts;
	const QList<QQmlError> errors = homeWidget ? homeWidget->errors()
		: homeWindow ? homeWindow->errors() : QList<QQmlError>();
	for (const QQmlError &error : errors) {
		qCritical().noquote() << error.toString();
		errorTexts << error.toString();
	}
	return errorTexts;
}

void MainWindow::setHomeSceneSource(const QUrl &source)
{
	if (homeWidget)
		homeWidget->setSource(source);
	else if (homeWindow)
		homeWindow->setSource(source);
}

void MainWindow::setHomeSceneClearColor(const QColor &color)
{
	if (homeWidget)
		homeWidget->setClearColor(color);
	else if (homeWindow)
		homeWindow->setColor(color);
}

void MainWindow::focusHomeScene()
{
	if (homePageWidget)
		homePageWidget->setFocus();
	if (homeWindow)
		homeWindow->requestActivate();
	if (QQuickItem *root = homeSceneRootObject())
		root->forceActiveFocus();
}

void MainWindow::updateHomeSceneLoadState(HomeSceneLoadState state)
{
	qInfo().noquote() << "Home QML status:" << static_cast<int>(state)
		<< "host:" << m_homeRenderHost;
	if (state == HomeSceneLoadState::Null || state == HomeSceneLoadState::Loading) {
		// reloadHomePage() clears the source first. Reloading is neither ready nor failed.
		m_homeSceneReady = false;
		return;
	}
	if (state == HomeSceneLoadState::Ready) {
		m_homeSceneError.clear();
		m_homeSceneReady = homeSceneRootObject() != nullptr;
		if (m_homeSceneReady)
			emit homeSceneReady();
		else {
			m_homeSceneError =
				QStringLiteral("HomeScene reported Ready without a QML root object");
			emit homeSceneFailed(m_homeSceneError);
		}
		return;
	}

	const QStringList errorTexts = homeQmlErrors();
	m_homeSceneReady = false;
	m_homeSceneError = errorTexts.isEmpty()
		? QStringLiteral("HomeScene failed to load (no QQmlError reported)")
		: errorTexts.join(QLatin1Char('\n'));
	emit homeSceneFailed(m_homeSceneError);
}
#endif

void MainWindow::showHomePage()
{
    if (AuthorSession::isActive()) {
        close();
        return;
    }
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork) {
		leaveScenarioWork();
		return;
	}
#endif
#ifdef Q_OS_ANDROID
	m_androidAwaitingStateSync = false;
	gameView->setEnabled(!m_androidApplicationBackgrounded);
	menuBar()->setEnabled(!m_androidApplicationBackgrounded);
	m_androidLocalRoomActive = false;
	m_androidLocalServerListening = false;
	clearAndroidOfflineMarker();
	qApp->setProperty("androidOfflineRoomDead", false);
	if (m_androidMenuButton)
		m_androidMenuButton->hide();
#endif
#ifdef QSAN_XP_LEGACY
	if (localServer && localServer->active()) {
		if (localServer->hostOnly() && localServer->isReady()) {
			StartScene *management = new StartScene;
			management->switchToServer(localServer);
			showGamePage(management);
			return;
		}
		localServer->stop();
	}
	m_localClientPending = false;
#endif
	ServerInfo.DuringGame = false;
	delete systray;
	systray = nullptr;

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	stopPartyHost();
#endif
	if (server) {
		server->deleteLater();
		server = nullptr;
	}
	if (Self) {
		Self->deleteLater();
		Self = nullptr;
		setEngineSelf(nullptr);
	}

	ui->actionStart_Game->setEnabled(true);
	ui->actionStart_Server->setEnabled(true);
	ui->actionReplay->setEnabled(true);
	ui->actionRestart_Game->setEnabled(false);
	ui->actionReturn_to_Main_Menu->setEnabled(false);

	ui->menuCheat->setEnabled(false);
	ui->actionDeath_note->disconnect();
	ui->actionDamage_maker->disconnect();
	ui->actionRevive_wand->disconnect();
	ui->actionExecute_script_at_server_side->disconnect();
	ui->actionState_editor->disconnect();

	addAction(ui->actionShow_Hide_Menu);
	addAction(ui->actionFullscreen);

	ui->actionView_Discarded->setEnabled(false);
	ui->actionView_distance->setEnabled(false);
	ui->actionView_Maxcards->setEnabled(false);
	ui->actionServerInformation->setEnabled(false);
	ui->actionSurrender->setEnabled(false);
	ui->actionNever_nullify_my_trick->setEnabled(false);
	ui->actionSaveRecord->setEnabled(false);
	ui->actionPause_Resume->setEnabled(false);
	ui->actionHide_Show_chat_box->setEnabled(false);

	if (scene) {
		scene->deleteLater();
		scene = nullptr;
	}
	gameView->setScene(nullptr);

	menuBar()->hide();
#if QSAN_ENABLE_QML
	homeController->refreshCharacterImage();
	homeController->refreshPlayerInfo();
	pageStack->setCurrentWidget(homePageWidget);
	focusHomeScene();
	if (m_pointerOverlay)
		m_pointerOverlay->setPageEnabled(false);
#else
	StartScene *startScene = new StartScene;
	startScene->addButton(ui->actionStart_Game);
	startScene->addButton(ui->actionStart_Server);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (auto *works = findChild<QAction *>(QStringLiteral("actionScenarioWorks")))
        startScene->addButton(works);
	if (auto *growth = findChild<QAction *>(QStringLiteral("actionCharacterGrowth")))
		startScene->addButton(growth);
#endif
	startScene->addButton(ui->actionReplay);
	startScene->addButton(ui->actionConfigure);
	startScene->addButton(ui->actionGeneral_Overview);
	startScene->addButton(ui->actionCard_Overview);
	startScene->addButton(ui->actionScenario_Overview);
	startScene->addButton(ui->actionAbout);
	scene = startScene;
	gameView->setScene(scene);
	gameView->refit();
	pageStack->setCurrentWidget(gameView);
	gameView->setFocus();
#endif

	if (ClientInstance) {
		// Cancellation must not dispatch a late room-entry/error callback.
		ClientInstance->disconnect(this);
		ClientInstance->disconnectFromHost();
		delete ClientInstance;
		ClientInstance = nullptr;
	}
#if QSAN_ENABLE_QML
	updateAuthorContentSession();
#endif
	if (Config.FrontBGMVolume > 0 && QFile::exists("audio/system/BGM/front-bgm.ogg")) {
#ifdef AUDIO_SUPPORT
		Audio::playBGM("audio/system/BGM/front-bgm.ogg");
		Audio::setBGMVolume(Config.FrontBGMVolume);
#endif
	}
}

void MainWindow::showGamePage(QGraphicsScene *newScene)
{
	if (scene && scene != newScene)
		scene->deleteLater();

	scene = newScene;

	// The TV / big-picture room is a full-screen 10-foot layout driven by a pad or
	// remote; the desktop menu bar stays hidden there (Alt+M still toggles it).
	menuBar()->setVisible(!qsanBigPictureModeActive());
	gameView->setScene(scene);
	gameView->refit();

	pageStack->setCurrentWidget(gameView);
#if QSAN_ENABLE_QML
	updateAuthorContentSession();
	if (m_pointerOverlay)
		m_pointerOverlay->setPageEnabled(true);
#endif
#ifdef Q_OS_ANDROID
	updateAndroidSafeArea();
	if (m_androidMenuButton)
		m_androidMenuButton->show();
#endif
}

#ifdef Q_OS_ANDROID
void MainWindow::setupAndroidUi()
{
	m_androidMenuButton = new FloatingBall(pageStack);
	m_androidMenuButton->setToolTip(tr("Floating menu"));
	m_androidMenuButton->setAccessibleName(tr("Floating menu"));
	auto *resources = new QAction(tr("Resources and extensions..."), m_androidMenuButton);
	resources->setObjectName(QStringLiteral("actionAndroidContentManager"));
	connect(resources, &QAction::triggered, this, [this]() {
		AndroidContentDialog::openManager(this);
	});
	// The room overlay hides its own menu launcher on Android; its entries live here
	// at one level. Chat stays on the original chat box action.
	auto *responsive = new QAction(tr("Responsive preview"), m_androidMenuButton);
	responsive->setCheckable(true);
	connect(responsive, &QAction::triggered, this, [this](bool checked) {
		if (RoomOverlayHost *overlay = gameView ? gameView->roomOverlay() : nullptr)
			overlay->setResponsiveEnabled(checked);
	});
	auto *gameLog = new QAction(tr("Game log"), m_androidMenuButton);
	gameLog->setCheckable(true);
	connect(gameLog, &QAction::triggered, this, [this]() {
		if (RoomOverlayHost *overlay = gameView ? gameView->roomOverlay() : nullptr)
			overlay->toggleLog();
	});
	auto *handGroup = new QActionGroup(m_androidMenuButton);
	const QList<QPair<QString, RoomLayoutEngine::Handedness>> hands = {
		{tr("One-handed: none"), RoomLayoutEngine::Handedness::None},
		{tr("One-handed: left"), RoomLayoutEngine::Handedness::Left},
		{tr("One-handed: right"), RoomLayoutEngine::Handedness::Right}};
	for (const auto &hand : hands) {
		QAction *action = handGroup->addAction(hand.first);
		action->setCheckable(true);
		action->setData(static_cast<int>(hand.second));
		connect(action, &QAction::triggered, this, [hand]() {
			Config.setOneHandedness(static_cast<int>(hand.second));
		});
	}
	connect(m_androidMenuButton, &FloatingBall::aboutToShowPanel, this,
		[this, responsive, gameLog, handGroup]() {
		RoomOverlayHost *overlay = gameView ? gameView->roomOverlay() : nullptr;
		responsive->setChecked(overlay && overlay->responsiveEnabled());
		gameLog->setChecked(overlay && overlay->logShown());
		gameLog->setEnabled(overlay && overlay->logToggleEnabled());
		for (QAction *action : handGroup->actions())
			action->setChecked(action->data().toInt() == Config.oneHandedness());
	});
	QAction *inspector = findChild<QAction *>(QStringLiteral("actionRoomPlayerInspector"));
	// L2 only: reuse live desktop actions; skills stay on the table.
	for (QAction *action : {ui->actionGeneral_Overview, ui->actionCard_Overview,
		ui->actionScenario_Overview, ui->actionConfigure, resources,
		ui->actionServerInformation, ui->actionSaveRecord, ui->actionPause_Resume,
		ui->actionHide_Show_chat_box, responsive, inspector, gameLog})
		m_androidMenuButton->addPanelAction(action);
	for (QAction *action : handGroup->actions())
		m_androidMenuButton->addPanelAction(action);
	m_androidMenuButton->addPanelAction(ui->actionSurrender);
	if (auto *action = findChild<QAction *>(QStringLiteral("actionGameStateSnapshot")))
		m_androidMenuButton->addPanelAction(action);
	if (auto *action = findChild<QAction *>(QStringLiteral("actionCorrectionInspector")))
		m_androidMenuButton->addPanelAction(action);
	if (auto *action = findChild<QAction *>(QStringLiteral("actionGameControlPanel")))
		m_androidMenuButton->addPanelAction(action);
	// Child actions alone do not inherit their parent menu's cheat permission.
	for (QAction *action : ui->menuCheat->actions())
		if (!action->isSeparator())
			m_androidMenuButton->addPanelAction(action, ui->menuCheat->menuAction());
	m_androidMenuButton->hide();
	connect(qApp->inputMethod(), &QInputMethod::keyboardRectangleChanged,
		this, &MainWindow::updateAndroidSafeArea);
	connect(qApp->inputMethod(), &QInputMethod::visibleChanged,
		this, &MainWindow::updateAndroidSafeArea);
	connect(pageStack, &QStackedWidget::currentChanged, this, [this]() {
		if (pageStack->currentWidget() != gameView)
			m_androidMenuButton->hide();
	});
	pageStack->installEventFilter(this);
	installEventFilter(this);
	updateAndroidSafeArea();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
	if ((watched == pageStack && (event->type() == QEvent::Resize
			|| event->type() == QEvent::Move || event->type() == QEvent::Show))
		|| (watched == this && event->type() == QEvent::SafeAreaMarginsChange)) {
		// Wait for the page layout to settle before mapping safe-area coordinates.
		QTimer::singleShot(0, this, &MainWindow::updateAndroidSafeArea);
	}
	return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateAndroidSafeArea()
{
	if (!m_androidMenuButton || !pageStack)
		return;
	QMargins margins;
	if (windowHandle())
		margins = windowHandle()->safeAreaMargins();
    const QMargins systemMargins = margins;
	const QRect windowRect = geometry();
	QRect keyboardRect = qApp->inputMethod()->keyboardRectangle().toRect();
	if (QWindow *focusWindow = QGuiApplication::focusWindow())
		keyboardRect.translate(focusWindow->mapToGlobal(QPoint(0, 0)));
	if (qApp->inputMethod()->isVisible() && !keyboardRect.isEmpty() && windowRect.intersects(keyboardRect))
		margins.setBottom(qMax(margins.bottom(), qBound(0,
			windowRect.bottom() - keyboardRect.top() + 1, windowRect.height())));
	// Convert window-local insets to pageStack coordinates (the menu bar is outside it).
	const QRect safeRect = rect().marginsRemoved(margins);
	const QRect pageSafeRect(pageStack->mapFrom(this, safeRect.topLeft()), safeRect.size());
	m_androidMenuButton->setAvailableGeometry(
		pageSafeRect.intersected(pageStack->rect()).adjusted(8, 8, -8, -8));
    gameView->setStableSafeAreaMargins(systemMargins);
	gameView->setSafeAreaMargins(margins);
	if (scene) {
		if (RoomScene *roomScene = qobject_cast<RoomScene *>(scene))
			roomScene->setSafeAreaMargins(margins);
	}
}

void MainWindow::updateAndroidLocalRoomLifecycle(bool backgrounded)
{
	if (!server || !m_androidLocalRoomActive)
		return;
	const QList<Room *> rooms = server->findChildren<Room *>();
	for (Room *room : rooms) {
		if (room && room->isSinglePlayerMode()) {
			room->setApplicationBackgrounded(backgrounded);
			return;
		}
	}
}

void MainWindow::handleApplicationStateChanged(Qt::ApplicationState state)
{
	const bool backgrounded = state != Qt::ApplicationActive;
	qApp->setProperty("qsan.application_suspended", backgrounded);
	qApp->setProperty("qsan.application_suspended_offline", m_androidLocalRoomActive);
	if (backgrounded == m_androidApplicationBackgrounded) {
		updateAndroidSafeArea();
		return;
	}
	m_androidApplicationBackgrounded = backgrounded;
	menuBar()->setEnabled(!backgrounded && !m_androidAwaitingStateSync);
	if (gameView)
		gameView->setEnabled(!backgrounded && !m_androidAwaitingStateSync);
	if (m_androidMenuButton)
		m_androidMenuButton->setEnabled(!backgrounded && !m_androidAwaitingStateSync);
	if (RoomScene *roomScene = qobject_cast<RoomScene *>(scene))
		roomScene->setApplicationSuspended(backgrounded, m_androidLocalRoomActive);
#ifdef AUDIO_SUPPORT
	Audio::setApplicationSuspended(backgrounded);
#endif
	if (backgrounded) {
		updateAndroidLocalRoomLifecycle(true);
		return;
	}
	updateAndroidLocalRoomLifecycle(false);
	if (!m_androidLocalRoomActive && qobject_cast<RoomScene *>(scene)
		&& ClientInstance && !ClientInstance->isReplayState()) {
		// A reconnect snapshot reconstructs legacy ClientPlayer and card models.
		// Destroy their scene first, while Self and ClientInstance still refer to
		// the old client; its destructor must not clear a newly created Self.
		m_androidAwaitingStateSync = true;
		gameView->setEnabled(false);
		menuBar()->setEnabled(false);
		if (m_androidMenuButton) m_androidMenuButton->setEnabled(false);
		showLocalLoadingPage(tr("Reconnecting to the game..."));
		gameView->setScene(nullptr);
		delete scene;
		scene = nullptr;
		ClientInstance->disconnect(this);
		ClientInstance->disconnectFromHost();
		delete ClientInstance;
		startConnectionWithReconnect(true);
	}
	if (m_androidLocalRoomWaitingForForeground) {
		m_androidLocalRoomWaitingForForeground = false;
		QTimer::singleShot(0, this, [this]() { completeLocalRoomStart(); });
	}
	updateAndroidSafeArea();
}

QString MainWindow::androidOfflineMarkerPath() const
{
	return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
		+ QStringLiteral("/userdata/offline-session.json");
}

void MainWindow::writeAndroidOfflineMarker(const QString &reason)
{
	const QString path = androidOfflineMarkerPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
		return;
	QJsonObject marker;
	marker.insert(QStringLiteral("state"), QStringLiteral("dead"));
	marker.insert(QStringLiteral("reason"), reason);
	marker.insert(QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
	file.write(QJsonDocument(marker).toJson(QJsonDocument::Compact));
	file.commit();
}

void MainWindow::clearAndroidOfflineMarker()
{
	QFile::remove(androidOfflineMarkerPath());
}

void MainWindow::restoreAndroidOfflineMarker()
{
	QFile file(androidOfflineMarkerPath());
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
		return;
	const QJsonObject marker = QJsonDocument::fromJson(file.readAll()).object();
	file.close();
	clearAndroidOfflineMarker();
	if (marker.value(QStringLiteral("state")).toString() != QLatin1String("dead"))
		return;
	QMessageBox::information(this, tr("Local game stopped"),
		tr("The previous offline game stopped unexpectedly. A new local game can be started from the home page."));
}
#endif

// WSLg may place this window at (-32768,-32768) or maximize it beyond the primary screen.
static QRect placedOnScreen(QSize size, QPoint pos)
{
	if (QScreen *screen = QGuiApplication::primaryScreen()) {
		const QRect avail = screen->availableGeometry();
		if (avail.isValid() && !avail.isEmpty()) {
			size = size.expandedTo(QSize(640, 480)).boundedTo(avail.size());
			const int maxX = qMax(avail.left(), avail.right() - size.width() + 1);
			const int maxY = qMax(avail.top(), avail.bottom() - size.height() + 1);
			pos.setX(qBound(avail.left(), pos.x(), maxX));
			pos.setY(qBound(avail.top(), pos.y(), maxY));
		}
	}
	return QRect(pos, size);
}

static void bringClientAreaOnScreen(QWidget *window, bool followPrimary)
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
	static int corrections = 0;
	if (!window || corrections >= 3)
		return;
	QScreen *screen = QGuiApplication::primaryScreen();
	if (!screen)
		return;
	const QRect avail = screen->availableGeometry();
	const QRect frame = window->frameGeometry();
	const QPoint topLeft = frame.topLeft();
	const bool parked = topLeft.x() <= -16000 || topLeft.y() <= -16000;
	// The title bar can remain above the screen even when the client area is centered.
	const bool captionClipped = followPrimary && avail.isValid()
		&& (frame.top() < avail.top() || frame.left() < avail.left());
	const bool offPrimary = followPrimary && avail.isValid()
		&& !avail.contains(frame.center());
	if (!parked && !offPrimary && !captionClipped)
		return;
	++corrections;
	if (window->isMaximized() || window->isFullScreen())
		window->showNormal();
	const QPoint frameMargin = window->geometry().topLeft() - frame.topLeft();
	const QPoint target(avail.left() + 8, avail.top() + 8);
	const QRect placed = placedOnScreen(window->size(), target + frameMargin);
	window->resize(placed.size());
	window->move(placed.topLeft());
#else
	Q_UNUSED(window);
	Q_UNUSED(followPrimary);
#endif
}

// --window-geometry=WxH+X+Y lets test runners tile several clients; the forced
// geometry is neither clamped to 640x480 nor persisted on close.
static QRect commandLineWindowGeometry()
{
	static const QRegularExpression spec(QStringLiteral(R"(^--window-geometry=(\d+)x(\d+)\+(\d+)\+(\d+)$)"));
	foreach (const QString &arg, qApp->arguments()) {
		const QRegularExpressionMatch m = spec.match(arg);
		if (m.hasMatch())
			return QRect(m.captured(3).toInt(), m.captured(4).toInt(),
				m.captured(1).toInt(), m.captured(2).toInt());
	}
	return QRect();
}

void MainWindow::saveWindowPlacement()
{
	if (commandLineWindowGeometry().isValid())
		return;
	const QRect placed = placedOnScreen(size(), pos());
	Config.setValue("WindowSize", placed.size());
	Config.setValue("WindowPosition", placed.topLeft());
	Config.setValue("WindowState", (int)windowState());
}

#if !defined(QSAN_XP_LEGACY)
void applyQsanStyleSheet(bool bigPictureMode)
{
	QString style;
	QFile file(QStringLiteral("qss/sanguosha.qss"));
	if (file.open(QIODevice::ReadOnly))
		style += QTextStream(&file).readAll();
	if (bigPictureMode) {
		QFile tvFile(QStringLiteral("qss/bigpicture_tv.qss"));
		if (tvFile.open(QIODevice::ReadOnly))
			style += QTextStream(&tvFile).readAll();
	}
	if (!style.isEmpty())
		qApp->setStyleSheet(style);
}

void MainWindow::applyBigPictureMode()
{
	// Preview, Cancel and preview again can queue several calls; only a real change acts.
	const bool enabled = qsanBigPictureModeActive();
	if (enabled == m_bigPictureApplied)
		return;
	m_bigPictureApplied = enabled;
	applyQsanStyleSheet(enabled);
	InputModeTracker::instance()->setHideCursorInGamepadMode(enabled);
#ifndef Q_OS_ANDROID
	if (enabled) {
		// closeEvent does not save the desktop placement while the mode is on.
		if (!isFullScreen())
			saveWindowPlacement();
		setWindowState(windowState() | Qt::WindowFullScreen);
	} else {
		setWindowState(windowState() & ~Qt::WindowFullScreen);
		restoreWindowPlacement();
	}
#endif
#if QSAN_ENABLE_QML
	homeController->notifyVisualSettings();
#endif
	if (RoomSceneInstance && pageStack->currentWidget() == gameView)
		menuBar()->setVisible(!enabled);
	if (RoomSceneInstance)
		RoomSceneInstance->gamePresentation()->syncBigPictureMode();
	gameView->refit();
	// The stylesheet resized the open dialog's content, and the window behind it moved.
	if (config_dialog->isVisible()) {
		QTimer::singleShot(0, config_dialog, [this]() {
			config_dialog->resize(config_dialog->sizeHint());
			config_dialog->move(frameGeometry().center() - config_dialog->rect().center());
		});
	}
}
#endif

void MainWindow::restoreWindowPlacement()
{
#ifdef Q_OS_IOS
	// The desktop window size is landscape. Fill the phone instead, and leave
	// rotation free so portrait and both landscape orientations can resize it.
	if (QScreen *screen = QGuiApplication::primaryScreen())
		setGeometry(screen->geometry());
	setWindowState(windowState() | Qt::WindowFullScreen);
	return;
#endif
	const QSize requested = Config.value("WindowSize", QSize(1366, 706)).toSize();
	const QRect placed = placedOnScreen(requested,
		Config.value("WindowPosition", QPoint(0, 0)).toPoint());
	resize(placed.size());
	move(placed.topLeft());
	Qt::WindowStates window_state = (Qt::WindowStates)Config.value("WindowState").toInt();
#ifdef Q_OS_WIN
	// A client area clamped to the work area still adds the title bar and
	// borders, pushing the dashboard under the taskbar on 800x600-class screens.
	if (window_state == Qt::WindowNoState
		&& (requested.width() > placed.width() || requested.height() > placed.height()))
		window_state = Qt::WindowMaximized;
#endif
	if (window_state != Qt::WindowMinimized)
		setWindowState(window_state);
	const QRect forced = commandLineWindowGeometry();
	if (forced.isValid()) {
		setWindowState(Qt::WindowNoState);
		resize(forced.size());
		move(forced.topLeft());
	}
}

void MainWindow::restoreFromConfig()
{
	restoreWindowPlacement();

	QFont font;
	if (UiConfig.UIFont != font)
		QApplication::setFont(UiConfig.UIFont, "QTextEdit");

	ui->actionEnable_Hotkey->setChecked(Config.EnableHotKey);
	ui->actionNever_nullify_my_trick->setChecked(Config.NeverNullifyMyTrick);
	ui->actionNever_nullify_my_trick->setEnabled(false);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork) {
		event->ignore();
		leaveScenarioWork([this]() { close(); });
		return;
	}
#endif
#ifdef Q_OS_ANDROID
	// A completed close is a normal exit; leave the marker only for process death.
	clearAndroidOfflineMarker();
#endif
#ifdef QSAN_XP_LEGACY
	if (localServer && localServer->active()) {
		event->ignore();
		m_closeAfterServer = true;
		if (ClientInstance) ClientInstance->disconnectFromHost();
		showLocalLoadingPage(tr("Stopping local server..."));
		localServer->stop();
		return;
	}
#endif
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	stopPartyHost();
#endif
	// This process owns the server, and Room shutdown is asynchronous. Keep the event loop running until beginShutdown() completes.
	// Quitting immediately would destroy Room while its game thread may still read it.
	// RoomThread can also block on a BlockingQueuedConnection back to main.

	if (server && !server->shutdownComplete()) {
		// Hide the window during shutdown so another close event cannot re-enter cleanup.
		hide();
		QPointer<Server> hostedServer(server);
		hostedServer->beginShutdown();
		QEventLoop drainLoop;
		QTimer drainPoll;
		QElapsedTimer drainTimer;
		drainTimer.start();
		connect(&drainPoll, &QTimer::timeout, &drainLoop,
			[&drainLoop, &drainTimer, hostedServer]() {
				if (!hostedServer || hostedServer->shutdownComplete()
					|| drainTimer.elapsed() >= 30000)
					drainLoop.quit();
			});
		drainPoll.start(25);
		drainLoop.exec();
	}

	// A user-initiated close is a normal exit; suppress crash reports during later Engine/Lua/SWIG teardown.

	CrashHandler::beginShutdown();

	// A forced TV fullscreen session must not overwrite desktop geometry/state.
    if (!AuthorSession::isActive() && !qsanBigPictureModeActive())
        saveWindowPlacement();

	QMainWindow::closeEvent(event);
    qApp->exit(m_authorExitCode);
}

// Record the main window geometry and screen for crash reports.
static void reportWindowState(QWidget *w)
{
	QRect g = w->geometry();
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
	QScreen *scr = QGuiApplication::screenAt(g.center());
#else
	QScreen *scr = Q_NULLPTR;
	const QList<QScreen *> screens = QGuiApplication::screens();
	foreach (QScreen *candidate, screens) {
		if (candidate->geometry().contains(g.center())) {
			scr = candidate;
			break;
		}
	}
	if (scr == Q_NULLPTR)
		scr = QGuiApplication::primaryScreen();
#endif
	QString name = scr ? scr->name() : QString();
	CrashHandler::setWindowState(g.x(), g.y(), g.width(), g.height(),
		(const wchar_t *)name.utf16());
}

void MainWindow::showEvent(QShowEvent *event)
{
	QMainWindow::showEvent(event);
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
	QTimer::singleShot(0, this, [this]() { bringClientAreaOnScreen(this, true); });
	QTimer::singleShot(200, this, [this]() { bringClientAreaOnScreen(this, true); });
#endif
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
	QMainWindow::resizeEvent(event);
	reportWindowState(this);
#ifdef Q_OS_ANDROID
	updateAndroidSafeArea();
#endif
}

void MainWindow::moveEvent(QMoveEvent *event)
{
	QMainWindow::moveEvent(event);
	reportWindowState(this);
	bringClientAreaOnScreen(this, false);
}

MainWindow::~MainWindow()
{
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	stopPartyHost();
#endif
	shutdownUi();
	delete ui;
	QSanSkinFactory::destroyInstance();
}

void MainWindow::shutdownUi()
{
	if (!pageStack)
		return;
	setUpdatesEnabled(false);
	hide();
#if QSAN_ENABLE_QML
	delete m_pointerOverlay;
	m_pointerOverlay = nullptr;
	// Unload bindings before the global Config object begins destruction.
	setHomeSceneSource(QUrl());
#endif
	// Secondary document views must detach before the scene's documents die.
	// Keep Engine/Client and the GL viewport alive while destroying scene items.
	gameView->setScene(nullptr);
	delete scene;
	scene = nullptr;

	// Destroy both rendering hosts synchronously. deleteLater cannot be relied
	// on after exec(), and live GL contexts must not reach Qt's static teardown.
	QWidget *pages = takeCentralWidget();
	pageStack = nullptr;
	gameView = nullptr;
	homePageWidget = nullptr;
	homeWidget = nullptr;
	homeWindow = nullptr;
	localLoadingPage = nullptr;
	localLoadingStatus = nullptr;
	localLoadingProgress = nullptr;
	delete pages;
}

void MainWindow::gotoScene(QGraphicsScene *newScene)
{
	fprintf(stderr, "gotoScene is deprecated, use showGamePage\n");
	showGamePage(newScene);
}

void MainWindow::refitScene()
{
	if (gameView)
		gameView->refit();
}

void MainWindow::setUiScale(qreal scale)
{
	if (gameView)
		gameView->setUiScale(scale);
#if QSAN_ENABLE_QML
	if (QQuickItem *root = homeSceneRootObject())
		root->setProperty("uiScale", scale);
#endif
}

void MainWindow::on_actionExit_triggered()
{
	QMessageBox::StandardButton result;
	result = QMessageBox::question(this,
		tr("Sanguosha"),
		tr("Are you sure to exit?"),
		QMessageBox::Ok | QMessageBox::Cancel);
	if (result == QMessageBox::Ok) {
		delete systray;
		systray = nullptr;
		close();
	}
}

void MainWindow::on_actionStart_Server_triggered()
{
    if (AuthorSession::isActive())
        return;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (m_scenarioWork) return;
#endif
#ifdef QSAN_XP_LEGACY
	if (localServer->active()) return;
#endif
	static ServerDialog *dialog = new ServerDialog(this);
	int accept_type = dialog->config();
	if (accept_type == 0)
		return;
	launchServer(accept_type);
}

// accept_type follows ServerDialog::config(): -1 starts a console game, 1 hosts a server,
// 2 hosts a phone party through the dedicated server.
void MainWindow::launchServer(int accept_type)
{
#ifdef QSAN_XP_LEGACY
	showLocalLoadingPage(tr("Starting local server..."));
	GameSessionConfig session;
	const QVariant seed = qApp->property("xpGameSeed");
	if (seed.isValid()) session.seed = seed.toULongLong();
	localServer->start(LocalServerController::Ownership::OwnedHost, accept_type == 1, session);
#else
#ifndef Q_OS_ANDROID
	// Starting any other kind of server ends a running phone party.
	stopPartyHost();
	if (accept_type == 2) {
		startPartyHost();
		return;
	}
#endif
	if (accept_type != 1) {
		// Hosting and joining uses the same deferred room preparation as solo play.
		startLocalConsoleGame();
		return;
	}
	server = new Server(this);
	if (!server->listen()) {
		QMessageBox::warning(this, tr("Warning"), tr("Can not start server!"));
		return;
	}

	server->checkUpnpAndListServer();

	if (accept_type == 1) {
		server->daemonize();

		ui->actionStart_Game->disconnect();
		connect(ui->actionStart_Game, SIGNAL(triggered()), this, SLOT(startGameInAnotherInstance()));

		StartScene *start_scene = new StartScene;
		start_scene->switchToServer(server);
		showGamePage(start_scene);

		if (Config.value("EnableMinimizeDialog").toBool())
			on_actionMinimize_to_system_tray_triggered();
	} else {
		Config.HostAddress = "127.0.0.1";
		startConnectionWithReconnect(false);
	}
#endif
}

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
namespace {
namespace party {

// Windows compares paths without regard to case.
QString pathKey(const QString &path)
{
#ifdef Q_OS_WIN
	return path.toCaseFolded();
#else
	return path;
#endif
}

bool isLink(const QFileInfo &info)
{
	return info.isSymLink() || info.isJunction();
}

// Removes a link, never its target. Windows needs rmdir for a directory link.
bool removeLink(const QString &path)
{
	return QFile::remove(path) || QDir().rmdir(path);
}

bool isSafeRelativePath(const QString &path)
{
	if (path.isEmpty() || path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char('\\'))
		|| path.contains(QLatin1Char(':')))
		return false;
	const QStringList parts = path.split(QLatin1Char('/'));
	for (const QString &part : parts) {
		if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String(".."))
			return false;
	}
	return true;
}

// Directories below lua/ai that the AI writes at run time.
bool isAiRuntimeDirectory(const QString &name)
{
	static const QStringList names = {QStringLiteral("logs"), QStringLiteral("data"),
		QStringLiteral("temp"), QStringLiteral("runtime"), QStringLiteral("backup"),
		QStringLiteral("backups")};
	return names.contains(name, Qt::CaseInsensitive);
}

// True for anything at or below such a directory inside lua/ai.
bool isAiRuntimeData(const QString &relative, bool isDirectory)
{
	const QStringList parts = relative.split(QLatin1Char('/'));
	if (parts.size() < 3 || parts.at(0).compare(QLatin1String("lua"), Qt::CaseInsensitive) != 0
		|| parts.at(1).compare(QLatin1String("ai"), Qt::CaseInsensitive) != 0)
		return false;
	const int end = isDirectory ? parts.size() : parts.size() - 1;
	for (int i = 2; i < end; ++i) {
		if (isAiRuntimeDirectory(parts.at(i)))
			return true;
	}
	return false;
}

// Content is copied only from plain files that are reached without crossing a link.
bool isRegularContentFile(const QString &root, const QString &relative)
{
	if (!isSafeRelativePath(relative))
		return false;
	QString current = root;
	const QStringList parts = relative.split(QLatin1Char('/'));
	for (const QString &part : parts) {
		current = QDir(current).filePath(part);
		if (isLink(QFileInfo(current)))
			return false;
	}
	return QFileInfo(current).isFile();
}

// Same selection as _collect_ai in tools/package-web-solo.py: every *.lua below lua/ai except
// .git and the directories the AI writes at run time.
bool collectAiFiles(const QString &directory, const QString &relative, QStringList *files,
	QString *invalidPath)
{
	const QFileInfoList entries = QDir(directory).entryInfoList(
		QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
	for (const QFileInfo &entry : entries) {
		const QString name = entry.fileName();
		const QString childRelative = relative + QLatin1Char('/') + name;
		const bool skipped = name.compare(QLatin1String(".git"), Qt::CaseInsensitive) == 0
			|| isAiRuntimeDirectory(name);
		if (isLink(entry)) {
			if (skipped)
				continue;
			*invalidPath = childRelative;
			return false;
		}
		if (entry.isDir()) {
			if (!skipped && !collectAiFiles(entry.filePath(), childRelative, files, invalidPath))
				return false;
		} else if (entry.isFile() && name.endsWith(QLatin1String(".lua"), Qt::CaseInsensitive)) {
			files->append(childRelative);
		}
	}
	return true;
}

// The files the dedicated server needs, relative to the asset root. It matches
// _declared_closure plus _collect_ai in tools/package-web-solo.py, read from the loaded engine.
bool collectContent(QStringList *files, QString *invalidPath)
{
	const QString assetRoot = QSanRuntimePaths::assetRoot();
	QSet<QString> seen;
	const auto add = [&](const QString &relative) {
		if (!isRegularContentFile(assetRoot, relative)) {
			*invalidPath = relative;
			return false;
		}
		if (!seen.contains(pathKey(relative))) {
			seen.insert(pathKey(relative));
			files->append(relative);
		}
		return true;
	};

	const QStringList core = {QStringLiteral("lua/config.lua"), QStringLiteral("lua/sanguosha.lua"),
		QStringLiteral("lua/utilities.lua"), QStringLiteral("lua/sgs_ex.lua"),
		QStringLiteral("lua/lib/json.lua")};
	for (const QString &path : core) {
		if (!add(path))
			return false;
	}
	const QStringList delivered = QSanRules::manifestDeliveredFiles(Sanguosha->rulesContentManifest());
	for (const QString &path : delivered) {
		if (!add(path))
			return false;
	}
	const QSanPackages::Catalog catalog = QSanPackages::activeCatalog();
	for (const QSanPackages::Package &package : catalog.packages) {
		const QString prefix = QStringLiteral("packages/") + package.id + QLatin1Char('/');
		if (!add(prefix + QStringLiteral("manifest.json")))
			return false;
		const QJsonArray listed = package.manifest.value(QStringLiteral("files")).toArray();
		for (const QJsonValue &entry : listed) {
			if (!add(prefix + entry.toObject().value(QStringLiteral("path")).toString()))
				return false;
		}
	}
	// The engine reads runtime-content.json, or else runtime-content-base.json, when one exists.
	for (const QString &descriptor : {QStringLiteral("runtime-content.json"),
			QStringLiteral("runtime-content-base.json")}) {
		if (QFileInfo::exists(QSanRuntimePaths::assetPath(descriptor))) {
			if (!add(descriptor))
				return false;
			break;
		}
	}

	const QFileInfo aiRoot(QSanRuntimePaths::assetPath(QStringLiteral("lua/ai")));
	QStringList ai;
	if (!aiRoot.isDir() || isLink(aiRoot)) {
		*invalidPath = QStringLiteral("lua/ai");
		return false;
	}
	if (!collectAiFiles(aiRoot.filePath(), QStringLiteral("lua/ai"), &ai, invalidPath))
		return false;
	if (ai.isEmpty()) {
		*invalidPath = QStringLiteral("lua/ai");
		return false;
	}
	ai.append(QStringLiteral("lua/lib/middleclass.lua"));
	for (const QString &path : ai) {
		if (!add(path))
			return false;
	}
	return true;
}

// A file or link below user-data/etc would stop the server from sealing its rules identity.
bool hasFileBelow(const QString &directory)
{
	if (isLink(QFileInfo(directory)))
		return true;
	QDirIterator iterator(directory,
		QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
		QDirIterator::Subdirectories);
	while (iterator.hasNext()) {
		iterator.next();
		if (isLink(iterator.fileInfo()) || iterator.fileInfo().isFile())
			return true;
	}
	return false;
}

// Removes everything below directory that is neither wanted content nor data the game writes
// at run time, then the directories left empty. A link is removed as a link and never followed.
bool pruneRuntime(const QString &directory, const QString &relative, const QSet<QString> &wanted,
	QString *failedPath)
{
	const QFileInfoList entries = QDir(directory).entryInfoList(
		QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
	for (const QFileInfo &entry : entries) {
		const QString childRelative = relative.isEmpty() ? entry.fileName()
			: relative + QLatin1Char('/') + entry.fileName();
		const QString path = entry.filePath();
		bool removed = true;
		if (isLink(entry)) {
			removed = removeLink(path);
		} else if (entry.isDir()) {
			if (isAiRuntimeData(childRelative, true))
				continue;
			if (!pruneRuntime(path, childRelative, wanted, failedPath))
				return false;
			if (QDir(path).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
				removed = QDir().rmdir(path);
		} else if (!wanted.contains(pathKey(childRelative)) && !isAiRuntimeData(childRelative, false)
			&& childRelative.compare(QLatin1String("config.ini"), Qt::CaseInsensitive) != 0) {
			removed = QFile::remove(path);
		}
		if (!removed) {
			*failedPath = path;
			return false;
		}
	}
	return true;
}

// Writes through a temporary file, so an interrupted copy never leaves a partial script behind.
bool copyFile(const QString &source, const QString &destination, const QDateTime &modified)
{
	QFile input(source);
	QSaveFile output(destination);
	if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
		return false;
	for (;;) {
		const QByteArray chunk = input.read(1 << 20);
		if (chunk.isEmpty())
			break;
		if (output.write(chunk) != chunk.size())
			return false;
	}
	if (input.error() != QFileDevice::NoError || !output.commit())
		return false;
	// Equal size and modification time let the next start skip this file.
	QFile stamp(destination);
	if (stamp.open(QIODevice::ReadWrite))
		stamp.setFileTime(modified, QFileDevice::FileModificationTime);
	return true;
}

// The part of preparing the runtime folder that needs the engine and Config, so it stays on
// the GUI thread: checks the folders, lists the content and saves the settings. On failure
// problem holds the message for the user.
bool inspectRuntime(const QString &partyRoot, const QString &runtimeRoot,
	const QString &userDataRoot, QStringList *files, QString *settingsPath, QString *problem)
{
	const auto folderProblem = [problem](const QString &path) {
		*problem = MainWindow::tr("Cannot prepare the phone party folder: %1")
			.arg(QDir::toNativeSeparators(path));
		return false;
	};
	if (!QDir().mkpath(runtimeRoot) || !QDir().mkpath(userDataRoot))
		return folderProblem(partyRoot);
	// runtime/ is rewritten and pruned, so it has to resolve inside the party folder.
	if (pathKey(QFileInfo(runtimeRoot).canonicalFilePath())
		!= pathKey(QFileInfo(partyRoot).canonicalFilePath() + QStringLiteral("/runtime")))
		return folderProblem(runtimeRoot);
	const QString scenarioRoot = userDataRoot + QStringLiteral("/etc");
	if (hasFileBelow(scenarioRoot)) {
		*problem = MainWindow::tr("The phone party data folder holds scenario files that stop "
			"the server from sealing its rules, so it was left untouched. Remove them and try again: %1")
			.arg(QDir::toNativeSeparators(scenarioRoot));
		return false;
	}
	QString invalidPath;
	if (!collectContent(files, &invalidPath)) {
		*problem = MainWindow::tr("The phone party cannot use this game content because the file "
			"is missing, unsafe, or reached through a link: %1").arg(QDir::toNativeSeparators(invalidPath));
		return false;
	}
	Config.sync();
	*settingsPath = QFileInfo(Config.fileName()).absoluteFilePath();
	return true;
}

// The slow part of preparing the runtime folder. It runs on a worker thread and touches only
// the file system: it brings runtimeRoot in line with files and copies the settings next to
// it. progress(done) is called after each file, copied or already current. Returns the path
// that failed, or an empty string when everything is done or the thread was interrupted; an
// interrupted run has already been discarded by its owner.
QString syncRuntime(const QString &assetRoot, const QString &runtimeRoot, const QStringList &files,
	const QString &settingsPath, const std::function<void(int)> &progress)
{
	QSet<QString> wanted;
	for (const QString &relative : files)
		wanted.insert(pathKey(relative));
	QString failedPath;
	if (!pruneRuntime(runtimeRoot, QString(), wanted, &failedPath))
		return failedPath;

	const QThread *worker = QThread::currentThread();
	for (int i = 0; i < files.size(); ++i) {
		if (worker->isInterruptionRequested())
			return QString();
		const QString &relative = files.at(i);
		const QFileInfo source(QDir(assetRoot).filePath(relative));
		const QString destination = QDir(runtimeRoot).filePath(relative);
		const QFileInfo existing(destination);
		if (!(existing.isFile() && !isLink(existing) && existing.size() == source.size()
				&& existing.lastModified() == source.lastModified())) {
			if (!QDir().mkpath(existing.absolutePath())
				|| !copyFile(source.filePath(), destination, source.lastModified()))
				return destination;
		}
		progress(i + 1);
	}

	if (worker->isInterruptionRequested())
		return QString();
	if (!copyFile(settingsPath, runtimeRoot + QStringLiteral("/config.ini"),
			QFileInfo(settingsPath).lastModified()))
		return settingsPath;
	return QString();
}

}
}

void MainWindow::startPartyHost()
{
#ifdef Q_OS_WIN
	const QString serverName = QStringLiteral("qsanguosha_server.exe");
#else
	const QString serverName = QStringLiteral("qsanguosha_server");
#endif
	const QString serverPath = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(serverName);
	if (!QFileInfo(serverPath).isFile()) {
		QMessageBox::warning(this, tr("Warning"),
			tr("The phone party server program was not found: %1").arg(QDir::toNativeSeparators(serverPath)));
		return;
	}
	const QString webRoot = QSanRuntimePaths::assetPath(QStringLiteral("web/dist"));
	if (!QFileInfo(QDir(webRoot).filePath(QStringLiteral("index.html"))).isFile()
		|| !QFileInfo(QDir(webRoot).filePath(QStringLiteral("rules/qsanguosha_client_wasm.bundle.json"))).isFile()) {
		QMessageBox::warning(this, tr("Warning"),
			tr("The phone party web client is missing or incomplete (index.html and "
				"rules/qsanguosha_client_wasm.bundle.json are required): %1")
				.arg(QDir::toNativeSeparators(webRoot)));
		return;
	}

	// The server seals its rules identity only from a root that holds nothing but declared
	// content, so it runs from a prepared copy kept in the per-user data location.
	QString dataRoot = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
	if (dataRoot.isEmpty())
		dataRoot = QDir::homePath() + QStringLiteral("/.local/share");
	const QString partyRoot = QDir::cleanPath(dataRoot + QStringLiteral("/QSanguosha/party-host"));
	const QString runtimeRoot = partyRoot + QStringLiteral("/runtime");
	const QString userDataRoot = partyRoot + QStringLiteral("/user-data");
	showLocalLoadingPage(tr("Preparing phone party files..."));
	QStringList files;
	QString settingsPath;
	QString problem;
	if (!party::inspectRuntime(partyRoot, runtimeRoot, userDataRoot, &files, &settingsPath, &problem)) {
		showHomePage();
		QMessageBox::warning(this, tr("Warning"), problem);
		return;
	}

	// Copying the content is the slow part, so a worker thread does it while the loading page
	// shows the progress. It only posts queued calls back; they are ignored once the run is stopped.
	const int total = files.size();
	localLoadingProgress->setRange(0, total);
	localLoadingProgress->setValue(0);
	localLoadingStatus->setText(tr("Preparing phone party files... %1/%2").arg(0).arg(total));
	const quint64 run = ++m_partyRun;
	const QString assetRoot = QSanRuntimePaths::assetRoot();
	m_partyWorker = QThread::create([this, run, total, assetRoot, runtimeRoot, files, settingsPath,
			serverPath, webRoot, userDataRoot]() {
		QElapsedTimer sinceReport;
		sinceReport.start();
		const QString failedPath = party::syncRuntime(assetRoot, runtimeRoot, files, settingsPath,
			[this, run, total, &sinceReport](int done) {
				if (sinceReport.elapsed() < 50)
					return;
				sinceReport.restart();
				QMetaObject::invokeMethod(this, [this, run, done, total]() {
					if (run != m_partyRun)
						return;
					localLoadingProgress->setValue(done);
					localLoadingStatus->setText(
						tr("Preparing phone party files... %1/%2").arg(done).arg(total));
				}, Qt::QueuedConnection);
			});
		QMetaObject::invokeMethod(this, [this, run, failedPath, serverPath, webRoot, runtimeRoot,
				userDataRoot]() {
			if (run != m_partyRun)
				return;
			m_partyWorker->wait();
			delete m_partyWorker;
			m_partyWorker = nullptr;
			if (!failedPath.isEmpty()) {
				showHomePage();
				QMessageBox::warning(this, tr("Warning"), tr("Cannot prepare the phone party folder: %1")
					.arg(QDir::toNativeSeparators(failedPath)));
				return;
			}
			startPartyServer(serverPath, webRoot, runtimeRoot, userDataRoot);
		}, Qt::QueuedConnection);
	});
	m_partyWorker->start();
}

void MainWindow::startPartyServer(const QString &serverPath, const QString &webRoot,
	const QString &runtimeRoot, const QString &userDataRoot)
{
	// Lua search paths would stop the server from sealing its rules identity, and an asset root
	// override would point it away from the prepared copy.
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	for (const char *name : {"LUA_PATH", "LUA_CPATH", "LUA_INIT", "LUA_PATH_5_4", "LUA_CPATH_5_4",
			"LUA_INIT_5_4", "QSAN_ASSET_ROOT"})
		environment.remove(QString::fromLatin1(name));
	environment.insert(QStringLiteral("QSAN_SESSION_SETTINGS"), runtimeRoot + QStringLiteral("/config.ini"));
	environment.insert(QStringLiteral("QSAN_USER_DATA_ROOT"), userDataRoot);
	// The server quits when this pipe closes, so it cannot outlive the game.
	environment.insert(QStringLiteral("QSAN_MANAGED_CONSOLE"), QStringLiteral("1"));

	// The log scene collects the server's output from its first line. It replaces the loading
	// page once the host page is known, or when the server fails.
	StartScene *partyScene = new StartScene;
	partyScene->switchToPartyHost();
	m_partyScene = partyScene;
	m_partyPageShown = false;
	const QString starting = tr("Starting the phone party server...");
	appendPartyLog(starting);
	localLoadingProgress->setRange(0, 0);
	localLoadingStatus->setText(starting);

	const auto fail = [this](const QString &message) {
		appendPartyLog(message);
		showPartyPage();
		QMessageBox *box = new QMessageBox(QMessageBox::Warning, tr("Warning"), message,
			QMessageBox::Ok, this);
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->open();
	};
	QProcess *process = new QProcess(this);
	m_partyProcess = process;
	m_partyOutput.clear();
	m_partyHostPageSeen = false;
	process->setProgram(serverPath);
	process->setArguments({QStringLiteral("--asset-root"), runtimeRoot,
		QStringLiteral("--web-root"), webRoot,
		QStringLiteral("--web-media-root"), QSanRuntimePaths::assetRoot(),
		QStringLiteral("--bind-address"), QStringLiteral("any-ipv4"),
		QStringLiteral("--port"), QStringLiteral("0"),
		QStringLiteral("--websocket-port"), QStringLiteral("0"),
		QStringLiteral("--web-port"), QStringLiteral("0")});
	process->setWorkingDirectory(runtimeRoot);
	process->setProcessEnvironment(environment);
	process->setProcessChannelMode(QProcess::MergedChannels);
	connect(process, &QProcess::readyReadStandardOutput, this, &MainWindow::readPartyOutput);
	connect(process, &QProcess::errorOccurred, this, [this, process, fail](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart)
			fail(tr("The phone party server could not be started: %1").arg(process->errorString()));
	});
	connect(process, &QProcess::finished, this, [this, fail](int exitCode, QProcess::ExitStatus) {
		readPartyOutput();
		if (!m_partyOutput.isEmpty()) {
			m_partyOutput += '\n';
			readPartyOutput();
		}
		const QString stopped = tr("The phone party server stopped (exit code %1).").arg(exitCode);
		if (m_partyHostPageSeen)
			appendPartyLog(stopped);
		else
			fail(stopped);
	});
	process->start();
}

// Ends a preparation in progress and a running server. Afterwards no worker thread is left, and
// calls the worker queued earlier are ignored because they carry an older run number.
void MainWindow::stopPartyHost()
{
	++m_partyRun;
	if (m_partyWorker) {
		m_partyWorker->requestInterruption();
		m_partyWorker->wait();
		delete m_partyWorker;
		m_partyWorker = nullptr;
	}
	if (m_partyProcess) {
		QProcess *process = m_partyProcess;
		m_partyProcess = nullptr;
		// Nothing the server still prints may reach a scene that is being replaced.
		process->disconnect(this);
		if (process->state() != QProcess::NotRunning) {
			// A server that is still starting does not read its console yet, so asking it to
			// shut down would only freeze the window for the whole wait.
			if (m_partyHostPageSeen) {
				process->write("shutdown\n");
				process->closeWriteChannel();
			}
			if (!m_partyHostPageSeen || !process->waitForFinished(3000)) {
				process->kill();
				process->waitForFinished(2000);
			}
		}
		delete process;
	}
	// A shown scene belongs to the page stack; one that never replaced the loading page does not.
	if (!m_partyPageShown)
		delete m_partyScene.data();
	m_partyScene.clear();
	m_partyPageShown = false;
	m_partyOutput.clear();
	m_partyHostPageSeen = false;
}

void MainWindow::readPartyOutput()
{
	static const QRegularExpression hostPage(
		QStringLiteral("Party host page: (http://127\\.0\\.0\\.1:\\d+/host)"));
	m_partyOutput += m_partyProcess->readAllStandardOutput();
	for (qsizetype newline = m_partyOutput.indexOf('\n'); newline >= 0;
			newline = m_partyOutput.indexOf('\n')) {
		QByteArray raw = m_partyOutput.left(newline);
		m_partyOutput.remove(0, newline + 1);
		if (raw.endsWith('\r'))
			raw.chop(1);
		const QString line = QString::fromUtf8(raw);
		appendPartyLog(line);
		const QRegularExpressionMatch match = hostPage.match(line);
		if (m_partyHostPageSeen || !match.hasMatch())
			continue;
		m_partyHostPageSeen = true;
		showPartyPage();
		QDesktopServices::openUrl(QUrl(match.captured(1)));
		appendPartyLog(tr("Party host page opened in your browser: %1").arg(match.captured(1)));
	}
}

void MainWindow::appendPartyLog(const QString &line)
{
	if (m_partyScene)
		m_partyScene->appendServerLog(line);
}

void MainWindow::showPartyPage()
{
	if (!m_partyScene || m_partyPageShown)
		return;
	m_partyPageShown = true;
	showGamePage(m_partyScene.data());
	// The log page has no other way back to the home page.
	ui->actionReturn_to_Main_Menu->setEnabled(true);
}
#endif

#ifdef QSAN_XP_LEGACY
void MainWindow::setupLocalServerController()
{
	localServer = new LocalServerController(this);
	QPushButton *cancel = new QPushButton(tr("Cancel"), localLoadingPage);
	cancel->setObjectName(QStringLiteral("localLoadingCancel"));
	static_cast<QBoxLayout *>(localLoadingPage->layout())->addWidget(cancel, 0, Qt::AlignHCenter);
	connect(cancel, &QPushButton::clicked, this, [this]() {
		if (m_takeoverInProgress) rollbackTakeover(QString());
		else { localServer->stop(); showHomePage(); }
	});
	connect(localServer, &LocalServerController::progress, this,
		[this](const QString &phase) { if (!m_closeAfterServer) showLocalLoadingPage(phase); });
	connect(localServer, &LocalServerController::ready, this, &MainWindow::completeLocalRoomStart);
	connect(localServer, &LocalServerController::failed, this, [this](const QString &error) {
		if (m_closeAfterServer) return;
		if (m_takeoverInProgress) rollbackTakeover(error);
		else failLocalRoomStart(error);
	});
	connect(localServer, &LocalServerController::takeoverReady, this, [this]() {
		m_takeoverGameStarted = true;
		m_takeoverInProgress = false;
		m_replayRestoreState = ReplayRestoreState();
	});
	connect(localServer, &LocalServerController::takeoverFailed, this, &MainWindow::rollbackTakeover);
	connect(localServer, &LocalServerController::stopped, this, [this](bool graceful) {
		if (!graceful) qWarning("XP helper exit was not a completed graceful shutdown");
		if (m_closeAfterServer) { close(); return; }
		ui->actionStart_Game->disconnect();
		connect(ui->actionStart_Game, SIGNAL(triggered()), connection_dialog, SLOT(exec()));
		ui->actionStart_Server->setEnabled(true);
	});
	connect(localServer, &LocalServerController::commandResult, this,
		[this](const QString &, bool ok, const QJsonObject &body) {
			if (!ok && !m_closeAfterServer && body.value("code").toString() != "cancelled")
				QMessageBox::warning(this, tr("Server command failed"), body.value("code").toString());
		});
}
#endif

void MainWindow::startAuthorStandaloneGame()
{
    if (!AuthorSession::isActive() || m_authorStarted)
        return;
    m_authorStarted = true;
    Config.GameMode = Sanguosha->getGameMode(QStringLiteral("03_1v2"));
    Config.EnableAI = true;
    Config.EnableHegemony = false;
    Config.Enable2ndGeneral = false;
    Config.EnableCheat = false;
    Config.AutoAddRobots = false;
    menuBar()->setEnabled(false);
    startLocalConsoleGame();
}

void MainWindow::startLocalConsoleGame()
{
    if (AuthorSession::isActive() && (!m_authorStarted || server))
        return;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (m_scenarioWork) return;
#endif
#ifdef Q_OS_ANDROID
	// The first offline game is gated on content recovery, not on the media bundle.
	if (!AndroidContentDialog::prepareForGame())
		return;
	m_androidLocalRoomActive = true;
	writeAndroidOfflineMarker(QStringLiteral("process_started"));
#endif
#ifdef QSAN_XP_LEGACY
	if (localServer->active()) return;
	showLocalLoadingPage(tr("Initializing local rules and AI..."));
	GameSessionConfig session;
	const QVariant seed = qApp->property("xpGameSeed");
	if (seed.isValid()) session.seed = seed.toULongLong();
	localServer->start(LocalServerController::Ownership::OwnedPrivate, false, session);
#else
	if (server) {
		server->deleteLater();
		server = nullptr;
	}

	showLocalLoadingPage(tr("Initializing local rules and AI..."));
    GameSessionConfig config;
    config.authorStandalone = AuthorSession::isActive();
    Server *pendingServer = new Server(this, config, Server::InitialRoomPolicy::Deferred);
	server = pendingServer;
	connect(pendingServer, &Server::initialRoomReady, this,
		[this, pendingServer]() {
			if (server == pendingServer)
				completeLocalRoomStart();
		});
	connect(pendingServer, &Server::initialRoomFailed, this,
		[this, pendingServer](const QString &error) {
			if (server == pendingServer)
				failLocalRoomStart(error);
		});

    if (config.authorStandalone) {
        connect(pendingServer, &Server::authorStandaloneFailed, this, &MainWindow::failLocalRoomStart);
        if (!pendingServer->listenOnPrivateLoopback()) {
            failLocalRoomStart(QStringLiteral("Cannot bind the author session to IPv4 loopback"));
            return;
        }
    }
	QString error;
	if (!pendingServer->prepareInitialRoomAsync(&error))
		failLocalRoomStart(error);
#endif
}

void MainWindow::completeLocalRoomStart()
{
#ifdef QSAN_XP_LEGACY
	if (!localServer->isReady()) return;
	if (localServer->hostOnly()) {
		ui->actionStart_Game->disconnect();
		connect(ui->actionStart_Game, SIGNAL(triggered()), this, SLOT(startGameInAnotherInstance()));
		StartScene *management = new StartScene;
		management->switchToServer(localServer);
		showGamePage(management);
		if (Config.value("EnableMinimizeDialog").toBool()) on_actionMinimize_to_system_tray_triggered();
		return;
	}
	Config.HostAddress = localServer->endpoint();
	m_localClientPending = true;
	showLocalLoadingPage(tr("Connecting to local room..."));
	startConnectionWithReconnect(false);
#else
	if (!server)
		return;
	#ifdef Q_OS_ANDROID
	if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
		m_androidLocalRoomWaitingForForeground = true;
		updateAndroidLocalRoomLifecycle(true);
		showLocalLoadingPage(tr("Local room is ready; waiting for foreground..."));
		return;
	}
	#endif
	showLocalLoadingPage(tr("Starting local server..."));
	// Both listeners read the shared host setting synchronously.
	const auto listenLocal = [this]() {
		QScopedValueRollback<QString> bind(Config.BindAddress, QStringLiteral("127.0.0.1"));
		return server->listen();
	};
	#ifdef Q_OS_ANDROID
	const bool listening = m_androidLocalServerListening || listenLocal();
	#else
	const bool privateBattle = AuthorSession::isActive() || (m_scenarioWork && m_scenarioWork->privateBattle);
	const quint16 privatePort = privateBattle ? server->listenOnPrivateLoopback() : 0;
	const bool listening = privateBattle ? privatePort != 0 : listenLocal();
	#endif
	if (!listening) {
		failLocalRoomStart(tr("Can not start server!"));
		return;
	}
	#ifdef Q_OS_ANDROID
	m_androidLocalServerListening = true;
	#endif

	Config.HostAddress = QStringLiteral("127.0.0.1");
	#ifndef Q_OS_ANDROID
	if (privateBattle)
		Config.HostAddress += QStringLiteral(":%1").arg(privatePort);
	#endif
	showLocalLoadingPage(tr("Connecting to local room..."));
	QTimer::singleShot(0, this, [this]() {
		#ifdef Q_OS_ANDROID
		if (QGuiApplication::applicationState() != Qt::ApplicationActive) {
			m_androidLocalRoomWaitingForForeground = true;
			return;
		}
		#endif
		if (server)
			startConnectionWithReconnect(false);
	});
#endif
}

void MainWindow::failLocalRoomStart(const QString &error)
{
    if (AuthorSession::isActive()) {
        qCritical().noquote() << error;
        m_authorExitCode = 6;
        QTimer::singleShot(0, this, [this] { close(); });
        return;
    }
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork) {
#if QSAN_ENABLE_QML
		if (m_scenarioWork->privateBattle) {
			m_scenarioWork->privateBattleExitError = error.isEmpty()
				? (m_scenarioWork->career ? tr("Unable to prepare the career battle.") : tr("Unable to prepare the expedition battle."))
				: error;
			leaveScenarioWork();
			return;
		}
#endif
		leaveScenarioWork([this, error]() { QMessageBox::warning(this, tr("Cannot play work"), error); });
		return;
	}
#endif
#ifdef QSAN_XP_LEGACY
	localServer->stop();
#endif
	Server *failedServer = server;
	server = nullptr;
#ifdef Q_OS_ANDROID
	m_androidLocalRoomWaitingForForeground = false;
	m_androidLocalRoomActive = false;
	m_androidLocalServerListening = false;
#endif
	if (failedServer)
		failedServer->deleteLater();
	showHomePage();
#ifdef Q_OS_ANDROID
#endif
	QMessageBox::warning(this, tr("Warning"), error.isEmpty()
		? tr("Can not prepare local room!") : error);
}

bool MainWindow::preflightTakeover(const QString &snapshotPath,
    const QString &seatName, QString *error) const
{
    return validateReplayTakeover(m_replayRestoreState.valid ? m_replayRestoreState.path : QString(),
                                 snapshotPath, seatName, error);
}

bool MainWindow::stopReplayForTakeover(Replayer *replayer, QString *error) const
{
	if (replayer == nullptr)
		return true;

	if (!replayer->stopAndWait(5000)) {
		if (error)
			*error = tr("Replay worker could not be stopped safely");
		return false;
	}
	return true;
}

void MainWindow::startTakeoverGame(const QString &snapshotPath, const QString &seatName)
{
    if (AuthorSession::isActive())
        return;
#ifdef QSAN_XP_LEGACY
	if (localServer->active()) return;
#endif
	Client *oldClient = ClientInstance;
	Replayer *oldReplayer = oldClient ? oldClient->getReplayer() : nullptr;
	if (oldReplayer == nullptr || !oldReplayer->isValid()) {
		QMessageBox::warning(this, tr("Takeover"),
			tr("Takeover can only be started from a valid replay"));
		return;
	}

	ReplayRestoreState restore;
	restore.path = oldReplayer->getPath();
	restore.pairIndex = oldClient->lastReplayPairIndex();
	restore.speed = oldReplayer->getSpeed();
	restore.perspective = Self ? Self->objectName() : QString();
	restore.previousGameMode = Config.GameMode;
	restore.wasPaused = true;
	restore.valid = true;

	restore.wasPaused = !oldReplayer->isPlaying();

	m_replayRestoreState = restore;
	QString error;
	if (!preflightTakeover(snapshotPath, seatName, &error)) {
		QMessageBox::warning(this, tr("Takeover"), error);
		m_replayRestoreState = ReplayRestoreState();
		return;
	}

	if (!stopReplayForTakeover(oldReplayer, &error)) {
		QMessageBox::warning(this, tr("Takeover"), error);
		return;
	}

	// Teardown happens only after preflight and replay-worker quiescence.  The
	// saved restore state is retained until the new branch has really started.
	oldClient->disconnectFromHost();
	delete oldClient;

	m_takeoverInProgress = true;
	m_takeoverGameStarted = false;
	GameSnapshot selectedSnapshot(snapshotPath);
	const GlobalSnapshot state = selectedSnapshot.getState();
	Config.GameMode = Sanguosha->getGameMode(state.gameMode);
	GameSessionConfig sessionConfig;
	sessionConfig.takeover = true;
	sessionConfig.takeoverSnapshotPath = snapshotPath;
	sessionConfig.takeoverSeatName = seatName;
	bool seedOk = false;
	if (!state.gameplayRng.seed.isEmpty()) {
		const quint64 seed = state.gameplayRng.seed.toULongLong(&seedOk);
		if (seedOk)
			sessionConfig.seed = seed;
	}
#ifdef QSAN_XP_LEGACY
	showLocalLoadingPage(tr("Preparing replay takeover..."));
	localServer->start(LocalServerController::Ownership::OwnedPrivate, false,
		sessionConfig, m_replayRestoreState.path);
#else
	server = new Server(this, sessionConfig);
	connect(server, &Server::takeoverReady, this, [this]() {
		m_takeoverGameStarted = true;
		m_takeoverInProgress = false;
		m_replayRestoreState = ReplayRestoreState();
	});
	connect(server, &Server::takeoverFailed,
		this, &MainWindow::rollbackTakeover);

	if (!server->listen()) {
		rollbackTakeover(tr("Can not start takeover server"));
		return;
	}
	server->checkUpnpAndListServer();
	Config.HostAddress = QStringLiteral("127.0.0.1");
	startConnectionWithReconnect(false);
	QTimer::singleShot(15000, this, [this]() {
		if (m_takeoverInProgress)
			rollbackTakeover(tr("Takeover session did not become ready in time"));
	});
#endif
}

void MainWindow::rollbackTakeover(const QString &reason)
{
#ifdef QSAN_XP_LEGACY
	localServer->stop();
#endif
	if (!reason.isEmpty())
		qWarning().noquote() << "Takeover failed:" << reason;

	const ReplayRestoreState restore = m_replayRestoreState;
	m_takeoverInProgress = false;
	m_takeoverGameStarted = false;
	if (restore.valid && restore.previousGameMode.isValid())
		Config.GameMode = restore.previousGameMode;

	if (ClientInstance) {
		ClientInstance->disconnectFromHost();
		delete ClientInstance;
		ClientInstance = nullptr;
	}
	if (server) {
		delete server;
		server = nullptr;
	}

	showHomePage();
	if (restore.valid)
		reopenReplay(restore);
	else if (!reason.isEmpty())
		QMessageBox::warning(this, tr("Takeover"), reason);
}

bool MainWindow::openReplayAt(QString path, qint64 elapsedMs,
    bool paused, qreal playbackSpeed)
{
    return openReplayPosition(path, -1, paused, playbackSpeed, qMax<qint64>(0, elapsedMs));
}

bool MainWindow::openReplayPosition(QString path, int pairIndex,
    bool paused, qreal playbackSpeed, qint64 elapsedMs)
{
    if (path.isEmpty() || (ClientInstance && !ClientInstance->getReplayer()))
        return false;
    // Validate the destination before retiring the visible replay. This object
    // has no Client globals and never starts a worker.
    Replayer inspected(nullptr, path);
    if (!inspected.isValid()) {
        emit replayOpenFailed(inspected.errorString());
        QMessageBox::warning(this, tr("Replay error"), inspected.errorString());
        return false;
    }
    if (elapsedMs >= 0) pairIndex = inspected.positionAtElapsed(elapsedMs);
    if (!inspected.preparePlayback(pairIndex, paused, playbackSpeed)) return false;

    Client *previous = ClientInstance;
    if (previous) {
        QString error;
        if (!stopReplayForTakeover(previous->getReplayer(), &error)) {
            emit replayOpenFailed(error);
            QMessageBox::warning(this, tr("Replay error"), error);
            return false;
        }
    }
    // Destroy presentation before its players and documents. Pending events
    // targeting the old Client disappear with it; no stale prefix survives.
    gameView->setScene(nullptr);
    delete scene;
    scene = nullptr;
    delete previous;

    Client *client = new Client(this, path);
    Replayer *replayer = client->getReplayer();
    if (!replayer || !replayer->preparePlayback(pairIndex, paused, playbackSpeed)) {
        const QString error = replayer ? replayer->errorString() : tr("Replay loader is unavailable");
        delete client;
        showHomePage();
        emit replayOpenFailed(error);
        QMessageBox::warning(this, tr("Replay error"), error);
        return false;
    }
    // Each new Client receives SETUP once. All subsequent replay events remain
    // queued behind scene construction, including dynamic roster snapshots.
    connect(client, &Client::server_connected, this, &MainWindow::enterRoom,
        Qt::SingleShotConnection);
    const QPointer<Client> pendingClient(client);
    connect(replayer, &Replayer::reconstructionRequested, this,
        [this, pendingClient](int position) {
            if (pendingClient && ClientInstance == pendingClient) seekReplayToPosition(position);
        }, Qt::QueuedConnection);
    connect(replayer, &Replayer::startup_finished, this, [this, pendingClient] {
        if (!pendingClient || ClientInstance != pendingClient) return;
        Client *client = pendingClient.data();
        // The controls were created while consuming SETUP, after the worker
        // queued its prefix. Publish the applied coordinate now, not its cursor.
        emit client->getReplayer()->elasped(int(qMin<qint64>(
            client->lastReplayElapsedMs() / 1000, std::numeric_limits<int>::max())));
        emit client->getReplayer()->seek_finished();
        emit replayPositionReady(client);
    }, Qt::QueuedConnection);
    client->signup();
    return true;
}

void MainWindow::seekReplayToPosition(int pairIndex)
{
    Client *client = ClientInstance;
    Replayer *replayer = client ? client->getReplayer() : nullptr;
    if (!replayer || pairIndex < 0 || pairIndex >= replayer->events().size()) return;
    openReplayPosition(replayer->getPath(), pairIndex,
        !replayer->isPlaying(), replayer->getSpeed());
}

void MainWindow::switchReplayPerspective(const QString &playerName)
{
    Client *client = ClientInstance;
    Replayer *replayer = client ? client->getReplayer() : nullptr;
    if (!replayer || playerName == replayer->sourcePlayerName()) return;
    const qint64 elapsed = client->lastReplayElapsedMs();
    for (const Replayer::Perspective &seat : replayer->perspectives()) {
        if (seat.playerName == playerName && seat.availableFromMs <= elapsed
            && client->getPlayer(playerName)) {
            // The stream identity is independent of historical SWITCH_CONTEXT.
            // Preserve that stream's native operating player and card visibility.
            openReplayAt(seat.path, elapsed, !replayer->isPlaying(), replayer->getSpeed());
            return;
        }
    }
}

void MainWindow::reopenReplay(const ReplayRestoreState &state)
{
    openReplayPosition(state.path, state.pairIndex, state.wasPaused, state.speed);
}

void MainWindow::checkVersion(const QString &server_version, const QString &server_mod, int card_num)
{
	// Automated tests skip package, card-count and version checks because server and client targets may load different packages.
	const bool autotest = !m_takeoverInProgress
		&& (Config.AutoAddRobots || !Config.AutoPickGeneral.isEmpty());
	if (autotest) {
		QFile diag(QSanRuntimePaths::userDataPath("client_autotest_diag.log"));
		if (diag.open(QIODevice::Append | QIODevice::Text)) {
			QTextStream(&diag) << QDateTime::currentDateTime().toString("HH:mm:ss.zzz")
				<< " checkVersion(autotest): server_mod='" << server_mod
				<< "' card_num=" << card_num
				<< " local_card=" << Sanguosha->getCardCount()
				<< " server_ver='" << server_version << "'\n";
		}
		Client *client = qobject_cast<Client *>(sender());
		if (client) {
			connect(client, SIGNAL(server_connected()), this, SLOT(enterRoom()), Qt::UniqueConnection);
			client->signup();
		}
		return;
	}

#ifdef Q_OS_ANDROID
	if (m_androidAwaitingStateSync && (Sanguosha->getMODName() != server_mod
		|| Sanguosha->getCardCount() != card_num || Sanguosha->getVersionNumber() != server_version)) {
		networkError(tr("The server rules or version changed; the game cannot be restored."));
		return;
	}
#endif
	if (Sanguosha->getMODName() != server_mod) {
		if (m_takeoverInProgress) {
			rollbackTakeover(tr("Takeover server MOD does not match the client"));
			return;
		}
		networkError(tr("Client MOD name is not same as the server!"));
		return;
	}

	if (Sanguosha->getCardCount() != card_num) {
		if (m_takeoverInProgress) {
			rollbackTakeover(tr("Takeover server card catalog does not match the client"));
			return;
		}
		networkError(tr("The server card or general catalog does not match the client."));
		return;
	}

	Client *client = qobject_cast<Client *>(sender());
	QString client_version = Sanguosha->getVersionNumber();

	if (server_version == client_version) {
		connect(client, SIGNAL(server_connected()), this, SLOT(enterRoom()), Qt::UniqueConnection);
		client->signup();
		return;
	}

	client->disconnectFromHost();
	if (m_takeoverInProgress) {
		rollbackTakeover(tr("Takeover server and client versions do not match"));
		return;
	}

	QString text = tr("Server version is %1, client version is %2 <br/>").arg(server_version).arg(client_version);
	if (server_version > client_version)
		text.append(tr("Your client version is older than the server's, please update it <br/>"));
	else
		text.append(tr("The server version is older than your client version, please ask the server to update<br/>"));

	static QString link = "https://gitee.com/L-T-Y/QSanguosha-v2";

	text.append(tr("Download link : <a href='%1'>%1</a> <br/>").arg(link));
	networkError(text);
}

void MainWindow::startConnection()
{
    if (AuthorSession::isActive())
        return;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (m_scenarioWork) return;
#endif
	startConnectionWithReconnect(Config.value("EnableReconnection", false).toBool());
}

void MainWindow::startConnectionWithReconnect(bool reconnectRequested)
{
	// Every fresh room entry shares the loading page; foreground state recovery
	// keeps its existing room visible until synchronization has finished.
#ifdef Q_OS_ANDROID
	if (!m_androidAwaitingStateSync)
#endif
		showLocalLoadingPage(tr("Connecting to game room..."));
	// A newly created in-process server has no reconnect target; local callers
	// explicitly pass false while external connections retain the saved option.
	bool fallbackToFreshSignup = true;
#ifdef Q_OS_ANDROID
	// Foreground recovery must restore this seat, never silently join a new room.
	fallbackToFreshSignup = !m_androidAwaitingStateSync;
#endif
	Client *client = new Client(this, QString(), nullptr, m_takeoverInProgress,
		reconnectRequested, fallbackToFreshSignup);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork) m_scenarioWork->client = client;
#endif
#ifdef Q_OS_ANDROID
	for (ClientLiveSession *session : client->findChildren<ClientLiveSession *>()) {
		connect(session, &ClientLiveSession::frontendMessageReceived, client,
			[this, client](const QSanProtocol::ProtocolMessage &message) {
				if (client != ClientInstance || !m_androidAwaitingStateSync
					|| message.command != QSanProtocol::S_COMMAND_STATE_SYNC) return;
				QSanProtocol::StateSyncPayload sync;
				QString error;
				if (QSanProtocol::StateSyncPayload::parse(message.payload, &sync, &error)
					&& sync.phase == QLatin1String("end")) {
					m_androidAwaitingStateSync = false;
					gameView->setEnabled(!m_androidApplicationBackgrounded);
					menuBar()->setEnabled(!m_androidApplicationBackgrounded);
					if (m_androidMenuButton)
						m_androidMenuButton->setEnabled(!m_androidApplicationBackgrounded);
				}
			});
	}
#endif

	connect(client, SIGNAL(version_checked(QString, QString, int)), SLOT(checkVersion(QString, QString, int)));
	connect(client, SIGNAL(error_message(QString)), SLOT(networkError(QString)));
    if (AuthorSession::isActive()) {
        const auto finish = [this] { close(); };
        connect(client, &Client::game_over, this, finish, Qt::QueuedConnection);
        connect(client, &Client::standoff, this, finish, Qt::QueuedConnection);
    }
#if QSAN_ENABLE_QML
	connect(client, &Client::socket_connected, this, &MainWindow::updateAuthorContentSession);
	connect(client, &Client::socket_disconnected, this, &MainWindow::updateAuthorContentSession);
	updateAuthorContentSession();
#endif
}

void MainWindow::on_actionReplay_triggered()
{
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (m_scenarioWork) return;
#endif
	QString location = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
	QString last_dir = Config.value("LastReplayDir").toString();
	if (!last_dir.isEmpty())
		location = last_dir;

	QString filename = QFileDialog::getOpenFileName(this,
		tr("Select a reply file"),
		location,
		tr("Pure text replay file (*.txt);; Image replay file (*.png)"));

	if (filename.isEmpty())
		return;

	QFileInfo file_info(filename);
	last_dir = file_info.absoluteDir().path();
	Config.setValue("LastReplayDir", last_dir);

	openReplayAt(filename);
}

#if QSAN_ENABLE_QML
// The home replays page has already picked the file, so this skips the legacy file dialog.
void MainWindow::playReplayFile(const QString &filename)
{
	openReplayAt(filename);
}
#endif

void MainWindow::networkError(const QString &error_msg)
{
    if (AuthorSession::isActive()) {
        failLocalRoomStart(error_msg);
        return;
    }
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork) {
		if (m_scenarioWork->stopping || m_scenarioWork->resultReady) return;
#if QSAN_ENABLE_QML
		if (m_scenarioWork->privateBattle) {
			static const QRegularExpression htmlBreak(QStringLiteral(R"(<br\s*/?>)"),
				QRegularExpression::CaseInsensitiveOption);
			m_scenarioWork->privateBattleExitError = htmlBreak.match(error_msg).hasMatch()
				? QTextDocumentFragment::fromHtml(error_msg).toPlainText()
				: error_msg;
			const QString runId = m_scenarioWork->launch.runId;
			QTimer::singleShot(0, this, [this, runId]() {
				if (m_scenarioWork && m_scenarioWork->launch.runId == runId && !m_scenarioWork->resultReady)
					leaveScenarioWork();
			});
			return;
		}
#endif
		QTimer::singleShot(0, this, [this, error_msg]() {
			leaveScenarioWork([this, error_msg]() {
				QMessageBox::warning(this, tr("Network error"), error_msg);
			});
		});
		return;
	}
#endif
#ifdef Q_OS_ANDROID
	if (m_androidAwaitingStateSync) {
		// The session may still be dispatching its fatal-error signal. Tear down
		// after that stack unwinds, with the scene preceding its player models.
		QPointer<Client> failedClient = ClientInstance;
		QTimer::singleShot(0, this, [this, failedClient, error_msg]() {
			if (!failedClient || failedClient != ClientInstance) return;
			gameView->setScene(nullptr);
			delete scene;
			scene = nullptr;
			failedClient->disconnect(this);
			failedClient->disconnectFromHost();
			delete failedClient.data();
			showHomePage();
			if (isVisible()) QMessageBox::warning(this, tr("Network error"), error_msg);
		});
		return;
	}
#endif
	if (m_takeoverInProgress) {
		rollbackTakeover(error_msg);
		return;
	}
	if (pageStack->currentWidget() == localLoadingPage) {
		QPointer<Client> failedClient = ClientInstance;
		// Stop late version/signup callbacks now, but delete the client only after
		// its signal emission unwinds. A cancelled/replaced attempt must stay gone.
		if (failedClient) failedClient->disconnect(this);
		QTimer::singleShot(0, this, [this, failedClient, error_msg]() {
			if (!failedClient || failedClient != ClientInstance
				|| pageStack->currentWidget() != localLoadingPage) return;
			showHomePage();
			if (isVisible()) QMessageBox::warning(this, tr("Network error"), error_msg);
		});
		return;
	}
#ifdef QSAN_XP_LEGACY
	if (m_localClientPending) {
		m_localClientPending = false;
		failLocalRoomStart(error_msg);
		return;
	}
#endif
	if (isVisible())
		QMessageBox::warning(this, tr("Network error"), error_msg);
}

void BackLoader::preload()
{
	foreach (QString emotion, G_ROOM_SKIN.getAnimationFileNames()) {
		const QString directory = PixmapAnimation::EmotionDirectory(emotion);
		for (int i = 0; i < PixmapAnimation::GetFrameCount(emotion); i++)
			G_ROOM_SKIN.getPixmapFromFileName(directory + QString::number(i) + QStringLiteral(".png"), true);
	}
}

void MainWindow::enterRoom()
{
	showLocalLoadingPage(tr("Preparing game room..."));
#ifdef QSAN_XP_LEGACY
	m_localClientPending = false;
	// A private ephemeral endpoint is session state, not a saved address.
	if (!localServer->active())
#elif !defined(Q_OS_ANDROID)
	if (!AuthorSession::isActive() && (!m_scenarioWork || !m_scenarioWork->privateBattle))
#endif
	if (!Config.HistoryIPs.contains(Config.HostAddress)) {
		Config.HistoryIPs << Config.HostAddress;
		Config.HistoryIPs.sort();
		Config.setValue("HistoryIPs", Config.HistoryIPs);
	}

	ui->actionStart_Game->setEnabled(false);
	ui->actionStart_Server->setEnabled(false);
	ui->actionReplay->setEnabled(false);
	ui->actionRestart_Game->setEnabled(false);
	ui->actionReturn_to_Main_Menu->setEnabled(false);

	RoomScene *room_scene = new RoomScene(this);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    if (!AuthorSession::isActive())
        connect(room_scene, &RoomScene::characterGrowthResultDialogCreated,
            this, &MainWindow::decorateCharacterGrowthResult);
	if (m_scenarioWork) {
		if (m_scenarioWork->privateBattle)
			ui->actionReturn_to_Main_Menu->setEnabled(true);
		room_scene->setProperty("scenarioWork", true);
		connect(room_scene, &RoomScene::scenarioWorkResultDialogCreated,
			this, &MainWindow::decorateScenarioWorkResult);
	}
#endif
#ifdef Q_OS_ANDROID
	room_scene->setTouchUiEnabled(true);
	room_scene->setApplicationSuspended(m_androidApplicationBackgrounded,
		m_androidLocalRoomActive);
#endif
	ui->actionView_Discarded->setEnabled(true);
	ui->actionView_distance->setEnabled(true);
	ui->actionView_Maxcards->setEnabled(true);
	ui->actionServerInformation->setEnabled(true);
	ui->actionSurrender->setEnabled(true);
	ui->actionNever_nullify_my_trick->setEnabled(true);
	ui->actionSaveRecord->setEnabled(true);
	ui->actionPause_Resume->setEnabled(true);
	ui->actionHide_Show_chat_box->setEnabled(true);

	connect(ClientInstance, SIGNAL(surrender_enabled(bool)), ui->actionSurrender, SLOT(setEnabled(bool)));

	connect(ui->actionView_Discarded, SIGNAL(triggered()), room_scene, SLOT(toggleDiscards()));
	connect(ui->actionView_distance, SIGNAL(triggered()), room_scene, SLOT(viewDistance()));
	connect(ui->actionView_Maxcards, SIGNAL(triggered()), room_scene, SLOT(viewMaxCards()));
	connect(ui->actionServerInformation, SIGNAL(triggered()), room_scene, SLOT(showServerInformation()));
	connect(ui->actionSurrender, SIGNAL(triggered()), room_scene, SLOT(surrender()));
	connect(ui->actionSaveRecord, SIGNAL(triggered()), room_scene, SLOT(saveReplayRecord()));
	connect(ui->actionPause_Resume, SIGNAL(triggered()), room_scene, SLOT(pause()));
	connect(ui->actionHide_Show_chat_box, SIGNAL(triggered()), room_scene, SLOT(setChatBoxVisibleSlot()));

	if (ServerInfo.EnableCheat) {
		ui->menuCheat->setEnabled(true);

		connect(ui->actionDeath_note, SIGNAL(triggered()), room_scene, SLOT(makeKilling()));
		connect(ui->actionDamage_maker, SIGNAL(triggered()), room_scene, SLOT(makeDamage()));
		connect(ui->actionRevive_wand, SIGNAL(triggered()), room_scene, SLOT(makeReviving()));
		connect(ui->actionExecute_script_at_server_side, SIGNAL(triggered()), room_scene, SLOT(doScript()));
		connect(ui->actionState_editor, SIGNAL(triggered()), room_scene, SLOT(changeState()));
	} else {
		ui->menuCheat->setEnabled(false);
		ui->actionDeath_note->disconnect();
		ui->actionDamage_maker->disconnect();
		ui->actionRevive_wand->disconnect();
		ui->actionExecute_script_at_server_side->disconnect();
		ui->actionState_editor->disconnect();
	}

	connect(room_scene, &RoomScene::restart, ui->actionRestart_Game, &QAction::trigger);
	connect(room_scene, SIGNAL(return_to_start()), this, SLOT(showHomePage()));
	connect(room_scene, SIGNAL(game_over_dialog_rejected()), this, SLOT(enableDialogButtons()));
	connect(room_scene, &RoomScene::takeoverRequested,
		this, &MainWindow::startTakeoverGame);
	connect(room_scene, &RoomScene::replayPerspectiveRequested,
		this, &MainWindow::switchReplayPerspective, Qt::QueuedConnection);

	showGamePage(room_scene);
#ifdef Q_OS_ANDROID
	updateAndroidSafeArea();
#endif

	// Automated tests let the owner fill the room with AI and start the game.
	if (Config.AutoAddRobots || m_takeoverInProgress
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
		|| m_scenarioWork
#endif
	) {
		const bool takeoverRobotFill = m_takeoverInProgress;
		QFile diag(QSanRuntimePaths::userDataPath("client_autotest_diag.log"));
		if (Config.AutoAddRobots && diag.open(QIODevice::Append | QIODevice::Text)) {
			QTextStream(&diag) << QDateTime::currentDateTime().toString("HH:mm:ss.zzz")
				<< " enterRoom: AutoAddRobots on, players=" << ClientInstance->getPlayers().length() << "\n";
		}
		QTimer *autoRobotTimer = new QTimer(room_scene);
		autoRobotTimer->setInterval(300);
		QObject::connect(autoRobotTimer, &QTimer::timeout, room_scene,
			[this, autoRobotTimer, takeoverRobotFill]() {
			if (!ClientInstance || (takeoverRobotFill && !m_takeoverInProgress)) {
				autoRobotTimer->stop();
				autoRobotTimer->deleteLater();
				return;
			}
			bool anyOwner = false;
			foreach (const ClientPlayer *p, ClientInstance->getPlayers()) {
				if (p->isOwner()) {
					anyOwner = true;
					break;
				}
			}
			QFile diag(QSanRuntimePaths::userDataPath("client_autotest_diag.log"));
			if (Config.AutoAddRobots && diag.open(QIODevice::Append | QIODevice::Text)) {
				QTextStream(&diag) << QDateTime::currentDateTime().toString("HH:mm:ss.zzz")
					<< " tick: players=" << ClientInstance->getPlayers().length()
					<< " anyOwner=" << anyOwner << "\n";
			}
			if (anyOwner) {
				ClientInstance->addRobot(-1);
				autoRobotTimer->stop();
				autoRobotTimer->deleteLater();
			}
		});
		QTimer::singleShot(15000, autoRobotTimer, &QTimer::stop);
		autoRobotTimer->start();
	}

	emit roomSceneCreated(room_scene);
}

void MainWindow::gotoStartScene()
{
	fprintf(stderr, "gotoStartScene is deprecated, use showHomePage\n");
	showHomePage();
}

void MainWindow::enableDialogButtons()
{
    if (AuthorSession::isActive())
        return;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
	if (m_scenarioWork && m_scenarioWork->privateBattle)
		return;
#endif
	ui->actionRestart_Game->setEnabled(true);
	ui->actionReturn_to_Main_Menu->setEnabled(true);
}

void MainWindow::startGameInAnotherInstance()
{
#ifdef Q_OS_IOS
	QMessageBox::information(this, windowTitle(),
		tr("Starting another game instance is not supported on iOS."));
#elif defined(QSAN_XP_LEGACY)
	if (!localServer->isReady()) return;
	QProcess::startDetached(QApplication::applicationFilePath(),
		QStringList() << ("-connect:" + localServer->endpoint())
		<< "--asset-root" << QSanRuntimePaths::assetRoot(), QApplication::applicationDirPath());
#else
	QProcess::startDetached(QApplication::applicationFilePath(), QStringList());
#endif
}

void MainWindow::on_actionGeneral_Overview_triggered()
{
	GeneralOverview *overview = GeneralOverview::getInstance(this);
	overview->fillGenerals(Sanguosha->getAllGenerals());
	overview->show();
}

void MainWindow::on_actionCard_Overview_triggered()
{
	CardOverview *overview = CardOverview::getInstance(this);
	overview->loadFromAll();
	overview->show();
}

void MainWindow::on_actionEnable_Hotkey_toggled(bool checked)
{
	if (Config.EnableHotKey != checked) {
		Config.EnableHotKey = checked;
		Config.setValue("EnableHotKey", checked);
	}
}

void MainWindow::on_actionNever_nullify_my_trick_toggled(bool checked)
{
	if (Config.NeverNullifyMyTrick != checked) {
		Config.NeverNullifyMyTrick = checked;
		Config.setValue("NeverNullifyMyTrick", checked);
	}
}

void MainWindow::on_actionAbout_triggered()
{
	if (!scene) {
		QMessageBox::about(this, tr("About QSanguosha"),
			tr("QSanguosha %1").arg(Sanguosha->getVersion()));
		return;
	}

	QString content = "<center><img src='image/system/shencc.png'></center>";

	QString poem = tr("Disciples dressed in blue, my heart worries for you. You are the cause, of this song without pause <br/>"
		"\"A Short Song\" by Cao Cao");
	content.append(QString("<p align='right'><i>%1</i></p>").arg(poem));

	content.append(QString("<p align='right'><i>%1</i></p>").arg(tr("\"A Short Song\" by Cao Cao")));
	content.append(tr("QSanguosha to gamerule")+"<br/>");

	content.append(tr("This is the open source clone of the popular <b>Sanguosha</b> game,"
		"totally written in C++ Qt GUI framework <br/>"
		"My Email: <a href='mailto:%1' style = \"color:#0072c1; \">%1</a> <br/>"
		"My QQ: 365840793 <br/>"
		"My Weibo: http://weibo.com/moligaloo <br/>").arg("moligaloo@gmail.com"));

	QString config = "debug";

#ifdef QT_NO_DEBUG
	config = "release";
#endif

	content.append(tr("Current version: %1 %2 (%3)<br/>")
		.arg(Sanguosha->getVersion()).arg(config).arg(Sanguosha->getVersionName()));

	const char *date = __DATE__;
	const char *time = __TIME__;
	content.append(tr("Compilation time: %1 %2 <br/>").arg(date).arg(time));

	content.append(tr("Forum: <a href='%1' style = \"color:#0072c1; \">%1</a> <br/>").arg("http://mogara.org"));

	content.append(tr("Source code: <a href='%1' style = \"color:#0072c1; \">%1</a> <br/>").arg("https://gitee.com/L-T-Y/QSanguosha-v2"));

	Window *window = new Window(tr("About QSanguosha"), QSize(420, 470));
	window->setZValue(32766);
	scene->addItem(window);

	window->addContent(content);
	window->addCloseButton(tr("OK"));
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);

	window->appear();
}

void MainWindow::setBackgroundBrush(bool centerAsOrigin)
{
    if (gameView)
        gameView->setBackgroundBrush(centerAsOrigin);
}

void MainWindow::changeBackground()
{
	setBackgroundBrush(scene && !scene->inherits("RoomScene"));
}

void MainWindow::on_actionFullscreen_triggered()
{
	if (isFullScreen())
		showNormal();
	else
		showFullScreen();
}

void MainWindow::on_actionShow_Hide_Menu_triggered()
{
	QMenuBar *menu_bar = menuBar();
	menu_bar->setVisible(!menu_bar->isVisible());
}

void MainWindow::on_actionMinimize_to_system_tray_triggered()
{
	if (systray == nullptr) {
		static QIcon icon("image/system/magatamas/5.png");
		systray = new QSystemTrayIcon(icon, this);

		QAction *appear = new QAction(tr("Show main window"), this);
		connect(appear, SIGNAL(triggered()), this, SLOT(show()));

		QMenu *menu = new QMenu;
		menu->addAction(appear);
		menu->addMenu(ui->menuGame);
		menu->addMenu(ui->menuView);
		menu->addMenu(ui->menuOptions);
		menu->addMenu(ui->menuHelp);

		systray->setContextMenu(menu);

		systray->show();
		systray->showMessage(windowTitle(), tr("Game is minimized"));

		hide();
	}
}

void MainWindow::on_actionRole_assign_table_triggered()
{
	if (!scene)
		return;

	QString content;

	QStringList headers;
	headers << tr("Count") << tr("Lord") << tr("Loyalist") << tr("Rebel") << tr("Renegade");
	foreach(QString header, headers)
		content += QString("<th>%1</th>").arg(header);

	content = QString("<tr>%1</tr>").arg(content);

	QStringList rows;
	rows << "2 1 0 1 0" << "3 1 0 1 1" << "4 1 0 2 1"
		<< "5 1 1 2 1" << "6 1 1 3 1" << "6d 1 1 2 2"
		<< "7 1 2 3 1" << "8 1 2 4 1" << "8d 1 2 3 2"
		<< "8z 1 3 4 0" << "9 1 3 4 1" << "10 1 3 4 2"
		<< "10z 1 4 5 0" << "10o 1 3 5 1";

	foreach (QString row, rows) {
		QStringList cells = row.split(" ");
		QString header = cells.takeFirst();
		if (header.endsWith("d")) {
			header.chop(1);
			header += tr(" (double renegade)");
		}
		if (header.endsWith("z")) {
			header.chop(1);
			header += tr(" (no renegade)");
		}
		if (header.endsWith("o")) {
			header.chop(1);
			header += tr(" (single renegade)");
		}

		QString row_content;
		row_content = QString("<td>%1</td>").arg(header);
		foreach(QString cell, cells)
			row_content += QString("<td>%1</td>").arg(cell);

		content += QString("<tr>%1</tr>").arg(row_content);
	}

	content = QString("<table border='1'>%1</table").arg(content);

	Window *window = new Window(tr("Role assign table"), QSize(240, 450));
	scene->addItem(window);

	window->addContent(content);
	window->addCloseButton(tr("OK"));
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);
	window->setZValue(32766);

	window->appear();
}

void MainWindow::on_actionScenario_Overview_triggered()
{
	static ScenarioOverview *dialog = new ScenarioOverview(this);
	dialog->show();
}

#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
#if QSAN_ENABLE_QML
void MainWindow::openRoguelike()
{
    if (m_scenarioWork || server || qobject_cast<RoomScene *>(scene))
        return;
    m_roguelikeRun->reload();
    homeController->openRoguelikePage();
}

void MainWindow::openCareer()
{
    if (m_scenarioWork || server || qobject_cast<RoomScene *>(scene))
        return;
    m_careerRun->reload();
    homeController->openCareerPage();
}
#endif

void MainWindow::openCharacterGrowth(QWidget *parent)
{
    if (AuthorSession::isActive())
        return;
    QDialog dialog(parent ? parent : this);
    dialog.setObjectName(QStringLiteral("characterGrowthDialog"));
    dialog.setWindowTitle(tr("Character Growth"));
    dialog.resize(600, 560);

    auto *layout = new QVBoxLayout(&dialog);
    auto *scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    layout->addWidget(scroll);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const auto addText = [](QVBoxLayout *rows, const QString &text) {
        auto *label = new QLabel(text);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        rows->addWidget(label);
    };

    std::function<void()> refresh;
    refresh = [&] {
        const QVariantMap status = CharacterGrowthProfile::status();
        auto *content = new QWidget;
        auto *rows = new QVBoxLayout(content);
        const QString boundGeneral = status.value(QStringLiteral("boundGeneral")).toString();
        const QString availableGeneral = status.value(QStringLiteral("availableGeneral")).toString();
        const QString generalName = status.value(QStringLiteral("availableGeneralName")).toString();
        const QString error = status.value(QStringLiteral("error")).toString();
        if (!generalName.isEmpty())
            addText(rows, tr("Host a local single-general Identity game and choose %1 during general selection.")
                .arg(generalName));
        if (!error.isEmpty()) {
            addText(rows, error);
        } else if (boundGeneral.isEmpty() && availableGeneral.isEmpty()) {
            addText(rows, tr("The growth character is unavailable."));
        } else if (boundGeneral.isEmpty()) {
            addText(rows, tr("Bind %1 as your growth character. This choice is permanent.")
                .arg(generalName));
            auto *bind = new QPushButton(tr("Bind %1").arg(generalName), content);
            bind->setObjectName(QStringLiteral("bindGrowthCharacter"));
            connect(bind, &QPushButton::clicked, &dialog, [&, availableGeneral, generalName] {
                if (QMessageBox::question(&dialog, tr("Character Growth"),
                        tr("Bind %1 as your only growth character?").arg(generalName),
                        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
                    return;
                QString failure;
                if (!CharacterGrowthProfile::bind(availableGeneral, &failure))
                    QMessageBox::warning(&dialog, tr("Character Growth"), failure);
                refresh();
            });
            rows->addWidget(bind, 0, Qt::AlignLeft);
        } else {
            addText(rows, tr("Bound character: %1").arg(boundGeneral == availableGeneral
                ? generalName : Sanguosha->translate(boundGeneral)));
            addText(rows, tr("Finish eligible games with this character to earn progress. Each style unlocks a choice of one move."));

            const QVariantList directions = status.value(QStringLiteral("directions")).toList();
            for (const QVariant &entry : directions) {
                const QVariantMap direction = entry.toMap();
                auto *group = new QGroupBox(direction.value(QStringLiteral("name")).toString(), content);
                auto *details = new QVBoxLayout(group);
                const int count = direction.value(QStringLiteral("count")).toInt();
                const int threshold = direction.value(QStringLiteral("threshold")).toInt();
                addText(details, tr("Qualifying games: %1 / %2").arg(count).arg(threshold));
                addText(details, direction.value(QStringLiteral("reason")).toString());

                const QString selected = direction.value(QStringLiteral("selected")).toString();
                const QVariantList candidates = direction.value(QStringLiteral("candidates")).toList();
                if (candidates.isEmpty()) {
                    addText(details, selected.isEmpty() ? tr("Candidate moves appear when you reach the threshold.")
                        : tr("Chosen move: %1").arg(Sanguosha->translate(selected)));
                }
                for (const QVariant &candidateEntry : candidates) {
                    const QVariantMap candidate = candidateEntry.toMap();
                    const QString id = candidate.value(QStringLiteral("id")).toString();
                    const QString name = candidate.value(QStringLiteral("name")).toString();
                    if (!selected.isEmpty() && selected != id)
                        continue;
                    addText(details, selected == id ? tr("Chosen move: %1").arg(name) : name);
                    addText(details, candidate.value(QStringLiteral("description")).toString());
                    addText(details, candidate.value(QStringLiteral("reason")).toString());
                    if (!selected.isEmpty())
                        continue;
                    auto *choose = new QPushButton(tr("Choose %1").arg(name), group);
                    choose->setObjectName(QStringLiteral("chooseGrowthMove_") + id);
                    connect(choose, &QPushButton::clicked, &dialog, [&, id, name] {
                        if (QMessageBox::question(&dialog, tr("Character Growth"),
                                tr("Choose %1 for this style? This choice is permanent.").arg(name),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
                            return;
                        QString failure;
                        if (!CharacterGrowthProfile::select(id, &failure))
                            QMessageBox::warning(&dialog, tr("Character Growth"), failure);
                        refresh();
                    });
                    details->addWidget(choose, 0, Qt::AlignLeft);
                }
                rows->addWidget(group);
            }
        }
        rows->addStretch();
        const int previousPosition = scroll->verticalScrollBar()->value();
        if (auto *previous = scroll->takeWidget())
            previous->deleteLater();
        scroll->setWidget(content);
        scroll->verticalScrollBar()->setValue(previousPosition);
    };

    refresh();
    dialog.exec();
}

void MainWindow::decorateCharacterGrowthResult(QDialog *dialog, const QStringList &directions)
{
    if (AuthorSession::isActive())
        return;
    auto *layout = qobject_cast<QVBoxLayout *>(dialog->layout());
    if (!layout)
        return;

    const auto progressText = [directions] {
        const QVariantList progress = CharacterGrowthProfile::status().value(QStringLiteral("directions")).toList();
        QStringList lines;
        for (const QVariant &entry : progress) {
            const QVariantMap direction = entry.toMap();
            if (!directions.contains(direction.value(QStringLiteral("id")).toString()))
                continue;
            const QString name = direction.value(QStringLiteral("name")).toString();
            const int count = direction.value(QStringLiteral("count")).toInt();
            const int threshold = direction.value(QStringLiteral("threshold")).toInt();
            lines.append(tr("%1: %2 / %3 qualifying games").arg(name).arg(count).arg(threshold));
            if (!direction.value(QStringLiteral("selected")).toString().isEmpty())
                continue;
            QStringList moves;
            const QVariantList candidates = direction.value(QStringLiteral("candidates")).toList();
            for (const QVariant &candidate : candidates)
                moves.append(candidate.toMap().value(QStringLiteral("name")).toString());
            if (!moves.isEmpty())
                lines.append(tr("Moves available to choose: %1").arg(moves.join(tr(", "))));
        }
        return lines.join(QLatin1Char('\n'));
    };
    const QString text = progressText();
    if (text.isEmpty())
        return;

    auto *group = new QGroupBox(tr("Character Growth"), dialog);
    group->setObjectName(QStringLiteral("characterGrowthResult"));
    auto *summary = new QLabel(text, group);
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    auto *open = new QPushButton(tr("Open Character Growth"), group);
    open->setObjectName(QStringLiteral("openCharacterGrowthFromResult"));
    open->setAutoDefault(false);
    auto *rows = new QVBoxLayout(group);
    rows->addWidget(summary);
    rows->addWidget(open, 0, Qt::AlignLeft);
    connect(open, &QPushButton::clicked, dialog, [this, dialog, summary, progressText] {
        openCharacterGrowth(dialog);
        summary->setText(progressText());
    });
    layout->insertWidget(1, group);
}

void MainWindow::openScenarioWorks()
{
    if (AuthorSession::isActive())
        return;
    if (m_scenarioWork || server || qobject_cast<RoomScene *>(scene)) {
        QMessageBox::information(this, tr("Scenario Works"),
            tr("Return to the home page before opening the work library."));
        return;
    }
    m_scenarioWorkLibrary->open();
#if QSAN_ENABLE_QML
    homeController->openScenarioWorksPage();
#else
    if (auto *existing = findChild<ScenarioWorkLibraryDialog *>(QStringLiteral("scenarioWorkLibrary"))) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *library = new ScenarioWorkLibraryDialog(m_scenarioWorkLibrary, this);
    library->setObjectName(QStringLiteral("scenarioWorkLibrary"));
    library->setAttribute(Qt::WA_DeleteOnClose);
    library->show();
#endif
}

void MainWindow::startScenarioWork(const ScenarioWork::WorkLaunch &requested,
    std::optional<quint64> privateSeed, bool career)
{
    auto reportFailure = [this, privateSeed, career](const QString &error) {
#if QSAN_ENABLE_QML
        if (privateSeed) {
            if (career)
                m_careerRun->battleClosed(error);
            else
                m_roguelikeRun->battleClosed(error);
            return;
        }
#endif
        QMessageBox::warning(this, tr("Cannot play work"), error);
    };
    if (m_scenarioWork || server || (privateSeed && qobject_cast<RoomScene *>(scene))) {
        if (privateSeed)
            reportFailure(career ? tr("Return to the home page before starting a career battle.")
                : tr("Return to the home page before starting an expedition battle."));
        return;
    }
    ScenarioWork::WorkLaunch launch = requested;
    if (!privateSeed)
        launch.runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString error;
    if (!QSanWorks::validateWorkForRuntime(launch.work, &error)) {
        reportFailure(error);
        return;
    }
    const auto *definition = scenarioWorkScene(launch);
    ScenarioWork::LegacySceneDocument document;
    if (!definition || !ScenarioWork::parseLegacyScene(definition->setup, &document, &error)) {
        reportFailure(definition ? error : tr("The selected stage entry is missing."));
        return;
    }
    // Seeded local battles keep progress in their own saves and share the work room.
    if (!launch.trial && !privateSeed) {
        ScenarioWork::WorkProgress progress;
        if (!ScenarioWork::loadProgress(scenarioWorkLibraryRoot(), launch.work, &progress, &error)
            || !ScenarioWork::canPlayEntry(launch.work, progress, launch.entryId)) {
            QMessageBox::warning(this, tr("Cannot play work"),
                error.isEmpty() ? tr("This stage entry is locked.") : error);
            return;
        }
    }
    QString entryTitle = definition->title;
    QString opening = definition->opening;
    for (const auto &entry : launch.work.entries) {
        if (entry.id != launch.entryId) continue;
        if (!entry.title.isEmpty()) entryTitle = entry.title;
        if (!entry.intro.trimmed().isEmpty())
            opening = entry.intro + (opening.isEmpty() ? QString() : QStringLiteral("\n\n") + opening);
        break;
    }
    if (!opening.trimmed().isEmpty()) {
        QMessageBox introduction(QMessageBox::Information, entryTitle,
            opening, QMessageBox::Ok | QMessageBox::Cancel, this);
        introduction.setTextFormat(Qt::PlainText);
        if (introduction.exec() != QMessageBox::Ok) return;
    }
    auto state = std::make_unique<ScenarioWorkSessionState>();
    state->launch = launch;
    state->privateBattle = privateSeed.has_value();
    state->career = career;
    const QString identity = QStringLiteral("%1p").arg(document.players.size(), 2, 10, QLatin1Char('0'));
    const auto mode = Sanguosha->getGameMode(identity);
    if (!mode.isValid()) {
        reportFailure(tr("The required identity mode is unavailable."));
        return;
    }
    state->overrideValue(Config.GameMode, mode);
    state->overrideValue(Config.RandomSeat, false);
    state->overrideValue(Config.EnableCheat, false);
    state->overrideValue(Config.FreeChoose, false);
    state->overrideValue(Config.FreeAssignSelf, false);
    state->overrideValue(Config.EnableAI, true);
    state->overrideValue(Config.EnableHegemony, false);
    state->overrideValue(Config.EnableMeleeMode, false);
    state->overrideValue(Config.Enable2ndGeneral, launch.work.rules.value(QStringLiteral("secondGeneral")).toBool());
    state->overrideValue(Config.EnableLuckCard, false);
    state->overrideValue(Config.SurrenderAtDeath, false);
    state->overrideValue(Config.CountDownSeconds, 0);
    state->overrideValue(Config.BindAddress, QStringLiteral("127.0.0.1"));
    state->overrideValue(Config.HostAddress, QStringLiteral("127.0.0.1"));
    const QVariantMap previousOverrides = Config.valueOverrides();
    state->restoreActions << [previousOverrides]() { Config.setValueOverrides(previousOverrides); };
    QVariantMap overrides = previousOverrides;
    overrides.insert(QStringLiteral("LuckCardTimes"), 0);
    overrides.insert(QStringLiteral("EnableReconnection"), false);
    Config.setValueOverrides(overrides);
    m_scenarioWork = std::move(state);

    // Protect the room owner before asynchronous initialization admits input.
    ui->actionStart_Game->setEnabled(false);
    ui->actionStart_Server->setEnabled(false);
    ui->actionReplay->setEnabled(false);

    GameSessionConfig session = privateSeed ? GameSessionConfig(*privateSeed) : GameSessionConfig();
    session.expeditionTactics = privateSeed.has_value() && !career && m_roguelikeRun->usesExpeditionBattleSkills();
    session.workLaunch = QSharedPointer<const ScenarioWork::WorkLaunch>(new ScenarioWork::WorkLaunch(launch));
    showLocalLoadingPage(tr("Initializing local rules and AI..."));
    Server *pendingServer = new Server(this, session, Server::InitialRoomPolicy::Deferred);
    server = pendingServer;
    connect(pendingServer, &Server::initialRoomReady, this, [this, pendingServer]() {
        if (server == pendingServer && m_scenarioWork && !m_scenarioWork->stopping) completeLocalRoomStart();
    });
    connect(pendingServer, &Server::initialRoomFailed, this, [this, pendingServer](const QString &reason) {
        if (server == pendingServer) failLocalRoomStart(reason);
    });
    connect(pendingServer, &Server::workFinished, this, &MainWindow::receiveScenarioWorkResult,
        privateSeed ? Qt::AutoConnection : Qt::QueuedConnection);
    if (!pendingServer->prepareInitialRoomAsync(&error)) failLocalRoomStart(error);
}

void MainWindow::receiveScenarioWorkResult(const ScenarioWork::StageRunResult &result)
{
    if (!m_scenarioWork || (m_scenarioWork->stopping && !m_scenarioWork->privateBattle) || m_scenarioWork->resultReady
        || result.runId != m_scenarioWork->launch.runId
        || result.workId != m_scenarioWork->launch.work.id
        || result.revision != m_scenarioWork->launch.work.revision
        || result.entryId != m_scenarioWork->launch.entryId) return;
    m_scenarioWork->result = result;
    m_scenarioWork->resultReady = true;
#if QSAN_ENABLE_QML
    if (m_scenarioWork->privateBattle) {
        m_scenarioWork->privateBattleExitError.clear();
        m_scenarioWork->progressSaved = m_scenarioWork->career
            ? m_careerRun->recordBattleResult(result) : m_roguelikeRun->recordBattleResult(result);
        emit scenarioWorkResultAvailable();
        return;
    }
#endif
    m_scenarioWork->progressSaved = m_scenarioWork->launch.trial
        || ScenarioWork::recordResult(scenarioWorkLibraryRoot(), m_scenarioWork->launch.work,
            result, nullptr, &m_scenarioWork->progressError);
    emit scenarioWorkResultAvailable();
}

void MainWindow::decorateScenarioWorkResult(QDialog *dialog)
{
    if (!m_scenarioWork || !dialog) return;
#if QSAN_ENABLE_QML
    if (m_scenarioWork->privateBattle) {
        decoratePrivateBattleResult(dialog);
        return;
    }
#endif
    auto *layout = qobject_cast<QVBoxLayout *>(dialog->layout());
    if (!layout) return;
    auto *summary = new QLabel(dialog);
    summary->setWordWrap(true);
    summary->setTextFormat(Qt::PlainText);
    layout->addWidget(summary);
    auto *buttons = new QDialogButtonBox(dialog);
    auto *next = buttons->addButton(tr("Next Stage"), QDialogButtonBox::ActionRole);
    auto *retry = buttons->addButton(tr("Retry this entry"), QDialogButtonBox::ActionRole);
    auto *saveAgain = buttons->addButton(tr("Retry saving progress"), QDialogButtonBox::ActionRole);
    auto *back = buttons->addButton(tr("Return to work library"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    auto update = [this, summary, next, saveAgain]() {
        if (!m_scenarioWork) return;
        next->setEnabled(false);
        saveAgain->setVisible(false);
        if (!m_scenarioWork->resultReady) {
            summary->setText(tr("Waiting for the scenario result..."));
            return;
        }
        const auto &state = *m_scenarioWork;
        QString message = state.result.success ? tr("Stage cleared.") : tr("Stage not cleared.");
        if (state.launch.trial) message += QLatin1Char('\n') + tr("Trial play does not change your progress.");
        if (!state.progressSaved) {
            message += QLatin1Char('\n') + tr("Progress was not saved: %1").arg(state.progressError);
            saveAgain->setVisible(true);
        }
        const auto *definition = scenarioWorkScene(state.launch);
        if (state.result.success && definition && !definition->ending.isEmpty())
            message += QStringLiteral("\n\n") + definition->ending;
        summary->setText(message);
        for (int i = 0; i + 1 < state.launch.work.entries.size(); ++i)
            if (state.launch.work.entries[i].id == state.launch.entryId)
                next->setEnabled(state.result.success && state.progressSaved && !state.result.aborted);
    };
    connect(this, &MainWindow::scenarioWorkResultAvailable, dialog, update);
    connect(saveAgain, &QPushButton::clicked, dialog, [this]() {
        if (!m_scenarioWork || !m_scenarioWork->resultReady) return;
        m_scenarioWork->progressSaved = ScenarioWork::recordResult(scenarioWorkLibraryRoot(),
            m_scenarioWork->launch.work, m_scenarioWork->result, nullptr, &m_scenarioWork->progressError);
        emit scenarioWorkResultAvailable();
    });
    auto navigate = [this, dialog](bool advance) {
        if (!m_scenarioWork) return;
        auto launch = m_scenarioWork->launch;
        if (advance) {
            if (!m_scenarioWork->resultReady || !m_scenarioWork->result.success
                || !m_scenarioWork->progressSaved) return;
            for (int i = 0; i + 1 < launch.work.entries.size(); ++i) {
                if (launch.work.entries[i].id != launch.entryId) continue;
                launch.entryId = launch.work.entries[i + 1].id;
                launch.carry = m_scenarioWork->result.carry;
                break;
            }
        }
        dialog->accept();
        // Let the existing result dialog unwind before destroying its RoomScene.
        QTimer::singleShot(0, this, [this, launch]() {
            leaveScenarioWork([this, launch]() { startScenarioWork(launch); });
        });
    };
    connect(next, &QPushButton::clicked, dialog, [navigate]() { navigate(true); });
    connect(retry, &QPushButton::clicked, dialog, [navigate]() { navigate(false); });
    connect(back, &QPushButton::clicked, dialog, [this, dialog]() {
        dialog->accept();
        QTimer::singleShot(0, this, [this]() { leaveScenarioWork([this]() { openScenarioWorks(); }); });
    });
    update();
}

#if QSAN_ENABLE_QML
void MainWindow::decoratePrivateBattleResult(QDialog *dialog)
{
    auto *layout = qobject_cast<QVBoxLayout *>(dialog->layout());
    if (!layout) return;
    const bool career = m_scenarioWork->career;
    QLabel *banner = nullptr;
    QLabel *summary = nullptr;
    if (career) {
        if (auto *winners = dialog->findChild<QWidget *>(QStringLiteral("winner_box")))
            winners->hide();
        if (auto *losers = dialog->findChild<QWidget *>(QStringLiteral("loser_table"))) {
            if (auto *group = losers->parentWidget())
                group->hide();
        }
        banner = dialog->findChild<QLabel *>(QStringLiteral("result_banner"));
        summary = new QLabel(dialog);
        summary->setObjectName(QStringLiteral("career_result_summary"));
        summary->setWordWrap(true);
        summary->setTextFormat(Qt::PlainText);
        layout->addWidget(summary);
        layout->setAlignment(Qt::AlignTop);
        dialog->resize(560, 250);
    }
    auto *error = new QLabel(dialog);
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(dialog);
    auto *retry = buttons->addButton(tr("Retry saving progress"), QDialogButtonBox::ActionRole);
    auto *back = buttons->addButton(career ? tr("Return to strategic map") : tr("Return to expedition"),
        QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    const auto refresh = [this, dialog, banner, summary, error, retry, back, career]() {
        if (!m_scenarioWork) return;
        const bool ready = m_scenarioWork->resultReady;
        const bool failed = ready && !m_scenarioWork->progressSaved;
        if (career) {
            const auto &result = m_scenarioWork->result;
            const QString title = !ready ? tr("Battle result")
                : result.aborted ? tr("Battle interrupted")
                : result.success ? tr("Mission completed") : tr("Mission failed");
            dialog->setWindowTitle(title);
            if (banner)
                banner->setText(title);
            summary->setText(ready ? m_careerRun->battleSummary(result) : QString());
        }
        const QVariantMap state = career ? m_careerRun->state() : m_roguelikeRun->state();
        error->setText(failed ? state.value(QStringLiteral("error")).toString()
            : ready ? QString() : tr("Waiting for the battle result..."));
        retry->setVisible(failed && (career ? m_careerRun->canRetryBattleResult() : m_roguelikeRun->canRetryBattleResult()));
        back->setEnabled(ready);
    };
    connect(this, &MainWindow::scenarioWorkResultAvailable, dialog, refresh);
    connect(retry, &QPushButton::clicked, dialog, [this, refresh, career]() {
        if (!m_scenarioWork) return;
        m_scenarioWork->progressSaved = career ? m_careerRun->retryBattleResult() : m_roguelikeRun->retryBattleResult();
        refresh();
    });
    connect(back, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(dialog, &QDialog::finished, this, [this]() {
        QTimer::singleShot(0, this, [this]() { leaveScenarioWork(); });
    });
    refresh();
}
#endif

void MainWindow::leaveScenarioWork(const std::function<void()> &after)
{
    if (!m_scenarioWork) { if (after) after(); return; }
    if (m_scenarioWork->stopping) return;
    m_scenarioWork->stopping = true;
    QPointer<Server> stoppingServer = server;
    if (m_scenarioWork->client) m_scenarioWork->client->disconnectFromHost();
    if (stoppingServer) stoppingServer->beginShutdown();
    showLocalLoadingPage(tr("Stopping local server..."));
    auto *poll = new QTimer(this);
    auto elapsed = QSharedPointer<QElapsedTimer>::create();
    elapsed->start();
    connect(poll, &QTimer::timeout, this, [this, poll, elapsed, stoppingServer, after]() {
        if (stoppingServer && !stoppingServer->shutdownComplete()) {
            if (elapsed->elapsed() < 30000) return;
            poll->stop();
            poll->deleteLater();
            m_scenarioWork->stopping = false;
            const QString title = m_scenarioWork->career ? tr("Career in Xuzhou")
                : m_scenarioWork->privateBattle ? tr("Roguelike Expedition") : tr("Scenario Works");
            QMessageBox::warning(this, title,
                tr("The previous room has not finished stopping. No new stage was started."));
            return;
        }
        poll->stop();
        poll->deleteLater();
        gameView->setScene(nullptr);
        delete scene;
        scene = nullptr;
        if (m_scenarioWork->client) delete m_scenarioWork->client.data();
        if (stoppingServer) delete stoppingServer.data();
        server = nullptr;
        const bool privateBattle = m_scenarioWork->privateBattle;
#if QSAN_ENABLE_QML
        const bool career = m_scenarioWork->career;
        const QString privateBattleExitError = m_scenarioWork->privateBattleExitError;
#endif
        m_scenarioWork.reset();
#if QSAN_ENABLE_QML
        if (career) {
            m_careerRun->battleClosed(privateBattleExitError);
            homeController->openCareerPage();
        } else if (privateBattle) {
            m_roguelikeRun->battleClosed(privateBattleExitError);
            homeController->openRoguelikePage();
        }
#endif
        if (!privateBattle)
            m_scenarioWorkLibrary->reload();
        showHomePage();
        if (after) QTimer::singleShot(0, this, after);
    });
    poll->start(25);
}
#endif

BroadcastBox::BroadcastBox(Server *server, QWidget *parent)
	: QDialog(parent), server(server)
{
	setWindowTitle(tr("Broadcast"));

	QVBoxLayout *layout = new QVBoxLayout;
	layout->addWidget(new QLabel(tr("Please input the message to broadcast")));

	text_edit = new QTextEdit;
	layout->addWidget(text_edit);

	QHBoxLayout *hlayout = new QHBoxLayout;
	hlayout->addStretch();
	QPushButton *ok_button = new QPushButton(tr("OK"));
	hlayout->addWidget(ok_button);

	layout->addLayout(hlayout);

	setLayout(layout);

	connect(ok_button, SIGNAL(clicked()), this, SLOT(accept()));
}

void BroadcastBox::accept()
{
	QDialog::accept();
	server->broadcast(text_edit->toPlainText());
}

void MainWindow::on_actionBroadcast_triggered()
{
#ifdef QSAN_XP_LEGACY
	if (!localServer->isReady()) {
		QMessageBox::warning(this, tr("Warning"), tr("Server is not started yet!"));
		return;
	}
	bool accepted = false;
	const QString text = QInputDialog::getMultiLineText(this, tr("Broadcast"),
		tr("Please input the message to broadcast"), QString(), &accepted);
	if (accepted && !text.isEmpty()) localServer->request("broadcast", {{"message", text}});
#else
	Server *server = findChild<Server *>();
	if (server == nullptr) {
		QMessageBox::warning(this, tr("Warning"), tr("Server is not started yet!"));
		return;
	}

	static BroadcastBox *dialog = new BroadcastBox(server, this);
	dialog->exec();
#endif
}

void MainWindow::on_actionAcknowledgement_triggered()
{
	if (!scene)
		return;

	Window *window = new Window("", QSize(1000, 677), "image/system/acknowledgement.png");
	scene->addItem(window);

	Button *button = window->addCloseButton(tr("OK"));
	button->moveBy(-85, -35);
	window->setZValue(32766);
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);

	window->addContent(QString("<a style = \"color:#0072c1; \">%1</a>").arg(Sanguosha->translate("Acknowledgement")));
	window->appear();
}

void MainWindow::on_actionManage_Ban_IP_triggered()
{
#ifdef QSAN_XP_LEGACY
	BanIpDialog *dlg = new BanIpDialog(this, localServer);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
#else
	static BanIpDialog *dlg = new BanIpDialog(this, server);
#endif
	dlg->show();
}

void MainWindow::on_actionReplay_file_convert_triggered()
{
	QString filename = QFileDialog::getOpenFileName(this,
		tr("Please select a replay file"),
		Config.value("LastReplayDir").toString(),
		tr("Pure text replay file (*.txt);; Image replay file (*.png)"));

	if (filename.isEmpty())
		return;

	QFile file(filename);
	bool success = false;
	if (file.open(QIODevice::ReadOnly)) {
		QFileInfo info(filename);
		QString tosave = info.absoluteDir().absoluteFilePath(info.baseName());
		QString suffix = filename.right(4).toLower();

		if (suffix == ".txt") {
			tosave.append(".png");

			Recorder::TXT2PNG(file.readAll()).save(tosave);
			success = true;
		} else if (suffix == ".png") {
			tosave.append(".txt");

			QByteArray data = Recorder::PNG2TXT(filename);

			QFile tosave_file(tosave);
			if (!data.isEmpty() && tosave_file.open(QIODevice::WriteOnly)) {
				tosave_file.write(data);
				success = true;
			}
		}
	}
	if (success)
		QMessageBox::warning(this, tr("Replay file convert"), tr("Conversion done!"));
	else
		QMessageBox::warning(this, tr("Replay file convert"), tr("Conversion failed!"));
}

void MainWindow::on_actionRecord_analysis_triggered()
{
	QString location = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
	QString filename = QFileDialog::getOpenFileName(this,
		tr("Load replay record"),
		location,
		tr("Pure text replay file (*.txt);; Image replay file (*.png)"));

	if (filename.isEmpty()) return;

	QDialog *rec_dialog = new QDialog(this);
	rec_dialog->setWindowTitle(tr("Record Analysis"));
	rec_dialog->resize(800, 500);
	QTableWidget *table = new QTableWidget;

	RecAnalysis *record = new RecAnalysis(filename);
	QMap<QString, PlayerRecordStruct *> record_map = record->getRecordMap();
	table->setColumnCount(11);
	table->setRowCount(record_map.keys().length());
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);

	static QStringList labels;
	if (labels.isEmpty()) {
		labels << tr("ScreenName") << tr("General") << tr("Role") << tr("Living") << tr("WinOrLose") << tr("TurnCount")
			<< tr("Recover") << tr("Damage") << tr("Damaged") << tr("Kill") << tr("Designation");
	}
	table->setHorizontalHeaderLabels(labels);
	table->setSelectionBehavior(QTableWidget::SelectRows);

	int i = 0;
	foreach (PlayerRecordStruct *rec, record_map.values()) {
		QTableWidgetItem *item = new QTableWidgetItem;
		QString screen_name = Sanguosha->translate(rec->m_screenName);
		// "robot" is translated to empty on purpose; do not leave a bare "()".
		const QString robot_label = Sanguosha->translate("robot");
		if (rec->m_statue == "robot" && !robot_label.isEmpty() && robot_label != "robot")
			screen_name += "(" + robot_label + ")";

		item->setText(screen_name);
		table->setItem(i, 0, item);

		item = new QTableWidgetItem;
		QString generals = Sanguosha->translate(rec->m_generalName);
		if (!rec->m_general2Name.isEmpty())
			generals += "/" + Sanguosha->translate(rec->m_general2Name);
		item->setText(generals);
		table->setItem(i, 1, item);

		item = new QTableWidgetItem;
		item->setText(Sanguosha->translate(rec->m_role));
		table->setItem(i, 2, item);

		item = new QTableWidgetItem;
		item->setText(rec->m_isAlive ? tr("Alive") : tr("Dead"));
		table->setItem(i, 3, item);

		item = new QTableWidgetItem;
		bool is_win = record->getRecordWinners().contains(rec->m_role)
			|| record->getRecordWinners().contains(record_map.key(rec));
		item->setText(is_win ? tr("Win") : tr("Lose"));
		table->setItem(i, 4, item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_turnCount));
		table->setItem(i, 5, item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_recover));
		table->setItem(i, 6, item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_damage));
		table->setItem(i, 7, item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_damaged));
		table->setItem(i, 8, item);

		item = new QTableWidgetItem;
		item->setText(QString::number(rec->m_kill));
		table->setItem(i, 9, item);

		item = new QTableWidgetItem;
		item->setText(rec->m_designation.join(", "));
		table->setItem(i, 10, item);
		i++;
	}

	table->resizeColumnsToContents();

	QLabel *label = new QLabel;
	label->setText(tr("Packages:"));

	QTextEdit *package_label = new QTextEdit;
	package_label->setReadOnly(true);
	package_label->setText(record->getRecordPackages().join(", "));

	QLabel *label_game_mode = new QLabel;
	label_game_mode->setText(tr("GameMode:") + Sanguosha->getModeName(record->getRecordGameMode()));

	QLabel *label_options = new QLabel;
	label_options->setText(tr("ServerOptions:") + record->getRecordServerOptions().join(","));

	QTextEdit *chat_info = new QTextEdit;
	chat_info->setReadOnly(true);
	chat_info->setText(record->getRecordChat());

	QLabel *table_chat_title = new QLabel;
	table_chat_title->setText(tr("Chat Information:"));

	QVBoxLayout *layout = new QVBoxLayout;
	layout->addWidget(label);
	layout->addWidget(package_label);
	layout->addWidget(label_game_mode);
	layout->addWidget(label_options);
	layout->addWidget(table);
	layout->addSpacing(15);
	layout->addWidget(table_chat_title);
	layout->addWidget(chat_info);
	rec_dialog->setLayout(layout);

	rec_dialog->exec();
}

void MainWindow::on_actionView_ban_list_triggered()
{
	static BanlistDialog *dialog = new BanlistDialog(this, true);
	dialog->exec();
}

void MainWindow::on_actionAbout_fmod_triggered()
{
	if (!scene)
		return;

	QString content = tr("FMOD is a proprietary audio library made by Firelight Technologies");
	content.append("<p align='center'> <img src='image/logo/fmod.png' /> </p> <br/>");

	QString address = "http://www.fmod.org";
	content.append(tr("Official site: <a href='%1' style = \"color:#0072c1; \">%1</a> <br/>").arg(address));

#ifdef AUDIO_SUPPORT
	// Linux does not link FMOD: this dialog reports the actually active backend,
	// otherwise on the Qt backend it would show an FMOD-unrelated version number that looks as if FMOD were really loaded.
	content.append(tr("Audio backend in use: %1 <br/>").arg(Audio::backendName()));
	content.append(tr("Current versionn %1 <br/>").arg(Audio::getVersion()));
#endif

	Window *window = new Window(tr("About fmod"), QSize(500, 260));
	scene->addItem(window);

	window->addContent(content);
	window->addCloseButton(tr("OK"));
	window->setZValue(32766);
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);

	window->appear();
}

void MainWindow::on_actionAbout_Lua_triggered()
{
	if (!scene)
		return;

	QString content = tr("Lua is a powerful, fast, lightweight, embeddable scripting language.");
	content.append("<p align='center'> <img src='image/logo/lua.png' /> </p> <br/>");

	QString address = "http://www.lua.org";
	content.append(tr("Official site: <a href='%1' style = \"color:#0072c1; \">%1</a> <br/>").arg(address));

	content.append(tr("Current version %1 <br/>").arg(LUA_RELEASE));
	content.append(LUA_COPYRIGHT);

	Window *window = new Window(tr("About Lua"), QSize(500, 585));
	scene->addItem(window);

	window->addContent(content);
	window->addCloseButton(tr("OK"));
	window->setZValue(32766);
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);

	window->appear();
}

void MainWindow::on_actionAbout_GPLv3_triggered()
{
	if (!scene)
		return;

	QString content = tr("The GNU General Public License is the most widely used free software license, which guarantees end users the freedoms to use, study, share, and modify the software.");
	content.append("<p align='center'> <img src='image/logo/gplv3.png' /> </p> <br/>");

	QString address = "http://gplv3.fsf.org";
	content.append(tr("Official site: <a href='%1' style = \"color:#0072c1; \">%1</a> <br/>").arg(address));

	Window *window = new Window(tr("About GPLv3"), QSize(500, 225));
	scene->addItem(window);

	window->addContent(content);
	window->addCloseButton(tr("OK"));
	window->setZValue(32766);
	window->shift(scene->inherits("RoomScene") ? scene->width() : 0, scene->inherits("RoomScene") ? scene->height() : 0);

	window->appear();
}

QGraphicsScene* MainWindow::getScene()
{
	return scene;
}
