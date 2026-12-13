#include "network-ui-smoke-controller.h"
#include "runtime-paths.h"

#include "network-ui-smoke-responder.h"

#include "client.h"
#include "clientplayer.h"
#include "clientstruct.h"
#include "core/client-core.h"
#include "dashboard.h"
#include "engine.h"
#include "local-response-ui-probe.h"
#include "mainwindow.h"
#include "protocol.h"
#include "qsanbutton.h"
#include "roomscene.h"
#include "skill-instance-utils.h"
#include "settings.h"
#include "skin-bank.h"
#include "theme-pack.h"
#include "effects/effects-completion.h"
#include "effects/effects-policy.h"
#include "game-view.h"
#if QSAN_ENABLE_QML
#include "qml-table-layer.h"
#endif

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QSaveFile>
#include <QTimer>

#include <cstdio>
#include <cstdlib>

namespace {

// After game over, leave one slot of time for RoomScene to finish up (score
// screen, log flush) before exiting. Too short would cut the UI down before
// it settles; too long only slows CI.
const int kSettleMs = 1500;

// After socket disconnected arrives, how long to wait before judging it a "mid-game disconnect" rather than normal end-of-game shutdown.
const int kDisconnectVerdictMs = 2000;

void writeMarker(const QString &line)
{
    const QByteArray utf8 = line.toUtf8();
    fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()), stdout);
    fputc('\n', stdout);
    fflush(stdout);
#ifdef Q_OS_ANDROID
    // Android drops stdout; logcat carries the markers when run-as cannot read the result file.
    qInfo().noquote() << line;
#endif
}

QString environmentValue(const char *name)
{
    return qEnvironmentVariableIsSet(name) ? qEnvironmentVariable(name) : QString();
}

} // namespace

NetworkUiSmokeController *NetworkUiSmokeController::s_active = nullptr;

NetworkUiSmokeController::NetworkUiSmokeController(QObject *parent)
    : QObject(parent)
{
}

NetworkUiSmokeController::~NetworkUiSmokeController()
{
    if (s_active == this)
        s_active = nullptr;
}

bool NetworkUiSmokeController::isRequested(const QStringList &arguments)
{
    return NetworkUiSmokeReport::isRequested(arguments);
}

bool NetworkUiSmokeController::begin(const QStringList &arguments, MainWindow *mainWindow,
    int *exitCode)
{
    if (exitCode)
        *exitCode = NetworkUiSmokeReport::Passed;
    if (!isRequested(arguments))
        return true;

    NetworkUiSmokeController *controller = new NetworkUiSmokeController(qApp);
    controller->m_arguments = arguments;
    controller->m_elapsed.start();
    s_active = controller;
    // Every exit path that bypasses complete() (engine exit(1), qFatal, uncaught
    // exception) must still leave a result marker line, so CI can tell a "client
    // crash" apart from a "broken contract".
    std::atexit(&NetworkUiSmokeController::reportUnfinishedAtExit);

    QString error;
    if (!controller->configure(arguments, &error)) {
        controller->complete(false, QStringLiteral("arguments"), error,
            NetworkUiSmokeReport::InvalidArguments);
        if (exitCode)
            *exitCode = controller->m_exitCode;
        return false;
    }

    if (ClientInstance == nullptr) {
        controller->failStage(QLatin1String(NetworkUiSmokeReport::StageConnected),
            QStringLiteral("no Client was created; --network-ui-smoke requires "
                           "-connect:<host>[:<port>]"),
            NetworkUiSmokeReport::ConnectFailed);
        if (exitCode)
            *exitCode = controller->m_exitCode;
        return false;
    }

    controller->attach(mainWindow);
    return true;
}

