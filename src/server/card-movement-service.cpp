#include "card-movement-service.h"

#include "engine.h"
#include "room.h"
#include "room-runtime.h"
#include "roomthread.h"
#include "resolution-history.h"
#include "settings.h"
#include "standard.h"

#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QDebug>
#include <QElapsedTimer>
#include <QJsonDocument>

#include <algorithm>
#include <functional>
#include <vector>
#include <utility>

using namespace QSanProtocol;

namespace {

QVariantMap drawHistoryData(Room &room, const DrawStruct &draw)
{
    QVariantMap data = room.historyCause(CardMoveReason(CardMoveReason::S_REASON_DRAW,
        draw.who ? draw.who->objectName() : QString(), draw.reason, QString()));
    data.insert("player", draw.who ? draw.who->objectName() : QString());
    data.insert("to", draw.who ? draw.who->objectName() : QString());
    data.insert("reason", draw.reason);
    data.insert("requested_count", draw.num);
    data.insert("top", draw.top);
    data.insert("visible", draw.visible);
    return data;
}

// Each batch recipient owns an inactive sibling event. Callback contexts enter
// it temporarily; the batch's single atomic move is never split into per-seat moves.
class DrawHistoryEntry
{
public:
    DrawHistoryEntry(Room &room, const DrawStruct &request)
        : room(room), draw(request), result(drawHistoryData(room, request)),
          event(room.resolutionHistory(), "draw", result, room.historyRecordingEnabled(), false)
    {
        draw.historyEventId = event.id();
        ResolutionHistoryContextGuard context(room.resolutionHistory(), event.id());
        room.resolutionHistory().appendFact(event.id(), "draw_start", result);
    }
    ~DrawHistoryEntry()
    {
        // Preserve interrupted calls, including batch seats not reached before an exception.
        if (!recorded) recordResult("aborted");
    }
    void recordResult(const QString &outcome)
    {
        if (recorded) return;
        QVariantMap fact = result;
        fact.insert("to", draw.who ? draw.who->objectName() : QString());
        fact.insert("prepared", prepared);
        if (prepared) fact.insert("modified_count", draw.num);
        QVariantList ids;
        for (int id : submitted) ids << id;
        fact.insert("submitted_card_ids", ids);
        fact.insert("outcome", outcome);
        ResolutionHistoryContextGuard context(room.resolutionHistory(), event.id());
        room.resolutionHistory().appendFact(event.id(), "draw_result", fact);
        recorded = true;
    }
    Room &room;
    DrawStruct draw;
    QList<int> submitted;
    QVariantMap result;
    ResolutionHistoryEventGuard event;
    bool prepared = false;
    bool recorded = false;
};

Player::Place canonicalPlace(Player::Place place)
{
    return place == Player::DrawPileBottom ? Player::DrawPile : place;
}

CardsMoveStruct canonicalMove(CardsMoveStruct move)
{
    move.from_place = canonicalPlace(move.from_place);
    move.to_place = canonicalPlace(move.to_place);
    return move;
}

QList<CardsMoveStruct> canonicalMoves(QList<CardsMoveStruct> moves)
{
    for (CardsMoveStruct &move : moves) move = canonicalMove(move);
    return moves;
}

void notifyCanonicalMoves(Room &room, bool lost, const QList<CardsMoveStruct> &moves, bool visible)
{
    QList<CardsMoveStruct> notification = canonicalMoves(moves);
    room.notifyMoveCards(lost, notification, visible);
}

bool ignoresMoveAnimation(const CardsMoveStruct &move)
{
    // RoomScene::_shouldIgnoreDisplayMove uses these fields before consuming
    // its movement stash. A redirected exchange must keep both sides aligned.
    return move.to_pile_name.startsWith('#') || move.from_pile_name.startsWith('#')
        || (move.to_place == Player::DiscardPile
            && (move.from_place == Player::PlaceTable || move.from_place == Player::PlaceJudge));
}

void retainMoveOrigin(CardsMoveOneTimeStruct &move, const QMap<int, CardsMoveStruct> &origins)
{
    if (move.card_ids.isEmpty()) return;
    const CardsMoveStruct origin = origins.value(move.card_ids.first());
    move.origin_from = origin.from;
    move.origin_to = origin.to;
    move.origin_to_place = origin.to_place;
    move.origin_from_places.clear();
    for (int id : move.card_ids) move.origin_from_places << origins.value(id).from_place;
}

QList<CardsMoveOneTimeStruct> moveDataItems(const QVariant &data)
{
    if (data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
        if (move.card_ids.isEmpty()) return {};
        return {move};
    }
    QList<CardsMoveOneTimeStruct> result;
    // Accept both native events and batch callbacks, including an empty batch.
    const QVariantList values = data.canConvert<CardsMoveOneTimeStruct>()
        ? QVariantList{data} : data.toList();
    for (const QVariant &value : values) {
        if (!value.canConvert<CardsMoveOneTimeStruct>()) continue;
        const CardsMoveOneTimeStruct move = value.value<CardsMoveOneTimeStruct>();
        if (!move.card_ids.isEmpty()) result << move;
    }
    return result;
}

QVariant moveDataValue(const QList<CardsMoveOneTimeStruct> &moves)
{
    QVariantList result;
    for (const CardsMoveOneTimeStruct &move : moves)
        if (!move.card_ids.isEmpty()) result << QVariant::fromValue(move);
    return result;
}

QVariantMap moveHistoryData(Room &room, const CardsMoveStruct &move, int cardId)
{
    QVariantMap data;
    data.insert(QStringLiteral("card_id"), cardId);
    data.insert(QStringLiteral("from"), move.from_player_name.isEmpty()
                && move.from ? move.from->objectName() : move.from_player_name);
    data.insert(QStringLiteral("to"), move.to_player_name.isEmpty()
                && move.to ? move.to->objectName() : move.to_player_name);
    data.insert(QStringLiteral("from_place"), static_cast<int>(canonicalPlace(move.from_place)));
    data.insert(QStringLiteral("to_place"), static_cast<int>(canonicalPlace(move.to_place)));
    data.insert(QStringLiteral("from_pile"), move.from_pile_name);
    data.insert(QStringLiteral("to_pile"), move.to_pile_name);
    data.insert(QStringLiteral("reason"), static_cast<int>(move.reason.m_reason));
    const QVariantMap cause = room.historyCause(move.reason);
    for (auto it = cause.constBegin(); it != cause.constEnd(); ++it)
        data.insert(it.key(), it.value());
    if (const Card *card = Sanguosha->getCard(cardId))
        data.insert(QStringLiteral("card"), room.historyCardSnapshot(card));
    return data;
}

QVariantMap moveHistoryEventData(Room &room, const QList<CardsMoveStruct> &moves)
{
    QVariantMap data;
    data.insert(QStringLiteral("move_count"), moves.length());
    if (!moves.isEmpty()) {
        const QVariantMap cause = room.historyCause(moves.first().reason);
        for (auto it = cause.constBegin(); it != cause.constEnd(); ++it)
            data.insert(it.key(), it.value());
    }
    return data;
}

QMap<int, QVariantMap> snapshotCardsBeforeMove(Room &room, const QList<CardsMoveStruct> &moves)
{
    QMap<int, QVariantMap> snapshots;
    if (room.historyRecordingEnabled())
        for (const CardsMoveStruct &move : moves)
            for (int id : move.card_ids)
                if (const Card *card = Sanguosha->getCard(id))
                    snapshots.insert(id, room.historyCardSnapshot(card));
    return snapshots;
}

void appendMoveHistoryFacts(Room &room, ResolutionHistoryEventGuard &guard,
                            const QList<CardsMoveStruct> &moves,
                            const QMap<int, QVariantMap> &cardsBefore)
{
    if (!room.historyRecordingEnabled()) return;
    foreach (const CardsMoveStruct &move, moves) {
        foreach (int cardId, move.card_ids) {
            QVariantMap fact = moveHistoryData(room, move, cardId);
            if (cardsBefore.contains(cardId))
                fact.insert(QStringLiteral("card_before"), cardsBefore.value(cardId));
            room.resolutionHistory().appendFact(
                guard.id(), QStringLiteral("move"),
                fact);
        }
    }
}

template<typename Move>
bool compareByActionOrder(const Move &move1, const Move &move2)
{
    Player *a = move1.from;
    Player *b = move2.from;
    if (a == nullptr) a = move1.to;
    if (b == nullptr) b = move2.to;

    if (a == nullptr || b == nullptr) return a != nullptr;
    if (a == b) return false;
    ServerPlayer *sa = static_cast<ServerPlayer *>(a);
    return sa->getRoom()->getFront(sa, static_cast<ServerPlayer *>(b)) == sa;
}

}

void CardLocationIndex::set(int cardId, ServerPlayer *owner, Player::Place place)
{
    m_owners.insert(cardId, owner);
    m_places.insert(cardId, place);
}

ServerPlayer *CardLocationIndex::owner(int cardId) const
{
    return m_owners.value(cardId, nullptr);
}

Player::Place CardLocationIndex::place(int cardId) const
{
    if (cardId < 0) return Player::PlaceUnknown;
    return m_places.value(cardId, Player::PlaceTable);
}

CardMovementService::CardMovementService(Room &room)
    : m_room(room), m_drawPile(&m_pile1), m_discardPile(&m_pile2)
{
}

QList<int> &CardMovementService::drawPile()
{
    return *m_drawPile;
}

const QList<int> &CardMovementService::drawPile() const
{
    return *m_drawPile;
}

QList<int> &CardMovementService::discardPile()
{
    return *m_discardPile;
}

const QList<int> &CardMovementService::discardPile() const
{
    return *m_discardPile;
}

QList<int> &CardMovementService::tableCards()
{
    return m_tableCards;
}

const QList<int> &CardMovementService::tableCards() const
{
    return m_tableCards;
}

QList<int> &CardMovementService::primaryPile()
{
    return m_pile1;
}

void CardMovementService::setCardMapping(int cardId, ServerPlayer *owner,
                                         Player::Place place)
{
    const quint64 cascade = m_room.getThread() && m_room.getThread()->hasActiveCascade()
        ? m_room.getThread()->cascadeId() : 0;
    if (cascade) {
        for (auto &receipts : m_cascadeReceipts) {
            if (place != Player::DrawPile && place != Player::DrawPileBottom)
                receipts.drawReservations.remove(cardId);
            if (place != Player::PlaceJudge && place != Player::PlaceTable)
                receipts.transientCards.remove(cardId);
        }
        if ((place == Player::PlaceJudge && m_judgementDepth > 0)
            || (place == Player::PlaceTable && m_locations.place(cardId) != Player::PlaceTable))
            m_cascadeReceipts[cascade].transientCards.insert(cardId);
    }
    // Bottom is an insertion instruction, never a separate physical zone.
    m_locations.set(cardId, owner, canonicalPlace(place));
}

ServerPlayer *CardMovementService::getCardOwner(int cardId) const
{
    return m_locations.owner(cardId);
}

Player::Place CardMovementService::getCardPlace(int cardId) const
{
    return m_locations.place(cardId);
}

QList<int> CardMovementService::getNCards(int n, bool updatePileNumber, bool isTop)
{
    QList<int> cardIds;
    for (int i = 0; i < n; ++i)
        cardIds << drawCard(isTop);

    if (!cardIds.isEmpty())
        m_room.m_runtime->advanceStateRevision(RoomRuntime::CardsMoved);

    if (updatePileNumber)
        m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());

    return cardIds;
}

int CardMovementService::drawCard(bool isTop)
{
    m_room.getThread()->trigger(FetchDrawPileCard, &m_room, nullptr);
    if (m_drawPile->isEmpty()) swapPile();
    const int id = isTop ? m_drawPile->takeFirst() : m_drawPile->takeLast();
    const quint64 cascade = m_room.getThread() && m_room.getThread()->hasActiveCascade()
        ? m_room.getThread()->cascadeId() : 0;
    if (cascade) {
        auto &receipts = m_cascadeReceipts[cascade];
        receipts.drawReservations.insert(id, {isTop, ++receipts.reservationOrder});
    }
    return id;
}

