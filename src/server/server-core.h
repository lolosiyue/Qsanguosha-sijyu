#ifndef QSAN_SERVER_CORE_H
#define QSAN_SERVER_CORE_H

#include <QtCore>
#include <QtNetwork>

#include "game-session-config.h"
#include "protocol/protocol-runtime.h"
#include "server-status.h"
#include "server-access-policy.h"
#include "scenario-work.h"

class Room;
class ServerSocket;
class ClientSocket;
class QtUpnpPortMapping;
class ServerPlayer;
class RecordBuffer;
class BanIpDialog;
class ServerConnectionContext;
class GameSnapshotService;
namespace QSanProtocol { struct SignupRequestPayload; }

class Server : public QObject
{
    Q_OBJECT

public:
    enum class InitialRoomPolicy {
        Immediate,
        Deferred
    };

    explicit Server(QObject *parent,
                    const GameSessionConfig &initialSessionConfig = GameSessionConfig(),
                    InitialRoomPolicy initialRoomPolicy = InitialRoomPolicy::Immediate,
                    ServerSocket *injectedSocket = nullptr);
    ~Server() override;

    friend class BanIpDialog;

    static void writeHeadlessLog(const QString &msg);
    static void setHeadlessLogFile(const QString &path);
    static bool isHeadlessMode;
    // Automated testing: total headless games for stress runs (--games N overrides; default 10000).
    static int headlessGameLimit;
    // Automated testing: fixed lord and deputy generals in headless mode (--test-general/--test-general2; empty means random).
    static QString forcedHeadlessGeneral;
    static QString forcedHeadlessGeneral2;
    // Acceptance runs (--force-general): the room owner, else the lord, plays this general in every mode.
    static QString forcedGeneral;
    // Headless takeover (--takeover <turn snapshot>): every game restores this snapshot in a fresh Room,
    // so its Lua is re-read from disk. Only takeover, takeoverSnapshotPath, takeoverSeatName and seed are used.
    static GameSessionConfig headlessTakeover;
    static bool configureGameSeed(const QString &seedText, QString *error = nullptr);
    static bool sendSetup(ServerPlayer *player, QString *error = nullptr, RecordBuffer *recordOnly = nullptr);