bool NetworkUiSmokeController::configure(const QStringList &arguments, QString *error)
{
    if (!NetworkUiSmokeReport::parseTimeoutMs(arguments, &m_timeoutMs, error))
        return false;
    if (!NetworkUiSmokeReport::parseStallMs(arguments, &m_stallMs, error))
        return false;
    m_resultPath = NetworkUiSmokeReport::parseResultPath(arguments);
    m_screenshotPath = NetworkUiSmokeReport::parseScreenshotPath(arguments);
    m_windowSize = NetworkUiSmokeReport::parseWindowSize(arguments);
    m_preshowRequested = NetworkUiSmokeReport::parsePreshowSkills(arguments);
    m_stayHidden = arguments.contains(QLatin1String(NetworkUiSmokeReport::FlagStayHidden));
    const int scriptOption = arguments.indexOf(QStringLiteral("--network-ui-smoke-script"));
    if (scriptOption >= 0) {
        QFile script(arguments.value(scriptOption + 1));
        if (!script.open(QIODevice::ReadOnly)) {
            if (error) *error = QStringLiteral("Cannot read network smoke server script: %1").arg(script.errorString());
            return false;
        }
        m_serverScript = QString::fromUtf8(script.readAll());
        if (m_serverScript.trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("Network smoke server script is empty");
            return false;
        }
    }
    return true;
}

void NetworkUiSmokeController::attach(MainWindow *mainWindow)
{
    m_mainWindow = mainWindow;
    if (mainWindow && m_windowSize.isValid()) {
        // A saved maximized/fullscreen state would otherwise override the requested size.
        mainWindow->showNormal();
        mainWindow->resize(m_windowSize);
    }

    connect(ClientInstance, &Client::socket_connected,
        this, &NetworkUiSmokeController::onSocketConnected);
    connect(ClientInstance, &Client::socket_disconnected,
        this, &NetworkUiSmokeController::onSocketDisconnected);
    connect(ClientInstance, &Client::error_message,
        this, &NetworkUiSmokeController::onErrorMessage);
    connect(ClientInstance, &Client::server_connected,
        this, &NetworkUiSmokeController::onServerConnected);
    connect(ClientInstance, &Client::server_reply,
        this, &NetworkUiSmokeController::onServerReply);
    connect(ClientInstance, &Client::game_started,
        this, &NetworkUiSmokeController::onGameStarted);
    connect(ClientInstance, &Client::game_over,
        this, &NetworkUiSmokeController::onGameOver);
    connect(ClientInstance, &Client::ui_theme_changed,
        this, &NetworkUiSmokeController::onUiThemeChanged);
    // A standoff (draw) also means the game ran to completion; it must not be treated as "game over never reached".
    connect(ClientInstance, &Client::standoff,
        this, &NetworkUiSmokeController::onGameOver);

    if (mainWindow) {
        connect(mainWindow, &MainWindow::roomSceneCreated,
            this, &NetworkUiSmokeController::onRoomSceneCreated);
    }

    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    m_timeoutTimer->setInterval(m_timeoutMs);
    connect(m_timeoutTimer, &QTimer::timeout, this, &NetworkUiSmokeController::onTimeout);
    m_timeoutTimer->start();
}

void NetworkUiSmokeController::onSocketConnected()
{
    if (m_connected)
        return;
    m_connected = true;
    emitStage(QLatin1String(NetworkUiSmokeReport::StageConnected), true, QJsonObject{
        {QStringLiteral("host_address"), Config.HostAddress}
    });
}

void NetworkUiSmokeController::onSocketDisconnected()
{
    // Client::gameOver() first calls disconnectFromHost() and only then emits
    // game_over(); i.e. a normal end of game also passes through this signal.
    // So this must not be judged as failure immediately — leave one slot for
    // game_over to arrive; a genuine mid-game disconnect has no follow-up
    // game_over.
    if (m_finished || m_gameOver)
        return;
    QTimer::singleShot(kDisconnectVerdictMs, this,
        &NetworkUiSmokeController::onDisconnectVerdict);
}

void NetworkUiSmokeController::onDisconnectVerdict()
{
    if (m_finished || m_gameOver)
        return;
    failStage(m_gameStarted ? QLatin1String(NetworkUiSmokeReport::StageGameOver)
                            : QLatin1String(NetworkUiSmokeReport::StageSignedUp),
        QStringLiteral("the server closed the connection before the game was over"),
        NetworkUiSmokeReport::Disconnected);
}

