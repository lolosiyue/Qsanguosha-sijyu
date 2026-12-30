#ifndef _ENGINE_H
#define _ENGINE_H

//#include "card.h"
#include "skill.h"
#include "rules-content-manifest.h"
#include "skill-registry.h"
#include "engine-runtime-context.h"
#include "lua-runtime.h"
#include "util.h"
#include "json.h"
#include "engine-translation-catalog.h"
#include <QMutex>
#include <functional>
#include <QThread>
#include <QVariantMap>
#include <QJsonObject>

// Recursive mutex with yield/restore support.
// Unlike QRecursiveMutex, it allows atomically releasing all recursive
// lock levels (yield) and re-acquiring them later (restore), which is
// essential for preventing deadlocks when the server thread sleeps
// while holding the Lua lock.
class SafeLuaMutex {
public:
    void lock();
    void unlock();
    bool tryLock(int timeout = 0);
    int yield();
    void restore(int count);
private:
    QMutex m_mutex;
    QThread *m_owner = nullptr;
    int m_count = 0;
};

class Scenario;
class CardPattern;
class RoomState;
class ExpPattern;
class TransferSkill;
class RoomRuntime;
class RoomDefinitionRegistry;
class EngineRuntimeContextScope;
class Package;
using EnginePackageFactory = Package *(*)();

struct QmlMarkBinding
{
    QString pattern;
    QString qmlPath;
    QString anchor;
    bool isValid() const { return !qmlPath.isEmpty(); }
};

// Read-only replay of target selection. Restrict hidden V2 instances and record
// contributions; no scope may outlive a query or enclose a prompt/reveal.
class TargetModSkillQueryScope final {
public:
    TargetModSkillQueryScope(const Player *owner, const QList<SkillInstanceRef> &allowedHidden,
                             const QString &historyKey = QString(), qint64 useHistoryEventId = 0);
    TargetModSkillQueryScope(const Player *owner, const QMap<QString, bool> &flags);
    ~TargetModSkillQueryScope();
    static bool allows(const Player *owner, const SkillInstanceRef &ref);
    static void record(const Player *owner, const SkillInstanceRef &ref, const CorrectSkillResult &result);
    static int historyValue(const Player *owner, const QString &key, int value);
    static qint64 excludedHistoryUse(const Player *owner);
    static bool flagValue(const Player *owner, const QString &flag, bool value);
    QList<SkillInstanceRef> contributors() const { return m_contributors; }
    static bool isActive() { return s_current; }
private:
    Q_DISABLE_COPY(TargetModSkillQueryScope)
    const Player *m_owner;
    QList<SkillInstanceRef> m_allowedHidden;
    QList<SkillInstanceRef> m_contributors;
    QString m_historyKey;
    qint64 m_useHistoryEventId;
    bool m_flagsOnly = false;
    QMap<QString, bool> m_flags;
    TargetModSkillQueryScope *m_previous;
    static thread_local TargetModSkillQueryScope *s_current;
};

// Cache identical target, distance and attack-range queries during one unchanged UI refresh.
// The cache is local to its thread and lifetime and keyed by the server request revision.
// TargetModSkillQueryScope replay bypasses it.
class TargetModMemoScope final {
    struct SeatKey {
        enum Kind { Distance, AttackRange } kind;
        const Player *from;
        const Player *to;
        bool fixed;
        bool includeWeapon;

        bool operator==(const SeatKey &other) const noexcept {
            return kind == other.kind && from == other.from && to == other.to
                && fixed == other.fixed && includeWeapon == other.includeWeapon;
        }
        friend size_t qHash(const SeatKey &key, size_t seed = 0) noexcept {
            return qHashMulti(seed, int(key.kind), key.from, key.to, key.fixed, key.includeWeapon);
        }
    };

    struct TargetKey {
        TargetModSkill::ModType type;
        const Player *from;
        const Player *to;
        const Card *card;
        // A temporary card can be replaced at the very same address.
        QString identity;

