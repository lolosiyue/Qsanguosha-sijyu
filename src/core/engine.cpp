#include "author-lua-sandbox.h"
#include "engine.h"
#include "physical-deck.h"
#include "correction-trace.h"
#include "invalidity-gate.h"
#include "distance-skill-cache.h"
#include "hegemony-mode.h"
#include "h-rule-cards.h"
#include "card.h"
#include "startup-timing.h"
#include "rules-bundle-exporter.h"
#include "qt-collection-utils.h"
#include "runtime-paths.h"
#include "qml-element-path.h"
#include "package-runtime.h"
#include "version.h"
#include "ai-data-store.h"
#include "aux-skills.h"
#ifdef AUDIO_SUPPORT
#include "audio.h"
#endif
#include "server-info.h"
//#include "ai.h"
#include "settings.h"
//#include "scenario.h"
#include "lua.hpp"
#include "banpair.h"
#include "general-version.h"
#include <QMutexLocker>
#include <mutex>
#include <QPointer>
#include <QVarLengthArray>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QDebug>
//#include "protocol.h"
#include "lua-wrapper.h"
#include "gamerule.h"
//#include "room-state.h"
#include "exppattern.h"
#include "wrapped-card.h"
#include "room.h"
#include "room-runtime.h"
#include "miniscenarios.h"
#include "engine-chat-catalog.h"

#include "ai-probe.h"
#include "skill-set-generation.h"
#include "skill-owner-index.h"
#include <QElapsedTimer>
#include <type_traits>
#include "guandu-scenario.h"
#include "couple-scenario.h"
#include "boss-mode-scenario.h"
#include "zombie-scenario.h"
#include "fancheng-scenario.h"
#include "challengedeveloper-scenario.h"


Engine*Sanguosha = nullptr;

thread_local TargetModSkillQueryScope *TargetModSkillQueryScope::s_current = nullptr;
thread_local TargetModMemoScope *TargetModMemoScope::s_current = nullptr;

TargetModMemoScope::TargetModMemoScope() : m_previous(s_current) { s_current = this; }

TargetModMemoScope::TargetModMemoScope(std::function<quint64()> revision, Carry *carry)
    : m_revision(std::move(revision)), m_carry(m_revision ? carry : nullptr), m_previous(s_current)
{
    if (m_revision) m_seenRevision = m_revision();
    if (m_carry && m_carry->revision == m_seenRevision) m_seats = m_carry->values;
    s_current = this;
}

TargetModMemoScope::~TargetModMemoScope()
{
    s_current = m_previous;
    if (!m_carry) return;
    // Only the seat table survives the request. Never walk the card table
    // to extract distance and range entries from it.
    m_carry->revision = m_revision();
    if (m_carry->revision == m_seenRevision) m_carry->values.swap(m_seats);
    else m_carry->values.clear();
}

TargetModMemoScope *TargetModMemoScope::active()
{
    if (!s_current || TargetModSkillQueryScope::isActive()) return nullptr;
    if (s_current->m_revision) {
        const quint64 revision = s_current->m_revision();
        if (revision != s_current->m_seenRevision) {
            s_current->m_seats.clear();
            s_current->m_targets.clear();
            s_current->m_seenRevision = revision;
        }
    }
    return s_current;
}

TargetModSkillQueryScope::TargetModSkillQueryScope(const Player *owner,
    const QList<SkillInstanceRef> &allowedHidden, const QString &historyKey, qint64 useHistoryEventId)
    : m_owner(owner), m_allowedHidden(allowedHidden), m_historyKey(historyKey),
      m_useHistoryEventId(useHistoryEventId), m_previous(s_current)
{
    s_current = this;
}

TargetModSkillQueryScope::~TargetModSkillQueryScope() { s_current = m_previous; }

TargetModSkillQueryScope::TargetModSkillQueryScope(const Player *owner, const QMap<QString, bool> &flags)
    : m_owner(owner), m_useHistoryEventId(0), m_flagsOnly(true), m_flags(flags), m_previous(s_current)
{
    s_current = this;
}

bool TargetModSkillQueryScope::flagValue(const Player *owner, const QString &flag, bool value)
{
    for (auto scope = s_current; scope; scope = scope->m_previous)
        if (scope->m_owner == owner && scope->m_flags.contains(flag)) return scope->m_flags.value(flag);
    return value;
}

int TargetModSkillQueryScope::historyValue(const Player *owner, const QString &key, int value)
{
    // A later explicit target selection may be planned after this use was
    // counted. Discount only that increment in queries, never in real history.
    auto scope = s_current;
    while (scope && scope->m_flagsOnly) scope = scope->m_previous;
    return scope && scope->m_owner == owner && !scope->m_historyKey.isEmpty()
        && scope->m_historyKey == key ? qMax(0, value - 1) : value;
}

qint64 TargetModSkillQueryScope::excludedHistoryUse(const Player *owner)
{
    // Journal queries remove this exact accepted-use fact, not an assumed last
    // matching card. Nested uses and other players retain their own history.
    auto scope = s_current;
    while (scope && scope->m_flagsOnly) scope = scope->m_previous;
    return scope && scope->m_owner == owner ? scope->m_useHistoryEventId : 0;
}

bool TargetModSkillQueryScope::allows(const Player *owner, const SkillInstanceRef &ref)
{
    auto scope = s_current;
    while (scope && scope->m_flagsOnly) scope = scope->m_previous;
    return !scope || (scope->m_owner == owner && scope->m_allowedHidden.contains(ref));
}

void TargetModSkillQueryScope::record(const Player *owner, const SkillInstanceRef &ref,
                                     const CorrectSkillResult &result)
{
    auto scope = s_current;
    while (scope && scope->m_flagsOnly) scope = scope->m_previous;
    if (scope && scope->m_owner == owner && scope->m_allowedHidden.contains(ref)
        && result.applies && (result.value != 0 || result.unlimited)
        && !scope->m_contributors.contains(ref))
        scope->m_contributors << ref;
}

namespace {

void (*loadPulse)() = nullptr;

void loadPulseHook(lua_State *, lua_Debug *)
{
    static QElapsedTimer sinceLastPulse;
    if (sinceLastPulse.isValid() && sinceLastPulse.elapsed() < 30)
        return;
    loadPulse();
    sinceLastPulse.start();
}

bool isOriginalHegemonyCardPackage(const QString &name)
{
    return name == QLatin1String("heg_standard_cards") || name == QLatin1String("heg_strategic_advantage")
        || name == QLatin1String("heg_formation_equip") || name == QLatin1String("heg_momentum_equip")
        || name == QLatin1String("heg_transformation_equip") || name == QLatin1String("heg_power_equip")
        || name == QLatin1String("heg_lord_ex_card");
}

void markPackageSkillContracts(Package *package)
{
    if (!package) return;
    const bool donor = isOriginalHegemonyCardPackage(package->objectName())
        || package->objectName() == QLatin1String("heg_standard")
        || package->objectName() == QLatin1String("heg_formation")
        || package->objectName() == QLatin1String("heg_momentum");
    if (!donor) return;
    // Preserve callback contracts independently of package mode.
    for (const Skill *skill : package->getSkills() + package->findChildren<const Skill *>()) {
        if (!skill) continue;
        Skill *definition = const_cast<Skill *>(skill);
        // Donor prohibitions support source-less Imperial Order. Legacy
        // identity callbacks have a non-null source contract unless opted in.
        // V2 definitions explicitly choose their source-less contract.
        if (skill->inherits("ProhibitSkill")
            && !dynamic_cast<const ProhibitSkillV2 *>(skill))
            definition->setProperty("supportsSourceLessProhibition", true);
    }
}

bool registerOriginalHegemonyCardTemplate(QHash<QString, const Card *> &templates, const Card *card)
{
    if (!isOriginalHegemonyCardPackage(card->getPackage())) return false;
    const QString className = QString::fromLatin1(card->metaObject()->className());
    // Shared cards use the canonical registry; their package selects the physical deck.
    if (!isHegemonyCardClassName(className)) return false;
    QStringList aliases{card->objectName(), className, card->getClassName()};
    const QString nativeClass = className.mid(1);
    aliases << nativeClass;
    // Native equipment uses snake_case while donor equipment retains PascalCase.
    if (const Card *nativeTemplate = templates.value(nativeClass, nullptr))
        aliases << nativeTemplate->objectName();
    if (card->objectName() == QLatin1String("slash")) aliases << QStringLiteral("normal_slash");
    // Preserve ordinary-mode canonical templates; HEG aliases share the existing registry.
    foreach (const QString &alias, aliases) {
        const QString key = QStringLiteral("heg:") + alias;
        if (!templates.contains(key)) templates.insert(key, card);
    }
    if (!templates.contains(className)) templates.insert(className, card);
    return true;
}


QSanRules::ContentManifest readContentManifest(lua_State *lua)
{
    const int top = lua_gettop(lua);
    const auto invalid = [lua, top]() {
        lua_settop(lua, top);
        QSanRules::ContentManifest result;
        result.error = QStringLiteral("extension_names must be a dense array of strings");
        return result;
    };
    lua_getglobal(lua, "config");
    if (!lua_istable(lua, -1)) return invalid();
    lua_pushliteral(lua, "extension_names");
    lua_rawget(lua, -2);
    if (!lua_istable(lua, -1)) return invalid();
    const lua_Integer length = static_cast<lua_Integer>(lua_rawlen(lua, -1));
    lua_Integer count = 0;
    lua_pushnil(lua);
    while (lua_next(lua, -2)) {
        if (!lua_isinteger(lua, -2) || lua_tointeger(lua, -2) < 1
            || lua_tointeger(lua, -2) > length || lua_type(lua, -1) != LUA_TSTRING)
            return invalid();
        ++count;
        lua_pop(lua, 1);
    }
    if (count != length) return invalid();
    QStringList entries;
    for (lua_Integer index = 1; index <= length; ++index) {
        lua_rawgeti(lua, -1, index);
        size_t size = 0;
        const char *value = lua_tolstring(lua, -1, &size);
        entries.append(QString::fromUtf8(value, static_cast<int>(size)));
        lua_pop(lua, 1);
    }
    lua_settop(lua, top);
    return QSanRules::parseContentManifest(entries);
}

QSanRules::ContentManifest readRuntimeContentDescriptor()
{
    QString path = QSanRuntimePaths::assetPath(QStringLiteral("runtime-content.json"));
    // Android ships the immutable baseline under assets/; desktop may provide
    // the shorter override name beside its runtime files.
    if (!QFile::exists(path))
        path = QSanRuntimePaths::assetPath(QStringLiteral("runtime-content-base.json"));
    QFile file(path);
    if (!file.exists())
        return {};
    QSanRules::ContentManifest result;
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("runtime-content.json cannot be opened");
        return result;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        result.error = QStringLiteral("runtime-content.json is not valid JSON");
        return result;
    }
    return QSanRules::parseRuntimeContent(document.object());
}

bool installRuntimeExtensionOrder(lua_State *lua, const QSanRules::ContentManifest &manifest)
{
    const int top = lua_gettop(lua);
    lua_getglobal(lua, "config");
    if (!lua_istable(lua, -1)) {
        lua_settop(lua, top);
        return false;
    }
    lua_newtable(lua);
    int index = 1;
    for (const auto &entry : manifest.entries) {
        const QByteArray script = entry.script.toUtf8();
        lua_pushlstring(lua, script.constData(), static_cast<size_t>(script.size()));
        lua_rawseti(lua, -2, index++);
    }
    lua_pushliteral(lua, "extension_names");
    lua_pushvalue(lua, -2);
    lua_rawset(lua, -4);
    lua_pop(lua, 1); // replacement extension_names table
    lua_settop(lua, top);
    return true;
}

template<typename T>
QList<const T *> mergedRuntimeSkills(RoomRuntime *runtime, const QList<const T *> &bootstrap,
                                     const QSet<QString> &runtimeDefinitionNames,
                                     const QList<const T *> &roomSkills)
{
    QList<const T *> result = runtime ? roomSkills : bootstrap;
    if (runtime) {
        foreach (const T *skill, bootstrap) {
            if (skill && !runtimeDefinitionNames.contains(skill->objectName())
                && !runtime->skill(skill->objectName()))
                result << skill;
        }
    }
    return result;
}

// Same merge, memoized per engine/room the way getDistanceSkills() is: queried on
// every validity, prohibition and target-mod check, rebuilt only when a registry,
// the room's definitions or one of the merged definition objects changes.
template<typename T, typename Cache, typename BootstrapSkills, typename RoomSkills>
QList<const T *> cachedMergedRuntimeSkills(Cache &cache, RoomRuntime *runtime,
                                           const SkillRegistry &registry,
                                           BootstrapSkills bootstrapSkills,
                                           const QSet<QString> &runtimeDefinitionNames,
                                           RoomSkills roomSkills)
{
    return cache.get([&] {
        return typename Cache::Stamp {
            registry.version(),
            runtime ? runtime->definitions().skillDefinitionVersion() : 0,
            runtime ? runtimeDefinitionNames : QSet<QString>()};
    }, [&] {
        const QList<const T *> bootstrap = bootstrapSkills();
        typename Cache::Snapshot snapshot(mergedRuntimeSkills(
            runtime, bootstrap, runtimeDefinitionNames,
            runtime ? roomSkills() : QList<const T *>()));
        if (runtime) {
            for (const T *skill : bootstrap) {
                snapshot.dependencies.append(skill);
                if (const Skill *shadow = runtime->skill(skill->objectName()))
                    snapshot.dependencies.append(shadow);
            }
        }
        return snapshot;
    });
}

}

// --- SafeLuaMutex implementation ---
void SafeLuaMutex::lock() {
    LuaRuntime *runtime = LuaRuntime::current();
    if (runtime && runtime->kind() == LuaRuntime::Game) return;
    if (m_owner == QThread::currentThread()) { m_count++; return; }
    m_mutex.lock();
    m_owner = QThread::currentThread();
    m_count = 1;
}
void SafeLuaMutex::unlock() {
    LuaRuntime *runtime = LuaRuntime::current();
    if (runtime && runtime->kind() == LuaRuntime::Game) return;
    if (m_owner == QThread::currentThread()) {
        if (--m_count == 0) { m_owner = nullptr; m_mutex.unlock(); }
    }
}
bool SafeLuaMutex::tryLock(int timeout) {
    LuaRuntime *runtime = LuaRuntime::current();
    if (runtime && runtime->kind() == LuaRuntime::Game) return true;
    if (m_owner == QThread::currentThread()) { m_count++; return true; }
    if (m_mutex.tryLock(timeout)) {
        m_owner = QThread::currentThread();
        m_count = 1;
        return true;
    }
    return false;
}
int SafeLuaMutex::yield() {
    LuaRuntime *runtime = LuaRuntime::current();
    if (runtime && runtime->kind() == LuaRuntime::Game) return 0;
    if (m_owner != QThread::currentThread()) return 0;
    int saved_count = m_count;
    m_count = 0;
    m_owner = nullptr;
    m_mutex.unlock();
    return saved_count;
}
void SafeLuaMutex::restore(int count) {
    LuaRuntime *runtime = LuaRuntime::current();
    if (runtime && runtime->kind() == LuaRuntime::Game) return;
    if (count <= 0) return;
    m_mutex.lock();
    m_owner = QThread::currentThread();
    m_count = count;
}

int Engine::getMiniSceneCounts()
{
    return m_miniScenes.size();
}

void Engine::_loadMiniScenarios()
{
    static bool loaded = false;
    if (loaded) return;
    for (int i = 1;; i++){
        if (QFile::exists(QSanRuntimePaths::readablePath(QString("etc/customScenes/%1.txt").arg(i))))
			m_miniScenes[QString(MiniScene::S_KEY_MINISCENE).arg(i)] = new LoadedScenario(QString::number(i));
		else
            break;
    }
    loaded = true;
}

bool Engine::loadTestScenario(const QString &filePath)
{
    QString fullPath = filePath;
    if (!QFile::exists(fullPath)) {
        fullPath = QSanRuntimePaths::assetPath(QString("etc/testScenes/%1.txt").arg(filePath));
    }

    if (!QFile::exists(fullPath)) {
        qDebug() << "Test scenario file not found:" << filePath;
        return false;
    }

    delete m_testScene;
    m_testScene = new TestScenario(fullPath);
    qDebug() << "Test scenario loaded:" << fullPath;
    return true;
}

int Engine::getTestScenarioPlayerCount() const
{
    if (m_testScene) {
        QStringList generals, roles;
        m_testScene->assign(generals, roles);
        return roles.length();
    }
    return 0;
}

void Engine::_loadModScenarios()
{
    addScenario(new GuanduScenario());
    addScenario(new CoupleScenario());
    addScenario(new FanchengScenario());
    addScenario(new ZombieScenario());
    addScenario(new ImpasseScenario());
    addScenario(new ChallengeDeveloperScenario());
}

void Engine::addPackage(const QString &name)
{
    QSanStartupTiming startupPhase("package.lookup", QString(), true);
    // Prevent duplicates; packages are direct Engine children, so recursive lookup would also search every general, skill and card.
    if (findChild<const Package*>(name, Qt::FindDirectChildrenOnly)) {
        return; 
    }

    // Retrieve the factory function from the hash map.
    PackageFactory factory = PackageAdder::packages().value(name, nullptr);
    if (factory) {
        startupPhase.next("package.factory");
        Package *pack = factory(); // Construct the instance here.
        m_packageFactories.insert(pack->objectName(), factory);
        startupPhase.finish();
        addPackage(pack);
    }
    else {
        qWarning("Package %s cannot be loaded!", qPrintable(name));
    }
}

struct ManualSkill
{
    ManualSkill(const Skill*skill)
	: skill(skill), baseName(skill->objectName().split("_").last())
    {
        static const QString prefixes[] = { "boss", "gd", "jg", "jsp", "kof", "neo", "nos", "ol", "sp",
			"tw", "vs", "yt", "diy", "new", "tenyear", "mobile", "second", "third" };

        for (int i = 0; i < 18; ++i) {//sizeof(prefixes) / sizeof(QString)
            QString prefix = prefixes[i];
            if (baseName.startsWith(prefix))
                baseName.remove(0, prefix.length());
        }

		translatedBytes = Sanguosha->translate(skill->objectName()).toUtf8();

		printf("%s:%d", skill->objectName().toLocal8Bit().constData(), int(translatedBytes.length()));
    }
    const Skill*skill;
    QString baseName;
    QByteArray translatedBytes;
    QList<const General*> relatedGenerals;
};

static bool nameLessThan(const ManualSkill*skill1, const ManualSkill*skill2)
{
    return skill1->baseName < skill2->baseName;
}

static bool translatedNameLessThan(const ManualSkill*skill1, const ManualSkill*skill2)
{
    return skill1->translatedBytes < skill2->translatedBytes;
}

class ManualSkillList
{
public:
    ManualSkillList()
    {
    }

    ~ManualSkillList()
    {
        foreach (ManualSkill*manualSkill, m_skills)
            delete manualSkill;
    }

    void insert(const Skill*skill, const General*owner)
    {
        bool exist = false;
        foreach (ManualSkill*manualSkill, m_skills) {
            if (skill == manualSkill->skill) {
                manualSkill->relatedGenerals << owner;
                exist = true;
            }
        }

        if (!exist) {
            ManualSkill*manualSkill = new ManualSkill(skill);
            manualSkill->relatedGenerals << owner;
            m_skills << manualSkill;
        }
    }

    void insert(QList<const Skill*>sks, const General*owner) {
        foreach (const Skill*s, sks)
            insert(s, owner);
    }

    void insert(ManualSkill*skill)
    {
        m_skills << skill;
    }

