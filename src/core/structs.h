#ifndef _STRUCTS_H
#define _STRUCTS_H

class Card;
struct CardUseStruct;

#include "skill-instance-types.h"
#include "serverplayer.h"

#include <functional>
#include <QSharedPointer>

// Selection result; the caller decides how to move the selected and remaining cards.
struct AskForMoveCardsStruct {
    QList<int> top;
    QList<int> bottom;
};

struct GameModeStruct {
    GameModeStruct();
    GameModeStruct(const QString &mode_id, const QString &display_name = QString(),
                   int player_count = -1, const QString &roles = QString());

    QString mode_id;
    QString display_name;
    int player_count;
    QString roles;
    QString reward_policy;
    QString win_policy;
    bool is_scenario;
    bool is_mini_scene;
    bool shuffle_seats;
    bool lord_welfare;

    bool isValid() const;
    bool operator==(const GameModeStruct &other) const;
    bool operator!=(const GameModeStruct &other) const;
    QString toString() const;
    
    void setShuffleSeats(bool shuffle) { shuffle_seats = shuffle; }
};

struct SkillAmountChangeStruct {
    SkillAmountChangeStruct();

    ServerPlayer *source;
    SkillInstanceRef skillRef;
    int oldAmount;
    int newAmount;
    QString reason;
    bool canceled;
    bool resetToBase;

    QVariant toVariant() const;
};
Q_DECLARE_METATYPE(SkillAmountChangeStruct)

struct DamageStruct {
    enum Nature
    {
        Normal, // normal slash, duel and most damage caused by skill
        Fire,  // fire slash, fire attack and few damage skill (Yeyan, etc)
        Thunder, // lightning, thunder slash, and few damage skill (Leiji, etc)
        Ice, //ice slash
        God, //for godlailailai
        Poison  //for diy
    };

    DamageStruct();
    DamageStruct(const Card*card, ServerPlayer*from, ServerPlayer*to, int damage = 1, Nature nature = Normal);
    DamageStruct(const QString&reason, ServerPlayer*from, ServerPlayer*to, int damage = 1, Nature nature = Normal);
    DamageStruct(const DamageStruct &other);
    DamageStruct(DamageStruct &&other) noexcept;
    DamageStruct &operator=(const DamageStruct &other);
    DamageStruct &operator=(DamageStruct &&other) noexcept;
    ~DamageStruct();

    ServerPlayer*from;
    ServerPlayer*to;
    const Card*card;
    int damage;
    int actualDamage = 0; // Committed HP and armor loss from DamageDone.
    Nature nature;
    bool chain;
    bool transfer;
    bool by_user;
    QString reason;
    QString transfer_reason;
    bool prevented;
    QStringList tips;
    bool ignore_hujia;

    QString getReason() const;
};

struct HpLostStruct {
    HpLostStruct();
    HpLostStruct(ServerPlayer*to, int lose = 1, const QString&reason = "", ServerPlayer*from = nullptr, bool ignore_hujia = true);

    ServerPlayer*from;
    ServerPlayer*to;
    QString reason;
    int lose;
    bool ignore_hujia;
};

struct CardEffectStruct {
    CardEffectStruct();
    CardEffectStruct(const CardEffectStruct &other);
    CardEffectStruct(CardEffectStruct &&other) noexcept;
    CardEffectStruct &operator=(const CardEffectStruct &other);
    CardEffectStruct &operator=(CardEffectStruct &&other) noexcept;
    ~CardEffectStruct();

    const Card*card;
	
    const Card*offset_card;// Card that offsets the incoming effect.
    int offset_num;// Number of cards required for the offset.

    ServerPlayer*from;
    ServerPlayer*to;

    bool multiple; // helper to judge whether the card has multiple targets
    // does not make sense if the card inherits SkillCard
    bool nullified;
    bool no_respond;
    bool no_offset;
    int extra_effect;
    int skillExecutionID;
    bool isAcceptedSkillEffectCard() const { return m_acceptedSkillEffectCard; }
    void setSkillUseContext(const CardUseStruct &use);
    PhysicalEquipSource physicalEquipSource;
private:
    bool m_acceptedSkillEffectCard = false;
};

struct SlashEffectStruct {
    SlashEffectStruct();
    SlashEffectStruct(const SlashEffectStruct &other);
    SlashEffectStruct(SlashEffectStruct &&other) noexcept;
    SlashEffectStruct &operator=(const SlashEffectStruct &other);
    SlashEffectStruct &operator=(SlashEffectStruct &&other) noexcept;
    ~SlashEffectStruct();