void CardMovementService::beginJudgement() { ++m_judgementDepth; }
void CardMovementService::endJudgement() { --m_judgementDepth; }

void CardMovementService::retainJudgeSnapshot(Card *card)
{
    const quint64 cascade = m_room.getThread() && m_room.getThread()->hasActiveCascade()
        ? m_room.getThread()->cascadeId() : 0;
    if (cascade && card) m_cascadeReceipts[cascade].judgeSnapshots.append(card);
}

void CardMovementService::releaseJudgeSnapshot(Card *card)
{
    for (auto &receipts : m_cascadeReceipts)
        receipts.judgeSnapshots.removeAll(QPointer<Card>(card));
}

void CardMovementService::finishTriggerCascade(quint64 cascadeId, bool cancelled, quint64 parentId)
{
    if (!m_cascadeReceipts.contains(cascadeId)) return;
    // Detach before callbacks/commits can update other active parent ledgers.
    const CascadeReceipts receipts = m_cascadeReceipts.take(cascadeId);
    if (!cancelled && parentId && parentId != cascadeId
        && (!receipts.drawReservations.isEmpty() || !receipts.transientCards.isEmpty()
            || !receipts.judgeSnapshots.isEmpty())) {
        auto &parent = m_cascadeReceipts[parentId];
        QList<QPair<int, DrawReservation>> ordered;
        for (auto it = receipts.drawReservations.cbegin(); it != receipts.drawReservations.cend(); ++it)
            ordered.append({it.key(), it.value()});
        std::sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
            return left.second.order < right.second.order;
        });
        for (const auto &receipt : ordered)
            parent.drawReservations.insert(receipt.first, {receipt.second.top, ++parent.reservationOrder});
        parent.transientCards.unite(receipts.transientCards);
        parent.judgeSnapshots.append(receipts.judgeSnapshots);
        return;
    }
    if (cancelled) for (const QPointer<Card> &snapshot : receipts.judgeSnapshots)
        if (snapshot) snapshot->deleteLater();
    if (cancelled) {
        QList<QPair<int, DrawReservation>> reserved;
        for (auto it = receipts.drawReservations.cbegin(); it != receipts.drawReservations.cend(); ++it)
            if (getCardPlace(it.key()) == Player::DrawPile && !m_drawPile->contains(it.key()))
                reserved.append({it.key(), it.value()});
        std::sort(reserved.begin(), reserved.end(), [](const auto &left, const auto &right) {
            return left.second.order > right.second.order;
        });
        for (const auto &receipt : reserved) {
            if (receipt.second.top) m_drawPile->prepend(receipt.first);
            else m_drawPile->append(receipt.first);
        }
        if (!reserved.isEmpty()) {
            m_room.roomRuntime()->advanceStateRevision(RoomRuntime::CardsMoved);
            m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
        }
        // Copy before moving: the authoritative mapping callback retires each
        // receipt. Never take back a card already awarded to a stable zone.
        const QSet<int> transient = receipts.transientCards;
        QList<CardsMoveStruct> abandoned;
        for (int id : transient) {
            const Player::Place place = getCardPlace(id);
            if (place != Player::PlaceJudge && place != Player::PlaceTable) continue;
            abandoned << CardsMoveStruct(id, getCardOwner(id), nullptr, place,
                Player::DiscardPile, CardMoveReason(CardMoveReason::S_REASON_NATURAL_ENTER,
                                                    QString(), QString(), "cascade_cancelled"));
        }
        if (!abandoned.isEmpty()) moveCardsAtomic(abandoned, true, false);
    }
    m_cascadeReceipts.remove(cascadeId);
}

void CardMovementService::swapPile()
{
    if (m_discardPile->isEmpty())
        m_room.gameOver(".");

    QList<CardsMoveStruct> historyMoves;
    foreach (int id, *m_discardPile) {
        CardsMoveStruct move(id, nullptr, nullptr, Player::DiscardPile,
                             Player::DrawPile, CardMoveReason());
        move.from_pile_name = QStringLiteral("discard_pile");
        move.to_pile_name = QStringLiteral("draw_pile");
        historyMoves << move;
    }
    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, historyMoves),
        m_room.historyRecordingEnabled());

    const auto cardsBefore = snapshotCardsBeforeMove(m_room, historyMoves);
    const int times = m_room.getTag("SwapPile").toInt() + 1;
    m_room.setTag("SwapPile", times);

    QVariant data = times;
    foreach (ServerPlayer *player, m_room.getAllPlayers())
        m_room.getThread()->trigger(SwapPile, &m_room, player, data);

    int limit = Config.value("PileSwappingLimitation", 5).toInt() + 1;
    if (m_room.getMode() == "04_1v3")
        limit = qMin(limit, Config.BanPackages.contains("maneuvering") ? 3 : 2);
    else if (m_room.getMode() == "08_defense")
        limit = qMin(limit, Config.BanPackages.contains("maneuvering") ? 9 : 6);
    if (limit > 0 && times >= limit)
        m_room.gameOver(".");

    qSwap(m_drawPile, m_discardPile);

    m_room.doBroadcastNotify(S_COMMAND_RESET_PILE, data);
    m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());

    qsanShuffle(*m_drawPile);
    foreach (int cardId, *m_drawPile) {
        setCardMapping(cardId, nullptr, Player::DrawPile);
        m_room.clearCardFlag(cardId);
    }
    appendMoveHistoryFacts(m_room, historyGuard, historyMoves, cardsBefore);

    foreach (ServerPlayer *player, m_room.getAllPlayers())
        m_room.getThread()->trigger(SwappedPile, &m_room, player, data);
}

int CardMovementService::getCardFromPile(const QString &cardPattern)
{
    if (m_drawPile->isEmpty())
        swapPile();

    if (cardPattern.startsWith("@")) {
        if (cardPattern == "@duanliang") {
            foreach (int cardId, *m_drawPile) {
                const Card *card = Sanguosha->getCard(cardId);
                if (card->isBlack()
                    && (card->isKindOf("BasicCard") || card->isKindOf("EquipCard")))
                    return cardId;
            }
        }
    } else {
        foreach (int cardId, *m_drawPile) {
            if (Sanguosha->getCard(cardId)->objectName() == cardPattern)
                return cardId;
        }
    }

    return -1;
}

void CardMovementService::returnToTopDrawPile(QList<int> cards)
{
    if (cards.isEmpty()) return;
    QList<CardsMoveStruct> historyMoves;
    foreach (int id, cards) {
        ServerPlayer *owner = getCardOwner(id);
        const Player::Place fromPlace = getCardPlace(id);
        CardsMoveStruct move(id, owner, nullptr, fromPlace,
                             Player::DrawPile, CardMoveReason());
        if (owner && (fromPlace == Player::PlaceSpecial
                      || fromPlace == Player::PlaceTable))
            move.from_pile_name = owner->getPileName(id);
        else if (fromPlace == Player::DrawPile)
            move.from_pile_name = QStringLiteral("draw_pile");
        move.to_pile_name = QStringLiteral("top");
        historyMoves << move;
    }
    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, historyMoves),
        m_room.historyRecordingEnabled());
    const auto cardsBefore = snapshotCardsBeforeMove(m_room, historyMoves);
    while (!cards.isEmpty()) {
        const int id = cards.takeLast();
        m_drawPile->removeAll(id);
        setCardMapping(id, nullptr, Player::DrawPile);
        m_drawPile->prepend(id);
    }
    appendMoveHistoryFacts(m_room, historyGuard, historyMoves, cardsBefore);
    m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
}

void CardMovementService::returnToEndDrawPile(QList<int> cards)
{
    if (cards.isEmpty()) return;
    QList<CardsMoveStruct> historyMoves;
    foreach (int id, cards) {
        ServerPlayer *owner = getCardOwner(id);
        const Player::Place fromPlace = getCardPlace(id);
        CardsMoveStruct move(id, owner, nullptr, fromPlace,
                             Player::DrawPile, CardMoveReason());
        if (owner && (fromPlace == Player::PlaceSpecial
                      || fromPlace == Player::PlaceTable))
            move.from_pile_name = owner->getPileName(id);
        else if (fromPlace == Player::DrawPile)
            move.from_pile_name = QStringLiteral("draw_pile");
        move.to_pile_name = QStringLiteral("end");
        historyMoves << move;
    }
    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, historyMoves),
        m_room.historyRecordingEnabled());
    const auto cardsBefore = snapshotCardsBeforeMove(m_room, historyMoves);
    while (!cards.isEmpty()) {
        const int id = cards.takeLast();
        m_drawPile->removeAll(id);
        setCardMapping(id, nullptr, Player::DrawPile);
        m_drawPile->append(id);
    }
    appendMoveHistoryFacts(m_room, historyGuard, historyMoves, cardsBefore);
    m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
}

QList<int> CardMovementService::drawCardsList(ServerPlayer *player, int n,
                                              const QString &reason,
                                              bool isTop, bool visible)
{
    DrawStruct request;
    request.who = player;
    request.num = n;
    request.reason = reason;
    request.top = isTop;
    request.visible = visible;
    DrawHistoryEntry history(m_room, request);
    DrawStruct &draw = history.draw;
    ResolutionHistoryContextGuard context(m_room.resolutionHistory(), history.event.id());
    if (n < 1 || !player || (!player->isAlive() && reason != "reform")) {
        history.recordResult("skipped");
        return QList<int>();
    }
    QVariant data = QVariant::fromValue(draw);
    m_room.getThread()->trigger(DrawNCards, &m_room, draw.who, data);
    draw = data.value<DrawStruct>();
    draw.historyEventId = history.event.id();
    history.prepared = true;
    if (draw.num < 1 || !draw.who || !draw.who->isAlive()) {
        history.recordResult("skipped");
        return QList<int>();
    }

    CardsMoveStruct move;
    move.card_ids = getNCards(draw.num, false, draw.top);
    move.open = draw.visible;
    move.from = nullptr;
    move.to = draw.who;
    move.to_place = Player::PlaceHand;
    move.reason = CardMoveReason(CardMoveReason::S_REASON_DRAW,
                                 draw.who->objectName(), reason, "");
    history.submitted = move.card_ids;
    moveCardsAtomic(move, visible, false);
    draw.card_ids = move.card_ids;
    history.recordResult("completed");
    data.setValue(draw);
    m_room.getThread()->trigger(AfterDrawNCards, &m_room, draw.who, data);
    DrawStruct after = data.value<DrawStruct>();
    after.historyEventId = history.event.id();
    data.setValue(after);

    return move.card_ids;
}

void CardMovementService::drawCards(ServerPlayer *player, int n,
                                    const QString &reason, bool isTop, bool visible)
{
    drawCards(QList<ServerPlayer *>() << player, n, reason, isTop, visible);
}

void CardMovementService::drawCards(QList<ServerPlayer *> players, int n,
                                    const QString &reason, bool isTop, bool visible)
{
    drawCards(players, QList<int>() << n, reason, isTop, visible);
}