        bool operator==(const TargetKey &other) const noexcept {
            return type == other.type && from == other.from && to == other.to
                && card == other.card && identity == other.identity;
        }
        friend size_t qHash(const TargetKey &key, size_t seed = 0) noexcept {
            return qHashMulti(seed, int(key.type), key.from, key.to, key.card, key.identity);
        }
    };

public:
    // Distance and attack-range answers kept between scopes of one owner while its
    // revision is unchanged. They are keyed by players only; card-keyed answers are not kept.
    struct Carry {
        QHash<SeatKey, int> values;
        quint64 revision = 0;
    };
    TargetModMemoScope();
    explicit TargetModMemoScope(std::function<quint64()> revision, Carry *carry = nullptr);
    ~TargetModMemoScope();
private:
    friend class Engine;
    Q_DISABLE_COPY(TargetModMemoScope)
    static TargetModMemoScope *active();
    QHash<SeatKey, int> m_seats;
    QHash<TargetKey, int> m_targets;
    std::function<quint64()> m_revision;
    quint64 m_seenRevision = 0;
    Carry *m_carry = nullptr;
    TargetModMemoScope *m_previous;
    static thread_local TargetModMemoScope *s_current;
};

struct EasyTextItem {
    QString text;
    QString audioPath;
    int type;

    EasyTextItem() : type(0) {}
    EasyTextItem(const QString &t, const QString &audio = QString(), int tp = 0)
        : text(t), audioPath(audio), type(tp) {}
};

// Tooltip contribution from one skill for a target; may include its holder.
struct SkillUIContribution {
    QString holderName; // Empty means System/no holder; the client displays "Self/System".
    int value;
    bool isFixed;

    SkillUIContribution()
        : value(0), isFixed(false) {}
    SkillUIContribution(const QString &holder, int v, bool fixed)
        : holderName(holder), value(v), isFixed(fixed) {}
};

class Engine : public QObject
{
    Q_OBJECT

public:
	Engine(bool isManualMode = false);
    ~Engine();

    // A GUI boot passes a callback that keeps its windows responsive; it runs about
    // every 30 ms while the Lua extensions load.
    static void setLoadPulse(void (*pulse)());

    void addTranslationEntry(const QString &key, const QString &value);
    QString translate(const QString &to_translate, bool initial = false) const;
    QVariantMap translationTable() const;
    QString getAiData() const;
    bool setAiData(const QString &json) const;
    lua_State *getLuaState() const;
    LuaRuntime *bootstrapLuaRuntime() const { return m_bootstrapLua.get(); }
    SafeLuaMutex &getLuaMutex() const;
    bool isGameLuaRuntime() const;
    bool isLuaDefinitionsLoaded() const;
    void finishLuaDefinitions();
    bool addModes(const QString &key, const QString &value, const QString &roles = "");
    bool addGameMode(const GameModeStruct &mode);

    void setGameModeShuffleSeats(const QString &mode_id, bool shuffle_seats);
    void setGameModeLordWelfare(const QString &mode_id, bool lord_welfare);
    void setGameModeRewardPolicy(const QString &mode_id, const QString &reward_policy);
    void setGameModeWinPolicy(const QString &mode_id, const QString &win_policy);

    void addModeGroup(const QString& groupName, const QStringList& modeIds);
    QStringList getGroupModes(const QString& groupName) const;
    QString getModeGroup(const QString& modeId) const;

    int getMiniSceneCounts();

    bool loadTestScenario(const QString &filePath);
    int getTestScenarioPlayerCount() const;

    void addPackage(Package *package);
    void addBanPackage(const QString &package_name);
    QList<const Package *> getPackages() const;
    const QSanRules::ContentManifest &rulesContentManifest() const { return m_rulesContentManifest; }
    QStringList rulesDeclaredList(const QString &key) const;
    const QStringList &rulesPackageOrder() const { return m_rulesPackageOrder; }
    QJsonObject rulesBundleIdentity() const;
    QMap<QString, QStringList> getPackageMap() const;
    Package *getPackage(const QString &package_name);
    void setPackage(Package *package);
    QStringList getBanPackages() const;
    // Membership test without copying the whole list into Lua on every call.
    bool isPackageBanned(const QString &package) const;
    QStringList getZhinangCards() const;
    void setZhinangCard(const QString &flag);
    Card *cloneCard(const Card *card) const;
    Card *cloneCard(const QString &name, Card::Suit suit = Card::NoSuit, int number = 0, const QStringList &flags = QStringList()) const;
    SkillCard *cloneSkillCard(const QString &name) const;
    QString getVersionNumber() const;
    QString getVersion() const;
    QString getVersionName() const;
    QString getMODName() const;
    QStringList getExtensions() const;
    QStringList getKingdoms() const;
    QString getKingdomColor(const QString &kingdom) const;
    QMap<QString, QString> getSkillTypeColorMap() const;
    QStringList getChattingEasyTexts() const;
    QList<EasyTextItem> getChattingEasyTextItems(const QString &general_name) const;
    QString getSetupString() const;

