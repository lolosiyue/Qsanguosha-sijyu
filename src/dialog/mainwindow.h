#ifndef _MAIN_WINDOW_H
#define _MAIN_WINDOW_H

#include "src/pch.h"
#include "build-features.h"
#include "structs.h"
#include <functional>
#include <memory>
#include <optional>
#include <QPointer>

namespace Ui {
    class MainWindow;
}

// Base stylesheet plus the TV overlay (>=64px buttons, visible focus ring)
// only while big-picture mode is active.
void applyQsanStyleSheet(bool bigPictureMode);

class FitView;
class CardEditor;
class Client;
class RoomScene;
class QGraphicsScene;
class QSystemTrayIcon;
class Server;
class QTextEdit;
class ConnectionDialog;
class ConfigDialog;
class SettingsSession;
class ServerSetupSession;
class QStackedWidget;
class QLabel;
class QProgressBar;
class QProcess;
class QThread;
class QQuickItem;
class QQuickWidget;
class QQuickView;
class QQmlContext;
class QQmlEngine;
class HomeController;
class AuthorContentLibrary;
class PointerEffectOverlay;
class Replayer;
class StartScene;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
struct ScenarioWorkSessionState;
class ScenarioWorkLibrary;
class CareerRun;
class RoguelikeRun;
namespace ScenarioWork { struct WorkLaunch; struct StageRunResult; }
#endif
#ifdef Q_OS_ANDROID
class FloatingBall;
#endif
#ifdef QSAN_XP_LEGACY
class LocalServerController;
#endif

class BroadcastBox : public QDialog
{
    Q_OBJECT

public:
    BroadcastBox(Server *server, QWidget *parent = 0);

protected:
    virtual void accept();

private:
    Server *server;
    QTextEdit *text_edit;
};

class BackLoader
{
public:
    static void preload();
};

class MainWindow : public QMainWindow
{
    Q_OBJECT
    friend class XpGuiAcceptance;

public:
    explicit MainWindow(QWidget *parent = 0);
    ~MainWindow();
    void setBackgroundBrush(bool center_as_origin);
    QGraphicsScene *getScene();
    void refitScene();
    void setUiScale(qreal scale);
#ifdef QSAN_XP_LEGACY
    LocalServerController *localServerController() const { return localServer; }
#endif
    // The in-process server this window started (null when none is running). The
    // replay controller uses it to reach the local game's snapshot session.
    Server *localGameServer() const { return server; }

    // Observation point for the Linux GUI M1 startup smoke. The HomeScene load
    // result is MainWindow state itself; exposing it here saves tests from duplicating the startup flow.
    bool isHomeSceneReady() const;
    bool hasHomeSceneError() const;
    QString homeSceneError() const;
    QQuickItem *homeSceneRootObject() const;
    QUrl homeSceneSource() const;
    QString homeRenderHostName() const;
    // Observation point for the M2B-A multimedia smoke: the video-background result
    // state is held by HomeController; this only exposes the existing object, without duplicating the home load flow.
    HomeController *homeSceneController() const;

signals:
    // Delivered after the fresh Client has consumed its complete replay prefix.
    void replayPositionReady(Client *client);
    void replayOpenFailed(const QString &detail);
    void homeSceneReady();
    void homeSceneFailed(const QString &error);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    void scenarioWorkResultAvailable();
#endif

    // Observation point for the Linux GUI M2 network smoke. RoomScene is not on
    // the startup path - it is created by enterRoom() after the server setup arrives - so it needs its own seam. As with M1,
    // this only reports state MainWindow already has; tests need not duplicate the room-entry flow.
    void roomSceneCreated(RoomScene *scene);

protected:
    virtual void closeEvent(QCloseEvent *);
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
#ifdef Q_OS_ANDROID
    bool eventFilter(QObject *watched, QEvent *event) override;
#endif

private:
    CardEditor *m_cardEditor = nullptr;
    CardEditor *showCardEditor();
    enum class MainPage {
        Home,
        Game
    };