    int jink_num;

    const Card*slash;
    const Card*jink;

    ServerPlayer*from;
    ServerPlayer*to;

    int drank;

    DamageStruct::Nature nature;

    bool multiple;
    bool nullified;
    bool no_respond;
    bool no_offset;
};

struct TargetModRevealState {
    // Exact leaf/root pairs admitted before payment. Later hooks may remove a
    // source, but cannot substitute a newly acquired same-named instance.
    QList<SkillInstanceRef> sources;
    QList<SkillInstanceRef> roots;
    QString owner;
    // Each entry is a legal original selection with only these concealed
    // contributors. An empty entry means no general needs to be revealed.
    QList<QList<SkillInstanceRef>> options;
    QString historyKey;
    // Identity of this use, including uses excluded from the legacy player counter.
    qint64 useHistoryEventId = 0;
};

struct CardUseStruct {
    friend class RoomManagedState;
    enum CardUseReason
    {
        CARD_USE_REASON_UNKNOWN = 0x00,
        CARD_USE_REASON_PLAY = 0x01,
        CARD_USE_REASON_RESPONSE = 0x02,
        CARD_USE_REASON_RESPONSE_USE = 0x12
    };

    CardUseStruct();
    CardUseStruct(const Card*card, ServerPlayer*from, QList<ServerPlayer*> to, bool isOwnerUse = true,
                  const Card*whocard = nullptr, ServerPlayer*who = nullptr);
    CardUseStruct(const Card*card, ServerPlayer*from, ServerPlayer*target = nullptr, bool isOwnerUse = true,
                  const Card*whocard = nullptr, ServerPlayer*who = nullptr);
    CardUseStruct(const CardUseStruct &other);
    CardUseStruct(CardUseStruct &&other) noexcept;
    CardUseStruct &operator=(const CardUseStruct &other);
    CardUseStruct &operator=(CardUseStruct &&other) noexcept;
    ~CardUseStruct();
    bool isValid(const QString&pattern) const;
    void parse(const QString&str, Room*room);
    bool tryParse(const QVariant&usage, Room*room);
    void clientReply();
    void changeCard(Card*newcard);
    void setOwnedCard(Card *ownedCard);
    bool isAcceptedSkillEffectCard() const { return m_acceptedSkillEffectCard; }

    const Card*card;
    ServerPlayer*from;
    QList<ServerPlayer*> to;
    bool m_isOwnerUse;
    bool m_addHistory;
    bool m_isHandcard;
    bool m_validateTargets;
    QStringList nullified_list;
    const Card*whocard;
    ServerPlayer*who;
    QStringList no_respond_list;
    QStringList no_offset_list;
    int extra_use;
    bool bypass_cost;
    bool skipSkillEffect;
    // Set before dispatch, so a throwing CardFinished hook is never repeated.
    bool cardFinished = false;
    TargetModRevealState targetModReveal;
    bool hasSkillActivationRequest;
    SkillInstanceRef sourceRef;
    PhysicalEquipSource physicalEquipSource;
    SkillInstanceRef activationRef;
    int skillExecutionID;

private:
    friend class Room;
    friend class CardUseService;
    // Server continuation identity is copied internally but never parsed from a request.
    bool m_acceptedSkillEffectCard = false;
    void replaceCard(const Card *newCard, Card *ownedCard = nullptr);

    // CardUseStruct owns only a transient Card; use a manager-aware deleter.
    class OwnedCardPtr final {
    public:
        OwnedCardPtr() = default;
        OwnedCardPtr(const OwnedCardPtr &) = default;
        OwnedCardPtr(OwnedCardPtr &&) noexcept = default;
        OwnedCardPtr &operator=(const OwnedCardPtr &) = default;
        OwnedCardPtr &operator=(OwnedCardPtr &&) noexcept = default;
        ~OwnedCardPtr() = default;

        void reset(Card *card);
        void clear() { m_ptr.clear(); }
        bool isNull() const { return m_ptr.isNull(); }
        Card *data() const { return m_ptr.data(); }

    private:
        QSharedPointer<Card> m_ptr;
    };

    OwnedCardPtr m_ownedCard;
};

