#ifndef _ROOM_THREAD_H
#define _ROOM_THREAD_H

#include "structs.h"
#include "trigger-cascade-break.h"
#include "trigger-dispatch-budget.h"
#include "game-state-contract.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QSet>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>

class GameRule;
class ManagedRewindLab;
class TriggerSkillV2;
class LuaTriggerSkillV2;
class LuaEquipSkillV2;
struct SkillContext;
struct V2TriggerAdmission;

// Opt-in attached legacy skills use this only around an accepted effect. The
// enclosing dispatcher pins source identity before prompts or nested events.
class LegacySkillActivation
{
public:
    LegacySkillActivation(Room *room, ServerPlayer *owner, const QString &skillName);
    ~LegacySkillActivation() noexcept(false);
    explicit operator bool() const { return m_allowed; }
    static bool isAvailable(Room *room, ServerPlayer *owner, const QString &skillName);
    LegacySkillActivation(const LegacySkillActivation &) = delete;
    LegacySkillActivation &operator=(const LegacySkillActivation &) = delete;

private:
    Room *m_room;
    SkillContext *m_context = nullptr;
    bool m_allowed = true;
    int m_uncaughtExceptions;
};

struct LogMessage
{
    LogMessage();
    QVariant toVariant() const;

    QString type;
    ServerPlayer *from;
    QList<ServerPlayer *> to;
    QString card_str;
    QString arg;
    QString arg2;
    QString arg3;
    QString arg4;
    QString arg5;
};

class EventTriplet
{
public:
    inline EventTriplet(TriggerEvent triggerEvent, Room *room, ServerPlayer *target)
        : _m_event(triggerEvent), _m_room(room), _m_target(target)
    {
    }
    QString toString() const;
    TriggerEvent event() const { return _m_event; }
    const ServerPlayer *target() const { return _m_target; }

private:
    TriggerEvent _m_event;
    Room *_m_room;
    ServerPlayer *_m_target;
};