void CardMovementService::drawCards(QList<ServerPlayer *> players, QList<int> nList,
                                    const QString &reason, bool isTop, bool visible)
{
    QVariantList datas;
    QList<CardsMoveStruct> moves;
    std::vector<std::unique_ptr<DrawHistoryEntry>> histories;
    QList<DrawHistoryEntry *> movedHistories;
    // Declare all siblings before any callback can enter another resolution.
    for (int i = 0; i < players.length(); ++i) {
        DrawStruct request;
        request.who = players[i];
        request.num = nList.isEmpty() ? 0 : (i < nList.length() ? nList[i] : nList.last());
        request.reason = reason;
        request.top = isTop;
        request.visible = visible;
        histories.emplace_back(new DrawHistoryEntry(m_room, request));
    }
    const bool initial = reason == QLatin1String("InitialHandCards");
    RoomThread::SeatBroadcast drawing(m_room.getThread(), DrawNCards, initial ? players.size() : 0);
    for (const auto &history : histories) {
        DrawStruct &draw = history->draw;
        // A skipped seat is complete before later seats' callbacks can abort the batch.
        const auto finishSkipped = qScopeGuard([&] {
            if (history->recorded) history->event.finish();
        });
        ResolutionHistoryContextGuard context(m_room.resolutionHistory(), history->event.id());
        if (!draw.who || (!draw.who->isAlive() && reason != "reform") || draw.num < 1) {
            history->recordResult("skipped");
            continue;
        }
        QVariant data = QVariant::fromValue(draw);
        drawing.notify(draw.who, data);
        draw = data.value<DrawStruct>();
        draw.historyEventId = history->event.id();
        history->prepared = true;
        if (draw.num < 1 || !draw.who || !draw.who->isAlive()) {
            history->recordResult("skipped");
            continue;
        }

        CardsMoveStruct move;
        move.card_ids = getNCards(draw.num, false, draw.top);
        move.open = draw.visible;
        move.to = draw.who;
        move.to_place = Player::PlaceHand;
        move.reason = CardMoveReason(CardMoveReason::S_REASON_DRAW,
                                     draw.who->objectName(), reason, "");
        moves.append(move);

        draw.card_ids = move.card_ids;
        history->submitted = move.card_ids;
        movedHistories << history.get();
        datas << QVariant::fromValue(draw);
    }
    {
        // Nested draws must never acknowledge the outer draw's submissions.
        const auto *thread = m_room.getThread();
        const auto *opening = thread && thread->m_sampleOpening && moves.size() > 1
            && reason == QLatin1String("InitialHandCards") ? &moves : nullptr;
        QScopedValueRollback<const QList<CardsMoveStruct> *> scope(m_openingSubmissions, opening);
        moveCardsAtomic(moves, visible, false);
    }

    for (DrawHistoryEntry *history : movedHistories)
        history->recordResult("completed");
    RoomThread::SeatBroadcast drawn(m_room.getThread(), AfterDrawNCards, initial ? moves.size() : 0);
    for (int i = 0; i < moves.length(); ++i) {
        const qint64 eventId = movedHistories[i]->event.id();
        {
            ResolutionHistoryContextGuard context(m_room.resolutionHistory(), eventId);
            drawn.notify(static_cast<ServerPlayer *>(moves[i].to), datas[i]);
            DrawStruct after = datas[i].value<DrawStruct>();
            after.historyEventId = eventId;
            datas[i] = QVariant::fromValue(after);
        }
        movedHistories[i]->event.finish();
        RoomThread *thread = m_room.getThread();
        if (thread->m_sampleOpening && reason == QLatin1String("InitialHandCards")
            && moves.size() > 1 && (i == 0 || (i + 1) % 100 == 0 || i + 1 == moves.size())
            && !thread->suppressOptionalDispatch() && !thread->isCascadeCancelled())
            qInfo() << "OPENING_AFTER_DRAW" << i + 1 << "of" << moves.size()
                    << "steps" << thread->m_dispatchBudget.steps();
    }
}

void CardMovementService::obtainCard(ServerPlayer *target, const Card *card,
                                     const CardMoveReason &reason, bool visible)
{
    moveCardTo(card, target, Player::PlaceHand, reason, visible, false);
}

void CardMovementService::obtainCard(ServerPlayer *target, const Card *card, bool visible)
{
    obtainCard(target, card, "", visible);
}

void CardMovementService::obtainCard(ServerPlayer *target, int cardId, bool visible)
{
    obtainCard(target, Sanguosha->getCard(cardId), visible);
}

void CardMovementService::obtainCard(ServerPlayer *target, const Card *card,
                                     const QString &skillName, bool visible)
{
    CardMoveReason reason(CardMoveReason::S_REASON_GOTBACK,
                          target->objectName(), skillName, "");
    ServerPlayer *from = getCardOwner(card->getEffectiveId());
    if (from) {
        reason.m_reason = CardMoveReason::S_REASON_EXTRACTION;
        reason.m_targetId = from->objectName();
    }
    reason.m_extraData = QVariant::fromValue(card);
    obtainCard(target, card, reason, visible);
}

void CardMovementService::obtainCard(ServerPlayer *target, int cardId,
                                     const QString &skillName, bool visible)
{
    obtainCard(target, Sanguosha->getCard(cardId), skillName, visible);
}

void CardMovementService::recastCard(ServerPlayer *player, const Card *card,
                                     const QString &skillName)
{
    recastCardWithDraw(player, card, 1, skillName);
}

void CardMovementService::recastCard(ServerPlayer *player, int cardId,
                                     const QString &skillName)
{
    recastCardWithDraw(player, cardId, 1, skillName);
}

void CardMovementService::recastCards(ServerPlayer *player,
                                      const QList<int> &cardIds,
                                      const QString &skillName)
{
    if (!player || cardIds.isEmpty()) return;

    QList<int> validIds;
    foreach (int id, cardIds) {
        if (id >= 0 && Sanguosha->getCard(id))
            validIds << id;
    }

    recastCardsWithDraw(player, validIds, validIds.length(), skillName);
}

void CardMovementService::recastCardWithDraw(ServerPlayer *player, const Card *card,
                                             int drawCount,
                                             const QString &skillName)
{
    if (!card || !player) return;

    player->broadcastSkillInvoke("@recast");

    LogMessage log;
    log.type = "$RecastCard";
    log.from = player;
    log.card_str = card->toString();
    m_room.sendLog(log);

    const QString finalSkillName = skillName.isEmpty()
        ? card->getSkillName() : skillName;
    CardMoveReason reason(CardMoveReason::S_REASON_RECAST,
                          player->objectName(), finalSkillName, "");
    moveCardTo(card, player, nullptr, Player::DiscardPile, reason, true, false);

    if (drawCount > 0)
        drawCards(player, drawCount, "recast", true, false);
}

void CardMovementService::recastCardWithDraw(ServerPlayer *player, int cardId,
                                             int drawCount,
                                             const QString &skillName)
{
    if (!player || cardId < 0) return;
    const Card *card = Sanguosha->getCard(cardId);
    if (!card) return;
    recastCardWithDraw(player, card, drawCount, skillName);
}

void CardMovementService::recastCardsWithDraw(ServerPlayer *player,
                                              const QList<int> &cardIds,
                                              int drawCount,
                                              const QString &skillName)
{
    if (!player || cardIds.isEmpty()) return;

    QList<int> validIds;
    foreach (int id, cardIds) {
        if (id >= 0 && Sanguosha->getCard(id))
            validIds << id;
    }
    if (validIds.isEmpty()) return;

    player->broadcastSkillInvoke("@recast");
    DummyCard dummy(validIds);

    LogMessage log;
    log.type = "$RecastCard";
    log.from = player;
    log.card_str = dummy.toString();
    m_room.sendLog(log);

    CardMoveReason reason(CardMoveReason::S_REASON_RECAST,
                          player->objectName(), skillName, "");
    CardsMoveStruct move(validIds, player, nullptr, Player::PlaceUnknown,
                         Player::DiscardPile, reason);
    moveCardsAtomic(move, true, false);

    if (drawCount > 0)
        drawCards(player, drawCount, "recast", true, false);
}

void CardMovementService::throwCard(const Card *card, ServerPlayer *who,
                                    ServerPlayer *thrower)
{
    CardMoveReason reason(CardMoveReason::S_REASON_THROW,
                          who ? who->objectName() : "");
    if (thrower) {
        reason.m_reason = CardMoveReason::S_REASON_DISMANTLE;
        reason.m_targetId = who ? who->objectName() : "";
        reason.m_playerId = thrower->objectName();
    }
    reason.m_extraData = QVariant::fromValue(card);
    reason.m_skillName = card->getSkillName();
    throwCard(card, reason, who, thrower);
}

void CardMovementService::throwCard(const Card *card, const CardMoveReason &reason,
                                    ServerPlayer *who, ServerPlayer *thrower)
{
    throwCard(card->getSubcards(), reason, who, thrower);
}

void CardMovementService::throwCard(QList<int> cardIds,
                                    const CardMoveReason &reason,
                                    ServerPlayer *who, ServerPlayer *thrower)
{
    if (cardIds.isEmpty()) return;

    LogMessage log;
    log.type = "$EnterDiscardPile";
    if (who) {
        log.type = "$DiscardCard";
        log.from = who;
        if (thrower) {
            log.type = "$DiscardCardByOther";
            log.from = thrower;
            log.to << who;
        }
    }
    log.card_str = ListI2S(cardIds).join("+");
    m_room.sendLog(log);
    moveCardsAtomic(CardsMoveStruct(cardIds, who, nullptr, Player::PlaceUnknown,
                                    Player::DiscardPile, reason), true, false);
}

void CardMovementService::throwCard(int cardId, ServerPlayer *who,
                                    ServerPlayer *thrower)
{
    throwCard(QList<int>() << cardId, "", who, thrower);
}

void CardMovementService::throwCard(int cardId, const QString &skillName,
                                    ServerPlayer *who, ServerPlayer *thrower)
{
    throwCard(QList<int>() << cardId, skillName, who, thrower);
}

void CardMovementService::throwCard(const Card *card, const QString &skillName,
                                    ServerPlayer *who, ServerPlayer *thrower)
{
    CardMoveReason reason(CardMoveReason::S_REASON_THROW,
                          who ? who->objectName() : "", skillName, "");
    reason.m_extraData = QVariant::fromValue(card);
    if (thrower) {
        reason.m_reason = CardMoveReason::S_REASON_DISMANTLE;
        reason.m_targetId = who ? who->objectName() : "";
        reason.m_playerId = thrower->objectName();
    }
    throwCard(card, reason, who, thrower);
}

void CardMovementService::throwCard(QList<int> cardIds,
                                    const QString &skillName,
                                    ServerPlayer *who, ServerPlayer *thrower)
{
    CardMoveReason reason(CardMoveReason::S_REASON_THROW,
                          who ? who->objectName() : "", skillName, "");
    if (thrower) {
        reason.m_reason = CardMoveReason::S_REASON_DISMANTLE;
        reason.m_targetId = who ? who->objectName() : "";
        reason.m_playerId = thrower->objectName();
    }
    throwCard(cardIds, reason, who, thrower);
}

void CardMovementService::moveCardTo(const Card *card, ServerPlayer *dstPlayer,
                                     Player::Place dstPlace, bool visible,
                                     bool guanxin)
{
    moveCardTo(card, dstPlayer, dstPlace,
               CardMoveReason(CardMoveReason::S_REASON_UNKNOWN, ""),
               visible, guanxin);
}

void CardMovementService::moveCardTo(const Card *card, ServerPlayer *dstPlayer,
                                     Player::Place dstPlace,
                                     const CardMoveReason &reason,
                                     bool visible, bool guanxin)
{
    moveCardTo(card, nullptr, dstPlayer, dstPlace, "", reason, visible, guanxin);
}

void CardMovementService::moveCardTo(const Card *card, ServerPlayer *srcPlayer,
                                     ServerPlayer *dstPlayer,
                                     Player::Place dstPlace,
                                     const CardMoveReason &reason,
                                     bool visible, bool guanxin)
{
    moveCardTo(card, srcPlayer, dstPlayer, dstPlace, "", reason, visible, guanxin);
}