void NetworkUiSmokeController::onErrorMessage(const QString &message)
{
    m_errors.append(message);
    if (m_finished || m_connected)
        return;
    failStage(QLatin1String(NetworkUiSmokeReport::StageConnected), message,
        NetworkUiSmokeReport::ConnectFailed);
}

void NetworkUiSmokeController::onServerConnected()
{
    if (m_signedUp)
        return;
    m_signedUp = true;
    emitStage(QLatin1String(NetworkUiSmokeReport::StageSignedUp), true, QJsonObject{
        {QStringLiteral("game_mode"), ServerInfo.GameMode},
        {QStringLiteral("player_count"), Sanguosha ? Sanguosha->getPlayerCount(ServerInfo.GameMode) : 0},
        {QStringLiteral("operation_timeout"), ServerInfo.OperationTimeout},
        {QStringLiteral("second_general"), ServerInfo.Enable2ndGeneral}
    });
}

void NetworkUiSmokeController::onRoomSceneCreated(RoomScene *scene)
{
    if (m_roomSceneReady || scene == nullptr)
        return;
    m_roomScene = scene;
    m_roomSceneReady = true;
    // A portrait window only becomes the portrait table with the responsive layout on.
    // FitView has no Q_OBJECT, so findChild is unavailable; reach it through the scene.
    if (m_windowSize.isValid() && m_windowSize.height() > m_windowSize.width()) {
        for (QGraphicsView *candidate : scene->views()) {
            if (FitView *view = dynamic_cast<FitView *>(candidate))
                view->setResponsiveRoomEnabled(true, false); // Do not save it to the user's config.
        }
    }
    connect(scene, &RoomScene::qmlLayerAttached, this, &NetworkUiSmokeController::attachQmlLayer,
            Qt::UniqueConnection);
    attachQmlLayer();
    emitStage(QLatin1String(NetworkUiSmokeReport::StageRoomScene), true, QJsonObject{
        {QStringLiteral("photo_count"), scene->photos.size()},
        {QStringLiteral("scene_width"), scene->width()},
        {QStringLiteral("scene_height"), scene->height()}
    });

    // Check Dashboard construction separately from RoomScene creation.

    Dashboard *dashboard = scene->dashboard;
    if (dashboard == nullptr || dashboard->scene() != scene) {
        failStage(QLatin1String(NetworkUiSmokeReport::StageDashboard),
            QStringLiteral("RoomScene was created without a Dashboard in the scene"),
            NetworkUiSmokeReport::DashboardFailed);
        return;
    }
    emitStage(QLatin1String(NetworkUiSmokeReport::StageDashboard), true, QJsonObject{
        {QStringLiteral("width"), dashboard->boundingRect().width()},
        {QStringLiteral("height"), dashboard->boundingRect().height()}
    });

    // The responder must be created after RoomScene: its status_changed
    // connection has to run after RoomScene::updateStatus so that it sees the
    // button state RoomScene has already laid out.
    m_responder = new NetworkUiSmokeResponder(scene, m_stallMs, this);
    m_responder->setStayHidden(m_stayHidden);
    m_responder->setServerScript(m_serverScript);
}

void NetworkUiSmokeController::onServerReply(int commandType)
{
    if (m_generalSelected || commandType != QSanProtocol::S_COMMAND_CHOOSE_GENERAL)
        return;
    m_generalSelected = true;
    emitStage(QLatin1String(NetworkUiSmokeReport::StageGeneralSelected), true, QJsonObject{
        {QStringLiteral("general"), Self ? Self->getGeneralName() : QString()}
    });
}