class RoomThread : public QThread
{
    Q_OBJECT

public:
    explicit RoomThread(Room *room);
    // Recoverable operations (draw/card use/damage) own a cascade only when
    // there is no enclosing operation. Judge joins; it must never manufacture
    // a successful JudgeStruct after cancellation.
    class CascadeScope {
    public:
        explicit CascadeScope(RoomThread &thread, bool recoverable = true);
        ~CascadeScope();
        CascadeScope(const CascadeScope &) = delete;
        CascadeScope &operator=(const CascadeScope &) = delete;
        bool ownsRoot() const { return m_ownsRoot; }
        quint64 id() const { return m_id; }
        bool cancelled() const;
        void checkpoint() const;
    private:
        RoomThread &m_thread;
        bool m_ownsRoot = false;
        quint64 m_id = 0;
        TriggerDispatchBudget m_previousBudget;
        quint64 m_previousGeneration = 0;
        quint64 m_previousId = 0;
        bool m_joinOnly = false;
        bool m_holdsBudget = false;
    };
    // A dying/death frame keeps its original native cursor after an event
    // cancellation. Only the cancelled stage is discarded; the saved owning
    // cascade remains cancelled when this continuation finishes.
    class DyingContinuationScope {
    public:
        explicit DyingContinuationScope(RoomThread &thread, bool isolateCancelled = true,
                                        quint64 retainedOwner = 0);
        ~DyingContinuationScope();
        DyingContinuationScope(const DyingContinuationScope &) = delete;
        DyingContinuationScope &operator=(const DyingContinuationScope &) = delete;
        bool cancelled() const { return bool(m_state); }
        quint64 cancelledCascadeId() const;
        void rethrowCancelled() const;
    private:
        friend class RoomThread;
        struct State;
        std::unique_ptr<State> capture(const TriggerCascadeBreak &cancel) const;
        void resume(const TriggerCascadeBreak &cancel);
        RoomThread &m_thread;
        std::unique_ptr<State> m_state;
        std::unique_ptr<State> m_unownedEntry;
    };
    bool invokeDyingEvent(DyingContinuationScope &continuation, TriggerEvent event,
                         ServerPlayer *target, QVariant &data, bool *nativeEnteredResult = nullptr);
    bool invokeDyingCallback(DyingContinuationScope &continuation,
                            const std::function<void()> &callback);
    class MandatoryCleanupScope {
    public:
        explicit MandatoryCleanupScope(RoomThread &thread) : m_thread(thread) { ++m_thread.m_mandatoryCleanupDepth; }
        ~MandatoryCleanupScope() { --m_thread.m_mandatoryCleanupDepth; }
        MandatoryCleanupScope(const MandatoryCleanupScope &) = delete;
        MandatoryCleanupScope &operator=(const MandatoryCleanupScope &) = delete;
    private:
        RoomThread &m_thread;
    };
    // Cancellation unwinds an author callback, then canonical physical commit
    // completes without more optional dispatch. Checkpoint after this scope.
    class NativeCommitScope {
    public:
        explicit NativeCommitScope(RoomThread &thread) : m_thread(thread) {
            if (thread.m_dispatchBudget.depth() == 0 && !thread.isMandatoryCleanup()) {
                thread.beginTriggerDispatch(NonTrigger, nullptr, false);
                m_holdsBudget = true;
                m_generation = thread.m_budgetGeneration;
            }
            ++m_thread.m_nativeCommitDepth;
            m_thread.m_commitAuthorDepths << m_thread.m_authorCallbackDepth;
        }
        ~NativeCommitScope() {
            m_thread.m_commitAuthorDepths.removeLast();
            --m_thread.m_nativeCommitDepth;
            if (m_holdsBudget) m_thread.leaveTriggerDispatch(m_generation);
        }
        NativeCommitScope(const NativeCommitScope &) = delete;
        NativeCommitScope &operator=(const NativeCommitScope &) = delete;
    private:
        RoomThread &m_thread;
        bool m_holdsBudget = false;
        quint64 m_generation = 0;
    };
    quint64 cascadeId() const { return m_cascadeId; }
    quint64 cascadeParentId() const { return m_operationRootActive ? m_operationParentId : 0; }
    bool hasActiveCascade() const { return m_cascadeId && m_dispatchBudget.depth() != 0; }
    bool isCascadeCancelled() const { return m_dispatchBudget.aborted(); }
    bool isMandatoryCleanup() const { return m_mandatoryCleanupDepth != 0; }
    bool isNativeCommitActive() const { return m_nativeCommitDepth != 0; }
    bool isSettlementBudgetExhausted() const;
    bool isDyingEventActive() const { return !m_dyingRuleFrames.isEmpty(); }
    bool settlementCursorCheckpoint(ServerPlayer *player);
    void settlementStepCheckpoint(ServerPlayer *player);
    bool triggerMandatoryGameRule(TriggerEvent event, ServerPlayer *target, QVariant &data);
    bool invokeStructuralCallback(const std::function<void()> &callback,
                                  const void *definition = nullptr, const QString &site = QString(),
                                  ServerPlayer *target = nullptr);
    void retireCancelledCallbackOrigins(quint64 owner);
    void recordDeferredAnytime(ServerPlayer *player, const QString &skill);
    void recordDeferredReveal(ServerPlayer *player, const QString &slot);
    void finishDeferredCascade(quint64 cascadeId, bool cancelled);
    quint64 deferredCreatorCascadeId() const;
    void checkCascadeCancellation() const;
    void constructTriggerTable();
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *target, QVariant &data);
    bool trigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *target);
    // Initialize only newly granted sources through the ordinary V2 lifecycle.
    bool triggerSkillSources(TriggerEvent event, Room *room, ServerPlayer *target, QVariant &data,
                             const QList<SkillInstanceRef> &sources);
    // Diagnostic snapshot; call from the RoomThread or after it has stopped.
    QVariantMap triggerDispatchProfile() const;

    // Invalidates only the client-facing distanceTo_* synchronization cache.
    // Server-side game rules continue to call Player::distanceTo() directly.
    void markDistanceCacheDirty();
    // Initial skill grants share the same deferred presentation boundary.
    void preparePlayers();
    // Coalesce presentation work inside triggers; requests flush before input.
    bool deferPlayerUiState(ServerPlayer *player);
    void flushPlayerUiState();
    // Preserve interrupted lifecycle IDs while TurnBroken cleanup unwinds.
    void rememberInterruptedTurn(qint64 eventId);
    qint64 interruptedTurn() const;
    void clearInterruptedTurn();
    qint64 takeInterruptedTurn();
    void rememberInterruptedPhase(qint64 eventId);
    qint64 interruptedPhase() const;
    void clearInterruptedPhase();
    qint64 takeInterruptedPhase();
    void markSkillDescriptionsDirty();
    void refreshSkillDescriptions();

    // A nested card can continue an accepted legacy effect without consuming
    // the same attached source a second time.
    bool isLegacySkillActivationActive(const SkillInstanceRef &source) const;

    void addPlayerSkills(ServerPlayer *player, bool invoke_game_start = false);

    void addTriggerSkill(const TriggerSkill *skill);
    void delay(long msecs = -1);
    ServerPlayer *find3v3Next(QList<ServerPlayer *> &first, QList<ServerPlayer *> &second);
    void run3v3(QList<ServerPlayer *> &first, QList<ServerPlayer *> &second, GameRule *game_rule, ServerPlayer *current);
    void actionHulaoPass(ServerPlayer *shenlvbu, QList<ServerPlayer *> league, GameRule *game_rule, int stage);
    ServerPlayer *findHulaoPassNext(ServerPlayer *shenlvbu, QList<ServerPlayer *> league, int stage);
    void actionNormal(GameRule *game_rule);

    // Opt-in audited normal games only. Configuration is frozen on enrollment.
    bool enableManagedTurns(const GameState::ProviderRegistry &registry, QString *error = nullptr);
    bool setManagedLuaProviders(const QString &gameProvider, const QString &aiProvider);
    bool requestManagedRestore(GameTimeline::AnchorKind kind, QString *error = nullptr);
    // The production loop and focused tests both execute this entire native turn.
    bool stepNormalTurn(GameRule *gameRule, QString *error = nullptr, bool executeTurn = true);
    bool isManagedTurnBoundary() const;
    void invalidateManagedTurns(const QString &reason);
    using TimelineCommitObserver = std::function<void(const GameTimeline &, const GameTimeline::Anchor &)>;
    void setTimelineCommitObserver(TimelineCommitObserver observer);

    const QList<EventTriplet> *getEventStack() const;
    // Query one live move. A match must still be at the reported destination.
    static bool hasCardLeavingPlace(Room &room, const CardsMoveOneTimeStruct &move,
                                     Player::Place from, const char *kind);