void CardMovementService::moveCardTo(const Card *card, ServerPlayer *srcPlayer,
                                     ServerPlayer *dstPlayer,
                                     Player::Place dstPlace,
                                     const QString &pileName,
                                     const CardMoveReason &reason,
                                     bool visible, bool guanxin)
{
    CardsMoveStruct move;
    if (card->isVirtualCard()) {
        move.card_ids = card->getSubcards();
        if (move.card_ids.isEmpty()) return;
    } else {
        move.card_ids << card->getId();
    }
    move.to = dstPlayer;
    move.to_place = dstPlace;
    move.to_pile_name = pileName;
    move.from = srcPlayer;
    move.reason = reason;
    moveCardsAtomic(move, visible, guanxin);
}

CardMovementService::_MoveSourceClassifier::_MoveSourceClassifier(
    const CardsMoveStruct &move)
    : m_from(move.from), m_from_place(move.from_place),
      m_from_pile_name(move.from_pile_name),
      m_from_player_name(move.from_player_name)
{
}

void CardMovementService::_MoveSourceClassifier::copyTo(CardsMoveStruct &move) const
{
    move.from = m_from;
    move.from_place = m_from_place;
    move.from_pile_name = m_from_pile_name;
    move.from_player_name = m_from_player_name;
}

bool CardMovementService::_MoveSourceClassifier::operator==(
    const _MoveSourceClassifier &other) const
{
    return m_from == other.m_from && m_from_place == other.m_from_place
        && m_from_pile_name == other.m_from_pile_name;
}

bool CardMovementService::_MoveSourceClassifier::operator<(
    const _MoveSourceClassifier &other) const
{
    const std::less<Player *> playerLess;
    if (m_from != other.m_from)
        return playerLess(m_from, other.m_from);
    if (m_from_place != other.m_from_place)
        return m_from_place < other.m_from_place;
    return m_from_pile_name < other.m_from_pile_name;
}

CardMovementService::_MoveMergeClassifier::_MoveMergeClassifier(
    const CardsMoveStruct &move)
    : m_from(move.from), m_to(move.to), m_to_place(move.to_place),
      m_to_pile_name(move.to_pile_name), m_reason(move.reason),
      m_is_last_handcard(move.is_last_handcard)
{
}

bool CardMovementService::_MoveMergeClassifier::operator==(
    const _MoveMergeClassifier &other) const
{
    return m_from == other.m_from && m_to == other.m_to
        && m_to_place == other.m_to_place
        && m_to_pile_name == other.m_to_pile_name && m_reason == other.m_reason;
}

bool CardMovementService::_MoveMergeClassifier::operator<(
    const _MoveMergeClassifier &other) const
{
    const std::less<Player *> playerLess;
    if (m_from != other.m_from)
        return playerLess(m_from, other.m_from);
    if (m_to != other.m_to)
        return playerLess(m_to, other.m_to);
    if (m_to_place != other.m_to_place)
        return m_to_place < other.m_to_place;
    if (m_to_pile_name != other.m_to_pile_name)
        return m_to_pile_name < other.m_to_pile_name;
    return m_reason < other.m_reason;
}

CardMovementService::_MoveSeparateClassifier::_MoveSeparateClassifier(
    const CardsMoveOneTimeStruct &moveOneTime, int index)
    : m_from(moveOneTime.from), m_to(moveOneTime.to),
      m_from_place(moveOneTime.from_places.value(index, Player::PlaceUnknown)),
      m_to_place(moveOneTime.to_place),
      m_from_pile_name(moveOneTime.from_pile_names.value(index)),
      m_to_pile_name(moveOneTime.to_pile_name),
      m_open(moveOneTime.open.value(index, false)), m_reason(moveOneTime.reason)
{
}

bool CardMovementService::_MoveSeparateClassifier::operator==(
    const _MoveSeparateClassifier &other) const
{
    return m_from == other.m_from && m_to == other.m_to
        && m_from_place == other.m_from_place
        && m_to_place == other.m_to_place
        && m_from_pile_name == other.m_from_pile_name
        && m_to_pile_name == other.m_to_pile_name
        && m_open == other.m_open && m_reason == other.m_reason;
}

bool CardMovementService::_MoveSeparateClassifier::operator<(
    const _MoveSeparateClassifier &other) const
{
    const std::less<Player *> playerLess;
    if (m_from != other.m_from)
        return playerLess(m_from, other.m_from);
    if (m_to != other.m_to)
        return playerLess(m_to, other.m_to);
    if (m_from_place != other.m_from_place)
        return m_from_place < other.m_from_place;
    if (m_to_place != other.m_to_place)
        return m_to_place < other.m_to_place;
    if (m_from_pile_name != other.m_from_pile_name)
        return m_from_pile_name < other.m_from_pile_name;
    if (m_to_pile_name != other.m_to_pile_name)
        return m_to_pile_name < other.m_to_pile_name;
    if (m_open != other.m_open) return m_open < other.m_open;
    return m_reason < other.m_reason;
}

void CardMovementService::fillMoveInfo(CardsMoveStruct &move, int id) const
{
    ServerPlayer *owner = getCardOwner(id);
    if (owner && move.from != owner) move.from = owner;
    move.from_place = getCardPlace(id);
    if (move.from) {
        move.from_player_name = move.from->objectName();
        if (move.from_place == Player::PlaceSpecial
            || move.from_place == Player::PlaceTable) {
            move.from_pile_name = move.from->getPileName(id);
            // addToPile reserves the destination before entering this service.
            // When moving between one owner's piles, retain the physical source.
            if (move.from == move.to && move.from_pile_name == move.to_pile_name) {
                for (const QString &pile : move.from->getPileNames()) {
                    if (pile != move.to_pile_name && move.from->getPile(pile).contains(id)) {
                        move.from_pile_name = pile;
                        break;
                    }
                }
            }
        }
    }
    if (move.to) {
        move.to_player_name = move.to->objectName();
        if (move.to_pile_name.isEmpty() && (move.to_place == Player::PlaceSpecial
            || move.to_place == Player::PlaceTable))
            move.to_pile_name = move.to->getPileName(id);
    }
}

QList<CardsMoveStruct> CardMovementService::normalizeMoves(
    QList<CardsMoveStruct> cardsMoves)
{
    QSet<int> ids;
    ids.reserve(cardsMoves.size());
    QList<CardsMoveStruct> allSubMoves;
    allSubMoves.reserve(cardsMoves.size());
    foreach (CardsMoveStruct move, cardsMoves) {
        QMap<_MoveSourceClassifier, QList<int>> moveMap;
        foreach (int id, move.card_ids) {
            const auto previous = ids.size();
            ids.insert(id);
            if (ids.size() == previous) continue;
            fillMoveInfo(move, id);
            moveMap[_MoveSourceClassifier(move)] << id;
        }
        for (auto it = moveMap.cbegin(); it != moveMap.cend(); ++it) {
            it.key().copyTo(move);
            if (move.from != move.to
                || move.from_place != move.to_place
                || move.from_pile_name != move.to_pile_name) {
                move.card_ids = it.value();
                allSubMoves << move;
            }
        }
    }
    return allSubMoves;
}

QList<CardsMoveOneTimeStruct> CardMovementService::mergeMoves(
    const QList<CardsMoveStruct> &cardsMoves)
{
    // Accumulate each classifier directly. The original insertion order
    // within a group and the final move's last-hand flag are both observable.
    QMap<_MoveMergeClassifier, CardsMoveOneTimeStruct> moveMap;
    for (const CardsMoveStruct &move : cardsMoves) {
        auto &group = moveMap[_MoveMergeClassifier(move)];
        group.card_ids.append(move.card_ids);
        group.last_hand_suits << move.last_hand_suits;
        group.is_last_handcard = move.is_last_handcard;
        for (qsizetype i = 0; i < move.card_ids.size(); ++i) {
            group.from_places.append(move.from_place);
            group.from_pile_names.append(move.from_pile_name);
            group.open.append(move.open);
        }
    }
    QList<CardsMoveOneTimeStruct> result;
    result.reserve(moveMap.size());
    for (auto it = moveMap.begin(); it != moveMap.end(); ++it) {
        const auto &classifier = it.key();
        auto &moveOneTime = it.value();
        moveOneTime.from = classifier.m_from;
        moveOneTime.to = classifier.m_to;
        moveOneTime.reason = classifier.m_reason;
        moveOneTime.to_place = classifier.m_to_place;
        moveOneTime.to_pile_name = classifier.m_to_pile_name;
        result.append(moveOneTime);
    }
    if (result.length() > 1)
        std::sort(result.begin(), result.end(), compareByActionOrder<CardsMoveOneTimeStruct>);
    return result;
}

QList<CardsMoveStruct> CardMovementService::splitMoves(
    const QList<CardsMoveOneTimeStruct> &moveOneTimes)
{
    QList<CardsMoveStruct> cardMoves;
    QMap<_MoveSeparateClassifier, QList<int>> moveMap;
    for (const CardsMoveOneTimeStruct &moveOneTime : moveOneTimes) {
        for (int i = 0; i < moveOneTime.card_ids.length(); ++i)
            moveMap[_MoveSeparateClassifier(moveOneTime, i)] << moveOneTime.card_ids[i];
    }

    cardMoves.reserve(moveMap.size());
    for (auto it = moveMap.cbegin(); it != moveMap.cend(); ++it) {
        const auto &classifier = it.key();
        CardsMoveStruct cardMove(it.value(), classifier.m_from,
                                 classifier.m_to, classifier.m_from_place,
                                 classifier.m_to_place, classifier.m_reason);
        if (classifier.m_from)
            cardMove.from_player_name = classifier.m_from->objectName();
        if (classifier.m_to)
            cardMove.to_player_name = classifier.m_to->objectName();
        cardMove.from_pile_name = classifier.m_from_pile_name;
        cardMove.to_pile_name = classifier.m_to_pile_name;
        cardMove.open = classifier.m_open;

        if (classifier.m_from_place == Player::PlaceHand) {
            QList<int> hands = classifier.m_from->handCards();
            foreach (int id, cardMove.card_ids) {
                hands.removeOne(id);
                const QString suit = Sanguosha->getCard(id)->getSuitString();
                if (cardMove.last_hand_suits.contains(suit)) continue;
                cardMove.last_hand_suits << suit;
                foreach (int handId, hands) {
                    if (Sanguosha->getCard(handId)->getSuitString() == suit) {
                        cardMove.last_hand_suits.removeOne(suit);
                        break;
                    }
                }
            }
            cardMove.is_last_handcard = hands.isEmpty();
        }
        cardMoves.append(cardMove);
    }
    if (cardMoves.length() > 1)
        std::sort(cardMoves.begin(), cardMoves.end(), compareByActionOrder<CardsMoveStruct>);
    return cardMoves;
}

void CardMovementService::moveCardsAtomic(CardsMoveStruct cardsMove,
                                          bool visible, bool guanxing)
{
    moveCardsAtomic(QList<CardsMoveStruct>() << cardsMove, visible, guanxing);
}

void CardMovementService::moveCardsAtomic(QList<CardsMoveStruct> cardsMoves,
                                          bool visible, bool guanxing)
{
    moveCardsSub(cardsMoves, visible, guanxing);
}

QVariant CardMovementService::changeMoveData(const QVariant &data,
                                             const QList<int> &removedIds)
{
    QList<CardsMoveOneTimeStruct> remaining = moveDataItems(data);
    for (CardsMoveOneTimeStruct &move : remaining) move.removeCardIds(removedIds);
    return moveDataValue(remaining);
}

QVariant CardMovementService::changeMoveData(const QVariant &data,
                                             const QList<CardsMoveStruct> &replacements)
{
    const QList<CardsMoveOneTimeStruct> inserted = mergeMoves(normalizeMoves(replacements));
    QList<int> ids;
    for (const CardsMoveOneTimeStruct &move : inserted) ids << move.card_ids;
    QList<CardsMoveOneTimeStruct> result = inserted;
    result << moveDataItems(changeMoveData(data, ids));
    // This rewrites the pending operation only; physical zones change at commit.
    return moveDataValue(result);
}

