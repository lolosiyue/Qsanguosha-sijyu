#include "author-lua-sandbox.h"

#include "author-session.h"
#include "author-skill-faults.h"
#include "card.h"
#include "engine.h"
#include "general.h"
#include "lua-runtime.h"
#include "lua-wrapper.h"
#include "package.h"

#include <QPointer>
#include <QScopeGuard>
#include <QSet>

#include "lua.hpp"

namespace {
constexpr int HookInterval = 1000;
constexpr int InstructionLimit = 2000000;
constexpr int NativeObjectLimit = 4096;
constexpr char NativeStagePackage[] = "_qsan_stage_author_package";

struct Execution;
thread_local Execution *execution = nullptr;

struct Execution {
    lua_State *state;
    const QString &entryId;
    Execution *previous;
    Execution *budget;
    LuaRuntime *runtime = nullptr;
    lua_Hook previousHook = nullptr;
    int previousMask = 0;
    int previousCount = 0;
    int remaining = InstructionLimit;
    int createdObjects = 0;
    const char *limitError = nullptr;
    // The pending constructor result expires with this execution frame.
    const void *pendingDefinition = nullptr;

    Execution(lua_State *state, const QString &entryId);
    ~Execution();
};

Execution *executionFor(lua_State *state)
{
    for (Execution *frame = execution; frame; frame = frame->previous)
        if (frame->state == state)
            return frame;
    return nullptr;
}

void countInstructions(lua_State *state, lua_Debug *)
{
    Execution *budget = executionFor(state)->budget;
    budget->remaining -= HookInterval;
    if (budget->remaining <= 0 || budget->limitError) {
        if (!budget->limitError)
            budget->limitError = "Author Lua instruction budget exceeded";
        lua_sethook(state, countInstructions, LUA_MASKCOUNT, 1);
        luaL_error(state, "%s", budget->limitError);
    }
}

Execution::Execution(lua_State *state, const QString &entryId)
    : state(state), entryId(entryId), previous(execution), budget(this)
{
    if (Execution *parent = executionFor(state)) {
        budget = parent->budget;
    } else {
        runtime = LuaRuntime::fromState(state);
        if (runtime)
            runtime->beginAuthorMemoryBudget();
        previousHook = lua_gethook(state);
        previousMask = lua_gethookmask(state);
        previousCount = lua_gethookcount(state);
        lua_sethook(state, countInstructions, LUA_MASKCOUNT, HookInterval);
    }
    execution = this;
}

Execution::~Execution()
{
    execution = previous;
    if (budget == this) {
        lua_sethook(state, previousHook, previousMask, previousCount);
        if (runtime) {
            const bool reclaim = runtime->authorMemoryBudgetExceeded();
            runtime->endAuthorMemoryBudget();
            if (reclaim)
                lua_gc(state, LUA_GCCOLLECT, 0);
        }
    }
}

struct LoadStage {
    lua_State *state;
    const AuthorSession::Entry &entry;
    QList<QPointer<Package>> packages;
    QList<QPointer<Skill>> looseSkills;
    QList<QPointer<LuaSkillCard>> skillCards;
    QList<QPair<QString, QString>> translations;
    QList<int> callbackRefs;
    int objectCount = 0;
    QString failure;
};
thread_local LoadStage *stage = nullptr;

// Bootstrap publishes these before MainWindow can start any Room worker.
struct LoadResult {
    bool loaded = false;
    QStringList definitions;
};
QVector<LoadResult> bootstrapResults;

int traceback(lua_State *state)
{
    const char *message = lua_tostring(state, 1);
    luaL_traceback(state, state, message ? message : "Lua raised a non-string error", 1);
    return 1;
}

int authorGetMetatable(lua_State *state)
{
    luaL_checktype(state, 1, LUA_TTABLE);
    if (!lua_getmetatable(state, 1)) {
        lua_pushnil(state);
    } else {
        lua_pushliteral(state, "__metatable");
        lua_rawget(state, -2);
        if (lua_isnil(state, -1))
            lua_pop(state, 1);
    }
    return 1;
}

int authorSetMetatable(lua_State *state)
{
    luaL_checktype(state, 1, LUA_TTABLE);
    luaL_argcheck(state, lua_isnil(state, 2) || lua_istable(state, 2), 2, "table or nil expected");
    if (lua_getmetatable(state, 1)) {
        lua_pushliteral(state, "__metatable");
        lua_rawget(state, -2);
        if (!lua_isnil(state, -1))
            return luaL_error(state, "cannot change a protected metatable");
        lua_pop(state, 2);
    }
    if (lua_istable(state, 2)) {
        lua_pushliteral(state, "__gc");
        lua_rawget(state, 2);
        if (!lua_isnil(state, -1))
            return luaL_error(state, "author tables cannot register finalizers");
        lua_pop(state, 1);
    }
    lua_settop(state, 2);
    lua_setmetatable(state, 1);
    return 1;
}

int authorModule(lua_State *state)
{
    size_t length = 0;
    const char *name = luaL_checklstring(state, 1, &length);
    size_t prefix = length;
    while (prefix && name[prefix - 1] != '.')
        --prefix;
    const int environment = lua_upvalueindex(1);
    lua_pushliteral(state, "_NAME");
    lua_pushvalue(state, 1);
    lua_rawset(state, environment);
    lua_pushliteral(state, "_PACKAGE");
    lua_pushlstring(state, name, prefix);
    lua_rawset(state, environment);
    lua_pushliteral(state, "_M");
    lua_pushvalue(state, environment);
    lua_rawset(state, environment);
    return 0;
}

bool publicLuaKey(const char *key)
{
    return key && *key != '.' && !(key[0] == '_' && key[1] == '_');
}

int classLookup(lua_State *state)
{
    const char *key = lua_tostring(state, 2);
    if (!publicLuaKey(key))
        return 0;
    lua_pushvalue(state, 2);
    lua_gettable(state, lua_upvalueindex(1));
    // Do not publish nested native class tables or shared userdata.
    return lua_isfunction(state, -1) || lua_type(state, -1) == LUA_TNUMBER
        || lua_type(state, -1) == LUA_TSTRING || lua_isboolean(state, -1) ? 1 : 0;
}

void pushClassProxy(lua_State *state, int original)
{
    original = lua_absindex(state, original);
    lua_newtable(state);
    lua_newtable(state);
    lua_pushboolean(state, false);
    lua_setfield(state, -2, "__metatable");
    lua_pushvalue(state, original);
    lua_pushcclosure(state, classLookup, 1);
    lua_setfield(state, -2, "__index");
    if (lua_getmetatable(state, original)) {
        lua_pushliteral(state, "__call");
        lua_rawget(state, -2);
        if (lua_iscfunction(state, -1))
            lua_setfield(state, -3, "__call");
        else
            lua_pop(state, 1);
        lua_pop(state, 1);
    }
    lua_setmetatable(state, -2);
}

int sgsLookup(lua_State *state)
{
    const char *key = lua_tostring(state, 2);
    if (!key || qstrcmp(key, "Self") != 0)
        return 0;
    lua_getfield(state, lua_upvalueindex(1), "Self");
    return 1;
}

void pushSgs(lua_State *state)
{
    const int source = lua_gettop(state);
    lua_newtable(state);
    const int proxy = lua_gettop(state);
    lua_pushnil(state);
    while (lua_next(state, source)) {
        const char *key = lua_type(state, -2) == LUA_TSTRING ? lua_tostring(state, -2) : nullptr;
        const int type = lua_type(state, -1);
        if (publicLuaKey(key) && (type == LUA_TNUMBER || type == LUA_TBOOLEAN || type == LUA_TSTRING)) {
            lua_pushvalue(state, -2);
            lua_pushvalue(state, -2);
            lua_rawset(state, proxy);
        }
        lua_pop(state, 1);
    }
    static const char *const functions[] = {
        "CreateTriggerSkill", "CreateTriggerSkillV2", "CreateRuleSkillV2", "CreateEquipSkillV2",
        "CreateViewAsSkillV2", "CreateProhibitSkill", "CreateProhibitSkillV2", "CreateProhibitPindianSkill",
        "CreateFilterSkill", "CreateDistanceSkill", "CreateDistanceSkillV2", "CreateMaxCardsSkill",
        "CreateMaxCardsSkillV2", "CreateTargetModSkill", "CreateTargetModSkillV2", "CreateInvaliditySkill",
        "CreateAttackRangeSkill", "CreateAttackRangeSkillV2", "CreateViewAsEquipSkill", "CreateCardLimitSkill",
        "CreateDetachEffectSkill", "CreateMasochismSkill", "CreatePhaseChangeSkill", "CreateDrawCardsSkill",
        "CreateGameStartSkill", "CreateRetrialSkill", "CreatePreSelectionMetaSkill", "CreateAnytimeSkill",
        "CreateBattleArraySkill", "CreateSkillCard", "CreateBasicCard", "CreateTrickCard", "CreateViewAsSkill",
        "CreateOneCardViewAsSkill", "CreateZeroCardViewAsSkill", "CreateEquipCard", "CreateWeapon",
        "CreateArmor", "CreateOffensiveHorse", "CreateDefensiveHorse", "CreateTreasure",
        "LoadTranslationTable", "AddTranslationEntry", "Print", "qlist", "list", "QList2Table", "reverse"
    };
    for (const char *key : functions) {
        lua_getfield(state, source, key);
        lua_setfield(state, proxy, key);
    }
    static const char *const classes[] = {
        "Package", "General", "SkillList", "IntList", "QStringList", "SPlayerList", "PlayerList",
        "CardList", "QVariant", "QVariantList", "QVariantMap", "QVariantList2IntList", "DummyCard",
        "LogMessage", "LogMessageList", "DamageStruct", "RecoverStruct", "CardUseStruct", "CardEffectStruct",
        "CardResponseStruct", "CardsMoveStruct", "CardMoveReason", "JudgeStruct", "PindianStruct",
        "DeathStruct", "DyingStruct", "PhaseChangeStruct", "SkillInstanceRef", "CorrectSkillResult"
    };
    for (const char *key : classes) {
        lua_getfield(state, source, key);
        if (lua_istable(state, -1))
            pushClassProxy(state, -1);
        else
            lua_pushvalue(state, -1);
        lua_setfield(state, proxy, key);
        lua_pop(state, 1);
    }
    lua_getfield(state, source, "Sanguosha");
    lua_setfield(state, proxy, "Sanguosha");
    lua_newtable(state);
    lua_pushboolean(state, false);
    lua_setfield(state, -2, "__metatable");
    lua_pushvalue(state, source);
    lua_pushcclosure(state, sgsLookup, 1);
    lua_setfield(state, -2, "__index");
    lua_setmetatable(state, proxy);
}

void pushEnvironment(lua_State *state)
{
    lua_newtable(state);
    const int environment = lua_gettop(state);
    static const char *const functions[] = {
        "pairs", "ipairs", "next", "select", "tonumber", "tostring", "type", "pcall", "xpcall",
        "error", "assert", "rawget", "rawset", "rawequal", "rawlen", "print"
    };
    for (const char *key : functions) {
        lua_getglobal(state, key);
        lua_setfield(state, environment, key);
    }
    static const char *const libraries[] = {"math", "string", "table", "utf8"};
    for (const char *library : libraries) {
        lua_getglobal(state, library);
        if (lua_istable(state, -1)) {
            const int source = lua_gettop(state);
            lua_newtable(state);
            lua_pushnil(state);
            while (lua_next(state, source)) {
                const int type = lua_type(state, -1);
                const char *key = lua_type(state, -2) == LUA_TSTRING ? lua_tostring(state, -2) : nullptr;
                if (publicLuaKey(key) && qstrcmp(key, "dump") != 0 && qstrcmp(key, "randomseed") != 0
                    && (type == LUA_TSTRING || type == LUA_TNUMBER || type == LUA_TFUNCTION)) {
                    lua_pushvalue(state, -2);
                    lua_pushvalue(state, -2);
                    lua_rawset(state, -5);
                }
                lua_pop(state, 1);
            }
            if (qstrcmp(library, "table") == 0) {
                lua_getfield(state, -1, "unpack");
                lua_setfield(state, environment, "unpack");
            }
            lua_setfield(state, environment, library);
        }
        lua_pop(state, 1);
    }
    lua_pushvalue(state, environment);
    lua_setfield(state, environment, "_G");
    lua_pushcfunction(state, authorGetMetatable);
    lua_setfield(state, environment, "getmetatable");
    lua_pushcfunction(state, authorSetMetatable);
    lua_setfield(state, environment, "setmetatable");
    lua_pushvalue(state, environment);
    lua_pushcclosure(state, authorModule, 1);
    lua_setfield(state, environment, "module");
    lua_getglobal(state, "sgs");
    pushSgs(state);
    lua_setfield(state, environment, "sgs");
    lua_pop(state, 1);
}

int runEntry(lua_State *state)
{
    const auto *entryId = lua_tostring(state, lua_upvalueindex(1));
    const auto &source = stage->entry.source;
    if (luaL_loadbufferx(state, source.constData(), size_t(source.size()), entryId, "t") != LUA_OK)
        return lua_error(state);
    pushEnvironment(state);
    lua_insert(state, -2);
    lua_pushvalue(state, -2);
    if (!lua_setupvalue(state, -2, 1))
        return luaL_error(state, "author chunk has no environment");
    lua_call(state, 0, 1);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        lua_pushliteral(state, "extension");
        lua_rawget(state, -2);
    }
    lua_getglobal(state, "sgs");
    lua_getfield(state, -1, NativeStagePackage);
    lua_pushvalue(state, -3);
    lua_call(state, 1, 0);
    return 0;
}