class CardMoveReason {
public:
    CardMoveReason(const CardMoveReason &other);
    CardMoveReason(CardMoveReason &&other) noexcept;
    CardMoveReason &operator=(const CardMoveReason &other);
    CardMoveReason &operator=(CardMoveReason &&other) noexcept;
    ~CardMoveReason();
    int m_reason;
    QString m_playerId; // the cause (not the source) of the movement, such as "lusu" when "dimeng", or "zhanghe" when "qiaobian"
    QString m_targetId; // To keep this structure lightweight, currently this is only used for UI purpose.
    // It will be set to empty if multiple targets are involved. NEVER use it for trigger condition
    // judgement!!! It will not accurately reflect the real reason.
    QString m_skillName; // skill that triggers movement of the cards, such as "longdang", "dimeng"
    QString m_eventName; // additional arg such as "lebusishu" on top of "S_REASON_JUDGE"
    QVariant m_extraData; // additional data and will not be parsed to clients
    CardUseStruct m_useStruct;

    inline CardMoveReason()
    {
        m_reason = S_REASON_UNKNOWN;
    }

    inline CardMoveReason(int moveReason, QString playerId)
    {
        m_reason = moveReason;
        m_playerId = playerId;
    }

    inline CardMoveReason(int moveReason, QString playerId, QString skillName, QString eventName)
    {
        m_reason = moveReason;
        m_playerId = playerId;
        m_skillName = skillName;
        m_eventName = eventName;
    }

    inline CardMoveReason(int moveReason, QString playerId, QString targetId, QString skillName, QString eventName)
    {
        m_reason = moveReason;
        m_playerId = playerId;
        m_targetId = targetId;
        m_skillName = skillName;
        m_eventName = eventName;
    }

    bool tryParse(const QVariant&);
    QVariant toVariant() const;

    inline bool operator == (const CardMoveReason&other) const
    {
        return m_reason == other.m_reason
           && m_playerId == other.m_playerId
			&& m_targetId == other.m_targetId
           && m_skillName == other.m_skillName
           && m_eventName == other.m_eventName;
    }

    inline bool operator < (const CardMoveReason&other) const
    {
        // Compare fields lexicographically to satisfy the strict weak ordering required by ordered containers.
        if (m_reason != other.m_reason)
            return m_reason < other.m_reason;
        if (m_playerId != other.m_playerId)
            return m_playerId < other.m_playerId;
        if (m_targetId != other.m_targetId)
            return m_targetId < other.m_targetId;
        if (m_skillName != other.m_skillName)
            return m_skillName < other.m_skillName;
        return m_eventName < other.m_eventName;
    }

    static const int S_REASON_UNKNOWN = 0x00;
    static const int S_REASON_USE = 0x01;
    static const int S_REASON_RESPONSE = 0x02;
    static const int S_REASON_DISCARD = 0x03;
    static const int S_REASON_RECAST = 0x04;          // ironchain etc.
    static const int S_REASON_PINDIAN = 0x05;
    static const int S_REASON_DRAW = 0x06;
    static const int S_REASON_GOTCARD = 0x07;
    static const int S_REASON_SHOW = 0x08;
    static const int S_REASON_TRANSFER = 0x09;
    static const int S_REASON_PUT = 0x0A;

    //subcategory of use
    static const int S_REASON_LETUSE = 0x11;           // use a card when self is not current

    //subcategory of response
    static const int S_REASON_RETRIAL = 0x12;

    //subcategory of discard
    static const int S_REASON_RULEDISCARD = 0x13;       //  discard at one's Player::Discard for gamerule
    static const int S_REASON_THROW = 0x23;             /*  gamerule(dying or punish)
                                                            as the cost of some skills  */
    static const int S_REASON_DISMANTLE = 0x33;         //  one throw card of another

    //subcategory of gotcard
    static const int S_REASON_GIVE = 0x17;              // from one hand to another hand
    static const int S_REASON_EXTRACTION = 0x27;        // from another's place to one's hand
    static const int S_REASON_GOTBACK = 0x37;           // from placetable to hand
    static const int S_REASON_RECYCLE = 0x47;           // from discardpile to hand
    static const int S_REASON_ROB = 0x57;               // got a definite card from other's hand
    static const int S_REASON_PREVIEWGIVE = 0x67;       // give cards after previewing, i.e. Yiji& Miji
    static const int S_REASON_EXCLUSIVE = 0x68;         // get exclusive cards

