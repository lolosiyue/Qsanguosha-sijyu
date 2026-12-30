#ifndef _ROOM_H
#define _ROOM_H

#include "skill.h"
#include "skill-instance-utils.h"
#include "skill-instance-attachment-registry.h"
#include "skill-execution-registry.h"
#include "resolution-history.h"
#include "battle-statistics.h"
#include "game-timeline.h"
#include "equip-area-occupancy.h"
#include <QMutex>
#include "room-runtime.h"
#include "game-session-config.h"
#include "scenario-work.h"
#include "event-dispatcher.h"
#include "protocol/protocol-message.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <QPointer>
#include <QSharedPointer>

class ProhibitSkill;
class ProhibitPindianSkill;
class Scenario;
class TakeoverScenario;
class TrickCard;
class GameSnapshot;
class RoomManagedState;
class ManagedRewindLab;

struct lua_State;
struct LogMessage;
struct AIRequest;
struct AIResult;
struct AiLegacyRequestView;
struct PlayerUIState;
class ServerPlayer;
class AiDecisionCoordinator;
class ExternalAgentEndpoint;
class RoomHybrid50;
enum class ExternalAgentDisconnectPolicy;
enum class ExternalAgentProjectionPolicy;
class SkillRuntimeCoordinator;
class GameSnapshotService;
class RoomNotifier;
class RoomRoster;
class RequestCoordinator;
class PlayerDecisionService;
class CardMovementService;
class CardStateService;
class ExtraTurnScheduler;
class PlayerLifecycleService;
class DamageResolutionService;
class CardUseService;
class PlayerStateService;
class GameSessionController;
class GameRule;
class RoomThread;
class RoomThread3v3;
class RoomThreadXMode;
class RoomThread1v1;
class RoomThreadHegemony;
class Server;

//#include "serverplayer.h"
//#include "roomthread.h"
#include "protocol.h"
#include "engine-runtime-context.h"
#include "room-state.h"
#include "json.h"

class Room : public QThread, public EngineRuntimeContext, private EventDispatcher
{
    Q_OBJECT
public:
    enum GuanxingType
    {
        GuanxingUpOnly = 1, GuanxingBothSides = 0, GuanxingDownOnly = -1
    };
    Q_ENUM(GuanxingType)

    friend class RoomThread;
    friend class RoomThread3v3;
    friend class RoomThreadXMode;
    friend class RoomThread1v1;
    friend class RoomThreadHegemony;
    friend class ServerPlayer;
    friend class GameRule;
    friend class AiDecisionCoordinator;
    friend class SkillRuntimeCoordinator;
    friend class RequestCoordinator;
    friend class CardMovementService;
    friend class LinkedCardRule;
    friend class Player;
    friend class PlayerStateService;
    friend class PlayerLifecycleService;
    friend class PlayerDecisionService;
    friend class DamageResolutionService;
    friend class CardUseService;
    friend class GameSessionController;
    friend class Server;
    friend class RoomRuntime;
    friend class RoomManagedState;
    friend class TakeoverRule;
    friend class ManagedRewindLab;
    friend struct RoomTestAccess;
    friend struct PlayerLifecycleServiceTestAccess;
    friend struct PlayerDecisionServiceTestAccess;

    typedef void (Room::*Callback)(ServerPlayer*, const QVariant&);
    typedef bool (Room::*ResponseVerifyFunction)(ServerPlayer*, const QVariant&, void*);

    enum class RuntimeInitializationPolicy {
        Immediate,
        Deferred
    };

    explicit Room(QObject*parent, const QString&mode,
                  const GameSessionConfig &sessionConfig = GameSessionConfig(),
                  RuntimeInitializationPolicy runtimePolicy = RuntimeInitializationPolicy::Immediate);
    ~Room();

    // Native-only observation of the callback currently asking an AI question.
    // The borrowed context never escapes the callback; nested skills restore it.
    class AiSkillContextScope {
    public:
        AiSkillContextScope(Room &room, const SkillContext &context)
            : m_room(room), m_previous(room.m_aiSkillInquiryContext) {
            room.m_aiSkillInquiryContext = &context;
        }
        ~AiSkillContextScope() { m_room.m_aiSkillInquiryContext = m_previous; }
        AiSkillContextScope(const AiSkillContextScope &) = delete;
        AiSkillContextScope &operator=(const AiSkillContextScope &) = delete;
    private:
        Room &m_room;
        const SkillContext *m_previous;
    };

    RoomManagedState &managedState();
    bool prepareRestrictedRewind(QString *error = nullptr);
    ManagedRewindLab *restrictedRewind() const { return m_rewindLab.get(); }
    ServerPlayer*addSocket(ClientSocket*socket);
    ServerPlayer*addAIPlayer();
    inline int getId() const
    {
        return _m_Id;
    }
    quint64 getGameSeed() const { return m_sessionConfig.seed; }
    bool isTakeoverSession() const { return m_sessionConfig.takeover; }
    bool isAuthorStandalone() const { return m_sessionConfig.authorStandalone; }
    bool isTakeoverReady() const;
    bool isWorkSession() const { return !m_sessionConfig.workLaunch.isNull(); }
    bool expeditionTacticsEnabled() const { return isWorkSession() && m_sessionConfig.expeditionTactics; }
    QString workError() const { return m_workError; }
    bool workOwnsVictory() const;
    void evaluateWorkObjectives();
    QString takeoverError() const;
    bool isRestoringTakeoverSnapshot() const { return m_takeoverRestoring; }
    // Rules-only history. Presentation and isolated AI never receive this store.
    ResolutionHistoryService &resolutionHistory() { return m_resolutionHistory; }
    const ResolutionHistoryService &resolutionHistory() const { return m_resolutionHistory; }
    bool historyRecordingEnabled() const { return !m_takeoverRestoring; }
    // Statistics observes an effective timeline; it never performs rule restore.
    GameTimeline &gameTimeline() const { return *m_gameTimeline; } // Game-owner thread only.
    void beginBattleStatistics(const QString &excludedReason = QString());
    void markBattleStatisticsTerminal(const QString &winner, int terminationCause);
    void freezeBattleStatistics();
    QString statisticsRootMatchId() const;
    quint64 statisticsGeneration() const;
    bool retryStatisticsTimelineRestore();
    bool statisticsRestorePending() const;
    // Call only after a SUCCESSFUL global restore. anchorKind is
    // previous_player_turn or full_round; anchorId is its GameTimeline checkpoint
    // ID, never a reused ResolutionHistory local event ID.
    // True means the independent generation journal is durable; SQLite updates
    // asynchronously. False retains uncertainty and permits same-generation
    // retry. It does not undo the already successful game restore.
    bool commitStatisticsTimelineRestore(quint64 generation, const QString &branchId,
                                         const QString &anchorKind, qint64 anchorId);