    void clear()
    {
        m_skills.clear();
    }

    bool isEmpty() const
    {
        return m_skills.isEmpty();
    }

    void sortByName()
    {
        std::sort(m_skills.begin(), m_skills.end(), nameLessThan);
    }

    void sortByTranslatedName(QList<ManualSkill*>::iterator begin, QList<ManualSkill*>::iterator end)
    {
        std::sort(begin, end, translatedNameLessThan);
    }

    QList<ManualSkill*>::iterator begin()
    {
        return m_skills.begin();
    }

    QList<ManualSkill*>::iterator end()
    {
        return m_skills.end();
    }

    QString join(const QString &sep)
    {
        QStringList baseNames;
        foreach (ManualSkill*skill, m_skills)
            baseNames << Sanguosha->translate(skill->skill->objectName());

        return baseNames.join(sep);
    }

private:
    QList<ManualSkill*> m_skills;
};

QStringList Engine::rulesDeclaredList(const QString &key) const
{
    if (key == QLatin1String("extension_names"))
        return QSanRules::manifestScripts(m_rulesContentManifest);
    QStringList paths;
    for (const auto &entry : m_rulesContentManifest.entries) {
        if (key == QLatin1String("extension_ids")) {
            paths << entry.name;
        } else if (key == QLatin1String("package_lua")) {
            if (entry.script.startsWith(QLatin1String("packages/"))) paths << entry.script;
            for (const auto &path : entry.libs)
                if (path.startsWith(QLatin1String("packages/"))) paths << path;
        } else if (key == QLatin1String("package_lang")) {
            for (const auto &path : entry.lang)
                if (path.startsWith(QLatin1String("packages/"))) paths << path;
        } else if (key == QLatin1String("package_ai")) {
            // Legacy SmartAI scans only the top-level ai directory. Declared
            // subdirectory bundles must be loaded after that legacy scan.
            for (const auto &path : entry.ai)
                if (path.startsWith(QLatin1String("packages/"))
                    || (path.startsWith(QLatin1String("lua/ai/")) && path.count('/') > 2))
                    paths << path;
        }
    }
    paths.removeDuplicates();
    return paths;
}

void Engine::setLoadPulse(void (*pulse)())
{
    loadPulse = pulse;
}

Engine::Engine(bool isManualMode)
    : m_distanceSkillCache(new DistanceSkillCache),
      m_definitionListCaches(new DefinitionListCaches)
{
    QSanStartupTiming startupPhase("engine.package_prepare");
#ifdef LOGNETWORK
	logFile.setFileName(QSanRuntimePaths::userDataPath("netmsg.log"));
	logFile.open(QIODevice::WriteOnly|QIODevice::Text);
    connect(this, SIGNAL(logNetworkMessage(QString)), this, SLOT(handleNetworkMessage(QString)),Qt::QueuedConnection);
#endif // LOGNETWORK

    Sanguosha = this;

    // V2 actions travel as this core proxy, independently of content packages.
    // Without its factory, Card::Parse rejects Mark Card replies as empty plays.
    metaobjects.insert(QStringLiteral("ActiveSkillCard"), &ActiveSkillCard::staticMetaObject);
    metaobjects.insert(QStringLiteral("ShowDistanceCard"), &ShowDistanceCard::staticMetaObject);

    QString packageError;
    if (!QSanPackages::prepareRuntime(&packageError)) {
        qCritical().noquote() << "Unable to prepare packages:" << packageError;
        exit(1);
    }

    startupPhase.next("engine.core_snapshot");
    m_rulesLuaSnapshot = QSanRules::coreLuaSnapshot();

    startupPhase.next("engine.lua_vm");
    m_bootstrapLua = std::make_unique<LuaRuntime>(LuaRuntime::Bootstrap);
    QString bootstrapError;
    if (!m_bootstrapLua->initialize(&bootstrapError)) {
        qCritical() << "Unable to initialize bootstrap Lua runtime:" << bootstrapError;
        exit(1);
    }
    LuaRuntime::setCurrentForThread(m_bootstrapLua.get());
    lua_State *bootstrapLua = m_bootstrapLua->state();
    startupPhase.next("engine.lua_config");
    if (!DoLuaScript(bootstrapLua, "lua/config.lua")) {
        exit(1);
    }

    /*foreach (QString cv_pair, GetConfigFromLuaState(lua, "convert_pairs").toStringList()) {
        QStringList pairs = cv_pair.split("->");
        foreach (QString to, pairs[1].split("|"))
            sp_convert_pairs.insert(pairs[0], to);
    }*/

    startupPhase.next("engine.content_manifest");
    extra_hidden_generals = GetConfigFromLuaState(bootstrapLua, "extra_hidden_generals").toStringList();
    removed_hidden_generals = GetConfigFromLuaState(bootstrapLua, "removed_hidden_generals").toStringList();
    extra_default_lords = GetConfigFromLuaState(bootstrapLua, "extra_default_lords").toStringList();
    removed_default_lords = GetConfigFromLuaState(bootstrapLua, "removed_default_lords").toStringList();

    m_rulesContentManifest = readContentManifest(bootstrapLua);
    const QSanRules::ContentManifest legacyContent = m_rulesContentManifest;
    if (!m_rulesContentManifest.isValid()) {
        qCritical() << "invalid extension_names declaration:" << m_rulesContentManifest.error;
        exit(1);
    }
    // The descriptor is optional for desktop compatibility.  Its absence
    // leaves the config.lua declaration as the effective runtime content.
    const QSanRules::ContentManifest descriptor = readRuntimeContentDescriptor();
    if (descriptor.descriptorPresent || !descriptor.error.isEmpty()) {
        if (!descriptor.isValid()) {
            qCritical() << "invalid runtime-content.json:" << descriptor.error;
            exit(1);
        }
        m_rulesContentManifest = descriptor;
        // Merge the validated effective order before sanguosha.lua loads any
        // extension, allowing an external descriptor to add scripts while
        // retaining config.lua as the immutable fallback declaration.
        if (!installRuntimeExtensionOrder(bootstrapLua, m_rulesContentManifest)) {
            qCritical() << "runtime-content.json cannot update config.extension_names";
            exit(1);
        }
    }
    m_rulesContentManifest = QSanPackages::effectiveContent(m_rulesContentManifest, legacyContent);
    if (!m_rulesContentManifest.isValid()
        || !installRuntimeExtensionOrder(bootstrapLua, m_rulesContentManifest)) {
        qCritical().noquote() << "Unable to activate packages:" << m_rulesContentManifest.error;
        exit(1);
    }
    // config.lua was captured before execution. Its declaration selects phase
    // two, which still precedes all extension code; never relabel a loaded VM.
    startupPhase.next("engine.declared_snapshot");
    const QJsonObject declared = QSanRules::declaredLuaSnapshot(m_rulesContentManifest);
    if (m_rulesLuaSnapshot.isEmpty() || !QSanRules::contentScanIsDeclared(m_rulesContentManifest)
        || declared.size() != QSanRules::manifestHashedFiles(m_rulesContentManifest).size()) {
        m_rulesLuaSnapshot = {};
    } else {
        for (auto it = declared.begin(); it != declared.end(); ++it)
            m_rulesLuaSnapshot.insert(it.key(), it.value());
    }

    // Clients need rule definitions even when no HEG general package is loaded.
    addSkills(createHegemonyRuleSkills(this));
    addSkills({createLinkedCardRule(this)});
    addTranslationEntry(QStringLiteral("link_card"), QStringLiteral("连接"));
    addTranslationEntry(QStringLiteral("$link_card_dis"), QStringLiteral("%from 弃置连接牌 %card"));

    startupPhase.next("engine.native_packages");
    const QVariantMap configuredPackages =
        GetConfigFromLuaState(bootstrapLua, "package_names").toMap();
    for (auto it = configuredPackages.cbegin(); it != configuredPackages.cend(); ++it) {
        QStringList packageNames;
        foreach (const QString &entry,
                 it.value().toString().split(',', Qt::SkipEmptyParts)) {
            const QString name = entry.trimmed();
            if (!name.isEmpty() && !packageNames.contains(name))
                packageNames << name;
        }
        m_packageMap.insert(it.key(), packageNames);
        foreach (const QString &name, packageNames)
            addPackage(name);
    }

    startupPhase.next("engine.scenarios_modes");
    _loadMiniScenarios();
    _loadModScenarios();
    m_customScene = new CustomScenario;
    m_testScene = nullptr;

    initializeRoleMap();

    // Built-in modes must exist before Lua extensions register groups or
    // attempt to add custom modes with duplicate identifiers.
    modes.insert("02p", GameModeStruct("02p", tr("2 players"), 2));
    modes.insert("02_1v1", GameModeStruct("02_1v1", tr("2 players (KOF style)"), 2, "ZN"));
    modes.insert("03p", GameModeStruct("03p", tr("3 players"), 3));
    modes.insert("03_1v2", GameModeStruct("03_1v2", tr("3 players (Dou Di Zhu)"), 3, "ZFF"));
    modes.insert("04p", GameModeStruct("04p", tr("4 players"), 4));
    modes.insert("04_1v3", GameModeStruct("04_1v3", tr("4 players (Hulao Pass)"), 4, "ZFFF"));
    modes.insert("04_boss", GameModeStruct("04_boss", tr("4 players(Boss)"), 4, "ZFFF"));
    modes.insert("04_2v2", GameModeStruct("04_2v2", tr("4 players (Happy)"), 4, "CFFC"));
    modes.insert("05p", GameModeStruct("05p", tr("5 players"), 5));
    modes.insert("05_ol", GameModeStruct("05_ol", QString("5 人局 [诸侯伐董]"), 5, "ZCCFF"));
    modes.insert("06_ol", GameModeStruct("06_ol", QString("6 人局 [神武在世]"), 6, "ZCCFFF"));
    modes.insert("06p", GameModeStruct("06p", tr("6 players"), 6));
    modes.insert("06pd", GameModeStruct("06pd", tr("6 players (2 renegades)"), 6));
    // Match the draft seat roles: lord, loyalist, rebel, renegade, rebel, loyalist.
    modes.insert("06_3v3", GameModeStruct("06_3v3", tr("6 players (3v3)"), 6, "ZCFNFC"));
    modes.insert("06_XMode", GameModeStruct("06_XMode", tr("6 players (XMode)"), 6, "ZCFNFC"));
    modes.insert("07p", GameModeStruct("07p", tr("7 players"), 7));
    modes.insert("08p", GameModeStruct("08p", tr("8 players"), 8));
    modes.insert("08pd", GameModeStruct("08pd", tr("8 players (2 renegades)"), 8));
    modes.insert("08pz", GameModeStruct("08pz", tr("8 players (0 renegade)"), 8));
    modes.insert("08_defense", GameModeStruct("08_defense", tr("8 players (JianGe Defense)"), 8, "CCCCFFFF"));
    modes.insert("09p", GameModeStruct("09p", tr("9 players"), 9));
    modes.insert("10pd", GameModeStruct("10pd", tr("10 players"), 10));
    modes.insert("10p", GameModeStruct("10p", tr("10 players (1 renegade)"), 10));
    modes.insert("10pz", GameModeStruct("10pz", tr("10 players (0 renegade)"), 10));
    modes.insert("20p", GameModeStruct("20p", tr("20 players (1 renegade)"), 20));
    // Large rooms must carry explicit roles: the legacy identity table ends at 20.
    // Keep the ordinary identity reward/win policies; this initial ratio is experimental.
    modes.insert("50p", GameModeStruct("50p", tr("50 人局（1 主／23 忠／25 反／1 內，實驗性）"), 50,
        QStringLiteral("Z") + QString(23, QLatin1Char('C'))
            + QString(25, QLatin1Char('F')) + QStringLiteral("N")));

    for (int seats : {100, 1000}) {
        const QString id = QString::number(seats) + QStringLiteral("p");
        const QString roles = QStringLiteral("Z") + QString(seats / 2 - 2, QLatin1Char('C'))
            + QString(seats / 2, QLatin1Char('F')) + QStringLiteral("N");
        modes.insert(id, GameModeStruct(id, tr("%1 players (experimental identity)").arg(seats), seats, roles));
    }

    auto applyModePolicies = [this](const QString &id, const QString &reward, const QString &win) {
        modes[id].reward_policy = reward;
        modes[id].win_policy = win;
    };
    applyModePolicies(QStringLiteral("03_1v2"), QStringLiteral("doudizhu"), QStringLiteral("identity"));
    applyModePolicies(QStringLiteral("04_2v2"), QStringLiteral("happy"), QStringLiteral("team"));
    applyModePolicies(QStringLiteral("06_3v3"), QStringLiteral("official3v3"), QStringLiteral("3v3"));
    applyModePolicies(QStringLiteral("06_XMode"), QStringLiteral("none"), QStringLiteral("xmode"));
    applyModePolicies(QStringLiteral("08_defense"), QStringLiteral("none"), QStringLiteral("team"));
    applyModePolicies(QStringLiteral("04_boss"), QStringLiteral("none"), QStringLiteral("identity"));
    applyModePolicies(QStringLiteral("05_ol"), QStringLiteral("none"), QStringLiteral("identity"));
    applyModePolicies(QStringLiteral("06_ol"), QStringLiteral("none"), QStringLiteral("identity"));

    addModeGroup(QStringLiteral("身份模式"), QStringList()
                 << "02p" << "03p" << "04p" << "05p"
                 << "06p" << "06pd" << "07p"
                 << "08p" << "08pd" << "08pz"
                 << "09p" << "10p" << "10pd" << "10pz" << "20p" << "50p" << "100p" << "1000p");

    connect(qApp, SIGNAL(aboutToQuit()), this, SLOT(deleteLater()));

    startupPhase.next("engine.lua_extensions");
    m_loadingLuaDefinitions = true;
    if (loadPulse)
        lua_sethook(bootstrapLua, loadPulseHook, LUA_MASKCOUNT, 10000);
    const bool loadedLuaDefinitions = DoLuaScript(bootstrapLua, "lua/sanguosha.lua");
    if (loadPulse)
        lua_sethook(bootstrapLua, nullptr, 0, 0);
    if (!loadedLuaDefinitions)
        exit(1);
    QString authorError;
    if (!AuthorLuaSandbox::loadEnabledAuthorExtensions(bootstrapLua, false, &authorError))
        qCritical().noquote() << authorError;
    m_loadingLuaDefinitions = false;
    startupPhase.next("engine.package_complete");
    if (!QSanPackages::completeBoot(&packageError)) {
        qCritical().noquote() << "Unable to complete package boot:" << packageError;
        exit(1);
    }

    // Append after all content packages so existing physical IDs stay stable. Keep
    // these immutable copies outside the engine's package/skill discovery tree.
    m_originalCardCount = cards.size();
    m_repeatedCardPackages = std::make_unique<QObject>();
    QList<const Card *> repeatable;
    QHash<QString, QObject *> owners;
    for (const QString &name : {QStringLiteral("standard_cards"), QStringLiteral("maneuvering")}) {
        QObject *owner = new QObject(m_repeatedCardPackages.get());
        owner->setObjectName(name);
        owners.insert(name, owner);
        for (int id : m_packageCardIds.value(name)) {
            const Card *source = cards.at(id);
            if (!source->objectName().startsWith(QLatin1Char('_')) && !source->property("DerivativeCard").toBool())
                repeatable.append(source);
        }
    }
    m_repeatedSetSize = repeatable.size();
    for (int set = 0; set < QSanCards::extraIdentityDeckSets(QStringLiteral("1000p")); ++set) {
        for (const Card *source : std::as_const(repeatable)) {
            Card *copy = Card::Clone(source);
            if (!copy) qFatal("Cannot duplicate physical card %s", qPrintable(source->objectName()));
            copy->setParent(owners.value(source->getPackage()));
            for (const QByteArray &key : source->dynamicPropertyNames())
                copy->setProperty(key.constData(), source->property(key.constData()));
            copy->setId(cards.size());
            cards.append(copy);
        }
    }

    startupPhase.next("engine.resource_aliases");
    // Load resource aliases from JSON
    {
        QString aliasPath = "skins/resource_aliases.json";
        if (QFile::exists(aliasPath)) {
            JsonDocument doc = JsonDocument::fromFilePath(aliasPath);
            if (doc.isObject()) {
                JsonObject root = doc.object();
                for (auto catIt = root.constBegin(); catIt != root.constEnd(); ++catIt) {
                    QString category = catIt.key();
                    QVariant catVal = catIt.value();
                    if (catVal.canConvert<JsonObject>()) {
                        JsonObject entries = catVal.value<JsonObject>();
                        for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
                            addResourceAlias(category, it.key(), it.value().toString());
                    }
                }
            }
        }
    }

#ifdef Q_OS_ANDROID
	foreach (Skill*skill, findChildren<Skill*>()) {
		if(skill->isVisible()) skill->initMediaSource();
	}
#endif // Q_OS_ANDROID

    startupPhase.next("engine.finalize");
    if (isManualMode) {
        ManualSkillList allSkills;
        foreach (const General*general, getAllGenerals()) {
            allSkills.insert(general->getVisibleSkillList(), general);

            foreach (const QString &skillName, general->getRelatedSkillNames()) {
                const Skill*skill = getSkill(skillName);
                if (skill != nullptr && skill->isVisible())
                    allSkills.insert(skill, general);
            }
        }

        allSkills.sortByName();

        QList<ManualSkill*>::iterator j = allSkills.begin();
        QList<ManualSkill*>::iterator i = j;
        for (char c = 'a'; c <= 'z'; ++c) {
            while (j != allSkills.end()) {
                if ((*j)->baseName.startsWith(c))
                    ++j;
                else
                    break;
            }
            if (j - i > 1)
                allSkills.sortByTranslatedName(i, j);
            i = j;
        }

        static QDir dir("manual");
        if (!dir.exists())
            QDir::current().mkdir("manual");

        QList<ManualSkill*>::iterator iter = allSkills.begin();
        for (char c = 'a'; c <= 'z'; ++c) {
            QChar upper = QChar(c).toUpper();
            QFile file(QString("manual/Chapter%1.lua").arg(upper));
            if (file.open(QFile::WriteOnly | QFile::Truncate)) {
                QTextStream stream(&file);
                stream.setEncoding(QStringConverter::Utf8);

                ManualSkillList list;
                while (iter != allSkills.end()) {
                    if ((*iter)->baseName.startsWith(c)) {
                        list.insert(*iter);
                        ++iter;
                    } else
                        break;
                }

                QString info;
                if (list.isEmpty()) info = translate("Manual_Empty");
                else info = translate("Manual_Index") + list.join(" ");

                stream << translate("Manual_Head").arg(upper).arg(info).arg(getVersion())
						<< Qt::endl;

                for (QList<ManualSkill*>::iterator it = list.begin(); it < list.end(); ++it) {
                    ManualSkill*skill =*it;
                    QStringList generals;

                    foreach(const General*general, skill->relatedGenerals) {
                        generals << QString("%1-%2").arg(translate(general->getPackage())).arg(general->getBriefName());
                    }
                    stream << translate("Manual_Skill").arg(translate(skill->skill->objectName())).arg(generals.join(" ")).arg(skill->skill->getDescription())
                           << Qt::endl << Qt::endl;
                }

                list.clear();
                file.close();
            }
        }
        return;
    }
	Config.setValue("AutoSkillTypeColorReplacement", true);
	Config.setValue("AutoSuitReplacement", true);

	ZhinangCards << "ExNihilo" << "Dismantlement" << "Nullification" << "Qizhengxiangsheng"
			<< "Mantianguohai" << "Tiaojiyanmei" << "Binglinchengxia";// Add the initial advisory-card names.
	available_generals = generals;
    foreach (Card*c, cards) {
		if(patterns.contains(c->objectName())||c->getTypeId()>2) continue;
		patterns[c->objectName()] = new ExpPattern(c->getClassName());
	}
}