QStringList describeDefinitions(const LoadStage &loaded, QString *error)
{
    QStringList definitions;
    QSet<const Skill *> visitedSkills;
    QSet<QString> skillNames, generalNames, packageNames, prototypeNames;
    const auto appendSkill = [&](const Skill *skill) {
        if (!skill || skill->objectName().isEmpty())
            return false;
        if (visitedSkills.contains(skill))
            return true;
        const QString name = skill->objectName();
        if (skillNames.contains(name) || Sanguosha->getSkill(name))
            return false;
        skillNames.insert(name);
        visitedSkills.insert(skill);
        definitions << QStringLiteral("skill") << name << QString::fromLatin1(skill->metaObject()->className());
        return true;
    };
    for (const QPointer<Skill> &skill : loaded.looseSkills) {
        if (!appendSkill(skill.data())) {
            *error = QStringLiteral("Duplicate or invalid author skill");
            return {};
        }
    }
    for (const QPointer<Package> &package : loaded.packages) {
        if (!package || package->objectName().isEmpty() || packageNames.contains(package->objectName())
            || Sanguosha->getPackage(package->objectName())) {
            *error = QStringLiteral("Duplicate or invalid author package");
            return {};
        }
        const QString name = package->objectName();
        packageNames.insert(name);
        definitions << QStringLiteral("package") << name << QString::number(package->getType());
        for (const Card *card : package->findChildren<const Card *>()) {
            definitions << QStringLiteral("card") << card->objectName() << card->getClassName()
                << QString::number(card->getSuit()) << QString::number(card->getNumber());
        }
        for (const General *general : package->findChildren<const General *>()) {
            if (generalNames.contains(general->objectName()) || Sanguosha->getGeneral(general->objectName())) {
                *error = QStringLiteral("Author general name collides with an existing general");
                return {};
            }
            generalNames.insert(general->objectName());
            definitions << QStringLiteral("general") << general->objectName();
        }
        QList<const Skill *> packageSkills = package->getSkills();
        packageSkills << package->findChildren<const Skill *>();
        for (const Skill *skill : packageSkills) {
            if (!appendSkill(skill)) {
                *error = QStringLiteral("Duplicate or invalid author skill in %1").arg(name);
                return {};
            }
        }
    }
    for (const QPointer<LuaSkillCard> &card : loaded.skillCards) {
        if (!card || card->objectName().isEmpty() || prototypeNames.contains(card->objectName())
            || LuaSkillCard::hasLocalPrototype(card->objectName())) {
            *error = QStringLiteral("Duplicate or invalid author skill card");
            return {};
        }
        prototypeNames.insert(card->objectName());
        definitions << QStringLiteral("skillCard") << card->objectName() << card->authorSkillName();
    }
    return definitions;
}