    QMap<QString, GameModeStruct> getAvailableModes() const;
    GameModeStruct getGameMode(const QString &mode_id) const;
    bool isCustomGameMode(const QString &mode_id) const;
    QString getModeName(const QString &mode) const;
    int getPlayerCount(const QString &mode) const;
    QString getRoles(const QString &mode) const;
    QString getRolesSingle(const QString &mode) const;
    QStringList getRoleList(const QString &mode) const;
    int getRoleIndex() const;

    bool hasSkipGeneralSelection(const QString &mode) const;
    void addSkipGeneralMode(const QString &mode);
    void removeSkipGeneralMode(const QString &mode);
    bool hasShowRoleMode(const QString &mode) const;
    void addShowRoleMode(const QString &mode);
    void removeShowRoleMode(const QString &mode);

    void initializeRoleMap();
    bool addRoleMapping(const QString& roleName, const QString& abbreviation);
    QString getRoleAbbreviation(const QString& roleName) const;
    QString getRoleByAbbreviation(const QString &targetValue, const QString &defaultKey = "") const;
    QStringList getAllRegisteredRoles() const;

    const CardPattern *getPattern(const QString &name, bool extra = true) const;
    bool matchPattern(const QString &pattern, const Player *player, const Card *card) const;
    bool matchExpPattern(const QString &pattern, const Player *player, const Card *card) const;
    Card::HandlingMethod getCardHandlingMethod(const QString &method_name) const;
    QList<const Skill *> getRelatedSkills(const QString &skill_name) const;
    const Skill *getMainSkill(const QString &skill_name) const;
    
    TransferSkill *getTransfer();

    QStringList getModScenarioNames() const;
    void addScenario(Scenario *scenario);
    const Scenario *getScenario(const QString &name) const;
    void addPackage(const QString &name);

    const General *getGeneral(const QString &name) const;
    int getGeneralCount(bool include_banned = false, const QString &kingdom = "") const;
    const Skill *getSkill(const QString &skill_name) const;
    const Skill *getSkill(const EquipCard *card) const;
    QStringList getSkillNames() const;
    Skill *getRealSkill(const QString &skill_name);
    const TriggerSkill *getTriggerSkill(const QString &skill_name) const;
    const TriggerSkill *getTriggerSkill(const QString &skill_name, int instanceId) const;
    const ViewAsSkill *getViewAsSkill(const QString &skill_name) const;
    const ViewAsEquipSkill *getViewAsEquipSkill(const QString &skill_name) const;
    const CardLimitSkill *getCardLimitSkill(const QString &skill_name) const;
    QList<const ProhibitSkill *> getProhibitSkills() const;
    QList<const DistanceSkill *> getDistanceSkills() const;
    QList<const MaxCardsSkill *> getMaxCardsSkills() const;
    QList<const TargetModSkill *> getTargetModSkills() const;
    QList<const InvaliditySkill *> getInvaliditySkills() const;
    QList<const TriggerSkill *> getGlobalTriggerSkills() const;
    QList<const AttackRangeSkill *> getAttackRangeSkills() const;
    QList<const ViewAsEquipSkill *> getViewAsEquipSkills() const;
    QList<const CardLimitSkill *> getCardLimitSkills() const;
    QList<const ProhibitPindianSkill *> getProhibitPindianSkills() const;
    void addSkills(QList<const Skill *> all_skills);

    int getCardCount() const;
    int getCardCountForMode(const QString &mode) const;
    int physicalCatalogSize() const;
    int firstInactivePhysicalCard(const QString &mode) const;
    const Card *getEngineCard(int cardId) const;
    // @todo: consider making this const Card *
    Card *getCard(int cardId, bool need_Q_ASSERT = true);
    WrappedCard *getWrappedCard(int cardId);

    QStringList getLords(bool contain_banned = false) const;
    QStringList getRandomLords() const;
    QStringList getRandomGenerals(int count, const QSet<QString> &ban_set = QSet<QString>(), const QString &kingdom = "") const;
    QList<int> getRandomCards(bool derivative = false) const;
    QString getRandomGeneralName() const;
    QStringList getLimitedGeneralNames(const QString &kingdom = "" , bool available = true) const;
    QStringList getSlashNames() const;
    QStringList getCardNames(const QString &pattern = ".") const;
    bool hasCard(const QString &name) const;
    QList<const General *> getAllGenerals() const;
    bool sameNameWith(const QString &name1, const QString &name2) const;

    bool playSystemAudioEffect(const QString &name, bool superpose = true) const;
    bool playAudioEffect(const QString &filename, bool superpose = true) const;
    void setAudioType(const QString &general_name, const QString &filename, const QString &types);
    int revisesAudioType(const QString &general_name, const QString &filename, int type) const;
    void playSkillAudioEffect(const QString &skill_name, int index, bool superpose = true) const;