lua_State*Engine::getLuaState() const
{
    return m_bootstrapLua ? m_bootstrapLua->rawState() : nullptr;
}

SafeLuaMutex &Engine::getLuaMutex() const
{
    return lua_mutex;
}

bool Engine::isGameLuaRuntime() const
{
    return currentRoomRuntime() != nullptr;
}

bool Engine::isLuaDefinitionsLoaded() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    return runtime ? runtime->definitionsLoaded() : property("DoneLoading").toBool();
}

void Engine::finishLuaDefinitions()
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime)
        runtime->finishDefinitionLoading();
    else
        setProperty("DoneLoading", true);
}

void Engine::addTranslationEntry(const QString &key, const QString &value)
{
    if (AuthorLuaSandbox::stageTranslation(key, value))
        return;
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        runtime->addTranslationEntry(key, value);
        return;
    }
    m_translationCatalog.add(key, value);
}

bool Engine::addModes(const QString &key, const QString &value, const QString &roles)
{
    GameModeStruct mode(key, translate(value));
    if (!roles.isEmpty()) {
        mode.roles = roles;
        mode.player_count = roles.length();
    }
    return addGameMode(mode);
}

bool Engine::addGameMode(const GameModeStruct &mode)
{
    if (!mode.isValid()) {
        qWarning("Cannot register a game mode with an empty identifier.");
        return false;
    }
    if (modes.contains(mode.mode_id)) {
        qWarning("Game mode '%s' is already registered; the new definition was ignored.",
                 qPrintable(mode.mode_id));
        return false;
    }
    foreach (QChar abbreviation, mode.roles) {
        if (!m_roleByAbbreviation.contains(QString(abbreviation))) {
            qWarning("Game mode '%s' uses unregistered role abbreviation '%s'; the whole mode was rejected.",
                     qPrintable(mode.mode_id), qPrintable(QString(abbreviation)));
            return false;
        }
    }

    GameModeStruct registered = mode;
    registered.is_scenario = false;
    registered.is_mini_scene = false;
    if (registered.display_name.isEmpty())
        registered.display_name = translate(registered.mode_id);
    if (registered.player_count < 0 && !registered.roles.isEmpty())
        registered.player_count = registered.roles.length();

    modes.insert(registered.mode_id, registered);
    if (!registered.roles.isEmpty())
        mode_roles.insert(registered.mode_id, registered.roles);
    m_customModeIds.insert(registered.mode_id);
    return true;
}

Engine::~Engine()
{
    delete m_customScene;
    delete m_testScene;
    if (LuaRuntime::current() == m_bootstrapLua.get())
        LuaRuntime::setCurrentForThread(nullptr);
}

QStringList Engine::getModScenarioNames() const
{
    return m_scenarios.keys();
}

void Engine::addScenario(Scenario*scenario)
{
    // Lua definitions are loaded again for each room. Keep their scenarios in
    // that room's package registry; the lobby catalogue outlives those objects.
    if (currentRoomRuntime()) {
        addPackage(scenario);
        return;
    }
    m_scenarios[scenario->objectName()] = scenario;
    addPackage(scenario);
}

const Scenario*Engine::getScenario(const QString &name) const
{
	if (name == "test_scenario" && m_testScene)
		return m_testScene;
    if (RoomRuntime *runtime = currentRoomRuntime()) {
        if (const Scenario *scenario = qobject_cast<const Scenario *>(runtime->package(name)))
            return scenario;
        // A room must not execute callbacks from the bootstrap Lua VM.
        if (m_luaPackageNames.contains(name))
            return nullptr;
    }
	if (m_scenarios.contains(name))
		return m_scenarios[name];
	else if (m_miniScenes.contains(name))
		return m_miniScenes[name];
	else if (name == "custom_scenario")
		return m_customScene;
	return nullptr;
}

void Engine::addSkills(QList<const Skill*> all_skills)
{
    if (AuthorLuaSandbox::stageSkills(all_skills))
        return;
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        runtime->addSkills(all_skills);
        return;
    }
    QSanStartupTiming startupSkills("skills.register", QString(), true);
    foreach (const Skill* skill, all_skills) {
        if (skill) {
            if (m_loadingLuaDefinitions)
                m_luaSkillNames.insert(skill->objectName());
            if (m_skillRegistry.add(skill))
                qWarning() << tr("Duplicated skill : %1").arg(skill->objectName());
        } else {
            qWarning() << tr("The engine tries to add an invalid skill");
        }
    }
}
QList<const ProhibitSkill*> Engine::getProhibitSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<ProhibitSkill>(caches.prohibit, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.prohibitSkills(); }, m_luaSkillNames, [runtime] { return runtime->prohibitSkills(); });
}

// getDistanceSkills
QList<const DistanceSkill*> Engine::getDistanceSkills() const
{
    AiProbe::ScopedProbe probe(AiProbe::Slot_getDistanceSkills);
    RoomRuntime *runtime = currentRoomRuntime();
    DistanceSkillCache &cache = runtime ? runtime->definitions().distanceSkillCache()
                                       : *m_distanceSkillCache;
    // SkillSet::generation and alive players do not affect this definition
    // vector. Registries cover every category (including non-distance shadows),
    // and the exact exclusion set covers bootstrap Lua-definition filtering.
    return cachedMergedRuntimeSkills<DistanceSkill>(cache, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.distanceSkills(); }, m_luaSkillNames, [runtime] { return runtime->distanceSkills(); });
}

// getMaxCardsSkills
QList<const MaxCardsSkill*> Engine::getMaxCardsSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<MaxCardsSkill>(caches.maxCards, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.maxCardsSkills(); }, m_luaSkillNames, [runtime] { return runtime->maxCardsSkills(); });
}

// getTargetModSkills
QList<const TargetModSkill*> Engine::getTargetModSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<TargetModSkill>(caches.targetMod, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.targetModSkills(); }, m_luaSkillNames, [runtime] { return runtime->targetModSkills(); });
}

QList<const InvaliditySkill*> Engine::getInvaliditySkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<InvaliditySkill>(caches.invalidity, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.invaliditySkills(); }, m_luaSkillNames, [runtime] { return runtime->invaliditySkills(); });
}

QList<const TriggerSkill*> Engine::getGlobalTriggerSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    return mergedRuntimeSkills(runtime, m_skillRegistry.globalTriggerSkills(), m_luaSkillNames,
                               runtime ? runtime->globalTriggerSkills() : QList<const TriggerSkill *>());
}

// getAttackRangeSkills
QList<const AttackRangeSkill*> Engine::getAttackRangeSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<AttackRangeSkill>(caches.attackRange, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.attackRangeSkills(); }, m_luaSkillNames, [runtime] { return runtime->attackRangeSkills(); });
}

// getViewAsEquipSkills
QList<const ViewAsEquipSkill*> Engine::getViewAsEquipSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<ViewAsEquipSkill>(caches.viewAsEquip, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.viewAsEquipSkills(); }, m_luaSkillNames, [runtime] { return runtime->viewAsEquipSkills(); });
}

// getCardLimitSkills
QList<const CardLimitSkill*> Engine::getCardLimitSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    DefinitionListCaches &caches = runtime ? runtime->definitions().definitionListCaches()
                                           : *m_definitionListCaches;
    return cachedMergedRuntimeSkills<CardLimitSkill>(caches.cardLimit, runtime, m_skillRegistry,
        [this] { return m_skillRegistry.cardLimitSkills(); }, m_luaSkillNames, [runtime] { return runtime->cardLimitSkills(); });
}

// getProhibitPindianSkills
QList<const ProhibitPindianSkill*> Engine::getProhibitPindianSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    return mergedRuntimeSkills(runtime, m_skillRegistry.prohibitPindianSkills(), m_luaSkillNames,
                               runtime ? runtime->prohibitPindianSkills() : QList<const ProhibitPindianSkill *>());
}

// A card class that no deck holds declares Q_CLASSINFO("CardName", "<object name>"), so that
// cloneCard() and Card::Parse() also find it by the name its cards carry.
static void addCardNameMetaObject(QHash<QString, const QMetaObject *> &metaobjects, const QMetaObject *meta)
{
	const int info = meta->indexOfClassInfo("CardName");
	if (info < meta->classInfoOffset()) return;
	const QString name = QString::fromLatin1(meta->classInfo(info).value());
	if (!metaobjects.contains(name)) metaobjects.insert(name, meta);
}

void Engine::addPackage(Package*package)
{
    if (AuthorLuaSandbox::stagePackage(package))
        return;
    markPackageSkillContracts(package);
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        runtime->addPackage(package);
        return;
    }
    QSanStartupTiming startupPhase("package.registration_lookup", QString(), true);
    if (findChild<const Package*>(package->objectName(), Qt::FindDirectChildrenOnly))
        return;

    startupPhase.next("package.cards_patterns");
    m_rulesPackageOrder.append(package->objectName());
    package->setParent(this);
    //sp_convert_pairs.unite(package->getConvertPairs());
    const auto &packagePatterns = package->getPatterns();
    for (auto it = packagePatterns.cbegin(); it != packagePatterns.cend(); ++it)
        patterns.insert(it.key(), it.value());
    {
        const QMultiMap<QString, QString> packageRelations = package->getRelatedSkills();
        qsanPrependMultiMap(related_skills, packageRelations);
        for (auto it = packageRelations.cbegin(); it != packageRelations.cend(); ++it)
            indexRelatedSkill(it.key(), it.value());
    }

	foreach (Card*card, package->findChildren<Card*>()) {
        card->setId(cards.length());
        cards << card;
		m_packageCardIds[package->objectName()] << card->getId();
		if (m_loadingLuaDefinitions) {
			m_luaCardIds.insert(card->getId());
		}
		if (registerOriginalHegemonyCardTemplate(name2cards, card)) continue;
		if(name2cards.contains(card->objectName())) continue;
		name2cards.insert(card->objectName(), card);
		if(card->objectName()=="slash") name2cards.insert("normal_slash", card);
		if(name2cards.contains(card->getClassName())) continue;
		name2cards.insert(card->getClassName(), card);/*
        if (card->inherits("LuaBasicCard")) {
            if(luaBasicCards.contains(card->objectName())) continue;
            luaBasicCards.insert(card->getClassName(), card);
            luaBasicCards.insert(card->objectName(), card);
        } else if (card->inherits("LuaTrickCard")) {
            if(luaTrickCards.contains(card->objectName())) continue;
            luaTrickCards.insert(card->getClassName(), card);
            luaTrickCards.insert(card->objectName(), card);
        } else if (card->inherits("LuaWeapon")) {
            if(luaWeapons.contains(card->objectName())) continue;
            luaWeapons.insert(card->getClassName(), card);
            luaWeapons.insert(card->objectName(), card);
        } else if (card->inherits("LuaArmor")) {
            if(luaArmors.contains(card->objectName())) continue;
            luaArmors.insert(card->getClassName(), card);
            luaArmors.insert(card->objectName(), card);
        } else if (card->inherits("LuaOffensiveHorse")) {
            if(LuaOffensiveHorses.contains(card->objectName())) continue;
            LuaOffensiveHorses.insert(card->getClassName(), card);
            LuaOffensiveHorses.insert(card->objectName(), card);
        } else if (card->inherits("LuaDefensiveHorse")) {
            if(LuaDefensiveHorses.contains(card->objectName())) continue;
            LuaDefensiveHorses.insert(card->getClassName(), card);
            LuaDefensiveHorses.insert(card->objectName(), card);
        } else if (card->inherits("LuaTreasure")) {
            if(luaTreasures.contains(card->objectName())) continue;
			luaTreasures.insert(card->getClassName(), card);
            luaTreasures.insert(card->objectName(), card);
        } else if(!metaobjects.contains(card->objectName())){
            const QMetaObject*meta = card->metaObject();
			metaobjects.insert(meta->className(), meta);
			metaobjects.insert(card->objectName(), meta);
			className2objectName.insert(meta->className(), card->objectName());
        }*/
    }

    startupPhase.next("package.skill_collect");
	QList<const Skill*> sks = package->getSkills();
	sks << package->findChildren<const Skill*>();
    foreach (const Skill*skill, sks) {
		if (!skill) {
			qWarning() << "Engine::addPackage - found nullptr skill in package:" << package->objectName();
			continue;
		}
		if(skill->getWakedSkills().isEmpty()) continue;
        foreach (QString sk_name, skill->getWakedSkills().split(",")) {
            if (sk_name.startsWith("#")) {
				related_skills.insert(skill->objectName(), sk_name);
				indexRelatedSkill(skill->objectName(), sk_name);
			}
        }
    }
    startupPhase.next("package.skills");
	addSkills(sks);

    startupPhase.next("package.generals_metaobjects");
    foreach (General*general, package->findChildren<General*>()) {
		if (m_loadingLuaDefinitions)
			m_luaGeneralNames.insert(general->objectName());
        foreach (QString skill_name, general->getExtraSkillSet()) {
            if (skill_name.startsWith("#")) continue;
			foreach(QString name, related_skills.values(skill_name)){
				if (name.startsWith("#")) general->addSkill(name);
			}
			const Skill *skill = getSkill(skill_name);
			if (skill && skill->inherits("PreSelectionMetaSkill"))
				general->addPreSelectionSkill(skill_name);
        }
		generals.insert(general->objectName(), general);
    }
	if (m_loadingLuaDefinitions)
		m_luaPackageNames.insert(package->objectName());

    foreach(const QMetaObject*meta, package->getMetaObjects()){
		//name2cards.insert(meta->className(),(const Card*)meta->newInstance());
		metaobjects.insert(meta->className(), meta);
		addCardNameMetaObject(metaobjects, meta);
	}
}

void Engine::addBanPackage(const QString &package_name)
{
    if (!Config.BanPackages.contains(package_name))
        Config.BanPackages << package_name;
}

QStringList Engine::getBanPackages() const
{
    return Config.BanPackages;
}

bool Engine::isPackageBanned(const QString &package) const
{
    return Config.BanPackages.contains(package);
}

QList<const Package*> Engine::getPackages() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (!runtime)
        return findChildren<const Package*>(QString(), Qt::FindDirectChildrenOnly);
    QList<const Package *> result = runtime->packages();
    foreach (const Package *package, findChildren<const Package *>(QString(), Qt::FindDirectChildrenOnly))
        if (!m_luaPackageNames.contains(package->objectName())
            && !runtime->package(package->objectName())) result << package;
    return result;
}

QJsonObject Engine::rulesBundleIdentity() const
{
    return QSanRules::exportIdentity(*this, m_rulesLuaSnapshot);
}

Package*Engine::getPackage(const QString &package_name)
{
	RoomRuntime *runtime = currentRoomRuntime();
	if (runtime) {
		const Package *package = runtime->package(package_name);
		if (package) return const_cast<Package *>(package);
		if (m_luaPackageNames.contains(package_name)) return nullptr;
		Package *basePackage = findChild<Package *>(package_name, Qt::FindDirectChildrenOnly);
		if (basePackage && runtime->isLoadingDefinitions())
			return runtime->packageOverlay(basePackage);
		return basePackage;
	}
	return findChild<Package*>(package_name, Qt::FindDirectChildrenOnly);
}

Package *Engine::clonePackageDefinition(const QString &objectName) const
{
    EnginePackageFactory factory = m_packageFactories.value(objectName, nullptr);
    return factory ? factory() : nullptr;
}

void Engine::setPackage(Package*package)
{
    markPackageSkillContracts(package);
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        runtime->setPackage(package);
        return;
    }
    //package->setParent(this);
    //patterns.unite(package->getPatterns());
    {
        const QMultiMap<QString, QString> packageRelations = package->getRelatedSkills();
        qsanPrependMultiMap(related_skills, packageRelations);
        for (auto it = packageRelations.cbegin(); it != packageRelations.cend(); ++it)
            indexRelatedSkill(it.key(), it.value());
    }
    //sp_convert_pairs.unite(package->getConvertPairs());

    foreach (Card*card, package->findChildren<Card*>()) {
        if (card->getId()>=0||cards.contains(card)) continue;
		card->setId(cards.length());
        cards << card;
		m_packageCardIds[package->objectName()] << card->getId();
		if (m_loadingLuaDefinitions) {
			m_luaCardIds.insert(card->getId());
		}
		if (registerOriginalHegemonyCardTemplate(name2cards, card)) continue;
		if(name2cards.contains(card->objectName())) continue;
		name2cards.insert(card->objectName(), card);
		if(name2cards.contains(card->getClassName())) continue;
		name2cards.insert(card->getClassName(), card);/*
        if (card->inherits("LuaBasicCard")) {
            if(luaBasicCards.contains(card->objectName())) continue;
            luaBasicCards.insert(card->getClassName(), card);
            luaBasicCards.insert(card->objectName(), card);
        } else if (card->inherits("LuaTrickCard")) {
            if(luaTrickCards.contains(card->objectName())) continue;
            luaTrickCards.insert(card->getClassName(), card);
            luaTrickCards.insert(card->objectName(), card);
        } else if (card->inherits("LuaWeapon")) {
            if(luaWeapons.contains(card->objectName())) continue;
            luaWeapons.insert(card->getClassName(), card);
            luaWeapons.insert(card->objectName(), card);
        } else if (card->inherits("LuaArmor")) {
            if(luaArmors.contains(card->objectName())) continue;
            luaArmors.insert(card->getClassName(), card);
            luaArmors.insert(card->objectName(), card);
        } else if (card->inherits("LuaOffensiveHorse")) {
            if(LuaOffensiveHorses.contains(card->objectName())) continue;
            LuaOffensiveHorses.insert(card->getClassName(), card);
            LuaOffensiveHorses.insert(card->objectName(), card);
        } else if (card->inherits("LuaDefensiveHorse")) {
            if(LuaDefensiveHorses.contains(card->objectName())) continue;
            LuaDefensiveHorses.insert(card->getClassName(), card);
            LuaDefensiveHorses.insert(card->objectName(), card);
        } else if (card->inherits("LuaTreasure")) {
            if(luaTreasures.contains(card->objectName())) continue;
			luaTreasures.insert(card->getClassName(), card);
            luaTreasures.insert(card->objectName(), card);
        } else if(!metaobjects.contains(card->objectName())){
            const QMetaObject*meta = card->metaObject();
			metaobjects.insert(meta->className(), meta);
			metaobjects.insert(card->objectName(), meta);
			className2objectName.insert(meta->className(), card->objectName());
        }*/
    }

    QList<const Skill *> newSkills;
    foreach (const Skill* skill, package->getSkills() + package->findChildren<const Skill*>()) {
        if (!skill) continue;
        if (m_skillRegistry.contains(skill->objectName())) continue;

        // Cast away const so QPointer can track the Skill object.
        //
        newSkills << skill;

        if (skill->getWakedSkills().isEmpty()) continue;
        foreach (QString sk_name, skill->getWakedSkills().split(",")) {
            if (sk_name.startsWith("#")) {
                related_skills.insert(skill->objectName(), sk_name);
                indexRelatedSkill(skill->objectName(), sk_name);
            }
        }
    }

    addSkills(newSkills);

    foreach (General*general, package->findChildren<General*>()) {
        if (generals.contains(general->objectName())) continue;
        foreach (QString skill_name, general->getExtraSkillSet()) {
            if (skill_name.startsWith("#")) continue;
			foreach(QString name, related_skills.values(skill_name)){
				if (name.startsWith("#")) general->addSkill(name);
			}
        }
        generals.insert(general->objectName(), general);
		if (m_loadingLuaDefinitions)
			m_luaGeneralNames.insert(general->objectName());
    }
    foreach(const QMetaObject*meta, package->getMetaObjects()){
		if(metaobjects.contains(meta->className())) continue;
		//name2cards.insert(meta->className(),(const Card*)meta->newInstance());
		metaobjects.insert(meta->className(), meta);
		addCardNameMetaObject(metaobjects, meta);
	}
}