QList<CardsMoveOneTimeStruct> CardMovementService::triggerMoveBatch(
    TriggerEvent event, const QList<CardsMoveOneTimeStruct> &moves)
{
    if (moves.isEmpty()) return {};
    QVariant data = moveDataValue(moves);
    const auto players = m_room.getAllPlayers();
    RoomThread::SeatBroadcast batch(m_room.getThread(), event, players.size());
    for (ServerPlayer *player : players) {
        const bool stopped = batch.notify(player, data);
        if (event == BeforeCardsMoveBatch && stopped) return {};
    }
    return moveDataItems(data);
}

QList<CardsMoveOneTimeStruct> CardMovementService::triggerSingleMoves(
    TriggerEvent event, const QList<CardsMoveOneTimeStruct> &moves)
{
    if (moves.isEmpty()) return {};
    // Only the first native opening batch in each direction is eligible.
    // Reserve it before callbacks, so nested draws cannot claim the same pass.
    bool &dispatched = event == BeforeCardsMove ? m_initialBeforeDispatched : m_initialAfterDispatched;
    RoomThread *thread = m_room.getThread();
    const bool shareOpeningCharge = m_room.getMode() == QLatin1String("1000p");
    const bool opening = !dispatched && moves.size() > 1 && moves.size() <= 1000
        && (shareOpeningCharge || thread->m_sampleOpening)
        && std::all_of(moves.cbegin(), moves.cend(), [](const CardsMoveOneTimeStruct &move) {
            return !move.from && move.to && move.to_place == Player::PlaceHand
                && move.reason.m_reason == CardMoveReason::S_REASON_DRAW
                && move.reason.m_skillName == QStringLiteral("InitialHandCards");
        });
    if (opening) dispatched = true;
    const bool startup = !thread->event_stack.isEmpty() && thread->event_stack.constFirst().event() == GameReady
        && !thread->m_settlementOwner;
    const bool rootDeal = opening && startup && thread->event_stack.size() == 1;
    // Only the native initial batch shares its event charge. Other native
    // moves during startup and turns may share their fixed scan only.
    QScopedValueRollback<quint64> openingScope(thread->m_openingMoveCascade);
    if (rootDeal && shareOpeningCharge) thread->m_openingMoveCascade = thread->cascadeId();
    const bool sample = rootDeal && thread->m_sampleOpening;
    RoomThread::MoveSample timings;
    QScopedValueRollback<RoomThread::MoveSample *> batchScope(thread->m_openingBatch);
    if (sample) thread->m_openingBatch = &timings;
    int moveNumber = 0;
    QElapsedTimer clock;
    if (sample) {
        qInfo() << "OPENING_MOVE_BEGIN" << int(event) << moves.size();
        clock.start();
    }
    QList<CardsMoveOneTimeStruct> result;
    result.reserve(moves.size());
    for (const CardsMoveOneTimeStruct &move : moves) {
        ++moveNumber;
        // A single typed move can be handed to the next seat directly, including
        // in-place edits. Keep the same seat snapshot as the original loop.
        const auto players = m_room.getAllPlayers();
        QVariant data = QVariant::fromValue(move);
        RoomThread::SeatBroadcast broadcast(thread, event, players.size());
        const int sampleSeat = sample && !players.isEmpty() ? (moveNumber * 137) % players.size() : -1;
        int seat = 0;
        for (; seat < players.size(); ++seat) {
            if (seat == sampleSeat) {
                timings.depth = thread->event_stack.size() + 1;
                QScopedValueRollback<RoomThread::MoveSample *> sampling(thread->m_moveSample, &timings);
                broadcast.notify(players.at(seat), data);
            } else {
                broadcast.notify(players.at(seat), data);
            }
            if (data.userType() != qMetaTypeId<CardsMoveOneTimeStruct>()) {
                ++seat;
                break;
            }
            const auto &current = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
            if (current.card_ids.isEmpty()) break;
            if (event == CardsMoveOneTime && (!move.m_equipmentSourcesBefore.isEmpty()
                                              || !current.m_equipmentSourcesBefore.isEmpty())) {
                ++seat;
                break;
            }
        }
        QList<CardsMoveOneTimeStruct> parts = moveDataItems(data);
        // Splits, cancellations and physical equipment receipts retain the
        // per-part path. Rebuild provenance from the admitted move only.
        const auto restoreSources = [&move, event](QList<CardsMoveOneTimeStruct> &items) {
            if (event != CardsMoveOneTime) return;
            for (auto &item : items) {
                item.m_equipmentSourcesBefore.clear();
                for (int id : item.card_ids)
                    if (move.m_equipmentSourcesBefore.contains(id))
                        item.m_equipmentSourcesBefore.insert(id, move.m_equipmentSourcesBefore.value(id));
            }
        };
        restoreSources(parts);
        for (; seat < players.size() && !parts.isEmpty(); ++seat) {
            QList<CardsMoveOneTimeStruct> updated;
            for (const CardsMoveOneTimeStruct &part : parts) {
                QVariant partData = QVariant::fromValue(part);
                m_room.getThread()->trigger(event, &m_room, players.at(seat), partData);
                updated << moveDataItems(partData);
            }
            restoreSources(updated);
            parts = std::move(updated);
        }
        result << parts;
        if (sample && !thread->suppressOptionalDispatch()
            && (moveNumber == 1 || moveNumber % 25 == 0 || moveNumber == moves.size())) {
            const auto top = [](const auto &times, int count, int divisor) {
                auto definitions = times.keys();
                std::sort(definitions.begin(), definitions.end(), [&](auto *a, auto *b) {
                    return times.value(a) > times.value(b);
                });
                QStringList items;
                for (const auto *skill : std::as_const(definitions)) {
                    if (items.size() == count) break;
                    items << skill->objectName() + '=' + QString::number(times.value(skill) / divisor);
                }
                return items.join(',');
            };
            qInfo().noquote() << "OPENING_MOVE_PROFILE" << int(event) << moveNumber
                << "ms" << clock.elapsed() << "events" << thread->m_dispatchBudget.events()
                << "steps" << thread->m_dispatchBudget.steps()
                << "record_us" << top(timings.records, 8, 1000) << "candidate_us" << top(timings.candidates, 8, 1000);
            qInfo().noquote() << "OPENING_MOVE_PHASES" << int(event) << moveNumber
                << "sort_us" << timings.sortNs / 1000 << "sync_us" << timings.syncNs / 1000
                << "v2_us" << timings.v2Ns / 1000 << "main_us" << timings.mainNs / 1000
                << "event_us" << timings.eventNs / 1000 << "filter_us" << timings.filterNs / 1000
                << "selections" << top(timings.selected, 16, 1);
            if (event == CardsMoveOneTime)
                qInfo().noquote() << "OPENING_AI_MOVES" << moveNumber
                    << "recipient_ms" << timings.recipientNs / 1000000 << "recipients" << timings.recipientCalls
                    << "observer_ms" << timings.observerNs / 1000000 << "observers" << timings.observerCalls;
            if (moveNumber == 1 || moveNumber % 100 == 0 || moveNumber == 25 || moveNumber == moves.size()) {
                QStringList steps;
                for (int index = 0; index < NumOfEvents; ++index) {
                    const auto value = thread->m_openingSteps[index];
                    if (value) steps << QString::number(index) + '=' + QString::number(value);
                }
                qInfo().noquote() << "OPENING_EVENT_STEPS" << int(event) << moveNumber << steps.join(',');
            }
            if (moveNumber == 25) {
                qInfo().noquote() << "OPENING_MOVE_RECORDS" << int(event) << top(timings.records, 128, 1000);
                qInfo().noquote() << "OPENING_MOVE_CANDIDATES" << int(event) << top(timings.candidates, 256, 1000);
            }
        }
    }
    return result;
}

QList<CardsMoveOneTimeStruct> CardMovementService::beforeMoves(
    const QList<CardsMoveOneTimeStruct> &moves)
{
    QList<CardsMoveOneTimeStruct> result;
    auto cleanup = qScopeGuard([&]() { reconcilePendingPiles(moves, {}); });
    result = triggerSingleMoves(BeforeCardsMove, triggerMoveBatch(BeforeCardsMoveBatch, moves));
    reconcilePendingPiles(moves, result);
    cleanup.dismiss();
    return result;
}

static bool hasPendingPile(const QList<CardsMoveOneTimeStruct> &moves)
{
    return std::any_of(moves.cbegin(), moves.cend(), [](const auto &move) {
        return move.to && move.to_place == Player::PlaceSpecial && !move.to_pile_name.isEmpty();
    });
}

void CardMovementService::reconcilePendingPiles(
    const QList<CardsMoveOneTimeStruct> &before,
    const QList<CardsMoveOneTimeStruct> &after)
{
    // Most moves never reserve a private pile. For the ones that do, match
    // the exact (destination, pile, id) rather than rescanning all replacements.
    if (!hasPendingPile(before)) return;
    QHash<QPair<Player *, QString>, QSet<int>> retained;
    for (const auto &replacement : after) {
        if (!replacement.to || replacement.to_place != Player::PlaceSpecial
            || replacement.to_pile_name.isEmpty()) continue;
        auto &ids = retained[qMakePair(replacement.to, replacement.to_pile_name)];
        for (int id : replacement.card_ids) ids.insert(id);
    }
    for (const CardsMoveOneTimeStruct &move : before) {
        if (!move.to || move.to_place != Player::PlaceSpecial || move.to_pile_name.isEmpty()) continue;
        const auto kept = retained.constFind(qMakePair(move.to, move.to_pile_name));
        for (int i = 0; i < move.card_ids.size(); ++i) {
            const int id = move.card_ids[i];
            if (kept != retained.cend() && kept->contains(id)) continue;
            // Never erase a real private-pile card moved by a nested callback.
            // A pre-reserved second pile is distinguished from its source pile.
            if (getCardOwner(id) == move.to && getCardPlace(id) == Player::PlaceSpecial) {
                const QString sourcePile = move.from_pile_names.value(i);
                const bool stillAtOtherSource = move.from == move.to
                    && move.from_places.value(i) == Player::PlaceSpecial
                    && sourcePile != move.to_pile_name && move.to->getPile(sourcePile).contains(id);
                if (!stillAtOtherSource) continue;
            }
            move.to->setPileCardPresent(move.to_pile_name, id, false);
        }
    }
}

QVariant CardMovementService::afterMoves(QList<CardsMoveOneTimeStruct> moves, const QElapsedTimer *initialHandTimer)
{
    // The existing room profiler is cumulative. Bracket just the initial hand
    // so startup and subsequent AI decisions can be excluded from the counts.
    const bool traceDispatch = initialHandTimer && Config.value("RoomThreadPerfTrace", false).toBool();
    const auto logDispatch = [&](const char *boundary) {
        const auto profile = m_room.getThread()->triggerDispatchProfile();
        qWarning().noquote() << "[INITIAL_HAND_DISPATCH]" << boundary
            << QJsonDocument::fromVariant(profile).toJson(QJsonDocument::Compact);
    };
    if (traceDispatch) logDispatch("begin");
    QMap<int, EquipmentMoveSource> equipmentSourcesBefore;
    for (const CardsMoveOneTimeStruct &move : moves)
        for (auto it = move.m_equipmentSourcesBefore.cbegin(); it != move.m_equipmentSourcesBefore.cend(); ++it)
            equipmentSourcesBefore.insert(it.key(), it.value());
    const qint64 preStart = initialHandTimer ? initialHandTimer->nsecsElapsed() : 0;
    moves = triggerMoveBatch(PreCardsMoveBatch, moves);
    const qint64 preEnd = initialHandTimer ? initialHandTimer->nsecsElapsed() : 0;
    // Batch observers may rebuild the payload; committed provenance is native.
    for (CardsMoveOneTimeStruct &move : moves) {
        move.m_equipmentSourcesBefore.clear();
        for (int id : move.card_ids)
            if (equipmentSourcesBefore.contains(id))
                move.m_equipmentSourcesBefore.insert(id, equipmentSourcesBefore.value(id));
    }
    const auto groups = moves.size();
    const qint64 singleStart = initialHandTimer ? initialHandTimer->nsecsElapsed() : 0;
    moves = triggerSingleMoves(CardsMoveOneTime, moves);
    const qint64 singleEnd = initialHandTimer ? initialHandTimer->nsecsElapsed() : 0;
    QVariant result = moveDataValue(triggerMoveBatch(CardsMoveBatch, moves));
    if (initialHandTimer) {
        const qint64 batchEnd = initialHandTimer->nsecsElapsed();
        qWarning().noquote() << "[INITIAL_HAND_STAGES] groups" << groups
            << "pre_batch_ns" << preEnd - preStart << "single_ns" << singleEnd - singleStart
            << "post_batch_ns" << batchEnd - singleEnd;
        if (traceDispatch) logDispatch("end");
    }
    return result;
}

