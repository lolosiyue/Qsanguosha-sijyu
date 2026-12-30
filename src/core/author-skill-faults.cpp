#include "author-skill-faults.h"

#include "author-content-store.h"
#include "author-lua-sandbox.h"
#include "author-session.h"
#include "engine.h"
#include "lua-runtime.h"
#include "room.h"

#include <QDebug>
#include <QHash>
#include <QMutex>
#include <QSet>

#include "lua.hpp"

namespace {
constexpr char EntryProperty[] = "_qsan_author_definition";
constexpr char LoadFaultName[] = "load_error";
constexpr int MaxMessage = 512;
constexpr int MaxTraceback = 8192;

QMutex faultMutex;
QHash<QString, QSet<QString>> disabled;
QHash<QString, QHash<QString, QString>> aliases;
QHash<QString, QSet<QString>> skills;

QString faultName(const QString &entryId, const QString &name)
{
    return aliases.value(entryId).value(name, name);
}

bool isDisabled(const QString &entryId, const QString &name)
{
    QMutexLocker lock(&faultMutex);
    if (disabled.value(entryId).contains(name))
        return true;
    for (const AuthorSession::Entry &entry : AuthorSession::entries()) {
        if (entry.id == entryId)
            return entry.faults.value(name).toObject().value(QStringLiteral("faultCount")).toInt() > 0;
    }
    return false;
}

void record(const QString &entryId, const QString &name, const QString &traceback)
{
    const QString trace = traceback.left(MaxTraceback);
    const QString message = trace.section(QLatin1Char('\n'), 0, 0).left(MaxMessage);
    QString error;
    {
        QMutexLocker lock(&faultMutex);
        QSet<QString> &entry = disabled[entryId];
        if (entry.contains(name))
            return;
        entry.insert(name);
        // Serialize the in-process disable with the store's interprocess atomic update.
        AuthorContentStore(AuthorSession::userDataRoot()).recordFault(entryId, name, message, trace, &error);
    }
    const QString summary = QStringLiteral("Author content [%1 / %2]: %3").arg(entryId, name, message);
    if (Sanguosha) {
        if (Room *room = Sanguosha->currentRoom())
            room->output(summary);
        else
            qWarning().noquote() << summary;
    }
    if (!error.isEmpty())
        qWarning().noquote() << "Could not persist author fault:" << error;
}
}

QString AuthorSkillFaults::definitionEntry(const QObject *definition)
{
    return definition && AuthorSession::isActive() ? definition->property(EntryProperty).toString() : QString();
}

void AuthorSkillFaults::markDefinition(QObject *definition, const QString &entryId)
{
    definition->setProperty(EntryProperty, entryId);
}

void AuthorSkillFaults::registerSkill(const QString &entryId, const QString &name)
{
    QMutexLocker lock(&faultMutex);
    skills[entryId].insert(name);
}

void AuthorSkillFaults::registerAlias(const QString &entryId, const QString &name, const QString &skill)
{
    QMutexLocker lock(&faultMutex);
    if (!skill.isEmpty() && skills.value(entryId).contains(skill))
        aliases[entryId].insert(name, skill);
}

bool AuthorSkillFaults::isSkillDisabled(const QObject *definition)
{
    const QString entryId = definitionEntry(definition);
    if (entryId.isEmpty())
        return false;
    QString name;
    {
        QMutexLocker lock(&faultMutex);
        name = faultName(entryId, definition->objectName());
    }
    return isDisabled(entryId, name);
}

void AuthorSkillFaults::recordLoadFault(const QString &entryId, const QString &traceback)
{
    record(entryId, QString::fromLatin1(LoadFaultName), traceback);
}

AuthorSkillFaults::Callback::Callback(lua_State *state, const LuaCallbackRef &ref, const QObject *definition)
    : m_state(state), m_ref(ref), m_entryId(ref.authorEntryId())
{
    if (m_entryId.isEmpty())
        m_entryId = definitionEntry(definition);
    if (!m_entryId.isEmpty()) {
        QMutexLocker lock(&faultMutex);
        m_name = faultName(m_entryId, definition->objectName());
    }
}

bool AuthorSkillFaults::Callback::push() const
{
    if (isAuthor() && (!m_state || isDisabled(m_entryId, m_name)))
        return false;
    if (m_ref.push(m_state) || !isAuthor())
        return true;
    lua_pop(m_state, 1);
    return false;
}

int AuthorSkillFaults::Callback::call(int arguments, int results) const
{
    if (!isAuthor())
        return LuaRuntime::protectedCall(m_state, arguments, results, 0);
    // LuaRuntime rethrows the original native exception before returning a status.
    const int status = AuthorLuaSandbox::protectedCall(m_state, arguments, results, m_entryId);
    if (status != LUA_OK) {
        const char *trace = lua_tostring(m_state, -1);
        record(m_entryId, m_name, trace ? QString::fromUtf8(trace) : QStringLiteral("Unknown Lua error"));
    }
    return status;
}

void AuthorSkillFaults::Callback::discardError() const
{
    if (!isAuthor())
        qWarning("Lua script error: %s", lua_tostring(m_state, -1));
    lua_pop(m_state, 1);
}