QStringList Engine::getZhinangCards() const
{
    return ZhinangCards;
}

void Engine::setZhinangCard(const QString &flag)
{
    if (flag.startsWith("-")){
		ZhinangCards.removeOne(flag.mid(1));
	}else if (!ZhinangCards.contains(flag))
		ZhinangCards << flag;
}

QString Engine::translate(const QString &to_translate, bool initial) const
{
    if(to_translate.isEmpty()) return "";
	RoomRuntime *runtime = currentRoomRuntime();
	if (runtime && runtime->hasTranslation(to_translate))
		return runtime->translate(to_translate, initial);
	if(to_translate.contains("\\")){
		QString res;
		foreach(QString str, to_translate.split("\\")) {
			if (runtime && runtime->hasTranslation(str))
				res += runtime->translate(str, initial);
			else
				res += m_translationCatalog.translate(str, initial);
		}
		return res;
	}
	return m_translationCatalog.translate(to_translate, initial);
}

QVariantMap Engine::translationTable() const
{
    return m_translationCatalog.table();
}

int Engine::getRoleIndex() const
{
	if (ServerInfo.GameMode == "06_3v3" || ServerInfo.GameMode == "06_XMode")
		return 4;
	else if (ServerInfo.EnableHegemony)
		return 5;
	return 1;
}

const CardPattern*Engine::getPattern(const QString &name, bool extra) const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        const CardPattern *runtimePattern = runtime->pattern(name);
        if (runtimePattern) return runtimePattern;
    }
    const CardPattern*ptn = patterns.value(name, nullptr);
    if (ptn) return ptn;
	else if(extra){
		ExpPattern*expptn = new ExpPattern(name);
		patterns.insert(name, expptn);
		return expptn;
	}
	return nullptr;
}

bool Engine::matchPattern(const QString &pattern, const Player*player, const Card*card) const
{
    const CardPattern*ptn = getPattern(pattern, true);
    if (ptn) return ptn->match(player, card);
	return false;
}

bool Engine::matchExpPattern(const QString &pattern, const Player*player, const Card*card) const
{
    ExpPattern*ptn = exp_patterns.value(pattern, nullptr);
    if (ptn==nullptr) {
		ptn = new ExpPattern(pattern);
		exp_patterns.insert(pattern, ptn);
	}
	return ptn->match(player, card);
	/*
	ExpPattern p(pattern);
    return p.match(player, card);*/
}

Card::HandlingMethod Engine::getCardHandlingMethod(const QString &method_name) const
{
    if (method_name == "use")
        return Card::MethodUse;
    else if (method_name == "response")
        return Card::MethodResponse;
    else if (method_name == "discard")
        return Card::MethodDiscard;
    else if (method_name == "recast")
        return Card::MethodRecast;
    else if (method_name == "pindian")
        return Card::MethodPindian;
    else if (method_name == "ignore")
        return Card::MethodIgnore;
    else if (method_name == "effect")
        return Card::MethodEffect;
    else if (method_name == "move")
        return Card::MethodMove;
    else if (method_name == "get")
        return Card::MethodGet;
    else {
        Q_ASSERT(false);
        return Card::MethodNone;
    }
}

QList<const Skill*> Engine::getRelatedSkills(const QString &skill_name) const
{
    QList<const Skill*> relateds;
	QStringList names = related_skills.values(skill_name);
	RoomRuntime *runtime = currentRoomRuntime();
	if (runtime) names << runtime->relatedSkillNames(skill_name);
	names.removeDuplicates();
	foreach(QString name, names){
		const Skill*sk = getSkill(name);
		if(sk) relateds << sk;
	}
    return relateds;
}

void Engine::indexRelatedSkill(const QString &mainSkill, const QString &relatedSkill)
{
    const auto existing = m_mainSkillByRelated.constFind(relatedSkill);
    if (existing == m_mainSkillByRelated.constEnd() || mainSkill < existing.value())
        m_mainSkillByRelated.insert(relatedSkill, mainSkill);
}

const Skill*Engine::getMainSkill(const QString &skill_name) const
{
	if(skill_name.startsWith("#")){
		const auto main = m_mainSkillByRelated.constFind(skill_name);
		if (main != m_mainSkillByRelated.constEnd())
			return getSkill(main.value());
	}
    return getSkill(skill_name);
}

const General*Engine::getGeneral(const QString &name) const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        const General *runtimeGeneral = runtime->general(name);
        if (runtimeGeneral) return runtimeGeneral;
        if (m_luaGeneralNames.contains(name)) return nullptr;
    }
    return generals.value(name, nullptr);
}

QList<const General *> Engine::getAllGenerals() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (!runtime)
        return findChildren<const General *>();
    QList<const General *> result = runtime->generals();
    foreach (const General *general, findChildren<const General *>())
        if (!m_luaGeneralNames.contains(general->objectName())
            && !runtime->general(general->objectName())) result << general;
    return result;
}

int Engine::getGeneralCount(bool include_banned, const QString &kingdom) const
{
    int total = 0;
	const bool hegemony = HegemonyMode::enabledForCatalog(currentRoomRuntime() != nullptr);
	QStringList banPackages = ServerInfo.BanPackages;
	if (ServerInfo.GameMode == "03_1v2")
		banPackages << Config.value("Banlist/Doudizhu").toStringList();
	else if (ServerInfo.GameMode == "04_2v2")
		banPackages << Config.value("Banlist/Happy2v2").toStringList();
	else if (ServerInfo.GameMode.contains("_mini_")||ServerInfo.GameMode=="custom_scenario"||isNormalGameMode(ServerInfo.GameMode))
		banPackages << Config.value("Banlist/Roles").toStringList();
	if (hegemony)
		banPackages << Config.value("Banlist/Hegemony").toStringList();
	if(include_banned)
		banPackages.clear();
	foreach (const General*general, getAllGenerals()) {
        if (banPackages.contains(general->getPackage())||banPackages.contains(general->objectName())||isGeneralHidden(general->objectName()))
            continue;
        if (ServerInfo.Enable2ndGeneral&&BanPair::isBanned(general->objectName()))
            continue;
		if (kingdom.isEmpty()||general->getKingdoms().contains(kingdom))
			total++;
    }

    // special case for neo standard package
    if (banPackages.contains("standard") && total<5) {
        if(kingdom.isEmpty())
			total += 4;
		else if (kingdom == "wei")
            ++total; // zhenji
        else if (kingdom == "shu")
            ++total; // zhugeliang
        else if (kingdom == "wu")
            total += 2; // suanquan && sunshangxiang
    }

    return total;
}

void Engine::registerRoom(EngineRuntimeContext *room)
{
    m_mutex.lock();
    m_rooms[QThread::currentThread()] = room;
    m_mutex.unlock();
}

EngineRuntimeContext *Engine::swapCurrentRoomContext(EngineRuntimeContext *context)
{
    QMutexLocker locker(&m_mutex);
    QThread *thread = QThread::currentThread();
    EngineRuntimeContext *previous = m_rooms.value(thread, nullptr);
    if (context)
        m_rooms.insert(thread, context);
    else
        m_rooms.remove(thread);
    return previous;
}

RoomRuntime *Engine::currentRoomRuntime() const
{
    EngineRuntimeContext *context = const_cast<Engine *>(this)->currentRoomContext();
    return context ? context->roomRuntime() : nullptr;
}

EngineRuntimeContextScope::EngineRuntimeContextScope(Engine &engine, EngineRuntimeContext *context)
    : m_engine(engine), m_previous(engine.swapCurrentRoomContext(context))
{
}

EngineRuntimeContextScope::~EngineRuntimeContextScope()
{
    m_engine.swapCurrentRoomContext(m_previous);
}

void Engine::unregisterRoom()
{
    m_mutex.lock();
    m_rooms.remove(QThread::currentThread());
    m_mutex.unlock();
}

QObject*Engine::currentRoomObject()
{
	QObject *room = nullptr;
	m_mutex.lock();
	EngineRuntimeContext *context = m_rooms.value(QThread::currentThread(), nullptr);
	if (context)
		room = context->runtimeObject();
	//Q_ASSERT(room);
	m_mutex.unlock();
	return room;
}

EngineRuntimeContext *Engine::currentRoomContext()
{
    QMutexLocker locker(&m_mutex);
    return m_rooms.value(QThread::currentThread(), nullptr);
}

Room*Engine::currentRoom()
{
	return qobject_cast<Room *>(currentRoomObject());
}

RoomState*Engine::currentRoomState()
{
	EngineRuntimeContext *context = currentRoomContext();
	return context ? context->roomState() : nullptr;
}

const Player*Engine::getCardOwner(int card_id)
{
	EngineRuntimeContext *context = currentRoomContext();
	return context ? context->cardOwner(card_id) : nullptr;
}

Player::Place Engine::getCardPlace(int card_id)
{
	EngineRuntimeContext *context = currentRoomContext();
	return context ? context->cardPlace(card_id) : Player::PlaceUnknown;
}

QString Engine::getCurrentCardUsePattern()
{
    return currentRoomState()->getCurrentCardUsePattern();
}

CardUseStruct::CardUseReason Engine::getCurrentCardUseReason()
{
    return currentRoomState()->getCurrentCardUseReason();
}

QString Engine::getDyingSaveTarget(const Player *saver)
{
    const RoomState *state = currentRoomState();
    return saver && state->getDyingSaver() == saver->objectName()
        ? state->getDyingSaveTarget() : QString();
}

QString Engine::findConvertFrom(const QString &general_name) const
{
    foreach (QString general, sp_convert_pairs.keys()) {
        if (sp_convert_pairs.values(general).contains(general_name))
            return general;
    }
    return "";
}

bool Engine::isGeneralHidden(const QString &general_name) const
{
    if(extra_hidden_generals.contains(general_name)) return true;
    if(removed_hidden_generals.contains(general_name)) return false;
	const General*general = getGeneral(general_name);
    return general&&general->isHidden();
}

WrappedCard*Engine::getWrappedCard(int cardId)
{
    //WrappedCard*wrappedCard = qobject_cast<WrappedCard*>(getCard(cardId));
    //Q_ASSERT(wrappedCard && wrappedCard->getId() == cardId);
    return qobject_cast<WrappedCard*>(getCard(cardId));//wrappedCard;
}

Card*Engine::getCard(int cardId, bool)
{
	/*QObject*room = currentRoomObject();
    Q_ASSERT(room || !need_Q_ASSERT);
    if (!room && !need_Q_ASSERT) return nullptr;
    Room*serverRoom = qobject_cast<Room*>(room);
    Card*card = nullptr;
    if (serverRoom != nullptr)
        card = serverRoom->getCard(cardId);
    else {
        Client*clientRoom = qobject_cast<Client*>(room);
        Q_ASSERT(clientRoom != nullptr || !need_Q_ASSERT);
        if (!need_Q_ASSERT && clientRoom == nullptr) return nullptr;
        card = clientRoom->getCard(cardId);
    }
    Q_ASSERT(card || !need_Q_ASSERT);
    if (!need_Q_ASSERT && !card) return nullptr;
    return card;*/
	EngineRuntimeContext *context = currentRoomContext();
	return context ? context->card(cardId) : nullptr;
}

const Card*Engine::getEngineCard(int cardId) const
{
	RoomRuntime *runtime = currentRoomRuntime();
	if (runtime) {
		const Card *runtimeCard = runtime->engineCard(cardId);
		if (runtimeCard) return runtimeCard;
		if (m_luaCardIds.contains(cardId)) return nullptr;
	}
	return cards.value(cardId,nullptr);
}

Card*Engine::cloneCard(const Card*card) const
{
	// A physical HEG copy retains its actual factory. A same-name Lua template
	// must not replace a native card, including when the input is wrapped.
	const bool physicalHegemony = isOriginalHegemonyCardPackage(card->getPackage());
    Card*result = physicalHegemony ? Card::Clone(card->getRealCard())
        : cloneCard(card->objectName(), card->getSuit(), card->getNumber(), card->getFlags());
    if (result){
		if (physicalHegemony) {
			result->setObjectName(card->objectName());
			result->clearFlags();
			for (const QString &flag : card->getFlags()) result->setFlags(flag);
		}
		result->setId(card->getEffectiveId());
		result->setTransferable(card->isTransferable());
		result->setSkillName(card->getSkillName(false));
		result->setSkillInstanceId(card->getSkillInstanceId());
		result->setSourceSkill(card->getSourceSkillName(), card->getSourceSkillInstanceId());
		result->setActivationSkill(card->getActivationSkillName(), card->getActivationSkillInstanceId());
	}
    return result;
}

Card*Engine::cloneCard(const QString &name, Card::Suit suit, int number, const QStringList &flags) const
{
    Card*card = nullptr;
	RoomRuntime *runtime = currentRoomRuntime();
	const bool hegemony = HegemonyMode::enabledForCatalog(runtime != nullptr);
	const Card *modeTemplate = hegemony ? name2cards.value(QStringLiteral("heg:") + name, nullptr) : nullptr;
	if (modeTemplate && runtime) {
		// Resolve the physical template, not just its class: multiple horses share a class.
		const Card *overlay = runtime->engineCard(modeTemplate->getId());
		if (overlay && overlay->metaObject() == modeTemplate->metaObject()
			&& overlay->objectName() == modeTemplate->objectName()) modeTemplate = overlay;
	}
	const Card *cardTemplate = modeTemplate ? modeTemplate : (runtime ? runtime->cardTemplate(name) : nullptr);
	if (!hegemony && cardTemplate && isOriginalHegemonyCardPackage(cardTemplate->getPackage())
		&& name != QString::fromLatin1(cardTemplate->metaObject()->className()))
		cardTemplate = nullptr;
	if (!cardTemplate) cardTemplate = name2cards.value(name, nullptr);
	if(cardTemplate){
		const Card*lcard = cardTemplate;
		if(lcard->inherits("LuaBasicCard"))
			card = qobject_cast<const LuaBasicCard*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaTrickCard"))
			card = qobject_cast<const LuaTrickCard*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaWeapon"))
			card = qobject_cast<const LuaWeapon*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaArmor"))
			card = qobject_cast<const LuaArmor*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaOffensiveHorse"))
			card = qobject_cast<const LuaOffensiveHorse*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaDefensiveHorse"))
			card = qobject_cast<const LuaDefensiveHorse*>(lcard)->clone(suit,number);
		else if(lcard->inherits("LuaTreasure"))
			card = qobject_cast<const LuaTreasure*>(lcard)->clone(suit,number);
		else
			card = qobject_cast<Card*>(lcard->metaObject()->newInstance(Q_ARG(Card::Suit,suit),Q_ARG(int,number)));
	}else if(metaobjects.contains(name))
		card = qobject_cast<Card*>(metaobjects.value(name)->newInstance(Q_ARG(Card::Suit, suit), Q_ARG(int, number)));
	/*if (metaobjects.contains(name)){
		QObject*card_obj = metaobjects.value(name)->newInstance(Q_ARG(Card::Suit, suit), Q_ARG(int, number));
		card_obj->setObjectName(className2objectName.value(name, name));
		card = qobject_cast<Card*>(card_obj);
	}else if (luaBasicCards.contains(name)) {
		const LuaBasicCard*lcard = qobject_cast<const LuaBasicCard*>(luaBasicCards.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (luaTrickCards.contains(name)) {
		const LuaTrickCard*lcard = qobject_cast<const LuaTrickCard*>(luaTrickCards.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (luaWeapons.contains(name)) {
		const LuaWeapon*lcard = qobject_cast<const LuaWeapon*>(luaWeapons.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (luaArmors.contains(name)) {
		const LuaArmor*lcard = qobject_cast<const LuaArmor*>(luaArmors.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (LuaOffensiveHorses.contains(name)) {
		const LuaOffensiveHorse*lcard = qobject_cast<const LuaOffensiveHorse*>(LuaOffensiveHorses.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (LuaDefensiveHorses.contains(name)) {
		const LuaDefensiveHorse*lcard = qobject_cast<const LuaDefensiveHorse*>(LuaDefensiveHorses.value(name));
		if (lcard) card = lcard->clone(suit, number);
	} else if (luaTreasures.contains(name)) {
		const LuaTreasure*lcard = qobject_cast<const LuaTreasure*>(luaTreasures.value(name));
		if (lcard) card = lcard->clone(suit, number);
    }*/
    if (card!=nullptr){
		card->clearFlags();
		foreach(QString flag, flags)
			card->setFlags(flag);
		if (cardTemplate && isOriginalHegemonyCardPackage(cardTemplate->getPackage()))
			card->setObjectName(cardTemplate->objectName());
		else if(name!=card->getClassName())
			card->setObjectName(name);
	}
    return card;
}

SkillCard*Engine::cloneSkillCard(const QString &name) const
{
	RoomRuntime *runtime = currentRoomRuntime();
	const Card *runtimeTemplate = runtime ? runtime->cardTemplate(name) : nullptr;
	if (runtimeTemplate)
		return qobject_cast<SkillCard *>(runtimeTemplate->metaObject()->newInstance());
	if(metaobjects.contains(name))
		return qobject_cast<SkillCard*>(metaobjects.value(name)->newInstance());
    if (name2cards.contains(name))
		return qobject_cast<SkillCard*>(name2cards.value(name)->metaObject()->newInstance());
	return nullptr;
}

#ifndef USE_BUILDBOT
QString Engine::getVersionNumber() const
{
    return QString::fromLatin1(QSanVersion::Number);
}
#endif

QString Engine::getVersion() const
{
    QString version_number = getVersionNumber(), mod_name = getMODName();
    if (mod_name == "official") return version_number;
    else return QString("%1:%2").arg(version_number).arg(mod_name);
}

QString Engine::getVersionName() const
{
    return "V2";
}

QString Engine::getMODName() const
{
    return "official";
}

QStringList Engine::getExtensions() const
{
    QStringList extensions;
    foreach (const Package*package, getPackages()) {
        if (package->inherits("Scenario")) continue;
        extensions << package->objectName();
    }
    return extensions;
}

QStringList Engine::getKingdoms() const
{
    LuaLocker locker;
    static QStringList kingdoms = GetConfigFromLuaState(getLuaState(), "kingdoms").toStringList();
    return kingdoms;
}

QString Engine::getKingdomColor(const QString &kingdom) const
{
    static QMap<QString, QString> color_map;
    if (color_map.isEmpty()) {
        LuaLocker locker;
        QVariantMap map = GetValueFromLuaState(getLuaState(), "config", "kingdom_colors").toMap();
        QMapIterator<QString, QVariant> itor(map);
        while (itor.hasNext()) {
            itor.next();
            QString color = itor.value().toString();
            if (color.isEmpty()) {
                qWarning("Invalid color for kingdom %s", qPrintable(itor.key()));
                color = QStringLiteral("#808080");
            }
            color_map[itor.key()] = color;
        }
        //Q_ASSERT(!color_map.isEmpty());
    }
    return color_map.value(kingdom);
}