    const ProhibitSkill *isProhibited(const Player *from, const Player *to, const Card *card, const QList<const Player *> &others = QList<const Player *>()) const;
    const ProhibitPindianSkill *isPindianProhibited(const Player *from, const Player *to) const;
    const CardLimitSkill *isCardLimited(const Player *player, const Card *card, Card::HandlingMethod method, bool isHandcard = false) const;
    bool hasApplicableCardLimitSkills(const Player *player) const;
    int correctDistance(const Player *from, const Player *to, bool fixed = false) const;
    int correctMaxCards(const Player *target, bool fixed = false,
        MaxCardsType::MaxCardsCount type = MaxCardsType::Max) const;
    // One distance-skill contribution (V1 getCorrect/V2 evaluateCorrectSkill), for refreshUIState.
    int contributionOfDistanceSkill(const DistanceSkill *skill, const Player *from, const Player *to, bool fixed = false) const;
    // Per-holder hand-limit skill contributions; fixed takes precedence over extra.
    QList<SkillUIContribution> listMaxCardsSkillContributions(const MaxCardsSkill *skill, const Player *target) const;
    int correctCardTarget(const TargetModSkill::ModType type, const Player *from, const Card *card, const Player *to = nullptr) const;
    bool hasResidueUnlimited(const Player *from, const Card *card, const Player *to = nullptr) const;
    bool correctSkillValidity(const Player *player, const Skill *skill) const;
    int correctAttackRange(const Player *target, bool include_weapon = true, bool fixed = false) const;

    void registerRoom(EngineRuntimeContext *room);
    void unregisterRoom();
    QObject *currentRoomObject();
    EngineRuntimeContext *currentRoomContext();
    Room *currentRoom();
    RoomState *currentRoomState();

    const Player *getCardOwner(int card_id);
    Player::Place getCardPlace(int card_id);

    QString getCurrentCardUsePattern();
    CardUseStruct::CardUseReason getCurrentCardUseReason();
    // The dying player saver is being asked to save, or empty outside that ask.
    QString getDyingSaveTarget(const Player *saver);

    QString findConvertFrom(const QString &general_name) const;
    bool isGeneralHidden(const QString &general_name) const;

    QString removeNumberInQString(const QString &str) const;

    // Resource Alias System
    void addResourceAlias(const QString &category, const QString &original, const QString &alias);
    QString getResourceAlias(const QString &category, const QString &original) const;
    void addResourceAliasList(const QString &category, const QString &original, const QString &alias);
    QStringList getResourceAliasList(const QString &category, const QString &original) const;

    // QML mark bindings: a mark named `pattern` (or starting with it, when it ends in '*')
    // is drawn by `qmlPath` on its seat instead of the stock mark text or button.
    void addQmlMark(const QString &pattern, const QString &qmlPath,
                    const QString &anchor = QStringLiteral("mark-area"));
    QmlMarkBinding qmlMarkFor(const QString &mark) const;
    bool isQmlMark(const QString &mark) const;

    inline QMultiMap<QString, QString> spConvertPairs() const
    {
        return sp_convert_pairs;
    }

private:
    friend class EngineRuntimeContextScope;
    QSanRules::ContentManifest m_rulesContentManifest;
    QJsonObject m_rulesLuaSnapshot;
    QStringList m_rulesPackageOrder;
    friend class RoomDefinitionRegistry;

