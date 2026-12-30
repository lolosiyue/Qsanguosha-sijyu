%{

#include "author-lua-sandbox.h"
#include "settings.h"

#if !defined(QSAN_ENGINE_BUILD)
#include <QMessageBox>
#include <QApplication>
#endif

%}

%native(GetFileNames) int GetFileNames(lua_State *lua);
%native(Print) int Print(lua_State *lua);
%native(AddTranslationEntry) int AddTranslationEntry(lua_State *lua);
%native(AddTranslationTable) int AddTranslationTable(lua_State *lua);
%native(GetConfig) int GetConfig(lua_State *lua);
%native(GetConfigList) int GetConfigList(lua_State *lua);
%native(SetConfig) int SetConfig(lua_State *lua);
%native(GetProperty) int GetProperty(lua_State *lua);
%native(Alert) int Alert(lua_State *lua);
%native(IsHeadless) int IsHeadless(lua_State *lua);
%native(_qsan_stage_author_package) int StageAuthorPackage(lua_State *lua);

%{
static int StageAuthorPackage(lua_State *lua);
%}
%native(ControllerTagInUse) int ControllerTagInUse(lua_State *lua);

%{

static const char translationPairsKey = 0;

static int GetFileNames(lua_State *lua)
{
    if (AuthorLuaSandbox::isAuthorLuaCall(lua))
        return luaL_error(lua, "GetFileNames is disabled in author Lua");
	const char *dirname = luaL_checkstring(lua, 1);
	QDir dir(dirname);
	QStringList filenames = dir.entryList(QDir::Files);

	lua_createtable(lua, filenames.length(), 0);

	for (int i = 0; i < filenames.length(); i++) {
		lua_pushstring(lua, filenames.at(i).toLatin1());
		lua_rawseti(lua, -2, i + 1);
	}

	return 1;
}

static int Print(lua_State *lua)
{
	const char *msg = luaL_checkstring(lua, 1);
	qDebug("%s", msg);

	return 0;
}

static int AddTranslationEntry(lua_State *lua)
{
	const char *key = luaL_checkstring(lua, 1);
	const char *value = luaL_checkstring(lua, 2);

	Sanguosha->addTranslationEntry(key, value);

	return 0;
}

// Accept only plain string tables. Lua handles custom iterators, conversions
// and errors through the same entry-by-entry path it used before.
static int AddTranslationTable(lua_State *lua)
{
    lua_rawgetp(lua, LUA_REGISTRYINDEX, &translationPairsKey);
    const bool usesBuiltinPairs = lua_iscfunction(lua, -1) && lua_rawequal(lua, 2, -1);
    lua_pop(lua, 1);
    if (!usesBuiltinPairs || lua_tocfunction(lua, 3) != &AddTranslationEntry
        || lua_type(lua, 1) != LUA_TTABLE || lua_getmetatable(lua, 1)) {
        lua_pushboolean(lua, false);
        return 1;
    }

    lua_pushnil(lua);
    while (lua_next(lua, 1)) {
        if (lua_type(lua, -2) != LUA_TSTRING || lua_type(lua, -1) != LUA_TSTRING) {
            lua_pushboolean(lua, false);
            return 1;
        }
        lua_pop(lua, 1);
    }

    lua_pushnil(lua);
    while (lua_next(lua, 1)) {
        Sanguosha->addTranslationEntry(lua_tostring(lua, -2), lua_tostring(lua, -1));
        lua_pop(lua, 1);
    }
    lua_pushboolean(lua, true);
    return 1;
}

static int GetConfigList(lua_State *lua)
{
    const char *key = luaL_checkstring(lua, 1);
    const QStringList values = Sanguosha->rulesDeclaredList(QString::fromUtf8(key));
    lua_createtable(lua, values.size(), 0);
    for (int i = 0; i < values.size(); ++i) {
        const QByteArray value = values.at(i).toUtf8();
        lua_pushlstring(lua, value.constData(), value.size());
        lua_rawseti(lua, -2, i + 1);
    }
    return 1;
}

static int GetConfig(lua_State *lua)
{
	const char *key = luaL_checkstring(lua, 1);
	int type = lua_type(lua, 2);
	switch (type) {
	case LUA_TNUMBER: {
		int n = (int)luaL_checkinteger(lua, 2);
		lua_pushinteger(lua, Config.value(key, n).toInt());
		break;
	}
	case LUA_TBOOLEAN: {
		bool b = lua_toboolean(lua, 2);
		lua_pushboolean(lua, Config.value(key, b).toBool());
		break;
	}
	case LUA_TSTRING: {
		const char *str = luaL_checkstring(lua, 2);
		QString qstr = Config.value(key, str).toString();
		lua_pushstring(lua, qstr.toUtf8().constData());
		break;
	}
	default:
		luaL_error(lua, "The second argument of %s should be a number, boolean or a string", __FUNCTION__);
	}

	return 1;
}

static int SetConfig(lua_State *lua)
{
    if (AuthorLuaSandbox::isAuthorLuaCall(lua))
        return luaL_error(lua, "SetConfig is disabled in author Lua");
	const char *key = luaL_checkstring(lua, 1);
	int type = lua_type(lua, 2);

	switch (type) {
	case LUA_TNUMBER: {
		int n = (int)luaL_checkinteger(lua, 2);
		Config.setValue(key, n);

		break;
	}
	case LUA_TBOOLEAN: {
		bool b = lua_toboolean(lua, 2);
		Config.setValue(key, b);

		break;
	}
	case LUA_TSTRING: {
		const char *str = luaL_checkstring(lua, 2);
		Config.setValue(key, str);

		break;
	}
	default:
		luaL_error(lua, "The second argument of %s should be a number, boolean or a string", __FUNCTION__);
	}

	return 0;
}

static int GetProperty(lua_State *lua)
{
    if (AuthorLuaSandbox::isAuthorLuaCall(lua))
        return luaL_error(lua, "GetProperty is disabled in author Lua");
	void *udata;
	int result = SWIG_ConvertPtr(lua, 1, &udata, SWIGTYPE_p_QObject, 0);
	luaL_argcheck(lua, SWIG_IsOK(result), 1, "QObject *");

	QObject *obj = static_cast<QObject *>(udata);
	const char *property_name = luaL_checkstring(lua, 2);
	QVariant value = obj->property(property_name);

	switch (value.userType()) {
	case QMetaType::Int: {
		lua_pushinteger(lua, value.toInt());
		break;
	}
	case QMetaType::Bool: {
		lua_pushboolean(lua, value.toBool());
		break;
	}
	case QMetaType::QString: {
		lua_pushstring(lua, value.toString().toUtf8().constData());
		break;
	}
	default: {
		lua_pushnil(lua);
		break;
	}
	}

	return 1;
}

static int Alert(lua_State *lua)
{
    if (AuthorLuaSandbox::isAuthorLuaCall(lua))
        return luaL_error(lua, "Alert is disabled in author Lua");
	const char *msg = luaL_checkstring(lua, 1);

#if defined(QSAN_ENGINE_BUILD)
	qWarning("Lua warning: %s", msg);
#else
	QMessageBox::warning(nullptr, "Lua warning", msg);
#endif

	return 0;
}

static int ControllerTagInUse(lua_State *lua)
{
	lua_pushboolean(lua, Player::controllerTagEverSet());
	return 1;
}

static int IsHeadless(lua_State *lua)
{
	// Non-GUI builds are always automated; GUI builds follow the runtime test flags.
#if defined(QSAN_ENGINE_BUILD)
	lua_pushboolean(lua, true);
#else
	bool headless = true;
	QCoreApplication *app = QCoreApplication::instance();
	if (app && qobject_cast<QApplication *>(app)) {
		const QStringList args = app->arguments();
		headless = args.contains("-server") || args.contains("--lua-test")
			|| args.contains("--headless") || args.contains("-manual");
		if (!headless) {
			foreach (const QString &arg, args) {
				if (arg.startsWith("--test-scenario")) {
					headless = true;
					break;
				}
			}
		}
	}
	lua_pushboolean(lua, headless);
#endif

	return 1;
}

%}

%init %{
    lua_getglobal(L, "pairs");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &translationPairsKey);
%}