QMap<QString, QString> Engine::getSkillTypeColorMap() const
{
    static QMap<QString, QString> color_map;
    if (color_map.isEmpty()) {
        LuaLocker locker;
        QVariantMap map = GetValueFromLuaState(getLuaState(), "config", "skill_type_colors").toMap();
        QMapIterator<QString, QVariant> itor(map);
        while (itor.hasNext()) {
            itor.next();
            QString color = itor.value().toString();
            if (color.isEmpty()) {
                qWarning("Invalid color for skill type %s", qPrintable(itor.key()));
                color = QStringLiteral("#808080");
            }
            color_map[itor.key()] = color;
        }
        //Q_ASSERT(!color_map.isEmpty());
    }
    return color_map;
}

QStringList Engine::getChattingEasyTexts() const
{
    return EngineChatCatalog::easyTexts(*this);
}

QList<EasyTextItem> Engine::getChattingEasyTextItems(const QString &general_name) const
{
    return EngineChatCatalog::easyTextItems(*this, general_name);
}

QString Engine::getSetupString() const
{
    QString flags;
    if (Config.RandomSeat)
        flags.append("R");
    if (Config.EnableCheat)
        flags.append("C");
    if (Config.EnableCheat && Config.FreeChoose)
        flags.append("F");
    if (Config.Enable2ndGeneral)
        flags.append("S");
    if (Config.EnableHegemony)
        flags.append("H");
    if (Config.EnableMeleeMode)
        flags.append("E");
    if (Config.EnableAI)
        flags.append("A");
    if (Config.DisableChat)
        flags.append("M");

    if (Config.MaxHpScheme == 1)
        flags.append("1");
    else if (Config.MaxHpScheme == 2)
        flags.append("2");
    else if (Config.MaxHpScheme == 3)
        flags.append("3");
    else if (Config.MaxHpScheme == 0) {
        char c = Config.Scheme0Subtraction + 5 + 'a'; // from -5 to 12
        flags.append(c);
    }

    QString mode = Config.GameMode.mode_id;
    if (mode == "02_1v1")
        mode += Config.value("1v1/Rule", "2013").toString();
    else if (mode == "06_3v3")
        mode += Config.value("3v3/OfficialRule", "2013").toString();
    QStringList setup_items;
    setup_items << Config.ServerName.toUtf8().toBase64() << mode
		<< QString::number(Config.OperationNoLimit ? 0 : Config.OperationTimeout)
        << QString::number(Config.NullificationCountDown)
        << getBanPackages().join("+") << flags;

    return setup_items.join(":");
}

QMap<QString, GameModeStruct> Engine::getAvailableModes() const
{
    return modes;
}

GameModeStruct Engine::getGameMode(const QString &mode_id) const
{
    if (modes.contains(mode_id))
        return modes.value(mode_id);

    const Scenario *scenario = getScenario(mode_id);
    if (scenario) {
        GameModeStruct mode(mode_id, translate(mode_id), scenario->getPlayerCount(), scenario->getRoles());
        mode.is_mini_scene = m_miniScenes.contains(mode_id);
        mode.is_scenario = !mode.is_mini_scene;
        return mode;
    }

    return GameModeStruct();
}

bool Engine::isCustomGameMode(const QString &mode_id) const
{
    return m_customModeIds.contains(mode_id);
}

QString Engine::getModeName(const QString &mode) const
{
    if (modes.contains(mode)) return modes.value(mode).display_name;
    else return tr("%1 [Scenario mode]").arg(translate(mode));
}

int Engine::getPlayerCount(const QString &mode) const
{
    if (modes.contains(mode)) {
        GameModeStruct gameMode = modes.value(mode);
        if (gameMode.player_count > 0) {
            return gameMode.player_count;
        }
        if (!gameMode.roles.isEmpty()) {
            return gameMode.roles.length();
        }
    }

    if (modes.contains(mode) || isNormalGameMode(mode)) { // hidden pz settings?
		if (mode_roles.contains(mode))
			return mode_roles.value(mode).length();
		static QRegularExpression rx("(\\d+)");
		const QRegularExpressionMatch match = rx.match(mode);
		if (match.hasMatch())
			return match.captured(1).toInt();
    } else {
        // scenario mode
        const Scenario*scenario = getScenario(mode);
        if (scenario)
            return scenario->getPlayerCount();
    }
    return -1;
}

QString Engine::getRoles(const QString &mode) const
{
    if (modes.contains(mode)) {
        GameModeStruct gameMode = modes.value(mode);
        if (!gameMode.roles.isEmpty()) {
            return gameMode.roles;
        }
    }

	if (mode_roles.contains(mode))
		return mode_roles.value(mode);
    else if (mode == "02_1v1")
        return "ZN";
    else if (mode == "03_1v2")
        return "ZFF";
    else if (mode == "04_2v2")
        return "CFFC";
    else if (mode == "04_1v3" || mode == "04_boss")
        return "ZFFF";
    else if (mode == "05_ol")
        return "ZCCFF";
    else if (mode == "06_ol")
        return "ZCCFFF";
    else if (mode == "08_defense")
        return "CCCCFFFF";

    int n = getPlayerCount(mode);
    if (modes.contains(mode) || isNormalGameMode(mode)) { // hidden pz settings?
        static const char*table1[] = {
            "",
            "",

            "ZF", // 2
            "ZFN", // 3
            "ZNFF", // 4
            "ZCFFN", // 5
            "ZCFFFN", // 6
            "ZCCFFFN", // 7
            "ZCCFFFFN", // 8
            "ZCCCFFFFN", // 9
            "ZCCCFFFFFN", // 10
            "ZCCCFFFFFN", // 11
            "ZCCCFFFFFN", // 12
            "ZCCCFFFFFN", // 13
            "ZCCCFFFFFN", // 14
            "ZCCCFFFFFN", // 15
            "ZCCCFFFFFN", // 16
            "ZCCCFFFFFN", // 17
            "ZCCCFFFFFN", // 18
            "ZCCCFFFFFN", // 19
            "ZCCCCCCCCFFFFFFFFFFN" // 20
        };

        static const char*table2[] = {
            "",
            "",

            "ZF", // 2
            "ZFN", // 3
            "ZNFF", // 4
            "ZCFFN", // 5
            "ZCFFNN", // 6
            "ZCCFFFN", // 7
            "ZCCFFFNN", // 8
            "ZCCCFFFFN", // 9
            "ZCCCFFFFNN" // 10
        };

        const char**table = mode.endsWith("d") ? table2 : table1;
        QString rolechar = table[n];
        if (mode.endsWith("z"))
            rolechar.replace("N", "C");
        else if (Config.EnableHegemony) {
            rolechar.replace("F", "N");
            rolechar.replace("C", "N");
        }
        return rolechar;
    } else if (mode.startsWith("@")) {
        if (n == 8)
            return "ZCCCNFFF";
        else if (n == 6)
            return "ZCCNFF";
    } else {
        const Scenario*scenario = getScenario(mode);
        if (scenario) return scenario->getRoles();
    }
    return "";
}

QStringList Engine::getRoleList(const QString &mode) const
{
    QStringList role_list;
    QString roles = getRoles(mode);
    for (int i = 0; i < roles.length(); i++) {
        QString abbr = QString(roles[i]);
        QString roleName = getRoleByAbbreviation(abbr);
        if (!roleName.isEmpty()) {
            role_list << roleName;
        }
    }
    return role_list;
}

QString Engine::getRolesSingle(const QString &mode) const
{
    QString roles = getRoles(mode);
    QString result;
    QSet<QChar> seenChars;
    for (int i = 0; i < roles.size(); i++) {
        QChar currentChar = roles[i];
        if (!seenChars.contains(currentChar)) {
            seenChars.insert(currentChar);
            result.append(currentChar);
        }
    }
    return result;
}

bool Engine::hasSkipGeneralSelection(const QString &mode) const
{
    return m_skipGeneralModes.contains(mode);
}

void Engine::addSkipGeneralMode(const QString &mode)
{
    if (!modes.contains(mode)) {
        qWarning("Cannot enable skipChooseGeneral for unknown mode '%s'.", qPrintable(mode));
        return;
    }
    if (!m_skipGeneralModes.contains(mode)) {
        m_skipGeneralModes.append(mode);
    }
}

void Engine::removeSkipGeneralMode(const QString &mode)
{
    m_skipGeneralModes.removeAll(mode);
}

bool Engine::hasShowRoleMode(const QString &mode) const
{
    return m_showRoleModes.contains(mode);
}

void Engine::addShowRoleMode(const QString &mode)
{
    if (!modes.contains(mode)) {
        qWarning("Cannot enable showRole for unknown mode '%s'.", qPrintable(mode));
        return;
    }
    if (!m_showRoleModes.contains(mode)) {
        m_showRoleModes.append(mode);
    }
}

void Engine::removeShowRoleMode(const QString &mode)
{
    m_showRoleModes.removeAll(mode);
}

void Engine::setGameModeShuffleSeats(const QString &mode_id, bool shuffle_seats)
{
    if (!modes.contains(mode_id)) {
        qWarning("Cannot set shuffleSeats for unknown mode '%s'.", qPrintable(mode_id));
        return;
    }
    modes[mode_id].setShuffleSeats(shuffle_seats);
}

void Engine::setGameModeLordWelfare(const QString &mode_id, bool lord_welfare)
{
    if (!modes.contains(mode_id)) {
        qWarning("Cannot set lordWelfare for unknown mode '%s'.", qPrintable(mode_id));
        return;
    }
    modes[mode_id].lord_welfare = lord_welfare;
}

void Engine::setGameModeRewardPolicy(const QString &mode_id, const QString &reward_policy)
{
    if (!modes.contains(mode_id)) {
        qWarning("Cannot set rewardPolicy for unknown mode '%s'.", qPrintable(mode_id));
        return;
    }
    if (reward_policy.isEmpty()) {
        qWarning("Cannot set an empty rewardPolicy for mode '%s'.", qPrintable(mode_id));
        return;
    }
    modes[mode_id].reward_policy = reward_policy;
}

void Engine::setGameModeWinPolicy(const QString &mode_id, const QString &win_policy)
{
    if (!modes.contains(mode_id)) {
        qWarning("Cannot set winPolicy for unknown mode '%s'.", qPrintable(mode_id));
        return;
    }
    if (win_policy.isEmpty()) {
        qWarning("Cannot set an empty winPolicy for mode '%s'.", qPrintable(mode_id));
        return;
    }
    modes[mode_id].win_policy = win_policy;
}

void Engine::addModeGroup(const QString& groupName, const QStringList& modeIds)
{
    if (groupName.isEmpty()) {
        qWarning("Cannot register a game mode group with an empty name.");
        return;
    }

    QStringList &groupModes = m_modeGroups[groupName];
    foreach (const QString &modeId, modeIds) {
        if (!modes.contains(modeId)) {
            qWarning("Game mode group '%s' ignored unknown mode '%s'.",
                     qPrintable(groupName), qPrintable(modeId));
            continue;
        }

        const QString existingGroup = m_modeGroupByMode.value(modeId);
        if (!existingGroup.isEmpty() && existingGroup != groupName) {
            qWarning("Game mode '%s' already belongs to group '%s'; group '%s' ignored it.",
                     qPrintable(modeId), qPrintable(existingGroup), qPrintable(groupName));
            continue;
        }
        if (groupModes.contains(modeId))
            continue;

        groupModes.append(modeId);
        m_modeGroupByMode.insert(modeId, groupName);
    }

    if (groupModes.isEmpty())
        m_modeGroups.remove(groupName);
}

QStringList Engine::getGroupModes(const QString& groupName) const
{
    return m_modeGroups.value(groupName);
}

QString Engine::getModeGroup(const QString& modeId) const
{
    return m_modeGroupByMode.value(modeId);
}

void Engine::initializeRoleMap()
{
    addRoleMapping("lord",     "Z");
    addRoleMapping("loyalist", "C");
    addRoleMapping("rebel",    "F");
    addRoleMapping("renegade", "N");
}

bool Engine::addRoleMapping(const QString& roleName, const QString& abbreviation)
{
    if (roleName.isEmpty() || abbreviation.length() != 1
        || abbreviation.at(0) < QLatin1Char('A') || abbreviation.at(0) > QLatin1Char('Z')) {
        qWarning("Role mapping '%s' was rejected: abbreviation '%s' must be one uppercase ASCII letter.",
                 qPrintable(roleName), qPrintable(abbreviation));
        return false;
    }

    if (roleMap.contains(roleName)) {
        if (roleMap.value(roleName) == abbreviation)
            return true;
        qWarning("Role '%s' is already mapped to '%s'; the new mapping was rejected.",
                 qPrintable(roleName), qPrintable(roleMap.value(roleName)));
        return false;
    }
    if (m_roleByAbbreviation.contains(abbreviation)) {
        qWarning("Role abbreviation '%s' is already used by '%s'; role '%s' was rejected.",
                 qPrintable(abbreviation), qPrintable(m_roleByAbbreviation.value(abbreviation)),
                 qPrintable(roleName));
        return false;
    }

    roleMap.insert(roleName, abbreviation);
    m_roleByAbbreviation.insert(abbreviation, roleName);
    return true;
}

QStringList Engine::getAllRegisteredRoles() const
{
    return roleMap.keys();
}

QString Engine::getRoleAbbreviation(const QString& roleName) const
{
    return roleMap.value(roleName, "");
}

QString Engine::getRoleByAbbreviation(const QString& targetValue, const QString& defaultKey) const
{
    return m_roleByAbbreviation.value(targetValue, defaultKey);
}

int Engine::getCardCount() const
{
    EngineRuntimeContext *context = const_cast<Engine *>(this)->currentRoomContext();
    const Room *room = context && context->roomRuntime() ? qobject_cast<Room *>(context->runtimeObject()) : nullptr;
    const int count = cards.size() > firstInactivePhysicalCard(QStringLiteral("1000p"))
        ? int(cards.size()) : firstInactivePhysicalCard(room ? room->getMode() : ServerInfo.GameMode);
    return context && context->roomRuntime() ? context->roomRuntime()->cardCount(count) : count;
}

int Engine::firstInactivePhysicalCard(const QString &mode) const
{
    return m_originalCardCount < 0 ? int(cards.size())
        : m_originalCardCount + QSanCards::extraIdentityDeckSets(mode) * m_repeatedSetSize;
}

int Engine::physicalCatalogSize() const
{
    return cards.size();
}

int Engine::getCardCountForMode(const QString &mode) const
{
    const int count = cards.size() > firstInactivePhysicalCard(QStringLiteral("1000p"))
        ? int(cards.size()) : firstInactivePhysicalCard(mode);
    RoomRuntime *runtime = currentRoomRuntime();
    return runtime ? runtime->cardCount(count) : count;
}

QStringList Engine::getLords(bool contain_banned) const
{
    QStringList lordList;
	RoomRuntime *runtime = currentRoomRuntime();
	foreach (const General *general, getAllGenerals()) {
		const QString generalName = general->objectName();
		if (!(runtime && runtime->hasTranslation(generalName))
			&& !m_translationCatalog.contains(generalName)) continue;
		if (isGeneralHidden(generalName)) continue;
		if (extra_default_lords.contains(generalName)
			|| (!removed_default_lords.contains(generalName) && general->isLord()))
			lordList << generalName;
	}
    QStringList lords;
	// add intrinsic lord
    foreach (QString lord, lordList) {
        if (!contain_banned) {
            if (ServerInfo.GameMode.endsWith("p")||ServerInfo.GameMode.endsWith("pd")||ServerInfo.GameMode.endsWith("pz")
				||ServerInfo.GameMode.contains("_mini_")||ServerInfo.GameMode=="custom_scenario")
                if (Config.value("Banlist/Roles").toStringList().contains(lord))
                    continue;
            if (Config.Enable2ndGeneral&&BanPair::isBanned(lord))
                continue;
        }
        lords << lord;
    }
    return lords;
}

QStringList Engine::getRandomLords() const
{
	QStringList lords = getLords(true),gns = getLimitedGeneralNames();
    godLottery(gns);
    qsanShuffle(gns);
	bool ban = false;
    int n = Config.value("LordMaxChoice", -1).toInt();
    if (n <= 0)
        n = Config.value("MaxChoice", 5).toInt();
    if (n <= 0)
        n = 1;
    if (n > 0) {
		QStringList _lords = lords;
		lords.clear();
		foreach (QString g, gns) {
			if(_lords.contains(g)){
				foreach (QString bn, lords){
					ban = sameNameWith(bn,g);
					if(ban) break;
				}
				gns.removeOne(g);
				if(ban) continue;
				lords << g;
				if(lords.length()>=n)
					break;
			}
		}
    }
    n = Config.value("NonLordMaxChoice", 2).toInt()+lords.length();
    foreach (QString g, gns) {
		foreach (QString bn, lords){
			ban = sameNameWith(bn,g);
			if(ban) break;
		}
		if(ban) continue;
        lords << g;
		if(lords.length()>=n)
			break;
	}
    return lords;
}

QStringList Engine::getLimitedGeneralNames(const QString &kingdom, bool available) const
{
	RoomRuntime *runtime = currentRoomRuntime();
	const bool hegemony = HegemonyMode::enabledForCatalog(runtime != nullptr);
	const Room *room = runtime ? const_cast<Engine *>(this)->currentRoom() : nullptr;
	const QString mode = room ? room->getMode() : ServerInfo.GameMode;
	QStringList admittedNames;
	QStringList general_names, ban = ServerInfo.BanPackages;
	if (ServerInfo.GameMode == "03_1v2")
		ban << Config.value("Banlist/Doudizhu").toStringList();
	else if (ServerInfo.GameMode == "04_2v2")
		ban << Config.value("Banlist/Happy2v2").toStringList();
	else if (ServerInfo.GameMode == "02_1v1")
		ban << Config.value("Banlist/1v1").toStringList();
    else if (ServerInfo.GameMode == "04_boss")
		ban << Config.value("Banlist/BossMode").toStringList();
    else if (ServerInfo.GameMode == "05_ol")
		ban << Config.value("Banlist/05_ol").toStringList();
    else if (ServerInfo.GameMode == "06_ol")
		ban << Config.value("Banlist/06_ol").toStringList();
	else if (ServerInfo.GameMode=="custom_scenario"||ServerInfo.GameMode.contains("_mini_")||isNormalGameMode(ServerInfo.GameMode))
		ban << Config.value("Banlist/Roles").toStringList();
	if (hegemony)
		ban << Config.value("Banlist/Hegemony").toStringList();/*
	
    QHashIterator<QString, const General*> itor(available?available_generals:generals);
    while (itor.hasNext()) {
        itor.next();
		if(ban.contains(itor.key())||ban.contains(itor.value()->getPackage())||!m_translationCatalog.contains(itor.key())||isGeneralHidden(itor.key())) continue;
		if(!Config.AddGodGeneral&&itor.value()->getKingdoms().contains("god")) continue;
        if(kingdom.isEmpty()||itor.value()->getKingdoms().contains(kingdom))
            general_names << itor.key();
    }*/
	const QList<const General *> candidateGenerals = runtime
		? getAllGenerals()
		: (available ? available_generals.values() : generals.values());
	foreach (const General*general, candidateGenerals) {
		// Package selections and ban lists, rather than origin, define the shared roster.
        if(ban.contains(general->objectName())||ban.contains(general->getPackage())) continue;
		const QString generalName = general->objectName();
		if (!(runtime && runtime->hasTranslation(generalName))
			&& !m_translationCatalog.contains(generalName)) continue;
		if (isGeneralHidden(generalName)) continue;
		if(!Config.AddGodGeneral&&general->getKingdoms().contains("god")) continue;
		admittedNames << generalName;
        if(kingdom.isEmpty()||general->getKingdoms().contains(kingdom))
            general_names << general->objectName();
	}
    // special case for neo standard package
    if (!hegemony && ban.contains("standard") && general_names.length()<5) {
        if (kingdom.isEmpty() || kingdom == "wei")
            general_names << "zhenji";
        if (kingdom.isEmpty() || kingdom == "shu")
            general_names << "zhugeliang";
        if (kingdom.isEmpty() || kingdom == "wu")
            general_names << "sunquan" << "sunshangxiang";
    }
    if (hegemony || isNormalGameMode(mode)) {
        // Resolve counterparts across kingdoms using admitted names, before the
        // optional version ranking. Include the legacy standard fallback so it
        // obeys the same mode preference as the normal pool.
        const QSet<QString> modeNames = qsanToSet(
            filterGeneralVersionsForMode(admittedNames + general_names, hegemony));
        qsanRemoveIf(general_names, [&modeNames](const QString &name) {
            return !modeNames.contains(name);
        });
    }
    if (Config.GeneralVersionDedup && !QSanCards::extraIdentityDeckSets(mode)) {
        general_names = dedupByVersion(
            general_names,
            [](const QString &first, const QString &second) {
                // Keep the same complete identity used by the mode preference:
                // shencaocao and a paired general must not suppress caocao.
                return first.section('_', -1) == second.section('_', -1);
            });
    }
    return general_names;
}