void NetworkUiSmokeController::onGameStarted()
{
    if (m_gameStarted)
        return;
    m_gameStarted = true;
    if (!m_generalSelected) {
        const bool reconnected = ClientInstance != nullptr
            && ClientInstance->interactionCore() != nullptr
            && ClientInstance->interactionCore()->state() != nullptr
            && ClientInstance->interactionCore()->state()->connectionValue(QStringLiteral("reconnected")).toBool();
        const QString restoredGeneral = Self ? Self->getGeneralName() : QString();
        if (reconnected && !restoredGeneral.isEmpty()) {
            m_generalSelected = true;
            emitStage(QLatin1String(NetworkUiSmokeReport::StageGeneralSelected), true, QJsonObject{
                {QStringLiteral("general"), restoredGeneral},
                {QStringLiteral("reconnected"), true}
            });
        } else {
            failStage(QLatin1String(NetworkUiSmokeReport::StageGeneralSelected),
                QStringLiteral("the game started without the client replying to a "
                               "general-selection request"),
                NetworkUiSmokeReport::GeneralSelectionFailed);
            return;
        }
    }
    QJsonObject details;
    details.insert(QStringLiteral("game_mode"), ServerInfo.GameMode);
    if (Self) {
        details.insert(QStringLiteral("self"), Self->objectName());
        details.insert(QStringLiteral("general"), Self->getGeneralName());
        details.insert(QStringLiteral("role"), Self->getRole());
    }
    if (ClientInstance)
        details.insert(QStringLiteral("players"), ClientInstance->getPlayers().size());
    emitStage(QLatin1String(NetworkUiSmokeReport::StageGameStarted), true, details);
    if (!m_preshowRequested.isEmpty())
        QTimer::singleShot(0, this, &NetworkUiSmokeController::preshowSkills);
}

// Pre-shows the requested skills through their real Dashboard buttons, as a player would.
// The button only changes after the server confirms, so retry until every skill is confirmed.
void NetworkUiSmokeController::preshowSkills()
{
    if (m_finished || !m_roomScene || !Self)
        return;
    bool pending = false;
    for (const QString &name : m_preshowRequested) {
        bool confirmed = false;
        for (int id : Self->getSkillInstanceIds(name)) {
            const QString instance = SkillInstanceUtils::formatName(name, id);
            if (!Self->hasPreshowedSkill(instance))
                continue;
            confirmed = true;
            if (!m_preshowConfirmed.contains(instance))
                m_preshowConfirmed << instance;
        }
        if (confirmed)
            continue;
        pending = true;
        for (QSanSkillButton *button : m_roomScene->m_skillButtons) {
            if (button->getSkill() && button->getSkill()->objectName() == name
                && button->preshowEnabled() && !button->isDown())
                button->click();
        }
    }
    if (pending && ++m_preshowAttempts < 40)
        QTimer::singleShot(250, this, &NetworkUiSmokeController::preshowSkills);
}

void NetworkUiSmokeController::onGameOver()
{
    if (m_gameOver || m_finished)
        return;
    m_gameOver = true;

    QJsonObject details;
    if (Self)
        details.insert(QStringLiteral("self_won"), Self->property("win").toBool());
    if (m_responder)
        details.insert(QStringLiteral("responder"), m_responder->summary());
    emitStage(QLatin1String(NetworkUiSmokeReport::StageGameOver), true, details);

    if (!m_gameStarted) {
        failStage(QLatin1String(NetworkUiSmokeReport::StageGameStarted),
            QStringLiteral("the game ended without ever starting"),
            NetworkUiSmokeReport::GameStartFailed);
        return;
    }

    // Normal exit: give the score UI a moment to settle, then quit actively.
    // A clean client exit is itself one of the steps M2 verifies, so we do not
    // rely on the runner to kill it.
    QTimer::singleShot(kSettleMs, this, &NetworkUiSmokeController::onSettled);
}

void NetworkUiSmokeController::onSettled()
{
    if (m_finished)
        return;
    emitStage(QLatin1String(NetworkUiSmokeReport::StageShutdown), true);
    complete(true, QLatin1String(NetworkUiSmokeReport::StageShutdown), QString(),
        NetworkUiSmokeReport::Passed);
}