QVariant CardMovementService::moveCardsSub(QList<CardsMoveStruct> cardsMoves,
                                           bool visible, bool guanxing)
{
    cardsMoves = normalizeMoves(cardsMoves);
    if (cardsMoves.isEmpty()) return QVariantList();
    // The permission filter never removes PlaceSpecial reservations. The first
    // operation that may change them is beforeMoves(), which reconciles them
    // even on cancellation. Avoid two extra merges just to compare identical piles.
    for (CardsMoveStruct &move : cardsMoves) {
        if (!move.from) continue;
        const bool take = move.to_place == Player::PlaceHand;
        if (!take && move.to_place != Player::PlaceEquip && move.to_place != Player::PlaceDelayedTrick
            && move.to_place != Player::PlaceJudge) continue;
        move.card_ids.removeIf([&](int id) {
            return take ? !move.from->canGet(move.from, id) : !move.from->canMove(move.from, id);
        });
    }
    cardsMoves.removeIf([](const CardsMoveStruct &move) { return move.card_ids.isEmpty(); });
    if (cardsMoves.isEmpty()) return QVariantList();

    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, cardsMoves),
        m_room.historyRecordingEnabled());
    const QList<CardsMoveOneTimeStruct> moveOneTimes = beforeMoves(mergeMoves(cardsMoves));
    cardsMoves = splitMoves(moveOneTimes);
    if (cardsMoves.isEmpty()) {
        historyGuard.finish(QStringLiteral("cancelled"));
        return QVariantList();
    }

    return commitMoves(cardsMoves, visible, guanxing, historyGuard);
}

QVariant CardMovementService::commitMoves(QList<CardsMoveStruct> cardsMoves,
                                      bool visible, bool guanxing,
                                      ResolutionHistoryEventGuard &historyGuard,
                                      bool notify,
                                      const QMap<int, CardsMoveStruct> *origins,
                                      const std::function<void()> &notifyGain,
                                      const std::function<void(int)> &insertIntoDrawPile)
{
    QVariant result;
    {
        RoomThread::NativeCommitScope commit(*m_room.getThread());
        result = commitMovesInternal(cardsMoves, visible, guanxing, historyGuard,
                                     notify, origins, notifyGain, insertIntoDrawPile);
    }
    m_room.getThread()->checkCascadeCancellation();
    return result;
}