QMap<QString, QStringList> Engine::getPackageMap() const
{
    return m_packageMap;
}

QStringList Engine::getSlashNames() const
{
    return getCardNames("Slash");
}

QStringList Engine::getCardNames(const QString &pattern) const
{
    QStringList Names;
	QList<int> ids = getRandomCards();
    for (int i = 0; i < getCardCount(); i++){
		if(ids.contains(i)){
			const Card*card = getEngineCard(i);
			if (!card) continue;
			if(Names.contains(card->objectName())) continue;
			if(matchExpPattern(pattern,nullptr,card))
				Names << card->objectName();
		}
	}
    return Names;
}

bool Engine::hasCard(const QString &name) const
{
    if (name.isEmpty()) return false;
    foreach (int id, getRandomCards()) {
        const Card *card = getEngineCard(id);
        if (card && card->objectName() == name)
            return true;
    }
    return false;
}

bool Engine::sameNameWith(const QString &name1, const QString &name2) const
{
    if (name1.contains(name2) || name2.contains(name1))
        return true;
    // The last "_" piece is the character id (ol_zhaoyun -> zhaoyun).
    // A one-letter piece is a version mark (xingzhaoyun_o). Using it as the
    // id makes contains() succeed for almost every general that has that letter.
    const auto tailMatches = [](const QString &name, const QString &other) {
        const int splitAt = name.lastIndexOf(QLatin1Char('_'));
        if (splitAt < 0 || splitAt >= name.size() - 2)
            return false;
        return other.contains(name.mid(splitAt + 1));
    };
    return tailMatches(name1, name2) || tailMatches(name2, name1);
}

QList<const Skill *> Engine::getSafeSkills() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (!runtime)
        return m_skillRegistry.allSkills();
    QList<const Skill *> result = runtime->allSkills();
    foreach (const Skill *skill, m_skillRegistry.allSkills())
        if (skill && !m_luaSkillNames.contains(skill->objectName())
            && !runtime->skill(skill->objectName())) result << skill;
    return result;
}

QStringList Engine::getRandomGenerals(int count, const QSet<QString> &ban_set, const QString &kingdom) const
{
    QStringList general_list, all_generals = getLimitedGeneralNames(kingdom);
    //Q_ASSERT(all_generals.count() > count);

    godLottery(all_generals);
    qsanShuffle(all_generals);

    const Room *room = const_cast<Engine *>(this)->currentRoom();
    if (room && QSanCards::extraIdentityDeckSets(room->getMode())) {
        all_generals.removeDuplicates();
        qsanRemoveIf(all_generals, [&ban_set](const QString &name) { return ban_set.contains(name); });
        return all_generals.mid(0, qMax(0, count));
    }
	foreach (QString general_name, all_generals) {
		// Exclusions belong to this candidate, not the preceding duplicate.
		bool ban = false;
		foreach (QString bn, ban_set){
			ban = sameNameWith(bn,general_name);
			if(ban) break;
		}
		if(ban) continue;
		foreach (QString bn, general_list){
			ban = sameNameWith(bn,general_name);
			if(ban) break;
		}
		if(ban) continue;
		general_list << general_name;
		if(general_list.length()>=count)
			break;
	}
    return general_list;
}

QList<int> Engine::getRandomCards(bool derivative) const
{
    const bool hegemony = HegemonyMode::enabledForCatalog(currentRoomRuntime() != nullptr);
    const Room *room = const_cast<Engine *>(this)->currentRoom();
    const QString mode = room ? room->getMode()
        : (ServerInfo.GameMode.isEmpty() ? Config.GameMode.mode_id : ServerInfo.GameMode);
    auto cards = QSanCards::eligiblePhysicalCards(*this, mode, hegemony,
        ServerInfo.BanPackages, derivative);
    qsanShuffle(cards);
    return cards;
}

QList<int> QSanCards::eligiblePhysicalCards(const Engine &engine, const QString &mode, bool hegemony,
    const QStringList &bannedPackages, bool derivative)
{
    bool exclude_disaster = !hegemony && mode == "04_1v3", using_2012_3v3 = false,
        using_2013_3v3 = false, challengedeveloper = !hegemony && mode == "challengedeveloper";
    if (!hegemony && mode == "06_3v3") {
        using_2012_3v3 = Config.value("3v3/OfficialRule").toString() == "2012";
        using_2013_3v3 = Config.value("3v3/OfficialRule", "2013").toString() == "2013";
        exclude_disaster = !Config.value("3v3/UsingExtension").toBool() || Config.value("3v3/ExcludeDisasters", true).toBool();
    }
    QList<int> list;
    // The deck definition is stable during enumeration; resolve its bound once.
    const int cardCount = engine.getCardCountForMode(mode);
    const int activeEnd = engine.firstInactivePhysicalCard(mode);
    const int catalogEnd = engine.firstInactivePhysicalCard(QStringLiteral("1000p"));
	for (int cardId = 0; cardId < cardCount; ++cardId) {
        if (cardId >= activeEnd && cardId < catalogEnd) continue;
		const Card *card = engine.getEngineCard(cardId);
		if (!card) continue;
		const QString pn = card->getPackage();
		// Shared skill definitions do not merge the two physical mode decks.
		if (isOriginalHegemonyCardPackage(pn) != hegemony) continue;
		if(card->objectName().startsWith("_")){
			if(!derivative||card->objectName().startsWith("__")) continue;
		}else if (challengedeveloper && card->objectName() == "god_salvation") continue;
		else if (exclude_disaster && card->isKindOf("Disaster")) continue;
        bool removed = false;
        foreach (QString banned_pattern, Config.value("Banlist/Cards").toStringList()) {
            removed = engine.matchExpPattern(banned_pattern, nullptr, card);
			if (removed) break;
        }
        if (removed) continue;
        //card->clearFlags();
		if(pn == "New3v3Card"){
			if(using_2012_3v3 || using_2013_3v3)
				list << card->getId();
		}else if(pn == "New3v3_2013Card"){
			if(using_2013_3v3)
				list << card->getId();
		}else if(pn == "New1v1Card"){
			if(mode == "02_1v1")
                list << card->getId();
		}else{
			if(bannedPackages.contains(pn)) continue;
			if(mode == "06_3v3"){
				if(!Config.value("3v3/UsingExtension").toBool() && !pn.startsWith("standard_")) continue;
			}else if(mode == "02_1v1"){
				if(!Config.value("1v1/UsingCardExtension").toBool()) continue;
			}
			list << card->getId();
		}
    }
    if (using_2013_3v3) {
        list.removeOne(53);
        list.removeOne(54);
        list.removeOne(98);
    }else if(using_2012_3v3)
        list.removeOne(98);
    return list;
}

QString Engine::getRandomGeneralName() const
{
    const QList<const General *> allGenerals = getAllGenerals();
    return allGenerals.isEmpty() ? QString()
        : allGenerals.at(qsanRandomBounded(allGenerals.size()))->objectName();
}

bool Engine::playSystemAudioEffect(const QString &name, bool superpose) const
{
    return playAudioEffect(QString("audio/system/%1.ogg").arg(name), superpose);
}

bool Engine::playAudioEffect(const QString &filename, bool superpose) const
{
    const QString resolved = QSanRuntimePaths::assetPath(filename);
    if (filename.isEmpty() || !Config.EnableEffects || resolved.isEmpty() || !QFile::exists(resolved)) return false;
	emit const_cast<Engine *>(this)->audioEffectRequested(resolved, superpose);
	return true;
}

void Engine::setAudioType(const QString &general_name, const QString &filename, const QString &types)
{
    audio_type[general_name+filename] = ListS2I(types.split(","));
}

int Engine::revisesAudioType(const QString &general_name, const QString &filename, int type) const
{
	QList<int> ras = audio_type[general_name+filename];
	if(ras.isEmpty()||type>ras.length()) return type;
	if(type>0) return ras[type-1];
	return ras[qsanRandomBounded(ras.length())];
}

void Engine::playSkillAudioEffect(const QString &skill_name, int index, bool superpose) const
{
    const Skill *skill = getSkill(skill_name);
    if (skill) skill->playAudioEffect(index, superpose);
}

const Skill*Engine::getSkill(const QString &skill_name) const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (runtime) {
        const Skill *runtimeSkill = runtime->skill(skill_name);
        if (runtimeSkill) return runtimeSkill;
        if (m_luaSkillNames.contains(SkillInstanceUtils::baseName(skill_name))) return nullptr;
    }
    return m_skillRegistry.find(skill_name);
}

const Skill*Engine::getSkill(const EquipCard*equip) const
{
    if (equip) {
        // Imported equipment keeps the donor card name but owns a prefixed skill.
        if (isHegemonyCardClassName(QString::fromLatin1(equip->metaObject()->className())))
            return getSkill(QStringLiteral("heg_") + equip->objectName());
        return getSkill(equip->objectName());
    }
    return nullptr;
}

QStringList Engine::getSkillNames() const
{
    RoomRuntime *runtime = currentRoomRuntime();
    if (!runtime) return m_skillRegistry.names();
    QStringList names = runtime->skillNames();
    foreach (const QString &name, m_skillRegistry.names())
        if (!m_luaSkillNames.contains(name) && !runtime->skill(name)) names << name;
    names.removeDuplicates();
    return names;
}

Skill*Engine::getRealSkill(const QString &skill_name)
{
    const Skill*skill = getSkill(skill_name);
	if (skill) return const_cast<Skill*>(skill);
	return nullptr;
}

const TriggerSkill*Engine::getTriggerSkill(const QString &skill_name) const
{
    return qobject_cast<const TriggerSkill *>(getSkill(skill_name));
}

const TriggerSkill *Engine::getTriggerSkill(const QString &skill_name, int instanceId) const
{
    return getTriggerSkill(skill_name);
}

const ViewAsSkill*Engine::getViewAsSkill(const QString &skill_name) const
{
    return ViewAsSkill::parseViewAsSkill(getSkill(skill_name));
}

const ViewAsEquipSkill*Engine::getViewAsEquipSkill(const QString &skill_name) const
{
    const Skill*skill = getSkill(skill_name);
    if (skill) return qobject_cast<const ViewAsEquipSkill*>(skill);
    return nullptr;
}

const CardLimitSkill*Engine::getCardLimitSkill(const QString &skill_name) const
{
    const Skill*skill = getSkill(skill_name);
    if (skill) return qobject_cast<const CardLimitSkill*>(skill);
    return nullptr;
}

namespace {

// Inline storage: one or two holders, evaluated once per skill per rule query.
using CorrectSkillHolderList = QVarLengthArray<const Player *, 2>;

CorrectSkillHolderList correctSkillHolders(const Player *primary, const Player *secondary,
                                           CorrectSkillHolderSelector selector);

template<typename Visit>
bool visitCorrectSkillHolders(const Skill *skill, const Player *primary, const Player *secondary,
                              CorrectSkillHolderSelector selector, CorrectionTrace *trace, Visit visit)
{
    const Player *anchor = primary ? primary : secondary;
    // Keep the full diagnostic walk (including absent holders) and the
    // original instance-qualified lookup. Ordinary all-seat queries need only
    // the actual owners, still in the original living sibling order.
    if (selector == CorrectSkill_AllHolders && anchor && !(trace && *trace)) {
        const QString name = skill->objectName();
        if (name.indexOf(QLatin1Char('#'), 1) < 0) {
            const auto players = anchor->getAliveSiblings(true);
            const auto index = SkillOwnerIndex::forPlayers<SkillOwnerIndex::Roster::Living>(anchor->parent(), players);
            return index.visitOwners(players, skill, name,
                [&](const Player *holder, const QList<int> &ids, bool) { return visit(holder, ids); });
        }
    }
    const auto holders = correctSkillHolders(primary, secondary, selector);
    if (trace && *trace && holders.isEmpty()) trace->skipped(skill, CorrectionTrace::tr("holder selector produced no living candidates"));
    for (const Player *holder : holders) {
        const auto ids = holder->getSkillInstanceIds(skill->objectName());
        if (trace && *trace && ids.isEmpty()) trace->skipped(skill, CorrectionTrace::tr("no owned instances on selected holder"), holder);
        if (!ids.isEmpty() && visit(holder, ids)) return true;
    }
    return false;
}

// Changes even if a nested query visits another room with the same generation.
thread_local quint64 roomOwnedNamesRevision = 0;

// Names of the skills held by any seat in player's room, dead seats included.
// This set changes only a few times per turn but is queried thousands of times
// per AI decision; cache it by skill-set generation and rebuild only on change.
const QSet<QString> &roomOwnedSkillNames(const Player *player)
{
    static thread_local quint64 s_ownedGen = 0;
    static thread_local const QObject *s_ownedRoom = nullptr;
    static thread_local QSet<QString> s_ownedNames;

    const QObject *room = player ? player->parent() : nullptr;
    const quint64 gen = SkillSet::generation();
    if (gen != s_ownedGen || room != s_ownedRoom) {
        AiProbe::ScopedProbe rebuildProbe(AiProbe::Slot_limitOwnerRebuild);
        s_ownedNames.clear();
        if (player) {
            foreach (const Player *p, player->getSiblings(true)) {
                if (!p) continue;
                foreach (const Skill *owned, p->getSkillList(true, false))
                    if (owned) s_ownedNames.insert(owned->objectName());
            }
        }
        s_ownedGen = gen;
        s_ownedRoom = room;
        ++roomOwnedNamesRevision;
    }
    return s_ownedNames;
}

// A holder-selected V2 correction or prohibition yields results only through
// instances its holders own, and every holder is a seat of anchor's room. When
// no seat holds it, skipping it leaves the query result unchanged. System skills
// and V1 callbacks have no holder contract and are always evaluated.
template <typename T>
bool heldByNoSeat(const T *v2, const Player *anchor)
{
    return v2 && v2->getHolderSelector() != CorrectSkill_System
        && anchor && anchor->parent()
        && !roomOwnedSkillNames(anchor).contains(v2->objectName());
}

template <typename T, typename V2>
struct RuleSkill {
    const T *skill;
    const V2 *v2;
};

// Preserve definition order, duplicates and the full trace walk. Resolve the
// type once while filtering, not once per target, card and correction. The
// caller holds its own snapshot in case a nested rule refreshes this list.
template <typename V2, typename T>
QList<RuleSkill<T, V2>> roomRuleSkills(const QList<const T *> &all, const Player *anchor,
                                       const CorrectionTrace &trace)
{
    static thread_local QPointer<const QObject> room;
    static thread_local quint64 generation = 0, definitions = 0;
    static thread_local QList<const T *> source;
    static thread_local QList<RuleSkill<T, V2>> entries;
    const QObject *owner = anchor && !trace ? anchor->parent() : nullptr;
    const quint64 gen = owner ? SkillSet::generation() : 0;
    const quint64 serial = Skill::definitionMutationSerial();
    if (owner != room || gen != generation || serial != definitions
        || !source.isSharedWith(all) || source.size() != all.size()) {
        QList<RuleSkill<T, V2>> selected;
        selected.reserve(all.size());
        for (const T *skill : all) {
            const auto *v2 = dynamic_cast<const V2 *>(skill);
            if (owner && heldByNoSeat(v2, anchor)) continue;
            selected.append({skill, v2});
        }
        room = owner;
        generation = gen;
        definitions = serial;
        source = all;
        entries.swap(selected);
    }
    return entries;
}

// AI target probes and room-wide hand limit/distance refreshes revisit the
// same sources. Keep only positions, never an author's answer, a target's
// eligibility or a card match.
struct SourceRuleScan {
    const Player *source = nullptr;
    quint64 skills = 0, marks = 0, flags = 0, definitions = 0;
    QList<qsizetype> positions;
    qsizetype cursor = 0;

    bool current() const
    {
        return marks == source->markGeneration() && flags == Player::flagGeneration()
            && skills == SkillSet::generation() && definitions == Skill::definitionMutationSerial();
    }

    qsizetype next(qsizetype start)
    {
        if (!source) return start;
        const qsizetype index = positions.at(cursor++);
        // Check immediately before each jump, including a skipped tail. A
        // nested callback may have enabled a previously absent rule.
        if (index == start || current()) return index;
        source = nullptr;
        return start;
    }
};

template <typename T, typename V2>
SourceRuleScan sourceRuleScan(const QList<RuleSkill<T, V2>> &rules, const Player *from,
                              const CorrectionTrace &trace, bool projecting = true)
{
    if (!projecting || trace || !from || rules.isEmpty()
        || TargetModSkillQueryScope::isActive() || from->isClientPlayer())
        return {};
    // A per-seat entry survives the next lap around the room. A replacement
    // at the same address cannot inherit the departed player's positions.
    struct Entry {
        QPointer<const Player> player;
        SourceRuleScan scan;
    };
    static thread_local QList<RuleSkill<T, V2>> original;
    static thread_local QHash<const Player *, Entry> entries;
    if (!original.isSharedWith(rules) || original.size() != rules.size()) {
        original = rules;
        entries.clear();
    }
    const auto cached = entries.constFind(from);
    if (cached != entries.cend() && cached->player == from && cached->scan.current())
        return cached->scan;

    SourceRuleScan scan;
    scan.source = from;
    scan.skills = SkillSet::generation();
    scan.marks = from->markGeneration();
    scan.flags = Player::flagGeneration();
    scan.definitions = Skill::definitionMutationSerial();
    scan.positions.reserve(rules.size() + 1);
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const auto *v2 = rules.at(i).v2;
        if (v2) {
            constexpr bool single = std::is_same_v<V2, MaxCardsSkillV2> || std::is_same_v<V2, AttackRangeSkillV2>;
            const auto selector = v2->getHolderSelector();
            bool excluded = single && selector == CorrectSkill_Secondary;
            if (selector == CorrectSkill_Primary || (single && selector == CorrectSkill_Participants)) {
                const auto name = v2->objectName();
                excluded = !name.isEmpty() && !from->ownsSkill(name);
            } else if (selector == CorrectSkill_System) {
                const auto &gate = v2->getGate();
                excluded = gate.dependsOnlyOnSource() && !gate.mayApply(from, nullptr, nullptr);
            }
            if (excluded) {
                if constexpr (!std::is_same_v<V2, TargetModSkillV2>) {
                    continue;
                } else if (typeid(*v2) == typeid(LuaTargetModSkillV2)) {
                    // Keep custom patterns and availability ('$') queries in
                    // their original order. These common literals are pure.
                    const auto pattern = v2->getPattern();
                    if (pattern == QLatin1String(".") || pattern == QLatin1String("Slash")
                        || pattern == QLatin1String("Card") || pattern == QLatin1String("^SkillCard"))
                        continue;
                }
            }
        }
        scan.positions.append(i);
    }
    scan.positions.append(rules.size());
    entries.insert(from, Entry{from, scan});
    return scan;
}

