#ifndef QSAN_AI_RUNTIME_H
#define QSAN_AI_RUNTIME_H

#include "ai.h"
#include "game-rng.h"
#include "lua-runtime.h"

#include <QHash>
#include <QElapsedTimer>

#include <optional>

class Room;
class AiDecisionCoordinator;
class RoomManagedState;
struct lua_Debug;

// Request identity is copied so return-value moves cannot erase diagnostic labels.
// QSAN_AI_DIAGNOSTICS=1 logs begin/end; otherwise only phases >= 1 second log.
class AiDecisionPhase
{
public:
    AiDecisionPhase(const AIRequest &request, const char *phase, int budgetScale = 1);
    ~AiDecisionPhase();

private:
    QString m_label;
    QElapsedTimer m_timer;
    bool m_enabled;
};

enum AiRoute {
    AiRouteLegacyDirect,
    AiRouteLegacyAdapted,
    AiRouteIsolated
};

class AiRouteRegistry
{
public:
    AiRouteRegistry();

    bool setDecisionRoute(AIRequest::DecisionKind kind, AiRoute route);
    bool setCallbackRoute(const QString &callbackName, const QString &skillName, AiRoute route);
    AiRoute routeFor(AIRequest::DecisionKind kind, const QString &callbackName = QString(),
                     const QString &skillName = QString()) const;
    void freeze() { m_frozen = true; }
    bool isFrozen() const { return m_frozen; }
    bool hasLegacyRoutes() const;

private:
    static QString callbackKey(const QString &callbackName, const QString &skillName);

    bool m_frozen;
    QHash<int, AiRoute> m_decisionRoutes;
    QHash<QString, AiRoute> m_callbackRoutes;
};

class AiLuaRuntime
{
public:
    explicit AiLuaRuntime(Room *room);
    ~AiLuaRuntime();

    bool initialize(QString *error = nullptr);
    static bool requiresLegacyRuntime();
    static void pushWorldView(lua_State *state, const AIWorldView &world);
    static void evaluateModePolicy(LuaRuntime &runtime, AIWorldView &world, bool viewerOnly,
                                   const AiDecisionCoordinator *projectionSource,
                                   const AiDecisionCoordinator *ownerRuleSource,
                                   const AiDecisionCoordinator *eventSource = nullptr);
    void shutdown();
    void seed(quint64 seed);

    // AI decisions use an RNG independent from the gameplay/runtime RNG.  The
    // state is deliberately exposed as the stable GameRng::State DTO so a
    // takeover snapshot can resume AI random choices without restoring the
    // SmartAI Lua heap (the historical AI mind is intentionally fresh).
    GameRng::State exportRngState() const;
    GameRng::State rngState() const { return exportRngState(); }
    bool restoreRngState(const GameRng::State &state, QString *error = nullptr);
    bool restore(const GameRng::State &state, QString *error = nullptr)
    {
        return restoreRngState(state, error);
    }

    LuaRuntime &lua() { return m_lua; }
    const LuaRuntime &lua() const { return m_lua; }
    AiRouteRegistry &routes() { return m_routes; }
    const AiRouteRegistry &routes() const { return m_routes; }
    // budgetScale multiplies the room-scaled budget for one fault-containment retry.
    AIResult decideIsolated(const AIRequest &request, const AiDecisionCoordinator *projectionSource,
                            int budgetScale = 1, const AiDecisionCoordinator *ownerRuleSource = nullptr);
    bool processEvent(const AIWorldView &world, const AIEventView &event,
                      LuaRuntime &modeRuntime, QString *error = nullptr,
                      const AiDecisionCoordinator *eventSource = nullptr);
    // Immutable printed-deck composition, cached per Room rather than in AI
    // belief memory. It contains no draw order or concealed card locations.
    QJsonObject publicCardCounts();
    void commitOriginalSDChoices(const AIRequest &request, const AIResult &result,
                                 const CardUseStruct &use);
    void observeOriginalSDUse(int triggerEvent, const CardUseStruct &use);

private:
    friend class RoomManagedState;