    //subcategory of show
    static const int S_REASON_TURNOVER = 0x18;          // show n cards from drawpile
    static const int S_REASON_JUDGE = 0x28;             // show a card from drawpile for judge
    static const int S_REASON_PREVIEW = 0x38;           // Not done yet, plan for view some cards for self only(guanxing yiji miji)
    static const int S_REASON_DEMONSTRATE = 0x48;       // show a card which copy one to move to table

    //subcategory of transfer
    static const int S_REASON_SWAP = 0x19;              // exchange card for two players
    static const int S_REASON_OVERRIDE = 0x29;          // exchange cards from cards in game
    static const int S_REASON_EXCHANGE_FROM_PILE = 0x39;// exchange cards from cards moved out of game (for qixing only)

    //subcategory of put
    static const int S_REASON_NATURAL_ENTER = 0x1A;     //  a card with no-owner move into discardpile
    //  e.g. delayed trick enters discardpile
    static const int S_REASON_REMOVE_FROM_PILE = 0x2A;  //  cards moved out of game go back into discardpile
    static const int S_REASON_JUDGEDONE = 0x3A;         //  judge card move into discardpile
    static const int S_REASON_CHANGE_EQUIP = 0x4A;      //  replace existed equip
    static const int S_REASON_SHUFFLE = 0x5A;           //  shuffle cards into drawpile
    static const int S_REASON_PUT_END = 0x6A;           //  move cards to end of drawpile

    //  Also used as a move reason in its own right (the Judge phase, yanxiao,
    //  breakCard, zuolian, xiangsicunwei): masking it leaves 0x0F, outside the
    //  0x00-0x0A basic range, so none of the "on discard" / "on use" skill
    //  triggers fire for such a move. Both isKnownCardMoveReason() whitelists
    //  accept it for that reason.
    static const int S_MASK_BASIC_REASON = 0x0F;
};

struct EquipmentMoveSource {
    QString holder;
    QString equipment;
    QString beneficiary;
    bool effective = false;
};

struct CardsMoveOneTimeStruct {
    CardsMoveOneTimeStruct() = default;
    CardsMoveOneTimeStruct(const CardsMoveOneTimeStruct &other);
    CardsMoveOneTimeStruct(CardsMoveOneTimeStruct &&other) noexcept;
    CardsMoveOneTimeStruct &operator=(const CardsMoveOneTimeStruct &other);
    CardsMoveOneTimeStruct &operator=(CardsMoveOneTimeStruct &&other) noexcept;
    ~CardsMoveOneTimeStruct();

    QList<int> card_ids;
    QList<Player::Place> from_places;
    Player::Place to_place;
    CardMoveReason reason;
    Player*from,*to;
    QStringList from_pile_names;
    QString to_pile_name;

    // Two-stage exchanges retain their original endpoints while cards are on the table.
    Player *origin_from = nullptr;
    Player *origin_to = nullptr;
    QList<Player::Place> origin_from_places;
    Player::Place origin_to_place = Player::PlaceUnknown;

    QList<bool> open; // helper to prevent sending card_id to unrelevant clients
    bool is_last_handcard;
    QStringList last_hand_suits;
    QList<int> shown_ids;
    QList<int> broken_ids;

    // Native pre-removal equipment identity; independent of optional history recording.
    EquipmentMoveSource equipmentSourceBefore(int cardId) const
    { return m_equipmentSourcesBefore.value(cardId); }

private:
    friend class CardMovementService;
    QMap<int, EquipmentMoveSource> m_equipmentSourcesBefore;

public:
    inline void removeCardIds(const QList<int>&to_remove)
    {
        // from_places / from_pile_names / open must be parallel to card_ids;
        // an upstream length mismatch made the old removeAt path access out of bounds (production headless Qt6Core AV).
        foreach (int id, to_remove) {
            int index = card_ids.indexOf(id);
            if (index < 0)
                continue;
            card_ids.removeAt(index);
            if (index < from_places.size())
                from_places.removeAt(index);
            if (index < origin_from_places.size())
                origin_from_places.removeAt(index);
            if (index < from_pile_names.size())
                from_pile_names.removeAt(index);
            if (index < open.size())
                open.removeAt(index);
        }
    }
};

struct CardsMoveStruct {
    CardsMoveStruct(const CardsMoveStruct &other);
    CardsMoveStruct(CardsMoveStruct &&other) noexcept;
    CardsMoveStruct &operator=(const CardsMoveStruct &other);
    CardsMoveStruct &operator=(CardsMoveStruct &&other) noexcept;
    ~CardsMoveStruct();

