#ifndef _CLIENT_H
#define _CLIENT_H

#include "standard.h"
#include "engine-runtime-context.h"
#include "client-core.h"
#include "client-interaction-presenter.h"
#include "custom-interaction-registry.h"
#include "protocol/protocol-message.h"
//#include "skill.h"
#include "room-state.h"
#include "protocol/session/managed-rewind-payloads.h"
//#include "protocol.h"
// Client signals and slots use ClientPlayer pointer types and lists. Qt's
// generated metatype array requires complete types (Q_DECLARE_METATYPE(T*)
// asserts sizeof(T)), so include the full definition. clientplayer.h only
// forward-declares Client, so this does not create a circular include.
#include "clientplayer.h"
#include <QJsonArray>
#include <QRegularExpression>

class Recorder;
class RecAnalysis;
class Replayer;
class DesktopInteractionView;
class QTextDocument;
class ClientSocket;
class ClientLiveSession;
class QTimer;

class Client : public QObject, public EngineRuntimeContext,
    public IClientInteractionPresenter
{
    Q_OBJECT
    Q_PROPERTY(Client::Status status READ getStatus WRITE setStatus)

public:
    enum Status
    {
        NotActive = 0x00,
        Responding = 0x01,
        Playing = 0x02,
        Discarding = 0x03,
        Exchanging = 0x04,
        ExecDialog = 0x05,
        AskForSkillInvoke = 0x06,
        AskForAG = 0x07,
        AskForPlayerChoose = 0x08,
        AskForYiji = 0x09,
        AskForGuanxing = 0x0A,
        AskForGongxin = 0x0B,
        AskForShowOrPindian = 0x0C,
        AskForGeneralTaken = 0x0D,
        AskForArrangement = 0x0E,
        AskForTriggerOrder = 0x0F,

        AskForQml = 0x10,

        RespondingUse = 0x11,
        RespondingForDiscard = 0x21,
        RespondingNonTrigger = 0x31,

        ClientStatusBasicMask = 0x0F
    };
    Q_ENUM(Status)

    // injectedSocket ownership is transferred to Client when it is non-null.
    explicit Client(QObject *parent, const QString &filename = "", ClientSocket *injectedSocket = nullptr,
                    bool takeoverRecord = false, bool initialReconnectRequested = false,
                    bool fallbackToFreshSignup = true);
    ~Client();

    // cheat functions
    void requestCheatGetOneCard(int card_id);
    void requestCheatChangeGeneral(const QString &name, bool isSecondaryHero = false);
    void requestCheatKill(const QString &killer, const QString &victim);
    void requestCheatDamage(const QString &source, const QString &target, DamageStruct::Nature nature, int points);
    void requestCheatRevive(const QString &name);
    void requestCheatRunScript(const QString &script);
    void requestCheatchangestate(const QString &target, int type, int points);

    // other client requests
    void requestSurrender();

    bool isReplayState() const { return nullptr != replayer; }
    int lastReplayPairIndex() const { return m_lastReplayPairIndex; }
    qint64 lastReplayElapsedMs() const { return m_lastReplayElapsedMs; }

    void disconnectFromHost();
    void replyToServer(QSanProtocol::CommandType command, const QVariant &arg = QVariant());
    void requestServer(QSanProtocol::CommandType command, const QVariant &arg = QVariant());
    void requestSkillPreshow(const QString &skillName, bool preshowed);
    void notifyServer(QSanProtocol::CommandType command, const QVariant &arg = QVariant());
    void onPlayerResponseCard(const Card *card, const QList<const Player *> &targets = QList<const Player *>());
    void setStatus(Status status);
    Status getStatus() const;
    int alivePlayerCount() const;
    QList<int> rememberedDrawPileTop() const;
    QList<int> rememberedDrawPileBottom() const;
    void onPlayerInvokeSkill(bool invoke);
    void onPlayerDiscardCards(const Card *card);
    void onPlayerReplyYiji(const Card *card, const Player *to);
    void onPlayerReplyGuanxing(const QList<int> &up_cards, const QList<int> &down_cards);
    void onPlayerDoGuanxingStep(int from, int to);
    void onPlayerAssignRole(const QList<QString> &names, const QList<QString> &roles);
    void onPlayerCancelAssignRole();
    void onPlayerChooseDraftGeneral(const QString &name);
    void onPlayerArrangeGenerals(const QStringList &names);
    void onPlayerChooseTriggerOrder(const QString &choice);
    QList<const ClientPlayer *> getPlayers() const;
    inline int getPlayerCount() const
    {
        return m_players.length();
    }
    void speakToServer(const QString &text);
    ClientPlayer *getPlayer(const QString &name);
    ClientPlayer *getNextPlayer(ClientPlayer *player) const;
    ClientPlayer *getLastPlayer(ClientPlayer *player) const;
    bool save(const QString &filename) const;
    QList<QByteArray> getRecords() const;
    QList<QSanProtocol::ProtocolMessage> getAnalysisMessages() const;
    const RecAnalysis *getRecordedAnalysis() const;
    QString getReplayPath() const;
    Replayer *getReplayer() const;
    QString getPlayerName(const QString &str);
    QString getSkillNameToInvoke() const;
    QString getSkillNameToInvokeData() const;
    lua_State *getLuaState() const;

    QTextDocument *getLinesDoc() const;
    QTextDocument *getPromptDoc() const;

    typedef void (Client::*Callback) (const QVariant &);

    void checkVersion(const QVariant &server_version);
    void setup(const QVariant &setup_str);
    void networkDelayTest(const QVariant &);
    void addPlayer(const QVariant &player_info);
    void onPlayerAddedMidGame(const QVariant &player_info);
    void removePlayer(const QVariant &player_name);
    void startInXs(const QVariant &);
    void arrangeSeats(const QVariant &seats);
    void activate(const QVariant &playerId);
    void startGame(const QVariant &pile);
    void hpChange(const QVariant &change_str);
    void maxhpChange(const QVariant &change_str);
    void resetPiles(const QVariant &arg);
    void addRound(const QVariant &);
    void setPileNumber(const QVariant &pile_str);
    void setTimeout(const QVariant &time);
    void synchronizeDiscardPile(const QVariant &discard_pile);
    void syncPile(const QVariant &pile_info);
    void gameOver(const QVariant &);
    void loseCards(const QVariant &);
    void getCards(const QVariant &);
    void updateProperty(const QVariant &);
    void updatePlayerUIState(const QVariant &);
    void stateSync(const QVariant &);
    void killPlayer(const QVariant &player_arg);
    void revivePlayer(const QVariant &player_arg);
    void warn(const QVariant &reason_json);
    void setMark(const QVariant &mark_str);
    void showCard(const QVariant &show_str);
    void showVirtualCard(const QVariant &arg);
    void cardProvenance(const QVariant &arg);
    void log(const QVariant &log_str);
    void speak(const QVariant &speak_data);
    void addHistory(const QVariant &history);
    void moveFocus(const QVariant &focus);
    void setEmotion(const QVariant &set_str);
    void changeTableBg(const QVariant &set_str);
    void setUiTheme(const QVariant &arg);
    void handleQmlElement(const QVariant &arg);
    void skillInvoked(const QVariant &invoke_str);
    void animate(const QVariant &animate_str);
    void cardLimitation(const QVariant &limit);
    void setNullification(const QVariant &str);
    void enableSurrender(const QVariant &enabled);
    void exchangeKnownCards(const QVariant &players);
    void setKnownCards(const QVariant &set_str);
    void viewGenerals(const QVariant &str);
    void setFixedDistance(const QVariant &set_str);
    void setAttackRangePair(const QVariant &set_arg);
    void updateEquipAreaOccupancy(const QVariant &arg);
    // Read-only view of the room's occupancy table; each notification replaces it whole.
    QString equipAreaOccupier(const QString &areaOwner) const;
    QString equipAreaOccupancyReason(const QString &areaOwner) const;
    QStringList equipAreasOccupiedBy(const QString &occupier) const;
    bool hasEquipAreaOccupancy() const { return !m_equipAreaOccupancy.isEmpty(); }
    void updateStateItem(const QVariant &state_str);
    void setAvailableCards(const QVariant &pile);
    void setCardMark(const QVariant &pattern_str);
    void setCardFlag(const QVariant &pattern_str);
    void updateCard(const QVariant &arg);
    void updateBossLevel(const QVariant &arg);
    void setSkillDescriptionSwap(const QVariant &reveal);
    void updateWeaponRange(const QVariant &arg);
    void playAudio(const QVariant &history);
    void addEquipArea(const QVariant &reveal);
    void setEquipAreaCount(const QVariant &reveal);
    void updateCardDescription(const QVariant &arg);

    void handleAnytimeSkillDone(const QVariant &arg);
    void setShownHandCards(const QVariant &arg);
    void setBrokenEquips(const QVariant &arg);
    void preshow(const QVariant &arg);
    void managedRewindState(const QVariant &payload);

    void askForQml(const QVariant &arg);
    void replyQml(const QVariant &result);

    void fillAG(const QVariant &cards_str);
    void takeAG(const QVariant &take_str);
    void clearAG(const QVariant &);

    //interactive server callbacks
    void askForCardOrUseCard(const QVariant &);
    void askForAG(const QVariant &);
    void askForSinglePeach(const QVariant &);
    void askForCardShow(const QVariant &);
    void askForSkillInvoke(const QVariant &);
    void askForChoice(const QVariant &);
    void askForDiscard(const QVariant &);
    void askForExchange(const QVariant &);
    void askForSuit(const QVariant &);
    void askForKingdom(const QVariant &arg);
    void askForNullification(const QVariant &);
    void askForPindian(const QVariant &);
    void askForCardChosen(const QVariant &);
    void askForPlayerChosen(const QVariant &);
    void askForGeneral(const QVariant &);
    void askForYiji(const QVariant &);
    void askForGuanxing(const QVariant &);
    void showAllCards(const QVariant &);
    void mirrorGuanxingStep(const QVariant &arg);
    void askForGongxin(const QVariant &);
    void askForTriggerOrder(const QVariant &);
    void askForAssign(const QVariant &); // Assign roles at the beginning of game
    void askForSurrender(const QVariant &);
    void askForLuckCard(const QVariant &);
    void handleGameEvent(const QVariant &);
    //3v3 & 1v1
    void askForOrder(const QVariant &);
    void askForRole3v3(const QVariant &);
    void askForDirection(const QVariant &);

    // 3v3 & 1v1 methods
    void fillGenerals(const QVariant &generals);
    void askForGeneral3v3(const QVariant &);
    void takeGeneral(const QVariant &take_str);
    void startArrange(const QVariant &to_arrange);

    void recoverGeneral(const QVariant &);
    void revealGeneral(const QVariant &);

    void attachSkill(const QVariant &skill);
    void syncSkillInstances(const QVariant &payload);
    void updateSkill(const QVariant &args);

    inline RoomState *getRoomState()
    {
        return &_m_roomState;
    }

    QObject *runtimeObject() override { return this; }
    RoomState *roomState() override { return getRoomState(); }
    const Player *cardOwner(int card_id) const override { return getCardOwner(card_id); }
    Player::Place cardPlace(int card_id) const override { return getCardPlace(card_id); }
    Card *card(int card_id) const override { return getCard(card_id); }
    std::shared_ptr<CorrectionTraceStore> correctionTraces() const override { return m_correctionTraces; }
    inline Card *getCard(int cardId) const
    {
        return _m_roomState.getCard(cardId);
    }

    inline void setCountdown(const QSanProtocol::Countdown &countdown)
    {
        m_mutexCountdown.lock();
        m_countdown = countdown;
        m_mutexCountdown.unlock();
    }

    inline QSanProtocol::Countdown getCountdown()
    {
        m_mutexCountdown.lock();
        QSanProtocol::Countdown countdown = m_countdown;
        m_mutexCountdown.unlock();
        return countdown;
    }

    inline QList<int> getAvailableCards() const
    {
        return available_cards;
    }

    const Player *getCardOwner(int card_id) const;
    Player::Place getCardPlace(int card_id) const;

    // public fields
    bool m_isDiscardActionRefusable;
    bool m_canDiscardEquip;
    QString m_cardDiscardPattern;
    bool m_noNullificationThisTime;
    QString m_noNullificationTrickName;
    QSet<QString> m_noNullificationPlayers;
    const ClientPlayer *m_respondingUseFixedTarget;
    int discard_num;
    int min_num;
    QString skill_name;
    QList<int> discarded_list;
    QStringList players_to_choose;
    int choose_max_num;
    int choose_min_num;
    int m_bossLevel;

    void setSelf(ClientPlayer *newSelf);

    // ── Client Architecture F1: structured interaction ───────────────────
    //
    // Client remains the protocol/transport layer: it receives packets, builds
    // InteractionRequests and hands them to ClientCore, and only calls
    // replyToServer() for real after the core accepts the answer. Rule truth stays
    // on the server; the UI is only responsible for presenting and collecting answers.
    //
    // Five kinds already migrated: choose general / choice / choose player / skill
    // invoke / response card. Other interactions still take the old path, see
    // docs/client-core-interaction-model.md.
    ClientCore *interactionCore() const { return m_interactionCore; }
    ClientLiveSession *liveSession() const { return m_liveSession; }
    bool isPresentationStateSyncActive() const;
    bool hasManagedRewindStatus() const { return m_hasManagedRewindStatus; }
    bool canStartManagedRewindGame() const;
    bool requestManagedRewindGameStart();
    bool canRequestManagedRewind() const;
    QString managedRewindStatusText() const;
    bool requestManagedRewind(const QString &operation);
    bool canRequestManagedRewindCancel() const;
    bool requestManagedRewindCancel();
    const QSanProtocol::RewindStatusPayload &managedRewindStatus() const
    { return m_managedRewindStatus; }
    QJsonArray interactionInventory() const;

    // Presentation ports used by DesktopInteractionView. Each one is the last line or two
    // of the original askForXxx() (emit signal + setStatus) moved over verbatim, so
    // RoomScene/Dashboard need not change a single line and the desktop look and
    // behavior are guaranteed unchanged.
    void presentGeneralChoice(const InteractionRequest &request) override;
    void presentOptionChoice(const InteractionRequest &request) override;
    void presentPlayerChoice(const InteractionRequest &request) override;
    void presentSkillInvoke(const InteractionRequest &request) override;
    void presentCardResponse(const InteractionRequest &request) override;
    void presentRoleAssignment(const InteractionRequest &request) override;
    void presentDirectionChoice(const InteractionRequest &request) override;
    void presentCardExchange(const InteractionRequest &request) override;
    void presentCardDiscard(const InteractionRequest &request) override;
    void presentRespondingUse(const InteractionRequest &request) override;
    void presentShowOrPindian(const InteractionRequest &request) override;
    void presentPlayCard(const InteractionRequest &request) override;
    void presentGuanxing(const InteractionRequest &request) override;
    void presentGongxin(const InteractionRequest &request) override;
    void presentYiji(const InteractionRequest &request) override;
    void presentSuitChoice(const InteractionRequest &request) override;
    void presentKingdomChoice(const InteractionRequest &request) override;
    void presentTriggerOrder(const InteractionRequest &request) override;
    void presentAmazingGrace(const InteractionRequest &request) override;
    void presentChooseCard(const InteractionRequest &request) override;
    void presentOrderChoice(const InteractionRequest &request) override;
    void presentRole3v3(const InteractionRequest &request) override;
    void presentBooleanPrompt(const InteractionRequest &request) override;
    void presentDraftGeneral(const InteractionRequest &request) override;
    void presentArrangeGeneral(const InteractionRequest &request) override;
    void presentQmlInteraction(const InteractionRequest &request) override;

    // The only UI reply entry: fill in identity, hand to ClientCore for validate/complete;
    // once accepted, the typed encoder produces and sends the single V2 wire reply.
    bool submitInteractionResponse(InteractionResponse response);

public slots:
    void signup();
    void processContextSwitch(const QVariant &target_name);
    void onPlayerChooseGeneral(const QString &_name);
    void onPlayerMakeChoice();
    void onPlayerChooseCard(int card_id = -2);
    void onPlayerChooseAG(int card_id);
    void onPlayerChoosePlayer(const QList<const Player *> &players);
    void trust();
    void addRobot(int num);

    void onPlayerReplyGongxin(int card_id = -1);

    void triggerAnytimeSkill(const QString &skill_name);
    bool isAnytimeSkillPending(const QString &skill_name) const;

protected:
    // operation countdown
    QSanProtocol::Countdown m_countdown;
    // sync objects
    QMutex m_mutexCountdown;
    Status status;
    int alive_count;
    int swap_pile;
    int add_round;
    RoomState _m_roomState;

private:
    std::shared_ptr<CorrectionTraceStore> m_correctionTraces;
    // area owner -> {occupier, reason}; written only by updateEquipAreaOccupancy.
    QMap<QString, QPair<QString, QString>> m_equipAreaOccupancy;
    ClientLiveSession *m_liveSession;
    bool m_isGameOver;
    bool m_isDisconnected;
    ClientPlayer *m_original_self;
    QHash<QSanProtocol::CommandType, Callback> m_interactions;
    QHash<QSanProtocol::CommandType, Callback> m_callbacks;
    QList<const ClientPlayer *> m_players;
    QStringList ban_packages;
    Recorder *recorder;
    Replayer *replayer;
    QTextDocument *lines_doc, *prompt_doc;
    int pile_num = 0;
    ClientCardMemory::Deck m_drawPileMemory;
    QString skill_to_invoke;
    QString skill_to_invoke_data;
    QList<int> available_cards;
    QList<int> m_amazingGraceCards;
    QList<int> m_amazingGraceDisabledCards;
    QList<int> m_amazingGraceTakenCards;
    QStringList m_filledGenerals;
    CustomInteractionRegistry m_customInteractionRegistry;
    QSet<QString> m_anytimeSkillPending;

    QMap<int, const Player*> owner_map;
    QMap<int, Player::Place> place_map;

    quint64 m_dispatchingRequestId = 0;
    lua_State *m_client_lua;
    ClientCore *m_interactionCore;
    DesktopInteractionView *m_desktopInteractionView;
    ClientGameState m_pendingStateSyncState;
    bool m_stateSyncActive = false;
    QString m_stateSyncId;
    QSanProtocol::RewindStatusPayload m_managedRewindStatus;
    QSanProtocol::RewindStatusPayload m_stagedManagedRewindStatus;
    bool m_hasManagedRewindStatus = false;
    bool m_hasStagedManagedRewindStatus = false;
    bool m_managedRewindPending = false;
    bool m_managedRewindGameStarted = false;
    bool m_managedRewindSnapshotActive = false;
    bool m_hasManagedTimelineIdentity = false;
    bool m_hasCommittedManagedSnapshot = false;
    quint64 m_managedRewindSequence = 0;
    quint64 m_managedCommittedSnapshotSerial = 0;
    quint64 m_managedPendingSnapshotSerial = 0;
    QString m_managedRewindPendingSequence;
    QString m_managedRewindPendingOperation;
    QString m_managedRewindLastAckSequence = QStringLiteral("0");
    QString m_managedTimelineRootId;
    QString m_managedTimelineWorldId;
    QString m_managedTimelineGeneration;
    QString m_managedCommittedRootId;
    QString m_managedCommittedWorldId;
    QString m_managedCommittedGeneration;
    QString m_managedSnapshotRootId;
    QString m_managedSnapshotWorldId;
    QString m_managedSnapshotGeneration;
    QTimer *m_managedRewindTimer = nullptr;
    int m_lastReplayPairIndex = -1;
    qint64 m_lastReplayElapsedMs = 0;

    void beginInteraction(InteractionRequest request);
    bool dispatchProtocolMessage(const QSanProtocol::ProtocolMessage &message,
                                 bool replayInput);
    void failProtocol(const QString &detail);
    InteractionRequest makeInteractionRequest(InteractionType type,
        InteractionPayload payload, bool cancelable = false) const;
    void cancelInteraction(InteractionType type, InteractionCancelReason reason);
    void syncInteractionState();
    void requestManagedRewindStatus(const QString &operation);
    void resetManagedRewindState();
    void acceptManagedRewindStatus(const QSanProtocol::RewindStatusPayload &status);
    void managedRewindTimeout();

    void updatePileNum();
    // The request builder has already written prompt_doc.
    QString setPromptList(const QStringList &text);
    // Only builds strings, never touches prompt_doc: migrated interactions are presented
    // by DesktopInteractionView, so the request builder must not write UI documents at
    // this stage.
    QString formatPromptList(const QStringList &text);
    QString _processCardPattern(const QString &pattern);
    void commandFormatWarning(const QString &str, const QRegularExpression &rx, const char *command);

    bool _loseSingleCard(int card_id, CardsMoveStruct move);
    bool _getSingleCard(int card_id, CardsMoveStruct move);

public slots:
    void processReplayMessage(const QSanProtocol::ProtocolMessage &message);

private slots:
    void processReplayEvent(const QSanProtocol::ProtocolMessage &message,
                            int pairIndex, qint64 elapsedMs);
    void captureReplayStateAtBoundary(quint64 requestId);
    void processLiveProtocolMessage(const QSanProtocol::ProtocolMessage &message);
    bool processServerRequest(const QSanProtocol::ProtocolMessage &message);
    void notifyRoleChange(const QString &new_role);
    void onPlayerChooseSuit();
    void onPlayerChooseKingdom();
    void alertFocus();
    void onPlayerChooseRole3v3();

public slots:
    // Test hook: RoomScene calls this to auto-select the starting player.
    void onPlayerChooseOrder();

signals:
    void gamePresentationStateChanged();
    void managedTimelineSnapshotStarting();
    void replayStateCaptureReady(quint64 requestId,
                                 const QJsonObject &clientCore,
                                 int lastAppliedPairIndex,
                                 qint64 elapsedMs);
    void version_checked(const QString &version_number, const QString &mod_name, int card_num);
    void server_connected();
    void error_message(const QString &msg);
    // Transport-layer observation points: socket actually connected / each server request
    // arriving / each client reply sent. Automated tests use these three signals to
    // distinguish "cannot connect", "connected but no request" and "request but no reply"
    // without parsing log text. With nobody connected the cost equals one empty emit.
    void socket_connected();
    void socket_disconnected();
    void server_request(int commandType);
    void server_reply(int commandType);
    void player_added(ClientPlayer *new_player);
    void player_removed(const QString &player_name);
    void boss_level_changed();
    void managedRewindStateChanged();
    void equipAreaOccupancyChanged();
    void add_equip_area(const QString &area);
    void card_description_updated(const QString &player_name, const QString &card_name);
    // choice signal
    void generals_got(const QStringList &generals);
    void hegemony_generals_got(const QStringList &candidates, const QStringList &pairs);
    void kingdoms_got(const QStringList &kingdoms);
    void suits_got(const QStringList &suits);
    void options_got(const QString &skillName, const QStringList &options, const QString &except_options, const QString &tip);
    void cards_got(const ClientPlayer *player, const QString &flags, const QString &reason, bool handcard_visible,
        Card::HandlingMethod method, QList<int> disabled_ids, bool can_cancel);
    void roles_got(const QString &scheme, const QStringList &roles);
    void directions_got();
    void orders_got(QSanProtocol::Game3v3ChooseOrderCommand reason);
    void trigger_order_got(const QVariantList &options, bool optional);

    void seats_arranged(const QList<const ClientPlayer *> &seats);
    void hp_changed(const QString &who, int delta, int nature, int losthj);
    void maxhp_changed(const QString &who, int delta);
    void status_changed(Client::Status oldStatus, Client::Status newStatus);
    void avatars_hiden();
    void update_areas(const QString &who);
    void update_handcards(const QString &who);
    void pile_reset();
    //void round_add();
    void player_killed(const QString &who);
    void player_revived(const QString &who);
    void card_shown(const QString &player_name, QList<int> card_ids);
    void virtual_card_shown(const QString &player_name, const QString &card_name,
        const QString &suit, int number, const QString &skill_name, const QList<int> &subcard_ids,
        const QString &target_name);
    void log_received(const QStringList &log_str);
    void guanxing(const QList<int> &card_ids, int single_side);
    void mirror_guanxing_start(const QString &who, bool up_only, const QList<int> &cards);
    void mirror_guanxing_move(int from, int to);
    void mirror_guanxing_finish();
    void gongxin(const QList<int> &card_ids, bool enable_heart, QList<int> enabled_ids);
    void guhuoBox(const QString &phase, const QString &yuji, const QString &declared, int realId);
    void focus_moved(const QStringList &focus, QSanProtocol::Countdown countdown, int command);
    void emotion_set(const QString &target, const QString &emotion);
    void change_table_bg(const QString &tableBg);
    // A room changed a theme slot, color or file for this game (Room::setUiElement).
    void ui_theme_changed(const QString &kind, const QString &id);
    // Room::addQmlElement and friends: {op, id, qml, anchor, data, scope}.
    void qml_element_received(const QVariantMap &payload);
    // A mark bound by Engine::addQmlMark changed; value 0 removes it.
    void qml_mark_changed(const QString &player, const QString &mark, int value);
    void skill_invoked(const QString &who, const QString &skill_name);
    void skill_acquired(const ClientPlayer *player, const QString &skill_name);
    void animated(int name, const QStringList &args);
    void player_speak(const QString &who, const QString &text);
    void line_spoken(const QString &line);
    void card_used();
    void pile_num_changed(int draw_count);

    void game_started();
    void characterGrowthProgressChanged(const QStringList &directions);
    void game_over();
    void standoff();
    void event_received(const QVariant &);

    void move_cards_lost(int moveId, QList<CardsMoveStruct> moves);
    void move_cards_got(int moveId, QList<CardsMoveStruct> moves);

    void skill_attached(const ClientPlayer *player, const QString &skill_name);
    void skill_detached(const ClientPlayer *player, const QString &skill_name);
    void skill_preshow_changed(const ClientPlayer *player, const QVariantMap &changed_states);
    void skill_instances_reset();
    void skill_instance_amount_changed(const ClientPlayer *player, const QString &skill_name,
                                       int instance_id);
    void skill_instance_correct_state_changed(const ClientPlayer *player, const QString &skill_name,
                                              int instance_id, const QString &key);
    void skill_instance_state_changed(const ClientPlayer *player, const QString &skill_name,
                                      int instance_id, const QString &key);
    void do_filter();

    void nullification_asked(bool asked);
    void surrender_enabled(bool enabled);

    void ag_filled(const QList<int> &card_ids, const QList<int> &disabled_ids);
    void ag_taken(ClientPlayer *taker, int card_id, bool move_cards);
    void ag_cleared();

    void generals_filled(const QStringList &general_names);
    void general_taken(const QString &who, const QString &name, const QString &rule);
    void general_asked();
    void arrange_started(const QString &to_arrange);
    void general_recovered(int index, const QString &name);
    void general_revealed(bool self, const QString &general);

    void role_state_changed(const QString &state_str);
    void generals_viewed(const QString &reason, const QStringList &names);
    void card_tip();
    void switch_control_context(const QString &target_name);

    void assign_asked();
    void start_in_xs();

    void skill_updated(const QString &skill_name);
    void anytime_skill_done(const QString &skill_name);
    void qml_interact(const QString &qmlPath, const QVariantMap &params);
};

extern Client *ClientInstance;

#endif
