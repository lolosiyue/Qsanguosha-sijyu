#ifndef _GAME_SNAPSHOT_H
#define _GAME_SNAPSHOT_H

#include <QObject>
#include <QDateTime>
#include <QVariantMap>
#include <QList>
#include <QMap>
#include <QString>

#include "resolution-history.h"

class Room;
class ServerPlayer;

namespace GameSnapshotTags {
// Skills like to stash a ServerPlayer* (another player in the room) in room or player
// tags. A pointer is not a JSON value by itself, but what it points to already has a name
// inside the snapshot (players[].objectName), so at capture time it is losslessly
// recorded as the single-key marker {"__player": "<objectName>"}, and restore resolves
// the runtime pointer back by name (takeover-scenario.cpp).
inline constexpr char PlayerRefKey[] = "__player";
// A CardUseStruct that is kept in the room tag UseHistory<id> of a delayed trick waiting in
// a judging area is recorded as the single-key envelope {"__cardUse": {...}}; see
// CardUseSnapshot.
inline constexpr char CardUseKey[] = "__cardUse";
}

// A distinct on-disk contract. Legacy partial snapshots must never be used
// for takeover: a node is either lossless or ineligible.
struct RngSnapshot
{
    QString algorithm;
    QString seed;
    QString drawCount;

    QVariantMap serialize() const;
    static RngSnapshot deserialize(const QVariantMap &map);
};

struct SkillInstanceSnapshot
{
    QString skillName;
    int instanceID = 0;
    int source = 0;
    QString parentSkillName;
    int parentInstanceID = 0;
    QString parentRefOwner;
    QString parentRefSkillName;
    int parentRefInstanceID = 0;
    QVariantMap frozenSource;
    QVariantMap grantActivation;
    bool visible = true;
    bool hasAmountOverride = false;
    int amountOverride = 0;
    int bindHead = 0;
    QVariantMap state;
    QVariantMap correctState;
    QStringList publicStateKeys;

    QVariantMap serialize() const;
    static SkillInstanceSnapshot deserialize(const QVariantMap &map);
};

// The use of a physical delayed trick, as plain values. Players are snapshot objectNames;
// the card id is the numeric suffix of the UseHistory<id> tag key, so it is not stored.
// Takeover rebuilds the CardUseStruct from it (takeover-scenario.cpp).
struct CardUseSnapshot
{
    // Which object the struct's card pointer was: the room's wrapper or its inner card.
    QString cardPart;
    QString from;
    QStringList to;
    QString who;
    bool ownerUse = true;
    bool addHistory = true;
    bool handcard = false;
    bool validateTargets = false;
    // Entries are either a "_" token such as _ALL_TARGETS or a player objectName.
    QStringList nullified;
    QStringList noRespond;
    QStringList noOffset;
    int extraUse = 0;
    bool bypassCost = false;
    bool skipEffect = false;
    bool finished = false;
    QString revealHistoryKey;
    qint64 revealEventId = 0;

    // serialize() returns the {"__cardUse": {...}} envelope that deserialize() reads.
    QVariantMap serialize() const;
    // Strict: exact key set, exact types and bounded sizes. Numbers read back from JSON
    // may be integral doubles or qlonglongs, and string lists may be QVariantLists.
    static bool deserialize(const QVariant &envelope, CardUseSnapshot *out);
    static bool isEnvelope(const QVariant &value);
    // The physical card id of a UseHistory<id> tag key; the suffix must be the canonical
    // decimal id of a card that exists.
    static bool cardIdFromTagKey(const QString &key, int *cardId);

    bool operator==(const CardUseSnapshot &other) const;
    bool operator!=(const CardUseSnapshot &other) const { return !(*this == other); }
};

struct CardSnapshot
{
    int id = -1;
    QString objectName;
    QString className;
    QString suit;
    int suitId = -1;
    int number = -1;
    QString skillName;
    int skillInstanceId = 0;
    QString sourceSkillName;
    int sourceSkillInstanceId = 0;
    QString activationSkillName;
    int activationSkillInstanceId = 0;
    QVariantMap appliedPhysicalEffectSource;
    bool modified = false;
    QStringList flags;
    QMap<QString, int> marks;
    QVariantMap tags;

    QVariantMap serialize() const;
    static CardSnapshot deserialize(const QVariantMap &map);
};

struct PlayerSnapshot
{
    QString objectName;
    QString screenName;
    QString general;
    QString general2;
    QString kingdom;
    QString role;
    int hp = 0;
    int maxhp = 0;
    int seat = 0;
    int playerSeat = 0;
    bool alive = false;
    bool faceup = true;
    bool chained = false;
    bool owner = false;
    bool roleShown = false;
    bool generalShowed = false;
    bool general2Showed = false;
    QString gender;
    QString state;