    void broadcast(const QString &msg);
    ServerStatusSnapshot statusSnapshot() const;
    struct RulesHandshake {
        QJsonObject bundle;
        QJsonObject content;
    };
    // The rules identity and content manifest sent in HELLO, reused for a short while.
    RulesHandshake rulesHandshake();
    QList<RoomStatusSnapshot> roomSnapshots() const;
    QList<PlayerStatusSnapshot> playerSnapshots() const;
    bool kickPlayer(const QString &id, int roomId = -1);
    ServerAccessPolicy accessPolicy() const;
    void setAccessPolicy(const ServerAccessPolicy &policy);
    void broadcastAdminMessage(const QString &message);
    bool isShuttingDown() const { return m_shuttingDown; }
    // Runtime console controls. Everything is addressed by room id / player id;
    // callers never get a Room or ServerPlayer pointer.
    bool isMaintenanceMode() const { return m_maintenanceMode; }
    // Returns whether the flag actually changed.
    bool setMaintenanceMode(bool enabled);
    // Dissolve a waiting room: kick its players and reclaim it. Use endRoomGame for a game in progress.
    bool closeRoom(int roomId, QString *error = nullptr);
    int openWaitingRoom();
    // Dissolve every waiting room; returns how many were dissolved.
    int closeWaitingRooms();
    // End a game in progress through the normal gameOver path; takes effect at a room-thread safe point.
    bool endRoomGame(int roomId, QString *error = nullptr);
    // count < 0 fills the room; roomId < 0 means the current waiting room. Returns robots added.
    int addRoomRobots(int roomId, int count, QString *error = nullptr);
    // Fill with robots and let the ready path start the game; a full room that never started is started as if ready.
    bool startRoomGame(int roomId, QString *error = nullptr);
    bool listen();
    // Start only the native listener on an OS-assigned IPv4 loopback port.
    quint16 listenOnPrivateLoopback();
    QStringList startupMessages() const;
    void daemonize();
    Room *createNewRoom();
    bool prepareInitialRoomAsync(QString *error = nullptr);
    void setNextGameSessionConfig(const GameSessionConfig &config);
    void signupPlayer(ServerPlayer *player);
    // Replay snapshot sessions, addressed by player object name. A session outlives its
    // Room (a Room is retired as soon as its game ends), so the result window and the
    // GUI auto-save can still write the takeover manifest afterwards. Registration comes
    // from the Room thread, lookup from the GUI thread; both use a private mutex and
    // never touch the unsynchronized `players` hash. Only the newest few are kept.
    void registerReplaySession(const QStringList &playerObjectNames,
                               const QSharedPointer<GameSnapshotService> &session);
    // The newest session registered for that player, or an empty pointer.
    QSharedPointer<const GameSnapshotService> replaySessionForPlayer(
        const QString &playerObjectName) const;
    void checkUpnpAndListServer();
    void startHeadlessGame();
    void startTestGame(const QString &scenarioFile, bool headless);
    // Begin non-blocking room cleanup; callers must keep the Qt event loop alive.
    void beginShutdown();
    bool shutdownComplete() const;

signals:
    void workFinished(const ScenarioWork::StageRunResult &result);

private:
    GameSessionConfig takeNextGameSessionConfig();
    Room *publishRoom(Room *room);
    GameSessionConfig gameSessionConfig(quint64 sessionIndex) const;
    void scheduleDisposeRoom(Room *room);
    void waitForDisposingRooms();
    bool disposingRoomStillRunning() const;
    class FirebaseIdTokenVerifier *m_firebase = nullptr;
    QHash<ServerPlayer *, QString> m_firebaseSubjects;
    void finalizeSignup(ServerConnectionContext *context,
                        const QSanProtocol::SignupRequestPayload &signup,
                        quint64 requestId, const QString &subject, const QString &authError);
    void rejectConnection(ServerConnectionContext *context,
                          const QString &code, const QString &detail);
    // name2objname only fills up when a game starts, so it cannot answer for
    // players who are still sitting in the lobby.
    bool screenNameInUse(const QString &screenName) const;
    Room *findRoom(int roomId) const;
    // roomId < 0 picks the current room; the room must still be waiting.
    Room *resolveWaitingRoom(int roomId, QString *error) const;
    // Reclaim path shared by gameOver() and closeRoom().
    void retireRoom(Room *room, bool kickPlayers);
    ServerSocket *server;
    ServerSocket *websocketServer = nullptr;
    Room *current;
    QSet<Room *> rooms;
    QList<QPointer<Room> > m_disposingRooms;
    QHash<QString, ServerPlayer *> players;
    QSet<QString> addresses;
    QMultiHash<QString, QString> name2objname;
    struct ReplaySessionEntry {
        QSet<QString> playerObjectNames;
        QSharedPointer<GameSnapshotService> session;
    };
    static const int MaxReplaySessions = 8;
    mutable QMutex m_replaySessionMutex;
    QList<ReplaySessionEntry> m_replaySessions;
    // Screen names claimed by connections that have signed up but whose game
    // has not started yet; dropped again when the connection goes away.
    QHash<ClientSocket *, QString> m_lobbyScreenNames;
    bool created_successfully;
    bool m_maintenanceMode = false;
    QScopedPointer<ServerAccessPolicy> m_consoleAccessPolicy;
    int playerCount;
    quint64 m_nextGameSeedIndex;
    QString m_headlessReplayDirectory;
    const bool m_authorStandalone;
    quint16 m_authorLoopbackPort = 0;
    bool m_authorSeatClaimed = false;
    GameSessionConfig m_nextSessionConfig;
    bool m_hasNextSessionConfig = false;
    QElapsedTimer m_uptimeTimer;
    RulesHandshake m_rulesHandshake;
    QElapsedTimer m_rulesHandshakeAge;
    QHash<Room *, qint64> m_roomCreatedAtMs;
    QHash<ClientSocket *, ServerConnectionContext *> m_connectionContexts;
    quint64 m_nextConnectionGeneration = 1;
    QThread *m_roomPreparationThread = nullptr;
    bool m_shuttingDown = false;
    bool m_restrictedRewindLab = false;

    static bool s_hasGameSeed;
    static quint64 s_gameSeedBase;

    QtUpnpPortMapping *upnpPortMapping;
    QNetworkAccessManager networkAccessManager;
    QNetworkReply *networkReply;
    bool serverListFirstReg;
    int tryTimes;

private slots:
    void processNewConnection(ClientSocket *socket);
    void processRequest(const QByteArray &request);
    void cleanup();
    void gameOver();

    void upnpFinished();
    void upnpTimeout();
    void listServerReply();
    void addToListServer();
    void sendListServerRequest();

signals:
    void logMessage(const QString &message);
    void roomLogMessage(int roomId, const QString &message);
    void server_message(const QString &);
    void newPlayer(ServerPlayer *player);
    void playerJoined(const QString &playerId, const QString &playerName, int roomId);
    // Automated testing: room game-start/game-end markers.
    void roomGameStarted(int roomId, const QString &mode);
    void roomGameOver(int roomId, const QString &mode, const QString &winner);
    void initialRoomReady();
    void initialRoomFailed(const QString &error);
    void authorStandaloneFailed(const QString &error);
    void takeoverReady();
    void takeoverFailed(const QString &error);
};

#endif