void commitDefinitions(const LoadStage &loaded)
{
    QList<const Skill *> looseSkills;
    for (const QPointer<Skill> &skill : loaded.looseSkills) {
        AuthorSkillFaults::registerSkill(loaded.entry.id, skill->objectName());
        looseSkills << skill.data();
    }
    for (const QPointer<Package> &package : loaded.packages) {
        QList<const Skill *> packageSkills = package->getSkills();
        packageSkills << package->findChildren<const Skill *>();
        for (const Skill *skill : packageSkills)
            AuthorSkillFaults::registerSkill(loaded.entry.id, skill->objectName());
    }
    for (const QPointer<Package> &package : loaded.packages) {
        for (const Card *card : package->findChildren<const Card *>())
            AuthorSkillFaults::registerAlias(loaded.entry.id, card->objectName(), card->getSkillName(false));
    }
    for (const QPointer<LuaSkillCard> &card : loaded.skillCards) {
        AuthorSkillFaults::registerAlias(loaded.entry.id, card->objectName(), card->authorSkillName());
        card->registerPrototype();
    }
    if (!looseSkills.isEmpty())
        Sanguosha->addSkills(looseSkills);
    for (const QPointer<Package> &package : loaded.packages)
        Sanguosha->addPackage(package);
    for (const auto &translation : loaded.translations)
        Sanguosha->addTranslationEntry(translation.first, translation.second);
}
}