    inline CardsMoveStruct()
    {
        from_place = Player::PlaceUnknown;
        to_place = Player::PlaceUnknown;
        from = nullptr;
        to = nullptr;
        is_last_handcard = false;
        //last_hand_suits = QStringList();
    }

    inline CardsMoveStruct(const QList<int>&ids, Player*from, Player*to, Player::Place from_place,
        Player::Place to_place, CardMoveReason reason)
    {
        this->card_ids = ids;
        this->from_place = from_place;
        this->to_place = to_place;
        this->from = from;
        this->to = to;
        this->reason = reason;
        this->is_last_handcard = false;
        //this->last_hand_suits = QStringList();
        if (from) this->from_player_name = from->objectName();
        if (to) this->to_player_name = to->objectName();
    }

    inline CardsMoveStruct(const QList<int>&ids, Player*to, Player::Place to_place, CardMoveReason reason)
    {
        this->card_ids = ids;
        this->from_place = Player::PlaceUnknown;
        this->to_place = to_place;
        this->from = nullptr;
        this->to = to;
        this->reason = reason;
        this->is_last_handcard = false;
        //this->last_hand_suits = QStringList();
        if (to) this->to_player_name = to->objectName();
    }

    inline CardsMoveStruct(int id, Player*from, Player*to, Player::Place from_place,
        Player::Place to_place, CardMoveReason reason)
    {
        this->card_ids << id;
        this->from_place = from_place;
        this->to_place = to_place;
        this->from = from;
        this->to = to;
        this->reason = reason;
        this->is_last_handcard = false;
        //this->last_hand_suits = QStringList();
        if (from) this->from_player_name = from->objectName();
        if (to) this->to_player_name = to->objectName();
    }

    inline CardsMoveStruct(int id, Player*to, Player::Place to_place, CardMoveReason reason)
    {
        this->card_ids << id;
        this->from_place = Player::PlaceUnknown;
        this->to_place = to_place;
        this->from = nullptr;
        this->to = to;
        this->reason = reason;
        this->is_last_handcard = false;
        //this->last_hand_suits = QStringList();
        if (to) this->to_player_name = to->objectName();
    }

    inline bool operator == (const CardsMoveStruct&other) const
    {
        return from == other.from&& from_place == other.from_place
			&& to == other.to&& reason == other.reason
			&& from_pile_name == other.from_pile_name;
    }

    inline bool operator < (const CardsMoveStruct&other) const
    {
        // std::less provides the total pointer ordering required by ordered containers.
        const std::less<Player *> playerLess;
        if (from != other.from)
            return playerLess(from, other.from);
        if (from_place != other.from_place)
            return from_place < other.from_place;
        if (to != other.to)
            return playerLess(to, other.to);
        if (!(reason == other.reason))
            return reason < other.reason;
        return from_pile_name < other.from_pile_name;
    }

    QList<int> card_ids;
    Player::Place to_place;
    Player::Place from_place;
    QString from_player_name;
    QString to_player_name;
    QString from_pile_name;
    QString to_pile_name;
    Player*from;
    Player*to;
    CardMoveReason reason;
    bool open = false; // helper to prevent sending card_id to unrelevant clients
    bool is_last_handcard;
    bool tryParse(const QVariant&arg);
    QVariant toVariant() const;
    QStringList last_hand_suits;
    inline bool isRelevant(const Player *player) const
    {
		return to_place == Player::PlaceEquip || from_place == Player::PlaceEquip
		|| to_place == Player::PlaceDelayedTrick || from_place == Player::PlaceDelayedTrick
		|| to_place == Player::DiscardPile || from_place == Player::DiscardPile
		// any card from/to discard pile should be visible
		//|| to_place == Player::PlaceTable || from_place == Player::PlaceTable
		// only cards moved to hand/special can be invisible
		|| (to_place == Player::PlaceSpecial&& to->pileOpen(to_pile_name, player->objectName()))
		|| (from_place == Player::PlaceSpecial&& from->pileOpen(from_pile_name, player->objectName()))
		|| (reason.m_eventName=="yiji_give"&&reason.m_playerId==player->objectName())
		// any card from/to place table should be visible
		|| (to_place == Player::PlaceHand&& player->canSeeHandcard(to))
		|| (from_place == Player::PlaceHand&& player->canSeeHandcard(from));
		// pile open to specific players
	}
};

struct DyingStruct {
    DyingStruct();

    ServerPlayer*who; // who is ask for help
    DamageStruct*damage; // if it is nullptr that means the dying is caused by losing hp
    HpLostStruct*hplost;
};

