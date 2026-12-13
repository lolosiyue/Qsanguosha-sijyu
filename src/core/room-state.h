#ifndef _ROOM_STATE_H
#define _ROOM_STATE_H

//#include "player.h"
#include "structs.h"
#include <QThread>
#include <functional>
//#include "wrapped-card.h"

class Player;
class WrappedCard;

// RoomState is a singleton that stores virtual generals, cards (versus factory loaded
// generals, cards in the Engine). Each room or roomscene should have one and only one
// associated RoomState.

class RoomState
{
    friend class RoomManagedState;
public:
    inline RoomState(bool isClient, std::function<void()> identityChanged = {})
        : m_isClient(isClient), m_ownerThread(QThread::currentThread()),
          m_identityChanged(std::move(identityChanged))
    {
    }
    ~RoomState();
    inline bool isClient() const
    {
        return m_isClient;
    }
    Card *getCard(int cardId) const;
    bool isProjectableCard(const Card *card) const;
    inline void setCurrentPlayer(Player *player)
    {
        m_currentPlayer = player;
    }
    inline QString getCurrentCardUsePattern() const
    {
        return m_currentCardUsePattern;
    }
    inline void setCurrentCardUsePattern(const QString &newPattern)
    {
        m_currentCardUsePattern = newPattern;
    }
    inline void setMFlags(const QString &id, const QString &flag)
    {
		if(flag.isEmpty()) return;
		if(flag == ".") m_flags[id].clear();
        if(flag.startsWith("-")){
			QString copy = flag.mid(1);
			m_flags[id].removeAll(copy);
		}else
			m_flags[id] << flag;
    }
    inline bool hasMFlags(const QString &id, const QString &flag) const
    {
        return m_flags[id].contains(flag);
    }
    inline Player *getCurrentPlayer() const
    {
        return m_currentPlayer;
    }
    inline CardUseStruct::CardUseReason getCurrentCardUseReason() const
    {
        return m_currentCardUseReason;
    }
    inline void setCurrentCardUseReason(CardUseStruct::CardUseReason reason)
    {
        m_currentCardUseReason = reason;
    }
    // The saver being asked for a peach and the dying player it would save. Room-local
    // ask state like the pattern above: changing it does not touch gameplay state.
    inline void setDyingSave(const QString &saver, const QString &dying)
    {
        m_dyingSaver = saver;
        m_dyingSaveTarget = dying;
    }
    inline QString getDyingSaver() const
    {
        return m_dyingSaver;
    }
    inline QString getDyingSaveTarget() const
    {
        return m_dyingSaveTarget;
    }

    // Update a card in the room.
    // @param cardId
    //        Id of card to be updated.
    // @param newCard
    //        Card to be updated in the room.
    // @return
    void resetCard(int cardId) const;
    // Reset all cards, generals' states of the room instance
    void reset();
    void clear();

protected:
    QHash<int, WrappedCard *> m_cards;
    // A hint only. Revalidate the current wrapper/face before following a history pointer.
    mutable QHash<const Card *, int> m_projectableCardIds;
    bool m_isClient;
    QThread *m_ownerThread;
    std::function<void()> m_identityChanged;
    Player *m_currentPlayer = nullptr;
    QString m_currentCardUsePattern;
    CardUseStruct::CardUseReason m_currentCardUseReason = CardUseStruct::CARD_USE_REASON_UNKNOWN;
    QString m_dyingSaver;
    QString m_dyingSaveTarget;
    QHash<QString, QStringList> m_flags;
};

#endif