    enum class HomeSceneLoadState {
        Null,
        Loading,
        Ready,
        Error
    };

private slots:
    void setupHomePage();
    void showHomePage();
    void reloadHomePage();
    void showGamePage(QGraphicsScene *scene);
    void restoreFromConfig();

private:
    void saveWindowPlacement();
    void restoreWindowPlacement();
    void applyBigPictureMode();
    void shutdownUi();
    void setupLocalLoadingPage();
    void showLocalLoadingPage(const QString &status);
    void completeLocalRoomStart();
    void failLocalRoomStart(const QString &error);
    bool m_authorStarted = false;
    int m_authorExitCode = 0;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    void openScenarioWorks();
    void openCharacterGrowth(QWidget *parent = nullptr);
    void decorateCharacterGrowthResult(QDialog *dialog, const QStringList &directions);
    void startScenarioWork(const ScenarioWork::WorkLaunch &launch,
        std::optional<quint64> privateSeed = std::nullopt, bool career = false);
    void receiveScenarioWorkResult(const ScenarioWork::StageRunResult &result);
    void decorateScenarioWorkResult(QDialog *dialog);
    void leaveScenarioWork(const std::function<void()> &after = std::function<void()>());
    std::unique_ptr<ScenarioWorkSessionState> m_scenarioWork;
    ScenarioWorkLibrary *m_scenarioWorkLibrary = nullptr;
#if QSAN_ENABLE_QML
    void openRoguelike();
    void openCareer();
    void decoratePrivateBattleResult(QDialog *dialog);
    RoguelikeRun *m_roguelikeRun = nullptr;
    CareerRun *m_careerRun = nullptr;
#endif
#endif
#if QSAN_ENABLE_QML
    QQmlContext *homeRootContext() const;
    QQmlEngine *homeQmlEngine() const;
    QStringList homeQmlErrors() const;
    void setHomeSceneSource(const QUrl &source);
    void setHomeSceneClearColor(const QColor &color);
    void focusHomeScene();
    void updateHomeSceneLoadState(HomeSceneLoadState state);
    void updateAuthorContentSession();
#endif

    QStackedWidget *pageStack = nullptr;
    QWidget *homePageWidget = nullptr;
    QQuickWidget *homeWidget = nullptr;
    QQuickView *homeWindow = nullptr;
    QString m_homeRenderHost = QStringLiteral("widget");
    FitView *gameView = nullptr;
    QWidget *localLoadingPage = nullptr;
    QLabel *localLoadingStatus = nullptr;
    QProgressBar *localLoadingProgress = nullptr;
    QGraphicsScene *scene = nullptr;
    Ui::MainWindow *ui = nullptr;
    ConnectionDialog *connection_dialog = nullptr;
    ConfigDialog *config_dialog = nullptr;
    SettingsSession *settingsSession = nullptr;
    bool m_bigPictureApplied = false;
    ServerSetupSession *serverSetupSession = nullptr;
    QSystemTrayIcon *systray = nullptr;
    Server *server = nullptr;
#ifdef QSAN_XP_LEGACY
    LocalServerController *localServer = nullptr;
    bool m_closeAfterServer = false;
    bool m_localClientPending = false;
    void setupLocalServerController();
#endif
    HomeController *homeController = nullptr;
    AuthorContentLibrary *m_authorContent = nullptr;
    PointerEffectOverlay *m_pointerOverlay = nullptr;
    bool m_homeSceneReady = false;
    QString m_homeSceneError;

public slots:
    void startConnection();
    bool openReplayAt(QString path, qint64 elapsedMs = 0,
                      bool paused = false, qreal playbackSpeed = 1.0);
    void seekReplayToPosition(int pairIndex);
    void switchReplayPerspective(const QString &playerName);
    // Starts a new live branch from a validated replay snapshot.  The
    // operation is deliberately two phase: the old replay is kept restorable
    // until the takeover server has accepted the first live client.
    void startTakeoverGame(const QString &snapshotPath, const QString &seatName);
    void startAuthorStandaloneGame();

private slots:
    void on_actionAbout_GPLv3_triggered();
    void on_actionAbout_Lua_triggered();
    void on_actionAbout_fmod_triggered();
    void on_actionReplay_file_convert_triggered();
    void on_actionRecord_analysis_triggered();
    void on_actionAcknowledgement_triggered();
    void on_actionBroadcast_triggered();
    void on_actionScenario_Overview_triggered();
    void on_actionRole_assign_table_triggered();
    void on_actionMinimize_to_system_tray_triggered();
    void on_actionShow_Hide_Menu_triggered();
    void on_actionFullscreen_triggered();
    void on_actionReplay_triggered();
    void on_actionAbout_triggered();
    void on_actionEnable_Hotkey_toggled(bool);
    void on_actionNever_nullify_my_trick_toggled(bool);
    void on_actionCard_Overview_triggered();
    void on_actionGeneral_Overview_triggered();
    void on_actionStart_Server_triggered();
    void startLocalConsoleGame();
    void on_actionExit_triggered();
    void on_actionCard_editor_triggered();
    void on_actionGeneralAuthorWorkbench_triggered();