struct DeathStruct {
    DeathStruct();

    ServerPlayer*who; // who is dead
    DamageStruct*damage; // if it is nullptr that means the dying is caused by losing hp
    HpLostStruct*hplost;
};

struct RecoverStruct {
    RecoverStruct(ServerPlayer*who = nullptr, const Card*card = nullptr, int recover = 1, const QString&reason = "");
    RecoverStruct(const QString&reason, ServerPlayer*who = nullptr, int recover = 1);
    RecoverStruct(const RecoverStruct &other);
    RecoverStruct(RecoverStruct &&other) noexcept;
    RecoverStruct &operator=(const RecoverStruct &other);
    RecoverStruct &operator=(RecoverStruct &&other) noexcept;
    ~RecoverStruct();

    int recover;
    int actualRecover = 0; // Committed HP increase, available at HpRecover.
    ServerPlayer*who;
    const Card*card;
    QString reason;
};

struct MaxHpStruct {
    MaxHpStruct();
    MaxHpStruct(ServerPlayer*who, int change, const QString&reason = "");

    ServerPlayer*who;
    int change;
    QString reason;
};

struct PindianStruct {
    PindianStruct();
    bool isSuccess() const;

    ServerPlayer*from;
    ServerPlayer*to;
    const Card*from_card;
    const Card*to_card;
    int from_number;
    int to_number;
    QString reason;
    bool success;

    QList<int> numbers;
    QList<const Card*> cards;
    QList<ServerPlayer*> players;
    ServerPlayer*success_player;
};

struct JudgeStruct {
    JudgeStruct();
    bool isGood() const;
    bool isBad() const;
    bool isEffected() const;
    void updateResult();

    bool isGood(const Card*card) const; // For AI

    ServerPlayer*who;
    const Card*card;
    QString pattern;
    bool good;
    QString reason;
    bool time_consuming;
    bool negative;
    bool play_animation;
    bool throw_card;// Whether to put the judgement card into the discard pile.
    ServerPlayer*retrial_by_response; // record whether the current judge card is provided by a response retrial

private:
    enum TrialResult
    {
        TRIAL_RESULT_UNKNOWN,
        TRIAL_RESULT_GOOD,
        TRIAL_RESULT_BAD
    } _m_result;
};

struct PhaseChangeStruct {
    PhaseChangeStruct();
    Player::Phase from;
    Player::Phase to;
};

struct PhaseStruct {
    inline PhaseStruct()
    {
        phase = Player::PhaseNone;
        skipped = 0;
    }

    Player::Phase phase;
    int skipped; // 0 - not skipped; 1 - skipped by effect; -1 - skipped by cost
};

struct CardResponseStruct {
    CardResponseStruct();
    CardResponseStruct(const Card*card, bool isUse);
    CardResponseStruct(const Card*card, ServerPlayer*who, bool isUse = false);

    CardResponseStruct(const CardResponseStruct &other);
    CardResponseStruct(CardResponseStruct &&other) noexcept;
    CardResponseStruct &operator=(const CardResponseStruct &other);
    CardResponseStruct &operator=(CardResponseStruct &&other) noexcept;
    ~CardResponseStruct();

    void changeCard(Card*newcard);

    const Card*m_card;
    ServerPlayer*m_who;
    bool m_isUse;
    bool m_isHandcard;
    bool m_isRetrial;
    const Card*m_toCard;
    SkillInstanceRef sourceRef;
    PhysicalEquipSource physicalEquipSource;
    SkillInstanceRef activationRef;
    int skillExecutionID;
    bool nullified;// The response is nullified.
};

struct MarkStruct {
    MarkStruct();
    ServerPlayer*who;
    QString name;
    int count;
    int gain;
};

struct DrawStruct {
    DrawStruct();
    qint64 historyEventId; // Engine-owned identity; restored after mutable draw callbacks.
    ServerPlayer*who;
    QString reason;
    int num;
    bool top;
    bool visible;
    QList<int> card_ids;
};

struct ShownCardChangedStruct {
    ShownCardChangedStruct();
    ServerPlayer *player;
    QList<int> ids;
    bool shown;
    bool moveFromHand;
};

struct BrokenEquipChangedStruct {
    BrokenEquipChangedStruct();
    ServerPlayer *player;
    QList<int> ids;
    bool broken;
    bool moveFromEquip;
};