void NetworkUiSmokeController::onTimeout()
{
    if (m_finished)
        return;
    // Blame the step after the furthest one reached, so the artifact shows at a glance where it got stuck.
    QString stage = QLatin1String(NetworkUiSmokeReport::StageConnected);
    if (m_gameStarted)
        stage = QLatin1String(NetworkUiSmokeReport::StageGameOver);
    else if (m_generalSelected)
        stage = QLatin1String(NetworkUiSmokeReport::StageGameStarted);
    else if (m_roomSceneReady)
        stage = QLatin1String(NetworkUiSmokeReport::StageGeneralSelected);
    else if (m_signedUp)
        stage = QLatin1String(NetworkUiSmokeReport::StageRoomScene);
    else if (m_connected)
        stage = QLatin1String(NetworkUiSmokeReport::StageSignedUp);

    emitStage(stage, false, QJsonObject{{QStringLiteral("error"),
        QStringLiteral("timed out after %1ms").arg(m_timeoutMs)}});
    complete(false, stage,
        QStringLiteral("the network UI smoke timed out after %1ms").arg(m_timeoutMs),
        NetworkUiSmokeReport::Timeout);
}

// A mid-game theme override (Room::setUiElement) is evidence, not a gate: each one is
// reported as its own "ui_theme_changed:<n>" stage with what the client now resolves,
// and, when a screenshot path was given, a "<path>-ui-theme-<n>.png" of the redrawn room.
void NetworkUiSmokeController::onUiThemeChanged(const QString &kind, const QString &id)
{
    if (m_finished)
        return;
    const int index = ++m_uiThemeChanges;
    QJsonObject details{{QStringLiteral("kind"), kind}, {QStringLiteral("id"), id}};
    if (kind == QLatin1String("slot")) {
        details.insert(QStringLiteral("resolved"), G_ROOM_SKIN.getSlotFileName(id));
    } else if (kind == QLatin1String("color")) {
        details.insert(QStringLiteral("resolved"), ThemePacks::color(id, QColor()).name());
    } else if (kind == QLatin1String("file")) {
        details.insert(QStringLiteral("resolved"), ThemePacks::overrideForFile(id));
    }
    details.insert(QStringLiteral("runtime_active"), ThemePacks::hasRuntimeOverrides());
    // The avatar frame must stay at the dashboard's right edge after the repaint.
    if (!m_roomScene.isNull() && m_roomScene->dashboard) {
        Dashboard *dashboard = m_roomScene->dashboard;
        if (QGraphicsItem *avatar = dashboard->getMouseClickReceiver()) {
            const QRectF frame = avatar->mapRectToItem(dashboard, avatar->boundingRect());
            details.insert(QStringLiteral("avatar_frame_right"), frame.right());
            details.insert(QStringLiteral("dashboard_width"), dashboard->boundingRect().width());
        }
    }
    emitStage(QStringLiteral("ui_theme_changed:%1").arg(index), true, details);
    if (m_screenshotPath.isEmpty())
        return;
    // Let RoomScene repaint first; it reacts to the same signal.
    QTimer::singleShot(300, this, [this, index]() {
        if (m_roomScene.isNull())
            return;
        QString path = m_screenshotPath;
        if (path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
            path.chop(4);
        path += QStringLiteral("-ui-theme-%1.png").arg(index);
        QDir().mkpath(QFileInfo(path).absolutePath());
        // Render the scene itself: grabbing the window misses the view's GPU-backed viewport.
        const QRectF rect = m_roomScene->sceneRect();
        QImage shot(rect.size().toSize(), QImage::Format_ARGB32_Premultiplied);
        if (shot.isNull())
            return;
        shot.fill(Qt::black);
        QPainter painter(&shot);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        m_roomScene->render(&painter, QRectF(), rect);
        painter.end();
        shot.save(path, "PNG");
    });
}

void NetworkUiSmokeController::failStage(const QString &stage, const QString &error,
    NetworkUiSmokeReport::ExitCode exitCode)
{
    if (m_finished)
        return;
    emitStage(stage, false, QJsonObject{{QStringLiteral("error"), error}});
    complete(false, stage, error, exitCode);
}

void NetworkUiSmokeController::attachQmlLayer()
{
#if QSAN_ENABLE_QML
    if (m_roomScene.isNull() || !m_roomScene->qmlLayer())
        return;
    connect(m_roomScene->qmlLayer(), &QmlTableLayer::elementsChanged,
            this, &NetworkUiSmokeController::onQmlElementsChanged, Qt::UniqueConnection);
#endif
}

// Evidence, not a gate: qml_table_layer_smoke.py judges these snapshots.
void NetworkUiSmokeController::onQmlElementsChanged()
{
#if QSAN_ENABLE_QML
    if (m_finished || m_roomScene.isNull() || !m_roomScene->qmlLayer())
        return;
    emitStage(QStringLiteral("qml_elements:%1").arg(++m_qmlSnapshots), true,
              m_roomScene->qmlLayer()->snapshot());
#endif
}

void NetworkUiSmokeController::emitStage(const QString &stage, bool ok,
    const QJsonObject &details)
{
    QJsonObject payload = details;
    payload.insert(QStringLiteral("elapsed_ms"), static_cast<int>(m_elapsed.elapsed()));
    m_stages.append(NetworkUiSmokeReport::stagePayload(stage, ok, payload));
    writeMarker(NetworkUiSmokeReport::stageLine(stage, ok, payload));
}

void NetworkUiSmokeController::captureFailureEvidence()
{
    // The UI state and screenshots on failure are diagnostic only, not a pixel
    // gate.
    //
    // By Client::gameOver() the RoomState is already unregisterRoom()ed, and
    // the probe reaches it via Engine::getCurrentCardUsePattern(), so a missing
    // RoomState is excluded from the snapshot — diagnostic data is not worth
    // another crash on the failure path.
    if (!m_roomScene.isNull() && ClientInstance && Sanguosha
        && Sanguosha->currentRoomState() != nullptr) {
        LocalResponseUiProbe probe(ClientInstance, m_roomScene, QMap<QString, int>());
        m_lastUiState = probe.snapshot();
    }
    if (m_screenshotPath.isEmpty() || m_mainWindow.isNull())
        return;
    const QFileInfo info(m_screenshotPath);
    QDir().mkpath(info.absolutePath());
    const QPixmap shot = m_mainWindow->grab();
    if (!shot.isNull())
        shot.save(m_screenshotPath, "PNG");
}

void NetworkUiSmokeController::complete(bool ok, const QString &stage, const QString &error,
    NetworkUiSmokeReport::ExitCode exitCode)
{
    if (m_finished)
        return;
    m_finished = true;
    m_exitCode = exitCode;
    if (m_timeoutTimer)
        m_timeoutTimer->stop();
    if (!ok)
        captureFailureEvidence();

    QJsonObject details = environmentDetails();
    details.insert(QStringLiteral("connected"), m_connected);
    details.insert(QStringLiteral("signed_up"), m_signedUp);
    details.insert(QStringLiteral("room_scene"), m_roomSceneReady);
    details.insert(QStringLiteral("general_selected"), m_generalSelected);
    details.insert(QStringLiteral("game_started"), m_gameStarted);
    details.insert(QStringLiteral("game_over"), m_gameOver);
    details.insert(QStringLiteral("elapsed_ms"), static_cast<int>(m_elapsed.elapsed()));
    if (!m_preshowRequested.isEmpty()) {
        details.insert(QStringLiteral("preshow_requested"), QJsonArray::fromStringList(m_preshowRequested));
        details.insert(QStringLiteral("preshow_confirmed"), QJsonArray::fromStringList(m_preshowConfirmed));
    }
    if (m_responder) {
        details.insert(QStringLiteral("trustee_engaged"), m_responder->trusteeEngaged());
        details.insert(QStringLiteral("interactions"),
            QJsonArray::fromStringList(m_responder->coveredInteractions()));
        details.insert(QStringLiteral("ui_actions"),
            QJsonArray::fromStringList(m_responder->coveredActions()));
    }

    m_result = NetworkUiSmokeReport::resultPayload(ok, stage, error, exitCode, details);
    writeMarker(NetworkUiSmokeReport::resultLine(ok, stage, error, exitCode, details));
    writeResultFile();

    if (qApp)
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void NetworkUiSmokeController::writeResultFile()
{
    if (m_resultPath.isEmpty())
        return;
    QJsonObject report;
    report.insert(QStringLiteral("schema_version"), NetworkUiSmokeReport::schemaVersion());
    report.insert(QStringLiteral("ok"), m_exitCode == NetworkUiSmokeReport::Passed);
    report.insert(QStringLiteral("exit_code"), m_exitCode);
    report.insert(QStringLiteral("result"), m_result);
    report.insert(QStringLiteral("stages"), m_stages);
    report.insert(QStringLiteral("environment"), environmentDetails());
    report.insert(QStringLiteral("errors"), m_errors);
    if (m_responder)
        report.insert(QStringLiteral("responder"), m_responder->summary());
    if (!m_lastUiState.isEmpty())
        report.insert(QStringLiteral("last_ui_state"), m_lastUiState);

    const QFileInfo info(m_resultPath);
    QDir().mkpath(info.absolutePath());
    QSaveFile file(m_resultPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    file.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    file.commit();
}

QJsonObject NetworkUiSmokeController::environmentDetails() const
{
    QJsonObject details;
    details.insert(QStringLiteral("qt_version"), QString::fromLatin1(qVersion()));
    details.insert(QStringLiteral("qt_build_version"), QStringLiteral(QT_VERSION_STR));
    details.insert(QStringLiteral("platform"), qApp ? qApp->platformName() : QString());
    details.insert(QStringLiteral("qt_qpa_platform"), environmentValue("QT_QPA_PLATFORM"));
    details.insert(QStringLiteral("qt_quick_backend"), environmentValue("QT_QUICK_BACKEND"));
    details.insert(QStringLiteral("display"), environmentValue("DISPLAY"));
    details.insert(QStringLiteral("working_directory"), QDir::currentPath());
    details.insert(QStringLiteral("asset_root"), QSanRuntimePaths::assetRoot());
    details.insert(QStringLiteral("asset_root_source"),
        QSanRuntimePaths::sourceName(QSanRuntimePaths::resolution().assetRootSource));
    details.insert(QStringLiteral("user_data_root"), QSanRuntimePaths::userDataRoot());
    details.insert(QStringLiteral("host_address"), Config.HostAddress);
    details.insert(QStringLiteral("game_mode"), ServerInfo.GameMode);
    details.insert(QStringLiteral("timeout_ms"), m_timeoutMs);
    details.insert(QStringLiteral("stall_ms"), m_stallMs);
    // M2B-B: a full game must prove that all three profiles share identical
    // game rules and network replies, so every network smoke records which
    // profile it actually ran, how many expensive objects were created, and how
    // many completions were delivered.
    details.insert(QStringLiteral("effects"), G_EFFECTS.describe());
    details.insert(QStringLiteral("effects_counters"), G_EFFECTS.countersJson());
    QJsonObject completion;
    completion.insert(QStringLiteral("delivered"),
        static_cast<double>(EffectsCompletion::deliveredCount()));
    completion.insert(QStringLiteral("cancelled"),
        static_cast<double>(EffectsCompletion::cancelledCount()));
    details.insert(QStringLiteral("effects_completion"), completion);
    return details;
}

int NetworkUiSmokeController::finish(int applicationExitCode)
{
    NetworkUiSmokeController *controller = s_active;
    if (!controller)
        return applicationExitCode;
    if (!controller->m_finished) {
        // The event loop ran out but the smoke reached no verdict: e.g. someone
        // closed the window, or MainWindow closeEvent quit directly. This does
        // not count as a PASS.
        controller->complete(false, QLatin1String(NetworkUiSmokeReport::StageShutdown),
            QStringLiteral("the Qt event loop exited before the network UI smoke "
                           "reached a conclusion"),
            NetworkUiSmokeReport::InternalError);
    }
    if (controller->m_exitCode == NetworkUiSmokeReport::Passed && applicationExitCode != 0)
        return applicationExitCode;
    return controller->m_exitCode;
}

void NetworkUiSmokeController::reportUnfinishedAtExit()
{
    NetworkUiSmokeController *controller = s_active;
    if (!controller || controller->m_finished)
        return;
    controller->m_finished = true;
    writeMarker(NetworkUiSmokeReport::resultLine(false,
        QLatin1String(NetworkUiSmokeReport::StageShutdown),
        QStringLiteral("the process exited without completing the network UI smoke"),
        NetworkUiSmokeReport::InternalError));
}