QVariant CardMovementService::commitMovesInternal(QList<CardsMoveStruct> cardsMoves,
                                      bool visible, bool guanxing,
                                      ResolutionHistoryEventGuard &historyGuard,
                                      bool notify,
                                      const QMap<int, CardsMoveStruct> *origins,
                                      const std::function<void()> &notifyGain,
                                      const std::function<void(int)> &insertIntoDrawPile)
{
    // Temporary 10P diagnosis: bracket the initial hand move and luck-card gate.
    const bool lagProbe = qgetenv("QSAN_10P_LAG_PROBE") == "1"
        && !cardsMoves.isEmpty()
        && cardsMoves.first().reason.m_skillName == "InitialHandCards";
    QElapsedTimer lagTimer;
    if (lagProbe) {
        lagTimer.start();
        qWarning().noquote() << "[LAG_PROBE] begin initial_hand commit";
    }
    const auto lagGuard = qScopeGuard([&]() {
        if (lagProbe)
            qWarning().noquote() << "[LAG_PROBE] end initial_hand commit"
                                 << lagTimer.elapsed() << "ms";
    });
    // Capture values before removeCard/onUninstall or wrapped-card filtering.
    // Each commit owns its snapshots, so nested moves cannot overwrite them.
    const auto cardsBefore = snapshotCardsBeforeMove(m_room, cardsMoves);
    const auto optionalCallback = [&](const std::function<void()> &callback) {
        if (RoomThread *thread = m_room.getThread()) return thread->invokeStructuralCallback(callback);
        callback();
        return true;
    };
    QMap<int, EquipmentMoveSource> equipmentSourcesBefore;
    for (const CardsMoveStruct &move : cardsMoves) {
        if (!move.from || move.from_place != Player::PlaceEquip) continue;
        for (int id : move.card_ids) {
            const Card *card = Sanguosha->getCard(id);
            // A pre-move callback can move the card before this outer commit.
            // Freeze only equipment still physically held at the claimed origin.
            if (!card || card->getTypeId() != Card::TypeEquip
                || m_room.getCardOwner(id) != move.from || m_room.getCardPlace(id) != Player::PlaceEquip) continue;
            const Player *beneficiary = m_room.getEquipAreaBeneficiary(move.from);
            const auto *equip = qobject_cast<const EquipCard *>(card->getRealCard());
            if (!beneficiary || !equip) continue;
            const int slot = equip->location();
            const bool slotAvailable = move.from->hasEquipArea(slot)
                || move.from->getMark(QStringLiteral("IgnoreArea%1").arg(slot)) > 0;
            const bool effective = slotAvailable && beneficiary->isAlive()
                && !beneficiary->isEquipsNullified(equip, nullptr, move.from);
            equipmentSourcesBefore.insert(id, {move.from->objectName(), equip->objectName(),
                                                 beneficiary->objectName(), effective});
        }
    }
    for (const CardsMoveStruct &move : cardsMoves) {
        if (!move.from || move.from_place != Player::PlaceHand) continue;
        for (int id : move.card_ids) {
            const Card *card = m_room.getCard(id);
            if (card && card->isLinkedCard() && card->hasFlag(QStringLiteral("visible"))
                && getCardOwner(id) == move.from && getCardPlace(id) == Player::PlaceHand)
                m_room.notifyLinkedHandCard(static_cast<const ServerPlayer *>(move.from), id, false);
        }
    }
    if (notify) notifyCanonicalMoves(m_room, true, cardsMoves, visible);
    foreach (CardsMoveStruct move, cardsMoves) {
        foreach (int id, move.card_ids) {
            if (move.from) move.from->removeCard(id, move.from_place);
            switch (move.from_place) {
            case Player::DiscardPile:
                m_discardPile->removeAll(id);
                break;
            case Player::DrawPile:
            case Player::DrawPileBottom:
                m_drawPile->removeAll(id);
                break;
            case Player::PlaceSpecial:
                m_tableCards.removeAll(id);
                break;
            default:
                break;
            }
            setCardMapping(id, static_cast<ServerPlayer *>(move.to), move.to_place);
        }
        m_room.updateCardsChange(canonicalMove(move));
    }

    if (notify) notifyCanonicalMoves(m_room, false, cardsMoves, visible);
    else if (notifyGain) notifyGain();
    foreach (CardsMoveStruct move, cardsMoves) {
        foreach (int id, move.card_ids) {
            m_room.clearCardTip(id);
            if (visible)
                m_room.setCardFlag(id, "visible");
            else if (move.from_place != Player::DrawPile)
                m_room.setCardFlag(id, "-visible");
            if (move.to) {
                if (move.to_place == Player::PlaceSpecial && !move.to_pile_name.isEmpty())
                    move.to->setPileCardPresent(move.to_pile_name, id, true);
                CardsMoveStruct factMove = move;
                factMove.card_ids = QList<int>() << id;
                // addCard invokes this after Player::addCard has installed the
                // authoritative owner mapping and before EquipCard::onInstall.
                static_cast<ServerPlayer *>(move.to)->addCard(id, move.to_place, [this, &historyGuard, &cardsBefore, factMove]() {
                    appendMoveHistoryFacts(m_room, historyGuard,
                                           QList<CardsMoveStruct>() << factMove, cardsBefore);
                });
                const Card *card = m_room.getCard(id);
                if (move.to_place == Player::PlaceHand && card && card->isLinkedCard()
                    && getCardOwner(id) == move.to && getCardPlace(id) == Player::PlaceHand) {
                    auto *owner = static_cast<ServerPlayer *>(move.to);
                    const bool publicHandCard = card->hasFlag(QStringLiteral("visible"));
                    m_room.notifyLinkedHandCard(owner, id, publicHandCard, publicHandCard ? nullptr : owner);
                }
            }
            switch (move.to_place) {
            case Player::DiscardPile:
                m_discardPile->prepend(id);
                break;
            case Player::DrawPile:
                if (insertIntoDrawPile) insertIntoDrawPile(id);
                else m_drawPile->prepend(id);
                break;
            case Player::DrawPileBottom:
                m_drawPile->append(id);
                break;
            case Player::PlaceSpecial:
                m_tableCards.append(id);
                break;
            default:
                break;
            }
        }
        // Pile and table mutations have no owner callback; record them after
        // the physical destination mutation. Owner moves were recorded by
        // addCard's afterMutation callback above.
        if (!move.to)
            appendMoveHistoryFacts(m_room, historyGuard,
                                   QList<CardsMoveStruct>() << move, cardsBefore);
        if (move.from_place == Player::DrawPile
            || canonicalPlace(move.to_place) == Player::DrawPile) {
            m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
            if (guanxing && canonicalPlace(move.to_place) == Player::DrawPile) {
                ServerPlayer *from = m_room.findChild<ServerPlayer *>(
                    move.reason.m_playerId);
                if (!from) from = static_cast<ServerPlayer *>(move.from);
                if (from && from->isAlive()) {
                    optionalCallback([&] { m_room.askForGuanxing(from,
                        getNCards(move.card_ids.length(), false, move.to_place != Player::DrawPileBottom),
                        move.to_place == Player::DrawPileBottom ? Room::GuanxingDownOnly : Room::GuanxingUpOnly,
                        false); });
                }
            }
        }
    }

    if (cardsMoves.first().reason.m_skillName == "InitialHandCards"
        && cardsMoves.first().reason.m_reason == CardMoveReason::S_REASON_DRAW)
        optionalCallback([&] { m_room.askForLuckCard(cardsMoves); });
    if (lagProbe)
        qWarning().noquote() << "[LAG_PROBE] after luck_card"
                             << lagTimer.elapsed() << "ms";

    QList<int> selectedToDiscard;
    QSet<int> processedIds;
    QList<CardsMoveStruct> invalidEquipMoves;
    foreach (CardsMoveStruct move, cardsMoves) {
        if (move.to_place != Player::PlaceEquip || !move.to) continue;
        ServerPlayer *target = static_cast<ServerPlayer *>(move.to);
        foreach (int id, move.card_ids) {
            if (processedIds.contains(id)) continue;
            const Card *card = Sanguosha->getCard(id);
            const EquipCard *equip = qobject_cast<const EquipCard *>(card->getRealCard());
            if (!equip) continue;

            const QList<int> occupyingSlots = equip->getOccupyLocations();
            foreach (int slot, occupyingSlots) {
                if (!target->hasEquipArea(slot)) {
                    const QMap<int, QVariantMap> removalBefore{{id, m_room.historyCardSnapshot(Sanguosha->getCard(id))}};
                    target->removeCard(id, Player::PlaceEquip);
                    m_discardPile->prepend(id);
                    setCardMapping(id, nullptr, Player::DiscardPile);
                    // from must be the original equipment zone so the client can match loseCards with CardItem.
                    invalidEquipMoves << CardsMoveStruct(id, target, nullptr,
                        Player::PlaceEquip, Player::DiscardPile,
                        CardMoveReason(CardMoveReason::S_REASON_CHANGE_EQUIP,
                                       target->objectName(), QString(),
                                       "change equip"));
                    appendMoveHistoryFacts(m_room, historyGuard,
                                           QList<CardsMoveStruct>()
                                           << invalidEquipMoves.last(), removalBefore);
                    processedIds.insert(id);
                    break;
                }

                QList<const Card *> slotEquips;
                foreach (const Card *equippedCard, target->getEquips()) {
                    const EquipCard *equipped = qobject_cast<const EquipCard *>(
                        equippedCard->getRealCard());
                    if (equipped && equipped->getOccupyLocations().contains(slot))
                        slotEquips << equippedCard;
                }
                if (slotEquips.length() <= target->getEquipArea(slot)) continue;

                QList<int> equipIds;
                foreach (const Card *equippedCard, slotEquips) {
                    if (!selectedToDiscard.contains(equippedCard->getId()))
                        equipIds << equippedCard->getId();
                }

                if (equipIds.isEmpty()) {
                    const QMap<int, QVariantMap> removalBefore{{id, m_room.historyCardSnapshot(Sanguosha->getCard(id))}};
                    target->removeCard(id, Player::PlaceEquip);
                    m_discardPile->prepend(id);
                    setCardMapping(id, nullptr, Player::DiscardPile);
                    // from must be the original equipment zone so the client can match loseCards with CardItem.
                    invalidEquipMoves << CardsMoveStruct(id, target, nullptr,
                        Player::PlaceEquip, Player::DiscardPile,
                        CardMoveReason(CardMoveReason::S_REASON_CHANGE_EQUIP,
                                       target->objectName(), QString(),
                                       "change equip"));
                    appendMoveHistoryFacts(m_room, historyGuard,
                                           QList<CardsMoveStruct>()
                                           << invalidEquipMoves.last(), removalBefore);
                    processedIds.insert(id);
                } else if (equipIds.length() == 1) {
                    const int cardId = equipIds.first();
                    selectedToDiscard.append(cardId);
                    const QMap<int, QVariantMap> removalBefore{{cardId, m_room.historyCardSnapshot(Sanguosha->getCard(cardId))}};
                    target->removeCard(cardId, Player::PlaceEquip);
                    m_discardPile->prepend(cardId);
                    setCardMapping(cardId, nullptr, Player::DiscardPile);
                    invalidEquipMoves << CardsMoveStruct(cardId, target, nullptr,
                        Player::PlaceEquip, Player::DiscardPile,
                        CardMoveReason(CardMoveReason::S_REASON_CHANGE_EQUIP,
                                       target->objectName(), QString(),
                                       "change equip"));
                    appendMoveHistoryFacts(m_room, historyGuard,
                                           QList<CardsMoveStruct>()
                                           << invalidEquipMoves.last(), removalBefore);
                } else {
                    int cardId = equipIds.first();
                    const bool choiceCompleted = optionalCallback([&] { cardId = m_room.askForCardChosen(
                        target, target, "e",
                        "@replace-equip:" + QString::number(slot), false,
                        Card::MethodDiscard, QList<int>()); });
                    // After an interrupted optional choice, finish the physical
                    // slot constraint using its stable native order.
                    if (!choiceCompleted) {
                        // The choice callback may have committed another move
                        // before cancellation. Re-read the physical slot instead
                        // of discarding a card now awarded to a stable zone.
                        QList<int> currentSlotIds;
                        for (const Card *current : target->getEquips()) {
                            const auto *currentEquip = qobject_cast<const EquipCard *>(current->getRealCard());
                            const int currentId = current->getEffectiveId();
                            if (currentEquip && currentEquip->getOccupyLocations().contains(slot)
                                && m_room.getCardOwner(currentId) == target
                                && m_room.getCardPlace(currentId) == Player::PlaceEquip)
                                currentSlotIds << currentId;
                        }
                        if (currentSlotIds.size() <= target->getEquipArea(slot)) continue;
                        cardId = -1;
                        for (int currentId : currentSlotIds)
                            if (!selectedToDiscard.contains(currentId)) { cardId = currentId; break; }
                    }
                    if ((choiceCompleted ? cardId > 0 : cardId >= 0)
                        && !selectedToDiscard.contains(cardId)) {
                        selectedToDiscard.append(cardId);
                        const QMap<int, QVariantMap> removalBefore{{cardId, m_room.historyCardSnapshot(Sanguosha->getCard(cardId))}};
                        target->removeCard(cardId, Player::PlaceEquip);
                        m_discardPile->prepend(cardId);
                        setCardMapping(cardId, nullptr, Player::DiscardPile);
                        invalidEquipMoves << CardsMoveStruct(cardId, target, nullptr,
                            Player::PlaceEquip, Player::DiscardPile,
                            CardMoveReason(CardMoveReason::S_REASON_CHANGE_EQUIP,
                                           target->objectName(), QString(),
                                           "change equip"));
                        appendMoveHistoryFacts(m_room, historyGuard,
                                               QList<CardsMoveStruct>()
                                               << invalidEquipMoves.last(), removalBefore);
                    }
                }
            }
        }
    }
    if (!invalidEquipMoves.isEmpty()) {
        // These messages must be paired: GET alone leaves moveId at -1 and makes client getCards call takeFirst on an empty stash.
        m_room.notifyMoveCards(true, invalidEquipMoves, true);
        m_room.notifyMoveCards(false, invalidEquipMoves, true);
    }

    foreach (CardsMoveStruct move, cardsMoves) {
        if (move.to_place == Player::PlaceEquip && move.to) {
            ServerPlayer *target = static_cast<ServerPlayer *>(move.to);
            if (target) target->refreshUIState();
        }
        if (move.from_place == Player::PlaceEquip
            && move.from && move.from != move.to) {
            ServerPlayer *source = static_cast<ServerPlayer *>(move.from);
            if (source) source->refreshUIState();
        }
    }

    m_room.m_runtime->advanceStateRevision(RoomRuntime::CardsMoved);
    // Check the submitted IDs before any post-move skill can transfer cards.
    // Emit only counts. Later transfers must not rewrite this observation.
    if (m_openingSubmissions && m_room.getThread()->event_stack.size() == 1
        && m_room.getThread()->event_stack.constFirst().event() == GameReady
        && !m_room.getThread()->suppressOptionalDispatch() && !m_room.getThread()->isCascadeCancelled()) {
        QSet<const Player *> seats;
        QSet<int> unique;
        int submitted = 0, matched = 0, exact = 0;
        for (const auto &move : *m_openingSubmissions) {
            const auto *seat = static_cast<const ServerPlayer *>(move.to);
            if (!seat) continue;
            seats.insert(seat);
            const auto hand = seat->handCards();
            int owned = 0;
            for (int id : move.card_ids) {
                ++submitted;
                unique.insert(id);
                if (m_room.getCardOwner(id) == seat && m_room.getCardPlace(id) == Player::PlaceHand
                    && hand.contains(id)) ++owned;
            }
            matched += owned;
            if (owned > 0 && owned == move.card_ids.size() && owned == hand.size()) ++exact;
        }
        qInfo() << "OPENING_COMMIT" << seats.size() << "groups" << m_openingSubmissions->size()
                << "submitted" << submitted << "unique" << unique.size()
                << "owned" << matched << "exact" << exact;
        m_room.getThread()->profileOpeningHistory("commit");
    }
    const qint64 mergeStart = lagProbe ? lagTimer.nsecsElapsed() : 0;
    QList<CardsMoveOneTimeStruct> moveOneTimes = mergeMoves(cardsMoves);
    if (lagProbe)
        qWarning().noquote() << "[INITIAL_HAND_STAGES] merge_ns" << lagTimer.nsecsElapsed() - mergeStart;
    for (CardsMoveOneTimeStruct &moveOneTime : moveOneTimes) {
        if (origins) retainMoveOrigin(moveOneTime, *origins);
        for (int id : moveOneTime.card_ids)
            if (equipmentSourcesBefore.contains(id))
                moveOneTime.m_equipmentSourcesBefore.insert(id, equipmentSourcesBefore.value(id));
    }
    return afterMoves(moveOneTimes, lagProbe ? &lagTimer : nullptr);
}