struct YishiStruct {
    YishiStruct();
    YishiStruct(ServerPlayer *initiator, const QList<ServerPlayer *> &participants, const QString &reason);

    ServerPlayer *initiator;
    QList<ServerPlayer *> participants;
    QString reason;
    QList<int> card_counts;
    QList<int> card_ids;
    // Fixed opinions and repeated votes need not match the revealed card count.
    QList<int> opinion_counts;
    QStringList opinions;
    QString result;
    QString forced_result;
    bool started;

    bool containsParticipant(ServerPlayer *player) const;
    void removeParticipant(ServerPlayer *player);
    int getCardCount(ServerPlayer *player) const;
    void setCardCount(ServerPlayer *player, int count);
    QList<int> getCards(ServerPlayer *player) const;
    void setCards(ServerPlayer *player, const QList<int> &ids);
    QStringList getOpinions(ServerPlayer *player) const;
    QString getOpinionString(ServerPlayer *player) const;
    void setOpinions(ServerPlayer *player, const QStringList &values);
    void setOpinion(ServerPlayer *player, const QString &opinion);
    bool hasOpinion(ServerPlayer *player, const QString &opinion) const;
    bool sharesOpinion(ServerPlayer *first, ServerPlayer *second) const;
    bool allOpinionsSame() const;
    int opinionCount(const QString &opinion) const;

private:
    int participantIndex(ServerPlayer *player) const;
    int cardOffset(int participant_index) const;
    int opinionOffset(int participant_index) const;
};

struct ChoiceData {
    ChoiceData();
    QVariant toVariant() const;
    bool tryParse(const QVariant &arg);
    ServerPlayer *player;
    QString skill_name;
    QString choices;
    QString except_choices;
    QString tip;
    QString forced_answer;
    bool canceled;
};

struct PlayerNumStruct {
    PlayerNumStruct(int num = 0, const QString &toCalculate = QString(),
        MaxCardsType::MaxCardsCount type = MaxCardsType::Max, const QString &reason = QString())
        : m_type(type), m_num(num), m_toCalculate(toCalculate), m_reason(reason) {}

    MaxCardsType::MaxCardsCount m_type;
    int m_num;
    QString m_toCalculate;
    QString m_reason;
};

enum TriggerEvent {
    NonTrigger,

    GameReady,
    GameStart,
    TurnStart,
    TurnStarted,
    EventPhaseStart,
    EventPhaseProceeding,
    EventPhaseEnd,
    EventPhaseChanging,
    EventPhaseSkipping,
    EventPhaseSkipped,
    EventPlayPhaseLoop,

    DrawNCards,
    AfterDrawNCards,
    DrawInitialCards,
    AfterDrawInitialCards,

    StartHpRecover,
    PreHpRecover,
    HpRecover,
    PreHpLost,
    HpLost,
    HpChanged,
    MaxHpChange,
    MaxHpChanged,

    EventLoseSkill,
    EventAcquireSkill,
    EventSkillAmountChanging,
    EventSkillAmountChanged,

    StartJudge,
    AskForRetrial,
    AfterRetrial,
    FinishRetrial,
    FinishJudge,

    AskforPindianCard,
    PindianVerifying,
    Pindian,

    TurnOver,
    TurnedOver,
    ChainStateChange,
    ChainStateChanged,

    ConfirmDamage,    // confirm the damage's count and damage's nature
    Predamage,        // trigger the certain skill -- jueqing
    DamageForseen,    // the first event in a damage -- kuangfeng dawu
    DamageCaused,     // the moment for -- qianxi..
    DamageInflicted,  // the moment for -- tianxiang..
    PreDamageDone,    // before reducing Hp
    DamageDone,       // it's time to do the damage
    Damage,           // the moment for -- lieren..
    Damaged,          // the moment for -- yiji..
    DamageComplete,   // the moment for trigger iron chain

    EnterDying,
    Dying,
    QuitDying,
    AskForPeaches,
    AskForPeachesDone,
    Death,
    BuryVictim,
    BeforeGameOverJudge,
    GameOverJudge,
    GameOver,
    GameFinished,
    PreventPeach,
    AfterPreventPeach,

    Revive,
    Revived,

	KingdomChange,
	KingdomChanged,

    GeneralChange,
    GeneralChanged,

    PreChangeSlash,
    ChangeSlash,
    SlashEffected,// Deprecated; no longer triggered.
    SlashProceed,// Deprecated; no longer triggered.
    SlashHit,// Deprecated; no longer triggered.
    SlashMissed,// Deprecated; no longer triggered.