protected:
    virtual void run();

private:
    friend class LegacySkillActivation;
    friend class ManagedRewindLab;
    ManagedRewindLab *m_managedLab = nullptr;
    bool m_managedRestoredBoundary = false;
    friend struct RoomTestAccess;
    struct LegacyExecutionFrame {
        QString skillName;
        TriggerEvent event;
        ServerPlayer *target = nullptr;
        QVariant *data = nullptr;
        QHash<QString, QList<SkillInstanceRef>> sources;
    };
    QList<LegacyExecutionFrame> m_legacyExecutionFrames;
    QList<SkillInstanceRef> m_activeLegacySources;

    struct TriggerDispatchProfile {
        quint64 triggerCount = 0;
        quint64 priorityRebuildCount = 0;
        quint64 prioritySkillCount = 0;
        quint64 prioritySortCount = 0;
        quint64 v2DispatchCount = 0;
        quint64 v2EmptyDispatchCount = 0;
        quint64 v2CandidateCount = 0;
        quint64 mainTableCandidateVisitCount = 0;
        // Timing (ns) and Lua boundary counts; only maintained with RoomThreadPerfTrace.
        qint64 gameStartNs = 0;
        quint64 outerTurns = 0;
        quint64 topLevelInclusiveNs = 0;
        quint64 sortNs = 0;
        quint64 v2ScanNs = 0;
        quint64 luaProtectedCallsAtStart = 0;
        quint64 luaCCallsAtStart = 0;
        quint64 luaCCallsInTriggerable = 0;
        quint64 sortIndexNs = 0, sortIndexRebuilds = 0, sortPriorityNs = 0, sortOwnerNs = 0, sortOwnerChecks = 0;
        quint64 sortMemoHits = 0, sortMemoMisses = 0, sortMemoResets = 0;
        quint64 dbgHasSkillCalls = 0, dbgHasSkillNs = 0, dbgOwnsNs = 0, dbgShownNs = 0, dbgInvalidNs = 0, dbgCandTotal = 0, dbgGenChanged = 0;
        quint64 hitPairs = 0, hitInstances = 0, hitValidityNs = 0, hitResolveNs = 0, hitPrepareNs = 0, hitAppendNs = 0;
        quint64 candStepNs = 0, candCollectNs = 0, candRestoreNs = 0;
        quint64 triggerableLuaOuterNs = 0, triggerableOuterCalls = 0;
        quint64 recordLuaOuterNs = 0, recordOuterCalls = 0;
        struct EventProfile {
            quint64 dispatches = 0, inclusiveNs = 0, exclusiveNs = 0, sortNs = 0, v2ScanNs = 0;
            quint64 v2Candidates = 0, triggerableCalls = 0, triggerableHits = 0, triggerableNs = 0;
            quint64 triggerableCCalls = 0, recordCalls = 0, recordNs = 0, contexts = 0;
            quint64 mainTableVisits = 0, v1TriggerableCalls = 0, v1TriggerableNs = 0;
            // candidateNs covers each triggerable-loop iteration (Lua call included);
            // recordPassNs is the record pass of the scan. Ownerless: non-global
            // definitions no seat currently holds.
            quint64 candidateNs = 0, recordPassNs = 0, globalCandidates = 0;
            quint64 ownerlessCandidates = 0, ownerlessHits = 0;
            quint64 nativeTriggerSkips = 0, emptyTriggerSkips = 0, emptyRecordSkips = 0;
        };
        QHash<int, EventProfile> events;
        struct SkillProfile {
            quint64 calls = 0, hits = 0, ns = 0, cCalls = 0, global = 0;
            quint64 nativeSkips = 0;
        };
        QHash<QString, SkillProfile> skills;
        QList<quint64> childNsStack;
    };

    struct TriggerSkillTraits {
        TriggerSkill *definition = nullptr;
        TriggerSkillV2 *v2 = nullptr;
        int registration = -1;
        bool equipOrRule = false;
        bool gameRule = false;
        bool storedPriority = false;
        const LuaTriggerSkillV2 *luaTrigger = nullptr;
        const LuaEquipSkillV2 *luaEquip = nullptr;
        std::shared_ptr<const V2TriggerAdmission> admission;
    };
    using TriggerTable = QList<const TriggerSkillTraits *>;

    // A native turn/phase driver runs on a fresh budget outside any cascade;
    // the enclosing budget, generation and cascade id are restored afterwards.
    class DriverBudgetScope {
    public:
        explicit DriverBudgetScope(RoomThread &thread)
            : m_thread(thread), m_budget(thread.m_dispatchBudget),
              m_generation(thread.m_budgetGeneration), m_id(thread.m_cascadeId) {
            ++m_thread.m_budgetGeneration;
            m_thread.m_cascadeId = 0;
            m_thread.m_dispatchBudget = TriggerDispatchBudget(m_budget.limits());
        }
        ~DriverBudgetScope() {
            m_thread.m_dispatchBudget = m_budget;
            m_thread.m_budgetGeneration = m_generation;
            m_thread.m_cascadeId = m_id;
        }
        DriverBudgetScope(const DriverBudgetScope &) = delete;
        DriverBudgetScope &operator=(const DriverBudgetScope &) = delete;
    private:
        RoomThread &m_thread;
        TriggerDispatchBudget m_budget;
        quint64 m_generation;
        quint64 m_id;
    };

    void _handleTurnBroken3v3(QList<ServerPlayer *> &first, QList<ServerPlayer *> &second, GameRule *game_rule);
    void _handleTurnBrokenHulaoPass(ServerPlayer *shenlvbu, QList<ServerPlayer *> league, GameRule *game_rule, int stage);
    void _handleTurnBrokenNormal(GameRule *game_rule);
    friend class CardMovementService;
    friend class GameRule;
    // Seat bonuses are independent of authored priorities. Separate the
    // outer move and each observer stage so nested sorts cannot evict them.
    struct SeatBonus {
        double weight = 0;
        bool noOwners = false;
    };
    struct SeatWeightRow {
        QPointer<Room> room;
        quint64 generation = 0, revision = 0, definitions = 0;
        QList<ServerPlayer *> seats;
        TriggerTable skills;
        QList<SeatBonus> bonuses;
    };
    // Broadcast reuse is limited to this delivery series. Registration
    // metadata belongs to the room and does not authorize shared charges.
    struct SeatScan {
        quint64 revision = 0;
        int lastDelivery = 0;
        // A reusable registration table need not change dispatch accounting.
        bool sharedCharge = false;
        qsizetype tableSize = 0;
        mutable SeatWeightRow weights;
        // Negative ownership facts for this roster only. SourceAttached
        // lifecycle state is mutable even at a fixed skill generation.
        mutable quint64 checkedGeneration = 0;
        mutable QList<ServerPlayer *> checkedSeats;
        mutable QHash<QString, QString> unattachedNotifyKeys;
    };
    struct SeatBroadcast {
        SeatBroadcast(RoomThread *thread, TriggerEvent event, qsizetype count);
        bool notify(ServerPlayer *target, QVariant &data, bool mayReuse = true);
        bool notifyStage(TriggerEvent stage, const TriggerSkillV2 *definition, ServerPlayer *owner, QVariant &data);

    private:
        friend class RoomThread;
        // Only the absence of a card kind is reusable. Never cache its owner,
        // destination, the set of triggerable skills or a player's choice.
        struct MoveMiss {
            QList<int> cards;
            QList<Player::Place> origins;
            Player::Place from;
            QByteArray kind;
            quint64 revision;
        };
        std::optional<MoveMiss> moveMiss;
        bool deliver(SeatScan &scan, TriggerEvent stage, ServerPlayer *target, QVariant &data, bool mayReuse);
        RoomThread *thread;
        TriggerEvent event;
        quint64 cascade = 0;
        int depth = 0, count = 0, delivery = 0;
        SeatScan primary;
        QHash<const TriggerSkillV2 *, SeatScan> invoking, finished;
    };
    SeatBroadcast *m_seatBroadcast = nullptr;
    void broadcastTargetConfirmed(Room *room, QVariant &data);
    bool triggerInternal(TriggerEvent event, Room *room, ServerPlayer *target, QVariant &data,
                         const SeatScan *scan);
    bool dispatchTrigger(TriggerEvent triggerEvent, Room *room, ServerPlayer *target, QVariant &data,
                         const SeatScan *scan = nullptr);
    void reclaimCompletedTurn();
    // ResolutionHistory facts around one dispatch; the turn guard stays in trigger().
    qint64 recordTriggerHistoryBefore(TriggerEvent triggerEvent, Room *room, ServerPlayer *target,
                                      const QVariant &data);
    QVariantMap turnHistoryData(TriggerEvent triggerEvent, Room *room, ServerPlayer *target) const;
    void recordTriggerHistoryAfter(Room *room, qint64 targetUseEventId, const QVariant &data);
    struct V2Selection;
    enum class V2Pass { Ordinary, Group };
    struct DispatchFrame;
    QList<std::shared_ptr<DispatchFrame>> m_dispatchFrames;
    qsizetype m_activeDispatchFrames = 0;
    bool triggerV2Skills(TriggerEvent triggerEvent, Room *room, ServerPlayer *target, QVariant &data,
                         V2Selection &selection, V2Pass pass,
                         const QList<SkillInstanceRef> *allowedSources = nullptr,
                         bool repeatedDealSeat = false, bool scanPrecharged = false);
    void sortTriggerSkills(TriggerEvent triggerEvent, Room *room, bool includeLose,
                           const SeatScan *scan = nullptr);
    void refreshDistanceCacheIfDirty(Room *room);
    void flushOutermostDeferredWork(Room *room);
    void emitPerfTrace() const;
    void profileOpeningHistory(const char *stage) const;
    void checkTriggerDispatchAbort() const { checkCascadeCancellation(); }
    void beginTriggerDispatch(TriggerEvent event, ServerPlayer *target, bool countEvent = true);
    void triggerDispatchStep(TriggerEvent event, ServerPlayer *target, const QString &skill = QString());
    [[noreturn]] void abortTriggerDispatch(TriggerEvent event, ServerPlayer *target, const QString &skill);
    template<typename Callback>
    bool invokeAuthorCallback(const Callback &callback, bool nativeBoundary = false);
    bool suppressOptionalDispatch() const;
    void noteDyingNativeRule(TriggerEvent event, ServerPlayer *target, QVariant &data);
    bool isCallbackQuarantined(const void *definition, TriggerEvent event, ServerPlayer *target,
                               const QString &site, const SkillContext *context) const;
    bool enterCallbackOrigin(const void *definition, TriggerEvent event, ServerPlayer *target,
                             const QString &site, const SkillContext *context = nullptr);
    bool chargeSettlementWork(bool event, TriggerEvent triggerEvent, ServerPlayer *target);
    void leaveTriggerDispatch(quint64 generation);
    const QByteArray &distancePropertyName(const ServerPlayer *player);

    Room *room;
    std::unique_ptr<GameState::ProviderRegistry> m_managedRegistry;
    bool m_managedBoundary = false;
    bool m_managedRestorePending = false;
    GameTimeline::AnchorKind m_managedRestoreKind = GameTimeline::AnchorKind::PlayerTurn;
    QString m_managedRestoreAnchor;
    quint64 m_managedTurnSerial = 0;
    QString m_managedFailure;
    QString m_managedGameProvider;
    QString m_managedAiProvider;
    TimelineCommitObserver m_timelineCommitObserver;
    TriggerDispatchBudget m_dispatchBudget;
    quint64 m_budgetGeneration = 1;
    quint64 m_nextCascadeId = 0;
    quint64 m_cascadeId = 0;
    quint64 m_operationParentId = 0;
    bool m_operationRootActive = false;
    unsigned m_joinOnlyDepth = 0;
    unsigned m_authorCallbackDepth = 0;
    QSet<int> m_discardOptionalFrames;
    unsigned m_nativeCommitDepth = 0;
    unsigned m_nativeDeathCommitDepth = 0;
    QList<unsigned> m_commitAuthorDepths;
    unsigned m_mandatoryCleanupDepth = 0;
    bool m_dispatchAbortReported = false;
    // A scoped identity for native seat broadcasts inside the opening move batch.
    quint64 m_openingMoveCascade = 0;
    // Optional sampling for a single opening batch. Only definition names and
    // aggregate timings leave the server, no players, targets or card data.
    struct MoveSample {
        QHash<const TriggerSkill *, qint64> records, candidates, selected;
        qint64 sortNs = 0, syncNs = 0, v2Ns = 0, mainNs = 0, eventNs = 0, filterNs = 0;
        qint64 recipientNs = 0, observerNs = 0, recipientCalls = 0, observerCalls = 0;
        int depth = 0;
    };
    MoveSample *m_moveSample = nullptr;
    MoveSample *m_openingBatch = nullptr;
    bool m_sampleOpening = false;
    bool m_profileOpeningHistory = false;
    bool m_firstTurnProfiled = false;
    quint64 m_openingSteps[NumOfEvents] = {};
    struct DispatchBreadcrumb {
        int event;
        QString player;
        int phase;
        QString skill;
    };
    struct DispatchTrail {
        static constexpr qsizetype Capacity = 32;
        QList<DispatchBreadcrumb> entries;
        qsizetype first = 0;
        void clear() { entries.clear(); first = 0; }
        void append(DispatchBreadcrumb entry) {
            if (entries.size() < Capacity) {
                entries.append(std::move(entry));
                return;
            }
            entries[first] = std::move(entry);
            first = (first + 1) % Capacity;
        }
        const DispatchBreadcrumb &at(qsizetype i) const { return entries.at((first + i) % Capacity); }
    };
    DispatchTrail m_dispatchRecent;
    struct DyingRuleFrame {
        TriggerEvent event;
        ServerPlayer *target;
        QVariant *data;
        bool *entered;
    };
    QList<DyingRuleFrame> m_dyingRuleFrames;
    // A callback may change its context, rename its owner or enter a dying
    // continuation. Freeze values on entry, encode only for cancellation.
    struct CallbackOrigin {
        struct Source {
            explicit Source(const SkillContext &context);
            QString encode() const;
            SkillInstanceRef sourceRef, activationRef;
            PhysicalEquipSource equipment;
            QString owner;
            int instance;
        };
        CallbackOrigin(const void *skill, TriggerEvent stage, ServerPlayer *player,
                       const QString &siteName, const SkillContext *context);
        const void *definition;
        TriggerEvent event;
        ServerPlayer *target;
        QString site;
        std::optional<Source> source;
        QString key() const;
    };
    QList<CallbackOrigin> m_callbackOrigins;
    QHash<quint64, QSet<QString>> m_cancelledCallbackOrigins;
    quint64 m_settlementOwner = 0;
    struct SettlementEpoch {
        quint64 events = 0, steps = 0;
        bool exhausted = false;
    };
    TriggerDispatchBudget::Limits m_settlementLimits;
    QHash<quint64, SettlementEpoch> m_settlementEpochs;
    using DeferredEntries = QHash<ServerPlayer *, QSet<QString>>;
    QHash<quint64, DeferredEntries> m_deferredAnytime;
    QHash<quint64, DeferredEntries> m_deferredReveals;
    bool m_playerUiStateDirty = false;
    bool m_preparingPlayerUiState = false;
    bool m_flushingPlayerUiState = false;
    QSet<ServerPlayer *> m_pendingPlayerUiState;
    std::atomic_bool m_skillDescriptionsDirty{true};
    bool m_refreshingSkillDescriptions = false;
    bool m_distanceCacheDirty = false;
    QList<ServerPlayer *> m_robotOnlyRoster;
    quint64 m_robotOnlyGeneration = 0;
    bool m_perfTraceEnabled;
    // sortTriggerSkills seat-weighting memo of hasSkill(name, false), valid
    // while the room, its skill-set generation and its state revision match.
    QPointer<Room> m_sortMemoRoom;
    quint64 m_sortMemoGeneration = 0;
    quint64 m_sortMemoRevision = 0;
    QHash<QPair<ServerPlayer *, QString>, bool> m_sortHasSkillMemo;
    QList<ServerPlayer *> m_sortWeightSeats;
    QHash<QString, SeatBonus> m_sortWeights;
    int m_profileRoomId;
    QString m_profileMode;
    TriggerDispatchProfile m_triggerDispatchProfile;
    QHash<const ServerPlayer *, QByteArray> m_distancePropertyNames;
    QHash<const ServerPlayer *, QHash<const ServerPlayer *, int>> m_lastBroadcastDistances;
    qint64 m_interruptedTurnEventId = 0;
    qint64 m_interruptedPhaseEventId = 0;
    QString order;

    // Registration is append-only. Node addresses survive unordered_map
    // rehashes, including registrations inside priority and record callbacks.
    std::unordered_map<const TriggerSkill *, TriggerSkillTraits> m_triggerSkillTraits;
    int m_nextTriggerRegistration = 0;
    TriggerTable skill_table[NumOfEvents];
    quint64 m_triggerTableRevision[NumOfEvents] = {};
    TriggerTable v2_skill_table[NumOfEvents];
    QHash<QString, QVariantMap> m_legacyHistoryTemplates;

    QList<EventTriplet> event_stack;
};

#endif