bool AuthorLuaSandbox::loadEnabledAuthorExtensions(lua_State *state, bool isGameVm, QString *error)
{
    if (!AuthorSession::isActive())
        return true;
    const auto &entries = AuthorSession::entries();
    if (isGameVm && bootstrapResults.size() != entries.size()) {
        if (error)
            *error = QStringLiteral("Author definitions have no completed bootstrap");
        return false;
    }
    if (LuaRuntime *runtime = LuaRuntime::fromState(state))
        runtime->configureAuthorMemoryBudget();
    for (int index = 0; index < entries.size(); ++index) {
        const auto &entry = entries.at(index);
        if (isGameVm && !bootstrapResults.at(index).loaded)
            continue;

        const int base = lua_gettop(state);
        const auto restoreStack = qScopeGuard([&] { lua_settop(state, base); });
        LoadStage pending{state, entry};
        const QByteArray name = QByteArray("@") + entry.id.toUtf8();
        lua_pushlstring(state, name.constData(), size_t(name.size()));
        lua_pushcclosure(state, runEntry, 1);
        {
            stage = &pending;
            const auto clearStage = qScopeGuard([] { stage = nullptr; });
            if (protectedCall(state, 0, 0, entry.id) != LUA_OK && pending.failure.isEmpty()) {
                const char *message = lua_tostring(state, -1);
                pending.failure = message ? QString::fromUtf8(message) : QStringLiteral("Author loader failed");
            }
        }
        QStringList definitions;
        if (pending.failure.isEmpty())
            definitions = describeDefinitions(pending, &pending.failure);
        if (pending.failure.isEmpty() && isGameVm && definitions != bootstrapResults.at(index).definitions)
            pending.failure = QStringLiteral("Author Room definitions differ from bootstrap");
        if (!pending.failure.isEmpty()) {
            for (int ref : pending.callbackRefs)
                luaL_unref(state, LUA_REGISTRYINDEX, ref);
            lua_pushnil(state);
            lua_rawsetp(state, LUA_REGISTRYINDEX, &pending);
            AuthorSkillFaults::recordLoadFault(entry.id, pending.failure);
            if (isGameVm) {
                if (error)
                    *error = QStringLiteral("%1: %2").arg(entry.id, pending.failure);
                return false;
            }
            bootstrapResults.append(LoadResult{});
            continue;
        }
        commitDefinitions(pending);
        lua_rawgetp(state, LUA_REGISTRYINDEX, &pending);
        luaL_ref(state, LUA_REGISTRYINDEX);
        lua_pushnil(state);
        lua_rawsetp(state, LUA_REGISTRYINDEX, &pending);
        if (!isGameVm)
            bootstrapResults.append({true, definitions});
    }
    return true;
}