    JinkEffect,// Deprecated; no longer triggered.
    NullificationEffect,// Deprecated; no longer triggered.

    CardAsked,
    PreCardResponded,
    CardResponded,
    PostCardResponded,

    BeforeCardsMove, // sometimes we need to record cards before the move
    CardsMoveOneTime,

    PreCardUsed, // for AI to filter events only.
    CardUsed,
    TargetSpecifying,
    TargetConfirming,
    TargetSpecified,
    TargetConfirmed,
    CardEffect, // for AI to filter events only
    CardEffected,
    PostCardEffected,
    CardFinished,
    TrickCardCanceling,
    TrickEffect,// Deprecated; no longer triggered.
    CardOnEffect,
	CardOffset,

    ChoiceMade,

    MarkChange,
    MarkChanged,

    GainHujia,
    GainedHujia,
    LoseHujia,
    LostHujia,

    RoundStart,
    RoundEnd,

    ThrowEquipArea,
    ObtainEquipArea,
    ThrowJudgeArea,
    ObtainJudgeArea,

    Appear, // For yinni only

    SwapPile,
    SwappedPile,

    InvokeSkill,
    SkillTriggered,

    ShowCards,

    StageChange, // For hulao pass only
    FetchDrawPileCard, // For miniscenarios only
    ActionedReset, // For 3v3 only
    Debut, // For 1v1 only

    TurnBroken, // For the skill 'DanShou'. Do not use it to trigger events

    GeneralChoosing, // Before asking for general selection
    GeneralChosen,   // After general selection is completed

	EventForDiy, // For lua or diy to trigger special event

	YishiStart,
	YishiBeforeReveal,
	YishiResultDetermining,
	YishiResultConfirmed,
	YishiFinished,

	EventSkillInvalidated,
    EventSkillValidityRestored,

    EventAskForChoice,
    EventSkillWillInvoke,
    EventSkillPay,
    EventSkillTargetConfirming,
    EventSkillInvoking,
    EventSkillEffect,
    EventSkillEffectTarget,
    EventSkillEffectFinished,

    EventShimingSuccess,
    EventShimingFail,

    ShownCardChanged,
    BrokenEquipChanged,

    // Append donor events so existing Lua/event numbers remain stable.
    GeneralShown,
    GeneralHidden,
    GeneralRemoved,
    ConfirmPlayerNum,
    RemoveStateChanged,
    DFDebut,
    GeneralShowed, // Completed reveal; payload is the list of revealed slots.
    GeneralTransforming,
    GeneralTransformed,
    CommandVerifying,

    BeforeCardsMoveBatch,
    PreCardsMoveBatch,
    CardsMoveBatch,

    TargetCanceled, // Room::cancelTarget removed the target; data is the updated CardUseStruct.
    EventLosingSkill, // An instance is about to be removed; data is its SkillChangeStruct. Return true to keep it.

    NumOfEvents
};

Q_DECLARE_METATYPE(DamageStruct)
Q_DECLARE_METATYPE(PlayerNumStruct)
Q_DECLARE_METATYPE(CardEffectStruct)
Q_DECLARE_METATYPE(SlashEffectStruct)
Q_DECLARE_METATYPE(CardUseStruct)
Q_DECLARE_METATYPE(CardsMoveStruct)
Q_DECLARE_METATYPE(CardsMoveOneTimeStruct)
Q_DECLARE_METATYPE(DyingStruct)
Q_DECLARE_METATYPE(DeathStruct)
Q_DECLARE_METATYPE(RecoverStruct)
Q_DECLARE_METATYPE(PhaseChangeStruct)
Q_DECLARE_METATYPE(CardResponseStruct)
Q_DECLARE_METATYPE(ServerPlayer*)
Q_DECLARE_METATYPE(JudgeStruct*)
Q_DECLARE_METATYPE(PindianStruct*)
Q_DECLARE_METATYPE(MarkStruct)
Q_DECLARE_METATYPE(HpLostStruct)
Q_DECLARE_METATYPE(MaxHpStruct)
Q_DECLARE_METATYPE(DrawStruct)
Q_DECLARE_METATYPE(ShownCardChangedStruct)
Q_DECLARE_METATYPE(BrokenEquipChangedStruct)
Q_DECLARE_METATYPE(YishiStruct*)
Q_DECLARE_METATYPE(ChoiceData)
#endif
