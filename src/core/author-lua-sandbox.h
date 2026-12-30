#pragma once

#include <QList>
#include <QString>

struct lua_State;
class QObject;
class LuaSkillCard;
class Package;
class Skill;

class AuthorLuaSandbox
{
public:
    static bool loadEnabledAuthorExtensions(lua_State *state, bool isGameVm, QString *error);
    static bool isAuthorLuaCall(lua_State *state);
    static QString currentEntryId(lua_State *state);
    static int protectedCall(lua_State *state, int arguments, int results, const QString &entryId);

    static bool stagePackage(Package *package);
    static bool stageSkills(const QList<const Skill *> &skills);
    static bool stageSkillCard(LuaSkillCard *card);
    static bool stageTranslation(const QString &key, const QString &value);

    static void markPendingDefinition(const void *object);
    static bool takePendingDefinition(const void *object);
    static void trackNewObject(lua_State *state, QObject *object);
    static void trackCallback(lua_State *state, int registryRef);
    static bool ownsDefinition(lua_State *state, const QObject *object);
    static bool canWriteFields(lua_State *state, const QObject *object);
};