bool AuthorLuaSandbox::isAuthorLuaCall(lua_State *state)
{
    return executionFor(state) != nullptr;
}

QString AuthorLuaSandbox::currentEntryId(lua_State *state)
{
    const Execution *frame = executionFor(state);
    return frame ? frame->entryId : QString();
}

int AuthorLuaSandbox::protectedCall(lua_State *state, int arguments, int results, const QString &entryId)
{
    const int function = lua_gettop(state) - arguments;
    lua_pushcfunction(state, traceback);
    lua_insert(state, function);
    const auto removeHandler = qScopeGuard([&] { lua_remove(state, function); });
    Execution call(state, entryId);
    const int status = LuaRuntime::protectedCall(state, arguments, results, function);
    const char *limit = call.budget->limitError;
    if (!limit && call.budget->runtime && call.budget->runtime->authorMemoryBudgetExceeded())
        limit = "Author Lua memory budget exceeded";
    if (limit && status == LUA_OK) {
        lua_settop(state, function);
        // Restore the allocator headroom before synthesizing an error for a caught limit.
        if (call.runtime)
            call.runtime->endAuthorMemoryBudget();
        lua_pushstring(state, limit);
        return LUA_ERRRUN;
    }
    return status;
}

bool AuthorLuaSandbox::stagePackage(Package *package)
{
    if (!execution)
        return false;
    if (stage) {
        if (!ownsDefinition(stage->state, package))
            stage->failure = QStringLiteral("Only packages created by this author entry can be registered");
        else if (!stage->packages.contains(package))
            stage->packages.append(package);
    }
    return true;
}

