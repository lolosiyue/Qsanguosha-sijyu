#ifndef _SERVER_PLAYER_H
#define _SERVER_PLAYER_H

class AI;
class RecordBuffer;
class HeadlessReplaySession;

class CardMoveReason;
struct PhaseStruct;
struct PindianStruct;

class ClientSocket;

#include "player.h"
#include "protocol.h"

#include <QMutex>
#include <QScopedValueRollback>
#include "protocol/protocol-runtime.h"
#include "protocol/state/player-ui-state.h"

#include <atomic>
#include <functional>

class ServerPlayer : public Player
{
    Q_OBJECT
    Q_PROPERTY(QString ip READ getIp)

public:
    explicit ServerPlayer(Room *room);
    ~ServerPlayer();

    void setSocket(ClientSocket *socket);
    void adoptProtocolConnectionState(
        const QSanProtocol::ProtocolConnectionState &state);
    void kick();
    // onNumbered, when given, runs after the frame has been numbered and
    // encoded but before it is queued for the socket, so a caller can publish
    // the message id it is going to wait on before any reply can arrive.
    quint64 sendProtocolMessage(QSanProtocol::ProtocolMessage message,
                                const std::function<void(quint64)> &onNumbered
                                    = std::function<void(quint64)>(),
                                quint64 personalStyleConnection = 0);
    quint64 protocolConnectionGeneration() const;
    bool hasNotificationConsumer() const;
    static bool anyNotificationConsumer(const QList<ServerPlayer *> &seats);
    bool hasControllerLink() const;
    static bool hasControllerLinks(const QList<ServerPlayer *> &seats);
    // Before controller resolution the callback must also see seats with no
    // local consumer if control was granted, including during an earlier send.
    static void forEachNotificationRecipient(const QList<ServerPlayer *> &seats,
                                             const std::function<void(ServerPlayer *)> &send,
                                             bool resolveControllers = false);
    [[nodiscard]] QScopedValueRollback<const Room *> reconnectWireScope() const;
    QString reportHeader() const;
    //void drawCard(const Card *card);
    Room *getRoom() const;
    // Synchronize complete state to the owner and public values to visible observers.
    void setSkillInstanceState(const QString &skillName, int instanceID, const QVariantMap &state,
                              SkillStateVisibility visibility = SkillStatePrivate) override;
    void removeSkillInstanceState(const QString &skillName, int instanceID) override;
    void setSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key,
                                   const QVariant &value, SkillStateVisibility visibility = SkillStatePrivate) override;
    void removeSkillInstanceStateValue(const QString &skillName, int instanceID, const QString &key) override;
    void setOnsoleOwner(ServerPlayer *owner);
    ServerPlayer *getOnsoleOwner() const;
    void broadcastSkillInvoke(const Card *card) const;
    void broadcastSkillInvoke(const QString &card_name) const;
    void peiyin(const Skill *skill, int type = -1);
    void peiyin(const QString &skillName, int type = -1);
    //int getRandomHandCardId() const;
    //const Card *getRandomHandCard() const;
    void obtainCard(const Card *card, bool visible = true);
    void throwAllEquips(const QString &reason = "");
    void throwAllHandCards(const QString &reason = "");
    void throwAllHandCardsAndEquips(const QString &reason = "");
    void throwAllCards(const QString &reason = "");
    void bury();
    void throwAllMarks(bool visible_only = true);
    void clearOnePrivatePile(const QString &pile_name);
    void clearPrivatePiles();
    void fillHandCards(int n, const QString &reason = QString());
    void drawCards(int n, const QString &reason = "", bool isTop = true, bool visible = false);
    QList<int> drawCardsList(int n, const QString &reason = "", bool isTop = true, bool visible = false);
    bool askForSkillInvoke(const QString &skill_name, const QVariant &data = QVariant(), bool notify = true);
    bool askForSkillInvoke(const Skill *skill, const QVariant &data = QVariant(), bool notify = true);
    bool askForSkillInvoke(const QString &skill_name, ServerPlayer *player, bool notify = true);
    bool askForSkillInvoke(const Skill *skill, ServerPlayer *player, bool notify = true);
    QList<int> forceToDiscard(int discard_num, bool include_equip, bool is_discard = true, const QString &pattern = ".");
    //virtual QList<const Card *> getHandcards() const;
    QList<const Card *> getCards(const QString &flags) const;
    DummyCard *wholeHandCards() const;
    bool hasNullification() const;
    bool pindian(ServerPlayer *target, const QString &reason, const Card *card1 = nullptr);
    int pindianInt(ServerPlayer *target, const QString &reason, const Card *card1 = nullptr);
    PindianStruct *PinDian(ServerPlayer *target, const QString &reason, const Card *card1 = nullptr);
    //PindianStruct *PinDians(QList<ServerPlayer *>targets, const QString &reason, const Card *card1 = nullptr);
    void turnOver();
    void play(QList<Player::Phase> set_phases = QList<Player::Phase>());
    bool changePhase(Player::Phase from, Player::Phase to);

    QList<Player::Phase> &getPhases();
    void skip(Player::Phase phase, bool isCost = false);
    void insertPhase(Player::Phase phase);
    bool isSkipped(Player::Phase phase) const;

    void gainMark(const QString &mark, int n = 1);
    void loseMark(const QString &mark, int n = 1);
    void loseAllMarks(const QString &mark_name);

    void addClub(const QString &club_name);
    void removeCurrentClub();

    void gainHujia(int n = 1, int max_num = 5);
    void loseHujia(int n = 1);
    void loseHujia(int n, const std::function<void(int)> &afterMutation);
    void loseAllHujias();

    virtual void addSkill(const QString &skill_name);
    virtual void addSkill(const QString &skill_name, bool head_skill);
    virtual void loseSkill(const QString &skill_name);
    virtual void loseSkill(const QString &skill_name, bool head);
    virtual void setGender(General::Gender gender);
    virtual void setTag(const QString &key, const QVariant &value);

    void setAI(AI *ai);
    AI *getAI() const;
    AI *getSmartAI() const;

    bool isOnline() const;
    // Turn lifecycle for AI clear epochs: open from TurnStart until GameRule clears
    // this turn's -Clear marks; play stays open until it clears the -PlayClear marks.
    bool isTurnOpen() const { return m_turnOpen; }
    bool isPlayOpen() const { return m_playOpen; }
    void setTurnLifecycle(bool turnOpen, bool playOpen);
    inline bool isOffline() const
    {
        return getState() == "robot" || getState() == "offline";
    }

    virtual int aliveCount(bool includeRemoved = false) const;
    //virtual int getHandcardNum() const;
    virtual void removeCard(int id, Place place);
    virtual void addCard(int id, Place place);
    void addCard(int id, Place place, const std::function<void()> &afterMutation);
    //virtual bool isLastHandCard(const Card *card, bool contain = false) const;

    void addVictim(ServerPlayer *victim);
    QList<ServerPlayer *> getVictims() const;

    void startRecord();
    bool saveRecord(const QString &filename);

    void setNext(ServerPlayer *next);
    ServerPlayer *getNext() const;
    ServerPlayer *getNextAlive(int n = 1) const;
    ServerPlayer *getNextGamePlayer(int n = 1) const;
    ServerPlayer *getPreviousAlive(int n = 1) const;
    ServerPlayer *getLastAlive(int n = 1) const;

    // 3v3 methods
    void addToSelected(const QString &general);
    QStringList getSelected() const;
    QString findReasonable(const QStringList &generals, bool no_unreasonable = false);
    void clearSelected();

    int getPlayerNumWithSameKingdom(const QString &reason, const QString &kingdom = QString(),
                                    MaxCardsType::MaxCardsCount type = MaxCardsType::Max) const override;
    PindianStruct *pindianSelect(ServerPlayer *target, const QString &reason, const Card *card = nullptr);
    bool pindian(PindianStruct *selection);
    PindianStruct *finishPindian(PindianStruct *selection);
    int getGeneralMaxHp() const;
    int getGeneralStartHp() const;
    int getGeneralStartHujia() const;
    virtual QString getGameMode() const;

    QString getIp() const;
    void introduceTo(ServerPlayer *player);
    void marshal(ServerPlayer *player) const;

    void addToPile(const QString &pile_name, const Card *card, bool open = true, QList<ServerPlayer *> open_players = QList<ServerPlayer *>());
    void addToPile(const QString &pile_name, int card_id, bool open = true, QList<ServerPlayer *> open_players = QList<ServerPlayer *>());
    void addToPile(const QString &pile_name, QList<int> card_ids, bool open = true, QList<ServerPlayer *> open_players = QList<ServerPlayer *>());
    void addToPile(const QString &pile_name, QList<int> card_ids, bool open, QList<ServerPlayer *> open_players, CardMoveReason reason);
    void addToRenPile(const Card *card, const QString &skill_name = "");
    void addToRenPile(int card_id, const QString &skill_name = "");
    void addToRenPile(QList<int> card_ids, const QString &skill_name = "");
    void exchangeFreelyFromPrivatePile(const QString &skill_name, const QString &pile_name, int upperlimit = 1000, bool include_equip = false);
    void addGeneralToPile(const QString &pile_name, const QString &general_name, bool open = true, QList<ServerPlayer *> open_players = QList<ServerPlayer *>());
    void addGeneralToPile(const QString &pile_name, const QStringList &general_names, bool open = true, QList<ServerPlayer *> open_players = QList<ServerPlayer *>());
    void removeGeneralFromPile(const QString &pile_name, const QString &general_name);
    void clearOneGeneralPile(const QString &pile_name);
    void clearGeneralPiles();
    void gainAnExtraTurn(QList<Player::Phase> phases = QList<Player::Phase>());
    void throwEquipArea(int i);
    void throwEquipArea(QList<int> list);
    void throwEquipArea();
    void addEquipArea(int i);
    void obtainEquipArea(QList<int> list);
    void obtainEquipArea(int i);
    void obtainEquipArea();
    void syncEquipAreaCount(int i);
    void throwJudgeArea();
    void obtainJudgeArea();
    ServerPlayer *getSaver() const;
    bool isLowestHpPlayer(bool only = false);
    void ViewAsEquip(const QString &equip_name, bool can_duplication = false);
    void removeViewAsEquip(const QString &equip_name, bool all_duplication = true);
    bool canUse(const Card *card, QList<ServerPlayer *> players = QList<ServerPlayer *>(), bool player_must_be_target = false);
    bool canUse(const Card *card, ServerPlayer *player, bool player_must_be_target = false);
    void endPlayPhase(bool sendLog = true);
    void breakYinniState();
    void enterYinniState(int type = 0);
    int getDerivativeCard(const QString &card_name, Player::Place place = Player::PlaceEquip, bool visible = true) const;
    void setCanWake(const QString &skill_name, const QString &waked_skill_name);
    bool hasWakeGrant(const QString &waked_skill_name) const;
    bool consumeWakeGrant(const QString &waked_skill_name);
    // Legacy consuming entry point; use hasWakeGrant() during candidate queries.
    bool canWake(const QString &waked_skill_name);
    QList<int> getHandPile() const;

    void summonFriends(const QString &type);
    bool inSiegeRelation(const ServerPlayer *skill_owner, const ServerPlayer *victim) const;
    bool inFormationRalation(ServerPlayer *teammate) const;
    bool askCommandto(const QString &reason, ServerPlayer *target);
    int startCommand(const QString &reason, ServerPlayer *target = nullptr);
    bool doCommand(const QString &reason, int index, ServerPlayer *source);
    void changeToLord();
    void askForGeneralShow();
    void showHiddenSkill(const QString &skill_name);
    void showGeneral(bool head_general = true, bool trigger_event = true, bool sendLog = true);
    void hideGeneral(bool head_general);
    void removeGeneral(bool head_general);
    void notifyPreshow();

    void addToShownHandCards(const QList<int> &card_ids);
    void removeShownHandCards(const QList<int> &card_ids, bool sendLog = false, bool moveFromHand = false);
    void addBrokenEquips(const QList<int> &card_ids);
    void removeBrokenEquips(const QList<int> &card_ids, bool sendLog = true, bool moveFromEquip = false);

    void copyFrom(ServerPlayer *sp);

    void startNetworkDelayTest();
    qint64 endNetworkDelayTest();

    //Synchronization helpers
    enum SemaphoreType
    {
        SEMA_MUTEX, // used to protect mutex access to member variables
        SEMA_COMMAND_INTERACTIVE // used to wait for response from client
    };
    inline QSemaphore *getSemaphore(SemaphoreType type)
    {
        return semas[type];
    }
    inline void acquireLock(SemaphoreType type)
    {
        semas[type]->acquire();
    }
    inline bool tryAcquireLock(SemaphoreType type, int timeout = 0)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        // Static Qt builds need the deadline overload; the old wrapper may
        // have been omitted from the prebuilt library.
        return semas[type]->tryAcquire(1, QDeadlineTimer(timeout));