    EngineRuntimeContext *swapCurrentRoomContext(EngineRuntimeContext *context);
    RoomRuntime *currentRoomRuntime() const;
    Package *clonePackageDefinition(const QString &objectName) const;
    void _loadMiniScenarios();
    void _loadModScenarios();
    void godLottery(QStringList &) const;
	void godLottery(QSet<QString> &) const;
    QList<const Skill *> getSafeSkills() const;
    EngineTranslationCatalog m_translationCatalog;
    QHash<QString, const General *> generals, available_generals;
    QHash<QString, const QMetaObject *> metaobjects;
    //QHash<QString, QString> className2objectName;
    SkillRegistry m_skillRegistry;
    mutable std::unique_ptr<class DistanceSkillCache> m_distanceSkillCache;
    mutable std::unique_ptr<struct DefinitionListCaches> m_definitionListCaches;
    QHash<QThread *, EngineRuntimeContext *> m_rooms;
    mutable QMutex m_mutex;
    QMap<QString, GameModeStruct> modes;
    QMap<QString, QString> mode_roles;
    QSet<QString> m_customModeIds;
    QMultiMap<QString, QString> related_skills;
    // Hidden ("#") related skill -> its lowest main key: what the former
    // linear scan of related_skills returned. Written only while loading packages.
    QHash<QString, QString> m_mainSkillByRelated;
    void indexRelatedSkill(const QString &mainSkill, const QString &relatedSkill);
    mutable QMap<QString, const CardPattern *> patterns;
    mutable QMap<QString, ExpPattern *> exp_patterns;
    QHash<QString, QList<int> > audio_type;
    QHash<QString, QHash<QString, QString> > m_resourceAliases;
    QHash<QString, QHash<QString, QStringList> > m_resourceAliasLists;
    QList<QmlMarkBinding> m_qmlMarks;
    QStringList m_skipGeneralModes;
    QStringList m_showRoleModes;
    QMap<QString, QStringList> m_modeGroups;
    QMap<QString, QString> m_modeGroupByMode;
    QMap<QString, QString> roleMap;
    QMap<QString, QString> m_roleByAbbreviation;

    QList<Card *> cards;
    std::unique_ptr<QObject> m_repeatedCardPackages;
    int m_originalCardCount = -1;
    int m_repeatedSetSize = 0;
    QHash<QString, Scenario *> m_scenarios, m_miniScenes;
    Scenario *m_customScene;
    Scenario *m_testScene;

    std::unique_ptr<LuaRuntime> m_bootstrapLua;
    mutable SafeLuaMutex lua_mutex;
    bool m_loadingLuaDefinitions = false;
    QSet<QString> m_luaPackageNames;
    QSet<QString> m_luaGeneralNames;
    QSet<QString> m_luaSkillNames;
    QSet<int> m_luaCardIds;
    QHash<QString, QList<int>> m_packageCardIds;
    QHash<QString, EnginePackageFactory> m_packageFactories;
    QMap<QString, QStringList> m_packageMap;

    //QHash<QString,const Card *> luaBasicCards, luaTrickCards;
    //QHash<QString,const Card *> luaWeapons, luaArmors ,luaTreasures;
    //QHash<QString,const Card *> LuaOffensiveHorses, LuaDefensiveHorses;
    QHash<QString,const Card *> name2cards;

    QMultiMap<QString, QString> sp_convert_pairs;
    QStringList extra_hidden_generals, removed_hidden_generals;
    QStringList extra_default_lords, removed_default_lords;
    QStringList lord_list, ZhinangCards;
    TransferSkill *m_transfer;

#ifdef LOGNETWORK
signals:
	void logNetworkMessage(QString);
public slots:
	void handleNetworkMessage(QString);
private:
	QFile logFile;
#endif // LOGNETWORK

signals:
    void audioEffectRequested(const QString &filename, bool superpose);

};

class EngineRuntimeContextScope
{
public:
    EngineRuntimeContextScope(Engine &engine, EngineRuntimeContext *context);
    ~EngineRuntimeContextScope();

    EngineRuntimeContextScope(const EngineRuntimeContextScope &) = delete;
    EngineRuntimeContextScope &operator=(const EngineRuntimeContextScope &) = delete;

private:
    Engine &m_engine;
    EngineRuntimeContext *m_previous;
};

static inline QVariant GetConfigFromLuaState(lua_State *L, const char *key)
{
    return GetValueFromLuaState(L, "config", key);
}

extern Engine *Sanguosha;

// RAII helper: locks the Lua SafeLuaMutex for the current scope.
class LuaLocker {
public:
    LuaLocker() { Sanguosha->getLuaMutex().lock(); }
    ~LuaLocker() { Sanguosha->getLuaMutex().unlock(); }
    LuaLocker(const LuaLocker &) = delete;
    LuaLocker &operator=(const LuaLocker &) = delete;
};

// RAII helper: temporarily yields ALL recursive lua_mutex locks during blocking waits,
// so the UI thread can freely query card/skill state (isAvailable, targetFilter, etc.).
// The destructor restores all locks before the server thread resumes Lua execution.
// If the current thread does NOT hold the mutex, this is a safe no-op.
class LuaUnlocker {
public:
    LuaUnlocker() : m_savedCount(Sanguosha->getLuaMutex().yield()) {}
    ~LuaUnlocker() { Sanguosha->getLuaMutex().restore(m_savedCount); }
    LuaUnlocker(const LuaUnlocker &) = delete;
    LuaUnlocker &operator=(const LuaUnlocker &) = delete;
private:
    int m_savedCount;
};

#endif