bool AuthorLuaSandbox::stageSkills(const QList<const Skill *> &skills)
{
    if (!execution)
        return false;
    if (stage) {
        for (const Skill *skill : skills) {
            if (!ownsDefinition(stage->state, skill)) {
                stage->failure = QStringLiteral("Only skills created by this author entry can be registered");
                break;
            }
            auto *owned = const_cast<Skill *>(skill);
            if (!stage->looseSkills.contains(owned))
                stage->looseSkills.append(owned);
        }
    }
    return true;
}

bool AuthorLuaSandbox::stageSkillCard(LuaSkillCard *card)
{
    if (!execution)
        return false;
    if (stage)
        stage->skillCards.append(card);
    return true;
}

bool AuthorLuaSandbox::stageTranslation(const QString &key, const QString &value)
{
    if (!execution)
        return false;
    if (stage)
        stage->translations.append(qMakePair(key, value));
    return true;
}

void AuthorLuaSandbox::markPendingDefinition(const void *object)
{
    if (execution)
        execution->pendingDefinition = object;
}

bool AuthorLuaSandbox::takePendingDefinition(const void *object)
{
    if (!execution || !object || execution->pendingDefinition != object)
        return false;
    execution->pendingDefinition = nullptr;
    return true;
}

void AuthorLuaSandbox::trackNewObject(lua_State *state, QObject *object)
{
    auto *frame = executionFor(state);
    if (!frame)
        return;
    if (++frame->budget->createdObjects > NativeObjectLimit) {
        frame->budget->limitError = "Author Lua native object budget exceeded";
        luaL_error(state, "%s", frame->budget->limitError);
    }
    if (!object)
        return;
    AuthorSkillFaults::markDefinition(object, frame->entryId);
    if (stage && stage->state == state) {
        lua_rawgetp(state, LUA_REGISTRYINDEX, stage);
        if (lua_isnil(state, -1)) {
            lua_pop(state, 1);
            lua_newtable(state);
            lua_pushvalue(state, -1);
            lua_rawsetp(state, LUA_REGISTRYINDEX, stage);
        }
        lua_pushvalue(state, -2);
        lua_rawseti(state, -2, ++stage->objectCount);
        lua_pop(state, 1);
    }
}

void AuthorLuaSandbox::trackCallback(lua_State *state, int registryRef)
{
    if (stage && stage->state == state)
        stage->callbackRefs.append(registryRef);
}

bool AuthorLuaSandbox::ownsDefinition(lua_State *state, const QObject *object)
{
    const Execution *frame = executionFor(state);
    return frame && AuthorSkillFaults::definitionEntry(object) == frame->entryId;
}

bool AuthorLuaSandbox::canWriteFields(lua_State *state, const QObject *object)
{
    if (const auto *card = qobject_cast<const Card *>(object))
        return (card->isVirtualCard() && !card->parent()) || ownsDefinition(state, card);
    return !qobject_cast<const Skill *>(object)
        && !qobject_cast<const General *>(object) && !qobject_cast<const Package *>(object)
        ? true : ownsDefinition(state, object);
}