bool evaluateProhibitSkill(const ProhibitSkillV2 *skill, const Player *from, const Player *to,
                          const Card *card, const QList<const Player *> &others,
                          CorrectionTrace *trace = nullptr)
{
    const CorrectSkillHolderSelector selector = skill->getHolderSelector();
    if (selector == CorrectSkill_System && !skill->getGate().mayApply(from, to, card)) {
        if (trace && *trace) trace->skipped(skill, CorrectionTrace::tr("system gate rejected"));
        return false;
    }
    ProhibitSkillContext context;
    context.from = from;
    context.to = to;
    context.card = card;
    context.otherTargets = others;
    if (selector == CorrectSkill_System) {
        const bool prohibited = skill->isProhibited(context);
        if (trace && *trace) trace->v2Prohibit(skill, nullptr, -1, prohibited);
        return prohibited;
    }

    // Only effective instances enter Lua; absent holders never run the callback.
    return visitCorrectSkillHolders(skill, from, to, selector, trace,
            [&](const Player *holder, const QList<int> &instanceIds) {
        for (int instanceId : instanceIds) {
            if (!holder->isSkillInstanceEffectAvailable(skill->objectName(), instanceId)) {
                if (trace && *trace) trace->skipped(skill, CorrectionTrace::tr("isSkillInstanceEffectAvailable=false"), holder, instanceId);
                continue;
            }
            context.holder = holder;
            context.instanceRef = SkillInstanceRef(
                holder->objectName(), SkillInstanceKey(skill->objectName(), instanceId));
            const bool prohibited = skill->isProhibited(context);
            if (trace && *trace) trace->v2Prohibit(skill, holder, instanceId, prohibited);
            if (prohibited) return true;
        }
        return false;
    });
}

}

const ProhibitSkill*Engine::isProhibited(const Player*from, const Player*to, const Card*card, const QList<const Player*> &others) const
{
    CorrectionTrace trace("Prohibition", from, to, card);
    if (trace) trace.context(CorrectionTrace::tr("selectedOthers=%1").arg(others.size()));
    // A null card can never be prohibited; ProhibitSkill implementations deref
    // it unconditionally (cf. MobileYongFangzong AV from a stale tag toCard()).
    if (!card) { trace.outcome((trace ? CorrectionTrace::tr("false: null card") : QString())); return nullptr; }
    // Under cardIgnoreLegality the user's non-skill cards ignore every ProhibitSkill
    // (cardIgnoreLegality:adjacent: towards the user's neighbours).
    if (from && to && card->getTypeId() != Card::TypeSkill
        && (from->hasFlag("cardIgnoreLegality")
            || (from->hasFlag("cardIgnoreLegality:adjacent") && to->isAdjacentTo(from)))) {
        trace.outcome((trace ? CorrectionTrace::tr("false: cardIgnoreLegality flag") : QString()));
        return nullptr;
    }
    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) { trace.outcome((trace ? CorrectionTrace::tr("false: Lua mutex busy") : QString())); return nullptr; }
        lua_mutex.lock();
        locked = true;
    }

    const ProhibitSkill *ret = nullptr;
    const Player *anchor = from ? from : to;
    const auto prohibitSkills = roomRuleSkills<ProhibitSkillV2>(getProhibitSkills(), anchor, trace);
    auto scan = sourceRuleScan(prohibitSkills, from, trace, TargetModMemoScope::s_current != nullptr);
    for (qsizetype i = scan.next(0); i < prohibitSkills.size(); i = scan.next(i + 1)) {
        const auto &[skill, v2] = prohibitSkills.at(i);
        if (!from && !skill->property("supportsSourceLessProhibition").toBool()) {
            if (trace) trace.skipped(skill, CorrectionTrace::tr("source-less prohibition unsupported"));
            continue;
        }
        if (trace && heldByNoSeat(v2, anchor)) {
            trace.skipped(skill, CorrectionTrace::tr("no seat holds this skill"));
            continue;
        }
        bool prohibited;
        if (v2) {
            prohibited = evaluateProhibitSkill(v2, from, to, card, others, &trace);
        } else {
            prohibited = skill->isProhibited(from, to, card, others);
            if (trace) trace.legacy(skill, int(prohibited), QStringLiteral("isProhibited (boolean)"));
        }
        if (prohibited) {
            ret = skill;
            break;
        }
    }

    if (locked) lua_mutex.unlock();
    if (trace) trace.outcome(ret ? CorrectionTrace::tr("prohibited by %1; later skills not evaluated").arg(ret->objectName()) : CorrectionTrace::tr("not prohibited by ProhibitSkill"));
    return ret;
}

const ProhibitPindianSkill*Engine::isPindianProhibited(const Player*from, const Player*to) const
{
    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) return nullptr;
        lua_mutex.lock();
        locked = true;
    }

    const ProhibitPindianSkill *ret = nullptr;
    foreach (const ProhibitPindianSkill*skill, getProhibitPindianSkills()) {
        if (skill->isPindianProhibited(from, to)) {
            ret = skill;
            break;
        }
    }

    if (locked) lua_mutex.unlock();
    return ret;
}

namespace {
bool verifyCardLimitOwnership()
{
    static const bool verify = !qgetenv("QSAN_LIMIT_FILTER_VERIFY").isEmpty()
        && qgetenv("QSAN_LIMIT_FILTER_VERIFY") != "0";
    return verify;
}

// Keep original positions, including duplicates. A callback that refreshes
// ownership can then resume the full live scan after the current skill.
QList<qsizetype> cardLimitCandidates(const QList<const CardLimitSkill *> &skills,
                                    const QSet<QString> &ownedNames)
{
    static thread_local QList<const CardLimitSkill *> source;
    static thread_local QList<qsizetype> positions;
    static thread_local quint64 owners = 0, definitions = 0;
    const quint64 serial = Skill::definitionMutationSerial();
    if (owners != roomOwnedNamesRevision || definitions != serial
        || !source.isSharedWith(skills) || source.size() != skills.size()) {
        AiProbe::ScopedProbe probe(AiProbe::Slot_limitOwnerFilter);
        positions.clear();
        for (qsizetype i = 0; i < skills.size(); ++i)
            if (ownedNames.contains(skills.at(i)->objectName())) positions.append(i);
        owners = roomOwnedNamesRevision;
        definitions = serial;
        source = skills;
    }
    return positions;
}
}

bool Engine::hasApplicableCardLimitSkills(const Player *player) const
{
    std::lock_guard<SafeLuaMutex> locker(lua_mutex);
    if (verifyCardLimitOwnership()) return true;
    const auto skills = getCardLimitSkills();
    if (!player || !player->parent()) return !skills.isEmpty();
    return !cardLimitCandidates(skills, roomOwnedSkillNames(player)).isEmpty();
}

const CardLimitSkill*Engine::isCardLimited(const Player*player, const Card*card, Card::HandlingMethod method, bool isHandcard) const
{
    static const QMap<Card::HandlingMethod, QString> methodNames{
        {Card::MethodUse, QStringLiteral("use")}, {Card::MethodResponse, QStringLiteral("response")},
        {Card::MethodDiscard, QStringLiteral("discard")}, {Card::MethodRecast, QStringLiteral("recast")},
        {Card::MethodPindian, QStringLiteral("pindian")}, {Card::MethodIgnore, QStringLiteral("ignore")},
        {Card::MethodEffect, QStringLiteral("effect")}, {Card::MethodMove, QStringLiteral("move")},
        {Card::MethodGet, QStringLiteral("get")}
    };
    const QString methodName = methodNames.value(method);
    if (methodName.isEmpty()) return nullptr;
    if (AiProbe::enabled()) AiProbe::bump(AiProbe::Slot_isCardLimited);

    if (!lua_mutex.tryLock()) {
        if (player && player->inherits("ClientPlayer")) return nullptr;
        lua_mutex.lock();
    }
    std::lock_guard<SafeLuaMutex> locker(lua_mutex, std::adopt_lock);

    // A mark can outlive its enabling player. Keep the original ownership
    // domain including dead seats and evaluate each limit callback live.
    const auto &ownedNames = roomOwnedSkillNames(player);
    const bool verify = verifyCardLimitOwnership();
    const auto skills = getCardLimitSkills();
    const auto candidates = verify ? QList<qsizetype>() : cardLimitCandidates(skills, ownedNames);
    if (!verify && candidates.isEmpty()) return nullptr;
    const quint64 owners = roomOwnedNamesRevision;
    const quint64 definitions = Skill::definitionMutationSerial();
    const quint64 generation = SkillSet::generation();

    const auto check = [&](const Card *subject) -> const CardLimitSkill * {
        qsizetype next = 0;
        for (qsizetype i = 0; i < skills.size(); ++i) {
            const bool indexed = !verify && owners == roomOwnedNamesRevision
                && generation == SkillSet::generation() && definitions == Skill::definitionMutationSerial();
            if (indexed) {
                if (next == candidates.size()) break;
                i = candidates.at(next++);
            }
            const CardLimitSkill *skill = skills.at(i);
            const bool owned = indexed || ownedNames.contains(skill->objectName());
            if (!owned && !verify) continue;
            if (!skill->limitList(player, subject).contains(methodName)) continue;
            QElapsedTimer timer;
            if (AiProbe::enabled()) timer.start();
            QString pattern = skill->limitPattern(player, subject);
            if (AiProbe::enabled())
                AiProbe::recordLimitPattern(skill->objectName(), subject->objectName(), timer.nsecsElapsed());
            if (pattern.isEmpty()) continue;
            if (isHandcard) pattern.replace("hand", ".");
            if (!matchExpPattern(pattern, player, subject)) continue;
            if (!owned)
                qWarning().noquote() << "[LIMIT_FILTER_MISS]" << skill->objectName()
                                     << "card=" << subject->objectName();
            return skill;
        }
        return nullptr;
    };

    if (!card->inherits("SkillCard") || method != card->getHandlingMethod()) return check(card);
    for (int id : card->getSubcards())
        if (const auto *limit = check(Sanguosha->getCard(id))) return limit;
    return nullptr;
}

namespace {

CorrectSkillHolderList correctSkillHolders(const Player *primary, const Player *secondary,
                                           CorrectSkillHolderSelector selector)
{
    CorrectSkillHolderList result;
    if (selector == CorrectSkill_System) return result;

    if (selector == CorrectSkill_Primary) {
        if (primary && primary->isAlive()) result << primary;
    } else if (selector == CorrectSkill_Secondary) {
        if (secondary && secondary->isAlive()) result << secondary;
    } else if (selector == CorrectSkill_Participants) {
        if (primary && primary->isAlive()) result << primary;
        if (secondary && secondary->isAlive() && secondary != primary) result << secondary;
    } else if (selector == CorrectSkill_AllHolders) {
        const Player *anchor = primary ? primary : secondary;
        if (anchor) {
            foreach (const Player *sibling, anchor->getAliveSiblings(true))
                result.append(sibling);
        }
    }
    return result;
}

// Most rules return zero or one result. Multiple instances still grow
// dynamically, in the same order and without a cap on contributions.
using CorrectSkillResults = QVarLengthArray<CorrectSkillResult, 2>;

template <typename T>
CorrectSkillResults evaluateCorrectSkill(const T *skill,
                                         CorrectSkillHolderSelector selector,
                                         const Player *primary,
                                         const Player *secondary,
                                         const Card *card,
                                         int modType,
                                         bool includeWeapon,
                                         bool fixed,
                                         bool targetModPreview = false,
                                         MaxCardsType::MaxCardsCount maxCardsType = MaxCardsType::Max,
                                         CorrectionTrace *trace = nullptr)
{
    CorrectSkillResults results;
    if (!skill) return results;

    if (selector == CorrectSkill_System) {
        if (!skill->getGate().mayApply(primary, secondary, card)) {
            if (trace && *trace) trace->skipped(skill, CorrectionTrace::tr("system gate rejected"));
            return results;
        }
        CorrectSkillContext context;
        context.primary = primary;
        context.secondary = secondary;
        context.card = card;
        context.modType = modType;
        context.maxCardsType = maxCardsType;
        context.includeWeapon = includeWeapon;
        context.currentAmount = skill->getBaseAmount();
        const CorrectSkillResult result = fixed ? skill->getFixedValue(context) : skill->getCorrection(context);
        results << result;
        if (trace && *trace) trace->v2(skill, nullptr, -1, context.currentAmount, result, fixed);
        return results;
    }

    visitCorrectSkillHolders(skill, primary, secondary, selector, trace,
            [&](const Player *holder, const QList<int> &instanceIds) {
        for (int instanceId : instanceIds) {
            const SkillInstance *instance = holder->findSkillInstance(skill->objectName(), instanceId);
            if (!instance) {
                if (trace && *trace) trace->skipped(skill, CorrectionTrace::tr("instance lookup missing"), holder, instanceId);
                continue;
            }
            const SkillInstanceRef ref(holder->objectName(), instance->key());
            if (!holder->isSkillInstanceEffectAvailable(skill->objectName(), instanceId)
                && !(targetModPreview && TargetModSkillQueryScope::allows(primary, ref)
                     && holder->isSkillInstanceEffectAvailable(skill->objectName(), instanceId, primary))) {
                if (trace && *trace) trace->skipped(skill, CorrectionTrace::tr("isSkillInstanceEffectAvailable=false (including preview gate)"), holder, instanceId);
                continue;
            }

            CorrectSkillContext context;
            context.instanceRef = SkillInstanceRef(
                holder->objectName(), SkillInstanceKey(skill->objectName(), instanceId));
            context.holder = holder;
            context.primary = primary;
            context.secondary = secondary;
            context.card = card;
            context.modType = modType;
            context.maxCardsType = maxCardsType;
            context.includeWeapon = includeWeapon;
            context.currentAmount = instance->hasAmountOverride
                ? instance->amountOverride : skill->getBaseAmount();
            const CorrectSkillResult result = fixed ? skill->getFixedValue(context) : skill->getCorrection(context);
            results << result;
            if (trace && *trace) trace->v2(skill, holder, instanceId, context.currentAmount, result, fixed);
            if (targetModPreview) TargetModSkillQueryScope::record(primary, ref, result);
        }
        return false;
    });
    return results;
}

int sumApplicableResults(const CorrectSkillResults &results, bool residue)
{
    int total = 0;
    for (const CorrectSkillResult &result : results) {
        if (!result.applies) continue;
        if (residue && result.unlimited)
            return 1000;
        total += result.value;
    }
    return total;
}

int maximumApplicableResult(const CorrectSkillResults &results, int current)
{
    for (const CorrectSkillResult &result : results) {
        if (result.applies && result.value > current) current = result.value;
    }
    return current;
}

QStringList consumedEquipNames(const Player *from, const Card *card)
{
    QStringList names;
    if (!card->isVirtualCard()) return names;
    const auto subcards = card->getSubcards();
    if (!subcards.isEmpty()) {
        const auto equips = from->getEquips();
        for (const Card *equip : equips)
            if (subcards.contains(equip->getId())) names << equip->objectName();
    }
    return names;
}

struct CorrectSkillEvalItem {
    QString holderName;
    CorrectSkillResult result;
};

template <typename T>
QList<CorrectSkillEvalItem> evaluateCorrectSkillDetailed(const T *skill,
                                                         CorrectSkillHolderSelector selector,
                                                         const Player *primary,
                                                         const Player *secondary,
                                                         const Card *card,
                                                         int modType,
                                                         bool includeWeapon,
                                                         bool fixed)
{
    QList<CorrectSkillEvalItem> items;
    if (!skill) return items;

    if (selector == CorrectSkill_System) {
        if (!skill->getGate().mayApply(primary, secondary, card)) return items;
        CorrectSkillContext context;
        context.primary = primary;
        context.secondary = secondary;
        context.card = card;
        context.modType = modType;
        context.includeWeapon = includeWeapon;
        context.currentAmount = skill->getBaseAmount();
        CorrectSkillEvalItem item;
        item.result = fixed ? skill->getFixedValue(context) : skill->getCorrection(context);
        items << item;
        return items;
    }

    visitCorrectSkillHolders(skill, primary, secondary, selector, nullptr,
            [&](const Player *holder, const QList<int> &instanceIds) {
        for (int instanceId : instanceIds) {
            const SkillInstance *instance = holder->findSkillInstance(skill->objectName(), instanceId);
            if (!instance || !holder->isSkillInstanceEffectAvailable(skill->objectName(), instanceId)) continue;

            CorrectSkillContext context;
            context.instanceRef = SkillInstanceRef(
                holder->objectName(), SkillInstanceKey(skill->objectName(), instanceId));
            context.holder = holder;
            context.primary = primary;
            context.secondary = secondary;
            context.card = card;
            context.modType = modType;
            context.includeWeapon = includeWeapon;
            context.currentAmount = instance->hasAmountOverride
                ? instance->amountOverride : skill->getBaseAmount();

            CorrectSkillEvalItem item;
            item.holderName = holder->objectName();
            item.result = fixed ? skill->getFixedValue(context) : skill->getCorrection(context);
            items << item;
        }
        return false;
    });
    return items;
}

QString findLegacySkillHolderName(const Player *anchor, const QString &skillName)
{
    if (!anchor || skillName.isEmpty()) return QString();
    if (anchor->hasSkill(skillName)) return anchor->objectName();
    foreach (const Player *p, anchor->getAliveSiblings(false)) {
        if (p && p->hasSkill(skillName)) return p->objectName();
    }
    return QString();
}

}

int Engine::correctDistance(const Player*from, const Player*to, bool fixed) const
{
    CorrectionTrace trace("Distance correction", from, to);
    if (trace) trace.context(CorrectionTrace::tr("fixed=%1").arg(fixed));
    AiProbe::ScopedProbe probe(AiProbe::Slot_correctDistance);
    // Distance ignores cards; hand refreshes recalculate each Slash against every player.
    TargetModMemoScope *memo = TargetModMemoScope::active();
    const TargetModMemoScope::SeatKey memoKey{TargetModMemoScope::SeatKey::Distance, from, to, fixed, false};
    if (memo) {
        const auto cached = memo->m_seats.constFind(memoKey);
        if (cached != memo->m_seats.constEnd()) return trace.finish(cached.value(), (trace ? CorrectionTrace::tr("memo hit; callbacks not run") : QString()));
    }
    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) return trace.finish(0, (trace ? CorrectionTrace::tr("Lua mutex busy; client fallback") : QString()));
        lua_mutex.lock();
        locked = true;
    }

    int correct = 0;
    if (trace) trace.note(QStringLiteral("aggregate base"), 0);
    // Same holder filter as isProhibited: a seat with no instance adds nothing.
    const auto distanceSkills = roomRuleSkills<DistanceSkillV2>(getDistanceSkills(), from ? from : to, trace);
    auto scan = sourceRuleScan(distanceSkills, from, trace);
    for (qsizetype i = scan.next(0); i < distanceSkills.size(); i = scan.next(i + 1)) {
        const auto &[skill, v2] = distanceSkills.at(i);
        AiProbe::ScopedProbe iterProbe(AiProbe::Slot_distIter);
        if (!v2) {
            AiProbe::ScopedProbe legacyProbe(AiProbe::Slot_distLegacy);
            if (fixed) {
                const int value = skill->getFixed(from, to);
                if (trace) trace.legacy(skill, value, QStringLiteral("fixed maximum"));
                if (value > correct) correct = value;
            } else {
                const int value = skill->getCorrect(from, to);
                if (trace) trace.legacy(skill, value, QStringLiteral("add"));
                correct += value;
            }
            continue;
        }

        AiProbe::ScopedProbe v2Probe(AiProbe::Slot_distV2);
        const auto results = evaluateCorrectSkill(
            v2, v2->getHolderSelector(), from, to, nullptr, -1, true, fixed, false, MaxCardsType::Max, &trace);
        correct = fixed ? maximumApplicableResult(results, correct)
                        : correct + sumApplicableResults(results, false);
    }
    if (locked) lua_mutex.unlock();
    if (memo) memo->m_seats.insert(memoKey, correct);
	return trace.finish(correct);
}