    // Called only by RoomManagedState after the AI VM is quiescent and a
    // detached RNG candidate has been fully prepared. Keeps m_rng's address
    // stable and performs no allocation or Lua calls.
    void commitPreparedRng(GameRng &prepared) noexcept;

    class ExecutionBinding
    {
    public:
        explicit ExecutionBinding(AiLuaRuntime &runtime);
        ~ExecutionBinding();

    private:
        AiLuaRuntime *m_previous;
    };

    static int luaRandom(lua_State *state);
    static int luaRandomSeed(lua_State *state);
    static int luaTraceback(lua_State *state);
    static int luaAiDataRead(lua_State *state);
    static int luaAiDataWrite(lua_State *state);
    static int luaOriginalSDChoice(lua_State *state);
    static int luaEvaluateCard(lua_State *state);
    static int luaResolveConversionTargets(lua_State *state);
    static int luaMakeFacadeIndex(lua_State *state);
    static int luaFacadeIndex(lua_State *state);
    static int luaWithOwnerRange(lua_State *state);
    static int luaEvaluateOwnerRangeCard(lua_State *state);
    bool consumeCardEvaluationQuery(const AIRequest &request);
    static void luaInstructionHook(lua_State *state, lua_Debug *debug);
    static AiLuaRuntime *fromUpvalue(lua_State *state);
    static AiLuaRuntime *current();

    bool installSandbox(QString *error);
    bool loadScriptWithBudget(const QString &path, qint64 instructionBudget, QString *error);
    bool loadIsolatedScript(const QString &fileName, QString *error);
    QStringList declaredCoreScripts(QString *error);
    void loadPackageScripts();
    bool loadConfiguredScripts(QString *error);
    void loadConfiguredRoutes();
    void pushRequest(lua_State *state, const AIRequest &request) const;
    bool parseResult(lua_State *state, AIResult &result) const;
    qint64 scaledInstructionBudget() const;

    Room *m_room;
    LuaRuntime m_lua;
    GameRng m_rng;
    AiRouteRegistry m_routes;
    qint64 m_instructionBudget;
    qint64 m_initializationInstructionBudget;
    qint64 m_instructionsRemaining;
    bool m_instructionLimitExceeded;
    // Optional bounded instruction samples; never capture locals or arguments.
    bool m_instructionProfiling = false;
    int m_instructionProfileTicks = 0;
    qint64 m_instructionProfileSamples = 0;
    QHash<QString, QPair<qint64, qint64>> m_instructionProfile; // self, inclusive
    int m_publicCardCount = -1;
    QJsonObject m_publicCardCounts;
    // A separate bounded read-only enumeration allowance; failed queries count
    // too, and a retry of the same decision cannot replenish it.
    quint64 m_cardEvaluationDecision = 0;
    int m_cardEvaluationCalls = 0;
    int m_cardEvaluationBudget = 0;
    // Native projections are shared by every view and retry of this request.
    quint64 m_conversionTargetDecision = 0;
    int m_conversionTargetBudget = 0;
    QHash<int, std::optional<AICardCandidateView>> m_conversionTargets;

    struct OriginalSDScope {
        quint64 decision = 0;
        QString viewer, reason;
        bool dummy = true;
        int physicalId = -1;
        int conversionId = -1;
        QHash<QString, QPair<QString, QList<int>>> domains;
        QHash<QString, QPair<QString, int>> handles;
    };
    struct OriginalSDSelection {
        quint64 decision = 0;
        QString viewer, target, reason, turn;
        int physicalId = -1;
        int conversionId = -1;
        int selectedId = -1;
        qint64 useEvent = 0;
        QVariantMap acceptedSource;
    };
    QHash<QString, OriginalSDScope> m_originalSDScopes;
    QList<OriginalSDSelection> m_originalSDSelections;
};

#endif
