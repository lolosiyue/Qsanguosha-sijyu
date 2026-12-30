#pragma once

#include <QString>

struct lua_State;
class QObject;
class LuaCallbackRef;

class AuthorSkillFaults
{
public:
    static QString definitionEntry(const QObject *definition);
    static void markDefinition(QObject *definition, const QString &entryId);
    static void registerSkill(const QString &entryId, const QString &name);
    static void registerAlias(const QString &entryId, const QString &name, const QString &skill);
    static bool isSkillDisabled(const QObject *definition);
    static void recordLoadFault(const QString &entryId, const QString &traceback);

    class Callback
    {
    public:
        Callback(lua_State *state, const LuaCallbackRef &ref, const QObject *definition);
        bool push() const;
        int call(int arguments, int results) const;
        bool isAuthor() const { return !m_entryId.isEmpty(); }
        void discardError() const;

    private:
        lua_State *m_state;
        const LuaCallbackRef &m_ref;
        QString m_entryId;
        QString m_name;
    };
};