    void checkVersion(const QString &server_version, const QString &server_mod, int card_num);
    void networkError(const QString &error_msg);
    void enterRoom();
    void gotoScene(QGraphicsScene *scene);
    void gotoStartScene();
    void enableDialogButtons();
    void startGameInAnotherInstance();
    void changeBackground();
    void on_actionView_ban_list_triggered();

    void on_actionManage_Ban_IP_triggered();
#ifdef Q_OS_ANDROID
    void handleApplicationStateChanged(Qt::ApplicationState state);
#endif

private:
    struct ReplayRestoreState {
        QString path;
        int pairIndex = 0;
        QString perspective;
        GameModeStruct previousGameMode;
        bool wasPaused = true;
        qreal speed = 1.0;
        bool valid = false;
    };

    bool preflightTakeover(const QString &snapshotPath, const QString &seatName,
                           QString *error) const;
    bool stopReplayForTakeover(Replayer *replayer, QString *error) const;
    void startConnectionWithReconnect(bool reconnectRequested);
    void launchServer(int accept_type);
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    void startPartyHost();
    void stopPartyHost();
    void readPartyOutput();
    void appendPartyLog(const QString &line);
    void startPartyServer(const QString &serverPath, const QString &webRoot,
                          const QString &runtimeRoot, const QString &userDataRoot);
    void showPartyPage();
#endif
    void rollbackTakeover(const QString &reason);
    void reopenReplay(const ReplayRestoreState &state);
    bool openReplayPosition(QString path, int pairIndex,
                            bool paused, qreal playbackSpeed, qint64 elapsedMs = -1);
#if QSAN_ENABLE_QML
    void playReplayFile(const QString &filename);
#endif

    ReplayRestoreState m_replayRestoreState;
#if !defined(Q_OS_ANDROID) && !defined(QSAN_XP_LEGACY)
    // The dedicated server that serves browser clients, run from a prepared runtime root.
    QProcess *m_partyProcess = nullptr;
    // The runtime folder is prepared on a worker thread. Queued calls of a stopped run carry an
    // older m_partyRun and are ignored.
    QThread *m_partyWorker = nullptr;
    quint64 m_partyRun = 0;
    QPointer<StartScene> m_partyScene;
    bool m_partyPageShown = false;
    QByteArray m_partyOutput;
    bool m_partyHostPageSeen = false;
#endif
    bool m_takeoverInProgress = false;
    bool m_takeoverGameStarted = false;
#ifdef Q_OS_ANDROID
    bool m_androidLocalRoomWaitingForForeground = false;
    bool m_androidLocalRoomActive = false;
    bool m_androidLocalServerListening = false;
    bool m_androidApplicationBackgrounded = false;
    bool m_androidAwaitingStateSync = false;
    FloatingBall *m_androidMenuButton = nullptr;

    void setupAndroidUi();
    void updateAndroidSafeArea();
    void updateAndroidLocalRoomLifecycle(bool backgrounded);
    QString androidOfflineMarkerPath() const;
    void writeAndroidOfflineMarker(const QString &reason);
    void clearAndroidOfflineMarker();
    void restoreAndroidOfflineMarker();
#endif
};

#endif