#else
        return semas[type]->tryAcquire(1, timeout);
#endif
    }
    inline void releaseLock(SemaphoreType type)
    {
        semas[type]->release();
    }
    inline void drainLock(SemaphoreType type)
    {
        while (semas[type]->tryAcquire()) {
        }
    }
    inline void drainAllLocks()
    {
        for (int i = 0; i < S_NUM_SEMAPHORES; i++) {
            drainLock((SemaphoreType)i);
        }
    }
    inline QString getClientReplyString()
    {
        return m_clientResponseString;
    }
    inline void setClientReplyString(const QString &val)
    {
        m_clientResponseString = val;
    }
    inline const QVariant &getClientReply() const
    {
        return _m_clientResponse;
    }
    inline void setClientReply(const QVariant &val)
    {
        _m_clientResponse = val;
    }
    inline void addProperty(const char *property_name)
    {
        propertys.insert(QByteArray(property_name));
    }
    // Published from the sending thread before the request frame is queued and
    // read by whichever thread parses the reply, so it is not covered by
    // SEMA_MUTEX alone.
    std::atomic<quint64> m_expectedReplyMessageId{0};
    bool m_isClientResponseReady; //Suggest whether a valid player's reponse has been received.
    bool m_isWaitingReply; // Suggest if the server player is waiting for client's response.
    QVariant m_cheatArgs; // Store the cheat code received from client.
    QSanProtocol::CommandType m_expectedReplyCommand; // Store the command to be sent to the client.
    QVariant m_commandArgs; // Store the command args to be sent to the client.

    // static function
    static bool CompareByActionOrder(ServerPlayer *a, ServerPlayer *b);
    const Card *askForUseCard(const QString &pattern, const QString &prompt, ServerPlayer *who = nullptr, const Card *whocard = nullptr, QString flag = "");
    const Card *askForUseCard(const QString &pattern, const QString &prompt, bool addHistory, ServerPlayer *who = nullptr, const Card *whocard = nullptr, QString flag = "");
	const Card *askForResponseCard(const QString &pattern, const QString &prompt, const QVariant &data, ServerPlayer *who = nullptr, const Card *m_toCard = nullptr);
	const Card *askForResponseCard(const QString &pattern, const QString &prompt, const QVariant &data, ServerPlayer *who = nullptr, bool isProvision = false, const Card *m_toCard = nullptr);
    QList<ServerPlayer *> assignmentCards(QList<int> &cards, const QString &prompt = "", QList<ServerPlayer *> players = QList<ServerPlayer *>(), int max_num = -1, int min_num = 0, bool visible = false);
    void skillInvoked(const QString &skill_name, int type = -1, ServerPlayer *owner = nullptr);
    void skillInvoked(const Skill *skill, int type = -1, ServerPlayer *owner = nullptr);
    QList<ServerPlayer *> getRandomTargets(const Card *card, QList<ServerPlayer *> players = QList<ServerPlayer *>());
    void setSkillDescriptionSwap(const QString &skill_name, const QString &key, const QString &value, int instanceId = 0);
    void setCardDescriptionSwap(const QString &card_name, const QString &key, const QString &value);
    void setAvatarIcon(const QString &avatar_name, bool isSmall = false);
    bool damageRevises(QVariant &data, int n);
    Q_INVOKABLE void refreshUIState(bool force = false);
    // Old trigger entry broadcast the handMax property before skills ran.
    // Deferred UI rebuilds leave that number stale until the turn unwinds.
    // Callers gate the whole sweep with handMaxObserved(room) once.
    static bool handMaxObserved(Room *room);
    void broadcastHandMax();
    void refreshSkillDescriptionState();

    QStringList getPendingAnytimeSkills() const;
    void addPendingAnytimeSkill(const QString &skill_name);
    void removePendingAnytimeSkill(const QString &skill_name);
    void clearPendingAnytimeSkills();

