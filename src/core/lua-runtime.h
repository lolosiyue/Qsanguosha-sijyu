#ifndef QSAN_LUA_RUNTIME_H
#define QSAN_LUA_RUNTIME_H

#include "card-lifetime-manager.h"

#include <QHash>
#include <QMutex>
#include <QString>
#include <QThread>
#include <QVariant>

#include <atomic>
#include <cstddef>

struct lua_State;

class LuaRuntime
{
public:
    enum Kind { Bootstrap, Game, Client, Auxiliary };
    enum class Lifecycle : quint8 { Running, Closing, Closed };

    explicit LuaRuntime(Kind kind);
    ~LuaRuntime();

    LuaRuntime(const LuaRuntime &) = delete;
    LuaRuntime &operator=(const LuaRuntime &) = delete;

    bool initialize(QString *error = nullptr);
    void setSeed(quint64 seed);
    void setMemoryLimits(size_t softLimit, size_t hardLimit);
    void configureAuthorMemoryBudget();
    void beginAuthorMemoryBudget();
    void endAuthorMemoryBudget();
    bool authorMemoryBudgetExceeded() const { return m_memory.authorLimitExceeded; }
    bool addPackagePath(const QString &pattern, QString *error = nullptr);
    bool loadScript(const QString &path, QString *error = nullptr);
    // Takeover state is an explicit, versioned provider contract.  The Lua VM
    // itself is deliberately never serialized.
    bool exportTakeoverState(QVariantMap &state, QString *error = nullptr);
    bool restoreTakeoverState(const QVariantMap &state, QString *error = nullptr);
    void shutdown();

    void setLifetimeDomain(const void *domain) { m_lifetimeDomain = domain; }
    const void *lifetimeDomain() const { return m_lifetimeDomain ? m_lifetimeDomain : this; }

    lua_State *state() const;
    lua_State *rawState() const { return m_state; }
    quint64 generation() const { return m_generation; }
    Kind kind() const { return m_kind; }
    size_t memoryBytes() const { return m_memory.current; }
    size_t peakMemoryBytes() const { return m_memory.peak; }
    bool exceedsSoftMemoryLimit() const {
        return m_memory.softLimit > 0 && m_memory.current > m_memory.softLimit;
    }

    bool isCurrentThreadOwner() const;
    int invocationDepth() const { return m_invocationDepth.load(std::memory_order_acquire); }
    Lifecycle lifecycle() const { return m_lifecycle.load(std::memory_order_acquire); }
    bool isClosing() const { return lifecycle() == Lifecycle::Closing; }
    bool isClosed() const { return lifecycle() == Lifecycle::Closed; }

    static LuaRuntime *fromState(lua_State *state);
    static LuaRuntime *current();
    static lua_State *currentState();
    static int protectedCall(lua_State *state, int argumentCount,
                             int resultCount, int errorFunction);
    // Profiling only: C++ -> Lua protected calls made on the calling thread.
    static quint64 protectedCallCount();
    // Profiling only: time (ns) spent inside outermost protected calls, and the
    // current nesting depth, for the calling thread.
    static quint64 protectedCallOuterNs();
    static int protectedCallDepth();
    static bool setProtectedCallTiming(bool enabled);
    static void setCurrentForThread(LuaRuntime *runtime);

    class Binding
    {
    public:
        explicit Binding(LuaRuntime &runtime, bool adoptOwner = true);
        ~Binding();

        Binding(const Binding &) = delete;
        Binding &operator=(const Binding &) = delete;

    private:
        LuaRuntime *m_runtime;
        LuaRuntime *m_previous;
        CardLifetimeRuntimeContext m_previousContext;
    };

    class LuaInvocationScope
    {
    public:
        explicit LuaInvocationScope(LuaRuntime &runtime);
        ~LuaInvocationScope();
        LuaInvocationScope(const LuaInvocationScope &) = delete;
        LuaInvocationScope &operator=(const LuaInvocationScope &) = delete;
    private:
        LuaRuntime *m_runtime;
    };

private:
    struct MemoryState {
        size_t current = 0;
        size_t peak = 0;
        size_t softLimit = 0;
        size_t hardLimit = 0;
        size_t authorLimit = 0;
        bool authorLimitExceeded = false;
    };

    static QMutex &registryMutex();
    static void *memoryAllocator(void *userData, void *pointer,
                                 size_t oldSize, size_t newSize);
    static int luaRegisterTakeoverStateProvider(lua_State *state);

    struct TakeoverStateProvider {
        int version = 0;
        int exportRef = -2; // LUA_NOREF; keep the public header Lua-independent.
        int restoreRef = -2;
    };

    bool registerTakeoverStateProvider(const QString &name, int version,
                                       int exportRef, int restoreRef,
                                       QString *error = nullptr);
    void clearTakeoverStateProviders();

    void adoptCurrentThread();
    bool beginInvocation();
    void endInvocation();

    Kind m_kind;
    lua_State *m_state;
    quint64 m_generation;
    quint64 m_seed;
    bool m_hasSeed;
    QThread *m_owner;
    QRecursiveMutex m_executionMutex;
    std::atomic<int> m_invocationDepth{0};
    CardLifetimeManager *m_luaPinManager = nullptr;
    std::atomic<Lifecycle> m_lifecycle{Lifecycle::Running};
    MemoryState m_memory;
    const void *m_lifetimeDomain = nullptr;
    QHash<QString, TakeoverStateProvider> m_takeoverStateProviders;
};

class LuaCallbackRef
{
public:
    LuaCallbackRef();
    LuaCallbackRef(int nullValue);
    LuaCallbackRef(lua_State *state, int registryRef);

    LuaCallbackRef &operator=(int nullValue);

    bool isValid() const;
    explicit operator bool() const { return isValid(); }
    bool operator==(int nullValue) const;
    bool operator!=(int nullValue) const { return !(*this == nullValue); }

    bool push(lua_State *target) const;
    lua_State *state() const;
    int registryRef() const { return m_registryRef; }
    const QString &authorEntryId() const { return m_authorEntryId; }
    quint64 generation() const { return m_generation; }

private:
    lua_State *m_state;
    quint64 m_generation;
    int m_registryRef;
    QString m_authorEntryId;
};

typedef LuaCallbackRef LuaFunction;

#endif