void CardMovementService::moveCards(QList<CardsMoveStruct> cardsMoves,
                                    bool visible, bool enforceOrigin)
{
    cardsMoves = normalizeMoves(cardsMoves);
    if (cardsMoves.isEmpty()) return;
    QMap<int, CardsMoveStruct> origins;
    for (const CardsMoveStruct &move : cardsMoves)
        for (int id : move.card_ids) origins.insert(id, move);
    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, cardsMoves), m_room.historyRecordingEnabled());

    // Exchange losses resolve before either side gains cards. Keep the eventual
    // destination private in the wire pair, while skills see the table phase.
    const QList<CardsMoveOneTimeStruct> requestedMoves = mergeMoves(cardsMoves);
    const QList<CardsMoveStruct> originalGroups = splitMoves(requestedMoves);
    QList<CardsMoveOneTimeStruct> oneTimes;
    QList<CardsMoveOneTimeStruct> prepared;
    {
        const auto cleanup = qScopeGuard([&]() { reconcilePendingPiles(requestedMoves, prepared); });
        oneTimes = triggerMoveBatch(BeforeCardsMoveBatch, requestedMoves);
        for (CardsMoveOneTimeStruct move : oneTimes) {
            retainMoveOrigin(move, origins);
            Player *destination = move.to;
            const Player::Place destinationPlace = move.to_place;
            move.to = nullptr;
            move.to_place = Player::PlaceTable;
            QList<CardsMoveOneTimeStruct> parts = triggerSingleMoves(BeforeCardsMove, {move});
            for (CardsMoveOneTimeStruct &part : parts) {
                part.to = destination;
                part.to_place = destinationPlace;
            }
            prepared << parts;
        }
    }
    cardsMoves = splitMoves(prepared);
    if (cardsMoves.isEmpty()) {
        historyGuard.finish(QStringLiteral("cancelled"));
        return;
    }
    // A batch hook may introduce additional cards (for example equipment
    // replacement); those cards need their own origin during the table phase.
    for (const CardsMoveStruct &move : cardsMoves)
        for (int id : move.card_ids)
            if (!origins.contains(id)) origins.insert(id, move);
    const auto cleanupPiles = qScopeGuard([&]() { reconcilePendingPiles(prepared, {}); });
    QList<CardsMoveStruct> losses = cardsMoves;
    for (CardsMoveStruct &move : losses) {
        move.to = nullptr;
        move.to_player_name.clear();
        move.to_place = Player::PlaceTable;
        move.to_pile_name.clear();
    }
    QList<QList<CardsMoveStruct>> pendingNotifications;
    QSet<int> announcedIds;
    QSet<int> initialIds;
    bool lossesMapped = false;
    QMap<int, CardsMoveStruct> plannedGains;
    const auto closePendingNotifications = [&]() {
        // Room's move IDs form a stack. Preserve every original group's slot
        // and order; RoomScene consumes one whole stash entry for each GET.
        while (!pendingNotifications.isEmpty()) {
            const QList<CardsMoveStruct> originsForBatch = pendingNotifications.takeLast();
            QList<CardsMoveStruct> completions;
            QList<CardsMoveStruct> restarted;
            for (const CardsMoveStruct &origin : originsForBatch) {
                QList<CardsMoveStruct> parts;
                for (int id : origin.card_ids) {
                    CardsMoveStruct completion = origin;
                    completion.card_ids = {id};
                    completion.to = getCardOwner(id);
                    completion.to_player_name = completion.to ? completion.to->objectName() : QString();
                    completion.to_place = getCardPlace(id);
                    completion.to_pile_name = completion.to && completion.to_place == Player::PlaceSpecial
                        ? completion.to->getPileName(id) : QString();
                    const CardsMoveStruct expected = plannedGains.value(id);
                    const bool atPlannedDestination = plannedGains.contains(id)
                        && completion.to == expected.to && completion.to_place == canonicalPlace(expected.to_place);
                    // The callback runs after ownership mapping but before
                    // private-pile membership/addCard installs the destination.
                    if (atPlannedDestination) {
                        completion.to_pile_name = expected.to_pile_name;
                        completion.reason = expected.reason;
                    }
                    const bool atOriginalSource = completion.to == origin.from
                        && completion.to_place == canonicalPlace(origin.from_place)
                        && completion.to_pile_name == origin.from_pile_name
                        && (!lossesMapped || !initialIds.contains(id));
                    const bool awaitingGain = !completion.to && completion.to_place == Player::PlaceTable;
                    // Nested moves already notified their destination. Retire
                    // those original animations without adding cards twice.
                    if (atPlannedDestination || atOriginalSource || awaitingGain) parts << completion;
                }
                bool sameGroup = !parts.isEmpty() && parts.size() == origin.card_ids.size();
                for (const CardsMoveStruct &part : parts) {
                    if (part.to != parts.first().to || part.to_place != parts.first().to_place
                        || part.to_pile_name != parts.first().to_pile_name
                        || !(part.reason == parts.first().reason)
                        || ignoresMoveAnimation(part) != ignoresMoveAnimation(origin)) {
                        sameGroup = false;
                        break;
                    }
                }
                if (sameGroup) {
                    CardsMoveStruct completion = parts.first();
                    completion.card_ids = origin.card_ids;
                    completions << completion;
                } else {
                    CardsMoveStruct retired = origin;
                    retired.card_ids.clear();
                    completions << retired;
                    // A partial group cannot reuse anonymous (-1) card items:
                    // the renderer cannot distinguish which unknown IDs left.
                    // Close its original shape, then create fully paired moves
                    // from the exchange's intermediate table to final zones.
                    for (CardsMoveStruct part : parts) {
                        part.from = nullptr;
                        part.from_player_name.clear();
                        part.from_place = Player::PlaceTable;
                        part.from_pile_name.clear();
                        restarted << part;
                    }
                }
            }
            notifyCanonicalMoves(m_room, false, completions, visible);
            if (!restarted.isEmpty()) {
                notifyCanonicalMoves(m_room, true, restarted, visible);
                notifyCanonicalMoves(m_room, false, restarted, visible);
            }
        }
    };
    const auto closeInterruptedPairs = qScopeGuard(closePendingNotifications);
    const auto announceMoves = [&](const QList<CardsMoveStruct> &moves) {
        QList<CardsMoveStruct> batch;
        for (CardsMoveStruct move : moves) {
            const QList<int> ids = move.card_ids;
            move.card_ids.clear();
            for (int id : ids) {
                if (announcedIds.contains(id)) continue;
                move.card_ids << id;
                announcedIds.insert(id);
            }
            if (!move.card_ids.isEmpty()) batch << move;
        }
        if (batch.isEmpty()) return;
        pendingNotifications << batch;
        notifyCanonicalMoves(m_room, true, batch, visible);
    };
    // Keep each original source group intact even when hooks split its gains.
    // The client recognizes whole-hand exchanges from the initial loss group;
    // cancelled cards must not count toward that exchange. Hook-added cards are
    // announced afterwards from their actual source and deduplicated normally.
    QSet<int> survivingIds;
    for (const CardsMoveStruct &move : cardsMoves)
        for (int id : move.card_ids) survivingIds.insert(id);
    QList<CardsMoveStruct> initialGroups;
    for (CardsMoveStruct move : originalGroups) {
        const QList<int> ids = move.card_ids;
        move.card_ids.clear();
        for (int id : ids)
            if (survivingIds.contains(id)) move.card_ids << id;
        if (!move.card_ids.isEmpty()) initialGroups << move;
    }
    announceMoves(initialGroups);
    announceMoves(cardsMoves);
    initialIds = announcedIds;
    commitMoves(losses, visible, false, historyGuard, false, &origins,
                [&]() { lossesMapped = true; });

    QList<CardsMoveStruct> gains;
    for (CardsMoveStruct move : cardsMoves) {
        // Loss triggers may already have obtained a card. Do not steal it back.
        move.card_ids.removeIf([&](int id) {
            return getCardOwner(id) || getCardPlace(id) != Player::PlaceTable;
        });
        if (move.card_ids.isEmpty()) continue;
        move.from_place = Player::PlaceTable;
        move.from_pile_name.clear();
        if (enforceOrigin && move.to && !move.to->isAlive()) {
            move.to = nullptr;
            move.to_player_name.clear();
            move.to_place = Player::DiscardPile;
            move.to_pile_name.clear();
        }
        gains << move;
    }
    // Only a reservation needs a preview. Cancellation can notify observers,
    // so the gain event still takes its action order after that notification.
    if (hasPendingPile(prepared))
        reconcilePendingPiles(prepared, mergeMoves(gains));
    oneTimes = mergeMoves(gains);
    for (CardsMoveOneTimeStruct &move : oneTimes) {
        retainMoveOrigin(move, origins);
    }
    gains = splitMoves(beforeMoves(oneTimes));
    for (const CardsMoveStruct &gain : gains) {
        for (int id : gain.card_ids) {
            plannedGains.insert(id, gain);
            if (!origins.contains(id)) origins.insert(id, gain);
        }
    }
    // Newly introduced gain cards were never in the original loss batch. Open
    // their own pairs before removing them from their actual source zones.
    announceMoves(gains);
    if (gains.isEmpty()) closePendingNotifications();
    else commitMoves(gains, visible, false, historyGuard, false, &origins, closePendingNotifications);
}

void CardMovementService::moveCardsToEndOfDrawpile(ServerPlayer *player,
                                                   QList<int> cardIds,
                                                   const QString &skillName,
                                                   bool visible, bool guanxing)
{
    if (cardIds.isEmpty()) return;
    QList<CardsMoveStruct> moves;
    moves << CardsMoveStruct(cardIds, nullptr, Player::DrawPileBottom,
        CardMoveReason(CardMoveReason::S_REASON_PUT_END,
                       player->objectName(), skillName, ""));
    moves = normalizeMoves(moves);
    if (moves.isEmpty()) return;

    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, moves),
        m_room.historyRecordingEnabled());
    QList<CardsMoveOneTimeStruct> moveOneTimes = beforeMoves(mergeMoves(moves));
    moves = splitMoves(moveOneTimes);
    if (moves.isEmpty()) {
        historyGuard.finish(QStringLiteral("cancelled"));
        return;
    }

    commitMoves(moves, visible, guanxing, historyGuard);
}

void CardMovementService::moveCardsInToDrawpile(ServerPlayer *player,
                                                const Card *card,
                                                const QString &skillName,
                                                int n, bool visible)
{
    QList<int> cardIds;
    if (card->isVirtualCard())
        cardIds = card->getSubcards();
    else
        cardIds << card->getId();
    moveCardsInToDrawpile(player, cardIds, skillName, n, visible);
}

void CardMovementService::moveCardsInToDrawpile(ServerPlayer *player, int cardId,
                                                const QString &skillName,
                                                int n, bool visible)
{
    moveCardsInToDrawpile(player, QList<int>() << cardId,
                          skillName, n, visible);
}

void CardMovementService::moveCardsInToDrawpile(ServerPlayer *player,
                                                QList<int> cardIds,
                                                const QString &skillName,
                                                int n, bool visible)
{
    if (n <= 0) n = qsanRandomBounded(m_drawPile->length()) + 1;
    if (n >= m_drawPile->length()) {
        moveCardsToEndOfDrawpile(player, cardIds, skillName, visible, false);
        return;
    }

    QList<CardsMoveStruct> moves;
    moves << CardsMoveStruct(cardIds, nullptr, Player::DrawPile,
        CardMoveReason(CardMoveReason::S_REASON_SHUFFLE,
                       player->objectName(), skillName, ""));
    moves = normalizeMoves(moves);
    if (moves.isEmpty()) return;

    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, moves),
        m_room.historyRecordingEnabled());
    QList<CardsMoveOneTimeStruct> moveOneTimes = beforeMoves(mergeMoves(moves));
    moves = splitMoves(moveOneTimes);
    if (moves.isEmpty()) {
        historyGuard.finish(QStringLiteral("cancelled"));
        return;
    }

    // Reuse the same commit path when a hook redirects some inserted cards.
    commitMoves(moves, visible, false, historyGuard, true, nullptr, {},
        [this, n](int id) { m_drawPile->insert(qBound(0, n - 1, int(m_drawPile->length())), id); });
}

void CardMovementService::shuffleIntoDrawPile(ServerPlayer *player,
                                              QList<int> cardIds,
                                              const QString &skillName,
                                              bool visible)
{
    QList<CardsMoveStruct> moves;
    moves << CardsMoveStruct(cardIds, nullptr, Player::DrawPile,
        CardMoveReason(CardMoveReason::S_REASON_SHUFFLE,
                       player ? player->objectName() : "", skillName, ""));
    moves = normalizeMoves(moves);
    if (moves.isEmpty()) return;

    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, moves),
        m_room.historyRecordingEnabled());
    QList<CardsMoveOneTimeStruct> moveOneTimes = beforeMoves(mergeMoves(moves));
    moves = splitMoves(moveOneTimes);
    if (moves.isEmpty()) {
        historyGuard.finish(QStringLiteral("cancelled"));
        return;
    }

    commitMoves(moves, visible, false, historyGuard, true, nullptr, {},
        [this](int id) { m_drawPile->insert(qsanRandomBounded(qMax(1, int(m_drawPile->length()))), id); });
}

void CardMovementService::removeDerivativeCards()
{
    QList<int> derivativeIds;
    foreach (int id, *m_drawPile) {
        const Card *card = Sanguosha->getEngineCard(id);
        if (card->objectName().startsWith("_")
            || card->property("DerivativeCard").toBool())
            derivativeIds << id;
    }
    if (derivativeIds.isEmpty()) {
        m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
        return;
    }

    QList<CardsMoveStruct> historyMoves;
    foreach (int id, derivativeIds) {
        CardsMoveStruct move(id, nullptr, nullptr, Player::DrawPile,
                             Player::PlaceTable, CardMoveReason());
        move.from_pile_name = QStringLiteral("draw_pile");
        historyMoves << move;
    }
    ResolutionHistoryEventGuard historyGuard(
        m_room.resolutionHistory(), QStringLiteral("move_cards"),
        moveHistoryEventData(m_room, historyMoves),
        m_room.historyRecordingEnabled());

    const auto cardsBefore = snapshotCardsBeforeMove(m_room, historyMoves);
    bool removed = false;
    foreach (int id, *m_drawPile) {
        const Card *card = Sanguosha->getEngineCard(id);
        if (card->objectName().startsWith("_")
            || card->property("DerivativeCard").toBool()) {
            setCardMapping(id, nullptr, Player::PlaceTable);
            m_drawPile->removeAll(id);
            removed = true;
        }
    }
    if (removed) {
        appendMoveHistoryFacts(m_room, historyGuard, historyMoves, cardsBefore);
        m_room.m_runtime->advanceStateRevision(RoomRuntime::CardsMoved);
    }
    m_room.doBroadcastNotify(S_COMMAND_UPDATE_PILE, m_drawPile->length());
}