protected:
    void connectNotify(const QMetaMethod &signal) override;
    void numericStateCommitted(const char *mutation, int hpBefore,
                               int maxHpBefore, int handBefore) override;
    //Synchronization helpers
    QSemaphore **semas;
    static const int S_NUM_SEMAPHORES;

private:
    friend class HeadlessReplaySession;
    friend class Room;
    friend class RoomManagedState;
    friend class PlayerLifecycleService;
    // Tears the connection down on the socket's own thread. Room-thread callers
    // must never touch QAbstractSocket directly.
    void disconnectSocketFromOwnerThread();
    void syncHegemonyRevealState();
    bool m_turnOpen = false;
    bool m_playOpen = false;

    ClientSocket *socket;
    QSanProtocol::ProtocolCodecRouter m_protocolRouter;
    QSanProtocol::ProtocolMessageIdGenerator m_protocolMessageIds;
    // Frames are numbered and queued under one lock, then written on this
    // object's own thread, so message_id order always matches wire order even
    // when the room thread and the main thread both send to this player.
    mutable QMutex m_outboundMutex;
    QList<QByteArray> m_outboundFrames;
    quint64 m_connectionGeneration = 0;
    quint64 m_lastIncomingMessageId = 0;
    //QList<const Card *> handcards;
    Room *room;
	ServerPlayer *onsole_owner;
    AI *ai;
    AI *trust_ai;
    QList<ServerPlayer *> victims;
    RecordBuffer *recordBuffer;
    QList<Phase> phases;
    int _m_phases_index;
    QList<PhaseStruct> _m_phases_state;
    ServerPlayer *next;
    QStringList selected; // 3v3 mode use only
    QDateTime test_time;
    QString m_clientResponseString;
    QVariant _m_clientResponse;
    QSet<QByteArray> propertys;
    PlayerUIState m_uiState;
    QStringList m_pendingAnytimeSkills;

private slots:
    void getMessage(const QByteArray &message);
    void sendMessage(const QByteArray &message);
    void flushOutbound();

signals:
    void disconnected();
    void request_got(const QString &request,
                     const QSanProtocol::ProtocolMessage &message);
    void message_ready(const QByteArray &msg);
};

#endif