int Engine::correctMaxCards(const Player*target, bool fixed, MaxCardsType::MaxCardsCount type) const
{
    CorrectionTrace trace("Hand limit correction", target);
    if (trace) trace.context(CorrectionTrace::tr("fixed=%1").arg(fixed));
    if (trace) trace.context(CorrectionTrace::tr("maxCardsType=%1").arg(int(type)));
    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (target && target->inherits("ClientPlayer")) return trace.finish(0, (trace ? CorrectionTrace::tr("Lua mutex busy; client fallback") : QString()));
        lua_mutex.lock();
        locked = true;
    }

    int ex = fixed ? -1 : 0;
    if (trace) trace.note(QStringLiteral("aggregate base"), fixed ? -1 : 0);
    const auto maxCardsSkills = roomRuleSkills<MaxCardsSkillV2>(getMaxCardsSkills(), target, trace);
    auto scan = sourceRuleScan(maxCardsSkills, target, trace);
    for (qsizetype i = scan.next(0); i < maxCardsSkills.size(); i = scan.next(i + 1)) {
        const auto &[skill, v2] = maxCardsSkills.at(i);
        if (!v2) {
            if (fixed) {
                const int value = skill->getFixed(target);
                if (trace) trace.legacy(skill, value, QStringLiteral("fixed maximum"));
                if (value > ex) ex = value;
            } else {
                const int value = skill->getExtra(target, type);
                if (trace) trace.legacy(skill, value, QStringLiteral("add"));
                ex += value;
            }
            continue;
        }

        // Keep Hongfa's live count query distinct from maximum/minimum previews.
        const auto results = evaluateCorrectSkill(
            v2, v2->getHolderSelector(), target, nullptr, nullptr, -1, true, fixed, false, type, &trace);
        ex = fixed ? maximumApplicableResult(results, ex)
                   : ex + sumApplicableResults(results, false);
    }
    if (locked) lua_mutex.unlock();
	return trace.finish(ex);
}

int Engine::contributionOfDistanceSkill(const DistanceSkill *skill, const Player *from, const Player *to, bool fixed) const
{
    if (!skill) return 0;

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) return 0;
        lua_mutex.lock();
        locked = true;
    }

    int correct = 0;
    const DistanceSkillV2 *v2 = dynamic_cast<const DistanceSkillV2 *>(skill);
    if (!v2) {
        correct = fixed ? skill->getFixed(from, to) : skill->getCorrect(from, to);
    } else {
        const auto results = evaluateCorrectSkill(
            v2, v2->getHolderSelector(), from, to, nullptr, -1, true, fixed);
        correct = fixed ? maximumApplicableResult(results, 0)
                        : sumApplicableResults(results, false);
    }

    if (locked) lua_mutex.unlock();
    return correct;
}

QList<SkillUIContribution> Engine::listMaxCardsSkillContributions(const MaxCardsSkill *skill, const Player *target) const
{
    QList<SkillUIContribution> out;
    if (!skill || !target) return out;

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (target->inherits("ClientPlayer")) return out;
        lua_mutex.lock();
        locked = true;
    }

    const MaxCardsSkillV2 *v2 = dynamic_cast<const MaxCardsSkillV2 *>(skill);
    if (!v2) {
        const int fixed = skill->getFixed(target);
        const int extra = skill->getExtra(target);
        if (fixed >= 0 || extra != 0) {
            const QString holder = findLegacySkillHolderName(target, skill->objectName());
            // Preserve the legacy UI rule: fixed takes precedence over extra for one skill.
            if (fixed >= 0)
                out << SkillUIContribution(holder, fixed, true);
            else
                out << SkillUIContribution(holder, extra, false);
        }
    } else {
        // This projection has no secondary participant. An absent local
        // holder cannot contribute either a fixed or an additive result.
        const auto selector = v2->getHolderSelector();
        if (selector == CorrectSkill_Secondary
            || ((selector == CorrectSkill_Primary || selector == CorrectSkill_Participants)
                && (!target->isAlive() || target->getSkillInstanceIds(skill->objectName()).isEmpty()))) {
            if (locked) lua_mutex.unlock();
            return out;
        }
        QMap<QString, int> fixedByHolder;
        QMap<QString, int> extraByHolder;
        bool hasFixed = false;

        foreach (const CorrectSkillEvalItem &item,
                 evaluateCorrectSkillDetailed(v2, v2->getHolderSelector(),
                                              target, nullptr, nullptr, -1, true, true)) {
            // Negative fixed limits are ignored by correctMaxCards as well.
            if (!item.result.applies || item.result.value < 0) continue;
            hasFixed = true;
            const QString key = item.holderName;
            if (!fixedByHolder.contains(key) || item.result.value > fixedByHolder.value(key))
                fixedByHolder[key] = item.result.value;
        }

        if (hasFixed) {
            for (auto it = fixedByHolder.constBegin(); it != fixedByHolder.constEnd(); ++it)
                out << SkillUIContribution(it.key(), it.value(), true);
        } else {
            foreach (const CorrectSkillEvalItem &item,
                     evaluateCorrectSkillDetailed(v2, v2->getHolderSelector(),
                                                  target, nullptr, nullptr, -1, true, false)) {
                if (!item.result.applies) continue;
                extraByHolder[item.holderName] += item.result.value;
            }
            for (auto it = extraByHolder.constBegin(); it != extraByHolder.constEnd(); ++it) {
                if (it.value() != 0)
                    out << SkillUIContribution(it.key(), it.value(), false);
            }
        }
    }

    if (locked) lua_mutex.unlock();
    return out;
}

int Engine::correctCardTarget(const TargetModSkill::ModType type, const Player*from, const Card*card, const Player*to) const
{
    CorrectionTrace trace("Target modifier", from, to, card);
    if (!from || !card) return trace.finish(0, (trace ? CorrectionTrace::tr("missing source/card") : QString()));
    if (trace) trace.context(CorrectionTrace::tr("modType=%1 (0=residue, 1=distance limit, 2=extra target)").arg(int(type)));

    TargetModMemoScope *memo = TargetModMemoScope::active();
    const TargetModMemoScope::TargetKey memoKey{type, from, to, card, memo ? card->toString() : QString()};
    if (memo) {
        const auto cached = memo->m_targets.constFind(memoKey);
        if (cached != memo->m_targets.constEnd()) return trace.finish(cached.value(), (trace ? CorrectionTrace::tr("memo hit; callbacks not run") : QString()));
    }

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) return trace.finish(0, (trace ? CorrectionTrace::tr("Lua mutex busy; client fallback") : QString()));
        lua_mutex.lock();
        locked = true;
    }

    const auto targetModSkills = roomRuleSkills<TargetModSkillV2>(getTargetModSkills(), from, trace);
    int x = 0;
    if (trace) trace.note(QStringLiteral("aggregate base"), 0);
    const auto subcardNames = consumedEquipNames(from, card);
    const bool residue = type == TargetModSkill::Residue;
    if (residue || type == TargetModSkill::DistanceLimit || type == TargetModSkill::ExtraTarget) {
        auto scan = sourceRuleScan(targetModSkills, from, trace, memo != nullptr);
        for (qsizetype i = scan.next(0); i < targetModSkills.size(); i = scan.next(i + 1)) {
            const auto &[skill, v2] = targetModSkills.at(i);
            if (trace && heldByNoSeat(v2, from)) {
                trace.skipped(skill, CorrectionTrace::tr("no seat holds this skill"));
                continue;
            }
            if (!subcardNames.isEmpty() && subcardNames.contains(skill->objectName())) {
                if (trace) trace.skipped(skill, CorrectionTrace::tr("equipment consumed as subcard"));
                continue;
            }
            if (!matchExpPattern(skill->getPattern(), from, card)) {
                if (trace) trace.skipped(skill, CorrectionTrace::tr("card pattern mismatch"));
                continue;
            }
            if (v2) {
                const auto results = evaluateCorrectSkill(
                    v2, v2->getHolderSelector(), from, to, card, type, true, false, true, MaxCardsType::Max, &trace);
                x += sumApplicableResults(results, residue);
            } else if (residue) {
                const int value = skill->getResidueNum(from, card, to);
                if (trace) trace.legacy(skill, value, QStringLiteral("add; V1 -1 maps to 1000"));
                x += value == -1 ? 1000 : value;
            } else {
                const int value = type == TargetModSkill::DistanceLimit
                    ? skill->getDistanceLimit(from, card, to) : skill->getExtraTargetNum(from, card);
                if (trace) trace.legacy(skill, value, QStringLiteral("add"));
                x += value;
            }
            if (x > 500) {
                if (trace) trace.note(QStringLiteral("short circuit"), x, CorrectionTrace::tr("aggregate > 500; later skills not evaluated"));
                break;
            }
        }
    }
    if (locked) lua_mutex.unlock();
    if (memo) memo->m_targets.insert(memoKey, x);
    return trace.finish(x, (trace ? CorrectionTrace::tr("modifier subtotal; not total allowance") : QString()));
}

bool Engine::hasResidueUnlimited(const Player *from, const Card *card, const Player *to) const
{
    CorrectionTrace trace("Unlimited residue", from, to, card);
    if (!from || !card) return trace.finish(false, (trace ? CorrectionTrace::tr("missing source/card") : QString()));

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        if (from && from->inherits("ClientPlayer")) return trace.finish(false, (trace ? CorrectionTrace::tr("Lua mutex busy") : QString()));
        lua_mutex.lock();
        locked = true;
    }

    const auto targetModSkills = roomRuleSkills<TargetModSkillV2>(getTargetModSkills(), from, trace);
    const auto subcardNames = consumedEquipNames(from, card);
    auto scan = sourceRuleScan(targetModSkills, from, trace, TargetModMemoScope::s_current != nullptr);
    for (qsizetype i = scan.next(0); i < targetModSkills.size(); i = scan.next(i + 1)) {
        const auto &[skill, v2] = targetModSkills.at(i);
        if (trace && heldByNoSeat(v2, from)) {
            trace.skipped(skill, CorrectionTrace::tr("no seat holds this skill"));
            continue;
        }
        if (!subcardNames.isEmpty() && subcardNames.contains(skill->objectName())) {
            if (trace) trace.skipped(skill, CorrectionTrace::tr("equipment consumed as subcard"));
            continue;
        }
        if (matchExpPattern(skill->getPattern(), from, card)) {
            if (!v2) {
                const int value = skill->getResidueNum(from, card, to);
                if (trace) trace.legacy(skill, value, QStringLiteral("V1 -1 unlimited check"));
                if (value == -1) {
                    if (locked) lua_mutex.unlock();
                    return trace.finish(true, (trace ? CorrectionTrace::tr("unlimited; later skills not evaluated") : QString()));
                }
                continue;
            }
            const auto results = evaluateCorrectSkill(
                v2, v2->getHolderSelector(), from, to, card,
                TargetModSkill::Residue, true, false, false, MaxCardsType::Max, &trace);
            for (const CorrectSkillResult &result : results) {
                if (result.applies && result.unlimited) {
                    if (locked) lua_mutex.unlock();
                    return trace.finish(true, (trace ? CorrectionTrace::tr("unlimited; later skills not evaluated") : QString()));
                }
            }
        } else if (trace) trace.skipped(skill, CorrectionTrace::tr("card pattern mismatch"));
    }
    if (locked) lua_mutex.unlock();
    return trace.finish(false);
}

bool Engine::correctSkillValidity(const Player*player, const Skill*skill) const
{
    if (AiProbe::enabled()) AiProbe::bump(AiProbe::Slot_correctSkillValidity);
    if (player && player->isClientPlayer()) {
        return true; 
    }

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        lua_mutex.lock();
        locked = true;
    }

    bool ret = true;
    foreach (const InvaliditySkill*is, getInvaliditySkills()) {
        if (!invalidityCallbackMayReject(is, player, skill)) continue;
        if (is->isSkillValid(player, skill)) continue;
        ret = false;
        break;
    }

    if (locked) lua_mutex.unlock();
    return ret;
}

int Engine::correctAttackRange(const Player*target, bool include_weapon, bool fixed) const
{
    CorrectionTrace trace("Attack range correction", target);
    if (trace) trace.context(CorrectionTrace::tr("fixed=%1").arg(fixed));
    if (trace) trace.context(CorrectionTrace::tr("includeWeapon=%1").arg(include_weapon));
    // Attack range depends only on the source; target selection asks again for each candidate.
    TargetModMemoScope *memo = TargetModMemoScope::active();
    const TargetModMemoScope::SeatKey memoKey{
        TargetModMemoScope::SeatKey::AttackRange, target, nullptr, fixed, include_weapon};
    if (memo) {
        const auto cached = memo->m_seats.constFind(memoKey);
        if (cached != memo->m_seats.constEnd()) return trace.finish(cached.value(), (trace ? CorrectionTrace::tr("memo hit; callbacks not run") : QString()));
    }

    bool locked = lua_mutex.tryLock();
    if (!locked) {
        // No fixed correction is -1; zero would replace the client's base range of 1.
        if (target && target->inherits("ClientPlayer")) return trace.finish(fixed ? -1 : 0, (trace ? CorrectionTrace::tr("Lua mutex busy; client fallback") : QString()));
        lua_mutex.lock();
        locked = true;
    }

    int extra = fixed ? -1 : 0;
    if (trace) trace.note(QStringLiteral("aggregate base"), fixed ? -1 : 0);
    const auto attackRangeSkills = roomRuleSkills<AttackRangeSkillV2>(getAttackRangeSkills(), target, trace);
    auto scan = sourceRuleScan(attackRangeSkills, target, trace);
    for (qsizetype i = scan.next(0); i < attackRangeSkills.size(); i = scan.next(i + 1)) {
        const auto &[skill, v2] = attackRangeSkills.at(i);
        if (!v2) {
            if (fixed) {
                const int value = skill->getFixed(target, include_weapon);
                if (trace) trace.legacy(skill, value, QStringLiteral("fixed maximum"));
                if (value > extra) extra = value;
            } else {
                const int value = skill->getExtra(target, include_weapon);
                if (trace) trace.legacy(skill, value, QStringLiteral("add"));
                extra += value;
            }
            continue;
        }

        const auto results = evaluateCorrectSkill(
            v2, v2->getHolderSelector(), target, nullptr, nullptr, -1,
            include_weapon, fixed, false, MaxCardsType::Max, &trace);
        extra = fixed ? maximumApplicableResult(results, extra)
                      : extra + sumApplicableResults(results, false);
    }
    if (locked) lua_mutex.unlock();
    if (memo) memo->m_seats.insert(memoKey, extra);
	return trace.finish(extra);
}

QString Engine::removeNumberInQString(const QString &str) const
{
    QString _str;
    for (int i = 0; i < str.length(); i++) {
        if (QString(str[i]).toInt() > 0) break;
        else _str.append(str[i]);
    }
    return _str;
}

// --- Resource Alias System ---
void Engine::addResourceAlias(const QString &category, const QString &original, const QString &alias)
{
    m_resourceAliases[category][original] = alias;
}

QString Engine::getResourceAlias(const QString &category, const QString &original) const
{
    if (m_resourceAliases.contains(category)) {
        const QHash<QString, QString> &categoryMap = m_resourceAliases[category];
        if (categoryMap.contains(original))
            return categoryMap[original];
    }
    return original;
}

void Engine::addResourceAliasList(const QString &category, const QString &original, const QString &alias)
{
    if (!m_resourceAliasLists[category][original].contains(alias)) {
        m_resourceAliasLists[category][original] << alias;
    }
}

QStringList Engine::getResourceAliasList(const QString &category, const QString &original) const
{
    if (m_resourceAliasLists.contains(category)) {
        const QHash<QString, QStringList> &categoryMap = m_resourceAliasLists[category];
        if (categoryMap.contains(original))
            return categoryMap[original];
    }
    return QStringList();
}

void Engine::addQmlMark(const QString &pattern, const QString &qmlPath, const QString &anchor)
{
    static const QStringList anchors{QStringLiteral("mark-area"), QStringLiteral("avatar"),
        QStringLiteral("top"), QStringLiteral("bottom")};
    QString error;
    if (pattern.isEmpty() || pattern == QLatin1String("*")) {
        qWarning().noquote() << "Engine::addQmlMark: a mark name or prefix is required";
        return;
    }
    if (!anchors.contains(anchor)) {
        qWarning().noquote() << "Engine::addQmlMark:" << pattern << "unknown anchor" << anchor;
        return;
    }
    if (!QmlElementPath::isAllowed(qmlPath, &error)) {
        qWarning().noquote() << "Engine::addQmlMark:" << pattern << error;
        return;
    }
    for (QmlMarkBinding &binding : m_qmlMarks) {
        if (binding.pattern == pattern) {
            binding.qmlPath = qmlPath;
            binding.anchor = anchor;
            return;
        }
    }
    m_qmlMarks.append({pattern, qmlPath, anchor});
}

QmlMarkBinding Engine::qmlMarkFor(const QString &mark) const
{
    // Exact names win; otherwise the longest matching prefix.
    const QmlMarkBinding *best = nullptr;
    for (const QmlMarkBinding &binding : m_qmlMarks) {
        if (binding.pattern == mark)
            return binding;
        if (binding.pattern.endsWith(QLatin1Char('*'))) {
            const QString prefix = binding.pattern.left(binding.pattern.size() - 1);
            if (mark.startsWith(prefix) && (!best || prefix.size() > best->pattern.size() - 1))
                best = &binding;
        }
    }
    return best ? *best : QmlMarkBinding();
}

bool Engine::isQmlMark(const QString &mark) const
{
    return !m_qmlMarks.isEmpty() && qmlMarkFor(mark).isValid();
}

TransferSkill *Engine::getTransfer()
{
    if (const auto *registered = dynamic_cast<const TransferSkill *>(getViewAsSkill("heg_transfer")))
        return const_cast<TransferSkill *>(registered);
    if (!m_transfer) {
        m_transfer = new TransferSkill;
        m_transfer->setParent(this);
    }
    return m_transfer;
}

#ifdef LOGNETWORK
void Engine::handleNetworkMessage(QString s)
{
    QTextStream out(&logFile);
    out << s << "\n";
}
#endif // LOGNETWORK

void Engine::godLottery(QStringList &list) const
{
	if(Config.AddGodGeneral)
		return;
	qDebug("godLottery");

	Config.beginGroup("godlottery");
	foreach (const General *general, getAllGenerals()) {
		if(general->getKingdom()=="god"&&general->objectName().contains("shen")){
			if(qsanRandomBounded(10000)<=Config.value(general->objectName()).toInt()) {

				list.append(general->objectName());
			}//else

		}
	}
	Config.endGroup();
}

void Engine::godLottery(QSet<QString> &generalSet) const
{
	QStringList list = generalSet.values();
	godLottery(list);
	generalSet = qsanToSet(list);
}

QString Engine::getAiData() const
{
    return AiDataStore::read();
}

bool Engine::setAiData(const QString &json) const
{
    return AiDataStore::write(json);
}