    qint64 currentHistoryEventId() const;
    QVariantMap historyEvent(qint64 id) const;
    QVariantMap historyParent(qint64 id, const QString &kind, bool includeSelf = false) const;
    QVariantMap historyScopes() const;
    QVariantMap queryHistoryEvents(const QVariantMap &filter) const;
    QVariantMap queryHistoryFacts(const QVariantMap &filter) const;
    QVariantMap queryHistoryMoves(const QVariantMap &filter) const;
    QVariantMap queryActualDamage(const QVariantMap &filter) const;
    // 1 when matching actual damage exists, 0 when history proves none, -1 when unknown.
    int hasActualDamage(QVariantMap filter) const;
    // Read-only projections of the same journal; no package-owned history or counters.
    QVariantMap queryCardHistory(const Player *player, const QString &scope = QStringLiteral("turn"),
        const QString &className = QString(), bool responses = false, bool playOnly = false) const;
    int countHistoryCards(const Player *player, const QString &scope = QStringLiteral("turn"),
        const QString &className = QString(), bool responses = false, bool playOnly = false) const;
    QVariantMap queryCardUseDamage(qint64 useEventId = 0) const;
    QVariantMap historyCardSnapshot(const Card *card) const;
    QVariantMap historySkillContext(const SkillContext &context) const;
    QVariantMap historyCause(const CardMoveReason &reason) const;
    void recordAppliedDamage(const DamageStruct &damage, int absorbed, int hpLoss);
    void recordDamageComponent(const DamageStruct &damage, const QString &component, int amount);
    int applyDamageHp(ServerPlayer *player, const DamageStruct &damage, int absorbed, int hpLoss);
    void setRestoringTakeoverSnapshot(bool restoring) { m_takeoverRestoring = restoring; }
    TakeoverScenario *takeoverScenario() const;
    bool isFull() const;
    bool isFinished() const;
    // Wake doRequest / pause without joining the worker; used before gameOver reclaims it.
    // stopGameThreads::wait can deadlock with BlockingQueuedConnection on main.
    void abortWaitingRequests();
    // Request every room worker to stop without waiting; the owner must keep
    // pumping its event loop before calling stopGameThreads/destruction.
    void requestStopGameThreads();
    bool allGameThreadsStopped() const;
    // Configure before starting workers. The returned capability belongs to one seat.
    std::shared_ptr<ExternalAgentEndpoint> attachExternalAgent(
        ServerPlayer *player, ExternalAgentDisconnectPolicy policy);
    std::shared_ptr<ExternalAgentEndpoint> attachExternalAgent(
        ServerPlayer *player, ExternalAgentDisconnectPolicy policy,
        ExternalAgentProjectionPolicy projection);
    std::shared_ptr<ExternalAgentEndpoint> externalAgent(const QString &seat) const;
    void setNoClock(bool enabled);
    bool noClock() const;
    void setApplicationBackgrounded(bool backgrounded);
    bool isApplicationBackgrounded() const;
    qint64 applicationActiveElapsed() const;
    void waitForApplicationForeground();
    // console end-game: the main thread only sets a flag and wakes seats waiting for a
    // reply; the room thread finishes with gameOver(".") at a safe point, the same
    // normal path surrender takes.
    void requestAdminTermination();
    // Consumes the end-game flag at a room-thread safe point; throws GameFinished.
    void tryAdminTermination();
    // console start: when the room is full but nobody sent READY, start the game the
    // way setReadyCommand does.
    bool forceStart();
    bool canPause(ServerPlayer*p) const;
    void tryPause();
    // Single-player against AI: everyone except the host is a robot. Used to allow surrender at any time; dead human players still make the room multiplayer.
    bool isSinglePlayerMode() const;
    // Consume single-player surrender locally after confirming it: makeSurrender(host). Called by RoomThread::delay.
    void trySinglePlayerSurrender();
    // Cooperative stop point for the game thread: once requestStopGameThreads() has
    // run, unwinds the game with GameFinished (the same path gameOver takes) instead
    // of letting AI seats play on until the current turn ends.
    void throwIfStopRequested() const;
    int getLack() const;
    QString getMode() const;
    QVariantMap personalStyleBinding(ServerPlayer *player) const;
    bool personalStyleBindingIsLocal(ServerPlayer *player) const;
    const Scenario*getScenario() const;
    RoomThread*getThread() const;
    ServerPlayer*getCurrent() const;
    void setCurrent(ServerPlayer*current);
    // Immediate nested turn; preserve provenance without changing scheduling semantics.
    void executeExtraTurn(ServerPlayer *player, QList<Player::Phase> phases,
                          const QString &reason, const SkillInstanceRef &sourceRef);
    int scheduleExtraTurn(ServerPlayer *player, const QString &reason = QString(),
                          QList<Player::Phase> phases = QList<Player::Phase>(), int times = 1);
    int scheduleExtraTurn(ServerPlayer *player, const SkillInstanceRef &sourceRef,
                          QList<Player::Phase> phases = QList<Player::Phase>(), int times = 1);
    bool isCurrentExtraTurn() const;
    QString getCurrentExtraTurnReason() const;
    SkillInstanceRef getCurrentExtraTurnSourceRef() const;
    qint64 getCurrentExtraTurnCauseEventId() const;
    QVariantList snapshotPendingExtraTurns() const;
    bool restorePendingExtraTurns(const QVariantList &requests,
                                  const QMap<QString, ServerPlayer *> &runtimeBySnapshotSeat,
                                  QString *error = nullptr);
    ServerPlayer*getActualController(ServerPlayer*player) const;
    void setPlayerController(ServerPlayer *target, ServerPlayer *controller = nullptr);
    void syncControllerPileVisible(ServerPlayer *target, ServerPlayer *controller);
    void clearControllerPileVisible(ServerPlayer *target, ServerPlayer *controller);
    int alivePlayerCount() const;
    QList<ServerPlayer*> getOtherPlayers(ServerPlayer*except, bool include_dead = false) const;
    QList<ServerPlayer*> getPlayers() const;
    QList<ServerPlayer*> getAllPlayers(bool include_dead = false) const;
    QList<ServerPlayer*> getAlivePlayers() const;
    void rebuildAlivePlayers();
    void clearClub(const QString &club_name);
    QList<ServerPlayer *> getPlayersByClub(const QString &club_name) const;
    QList<ServerPlayer *> getPlayersWithNoClub() const;
    QList<ServerPlayer *> getPathBetween(ServerPlayer *from, ServerPlayer *to, bool include_from = false, bool include_to = false) const;
    QList<ServerPlayer *> getClockwisePath(ServerPlayer *from, ServerPlayer *to, bool include_from = false, bool include_to = false) const;
    QList<ServerPlayer *> getCounterclockwisePath(ServerPlayer *from, ServerPlayer *to, bool include_from = false, bool include_to = false) const;
    void reversePlayOrder();
    bool isPlayOrderReversed() const;
    void output(const QString&message);
    void outputEventStack();
    void enterDying(ServerPlayer*player, DamageStruct*reason, HpLostStruct*hplost = nullptr);
    // Native cancellation finalization; invoked before the owning operation
    // clears its latch. No normal author dispatch is allowed during this work.
    void finishTriggerCascade(quint64 cascadeId, bool cancelled);
    void retainJudgeSnapshot(Card *card);
    void releaseJudgeSnapshot(Card *card);
    ServerPlayer*getCurrentDyingPlayer() const;
    ServerPlayer*getCardUser(const Card*card) const;
    void killPlayer(ServerPlayer*victim, DamageStruct*reason = nullptr, HpLostStruct*hplost = nullptr);
    void revivePlayer(ServerPlayer*player, bool sendlog = true, bool throw_mark = true, bool visible_only = false);
    // A null occupier releases the area. An unchanged setting keeps its token.
    // reason names the granting skill for display (tooltip); it never affects a result.
    quint64 setEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *occupier, const QString &reason = QString());
    // Use the returned token when an independently timed grant expires.
    quint64 grantEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *occupier, const QString &reason = QString());
    bool clearEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *expectedOccupier, quint64 generation = 0);
    ServerPlayer *getEquipAreaBeneficiary(const Player *areaOwner) const;
    QVariantList getEquipAreaOccupancyGrants() const;
    EquipAreaOccupancy::Snapshot equipAreaOccupancySnapshot() const;
    void restPlayer(ServerPlayer*player, const QString&reason = QString(), bool discard_cards = false);
    // Reihou stores a borrowed general. Reihou2 is the yaodao copy.
    // attach grants one acquired instance of each visible skill. remove drops
    // those instances. Innate copies stay. Only Reihou changes the avatar.
    void attachReihouCard(ServerPlayer *player, const QString &generalName, bool isYaodao = false);
    void removeReihouCard(ServerPlayer *player, bool isYaodao = false);
    void directRestPlayer(ServerPlayer*player, const QString&reason = QString(), bool discard_cards = false);
    void unrestPlayer(ServerPlayer*player, bool restore_full_hp = true, bool restore_original_skills = false);
    bool isRest(ServerPlayer*player) const;
    QList<ServerPlayer*> getRestPlayers() const;
    QStringList aliveRoles(ServerPlayer*except = nullptr) const;
    void gameOver(const QString&winner);
    void slashEffect(const SlashEffectStruct&effect);
    void slashResult(const SlashEffectStruct&effect, const Card*jink);
    void attachSkillToPlayer(ServerPlayer*player, const QString&skill_name);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const QString &skillName, const SkillInstanceRef &parentRef);
    SkillInstanceRef attachSkillToPlayer(ServerPlayer *player, const QString &skillName, const SkillInstanceRef &parentRef, bool visible);
    bool detachAttachedSkill(const SkillInstanceRef &ref);
    void syncAttachedChildren(const QString &parent, const QString &child, bool lordOnly);
    void syncSharedLordSkills(const Skill *definition);
    // Lets a player answer a named "@@skill" request with a ViewAsSkillV2 it does
    // not own (e.g. Jilve's Zhiheng). A visible instance attached under the
    // granting skill's instance exists only for the scope's lifetime.
    class BorrowedSkillScope
    {
    public:
        BorrowedSkillScope(Room *room, ServerPlayer *player, const QString &skillName, const QString &grantSkill);
        BorrowedSkillScope(Room *room, ServerPlayer *player, const QString &skillName, const SkillInstanceRef &parentRef);
        ~BorrowedSkillScope();
        BorrowedSkillScope(const BorrowedSkillScope &) = delete;
        BorrowedSkillScope &operator=(const BorrowedSkillScope &) = delete;
        SkillInstanceRef activationRef() const { return m_ref; }
    private:
        void attach(ServerPlayer *player, const QString &skillName, const SkillInstanceRef &parentRef);
        Room *m_room;
        ServerPlayer *m_player;
        SkillInstanceRef m_ref;
        int m_previousInstance;
        bool m_created;
    };
    // A paid/accepted effect can finish its prompt after its original grant retires.
    // Unlike ordinary borrowing, this exact leaf is owned by the effect scope.
    class AcceptedViewAsEffectScope
    {
    public:
        AcceptedViewAsEffectScope(Room *room, ServerPlayer *player, const QString &skillName,
                                  const SkillContext &accepted);
        ~AcceptedViewAsEffectScope();
        AcceptedViewAsEffectScope(const AcceptedViewAsEffectScope &) = delete;
        AcceptedViewAsEffectScope &operator=(const AcceptedViewAsEffectScope &) = delete;
        SkillInstanceRef activationRef() const { return m_ref; }
        bool isValid() const { return m_ref.isValid(); }
    private:
        Room *m_room;
        ServerPlayer *m_player;
        SkillInstanceRef m_ref;
        int m_previousInstance;
    };
    bool isAcceptedViewAsEffect(const SkillInstanceRef &ref) const;
    // askForUseCard("@@" + skillName) inside a BorrowedSkillScope, for Lua callers
    // that cannot hold a C++ scope.
    const Card *askForUseCardWithBorrowedSkill(ServerPlayer *player, const QString &skillName,
        const QString &grantSkill, const QString &prompt, int notice_index = -1,
        Card::HandlingMethod method = Card::MethodUse, bool addHistory = true);
    int detachSkillFromPlayer(ServerPlayer*player, const QString&skill_name, bool is_equip = false, bool acquire_only = false, bool event_and_log = true);
    int discardSkillInstance(ServerPlayer *chooser, ServerPlayer *owner, const QString &skill_name, bool event_and_log = true);
    void handleAcquireDetachSkills(ServerPlayer*player, const QStringList&skill_names, bool acquire_only = false, bool getmark = true, bool event_and_log = true);
    void handleAcquireDetachSkills(ServerPlayer*player, const QString&skill_names, bool acquire_only = false, bool getmark = true, bool event_and_log = true);
    void acquireOneTurnSkills(ServerPlayer*player,const QString&skill_name, const QStringList&skill_names);
    void acquireOneTurnSkills(ServerPlayer*player, const QString&skill_name, const QString&skill_names);
    void acquireNextTurnSkills(ServerPlayer*player,const QString&skill_name, const QStringList&skill_names);
    void acquireNextTurnSkills(ServerPlayer*player, const QString&skill_name, const QString&skill_names);
    void setPlayerFlag(ServerPlayer*player, const QString&flag);
    void setPlayerProperty(ServerPlayer*player, const char*property_name, const QVariant&value);
    void setPlayerMark(ServerPlayer*player, const QString&mark, int value, QList<ServerPlayer*> only_viewers = QList<ServerPlayer*>());
    // Native receipt callbacks must only inspect/store state, never trigger game rules.
    // Return value means a commit occurred, even if a later observer changes it again.
    bool setPlayerMarkWithReceipt(ServerPlayer *player, const QString &mark, int value,
        const std::function<bool(const QString &, int, int)> &canCommit,
        const std::function<void(const QString &, int, int)> &committed,
        QList<ServerPlayer *> onlyViewers = {});
    void addPlayerMark(ServerPlayer*player, const QString&mark, int add_num = 1, QList<ServerPlayer*> only_viewers = QList<ServerPlayer*>());
    void removePlayerMark(ServerPlayer*player, const QString&mark, int remove_num = 1);
    void setPlayerCardLimitation(ServerPlayer*player, const QString&limit_list,
        const QString&pattern, bool single_turn, const QString&reason = QString());
    void removePlayerCardLimitation(ServerPlayer*player, const QString&limit_list,
        const QString&pattern, const QString&reason = QString());
    void removePlayerCardLimitationByReason(ServerPlayer*player, const QString&reason);
    void clearPlayerCardLimitation(ServerPlayer*player, bool single_turn);
    void setPlayerEquipsNullified(ServerPlayer*player, const QString&pattern,
        const QString&reason, bool single_turn);
    void removePlayerEquipsNullified(ServerPlayer*player, const QString&pattern, const QString&reason);
    void addCardMark(int card_id, const QString&mark, int add_num = 1, ServerPlayer*who = nullptr);
    void addCardMark(const Card*card, const QString&mark, int add_num = 1, ServerPlayer*who = nullptr);
    void removeCardMark(int card_id, const QString&mark, int remove_num = 1);
    void removeCardMark(const Card*card, const QString&mark, int remove_num = 1);
    void setCardMark(const Card*card, const QString&mark, int value, ServerPlayer*who = nullptr);
    void setCardMark(int card_id, const QString&mark, int value, ServerPlayer*who = nullptr);
    void setCardFlag(const Card*card, const QString&flag, ServerPlayer*who = nullptr);
    void setCardFlag(int card_id, const QString&flag, ServerPlayer*who = nullptr);
    void clearCardFlag(const Card*card, ServerPlayer*who = nullptr);
    void clearCardFlag(int card_id, ServerPlayer*who = nullptr);
    void setCardTip(int card_id, const QString&tip);
    bool setCardLinked(int card_id, bool linked);
    bool toggleCardLinked(int card_id);
    void clearCardTip(int card_id);
    bool setYingBianEffectsForCard(ServerPlayer *player, const Card *card,
                                 const QList<int> &materialIds = QList<int>());
    bool setYingBianEffectsForCard(ServerPlayer *player, const Card *card,
                                 const QList<int> &materialIds, bool directly);
    CardUseStruct getUseStruct(const Card*card);
    bool useCard(const CardUseStruct&use, bool add_history = false);
    bool useCard(CardUseStruct&use, bool add_history = false);
    // Server-only continuation of an accepted effect, never a player activation request.
    bool useCardFromSkillEffect(const CardUseStruct &use, const SkillContext &accepted, bool add_history = false);
    bool useCardFromSkillEffect(CardUseStruct &use, const SkillContext &accepted, bool add_history = false);
    // Stamp an already-installed physical transformation before publishing it to clients.
    bool setPhysicalCardEffectSource(int cardId, const SkillContext &accepted);
    bool restorePhysicalCardEffectSource(int cardId, const QVariantMap &receipt);
    void damage(DamageStruct damage);
    void loseHp(ServerPlayer*victim, int lose = 1, bool ignore_hujia = true, ServerPlayer*from = nullptr, const QString&reason = "");
    void loseHp(const HpLostStruct&lost_data);
    void changePlayerMaxHp(ServerPlayer*player, int change = 1, const QString&reason = "");
    void loseMaxHp(ServerPlayer*victim, int lose = 1, const QString&reason = "");
    void gainMaxHp(ServerPlayer*player, int gain = 1, const QString&reason = "");
    bool changeMaxHpForAwakenSkill(ServerPlayer*player, int magnitude = -1, const QString&reason = "");
    void recover(ServerPlayer*player, const RecoverStruct&recover, bool set_emotion = false);
    // C++ callers can query this exact recovery without including nested recoveries.
    void recover(ServerPlayer*player, const RecoverStruct&recover, bool set_emotion, qint64 *historyEventId);
    void changeKingdom(ServerPlayer*player, const QString&kingdom);
    ServerPlayer*getSaver(ServerPlayer*player) const;
    bool cardEffect(const Card*card, ServerPlayer*from, ServerPlayer*to, bool multiple = false);
    bool cardEffect(CardEffectStruct&effect);
    bool isJinkEffected(ServerPlayer*user, const Card*jink);
    void judge(JudgeStruct&judge_struct);
    void sendJudgeResult(const JudgeStruct*judge);
    QList<int> getNCards(int n, bool update_pile_number = true, bool isTop = true);
    ServerPlayer*getLord() const;
    ServerPlayer *getLord(const QString &kingdom, bool includeDeath = false) const;
    QStringList getLimitedGeneralNames() const;
    QList<int> getCardIdsOnTable(const QList<int> &ids) const;
    QList<int> getCardIdsOnTable(const Card *card) const;
    void cancelTarget(CardUseStruct &use, ServerPlayer *player);
    void setPlayerDisableShow(ServerPlayer *player, const QString &flags, const QString &reason);
    void removePlayerDisableShow(ServerPlayer *player, const QString &reason);

    QList<int> askForGuanxing(ServerPlayer*zhuge, const QList<int>&cards, GuanxingType guanxing_type = GuanxingBothSides, bool sendLod = true);
    void returnToTopDrawPile(QList<int> cards);
    void returnToEndDrawPile(QList<int> cards);
    int doGongxin(ServerPlayer*shenlvmeng, ServerPlayer*target, QList<int> enabled_ids = QList<int>(), QString skill_name = "gongxin");
    int drawCard(bool isTop = true);
    void fillAG(const QList<int>&card_ids, ServerPlayer*who = nullptr, const QList<int>&disabled_ids = QList<int>());
    void takeAG(ServerPlayer*player, int card_id, bool move_cards = true, QList<ServerPlayer*> to_notify = QList<ServerPlayer*>());
    void clearAG(ServerPlayer*player = nullptr);
    void provide(const Card*card, QList<ServerPlayer*> tos = QList<ServerPlayer*>());
    QList<ServerPlayer*> getLieges(const QString&kingdom, ServerPlayer*lord) const;
    void sendLog(const LogMessage&log, QList<ServerPlayer*> players = QList<ServerPlayer*>());
    void sendLog(const LogMessage&log, ServerPlayer*player);
    void sendCompulsoryTriggerLog(ServerPlayer*player, const QString&skill_name, bool notify_skill = true, bool broadcast = false, int type = -1);
    void sendCompulsoryTriggerLog(ServerPlayer*player, const Skill*skill, int type = -1);
    // Exact references only. Invalid/stale references never fall back by name.
    bool sendShimingLog(const SkillInstanceRef &ref, bool finish_or_failed = true, int index = -1);
    bool setShimingStatus(const SkillInstanceRef &ref, int status, int index = -1);
    int getShimingStatus(const SkillInstanceRef &ref) const;

    void showCard(ServerPlayer*player, QList<int> card_ids, ServerPlayer*only_viewer , bool self_can_see = true);
    void showCard(ServerPlayer*player, int card_id, ServerPlayer*only_viewer , bool self_can_see = true);
    void showCard(ServerPlayer*player, int card_id, QList<ServerPlayer*> players = QList<ServerPlayer*>(), const QString &reason = QString());
    void showCard(ServerPlayer*player, QList<int> card_ids, QList<ServerPlayer*> players = QList<ServerPlayer*>(), const QString &reason = QString());
    void showVirtualCard(ServerPlayer *player, const Card *card, ServerPlayer *target = nullptr);
    void showAllCards(ServerPlayer*player, ServerPlayer*to);
    void showAllCards(ServerPlayer*player, QList<ServerPlayer*> players = QList<ServerPlayer*>());
    void retrial(const Card*card, ServerPlayer*player, JudgeStruct*judge, const QString&skill_name, bool exchange = false);

    // Ask a player to send a server request and returns the client response. Call is blocking until client
    // replies or server times out, whichever is earlier.
    // @param player
    //        The server player to carry out the command.
    // @param command
    //        Command to be executed on client side.
    // @param arg
    //        Command args.
    // @param timeOut
    //        Maximum milliseconds that server should wait for client response before returning.
    // @param wait
    //        If true, return immediately after sending the request without waiting for client reply.
    // @return True if the a valid response is returned from client.
    // Usage note: when you need a round trip request-response vector with a SINGLE client, use this command
    // with wait = true and read the reponse from player->getClientReply(). If you want to initiate a poll
    // where more than one clients can respond simultaneously, you have to do it in two steps:
    // 1. Use this command with wait = false once for each client involved in the poll (or you can call this
    //    command only once in all with broadcast = true if the poll is to everypody).
    // 2. Call getResult(player, timeout) on each player to retrieve the result. Read manual for getResults
    //    before you use.
    bool doRequest(ServerPlayer*player, QSanProtocol::CommandType command, const QVariant&arg, time_t timeOut, bool wait);
    bool doRequest(ServerPlayer*player, QSanProtocol::CommandType command, const QVariant&arg, bool wait);

    // Broadcast a request to a list of players and get the client responses. Call is blocking until all client
    // replies or server times out, whichever is earlier. Check each player's m_isClientResponseReady to see if a valid
    // result has been received. The client response can be accessed by calling each player's getClientReply() function.
    // @param players
    //        The list of server players to carry out the command.
    // @param command
    //        Command to be executed on client side. Command arguments should be stored in players->m_commandArgs.
    // @param timeOut
    //        Maximum total milliseconds that server will wait for all clients to respond before returning. Any client
    //        response after the timeOut will be rejected.
    // @return True if the a valid response is returned from client.
    bool doBroadcastRequest(QList<ServerPlayer*> players, QSanProtocol::CommandType command, time_t timeOut);
    bool doBroadcastRequest(QList<ServerPlayer*> players, QSanProtocol::CommandType command);

    // Broadcast a request to a list of players and get the first valid client response. Call is blocking until the first
    // client response is received or server times out, whichever is earlier. Any client response is verified by the validation
    // function and argument passed in. When a response is verified to be invalid, the function will continue to wait for
    // the next client response.
    // @param validateFunc
    //        Validation function that verifies whether the reply is a valid one. The first parameter passed to the function
    //        is the response sender, the second parameter is the response content, the third parameter is funcArg passed in.
    // @return The player that first send a legal request to the server. nullptr if no such request is received.
    ServerPlayer*doBroadcastRaceRequest(QList<ServerPlayer*> players, QSanProtocol::CommandType command, time_t timeOut, ResponseVerifyFunction validateFunc = nullptr, void*funcArg = nullptr);

    // Notify a player of a event by sending S_SERVER_NOTIFICATION packets. No reply should be expected from
    // the client for S_SERVER_NOTIFICATION as it's a one way notice. Any message from the client in reply to this call
    // will be rejected.
    bool doNotify(ServerPlayer*player, QSanProtocol::CommandType command, const QVariant&arg);

    // Broadcast a event to a list of players by sending S_SERVER_NOTIFICATION packets. No replies should be expected from
    // the clients for S_SERVER_NOTIFICATION as it's a one way notice. Any message from the client in reply to this call
    // will be rejected.
    bool doBroadcastNotify(QSanProtocol::CommandType command, const QVariant&arg);
    bool doBroadcastNotify(const QList<ServerPlayer*>&players, QSanProtocol::CommandType command, const QVariant&arg);

    bool doNotify(ServerPlayer*player, int command, const char*arg);
    bool doBroadcastNotify(int command, const char*arg);
    bool doBroadcastNotify(const QList<ServerPlayer*>&players, int command, const char*arg);

    bool doNotify(ServerPlayer*player, int command, const QVariant&arg);
    bool doBroadcastNotify(int command, const QVariant&arg);
    bool doBroadcastNotify(const QList<ServerPlayer*>&players, int command, const QVariant&arg);

    // Ask a server player to wait for the client response. Call is blocking until client replies or server times out,
    // whichever is earlier.
    // @param player
    //        The server player to retrieve the client response.
    // @param timeOut
    //        Maximum milliseconds that server should wait for client response before returning.
    // @return True if the a valid response is returned from client.

    // Usage note: this function is only supposed to be either internally used by doRequest (wait = true) or externally
    // used in pair with doRequest (wait = false). Any other usage could result in unexpected synchronization errors.
    // When getResult returns true, it's guaranteed that the expected client response has been stored and can be accessed by
    // calling player->getClientReply(). If getResult returns false, the value stored in player->getClientReply() could be
    // corrupted or in response to an unrelevant server request. Therefore, if the return value is false, do not poke into
    // player->getClientReply(), use the default value directly. If the return value is true, the reply value should still be
    // examined as a malicious client can have tampered with the content of the package for cheating purposes.
    bool getResult(ServerPlayer*player, time_t timeOut);
    ServerPlayer*getRaceResult(QList<ServerPlayer*> players, QSanProtocol::CommandType command, time_t timeOut,
        ResponseVerifyFunction validateFunc = nullptr, void*funcArg = nullptr);

    // Verification functions
    bool verifyNullificationResponse(ServerPlayer*, const QVariant&, void*);
    bool verifyRaceReply(ServerPlayer*, const QVariant&, void*);

    // Notification functions
    bool notifyMoveFocus(ServerPlayer*player);
    bool notifyMoveFocus(ServerPlayer*player, QSanProtocol::CommandType command);
    bool notifyMoveFocus(const QList<ServerPlayer*>&players, QSanProtocol::CommandType command, QSanProtocol::Countdown countdown);

    // Notify client side to move cards from one place to another place. A movement should always be completed by
    // calling notifyMoveCards in pairs, one with isLostPhase equaling true followed by one with isLostPhase
    // equaling false. The two phase design is needed because the target player doesn't necessarily gets the
    // cards that the source player lost. Any trigger during the movement can cause either the target player to
    // be dead or some of the cards to be moved to another place before the target player actually gets it.
    // @param isLostPhase
    //        Specify whether this is a S_COMMAND_LOSE_CARD notification.
    // @param move
    //        Specify all movements need to be broadcasted.
    // @param forceVisible
    //        If true, all players will be able to see the face of card regardless of whether the movement is
    //        relevant or not.
    bool notifyMoveCards(bool isLostPhase, QList<CardsMoveStruct>&move, bool forceVisible, QList<ServerPlayer*> players = QList<ServerPlayer*>());
    bool notifyProperty(ServerPlayer*player, const ServerPlayer*owner, const char*property_name, const QString&value = "");
    bool notifyUpdateCard(ServerPlayer*player, int cardId, const Card*newCard);
    bool broadcastUpdateCard(const QList<ServerPlayer*>&players, int cardId, const Card*newCard);
    bool notifyResetCard(ServerPlayer*player, int cardId);
    bool broadcastResetCard(const QList<ServerPlayer*>&players, int cardId);

    bool broadcastProperty(ServerPlayer*owner, const char*property_name, const QString&value = "");
    bool isRoleRevealed(const ServerPlayer *player) const;
    bool canSeeRole(const ServerPlayer *viewer, const ServerPlayer *target) const;
    void revealRole(ServerPlayer *player);
    void revealRoleTo(ServerPlayer *viewer, ServerPlayer *target);
    void syncRole(ServerPlayer *viewer, const ServerPlayer *target);
    // Lua policy hooks consume only the viewer's visible snapshot and revision.
    AIWorldView buildAIWorldView(ServerPlayer *viewer) const;
    QString aiStateRevision() const;
    void broadcastTagProperty(ServerPlayer *owner, const QString &tagKey, const QVariant &value);
    void notifyPlayerUIState(ServerPlayer *owner, const PlayerUIState &state);
    void notifyPlayerUIState(ServerPlayer *receiver, const ServerPlayer *owner, const PlayerUIState &state);
    void notifySkillInvoked(ServerPlayer*player, const QString&skill_name);
    void broadcastSkillInvoke(const QString&skillName, const ServerPlayer*player = nullptr);
    void broadcastSkillInvoke(const QString&skillName, const QString&category);
    void broadcastSkillInvoke(const QString&skillName, int type, const ServerPlayer*player = nullptr);
    void broadcastSkillInvoke(const QString&skillName, bool isMale, int type);
    void broadcastSkillInvoke(const Skill*skill, int type = -1, const ServerPlayer*player = nullptr);
    void doLightbox(const QString&lightboxName, int duration = 2000, int pixelSize = 0);
    void doSuperLightbox(const QString&heroName, const QString&skillName, bool delay = true);
    void doSuperLightbox(ServerPlayer*player, const QString&skillName, bool delay = true);
    void doAnimate(QSanProtocol::AnimateType type, const QString&arg1 = "", const QString&arg2 = "",
        QList<ServerPlayer*> players = QList<ServerPlayer*>());

    inline void doAnimate(int type, const QString&arg1 = "", const QString&arg2 = "",
        QList<ServerPlayer*> players = QList<ServerPlayer*>())
    {
        doAnimate((QSanProtocol::AnimateType)type, arg1, arg2, players);
    }

    void showFlower(const QString &from, const QString &to, QList<ServerPlayer *> players = QList<ServerPlayer *>());
    void showEgg(const QString &from, const QString &to, QList<ServerPlayer *> players = QList<ServerPlayer *>());
    void doBattleArrayAnimate(ServerPlayer *player, ServerPlayer *target = nullptr);
    void showGeneral(ServerPlayer *player, const QString &position);
    bool showGeneralForSkill(const SkillInstanceRef &ref);
    SkillInstanceRef resolveSkillInstanceRootRef(const SkillInstanceRef &ref) const;
    bool canShowGeneralForSkill(const SkillInstanceRef &ref) const;
    void prepareTargetModSkillReveal(CardUseStruct &use) const;
    void planTargetModSkillReveal(CardUseStruct &use) const;
    bool showRequiredTargetModSkillsV2(const CardUseStruct &use);
    bool isSkillPreshownForTrigger(const SkillInstanceRef &ref) const;
    bool isGeneralHiddenForSkill(const SkillInstanceRef &ref) const;
    void refreshPlayerMarkVisibility(ServerPlayer *owner, const QString &mark,
                                     const QList<ServerPlayer *> &viewers);

    void preparePlayers();
    void changePlayerGeneral(ServerPlayer*player, const QString&new_general);
    void changePlayerGeneral2(ServerPlayer*player, const QString&new_general);
    void filterCards(ServerPlayer*player, QList<const Card*> cards, bool refilter);

    int acquireSkill(ServerPlayer*player, const Skill*skill, bool open = true, bool getmark = true, bool event_and_log = true);
    int acquireSkill(ServerPlayer*player, const QString&skill_name, bool open = true, bool getmark = true, bool event_and_log = true);
    int acquireSkillForSlot(ServerPlayer *player, const QString &skill_name, bool head,
                            bool open = true, bool getmark = true,
                            bool event_and_log = true);
    // Card/system acquisition without a general slot or fabricated source provenance.
    int acquireSkillUnbound(ServerPlayer *player, const QString &skillName,
                            bool open = true, bool getmark = true, bool eventAndLog = true);
    // Applied grant: independent lifetime; package expires the returned exact ID.
    int acquireSkillFromEffect(ServerPlayer *player, const QString &skillName,
                                const SkillContext &accepted, bool open = true,
                                bool getmark = true, bool eventAndLog = true);
    // Store-only receipt, called after grant commit and before any acquire callbacks.
    int acquireSkillFromEffect(ServerPlayer *player, const QString &skillName,
                                const SkillContext &accepted, const std::function<void(int)> &committed,
                                bool open = true, bool getmark = true, bool eventAndLog = true);
    // Remove only matching root instances bound to the requested general slot.
    int detachSkillForSlot(ServerPlayer *player, const QString &skillName, bool head,
                           bool isEquip = false, bool acquireOnly = false, bool eventAndLog = true);
    int getAiSkillActionInstanceId(ServerPlayer *player, const QString &skillName) const;
    AiLegacyRequestView getAiSkillActionContext(ServerPlayer *player, const QString &skillName) const;
    AiLegacyRequestView getAiSkillActionContext(ServerPlayer *player, const QString &skillName,
                                                CardUseStruct::CardUseReason reason,
                                                const QString &pattern, const QString &prompt,
                                                Card::HandlingMethod method) const;
    int getSkillInstanceAmount(const SkillInstanceRef &ref, bool *ok = nullptr) const;
    QVariantMap describeSkillUsage(ServerPlayer *owner, const SkillInstance &instance) const;
    // Descriptive metadata only. The skill removes its entry when its effect ends.
    bool setSkillEffectDescription(ServerPlayer *target, const QString &id,
                                   const QString &description, const SkillInstanceRef &sourceRef,
                                   const QString &expiry = QString(), const QString &activeMark = QString(),
                                   bool publicEffect = false);
    void removeSkillEffectDescription(ServerPlayer *target, const QString &id);
    bool setSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int amount,
                                const QString &reason = QString());
    bool addSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref, int delta,
                                const QString &reason = QString());
    bool resetSkillInstanceAmount(ServerPlayer *source, const SkillInstanceRef &ref,
                                  const QString &reason = QString());
    bool setSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
                                      const QString &key, const QVariant &value);
    bool removeSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref,
                                         const QString &key);
    bool clearSkillInstanceCorrectState(ServerPlayer *source, const SkillInstanceRef &ref);
    // Direct SourceHelper children on this owner only. Existing correct-state
    // validation/projection applies; returns the number of successful writes.
    int setChildSkillInstanceCorrectState(ServerPlayer *owner, const QString &parentSkillName,
                                          int parentInstanceID, const QString &childSkillName,
                                          const QString &key, const QVariant &value);
    int removeChildSkillInstanceCorrectState(ServerPlayer *owner, const QString &parentSkillName,
                                             int parentInstanceID, const QString &childSkillName,
                                             const QString &key);
    void addSkillInvalidity(ServerPlayer *target, const QString &skillName, const QString &sourceName, const QString &reason, int instanceId = 0);
    void removeSkillInvalidity(ServerPlayer *target, const QString &skillName, const QString &sourceName, const QString &reason, int instanceId = 0);
    void clearSkillInvalidityBySource(ServerPlayer *source);
    void adjustSeats();
    void swapPile();
    QList<int> getDiscardPile();
    QList<int> &getDrawPile();
    int getCardFromPile(const QString&card_name);
    ServerPlayer*findPlayer(const QString&general_name, bool include_dead = false) const;
    QList<ServerPlayer*> findPlayersBySkillName(const QString&skill_name) const;
    ServerPlayer*findPlayerBySkillName(const QString&skill_name, bool include_lose = false) const;
    // First alive player, in getAllPlayers() order, holding the flag (or any flag
    // containing it when partial) / a positive mark. Native scans for global
    // skills that would otherwise wrap every player in Lua on each event.
    ServerPlayer*findPlayerWithFlag(const QString&flag, bool partial = false) const;
    ServerPlayer*findPlayerWithMark(const QString&mark) const;
    bool hasAlivePlayerMark(const QString &mark) const;
    ServerPlayer *firstRawSkillHolder(const QString &skillName) const;
    ServerPlayer *firstValidSkillHolder(const QString &skillName, bool allInActionOrder = false) const;
    ServerPlayer*findPlayerByObjectName(const QString&objectName, bool include_dead = false) const;
    void installEquip(ServerPlayer*player, const QString&equip_name);
    void resetAI(ServerPlayer*player);
    void transformDeputyGeneral(ServerPlayer *player, const QString &name = QString(), bool show = true);
    bool replaceHegemonyGeneral(ServerPlayer *player, const QString &name, bool head, bool show, bool invokeStart = false);
    bool doCareeristRule();
    void flushHegemonyReveals();
    void changeHero(ServerPlayer*player, const QString&new_general, bool full_state, bool invoke_start = true,
        bool isSecondaryHero = false, bool sendLog = true, int start_hp = 0);
    void swapSeat(ServerPlayer*a, ServerPlayer*b);
    void askForNonLordSeatOrder(ServerPlayer *player, const QString &reason, const QString &prompt);
    lua_State*getLuaState() const;
    bool hasLuaRuntime() const;
    void setFixedDistance(Player*from, const Player*to, int distance);
    void removeFixedDistance(Player*from, const Player*to, int distance);
    void insertAttackRangePair(Player*from, const Player*to);
    void removeAttackRangePair(Player*from, const Player*to);
    void reverseFor3v3(const Card*card, ServerPlayer*player, QList<ServerPlayer*>&list);
    bool hasWelfare(const ServerPlayer*player) const;
    ServerPlayer*getFront(ServerPlayer*a, ServerPlayer*b) const;
    void signup(ServerPlayer*player, const QString&screen_name, const QString&avatar, bool is_robot);
    ServerPlayer*getOwner() const;
    void updateStateItem();

    void reconnect(ServerPlayer*player, ClientSocket*socket);
    void marshal(ServerPlayer*player);

    void saveSnapshot(const QString &type = "turn", const QString &playerName = QString());
    QSharedPointer<GameSnapshot> getSnapshot(int turnCount) const;
    QSharedPointer<GameSnapshot> getSnapshotBySerial(quint64 turnSerial) const;
    QString getSnapshotSessionId() const;
    QString getSnapshotDir() const;
    void setReplayPath(const QString &path);
    QString getReplayPath() const;
    bool finalizeSnapshotManifest(const QString &replayPath, QString *error = nullptr) const;
    void initializeReplayRecordPath();
    void reportTakeoverFailure(const QString &error);
    void syncTakeoverPlayerState();

    void sortByActionOrder(QList<ServerPlayer*>&players);

    const ProhibitSkill*isProhibited(const Player*from, const Player*to, const Card*card, const QList<const Player*>&others = QList<const Player*>()) const;
    const ProhibitPindianSkill*isPindianProhibited(const Player*from, const Player*to) const;

    void setTag(const QString&key, const QVariant&value);
    void setTagFlag(const QString &key, QVariantMap snapshot, const QString &field, std::optional<bool> flag);
    QVariant getTag(const QString&key) const;
    QVariantMap getAllTags() const { return tag; }
    void removeTag(const QString&key);

    void setEmotion(ServerPlayer*target, const QString&emotion);
    void setLoopEmotion(ServerPlayer*target, const QString&emotion);
    void akarinPlayer(ServerPlayer*player, ServerPlayer*to = nullptr);
    void removeAkarinEffect(ServerPlayer*player, ServerPlayer*to = nullptr);
    bool isAkarin(ServerPlayer*player, ServerPlayer*to = nullptr) const;

    void changeTableBg(const QString&tableBg);
    // Changes room art or text color for this game only, over each client's own theme
    // packs. kind is "slot", "color", "file", "pack" or "reset" (see ThemePacks::
    // setRuntimeOverride); an empty value undoes that one change. player == nullptr sends
    // to everyone. Reconnecting players get the same changes again.
    void setUiElement(const QString &kind, const QString &id, const QString &value, ServerPlayer *player = nullptr);
    void setUiSlot(const QString &slot, const QString &path, ServerPlayer *player = nullptr);
    void setUiColor(const QString &colorId, const QString &color, ServerPlayer *player = nullptr);
    void setUiFile(const QString &imagePath, const QString &path, ServerPlayer *player = nullptr);
    void setUiThemePack(const QString &packId, bool enabled = true, ServerPlayer *player = nullptr);
    void resetUi(ServerPlayer *player = nullptr);
    // Extension QML elements on the table (docs/qml-table-elements.md). Without `player`
    // they address the elements everyone sees; with it, only that player's own elements.
    void addQmlElement(const QString &id, const QString &qmlPath, const QString &anchor,
                       const QVariantMap &qmlData = QVariantMap(), ServerPlayer *player = nullptr);
    void updateQmlElement(const QString &id, const QVariantMap &qmlData, ServerPlayer *player = nullptr);
    void removeQmlElement(const QString &id, ServerPlayer *player = nullptr);
    void clearQmlElements(ServerPlayer *player = nullptr);
    void changeBackground(const QString name, QList<ServerPlayer *> players = QList<ServerPlayer *>());
    void setAura(ServerPlayer* player, QString aura);
    bool hasAura();
    bool hasAura(QString aura);
    QString getAura();
    ServerPlayer* getAuraPlayer();
    void clearAura();
    bool doAura(ServerPlayer* player, QString aura);

    Player::Place getCardPlace(int card_id) const;
    ServerPlayer*getCardOwner(int card_id) const;
    void setCardMapping(int card_id, ServerPlayer*owner, Player::Place place);

    QList<int> drawCardsList(ServerPlayer*player, int n, const QString&reason = "", bool isTop = true, bool visible = false);
    void drawCards(ServerPlayer*player, int n, const QString&reason = "", bool isTop = true, bool visible = false);
    void drawCards(QList<ServerPlayer*> players, int n, const QString&reason = "", bool isTop = true, bool visible = false);
    void drawCards(QList<ServerPlayer*> players, QList<int> n_list, const QString&reason = "", bool isTop = true, bool visible = false);
    void obtainCard(ServerPlayer*target, const Card*card, bool visible = true);
    void obtainCard(ServerPlayer*target, int card_id, bool visible = true);
    void obtainCard(ServerPlayer*target, const Card*card, const CardMoveReason&reason, bool visible = true);
    void obtainCard(ServerPlayer*target, const Card*card, const QString&skill_name, bool visible = true);
    void obtainCard(ServerPlayer*target, int card_id, const QString&skill_name, bool visible = true);

    void throwCard(int card_id, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(const Card*card, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(const Card*card, const CardMoveReason&reason, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(int card_id, const QString&skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(const Card*card, const QString&skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(QList<int> card_ids, const QString&skill_name, ServerPlayer*who, ServerPlayer*thrower = nullptr);
    void throwCard(QList<int> card_ids, const CardMoveReason&reason, ServerPlayer*who, ServerPlayer*thrower = nullptr);

    void recastCard(ServerPlayer *player, const Card *card, const QString &skill_name = QString());
    void recastCard(ServerPlayer *player, int card_id, const QString &skill_name = QString());
    void recastCards(ServerPlayer *player, const QList<int> &card_ids, const QString &skill_name = QString());
    void recastCardWithDraw(ServerPlayer *player, const Card *card, int draw_count, const QString &skill_name = QString());
    void recastCardWithDraw(ServerPlayer *player, int card_id, int draw_count, const QString &skill_name = QString());
    void recastCardsWithDraw(ServerPlayer *player, const QList<int> &card_ids, int draw_count, const QString &skill_name = QString());

    void moveCardTo(const Card*card, ServerPlayer*dstPlayer, Player::Place dstPlace, bool visible = false, bool guanxin = false);
    void moveCardTo(const Card*card, ServerPlayer*dstPlayer, Player::Place dstPlace, const CardMoveReason&reason,
        bool visible = false, bool guanxin = false);
    void moveCardTo(const Card*card, ServerPlayer*srcPlayer, ServerPlayer*dstPlayer, Player::Place dstPlace,
        const CardMoveReason&reason, bool visible = false, bool guanxin = false);
    void moveCardTo(const Card*card, ServerPlayer*srcPlayer, ServerPlayer*dstPlayer, Player::Place dstPlace,
        const QString&pileName, const CardMoveReason&reason, bool visible = false, bool guanxin = false);
    QVariant moveCardsSub(QList<CardsMoveStruct> moves, bool visible, bool guanxing = false);
    QVariant moveCardsSub(CardsMoveStruct move, bool visible, bool guanxing = false);
    QVariant changeMoveData(const QVariant &data, const QList<CardsMoveStruct> &moves);
    QVariant changeMoveData(const QVariant &data, const QList<int> &ids);
    void moveCardsAtomic(QList<CardsMoveStruct> cards_move, bool visible, bool guanxing = false);
    void moveCardsAtomic(CardsMoveStruct cards_move, bool visible, bool guanxing = false);
    void moveCards(QList<CardsMoveStruct> moves, bool visible = false, bool enforceOrigin = true);
    QList<CardsMoveStruct> _breakDownCardMoves(QList<CardsMoveStruct> cards_moves);

    // interactive methods
    void activate(ServerPlayer*player, CardUseStruct&card_use);
    void askForLuckCard(QList<CardsMoveStruct>&cards_moves);
    Card::Suit askForSuit(ServerPlayer*player, const QString&reason);
    QString askForKingdom(ServerPlayer*player, const QString&reason, QStringList kingdoms, bool send_log = true);
    QString askForKingdom(ServerPlayer*player, const QString&reason = "", const QString&kingdoms = "", bool send_log = true);
    bool askForSkillInvoke(ServerPlayer*player, const QString&skill_name, const QVariant&data = QVariant(), bool notify = true);
    QString askForChoice(ServerPlayer*player, const QString&skill_name, const QString&choices, const QVariant&data = QVariant(),
                        const QString&except_choices = "", const QString&tip = "");
    QString askForTriggerOrder(ServerPlayer*player, const QString&reason, QList<SkillContext> &contexts,
                               bool optional = true, const QVariant&data = QVariant());
    Card*askForDiscard(ServerPlayer*player, const QString&reason, int discard_num, int min_num,
        bool optional = false, bool include_equip = false, const QString&prompt = "", const QString&pattern = ".",
        const QString&skill_name = "");
    Card*askForExchange(ServerPlayer*player, const QString&reason, int exchange_num, int min_num,
        bool include_equip = false, const QString&prompt = "", bool optional = false, const QString&pattern = ".");
    // Select physical card IDs without moving them; a named pile uses the AG surface.
    QList<int> askForExchangeCards(ServerPlayer *player, const QString &reason,
                                  int maximum, int minimum = 0,
                                  const QString &prompt = QString(),
                                  const QString &expandPile = QString(),
                                  const QString &pattern = QString());
    QList<int> askForCardsChosen(ServerPlayer *player, ServerPlayer *target,
                                const QString &flags, const QString &reason,
                                int minimum, int maximum, bool handcardVisible = false,
                                Card::HandlingMethod method = Card::MethodNone,
                                const QList<int> &disabledIds = QList<int>(), bool optional = true);
    // Lookup only: the caller remains responsible for obtaining/moving the card.
    int getRandomCardInPile(const QString &pattern, bool drawPile = true);
    QList<ServerPlayer *> getUseExtraTargets(const CardUseStruct &use, bool distanceLimit = true);
    bool askForQiaobian(ServerPlayer *player, const QList<ServerPlayer *> &targets,
                       const QString &reason, const QString &prompt, bool equipArea, bool judgingArea);
    AskForMoveCardsStruct askForMoveCards(ServerPlayer *player, const QList<int> &upCards,
                                        const QList<int> &downCards, bool upOnly,
                                        const QString &reason, const QString &prompt,
                                        const QString &skillName, int minimum, int maximum,
                                        bool optional, bool moveCards);
    QStringList getUsedGeneral();
    void handleUsedGeneral(const QString &name);
    bool isAllOnPlace(const Card *card, Player::Place place);
    YishiStruct askForYishi(ServerPlayer *initiator, const QList<ServerPlayer *> &participants,
                          const QString &reason, int minimum_participants = 2);
    const Card*askForNullification(const Card*trick, ServerPlayer*from, ServerPlayer*to, bool positive);
    bool useNullified(const Card*use_card);
    const Card*isCanceled(const CardEffectStruct&effect);
    int askForCardChosen(ServerPlayer*player, ServerPlayer*who, const QString&flags, const QString&reason,
        bool handcard_visible = false, Card::HandlingMethod method = Card::MethodNone,
        const QList<int>&disabled_ids = QList<int>(), bool can_cancel = false);
    const Card*askForCard(ServerPlayer*player, const QString&pattern, const QString&prompt, const QVariant&data, const QString&skill_name);
    const Card*askForCard(ServerPlayer*player, const QString&pattern, const QString&prompt, const QVariant&data = QVariant(),
        Card::HandlingMethod method = Card::MethodDiscard, ServerPlayer*m_who = nullptr, bool isRetrial = false,
        const QString&skill_name = "", bool isProvision = false, const Card*m_toCard = nullptr);
    const Card*askForUseCard(ServerPlayer*player, const QString&pattern, const QString&prompt, int notice_index = -1,
        Card::HandlingMethod method = Card::MethodUse, bool addHistory = true, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    CardUseStruct askForUseCardStruct(ServerPlayer*player, const QString&pattern, const QString&prompt, int notice_index = -1,
        Card::HandlingMethod method = Card::MethodUse, bool addHistory = true, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    const Card*askForUseSlashTo(ServerPlayer*slasher, ServerPlayer*victim, const QString&prompt,
        bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    const Card*askForUseSlashTo(ServerPlayer*slasher, QList<ServerPlayer*> victims, const QString&prompt,
        bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    CardUseStruct askForUseSlashToStruct(ServerPlayer*slasher, ServerPlayer*victim, const QString&prompt,
        bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    CardUseStruct askForUseSlashToStruct(ServerPlayer*slasher, QList<ServerPlayer*> victims, const QString&prompt,
        bool distance_limit = true, bool disable_extra = false, bool addHistory = false, ServerPlayer*who = nullptr, const Card*whocard = nullptr,
        QString flag = "");
    int askForAG(ServerPlayer*player, const QList<int>&card_ids, bool refusable, const QString&reason, const QString&prompt = "");
    const Card*askForCardShow(ServerPlayer*player, ServerPlayer*requestor, const QString&reason);
    ServerPlayer*askForYiji(ServerPlayer*guojia, QList<int>&cards, const QString&skill_name = "",
        bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
        QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
        const QString&prompt = "", bool notify_skill = false);
    QList<int> askForyiji(ServerPlayer*guojia, QList<int>&cards, const QString&skill_name = "",
        bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
        QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
        const QString&prompt = "", bool notify_skill = false);
    CardsMoveStruct askForYijiStruct(ServerPlayer*guojia, QList<int>&cards, const QString&skill_name = "",
        bool is_preview = false, bool visible = false, bool optional = true, int max_num = -1,
        QList<ServerPlayer*> players = QList<ServerPlayer*>(), CardMoveReason reason = CardMoveReason(),
        const QString&prompt = "", bool notify_skill = false, bool get = true);
    const Card*askForPindian(ServerPlayer*player, ServerPlayer*from, const QString&reason);
    QList<const Card*> askForPindianRace(ServerPlayer*from, ServerPlayer*to, const QString&reason);
    ServerPlayer*askForPlayerChosen(ServerPlayer*player, const QList<ServerPlayer*>&targets, const QString&reason,
        const QString&prompt = "", bool optional = false, bool notify_skill = false);
    QList<ServerPlayer*> askForPlayersChosen(ServerPlayer*player, const QList<ServerPlayer*>&targets,
        const QString&reason, int min_num = 0, int max_num = 2, const QString&prompt = "",
        bool notify_skill = false, bool sort_ActionOrder = true);
    QString askForGeneral(ServerPlayer*player, const QStringList&generals, const QString&default_choice = "", const QString&reason = QString());
    QString askForGeneral(ServerPlayer*player, const QString&generals, const QString&default_choice = "", const QString&reason = QString());
    QString askForGeneral(ServerPlayer *player, const QStringList &generals, const QString &defaultChoice,
                          bool singleResult, const QString &reason, const QVariant &data = QVariant());
    QString askForGeneral(ServerPlayer *player, const QString &generals, const QString &defaultChoice,
                          bool singleResult, const QString &reason, const QVariant &data = QVariant());
    const Card*askForSinglePeach(ServerPlayer*player, ServerPlayer*dying);
    void addPlayerHistory(ServerPlayer*player, const QString&key, int times = 1);
    bool changeBGM(const QString&bgm_name, bool reset = false, QList<ServerPlayer*> to_assign = QList<ServerPlayer*>());
    void playAudioEffect(const QString&filename, bool superpose = true);

    void setReadyCommand(ServerPlayer *player, const QVariant &payload);
    void speakCommand(ServerPlayer*player, const QVariant&arg);
    void trustCommand(ServerPlayer*player, const QVariant&arg);
    void pauseCommand(ServerPlayer*player, const QVariant&arg);
    void addRobotCommand(ServerPlayer*player, const QVariant&arg);
    void networkDelayTestCommand(ServerPlayer*player, const QVariant&);
    void moveCardsToEndOfDrawpile(ServerPlayer*player, QList<int> card_ids, const QString&skill_name, bool visible = false, bool guanxing = false);
    void moveCardsInToDrawpile(ServerPlayer*player, const Card*card, const QString&skill_name, int n = 0, bool visible = false);
    void moveCardsInToDrawpile(ServerPlayer*player, int card_id, const QString&skill_name, int n = 0, bool visible = false);
    void moveCardsInToDrawpile(ServerPlayer*player, QList<int> card_ids, const QString&skill_name, int n = 0, bool visible = false);
    void shuffleIntoDrawPile(ServerPlayer*player, QList<int> card_ids, const QString&skill_name, bool visible = false);
    void removeDerivativeCards();
    void giveCard(ServerPlayer*from, ServerPlayer*to, const Card*card, const QString&reason, bool visible = false);
    void giveCard(ServerPlayer*from, ServerPlayer*to, QList<int> give_ids, const QString&reason, bool visible = false);
    void swapCards(ServerPlayer*first, ServerPlayer*second, const QString&flags = "h", const QString&reason = "", bool visible = false);
    void swapCards(ServerPlayer*first, ServerPlayer*second, QList<int> first_ids, QList<int> second_ids, const QString&reason = "", bool visible = false);
    void setPlayerChained(ServerPlayer*player);
    void setPlayerChained(ServerPlayer*player, bool is_chained, ServerPlayer *source = nullptr);
    void addMaxCards(ServerPlayer*player, int num, bool one_turn = false, const QString& reason = "", ServerPlayer* source = nullptr);
    void addAttackRange(ServerPlayer*player, int num, bool one_turn = true);
    void addSlashCishu(ServerPlayer*player, int num, bool one_turn = true);
    void addSlashJuli(ServerPlayer*player, int num, bool one_turn = true);
    void addSlashMubiao(ServerPlayer*player, int num, bool one_turn = true);
    void addSlashBuff(ServerPlayer*player, const QString&flags, int num, bool one_turn = true);
    void addDistance(ServerPlayer*player, int num, bool player_isfrom = true, bool one_turn = true);
    QList<int> getAvailableCardList(ServerPlayer*player, const QString&flags = "basic", const QString&skill_name = "", const Card*card = nullptr,
                                    bool except_delayedtrick = true);
    QList<ServerPlayer*> getCardTargets(ServerPlayer*from, const Card*card, QList<ServerPlayer*> except_players = QList<ServerPlayer*>());
    bool canMoveField(const QString&flags = "ej", QList<ServerPlayer*> froms = QList<ServerPlayer*>(),
                      QList<ServerPlayer*> tos = QList<ServerPlayer*>());
    bool moveField(ServerPlayer*player, const QString&reason, bool optional = false, const QString&flags = "ej",
                   QList<ServerPlayer*> froms = QList<ServerPlayer*>(), QList<ServerPlayer*> tos = QList<ServerPlayer*>());
    void swapEquips(ServerPlayer*first, ServerPlayer*second, const QString&skill_name = QString());
    void changeTranslation(ServerPlayer*player, const QString&skill_name, const QString&new_translation, int num = 0, int instanceId = 0);
    void changeTranslation(ServerPlayer*player, const QString&skill_name, int num = 1, int instanceId = 0);
    int getChangeSkillState(ServerPlayer*player, const QString&skill_name);
    void setChangeSkillState(ServerPlayer*player, const QString&skill_name, int n);
    bool CardInPlace(const Card*card, Player::Place place);
    bool CardInTable(const Card*card);
    bool hasCurrent(bool need_alive = false);
    QList<int> showDrawPile(ServerPlayer*player, int num, const QString&skill_name, bool liangchu = true, bool isTop = true);
    void ignoreCards(ServerPlayer*player, QList<int> ids);
    void ignoreCards(ServerPlayer*player, int id);
    void ignoreCards(ServerPlayer*player, const Card*card);
    void breakCard(QList<int> ids, ServerPlayer*player = nullptr);
    void breakCard(int id, ServerPlayer*player = nullptr);
    void breakCard(const Card*card, ServerPlayer*player = nullptr);
    void notifyMoveToPile(ServerPlayer*player, const QList<int>&cards, const QString&reason, Player::Place place = Player::PlaceUnknown, bool in = true, bool visible = true);
    QString ZhizheCardViewAsEquip(const Card*card);
    void notifyWeaponRange(const QString&weapon_name, int range = 1);
    void updateCardDescription(const QString &card_name, const QVariantMap &placeholders);

    QVariant askForQml(ServerPlayer *player, const QString &qmlPath, const QVariantMap &params, int timeout = 30000);

    inline RoomState*getRoomState() { return &m_runtime->state(); }
    RoomRuntime *roomRuntime() override { return m_runtime.get(); }
    LuaRuntime *luaRuntime() const { return m_runtime ? &m_runtime->lua() : nullptr; }

    QObject *runtimeObject() override { return this; }
    RoomState *roomState() override { return getRoomState(); }
    const Player *cardOwner(int card_id) const override { return getCardOwner(card_id); }
    Player::Place cardPlace(int card_id) const override { return getCardPlace(card_id); }
    Card *card(int card_id) const override { return getCard(card_id); }
    inline Card*getCard(int cardId) const
    {
		return m_runtime->state().getCard(cardId);
    }
    inline void resetCard(int cardId) const
    {
        m_runtime->state().resetCard(cardId);
    }
    inline void setCurrentCardUse(const QString&newPattern, CardUseStruct::CardUseReason reason)
    {
		m_runtime->state().setCurrentCardUsePattern(newPattern);
		m_runtime->state().setCurrentCardUseReason(reason);
    }
    void updateCardsChange(const CardsMoveStruct&move);

    int getBossModeExpMult(int level) const;

    const Card*_askForNullification(const Card*trick, ServerPlayer*from, ServerPlayer*to, bool positive);
    void safeSetPlayerProperty(ServerPlayer*player, const char*property_name, const QVariant&value);
    void requestSummonBetween(ServerPlayer *before, ServerPlayer *after, const QString &general_name,
                              const QString &role = QString());
    void processPendingSummons();
    bool hasPendingSummons() const;

    void registerTestOverride(ServerPlayer *player, const QString &queryType, const QString &key, const QVariant &answer);
    void clearTestOverrides();
    QVariant findTestOverride(ServerPlayer *player, const QString &queryType, const QString &key) const;
    void initializeLuaTestEnvironment();
    SkillExecutionRegistry::Guard beginSkillExecution(const QVariant &backingData = QVariant());
    SkillExecutionRegistry::Guard beginSkillExecution(SkillContext &context, const QVariant &backingData);
    SkillExecutionRegistry::Entry *findSkillExecution(qint64 executionID) const;
    SkillContext getSkillExecutionContext(qint64 executionID) const;
    void setSkillExecutionContext(qint64 executionID, const SkillContext &context);

    // Package skills may refresh client-visible instance state after local mutations.
    void notifySkillInstanceAmount(ServerPlayer *owner, const SkillInstance &instance);
    void notifySkillInstanceCorrectState(ServerPlayer *owner, const SkillInstance &instance,
                                         const QString &operation, const QString &key = QString(),
                                         const QVariant &value = QVariant());
    const Card *resolveActiveSkillRequest(ServerPlayer *player, const ViewAsSkillV2 *skill,
                                          const ActiveSkillRequest &request) const;

protected:
    virtual void run();
    int _m_Id;

private:
    struct PersonalStyleSeat {
        QVariantMap binding;
        quint64 connection = 0;
        bool started = false;
        int slashDamage = 0;
        int jinkSuccess = 0;
        int peachRescue = 0;
    };
    struct PersonalStyleUse {
        ServerPlayer *payer = nullptr;
        const Card *card = nullptr;
        QList<ServerPlayer *> selectedTargets;
        bool counted = false;
    };
    void setPersonalStyleBinding(ServerPlayer *player, const QVariantMap &binding);
    void restorePersonalStyleBinding(ServerPlayer *player, const QVariantMap &binding);
    void startPersonalStyleCapture(ServerPlayer *player);
    bool ownsPersonalStyleDecision(ServerPlayer *player) const;
    bool isOwnedPersonalStyleHandCard(ServerPlayer *player, const Card *card) const;
    void recordPersonalStyleSlash(const DamageStruct &damage);
    void recordPersonalStyleJink(ServerPlayer *player);
    void recordPersonalStylePeach(const RecoverStruct &recover, ServerPlayer *recipient,
                                  int hpBefore, int hpAfter);
    void notifyGameOverWithPersonalStyle(const QVariantMap &publicResult, bool completedNormally);
    // Shared by native signup/reconnect and the gameplay worker.
    mutable QMutex m_personalStyleMutex;
    QHash<QString, PersonalStyleSeat> m_personalStyleSeats;
    QString m_personalStyleMatchId;
    PersonalStyleUse *m_personalStyleSlash = nullptr;
    ServerPlayer *m_personalStyleSlashTarget = nullptr;
    PersonalStyleUse *m_personalStylePeach = nullptr;

    quint64 updateEquipAreaOccupier(ServerPlayer *areaOwner, ServerPlayer *occupier, bool renew,
                                    const QString &reason = QString());
    void releaseEquipAreasForPlayer(const ServerPlayer *player);
    void restoreEquipAreaOccupancy(EquipAreaOccupancy::Snapshot snapshot);
    // Sends the whole public occupancy table, projected from m_equipAreaOccupancy; null broadcasts.
    void notifyEquipAreaOccupancy(ServerPlayer *only = nullptr);
    QList<const Player *> effectiveEquipAreaOwners(const Player *beneficiary) const;
    bool completeRuntimeInitialization(bool runtimeReady, const QString &runtimeError);
    void beginNumericStateHistory();
    void recordNumericStateCommit(ServerPlayer *player, const char *mutation,
        int hpBefore, int maxHpBefore, int handBefore, int hpAfter, int maxHpAfter, int handAfter);
    bool useCardInternal(CardUseStruct &use, bool add_history, const SkillContext *acceptedEffect);
    bool resolveCardUse(CardUseStruct &use, bool add_history, const SkillContext *acceptedEffect);
    void resolveDamage(DamageStruct damage);
    struct SkillCardMaterialLocation {
        ServerPlayer *owner = nullptr;
        Player::Place place = Player::PlaceUnknown;
        QString pileName;
    };
    using SkillCardMaterialLocations = QMap<int, SkillCardMaterialLocation>;
    SkillCardMaterialLocations skillCardMaterialLocations(const Card *card) const;
    bool skillEffectCardMaterialsValid(const Card *card,
        const SkillCardMaterialLocations *admittedLocations = nullptr) const;
    bool physicalCardEffectContext(const Card *card, SkillContext &context) const;
    friend struct ScenarioWorkRuntimeTestAccess;
    void addPlayerToRoster(ServerPlayer *player);
    void removePlayerFromRoster(ServerPlayer *player);
    void replacePlayerOrder(const QList<ServerPlayer *> &players);
    void broadcastSeatRing();
    void broadcastSeatPositions();
    void processScheduledExtraTurns();

    void notifySkillInstanceSnapshot(ServerPlayer *receiver);
    void notifySkillInstanceUpsert(ServerPlayer *owner, const SkillInstance &instance);
    void notifySkillInstanceRemove(ServerPlayer *owner, const SkillInstance &instance);
    // Full state is owner-only; public changes also refresh visible observers.
    void notifySkillInstanceState(ServerPlayer *owner, const SkillInstance &instance,
                                  const QString &operation, const QString &key = QString(),
                                  const QVariant &value = QVariant(), bool publicStateChanged = false);
    void notifyCardProvenance(const QString &kind, ServerPlayer *initiator, const Card *card,
                              const SkillInstanceRef &sourceRef, const SkillInstanceRef &activationRef);
    bool resolveCardSkillInstance(CardUseStruct &use);
    bool areCardTargetsLegal(const CardUseStruct &use) const;
    bool isAIMarkVisibleTo(const ServerPlayer *owner, const QString &mark,
                           const ServerPlayer *viewer) const;
    void recordAiEvent(int triggerEvent, ServerPlayer *target, const QVariant &data);
    AIRequest makeAIRequest(ServerPlayer *player, AIRequest::DecisionKind kind,
                            CardUseStruct::CardUseReason reason, const QString &pattern,
                            const QString &prompt, Card::HandlingMethod method) const;
    bool buildAiSkillActionRequest(ServerPlayer *player, const SkillInstance &instance,
                                   CardUseStruct::CardUseReason reason, const QString &pattern,
                                   const QString &prompt, Card::HandlingMethod method,
                                   AIRequest &request) const;
    bool decideAiSkillAction(ServerPlayer *player, CardUseStruct::CardUseReason reason,
                             const QString &pattern, const QString &prompt,
                             Card::HandlingMethod method, CardUseStruct &cardUse) const;
    bool decideAiAction(ServerPlayer *player, const AIRequest &request,
                        CardUseStruct &cardUse) const;
    bool decideAiSkillInvoke(ServerPlayer *player, const QString &skillName,
                             const QVariant &data, bool &invoked) const;
    bool decideAiChoice(ServerPlayer *player, const QString &skillName, const QString &choices,
                        const QVariant &data, QString &answer) const;
    bool decideAiSuit(ServerPlayer *player, const QString &reason, Card::Suit &suit) const;
    bool decideAiKingdom(ServerPlayer *player, const QString &reason,
                         const QStringList &kingdoms, QString &answer) const;
    bool decideAiGeneral(ServerPlayer *player, const QStringList &generals,
                         const QString &defaultChoice, const QString &reason,
                         QString &answer) const;
    bool decideAiDiscard(ServerPlayer *player, const QString &reason, int discardNum,
                         int minNum, bool optional, bool includeEquip, const QString &pattern,
                         const QList<int> &candidates, QList<int> &cards) const;
    bool decideAiAmazingGrace(ServerPlayer *player, const QList<int> &cardIds, bool refusable,
                              const QString &reason, int &cardId) const;
    bool decideAiCardChosen(ServerPlayer *player, ServerPlayer *who, const QString &flags,
                            const QString &reason, Card::HandlingMethod method,
                            int &cardId, const QList<int> &disabledIds, bool canCancel) const;
    bool decideAiYiji(ServerPlayer *player, const QList<int> &cards, const QString &reason,
                      const QList<ServerPlayer *> &candidates, ServerPlayer *&target,
                      int &cardId) const;
    bool decideAiPlayerChosen(ServerPlayer *player, const QList<ServerPlayer *> &targets,
                              const QString &reason, ServerPlayer *&choice, bool optional = false) const;
    bool decideAiPlayersChosen(ServerPlayer *player, const QList<ServerPlayer *> &targets,
                               const QString &reason, int maxNum, int minNum,
                               QList<ServerPlayer *> &chosen) const;
    const Card *decideAiResponseCard(ServerPlayer *player, const QString &pattern,
                                     const QString &prompt, const QVariant &data,
                                     Card::HandlingMethod method) const;
    const Card *decideAiNullification(ServerPlayer *player, const Card *trick,
                                      ServerPlayer *from, ServerPlayer *to,
                                      bool positive) const;
    const Card *decideAiCardShow(ServerPlayer *player, ServerPlayer *requestor,
                                 const QString &reason) const;
    const Card *decideAiPindian(ServerPlayer *player, ServerPlayer *requestor,
                                const QString &reason) const;
    const Card *decideAiSinglePeach(ServerPlayer *player, ServerPlayer *dying) const;
    bool decideAiGuanxing(ServerPlayer *player, const QList<int> &cards, int guanxingType,
                          QList<int> &up, QList<int> &bottom) const;
    bool decideAiTriggerOrder(ServerPlayer *player, const QString &reason,
                             const QStringList &candidates,
                             QMap<ServerPlayer *, QStringList> &skills, bool optional,
                             const QVariant &data, QString &answer) const;
    bool applyAIResult(ServerPlayer *player, const AIRequest &request,
                       const AIResult &result, CardUseStruct &cardUse) const;
    bool reserveActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);
    void releaseActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);
    void commitActiveSkillUsage(const ViewAsSkillV2 *skill, const SkillContext &context);
    void recordSkillExecutionAudit(const SkillContext &context, SkillExecutionResult result) const;
    ResolutionHistoryService m_resolutionHistory;
    std::shared_ptr<GameTimeline> m_gameTimeline = std::make_shared<GameTimeline>();
    mutable QMutex m_statisticsMutex;
    BattleStatistics::Match m_statisticsMatch; // Projection receipt, never the game authority.
    bool m_statisticsFrozen = false;
    bool m_statisticsStarted = false;
    bool m_statisticsInvalidationPending = false;
    // Declared before the VMs so managed bridge roots outlive VM shutdown/GC.
    std::unique_ptr<RoomManagedState> m_managedState;
    std::unique_ptr<ManagedRewindLab> m_rewindLab;
    std::unique_ptr<RoomRuntime> m_runtime;
    EquipAreaOccupancy m_equipAreaOccupancy;
    std::unique_ptr<SkillRuntimeCoordinator> m_skillRuntime;
    std::unique_ptr<AiDecisionCoordinator> m_aiDecisions;
    const SkillContext *m_aiSkillInquiryContext = nullptr;
    // Borrowed inquiry observations. They have no Lua handles or tag authority
    // and are restored when the exact native call/event returns.
    struct AiNullificationContext {
        const Card *trick = nullptr;
        ServerPlayer *from = nullptr;
        ServerPlayer *to = nullptr;
        bool positive = true;
        CardEffectStruct rootEffect;
        int times = 0;
        bool all = false;
        bool complete = false;
        const CardUseStruct *responseUse = nullptr;
        bool responseAll = false;
        bool responseTypeKnown = false;
        bool retrying = false;
    };
    AiNullificationContext *m_aiNullificationContext = nullptr;
    struct AiChoiceContext {
        const ServerPlayer *player = nullptr;
        QString reason;
        QString answer;
        const QVariant *input = nullptr;
        const QVariant *payload = nullptr;
    };
    const AiChoiceContext *m_aiChoiceContext = nullptr;
    QHash<QString, std::shared_ptr<ExternalAgentEndpoint>> m_externalAgents;
    std::unique_ptr<RoomHybrid50> m_hybrid50;
    bool m_hybrid50Selected = false;
    bool m_jevPersonaSelected = false;
    bool m_noClock = false;
    std::unique_ptr<ExtraTurnScheduler> m_extraTurns;
    std::unique_ptr<RoomNotifier> m_notifier;
    std::unique_ptr<RequestCoordinator> m_requests;
    std::unique_ptr<PlayerDecisionService> m_playerDecisions;
    std::unique_ptr<CardMovementService> m_cardMovement;
    std::unique_ptr<PlayerStateService> m_playerState;
    std::unique_ptr<CardStateService> m_cardState;
    bool m_resolvingLinkedCards = false;
    void notifyLinkedHandCard(const ServerPlayer *owner, int cardId, bool visible,
                              ServerPlayer *receiver = nullptr);
    // Shared with Server's replay-session registry so the GUI can write the takeover
    // manifest after this Room has been retired.
    QSharedPointer<GameSnapshotService> m_snapshotService;
    std::unique_ptr<RoomRoster> m_roster;
    std::unique_ptr<PlayerLifecycleService> m_playerLifecycle;
    std::unique_ptr<DamageResolutionService> m_damageResolution;
    std::unique_ptr<CardUseService> m_cardUse;
    std::unique_ptr<GameSessionController> m_gameSession;

    bool dispatch(TriggerEvent event, ServerPlayer *target, QVariant &data) override;
    void registerTriggerSkill(const TriggerSkill *skill) override;
    void clearControllerRelation(ServerPlayer *player);

    void _setAreaMark(ServerPlayer*player, int i, bool flag);

    int _m_lastMovementId;
    QString _chooseDefaultGeneral(ServerPlayer*player) const;
    bool _setPlayerGeneral(ServerPlayer*player, const QString&generalName, bool isFirst);
    ServerPlayer*getRequestTarget(ServerPlayer*player) const;
    QString mode;
    int player_count;
    ServerPlayer*current;
    QStack<DamageStruct> m_damageStack;
    bool game_paused;
    bool application_backgrounded;
    qint64 application_active_elapsed;
    QElapsedTimer application_elapsed_timer;
    QList<AI*> ais;
	bool AIHumanized;

    RoomThread*thread;
    QPointer<RoomThread3v3> thread_3v3;
    QPointer<RoomThreadXMode> thread_xmode;
    QPointer<RoomThread1v1> thread_1v1;
    QPointer<RoomThreadHegemony> thread_hegemony;
    QVariantList m_chatHistory;
    // setUiElement calls in order: receiver name ("" for everyone) and payload.
    QList<QPair<QString, QVariant>> m_uiThemeHistory;
    struct QmlElementState
    {
        QString qml;
        QString anchor;
        QVariantMap data;
    };
    // Live QML elements: receiver name ("" for everyone) -> id -> current state.
    // Reconnecting players get the current state, not every update that led to it.
    QHash<QString, QMap<QString, QmlElementState>> m_qmlElements;
    void sendQmlElement(ServerPlayer *player, const QVariantList &arg);

    QElapsedTimer _m_timeSinceLastSurrenderRequest; // Timer used to ensure that surrender polls are not initiated too frequently
    bool _m_isFirstSurrenderRequest; // We allow the first surrender poll to go through regardless of the timer.

    // A nested notification may have replaced this tag since it was read.
    // Only edit the original value in place. Other readers retain their Qt
    // snapshots. Never hold the returned pointer across an event or hook.
    template<typename T>
    T *editTagSnapshot(const QString &key, T &snapshot)
    {
        auto it = tag.find(key);
        if (it == tag.end() || it->userType() != qMetaTypeId<T>()) return nullptr;
        auto *value = static_cast<T *>(it->data());
        if (value->size() != snapshot.size() || !value->isSharedWith(snapshot)) return nullptr;
        snapshot = T();
        return value;
    }
    void finishTagSet(const QString &key, bool changed);
    QVariantMap tag;
    // Presentation-only lifecycle, owned by the room execution thread.
    class ResolutionScope
    {
    public:
        ResolutionScope(Room &room, const QString &kind, const ServerPlayer *actor,
            const ServerPlayer *source, const ServerPlayer *affected, const QString &cardName = QString());
        // A skill scope stays private until the existing public invocation fires.
        ResolutionScope(Room &room, const QString &pendingSkill);
        ~ResolutionScope();
        bool discloseSkill(const QString &skill, const ServerPlayer *actor);
        void update(const ServerPlayer *source, const ServerPlayer *affected);
        ResolutionScope(const ResolutionScope &) = delete;
        ResolutionScope &operator=(const ResolutionScope &) = delete;
    private:
        void begin(const QString &kind, const ServerPlayer *actor, const ServerPlayer *source,
                   const ServerPlayer *affected, const QString &cardName);
        Room &m_room;
        QString m_id;
        QString m_pendingSkill;
    };
    QList<ResolutionScope *> m_pendingResolutionScopes;
    mutable QMutex m_resolutionMutex;
    QVariantList m_resolutionFrames;
    QVariantMap m_resolutionFocus;
    QString m_resolutionFocusId;
    QElapsedTimer m_resolutionFocusElapsed;
    quint64 m_nextResolutionId = 1;
    void notifyResolutionState(const QString &phase, ServerPlayer *recipient = nullptr);
    std::unique_ptr<Scenario> m_ownedScenario;
    const Scenario*scenario;

    bool m_surrenderRequestReceived;
    // console end-game flag: written by the main thread, read by the room thread.
    std::atomic<bool> m_adminTerminationRequested { false };
    bool _virtual;
    GameSessionConfig m_sessionConfig;
    QString m_takeoverError;
    QString m_workError;
    bool m_takeoverRestoring = false;
    bool m_numericStateHistoryStarted = false;
    std::atomic_bool m_stopRequested{false};

    JsonArray m_fillAGarg;
    QList<JsonArray> m_takeAGargs;

    QWaitCondition m_waitCond;
    mutable QMutex m_mutex;
    QMutex m_preshowRequestMutex;
    QHash<ServerPlayer *, QVariantMap> m_pendingPreshowRequests;
    volatile bool playerPropertySet;
    //QMutex mutexPlayerProperty;
    //QWaitCondition wcPlayerProperty;

    static QString generatePlayerName();
    void prepareForStart();
    struct DyingCursor;
    void continueDying(const std::shared_ptr<DyingCursor> &cursor);
    void adoptCancelledDying(quint64 from, quint64 owner);
    QList<std::shared_ptr<DyingCursor>> m_pendingDying;
    QHash<quint64, QSet<ServerPlayer *>> m_completedDying;
    QHash<ServerPlayer *, QVariant> m_cancelledHpCauses;
    unsigned m_dyingCursorDepth = 0;
    unsigned m_finishingCascadeDepth = 0;
    quint64 m_finishingCascadeId = 0;
    void chooseGenerals(QList<ServerPlayer*> players = QList<ServerPlayer*>());
    bool hasGameStarted() const;
    bool isGamePlaying() const;
    void markGameReadyCompleted();
    AI*cloneAI(ServerPlayer*player);
    bool stopGameThreads(int timeoutMs);
    QString askForOrder(ServerPlayer*player, const QString&default_choice);
    QString askForRole(ServerPlayer*player, const QStringList&roles, const QString&scheme);

    //process client requests
    void managedRewindCommand(ServerPlayer *player, const QVariant &payload);
    void processRequestCheat(ServerPlayer*player, const QVariant&arg);
    void processRequestSurrender(ServerPlayer*player, const QVariant&arg);
    void processRequestPreshow(ServerPlayer *player, const QVariant &arg);

    bool makeSurrender(ServerPlayer*player);
    bool makeCheat(ServerPlayer*player);
    void makeDamage(const QString&source, const QString&target, QSanProtocol::CheatCategory nature, int point);
    void makeKilling(const QString&killer, const QString&victim);
    void makeReviving(const QString&name);
    void doScript(const QString&script);
    void stateChange(const QString&target, QSanProtocol::StateEditorCheat nature, int point);

    //helper functions and structs
    struct _NullificationAiHelper
    {
        const Card*m_trick;
        ServerPlayer*m_from;
        ServerPlayer*m_to;
    };
    void handleAnytimeSkillRequest(ServerPlayer *player, const QVariant &arg);
    void processPendingAnytimeSkills();
    void processPendingPreshows();
    void notifyAnytimeSkillDone(ServerPlayer *player, const QString &skill_name);

    ServerPlayer* insertPlayerMidGame(ServerPlayer *before, ServerPlayer *after, const QString &general_name,
                                     const QString &role = QString());

private slots:
    void reportDisconnection();
    void processClientPacket(const QString &packet,
                             const QSanProtocol::ProtocolMessage &message);
    void assignRoles();
    void startGame();
    void slotSetProperty(ServerPlayer*player, const char*property_name, const QVariant&value);

signals:
    void room_message(const QString&msg);
    void game_start();
    void preparation_failed(const QString &reason);
    void game_over(const QString&winner);
    void takeover_ready();
    void takeover_failed(const QString &error);
    void workFinished(const ScenarioWork::StageRunResult &result);
    void signalSetProperty(ServerPlayer*player, const char*property_name, const QVariant&value);
};

#endif