    QList<int> handcards;
    QList<int> equips;
    QList<int> judgingArea;
    QMap<QString, QList<int>> piles;
    QMap<QString, int> marks;
    QStringList flags;
    QStringList skills;
    QMap<QString, int> history;
    QMap<int, int> equipAreas;
    QVariantMap dynamicProperties;
    QVariantMap tags;
    QList<SkillInstanceSnapshot> skillInstances;

    QVariantMap serialize() const;
    static PlayerSnapshot deserialize(const QVariantMap &map);
    static PlayerSnapshot fromPlayer(ServerPlayer *player);

    bool operator==(const PlayerSnapshot &other) const { return objectName == other.objectName; }
};

struct GlobalSnapshot
{
    int turnCount = 0;
    int roundCount = 0;
    quint64 turnSerial = 0;
    QString currentPlayer;
    QString currentPhase;
    QString gameMode;
    QStringList packages;

    QList<int> drawPile;
    QList<int> discardPile;
    QList<PlayerSnapshot> players;
    QStringList seatOrder;

    // Every physical card and its current room mapping.
    QList<CardSnapshot> cards;
    QMap<int, int> cardPlaces;
    QMap<int, QString> cardOwners;

    QVariantMap equipAreaOccupancy{{QStringLiteral("last_generation"), QStringLiteral("0")},
                                   {QStringLiteral("grants"), QVariantList{}}};
    QVariantMap roomTags;
    QStringList chatHistory;
    QVariantMap catalogFingerprint;
    QVariantMap configFingerprint;
    RngSnapshot gameplayRng;
    RngSnapshot aiRng;
    QVariantList pendingExtraTurns;
    QVariantMap luaTakeoverState;
    ResolutionHistorySnapshot resolutionHistory;
    QStringList unsupportedState;
    bool eligible = true;
    QString ineligibleReason;

    QVariantMap serialize() const;
    static GlobalSnapshot deserialize(const QVariantMap &map);
};

class GameSnapshot : public QObject
{
    Q_OBJECT

public:
    static constexpr int TakeoverSchemaVersion = 4;
    static constexpr int PreviousTakeoverSchemaVersion = 3;
    static QString takeoverFormat();

    explicit GameSnapshot(QObject *parent = nullptr);
    explicit GameSnapshot(Room *room, QObject *parent = nullptr);
    explicit GameSnapshot(const QString &filepath, QObject *parent = nullptr);

    enum class SaveMode { PlatformDefault, Buffered, Streaming };
    // With a store the snapshot streams and keeps the resolution history out of
    // line as <snapshot folder>/history/<sha256>.json (history version 3), and
    // chunks lists every page file the save referenced or created, also when the
    // save fails. Without one the history stays inline (version 2).
    bool save(const QString &filepath, SaveMode mode = SaveMode::PlatformDefault,
              ResolutionHistoryChunkStore *store = nullptr,
              QList<ResolutionHistoryChunkRef> *chunks = nullptr);
    // load() reads the chunk files of a version 3 history from the history/
    // folder next to the snapshot and verifies them against their file names.
    bool load(const QString &filepath, const QByteArray &expectedSha256 = QByteArray());
    // Names of the history chunk files one snapshot file refers to, without
    // loading or validating the snapshot itself.
    static bool readHistoryChunkNames(const QString &snapshotPath, QStringList *fileNames,
                                      QString *error = nullptr);

    GlobalSnapshot getState() const;
    void setState(const GlobalSnapshot &state);

    int getTurnCount() const;
    void setTurnCount(int turn);
    quint64 getTurnSerial() const;
    void setTurnSerial(quint64 serial);
    QDateTime getTimestamp() const;
    QString getReplayPath() const;
    void setReplayPath(const QString &path);

    QString getSnapshotType() const;
    void setSnapshotType(const QString &type);
    QString getDescription() const;
    void setDescription(const QString &desc);
    bool isEligible() const;
    QString getError() const;

    static QString getSnapshotDir(const QString &replayPath);
    static QString generateSnapshotFilename(int turnCount, const QString &type, const QString &playerName = QString());
    static QVariantMap currentCatalogFingerprint();
    static QVariantMap currentConfigFingerprint(const QString &gameMode = QString());
    static bool validateRuntimeCompatibility(const GlobalSnapshot &state,
                                             QString *error = nullptr);

private:
    GlobalSnapshot m_state;
    QDateTime m_timestamp;
    QString m_replayPath;
    QString m_snapshotType;
    QString m_description;
    int m_turnCount = 0;
    QString m_error;
};

#endif
