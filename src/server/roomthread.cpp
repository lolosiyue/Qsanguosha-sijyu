#include "roomthread.h"
#include "ai.h"
#include "managed-rewind-lab.h"
#include <QScopedValueRollback>
#include "card-lifetime-manager.h"
#include "lua.hpp"
#include "lua-wrapper.h"
#include "room.h"
#include "room-roster.h"
#include "room-managed-state.h"
#include "request-coordinator.h"
#include "engine.h"
#include "gamerule.h"
#include "settings.h"
#include "standard.h"
#include "skill-instance-utils.h"
#include "skill-set-generation.h"
#include "skill-owner-index.h"
#include "crashhandler.h"
#include "player-lifecycle-service.h"
#include "../core/resolution-history.h"
#include "snapshot-json-writer.h"
#include <QCryptographicHash>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QBitArray>
#include <QScopeGuard>
#include <QVarLengthArray>

#include <algorithm>
#include <chrono>
#if defined(_M_X64) || defined(__x86_64__)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#define QSAN_PERF_TSC 1
#endif
#include <cstdio>
#include <exception>
#include <memory>
#include <utility>

#ifdef QSAN_UI_LIBRARY_AVAILABLE
#pragma message WARN("UI elements detected in server side!!!")
#endif

using namespace QSanProtocol;

struct V2TriggerAdmission
{
    static std::shared_ptr<const V2TriggerAdmission> read(const TriggerSkill &skill);
    bool rejects(TriggerEvent event, Room &room, const ServerPlayer *target, const QVariant &data,
                 const TriggerSkill &definition) const;
    bool rejectsRecord(TriggerEvent event, const ServerPlayer *target, const QVariant &data) const;

    QBitArray events;
    QBitArray recordEvents;
    QString package;
    QString recordPackage;
    bool targetOwned = false;
    bool triggerMoveSource = false;
    bool moveActiveTarget = false;
    QStringList moveTargetMarks;
    bool triggerMoveEndpoint = false;
    bool triggerMoveEndpointOrDiscard = false;
    bool recordMoveEndpoint = false;
    bool recordMoveSource = false;
    int recordMoveFrom = -1;
    int recordMoveTo = -1;
    bool rejectsMoveRecord(const QVariant &data) const;
    QByteArray moveCardProperty;
    QString requiredSkill;
    int requiredInstance = 0;
    QString requiredRoomTag;
    QString requiredFlag;
    QString partialFlag;
    QString partialFlagReady;
    QString recordMoveTag;
    QStringList markNames;
    QString recordMoveMark;
    QString ownerTargetAfter;
    QString recordUnlessTag;
    QString recordUnlessPrefix;
    QString recordAfterTag;
    QString recordMoveSkill;
    QString beforeExceptSkill;
    bool recordBeforeRecipient = false;
    int beforeMoveFrom = -1;
    int moveFrom = -1;
    int moveTo = -1;
    QString moveFromPile;
};

std::shared_ptr<const V2TriggerAdmission> V2TriggerAdmission::read(const TriggerSkill &skill)
{
    const QVariant events = skill.property("V2TriggerableEvents");
    const QVariant package = skill.property("V2TriggerablePackage");
    const QVariant recordPackage = skill.property("V2RecordPackage");
    const QVariant recordEvents = skill.property("V2RecordEvents");
    const QVariant targetOwned = skill.property("V2TriggerableTargetOwned");
    const QVariant moveActiveTarget = skill.property("V2TriggerableMoveActiveTarget");
    const QVariant moveTargetMarks = skill.property("V2TriggerableMoveTargetMarks");
    const QVariant triggerMoveSource = skill.property("V2TriggerableMoveSource");
    const QVariant triggerMoveEndpoint = skill.property("V2TriggerableMoveEndpoint");
    const QVariant triggerMoveEndpointOrDiscard = skill.property("V2TriggerableMoveEndpointOrDiscard");
    const QVariant recordMoveEndpoint = skill.property("V2RecordMoveEndpoint");
    const QVariant moveCardProperty = skill.property("V2TriggerableMoveCardProperty");
    const QVariant required = skill.property("V2TriggerableAnyOwned");
    const QVariant requiredRoomTag = skill.property("V2TriggerableRoomTag");
    const QVariant requiredFlag = skill.property("V2TriggerableAnyFlag");
    const QVariant partialFlag = skill.property("V2TriggerablePartialFlag");
    const QVariant partialFlagReady = skill.property("V2TriggerablePartialFlagReady");
    const QVariant recordMoveTag = skill.property("V2RecordMoveTag");
    const QVariant markNames = skill.property("V2TriggerableMarkNames");
    const QVariant recordMoveMark = skill.property("V2RecordMoveAnyMark");
    const QVariant ownerTargetAfter = skill.property("V2RecordOwnerTargetAfter");
    const QVariant recordUnlessTag = skill.property("V2RecordUnlessRoomTag");
    const QVariant recordUnlessPrefix = skill.property("V2RecordUnlessSkillTagPrefix");
    const QVariant recordAfterTag = skill.property("V2RecordAfterRoomTag");
    const QVariant recordMoveSkill = skill.property("V2RecordMoveSkill");
    const QVariant recordBeforeRecipient = skill.property("V2RecordBeforeRecipient");
    const QVariant beforeExceptSkill = skill.property("V2TriggerableBeforeExceptSkill");
    const QVariant beforeMoveFrom = skill.property("V2TriggerableBeforeMoveFrom");
    const QVariant recordFrom = skill.property("V2RecordMoveFrom");
    const QVariant recordTo = skill.property("V2RecordMoveTo");
    const QVariant recordSource = skill.property("V2RecordMoveSource");
    const QVariant moveFrom = skill.property("V2TriggerableMoveFrom");
    const QVariant moveTo = skill.property("V2TriggerableMoveTo");
    const QVariant moveFromPile = skill.property("V2TriggerableMoveFromPile");
    if (!requiredRoomTag.isValid() && !partialFlag.isValid() && !recordMoveTag.isValid()
        && !recordUnlessPrefix.isValid() && !recordAfterTag.isValid() && !recordMoveSkill.isValid()
        && !moveActiveTarget.isValid() && !moveTargetMarks.isValid()
        && !beforeExceptSkill.isValid() && !recordBeforeRecipient.isValid()
        && !beforeMoveFrom.isValid() && !recordUnlessTag.isValid()
        && !targetOwned.isValid() && !triggerMoveSource.isValid() && !triggerMoveEndpointOrDiscard.isValid()
        && !recordEvents.isValid() && !triggerMoveEndpoint.isValid() && !recordMoveEndpoint.isValid() && !moveCardProperty.isValid()
        && !events.isValid() && !package.isValid() && !recordPackage.isValid() && !required.isValid() && !moveFrom.isValid()
        && !moveTo.isValid() && !moveFromPile.isValid() && !requiredFlag.isValid()
        && !markNames.isValid() && !ownerTargetAfter.isValid() && !recordMoveMark.isValid() && !recordFrom.isValid()
        && !recordTo.isValid() && !recordSource.isValid()) return {};

    auto admission = std::make_shared<V2TriggerAdmission>();
    const auto readEvents = [&](const QVariant &value, QBitArray &mask, const char *kind) {
        if (!value.isValid()) return;
        mask.resize(NumOfEvents);
        for (const QString &event : value.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            bool ok = false;
            const int id = event.toInt(&ok);
            if (!ok || id < 0 || id >= NumOfEvents) {
                qWarning() << "Ignoring invalid V2" << kind << "events for" << skill.objectName();
                mask.clear();
                break;
            }
            mask.setBit(id);
        }
    };
    readEvents(events, admission->events, "triggerable");
    readEvents(recordEvents, admission->recordEvents, "record");
    admission->package = package.toString();
    admission->recordPackage = recordPackage.toString();
    admission->targetOwned = targetOwned.toBool();
    admission->moveActiveTarget = moveActiveTarget.toBool();
    admission->moveTargetMarks = moveTargetMarks.toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    admission->triggerMoveSource = triggerMoveSource.toBool();
    admission->triggerMoveEndpoint = triggerMoveEndpoint.toBool();
    admission->triggerMoveEndpointOrDiscard = triggerMoveEndpointOrDiscard.toBool();
    admission->recordMoveEndpoint = recordMoveEndpoint.toBool();
    admission->moveCardProperty = moveCardProperty.toString().toUtf8();
    admission->requiredInstance = SkillInstanceUtils::parseName(required.toString(), admission->requiredSkill);
    admission->requiredRoomTag = requiredRoomTag.toString();
    admission->requiredFlag = requiredFlag.toString();
    admission->partialFlag = partialFlag.toString();
    admission->partialFlagReady = partialFlagReady.toString();
    admission->recordMoveTag = recordMoveTag.toString();
    admission->markNames = markNames.toString().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    admission->recordMoveMark = recordMoveMark.toString();
    admission->ownerTargetAfter = ownerTargetAfter.toString();
    admission->recordUnlessTag = recordUnlessTag.toString();
    admission->recordUnlessPrefix = recordUnlessPrefix.toString();
    admission->recordAfterTag = recordAfterTag.toString();
    admission->recordMoveSkill = recordMoveSkill.toString();
    admission->recordBeforeRecipient = recordBeforeRecipient.toBool();
    admission->beforeExceptSkill = beforeExceptSkill.toString();
    bool hasPlace = false;
    const int beforeFrom = beforeMoveFrom.toInt(&hasPlace);
    if (hasPlace) admission->beforeMoveFrom = beforeFrom;
    const int from = moveFrom.toInt(&hasPlace);
    if (hasPlace) admission->moveFrom = from;
    const int to = moveTo.toInt(&hasPlace);
    if (hasPlace) admission->moveTo = to;
    admission->moveFromPile = moveFromPile.toString();
    const int recordFromPlace = recordFrom.toInt(&hasPlace);
    if (hasPlace) admission->recordMoveFrom = recordFromPlace;
    const int recordToPlace = recordTo.toInt(&hasPlace);
    if (hasPlace) admission->recordMoveTo = recordToPlace;
    admission->recordMoveSource = recordSource.toBool();
    return admission;
}

bool V2TriggerAdmission::rejectsMoveRecord(const QVariant &data) const
{
    if (!recordMoveSource && recordMoveFrom < 0 && recordMoveTo < 0 && recordMoveSkill.isEmpty()) return false;
    if (data.userType() != qMetaTypeId<CardsMoveOneTimeStruct>()) return false;
    const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
    return (recordMoveSource && !move.from)
        || (!recordMoveSkill.isEmpty() && move.reason.m_skillName != recordMoveSkill)
        || (recordMoveTo >= 0 && move.to_place != Player::Place(recordMoveTo))
        || (recordMoveFrom >= 0 && !move.from_places.contains(Player::Place(recordMoveFrom)));
}

static bool outsideMoveEndpoints(const CardsMoveOneTimeStruct &move, const ServerPlayer *target)
{
    if (!target) return false;
    // Use the Lua comparison even when two seats have the same object name.
    const QString name = target->objectName();
    return (!move.from || move.from->objectName() != name) && (!move.to || move.to->objectName() != name);
}

bool V2TriggerAdmission::rejectsRecord(TriggerEvent event, const ServerPlayer *target, const QVariant &data) const
{
    if (!recordEvents.isEmpty() && !recordEvents.testBit(int(event))) return true;
    if (!recordPackage.isEmpty() && Sanguosha->isPackageBanned(recordPackage)) return true;
    if (recordBeforeRecipient && event == BeforeCardsMove && target
        && data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto *to = static_cast<const CardsMoveOneTimeStruct *>(data.constData())->to;
        if (!to || to->objectName() != target->objectName()) return true;
    }
    if (event == CardsMoveOneTime && rejectsMoveRecord(data)) return true;
    if (recordMoveEndpoint && event == CardsMoveOneTime && target
        && data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
        return outsideMoveEndpoints(move, target);
    }
    return false;
}

bool V2TriggerAdmission::rejects(TriggerEvent event, Room &room, const ServerPlayer *target, const QVariant &data,
                 const TriggerSkill &definition) const
{
    if (!events.isEmpty() && !events.testBit(int(event))) return true;
    // An earlier interceptor may have redirected the mark. Only reject an
    // exact, currently typed value, and never filter the skill's other events.
    if (!markNames.isEmpty() && (event == MarkChange || event == MarkChanged)
        && data.userType() == qMetaTypeId<MarkStruct>()
        && !markNames.contains(static_cast<const MarkStruct *>(data.constData())->name)) return true;
    if (!package.isEmpty() && Sanguosha->isPackageBanned(package)) return true;
    // A declared hasSkill(self:objectName()) guard requires a matching
    // instance even when hidden or invalid. Keep those checks in Lua, and
    // read the live name so renamed skills still use their current identity.
    if (targetOwned && (!target || !target->ownsSkill(definition.objectName()))) return true;
    if (event == BeforeCardsMove && (beforeMoveFrom >= 0 || !beforeExceptSkill.isEmpty())
        && data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
        if (beforeMoveFrom >= 0 && !move.from_places.contains(Player::Place(beforeMoveFrom))) return true;
        if (!beforeExceptSkill.isEmpty() && move.reason.m_skillName == beforeExceptSkill) return true;
    }
    if (event == CardsMoveOneTime && target) {
        // Read the notified seat, not the recipient in the move payload.
        // A prior skill can change the phase or set a mark during delivery.
        if (moveActiveTarget && target->getPhase() == Player::NotActive) return true;
        if (!moveTargetMarks.isEmpty() && std::none_of(moveTargetMarks.cbegin(), moveTargetMarks.cend(),
                [target](const QString &mark) { return target->getMark(mark) > 0; })) return true;
    }
    const bool checkPlace = moveFrom >= 0 || moveTo >= 0 || !moveFromPile.isEmpty();
    if (event == CardsMoveOneTime && (checkPlace || triggerMoveSource || triggerMoveEndpoint
            || triggerMoveEndpointOrDiscard || !moveCardProperty.isEmpty())
        && data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
        if (triggerMoveSource && !move.from) return true;
        if ((triggerMoveEndpoint || (triggerMoveEndpointOrDiscard && move.to_place != Player::DiscardPile))
            && outsideMoveEndpoints(move, target)) return true;
        if (checkPlace && !(moveFrom >= 0 && move.from_places.contains(Player::Place(moveFrom)))
            && !(moveTo >= 0 && move.to_place == Player::Place(moveTo))
            && !(!moveFromPile.isEmpty() && move.from_pile_names.contains(moveFromPile))) return true;
        // An earlier interceptor may have replaced the IDs or changed a card
        // property. Missing cards must still reach the authored callback.
        if (!moveCardProperty.isEmpty() && std::none_of(move.card_ids.cbegin(), move.card_ids.cend(), [&](int id) {
            const Card *card = Sanguosha->getCard(id);
            return !card || card->property(moveCardProperty.constData()).toBool();
        })) return true;
    }
    // Test the room key before any roster lookup. A present value, including
    // false or an empty list, must reach the skill's own value checks.
    if (!requiredRoomTag.isEmpty() && !room.getTag(requiredRoomTag).isValid()) return true;
    if (!requiredFlag.isEmpty() && !room.findPlayerWithFlag(requiredFlag)) return true;
    // The first invocation can attach instances. Only a live ready tag
    // permits the same substring flag lookup to rule out a later call.
    if (!partialFlag.isEmpty() && !partialFlagReady.isEmpty() && room.getTag(partialFlagReady).toBool()
        && !room.findPlayerWithFlag(partialFlag, true)) return true;
    if (!requiredSkill.isEmpty()) {
        const auto owners = SkillOwnerIndex::forPlayers(&room, room.getAllPlayers(true));
        const auto candidates = owners.byName.value(requiredSkill);
        if (candidates.isEmpty()) return true;
        if (requiredInstance > 0 && std::none_of(candidates.cbegin(), candidates.cend(),
                [this](const SkillOwnerIndex::Owner &owner) { return owner.ids.contains(requiredInstance); })) return true;
    }
    return false;
}

LogMessage::LogMessage()
	: from(nullptr)
{
}

QVariant LogMessage::toVariant() const
{
	QStringList tos;
	foreach(ServerPlayer*player, to)
		if (player != nullptr) tos << player->objectName();
	return QVariantMap{
		{QStringLiteral("schema_version"), 1},
		{QStringLiteral("log_type"), type},
		{QStringLiteral("from_player"), from ? from->objectName() : QString()},
		{QStringLiteral("to_players"), tos},
		{QStringLiteral("card_string"), card_str},
		{QStringLiteral("arguments"), QStringList{arg, arg2, arg3, arg4, arg5}}
	};
}

QString EventTriplet::toString() const
{
	return QString("event[%1], room[%2], target = %3[%4]\n")
		.arg(_m_event)
		.arg(_m_room->getId())
		.arg(_m_target ? _m_target->objectName() : "nullptr")
		.arg(_m_target ? _m_target->getGeneralName() : "");
}

namespace {
// RoomThreadPerfTrace helpers. The hook counts Lua -> C function calls on the
// room state; thread_local keeps rooms on different threads apart.
qint64 perfWallNs()
{
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Timers read the TSC directly: QueryPerformanceCounter costs ~400 ns here,
// which is comparable to the per-candidate work being measured. Raw ticks are
// scaled to nanoseconds against the wall clock when a snapshot is emitted.
qint64 perfNowNs()
{
#ifdef QSAN_PERF_TSC
	return qint64(__rdtsc());
#else
	return perfWallNs();
#endif
}

thread_local qint64 perfTraceTickStart = 0;
thread_local qint64 perfTraceWallStart = 0;

thread_local quint64 perfLuaCCalls = 0;

void perfLuaCallHook(lua_State *L, lua_Debug *ar)
{
	if (ar->event != LUA_HOOKCALL && ar->event != LUA_HOOKTAILCALL) return;
	if (lua_getinfo(L, "S", ar) && ar->what && ar->what[0] == 'C') ++perfLuaCCalls;
}

TriggerDispatchBudget::Limits triggerDispatchLimits()
{
    TriggerDispatchBudget::Limits limits;
    limits.enabled = Config.value("RoomThreadTriggerGuardEnabled", true).toBool();
    const auto positive = [](const char *key, quint64 fallback) {
        bool ok = false;
        const qint64 value = Config.value(key, QVariant::fromValue(qint64(fallback))).toLongLong(&ok);
        return ok && value > 0 ? quint64(value) : fallback;
    };
    limits.depth = unsigned(qMin<quint64>(512, positive("RoomThreadTriggerMaxDepth", limits.depth)));
    limits.events = positive("RoomThreadTriggerMaxEvents", limits.events);
    limits.steps = positive("RoomThreadTriggerMaxSteps", limits.steps);
    limits.contexts = positive("RoomThreadTriggerMaxContexts", limits.contexts);
    return limits;
}

TriggerDispatchBudget::Limits settlementDispatchLimits(const TriggerDispatchBudget::Limits &dispatch)
{
    TriggerDispatchBudget::Limits limits;
    limits.enabled = dispatch.enabled;
    const auto positive = [](const char *key, quint64 fallback) {
        bool ok = false;
        const qint64 value = Config.value(key, QVariant::fromValue(qint64(fallback))).toLongLong(&ok);
        return ok && value > 0 ? quint64(value) : fallback;
    };
    limits.events = positive("RoomThreadTriggerMaxSettlementEvents", limits.events);
    limits.steps = positive("RoomThreadTriggerMaxSettlementSteps", limits.steps);
    return limits;
}
}

RoomThread::RoomThread(Room*room)
	: room(room),
	  m_dispatchBudget(triggerDispatchLimits()),
	  m_settlementLimits(settlementDispatchLimits(m_dispatchBudget.limits())),
	  m_perfTraceEnabled(Config.value("RoomThreadPerfTrace", false).toBool()),
	  m_profileRoomId(room ? room->getId() : -1),
	  m_profileMode(room ? room->getMode() : QString())
{
	// The shutdown check must be able to say which thread still holds a card-lifetime scope,
	// hence the name.
	setObjectName(QStringLiteral("RoomThread(room %1)").arg(m_profileRoomId));
    const int openingProfile = qEnvironmentVariableIntValue("QSAN_OPENING_MOVE_PROFILE");
    m_sampleOpening = AIWorldView::usesHighSeatCountRules(m_profileMode)
        && (openingProfile == 1 || openingProfile == 2);
    m_profileOpeningHistory = m_sampleOpening && openingProfile == 2;
	if (m_perfTraceEnabled) {
		connect(this, &QThread::finished, this,
			&RoomThread::emitPerfTrace, Qt::DirectConnection);
	}
}

void RoomThread::checkCascadeCancellation() const
{
    if (m_dispatchBudget.aborted() && !suppressOptionalDispatch())
        throw TriggerCascadeBreak{m_cascadeId};
}

bool RoomThread::suppressOptionalDispatch() const
{
    return m_mandatoryCleanupDepth || (m_nativeCommitDepth && isCascadeCancelled()
        && m_authorCallbackDepth <= m_commitAuthorDepths.last());
}

struct RoomThread::DyingContinuationScope::State {
    TriggerDispatchBudget budget;
    quint64 generation, id, parent;
    bool operation, reported;
    unsigned join, author, mandatory, commit;
    QList<unsigned> commitAuthors;
    QSet<int> discarded;
    DispatchTrail recent;
    QList<CallbackOrigin> origins;
    quint64 settlementOwner;
    TriggerCascadeBreak cancellation;
    bool propagate = true;
};

std::unique_ptr<RoomThread::DyingContinuationScope::State>
RoomThread::DyingContinuationScope::capture(const TriggerCascadeBreak &cancel) const
{
    return std::make_unique<State>(State{m_thread.m_dispatchBudget,
        m_thread.m_budgetGeneration, m_thread.m_cascadeId, m_thread.m_operationParentId,
        m_thread.m_operationRootActive, m_thread.m_dispatchAbortReported,
        m_thread.m_joinOnlyDepth, m_thread.m_authorCallbackDepth,
        m_thread.m_mandatoryCleanupDepth, m_thread.m_nativeCommitDepth,
        m_thread.m_commitAuthorDepths, m_thread.m_discardOptionalFrames,
        m_thread.m_dispatchRecent, m_thread.m_callbackOrigins,
        m_thread.m_settlementOwner, cancel});
}

RoomThread::DyingContinuationScope::DyingContinuationScope(RoomThread &thread, bool isolateCancelled,
                                                         quint64 retainedOwner)
    : m_thread(thread)
{
    if (!thread.isCascadeCancelled() && !thread.hasActiveCascade()
        && !thread.m_operationRootActive && !thread.m_joinOnlyDepth && !thread.m_authorCallbackDepth)
        m_unownedEntry = capture(TriggerCascadeBreak{0});
    if (isolateCancelled && thread.isCascadeCancelled()) resume(TriggerCascadeBreak{thread.m_cascadeId});
    else if (isolateCancelled && retainedOwner) resume(TriggerCascadeBreak{retainedOwner});
}

void RoomThread::DyingContinuationScope::resume(const TriggerCascadeBreak &cancel)
{
    // A callback must unwind before its enclosing physical move can finish.
    // That original dying cursor must be retained by the native owner and
    // resumed after the commit checkpoint, never inside partial containers.
    if (m_thread.m_nativeCommitDepth) throw cancel;
    if (!m_state) {
        if (m_unownedEntry) {
            m_state = std::move(m_unownedEntry);
            m_state->cancellation = cancel;
            m_state->propagate = false;
        } else {
            m_state = capture(cancel);
        }
    }
    const quint64 owner = m_state->settlementOwner ? m_state->settlementOwner : m_state->cancellation.cascadeId;
    if (cancel.cascadeId != owner) {
        m_thread.m_cancelledCallbackOrigins[owner].unite(m_thread.m_cancelledCallbackOrigins.take(cancel.cascadeId));
    }
    m_thread.m_settlementOwner = owner;
    m_thread.m_settlementEpochs[owner];
    m_thread.m_callbackOrigins.clear();
    m_thread.m_dispatchBudget = TriggerDispatchBudget(m_state->budget.limits());
    m_thread.m_dispatchBudget.enter(false);
    if (m_thread.isSettlementBudgetExhausted())
        m_thread.m_dispatchBudget.cancel(TriggerDispatchBudget::Failure::Steps);
    ++m_thread.m_budgetGeneration;
    m_thread.m_cascadeId = ++m_thread.m_nextCascadeId;
    m_thread.m_operationParentId = 0;
    m_thread.m_operationRootActive = true;
    m_thread.m_joinOnlyDepth = m_thread.m_authorCallbackDepth = 0;
    m_thread.m_mandatoryCleanupDepth = m_thread.m_nativeCommitDepth = 0;
    m_thread.m_commitAuthorDepths.clear();
    m_thread.m_discardOptionalFrames.clear();
    m_thread.m_dispatchAbortReported = false;
    m_thread.m_dispatchRecent.clear();
}

RoomThread::DyingContinuationScope::~DyingContinuationScope()
{
    if (!m_state) return;
    // Receipt retirement/promotion contains no gameplay dispatch. Any stable
    // completed rescue effects remain committed when the parent unwinds.
    if (m_thread.room) m_thread.room->finishTriggerCascade(m_thread.m_cascadeId, false);
    m_thread.m_dispatchBudget = m_state->budget;
    m_thread.m_budgetGeneration = m_state->generation;
    m_thread.m_cascadeId = m_state->id;
    m_thread.m_operationParentId = m_state->parent;
    m_thread.m_operationRootActive = m_state->operation;
    m_thread.m_joinOnlyDepth = m_state->join;
    m_thread.m_authorCallbackDepth = m_state->author;
    m_thread.m_mandatoryCleanupDepth = m_state->mandatory;
    m_thread.m_nativeCommitDepth = m_state->commit;
    m_thread.m_commitAuthorDepths = m_state->commitAuthors;
    m_thread.m_discardOptionalFrames = m_state->discarded;
    m_thread.m_dispatchAbortReported = m_state->reported;
    m_thread.m_dispatchRecent = m_state->recent;
    m_thread.m_callbackOrigins = m_state->origins;
    m_thread.m_settlementOwner = m_state->settlementOwner;
}

void RoomThread::DyingContinuationScope::rethrowCancelled() const
{
    if (m_state && m_state->propagate) throw m_state->cancellation;
}

quint64 RoomThread::DyingContinuationScope::cancelledCascadeId() const
{
    return m_state ? m_state->cancellation.cascadeId : 0;
}

void RoomThread::noteDyingNativeRule(TriggerEvent event, ServerPlayer *target, QVariant &data)
{
    if (!m_dyingRuleFrames.isEmpty()) {
        const DyingRuleFrame &frame = m_dyingRuleFrames.last();
        if (frame.event == event && frame.target == target && frame.data == &data)
            *frame.entered = true;
    }
}

bool RoomThread::invokeDyingEvent(DyingContinuationScope &continuation,
                                TriggerEvent event, ServerPlayer *target, QVariant &data,
                                bool *nativeEnteredResult)
{
    bool nativeEntered = false;
    const auto nativeResult = qScopeGuard([&] { if (nativeEnteredResult) *nativeEnteredResult = nativeEntered; });
    const bool nestedEvent = !m_dyingRuleFrames.isEmpty();
    try {
        // Join the complete original event, including AskForPeaches' native
        // validation/card-use loop. Child roots cannot consume its receipt.
        ++m_joinOnlyDepth;
        m_dyingRuleFrames << DyingRuleFrame{event, target, &data, &nativeEntered};
        const auto eventGuard = qScopeGuard([&] {
            m_dyingRuleFrames.removeLast();
            --m_joinOnlyDepth;
        });
        return trigger(event, room, target, data);
    } catch (const TriggerCascadeBreak &cancel) {
        if (nestedEvent || m_nativeCommitDepth || cancel.cascadeId != m_cascadeId) throw;
        {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(cancel.cascadeId, true);
            // Required existing native settlement must still start if the
            // event was interrupted before its rule. An already-entered
            // killPlayer owns continuation of its own original death cursor.
            if (!isSettlementBudgetExhausted() && !nativeEntered
                && (event == AskForPeachesDone || event == GameOverJudge || event == BuryVictim))
                triggerMandatoryGameRule(event, target, data);
        }
        if (isSettlementBudgetExhausted()) {
            room->adoptCancelledDying(cancel.cascadeId, m_settlementOwner);
            return false;
        }
        continuation.resume(cancel);
        room->adoptCancelledDying(cancel.cascadeId, continuation.cancelledCascadeId());
        return false;
    }
}

bool RoomThread::invokeDyingCallback(DyingContinuationScope &continuation,
                                   const std::function<void()> &callback)
{
    const bool nested = !m_dyingRuleFrames.isEmpty();
    try {
        CascadeScope joined(*this, false);
        callback();
        joined.checkpoint();
        return true;
    } catch (const TriggerCascadeBreak &cancel) {
        if (nested || m_nativeCommitDepth || cancel.cascadeId != m_cascadeId) throw;
        {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(cancel.cascadeId, true);
        }
        if (isSettlementBudgetExhausted()) {
            room->adoptCancelledDying(cancel.cascadeId, m_settlementOwner);
            return false;
        }
        continuation.resume(cancel);
        room->adoptCancelledDying(cancel.cascadeId, continuation.cancelledCascadeId());
        return false;
    }
}

bool RoomThread::triggerMandatoryGameRule(TriggerEvent event, ServerPlayer *target, QVariant &data)
{
    Q_ASSERT(isMandatoryCleanup());
    for (const auto *row : std::as_const(skill_table[event])) {
        if (auto *rule = qobject_cast<GameRule *>(row->definition)) {
            if (event != BuryVictim) return rule->trigger(event, room, target, data);
            NativeCommitScope commit(*this);
            ++m_nativeDeathCommitDepth;
            const auto deathCommit = qScopeGuard([&] { --m_nativeDeathCommitDepth; });
            return rule->trigger(event, room, target, data);
        }
    }
    return false;
}

RoomThread::CallbackOrigin::Source::Source(const SkillContext &context)
    : sourceRef(context.sourceRef), activationRef(context.activationRef),
      equipment(context.physicalEquipSource),
      owner(context.owner ? context.owner->objectName() : QString()), instance(context.instanceID)
{
}

QString RoomThread::CallbackOrigin::Source::encode() const
{
    QString source;
    const auto field = [&source](const QString &value) {
        source += QString::number(value.size());
        source += QLatin1Char(':');
        source += value;
    };
    const auto ref = [&field](const SkillInstanceRef &ref) {
        field(ref.ownerObjectName);
        field(ref.key.skillName);
        field(QString::number(ref.key.instanceID));
    };
    ref(sourceRef);
    ref(activationRef);
    const PhysicalEquipSource &physical = equipment;
    if (physical.isValid()) {
        source += QLatin1Char('P');
        field(physical.holder());
        field(physical.equipment());
        field(physical.skill());
        field(QString::number(physical.cardId()));
    } else {
        source += QLatin1Char('-');
    }
    field(owner);
    return source;
}

RoomThread::CallbackOrigin::CallbackOrigin(const void *skill, TriggerEvent stage, ServerPlayer *player,
                                           const QString &siteName, const SkillContext *context)
    : definition(skill), event(stage), target(player), site(siteName)
{
    if (context) source.emplace(*context);
}

bool RoomThread::isCallbackQuarantined(const void *definition, TriggerEvent event, ServerPlayer *target,
                                       const QString &site, const SkillContext *context) const
{
    if (!m_settlementOwner) return false;
    const auto cancelled = m_cancelledCallbackOrigins.constFind(m_settlementOwner);
    return cancelled != m_cancelledCallbackOrigins.cend() && !cancelled->isEmpty()
        && cancelled->contains(CallbackOrigin(definition, event, target, site, context).key());
}

bool RoomThread::enterCallbackOrigin(const void *definition, TriggerEvent event, ServerPlayer *target,
                                    const QString &site, const SkillContext *context)
{
    if (isCallbackQuarantined(definition, event, target, site, context)) return false;
    m_callbackOrigins.emplaceBack(definition, event, target, site, context);
    return true;
}

QString RoomThread::CallbackOrigin::key() const
{
    return QStringLiteral("%1/%2/%3/%4/%5/%6")
        .arg(quintptr(definition), 0, 16).arg(int(event)).arg(quintptr(target), 0, 16)
        .arg(site).arg(source ? source->encode() : QString()).arg(source ? source->instance : 0);
}

void RoomThread::retireCancelledCallbackOrigins(quint64 owner)
{
    m_cancelledCallbackOrigins.remove(owner);
    m_settlementEpochs.remove(owner);
}

bool RoomThread::isSettlementBudgetExhausted() const
{
    return m_settlementOwner && m_settlementEpochs.value(m_settlementOwner).exhausted;
}

bool RoomThread::chargeSettlementWork(bool event, TriggerEvent triggerEvent, ServerPlayer *target)
{
    if (!m_settlementOwner || !m_settlementLimits.enabled || isMandatoryCleanup()) return true;
    SettlementEpoch &epoch = m_settlementEpochs[m_settlementOwner];
    quint64 &work = event ? epoch.events : epoch.steps;
    const quint64 ceiling = event ? m_settlementLimits.events : m_settlementLimits.steps;
    if (!epoch.exhausted && work < ceiling) { ++work; return true; }
    if (!epoch.exhausted) {
        epoch.exhausted = true;
        const QJsonObject diagnostic{{"room", m_profileRoomId}, {"owner", QString::number(m_settlementOwner)},
            {"event", int(triggerEvent)}, {"player", target ? target->objectName().left(64) : QString()},
            {"phase", target ? int(target->getPhase()) : -1},
            {"events", double(epoch.events)}, {"steps", double(epoch.steps)},
            {"max_events", double(m_settlementLimits.events)}, {"max_steps", double(m_settlementLimits.steps)}};
        qWarning().noquote() << "ROOMTHREAD_SETTLEMENT_LIMIT"
            << QJsonDocument(diagnostic).toJson(QJsonDocument::Compact);
    }
    m_dispatchBudget.cancel(event ? TriggerDispatchBudget::Failure::Events : TriggerDispatchBudget::Failure::Steps);
    return false;
}

bool RoomThread::settlementCursorCheckpoint(ServerPlayer *player)
{
    const bool allowed = chargeSettlementWork(false, Dying, player);
    if (!allowed && (m_nativeCommitDepth || m_authorCallbackDepth || m_joinOnlyDepth))
        throw TriggerCascadeBreak{m_cascadeId};
    return allowed;
}

void RoomThread::settlementStepCheckpoint(ServerPlayer *player)
{
    if (!chargeSettlementWork(false, AskForPeaches, player))
        abortTriggerDispatch(AskForPeaches, player, QString());
}

bool RoomThread::invokeStructuralCallback(const std::function<void()> &callback,
                                         const void *definition, const QString &site, ServerPlayer *target)
{
    if (definition && !enterCallbackOrigin(definition, NonTrigger, target, site)) return false;
    const auto originGuard = qScopeGuard([&] { if (definition) m_callbackOrigins.removeLast(); });
    if (!m_nativeCommitDepth) return invokeAuthorCallback(callback);
    if (isCascadeCancelled()) return false;
    ++m_authorCallbackDepth;
    const auto authorGuard = qScopeGuard([this]() { --m_authorCallbackDepth; });
    try {
        callback();
        checkTriggerDispatchAbort();
        return true;
    } catch (const TriggerCascadeBreak &) {
        // The entire author callback has unwound. Keep cancellation latched,
        // but let its native physical move finish before the caller checkpoint.
        return false;
    }
}

quint64 RoomThread::deferredCreatorCascadeId() const
{
    if (!m_dispatchBudget.depth() || !m_cascadeId || !room) return 0;
    const bool gameplayThread = QThread::currentThread() == this
        || LuaRuntime::current() == &room->roomRuntime()->lua();
    return gameplayThread ? m_cascadeId : 0;
}

void RoomThread::recordDeferredAnytime(ServerPlayer *player, const QString &skill)
{
    const quint64 token = deferredCreatorCascadeId();
    if (token && player) m_deferredAnytime[token][player].insert(skill);
}

void RoomThread::recordDeferredReveal(ServerPlayer *player, const QString &slot)
{
    const quint64 token = deferredCreatorCascadeId();
    if (token && player) m_deferredReveals[token][player].insert(slot);
}

void RoomThread::finishDeferredCascade(quint64 token, bool cancelled)
{
    const quint64 parent = !cancelled && m_operationRootActive && token == m_cascadeId
        ? m_operationParentId : 0;
    if (room) room->m_playerLifecycle->finishDeferredCascade(token, cancelled, parent);
    const DeferredEntries anytime = m_deferredAnytime.take(token);
    const DeferredEntries reveals = m_deferredReveals.take(token);
    if (!cancelled) {
        if (parent) {
            for (auto it = anytime.cbegin(); it != anytime.cend(); ++it)
                m_deferredAnytime[parent][it.key()].unite(it.value());
            for (auto it = reveals.cbegin(); it != reveals.cend(); ++it)
                m_deferredReveals[parent][it.key()].unite(it.value());
        }
        return;
    }
    for (auto player = anytime.cbegin(); player != anytime.cend(); ++player) {
        for (const QString &skill : player.value()) {
            if (!player.key()->getPendingAnytimeSkills().contains(skill)) continue;
            player.key()->removePendingAnytimeSkill(skill);
            room->notifyAnytimeSkillDone(player.key(), skill);
        }
    }
    for (auto player = reveals.cbegin(); player != reveals.cend(); ++player) {
        const QString key = QStringLiteral("HegemonyPendingReveals:") + player.key()->objectName();
        QStringList pending = room->getTag(key).toStringList();
        for (const QString &slot : player.value()) pending.removeAll(slot);
        // This is bookkeeping cleanup; bypass scenario onTagSet callbacks.
        if (pending.isEmpty()) room->tag.remove(key);
        else room->tag.insert(key, pending);
    }
}

RoomThread::CascadeScope::CascadeScope(RoomThread &thread, bool recoverable)
    : m_thread(thread), m_previousBudget(thread.m_dispatchBudget)
{
    thread.checkCascadeCancellation();
    if (!recoverable || thread.m_operationRootActive || thread.m_joinOnlyDepth) {
        if (!recoverable) { m_joinOnly = true; ++thread.m_joinOnlyDepth; }
        if (!recoverable && thread.m_dispatchBudget.depth() == 0) {
            thread.beginTriggerDispatch(NonTrigger, nullptr, false);
            m_holdsBudget = true;
            m_previousGeneration = thread.m_budgetGeneration;
        }
        m_id = thread.m_cascadeId;
        return;
    }
    // Charge the enclosing author callback as well: repeated shallow draws
    // must not reset its cumulative budget on every recoverable operation.
    if (thread.m_dispatchBudget.depth()) {
        thread.triggerDispatchStep(NonTrigger, nullptr);
        m_previousBudget = thread.m_dispatchBudget;
    }
    m_ownsRoot = true;
    m_previousGeneration = thread.m_budgetGeneration;
    m_previousId = thread.m_cascadeId;
    thread.m_operationParentId = m_previousId;
    m_id = thread.m_cascadeId = ++thread.m_nextCascadeId;
    ++thread.m_budgetGeneration;
    thread.m_operationRootActive = true;
    thread.m_dispatchBudget = TriggerDispatchBudget(m_previousBudget.limits());
    thread.m_dispatchBudget.enter(false);
    thread.m_dispatchAbortReported = false;
    thread.m_dispatchRecent.clear();
}

RoomThread::CascadeScope::~CascadeScope()
{
    if (m_joinOnly) --m_thread.m_joinOnlyDepth;
    if (m_holdsBudget) m_thread.leaveTriggerDispatch(m_previousGeneration);
    if (!m_ownsRoot) return;
    m_thread.m_dispatchBudget = m_previousBudget;
    m_thread.m_budgetGeneration = m_previousGeneration;
    m_thread.m_cascadeId = m_previousId;
    m_thread.m_operationParentId = 0;
    m_thread.m_operationRootActive = false;
    m_thread.m_dispatchAbortReported = false;
    m_thread.m_dispatchRecent.clear();
}

bool RoomThread::CascadeScope::cancelled() const
{
    return m_thread.m_cascadeId == m_id && m_thread.isCascadeCancelled();
}

void RoomThread::CascadeScope::checkpoint() const
{
    m_thread.checkCascadeCancellation();
}

template<typename Callback>
bool RoomThread::invokeAuthorCallback(const Callback &callback, bool nativeBoundary)
{
    if (suppressOptionalDispatch()) return false;
    if (!nativeBoundary && m_discardOptionalFrames.contains(event_stack.size())) return false;
    const bool holdsBudget = m_dispatchBudget.depth() == 0;
    if (holdsBudget) beginTriggerDispatch(NonTrigger, nullptr, false);
    const quint64 budgetGeneration = m_budgetGeneration;
    const auto budgetGuard = qScopeGuard([&]() { if (holdsBudget) leaveTriggerDispatch(budgetGeneration); });
    ++m_authorCallbackDepth;
    const auto authorGuard = qScopeGuard([this]() { --m_authorCallbackDepth; });
    try {
        callback();
        checkTriggerDispatchAbort();
        return true;
    } catch (const TriggerCascadeBreak &cancel) {
        if (m_nativeDeathCommitDepth && m_nativeCommitDepth
            && m_authorCallbackDepth == m_commitAuthorDepths.last() + 1)
            return false;
        if (m_operationRootActive || m_joinOnlyDepth || m_authorCallbackDepth != 1
            || m_nativeCommitDepth || cancel.cascadeId != m_cascadeId) throw;
        MandatoryCleanupScope cleanup(*this);
        room->finishTriggerCascade(m_cascadeId, true);
        m_dispatchBudget.resetCascade();
        m_dispatchAbortReported = false;
        m_dispatchRecent.clear();
        m_discardOptionalFrames.insert(event_stack.size());
        return false;
    }
}

void RoomThread::beginTriggerDispatch(TriggerEvent event, ServerPlayer *target, bool countEvent)
{
    checkTriggerDispatchAbort();
    if (countEvent && !chargeSettlementWork(true, event, target))
        abortTriggerDispatch(event, target, QString());
    if (m_dispatchBudget.depth() == 0) {
        m_dispatchRecent.clear();
        m_dispatchAbortReported = false;
        if (!m_operationRootActive) m_cascadeId = ++m_nextCascadeId;
    }
    if (m_dispatchBudget.enter(countEvent) != TriggerDispatchBudget::Failure::None)
        abortTriggerDispatch(event, target, QString());
    if (m_dispatchBudget.limits().enabled) {
        m_dispatchRecent.append({int(event), target ? target->objectName().left(64) : QString(),
            target ? int(target->getPhase()) : -1, QString()});
    }
}

void RoomThread::triggerDispatchStep(TriggerEvent event, ServerPlayer *target, const QString &skill)
{
    if (suppressOptionalDispatch()) return;
    checkTriggerDispatchAbort();
    if (!chargeSettlementWork(false, event, target))
        abortTriggerDispatch(event, target, skill);
    if (m_dispatchBudget.limits().enabled && !skill.isEmpty()) {
        m_dispatchRecent.append({int(event), target ? target->objectName().left(64) : QString(),
            target ? int(target->getPhase()) : -1, skill.left(160)});
    }
    if (m_sampleOpening && !event_stack.isEmpty() && event_stack.constFirst().event() == GameReady
        && unsigned(event) < unsigned(NumOfEvents))
        ++m_openingSteps[event];
    if (m_dispatchBudget.step() != TriggerDispatchBudget::Failure::None)
        abortTriggerDispatch(event, target, skill);
    if (room) room->throwIfStopRequested();
}

void RoomThread::leaveTriggerDispatch(quint64 generation)
{
    if (m_budgetGeneration != generation) return;
    m_dispatchBudget.leave();
    if (!m_dispatchBudget.depth() && !m_operationRootActive && !isCascadeCancelled()) {
        if (room && m_cascadeId) room->finishTriggerCascade(m_cascadeId, false);
        m_cascadeId = 0;
    }
}

void RoomThread::abortTriggerDispatch(TriggerEvent event, ServerPlayer *target, const QString &skill)
{
    // Record explicit causal callback entries, rather than infer origins from
    // event names or the diagnostic ring. The original owner keeps these
    // receipts while its retained native dying/death cursor finishes.
    const quint64 owner = m_settlementOwner ? m_settlementOwner : m_cascadeId;
    QSet<QString> &origins = m_cancelledCallbackOrigins[owner];
    for (const CallbackOrigin &origin : m_callbackOrigins) {
        if (quint64(origins.size()) >= m_dispatchBudget.limits().contexts) break;
        origins.insert(origin.key());
    }
    if (!m_dispatchAbortReported) {
        m_dispatchAbortReported = true;
        QJsonArray recent;
        for (qsizetype i = 0; i < m_dispatchRecent.entries.size(); ++i) {
            const auto &entry = m_dispatchRecent.at(i);
            recent.append(QJsonObject{{"event", entry.event}, {"player", entry.player},
                {"phase", entry.phase}, {"skill", entry.skill}});
        }
        // A scan can exhaust the budget long after its caller left the recent
        // ring. Report active sites separately, without source IDs or mark data.
        QJsonArray callers;
        for (const auto &origin : std::as_const(m_callbackOrigins)) {
            if (origin.event == NonTrigger || !origin.definition) continue;
            const auto *skill = static_cast<const TriggerSkill *>(origin.definition);
            const auto registered = m_triggerSkillTraits.find(skill);
            if (registered == m_triggerSkillTraits.end() || registered->second.registration < 0) continue;
            callers.append(QJsonObject{{"event", int(origin.event)}, {"site", origin.site.left(48)},
                                       {"skill", skill->objectName().left(160)}});
            if (callers.size() == 32) break;
        }
        const auto &limits = m_dispatchBudget.limits();
        const QJsonObject diagnostic{{"room", m_profileRoomId}, {"mode", m_profileMode},
            {"cascade", QString::number(m_cascadeId)},
            {"limit", int(m_dispatchBudget.failure())}, {"depth", int(m_dispatchBudget.depth())},
            {"events", double(m_dispatchBudget.events())}, {"steps", double(m_dispatchBudget.steps())},
            {"max_depth", int(limits.depth)}, {"max_events", double(limits.events)},
            {"max_steps", double(limits.steps)}, {"max_contexts", double(limits.contexts)}, {"event", int(event)},
            {"player", target ? target->objectName().left(64) : QString()},
            {"phase", target ? int(target->getPhase()) : -1}, {"skill", skill.left(160)}, {"recent", recent},
            {"callers", callers}};
        // This diagnostic is server-only. Never include QVariant event data,
        // card identities, private hands, roles or hidden general names.
        qWarning().noquote() << "ROOMTHREAD_CASCADE_BREAK"
            << QJsonDocument(diagnostic).toJson(QJsonDocument::Compact);
    }
    throw TriggerCascadeBreak{m_cascadeId};
}

void RoomThread::profileOpeningHistory(const char *stage) const
{
    if (!m_profileOpeningHistory || room->property("to_test").toString() != QLatin1String("headless")) return;
    // Stream the existing snapshot format. Even the opening journal can
    // exceed a gigabyte. Keep the digest local and time verification separately.
    class DigestDevice final : public QIODevice {
    public:
        QCryptographicHash hash{QCryptographicHash::Sha256};
        qint64 bytes = 0;
        bool isSequential() const override { return true; }
        qint64 readData(char *, qint64) override { return -1; }
        qint64 writeData(const char *data, qint64 size) override {
            hash.addData(QByteArray::fromRawData(data, int(size)));
            bytes += size;
            return size;
        }
    } sink;
    const auto start = perfWallNs();
    const auto snapshot = room->resolutionHistory().snapshot();
    SnapshotJsonWriter writer(sink);
    if (!sink.open(QIODevice::WriteOnly) || !snapshot.writeJson(writer) || !writer.finish()) {
        qWarning() << "OPENING_HISTORY_ERROR" << stage << writer.error();
        return;
    }
    qInfo().noquote() << "OPENING_HISTORY" << stage << "complete" << snapshot.isComplete()
        << "bytes" << sink.bytes << "sha256" << sink.hash.result().toHex()
        << "ms" << (perfWallNs() - start) / 1000000;
}

void RoomThread::emitPerfTrace() const
{
	QJsonObject payload;
	payload.insert(QStringLiteral("room_id"), m_profileRoomId);
	payload.insert(QStringLiteral("mode"), m_profileMode);
	payload.insert(QStringLiteral("outer_turns"), double(m_triggerDispatchProfile.outerTurns));
	payload.insert(QStringLiteral("trigger_dispatch"),
		QJsonObject::fromVariantMap(triggerDispatchProfile()));

	const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
	std::fprintf(stdout, "ROOMTHREAD_PERF %s\n", json.constData());
	std::fflush(stdout);
}

QVariantMap RoomThread::triggerDispatchProfile() const
{
	const auto &profile = m_triggerDispatchProfile;
	QVariantList events;
	{
		QList<int> keys = profile.events.keys();
		std::sort(keys.begin(), keys.end(), [&](int a, int b) {
			return profile.events[a].exclusiveNs > profile.events[b].exclusiveNs;
		});
		for (int key : keys) {
			const auto &e = profile.events[key];
			events << QVariantMap{
				{QStringLiteral("event"), key},
				{QStringLiteral("dispatches"), qint64(e.dispatches)},
				{QStringLiteral("inclusive_ns"), qint64(e.inclusiveNs)},
				{QStringLiteral("exclusive_ns"), qint64(e.exclusiveNs)},
				{QStringLiteral("sort_ns"), qint64(e.sortNs)},
				{QStringLiteral("v2_scan_ns"), qint64(e.v2ScanNs)},
				{QStringLiteral("v2_candidates"), qint64(e.v2Candidates)},
				{QStringLiteral("triggerable_calls"), qint64(e.triggerableCalls)},
				{QStringLiteral("triggerable_hits"), qint64(e.triggerableHits)},
				{QStringLiteral("triggerable_ns"), qint64(e.triggerableNs)},
				{QStringLiteral("triggerable_c_calls"), qint64(e.triggerableCCalls)},
				{QStringLiteral("record_calls"), qint64(e.recordCalls)},
				{QStringLiteral("record_ns"), qint64(e.recordNs)},
				{QStringLiteral("contexts"), qint64(e.contexts)},
				{QStringLiteral("main_table_visits"), qint64(e.mainTableVisits)},
				{QStringLiteral("v1_triggerable_calls"), qint64(e.v1TriggerableCalls)},
				{QStringLiteral("v1_triggerable_ns"), qint64(e.v1TriggerableNs)},
				{QStringLiteral("candidate_ns"), qint64(e.candidateNs)},
				{QStringLiteral("record_pass_ns"), qint64(e.recordPassNs)},
				{QStringLiteral("global_candidates"), qint64(e.globalCandidates)},
				{QStringLiteral("ownerless_candidates"), qint64(e.ownerlessCandidates)},
				{QStringLiteral("ownerless_hits"), qint64(e.ownerlessHits)},
				{QStringLiteral("native_trigger_skips"), qint64(e.nativeTriggerSkips)},
				{QStringLiteral("empty_trigger_skips"), qint64(e.emptyTriggerSkips)},
				{QStringLiteral("empty_record_skips"), qint64(e.emptyRecordSkips)}};
		}
	}
	QVariantList skills;
	{
		QStringList names = profile.skills.keys();
		std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
			return profile.skills[a].ns > profile.skills[b].ns;
		});
		for (const QString &name : names) {
			const auto &s = profile.skills[name];
			skills << QVariantMap{{QStringLiteral("skill"), name},
				{QStringLiteral("calls"), qint64(s.calls)}, {QStringLiteral("hits"), qint64(s.hits)},
				{QStringLiteral("ns"), qint64(s.ns)}, {QStringLiteral("c_calls"), qint64(s.cCalls)},
				{QStringLiteral("global"), qint64(s.global)}, {QStringLiteral("native_skips"), qint64(s.nativeSkips)}};
		}
	}
	QVariantMap result{
		{QStringLiteral("game_ns"), profile.gameStartNs ? qint64(perfNowNs() - profile.gameStartNs) : 0},
		{QStringLiteral("top_level_inclusive_ns"), qint64(profile.topLevelInclusiveNs)},
		{QStringLiteral("sort_ns"), qint64(profile.sortNs)},
		{QStringLiteral("v2_scan_ns"), qint64(profile.v2ScanNs)},
		{QStringLiteral("lua_protected_calls"),
		 qint64(LuaRuntime::protectedCallCount() - profile.luaProtectedCallsAtStart)},
		{QStringLiteral("lua_c_calls"), qint64(perfLuaCCalls - profile.luaCCallsAtStart)},
		{QStringLiteral("lua_c_calls_in_triggerable"), qint64(profile.luaCCallsInTriggerable)},
		{QStringLiteral("sort_index_ns"), qint64(profile.sortIndexNs)},
		{QStringLiteral("sort_index_rebuilds"), qint64(profile.sortIndexRebuilds)},
		{QStringLiteral("sort_priority_ns"), qint64(profile.sortPriorityNs)},
		{QStringLiteral("sort_owner_ns"), qint64(profile.sortOwnerNs)},
		{QStringLiteral("sort_owner_checks"), qint64(profile.sortOwnerChecks)},
		{QStringLiteral("sort_memo_hits"), qint64(profile.sortMemoHits)},
		{QStringLiteral("sort_memo_misses"), qint64(profile.sortMemoMisses)},
		{QStringLiteral("sort_memo_resets"), qint64(profile.sortMemoResets)},
		{QStringLiteral("dbg_has_skill_calls"), qint64(profile.dbgHasSkillCalls)},
		{QStringLiteral("dbg_has_skill_ns"), qint64(profile.dbgHasSkillNs)},
		{QStringLiteral("dbg_owns_ns"), qint64(profile.dbgOwnsNs)},
		{QStringLiteral("dbg_shown_ns"), qint64(profile.dbgShownNs)},
		{QStringLiteral("dbg_invalid_ns"), qint64(profile.dbgInvalidNs)},
		{QStringLiteral("dbg_cand_total"), qint64(profile.dbgCandTotal)},
		{QStringLiteral("dbg_gen_changed"), qint64(profile.dbgGenChanged)},
		{QStringLiteral("hit_pairs"), qint64(profile.hitPairs)},
		{QStringLiteral("hit_instances"), qint64(profile.hitInstances)},
		{QStringLiteral("hit_validity_ns"), qint64(profile.hitValidityNs)},
		{QStringLiteral("hit_resolve_ns"), qint64(profile.hitResolveNs)},
		{QStringLiteral("hit_prepare_ns"), qint64(profile.hitPrepareNs)},
		{QStringLiteral("hit_append_ns"), qint64(profile.hitAppendNs)},
		{QStringLiteral("cand_step_ns"), qint64(profile.candStepNs)},
		{QStringLiteral("cand_collect_ns"), qint64(profile.candCollectNs)},
		{QStringLiteral("cand_restore_ns"), qint64(profile.candRestoreNs)},
		{QStringLiteral("triggerable_lua_outer_ns"), qint64(profile.triggerableLuaOuterNs)},
		{QStringLiteral("triggerable_outer_calls"), qint64(profile.triggerableOuterCalls)},
		{QStringLiteral("record_lua_outer_ns"), qint64(profile.recordLuaOuterNs)},
		{QStringLiteral("record_outer_calls"), qint64(profile.recordOuterCalls)},
		{QStringLiteral("events"), events},
		{QStringLiteral("skills"), skills},
		{QStringLiteral("trigger_count"), qint64(m_triggerDispatchProfile.triggerCount)},
		{QStringLiteral("priority_rebuild_count"), qint64(m_triggerDispatchProfile.priorityRebuildCount)},
		{QStringLiteral("priority_skill_count"), qint64(m_triggerDispatchProfile.prioritySkillCount)},
		{QStringLiteral("priority_sort_count"), qint64(m_triggerDispatchProfile.prioritySortCount)},
		{QStringLiteral("v2_dispatch_count"), qint64(m_triggerDispatchProfile.v2DispatchCount)},
		{QStringLiteral("v2_empty_dispatch_count"), qint64(m_triggerDispatchProfile.v2EmptyDispatchCount)},
		{QStringLiteral("v2_candidate_count"), qint64(m_triggerDispatchProfile.v2CandidateCount)},
		{QStringLiteral("main_table_candidate_visit_count"),
		 qint64(m_triggerDispatchProfile.mainTableCandidateVisitCount)}
	};
	// Timers hold raw perfNowNs() ticks; "*_lua_outer_ns" comes from the wall clock.
	const qint64 ticks = perfNowNs() - perfTraceTickStart;
	const double tickNs = perfTraceTickStart && ticks > 0
		? double(perfWallNs() - perfTraceWallStart) / double(ticks) : 1.0;
	const std::function<void(QVariantMap &)> scaleTicks = [&](QVariantMap &map) {
		for (auto it = map.begin(); it != map.end(); ++it) {
			const QString &key = it.key();
			if (it->typeId() == QMetaType::QVariantMap) {
				QVariantMap inner = it->toMap();
				scaleTicks(inner);
				*it = inner;
			} else if (it->typeId() == QMetaType::QVariantList) {
				QVariantList list = it->toList();
				for (QVariant &entry : list) {
					if (entry.typeId() != QMetaType::QVariantMap) continue;
					QVariantMap inner = entry.toMap();
					scaleTicks(inner);
					entry = inner;
				}
				*it = list;
			} else if ((key == QLatin1String("ns") || key.endsWith(QLatin1String("_ns")))
				&& !key.endsWith(QLatin1String("_lua_outer_ns"))) {
				*it = qint64(double(it->toLongLong()) * tickNs);
			}
		}
	};
	scaleTicks(result);
	return result;
}

void RoomThread::markDistanceCacheDirty()
{
	m_distanceCacheDirty = true;
}

const QByteArray &RoomThread::distancePropertyName(const ServerPlayer *player)
{
	auto it = m_distancePropertyNames.constFind(player);
	if (it == m_distancePropertyNames.constEnd()) {
		m_distancePropertyNames.insert(player,
			QByteArrayLiteral("distanceTo_") + player->objectName().toLatin1());
		it = m_distancePropertyNames.constFind(player);
	}
	return it.value();
}

void RoomThread::addPlayerSkills(ServerPlayer*player, bool invoke_game_start)
{
	bool invoke_verify = false;

	{
		int total = 0, hit = 0;
		foreach (const TriggerSkill *probeSkill, player->getTriggerSkills()) {
			++total;
			if (probeSkill->objectName() == QLatin1String("testoccupy")) ++hit;
		}
		if (hit > 0 || player->hasSkill(QStringLiteral("testoccupy")))
			qWarning("V2PLAYER %s triggers=%d testoccupy=%d hasSkill=1",
			         qPrintable(player->objectName()), total, hit);
	}
	foreach (const TriggerSkill*skill, player->getTriggerSkills()) {
		addTriggerSkill(skill);

		if (invoke_game_start && skill->hasEvent(GameReady))
			invoke_verify = true;
	}

	//We should make someone trigger a whole GameReady event instead of trigger a skill only.
	if (invoke_verify)
		trigger(GameReady, room, player);
}

void RoomThread::constructTriggerTable()
{
	foreach(ServerPlayer*player, room->getPlayers())
		addPlayerSkills(player, true);
}

ServerPlayer*RoomThread::find3v3Next(QList<ServerPlayer*> &first, QList<ServerPlayer*> &second)
{
	bool all_actioned = true;
	foreach (ServerPlayer*player, room->getAlivePlayers()) {
		if (!player->hasFlag("actioned")) {
			all_actioned = false;
			break;
		}
	}

	if (all_actioned) {
		foreach (ServerPlayer*player, room->getAlivePlayers()) {
			room->setPlayerFlag(player, "-actioned");
			trigger(ActionedReset, room, player);
		}

		qSwap(first, second);
		QList<ServerPlayer*> first_alive;
		foreach (ServerPlayer*p, first) {
			if (p->isAlive())
				first_alive << p;
		}
		return room->askForPlayerChosen(first.first(), first_alive, "3v3-action", "@3v3-action");
	}

	ServerPlayer*current = room->getCurrent();
	if (current != first.first()) {
		ServerPlayer*another = nullptr;
		if (current == first.last())
			another = first.at(1);
		else
			another = first.last();
		if (!another->hasFlag("actioned") && another->isAlive())
			return another;
	}

	QList<ServerPlayer*> targets;
	do {
		targets.clear();
		qSwap(first, second);
		foreach (ServerPlayer*player, first) {
			if (!player->hasFlag("actioned") && player->isAlive())
				targets << player;
		}
	} while (targets.isEmpty());

	return room->askForPlayerChosen(first.first(), targets, "3v3-action", "@3v3-action");
}

void RoomThread::run3v3(QList<ServerPlayer*> &first, QList<ServerPlayer*> &second, GameRule*game_rule, ServerPlayer*current)
{
	try {
		forever{
			room->setCurrent(current);
			trigger(TurnStart, room, current);
			room->setPlayerFlag(current, "actioned");
			current = find3v3Next(first, second);
		}
	}catch (TriggerEvent triggerEvent) {
		if (triggerEvent == TurnBroken)
			_handleTurnBroken3v3(first, second, game_rule);
		else
			throw triggerEvent;
	}
}

void RoomThread::_handleTurnBroken3v3(QList<ServerPlayer*> &first, QList<ServerPlayer*> &second, GameRule*game_rule)
{
    ServerPlayer *next = nullptr;
    {
        // Retried TurnBroken cleanup is one cascade even when each trigger
        // returns/throws at shallow depth. Do not extend this scope into play.
        beginTriggerDispatch(TurnBroken, room->getCurrent(), false);
        const quint64 cleanupGeneration = m_budgetGeneration;
        const auto budgetGuard = qScopeGuard([&]() { leaveTriggerDispatch(cleanupGeneration); });
        try {
        for (;;) {
            triggerDispatchStep(TurnBroken, room->getCurrent());
            try {
                ServerPlayer*player = room->getCurrent();
                {
                    const qint64 cleanupEvent = interruptedPhase() != 0 ? interruptedPhase() : interruptedTurn();
                    ResolutionHistoryContextGuard context(room->resolutionHistory(), cleanupEvent,
                        room->historyRecordingEnabled() && cleanupEvent != 0);
                    trigger(TurnBroken, room, player);
                    if (player->getPhase() != Player::NotActive) {
                        game_rule->trigger(EventPhaseEnd, room, player);
                        player->changePhase(player->getPhase(), Player::NotActive);
                    }
                    if (!player->hasFlag("actioned"))
                        room->setPlayerFlag(player, "actioned");

                    reclaimCompletedTurn();
                }
                clearInterruptedTurn();
                clearInterruptedPhase();
                next = find3v3Next(first, second);
                checkTriggerDispatchAbort();
                break;
            } catch (TriggerEvent event) {
                checkTriggerDispatchAbort();
                if (event != TurnBroken) throw;
            }
        }
        } catch (const TriggerCascadeBreak &cancel) {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(cancel.cascadeId, true);
            ServerPlayer *player = room->getCurrent();
            if (player->getPhase() != Player::NotActive) {
                game_rule->trigger(EventPhaseEnd, room, player);
                player->changePhase(player->getPhase(), Player::NotActive);
            }
            if (!player->hasFlag("actioned")) room->setPlayerFlag(player, "actioned");
            reclaimCompletedTurn();
            clearInterruptedTurn();
            clearInterruptedPhase();
            next = find3v3Next(first, second);
            m_dispatchBudget.resetCascade();
        }
    }
    run3v3(first, second, game_rule, next);
}

ServerPlayer*RoomThread::findHulaoPassNext(ServerPlayer*shenlvbu, QList<ServerPlayer*> league, int stage)
{
	ServerPlayer*current = room->getCurrent();
	if (stage == 1) {
		if (current == shenlvbu) {
			foreach (ServerPlayer*p, league) {
				if (p->isAlive() && !p->hasFlag("actioned"))
					return p;
			}
			foreach (ServerPlayer*p, league) {
				if (p->isAlive())
					return p;
			}
			Q_ASSERT(false);
			return league.first();
		} else {
			return shenlvbu;
		}
	} else {
		Q_ASSERT(stage == 2);
		return current->getNextGamePlayer();
	}
}

void RoomThread::actionHulaoPass(ServerPlayer*shenlvbu, QList<ServerPlayer*> league, GameRule*game_rule, int stage)
{
	try {
		if (stage == 1) {
			forever{
				ServerPlayer*current = room->getCurrent();
				trigger(TurnStart, room, current);

				ServerPlayer*next = findHulaoPassNext(shenlvbu, league, 1);
				if (current != shenlvbu) {
					if (current->isAlive() && !current->hasFlag("actioned"))
						room->setPlayerFlag(current, "actioned");
				} else {
					bool all_actioned = true;
					foreach (ServerPlayer*player, league) {
						if (player->isAlive() && !player->hasFlag("actioned")) {
							all_actioned = false;
							break;
						}
					}
					if (all_actioned) {
						foreach (ServerPlayer*player, league) {
							if (player->hasFlag("actioned"))
								room->setPlayerFlag(player, "-actioned");
						}
						foreach (ServerPlayer*player, league) {
							if (player->isDead())
								trigger(TurnStart, room, player);
						}
					}
				}

				room->setCurrent(next);
			}
		} else {
			Q_ASSERT(stage == 2);
			forever{
				ServerPlayer*current = room->getCurrent();
				trigger(TurnStart, room, current);

				ServerPlayer*next = findHulaoPassNext(shenlvbu, league, 2);

				if (current == shenlvbu) {
					foreach (ServerPlayer*player, league) {
						if (player->isDead())
							trigger(TurnStart, room, player);
					}
				}
				room->setCurrent(next);
			}
		}
	}catch (TriggerEvent triggerEvent) {
		if (triggerEvent == StageChange) {
			stage = 2;
			trigger(triggerEvent, room, nullptr);
			foreach (ServerPlayer*player, room->getPlayers()) {
				if (player != shenlvbu) {
					if (player->hasFlag("actioned"))
						room->setPlayerFlag(player, "-actioned");

					if (player->getPhase() != Player::NotActive) {
						game_rule->trigger(EventPhaseEnd, room, player);
						player->changePhase(player->getPhase(), Player::NotActive);
					}
				}
			}

			reclaimCompletedTurn();
			room->setCurrent(shenlvbu);
			actionHulaoPass(shenlvbu, league, game_rule, 2);
		} else if (triggerEvent == TurnBroken) {
			_handleTurnBrokenHulaoPass(shenlvbu, league, game_rule, stage);
		} else
			throw triggerEvent;
	}
}

void RoomThread::_handleTurnBrokenHulaoPass(ServerPlayer*shenlvbu, QList<ServerPlayer*> league, GameRule*game_rule, int stage)
{
    ServerPlayer *next = nullptr;
    {
        // Retried TurnBroken cleanup is one cascade even when each trigger
        // returns/throws at shallow depth. Do not extend this scope into play.
        beginTriggerDispatch(TurnBroken, room->getCurrent(), false);
        const quint64 cleanupGeneration = m_budgetGeneration;
        const auto budgetGuard = qScopeGuard([&]() { leaveTriggerDispatch(cleanupGeneration); });
        try {
        for (;;) {
            triggerDispatchStep(TurnBroken, room->getCurrent());
            try {
                ServerPlayer*player = room->getCurrent();
                {
                    const qint64 cleanupEvent = interruptedPhase() != 0 ? interruptedPhase() : interruptedTurn();
                    ResolutionHistoryContextGuard context(room->resolutionHistory(), cleanupEvent,
                        room->historyRecordingEnabled() && cleanupEvent != 0);
                    trigger(TurnBroken, room, player);
                    next = findHulaoPassNext(shenlvbu, league, stage);
                    if (player->getPhase() != Player::NotActive) {
                        game_rule->trigger(EventPhaseEnd, room, player);
                        player->changePhase(player->getPhase(), Player::NotActive);
                        if (player != shenlvbu && stage == 1)
                            room->setPlayerFlag(player, "actioned");
                    }
                    reclaimCompletedTurn();
                }
                clearInterruptedTurn();
                clearInterruptedPhase();
                checkTriggerDispatchAbort();
                break;
            } catch (TriggerEvent event) {
                checkTriggerDispatchAbort();
                if (event != TurnBroken) throw;
            }
        }
        } catch (const TriggerCascadeBreak &cancel) {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(cancel.cascadeId, true);
            ServerPlayer *player = room->getCurrent();
            next = findHulaoPassNext(shenlvbu, league, stage);
            if (player->getPhase() != Player::NotActive) {
                game_rule->trigger(EventPhaseEnd, room, player);
                player->changePhase(player->getPhase(), Player::NotActive);
                if (player != shenlvbu && stage == 1) room->setPlayerFlag(player, "actioned");
            }
            reclaimCompletedTurn();
            clearInterruptedTurn();
            clearInterruptedPhase();
            m_dispatchBudget.resetCascade();
        }
    }
    room->setCurrent(next);
    actionHulaoPass(shenlvbu, league, game_rule, stage);
}

bool RoomThread::enableManagedTurns(const GameState::ProviderRegistry &registry, QString *error)
{
    if (isRunning() || m_managedRegistry || room->managedState().worldStore()) {
        if (error) *error = QStringLiteral("managed turn configuration must precede enrollment and worker start");
        return false;
    }
    m_managedRegistry = std::make_unique<GameState::ProviderRegistry>(registry);
    return true;
}

bool RoomThread::isManagedTurnBoundary() const
{
    return m_managedBoundary && event_stack.isEmpty() && !hasActiveCascade()
        && !isNativeCommitActive() && !isDyingEventActive()
        && !m_authorCallbackDepth && !m_operationRootActive && !m_joinOnlyDepth
        && !m_interruptedTurnEventId && !m_interruptedPhaseEventId
        && m_deferredAnytime.isEmpty() && m_deferredReveals.isEmpty()
        && room->roomRuntime()->lua().isCurrentThreadOwner();
}

bool RoomThread::setManagedLuaProviders(const QString &gameProvider, const QString &aiProvider)
{
    if (isRunning() || room->managedState().worldStore()) return false;
    m_managedGameProvider = gameProvider;
    m_managedAiProvider = aiProvider;
    return true;
}

void RoomThread::invalidateManagedTurns(const QString &reason)
{
    if (m_managedRegistry && m_managedFailure.isEmpty()) m_managedFailure = reason;
}

void RoomThread::setTimelineCommitObserver(TimelineCommitObserver observer)
{
    // Configure before the worker starts. Consumers must retry durable writes
    // against this generation; failure cannot undo an already committed game.
    if (!isRunning()) m_timelineCommitObserver = std::move(observer);
}

bool RoomThread::requestManagedRestore(GameTimeline::AnchorKind kind, QString *error)
{
    if (!m_managedRegistry || !room->roomRuntime()->lua().isCurrentThreadOwner()
        || (kind != GameTimeline::AnchorKind::PlayerTurn && kind != GameTimeline::AnchorKind::FullRound)
        || !m_managedFailure.isEmpty()) {
        if (error) *error = m_managedFailure.isEmpty()
            ? QStringLiteral("restore requires an enrolled normal game and its owner thread") : m_managedFailure;
        return false;
    }
    auto &managed = room->managedState();
    if (m_managedRestorePending) {
        if (error) *error = QStringLiteral("a managed restore is already pending");
        return false;
    }
    if (!managed.running() || !managed.worldStore()) {
        if (error) *error = QStringLiteral("managed game has not reached its first turn boundary");
        return false;
    }
    const auto &timeline = managed.worldStore()->timeline();
    GameTimeline::Anchor target;
    // Resolve against the request's time, not the later boundary where its
    // native stack finally unwinds. Between turns the latest completed turn
    // (or just-completed round) is already the preceding scope.
    const bool betweenTurns = event_stack.isEmpty();
    const bool useLatest = betweenTurns && !m_managedRestoredBoundary && (kind == GameTimeline::AnchorKind::PlayerTurn
        || GameRule::beginsNormalRound(room, room->getCurrent()));
    if (useLatest) {
        for (auto it = timeline.anchors().crbegin(); it != timeline.anchors().crend(); ++it)
            if (it->kind == kind && it->rewindable) { target = *it; break; }
    } else target = kind == GameTimeline::AnchorKind::PlayerTurn
        ? timeline.previousPlayerTurn() : timeline.previousFullRound();
    if (target.id.isEmpty()) {
        if (error) *error = QStringLiteral("requested earlier turn/round is not available");
        return false;
    }
    m_managedRestoreKind = kind;
    m_managedRestoreAnchor = target.id;
    m_managedRestorePending = true;
    return true;
}

bool RoomThread::stepNormalTurn(GameRule *gameRule, QString *error, bool executeTurn)
{
    if (!room->roomRuntime()->lua().isCurrentThreadOwner()) {
        if (error) *error = QStringLiteral("normal turn executor requires its game owner thread");
        return false;
    }
    // Once the owner attempts execution, consume this request even when an
    // early precondition fails. It must never surprise a later ordinary step.
    auto clearPendingRestore = qScopeGuard([&] {
        m_managedRestorePending = false;
        m_managedRestoreAnchor.clear();
    });
    if (!executeTurn && (!m_managedRegistry || !m_managedRestorePending)) {
        if (error) *error = QStringLiteral("restore-only entry requires an accepted managed restore");
        return false;
    }
    if (!gameRule || !room->getCurrent() || !event_stack.isEmpty() || hasActiveCascade()
        || !room->roomRuntime()->lua().isCurrentThreadOwner()) {
        if (error) *error = QStringLiteral("normal turn executor requires an idle game owner and current player");
        return false;
    }
    if (m_managedRegistry) {
        // Same explicit ownership handoff as RoomThread::run's Game VM binding.
        LuaRuntime::Binding aiBinding(room->roomRuntime()->ai().lua());
        QScopedValueRollback<bool> boundary(m_managedBoundary, true);
        if (!isManagedTurnBoundary()) {
            if (error) *error = QStringLiteral("managed turn executor requires a fully unwound worker boundary");
            return false;
        }
        if (!m_managedFailure.isEmpty()) {
            if (error) *error = m_managedFailure;
            return false;
        }
        if (Config.EnableHegemony || room->getMode() != QStringLiteral("02p")
            || typeid(*gameRule) != typeid(GameRule)) {
            if (error) *error = QStringLiteral("managed turns currently admit only audited 02p normal GameRule games");
            return false;
        }
        QSet<QString> audited;
        for (const auto &provider : m_managedRegistry->providers())
            for (const auto &definition : provider.skillDefinitions) audited.insert(definition);
        for (int event = 0; event < NumOfEvents; ++event) {
            for (const auto *row : std::as_const(skill_table[event])) {
                const auto *definition = row->definition;
                if (definition != gameRule && !audited.contains(definition->objectName())) {
                    if (error) *error = QStringLiteral("unaudited active trigger: ") + definition->objectName();
                    return false;
                }
            }
            for (const auto *row : std::as_const(v2_skill_table[event])) {
                const auto *definition = row->v2;
                if (!audited.contains(definition->objectName())) {
                    if (error) *error = QStringLiteral("unaudited active v2 trigger: ") + definition->objectName();
                    return false;
                }
            }
        }
        auto &managed = room->managedState();
        if (!managed.worldStore()) {
            if (!managed.initializeRunning(*m_managedRegistry, error)) return false;
            if ((!m_managedGameProvider.isEmpty()
                 && !managed.installLuaProvider(room->roomRuntime()->lua(), m_managedGameProvider, error))
                || (!m_managedAiProvider.isEmpty()
                 && !managed.installLuaProvider(room->roomRuntime()->ai().lua(), m_managedAiProvider, error))) {
                m_managedFailure = error ? *error : QStringLiteral("managed Lua installation failed");
                return false;
            }
        }
        if (m_managedRestorePending) {
            m_managedRestorePending = false;
            const auto &timeline = managed.worldStore()->timeline();
            const auto anchor = timeline.anchor(m_managedRestoreAnchor);
            if (anchor.id.isEmpty() || anchor.kind != m_managedRestoreKind) {
                if (error) *error = QStringLiteral("requested earlier turn/round is not available");
                return false;
            }
            auto candidate = managed.prepareRestore(anchor.id, error);
            if (!candidate || !managed.publish(std::move(*candidate), error)) return false;
            m_managedRestoredBoundary = !executeTurn;
            room->m_requests->commitManagedGeneration(timeline.generation());
            if (room->m_statisticsStarted && !room->commitStatisticsTimelineRestore(
                timeline.generation(), timeline.branchId(),
                anchor.kind == GameTimeline::AnchorKind::PlayerTurn
                    ? QStringLiteral("previous_player_turn") : QStringLiteral("full_round"),
                anchor.id.toLongLong()))
                emit room->room_message(QStringLiteral("Game restored; statistics are quarantined pending durable timeline retry"));
            markDistanceCacheDirty();
            markSkillDescriptionsDirty();
            m_playerUiStateDirty = true;
            // Side effects are strictly after native + Game/AI state publication.
            // A statistics observer failure does not revert the game generation.
            if (m_timelineCommitObserver) {
                try { m_timelineCommitObserver(timeline, anchor); }
                catch (...) { emit room->room_message(QStringLiteral("Timeline consumer failed after commit; retry this generation")); }
            }
            for (auto *player : room->getPlayers())
                if (player->isOnline()) room->m_playerLifecycle->marshal(player, true);
            if (!executeTurn) return true;
        } else if (m_managedRestoredBoundary) {
            // This restored anchor already represents the not-yet-played turn.
            if (!managed.quiescent(error)) return false;
            m_managedRestoredBoundary = false;
        } else {
            const bool beginsRound = GameRule::beginsNormalRound(room, room->getCurrent());
            const QString turnScope = QStringLiteral("turn:%1").arg(++m_managedTurnSerial);
            const QString roundScope = beginsRound
                ? QStringLiteral("round:%1").arg(turnScope)
                : managed.worldStore()->state().turn.roundScopeId;
            if (!managed.checkpointTurn(turnScope, roundScope, beginsRound, error)) return false;
        }
    }
    m_managedRestorePending = false;
    m_managedRestoreAnchor.clear();
    clearPendingRestore.dismiss(); // In-turn requests belong to the next boundary.
    // Retrying persistence never restores the game again or increments its
    // generation. A failed journal must not prevent ordinary continued play.
    if (room->statisticsRestorePending() && !room->retryStatisticsTimelineRestore())
        emit room->room_message(QStringLiteral("Statistics timeline retry remains pending"));
    if (m_managedLab) m_managedLab->beforeTurn();
    room->saveSnapshot("turn");
    trigger(TurnStart, room, room->getCurrent());
    if (!room->isFinished()) room->setCurrent(room->getCurrent()->getNextGamePlayer());
    return true;
}

void RoomThread::actionNormal(GameRule*game_rule)
{
	try {
		forever{
			// This is the sole resumable boundary: capture synchronously while
			// the previous turn is fully quiescent, immediately before the
			// complete top-level TurnStart dispatch. Extra turns enter TurnStart
			// from GameRule and therefore never pass through this hook.
			QString error;
			if (!stepNormalTurn(game_rule, &error)) {
                emit room->room_message(error);
                // A rejected candidate/capability must not shut down this
                // worker (which would close both VMs). Keep playing the live
                // world, with no generation change or partial restoration.
                room->saveSnapshot("turn");
                trigger(TurnStart, room, room->getCurrent());
                if (!room->isFinished()) room->setCurrent(room->getCurrent()->getNextGamePlayer());
            }
			if (room->isFinished()) break;
		}
	}catch (TriggerEvent triggerEvent) {
		if (triggerEvent == TurnBroken)
			_handleTurnBrokenNormal(game_rule);
		else
			throw triggerEvent;
	}
}

void RoomThread::_handleTurnBrokenNormal(GameRule*game_rule)
{
    ServerPlayer *next = nullptr;
    {
        // Retried TurnBroken cleanup is one cascade even when each trigger
        // returns/throws at shallow depth. Do not extend this scope into play.
        beginTriggerDispatch(TurnBroken, room->getCurrent(), false);
        const quint64 cleanupGeneration = m_budgetGeneration;
        const auto budgetGuard = qScopeGuard([&]() { leaveTriggerDispatch(cleanupGeneration); });
        try {
        for (;;) {
            triggerDispatchStep(TurnBroken, room->getCurrent());
            try {
                ServerPlayer*player = room->getCurrent();
                {
                    const qint64 cleanupEvent = interruptedPhase() != 0 ? interruptedPhase() : interruptedTurn();
                    ResolutionHistoryContextGuard context(room->resolutionHistory(), cleanupEvent,
                        room->historyRecordingEnabled() && cleanupEvent != 0);
                    trigger(TurnBroken, room, player);
                    next = player->getNextGamePlayer();
                    if (player->getPhase() != Player::NotActive) {
                        game_rule->trigger(EventPhaseEnd, room, player);
                        player->changePhase(player->getPhase(), Player::NotActive);
                    }
                    reclaimCompletedTurn();
                }
                clearInterruptedTurn();
                clearInterruptedPhase();
                checkTriggerDispatchAbort();
                break;
            } catch (TriggerEvent event) {
                checkTriggerDispatchAbort();
                if (event != TurnBroken) throw;
            }
        }
        } catch (const TriggerCascadeBreak &cancel) {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(cancel.cascadeId, true);
            ServerPlayer *player = room->getCurrent();
            next = player->getNextGamePlayer();
            if (player->getPhase() != Player::NotActive) {
                game_rule->trigger(EventPhaseEnd, room, player);
                player->changePhase(player->getPhase(), Player::NotActive);
            }
            reclaimCompletedTurn();
            clearInterruptedTurn();
            clearInterruptedPhase();
            m_dispatchBudget.resetCascade();
        }
    }
    room->setCurrent(next);
    actionNormal(game_rule);
}

void RoomThread::run()
{
	const bool previousCallTiming = LuaRuntime::setProtectedCallTiming(m_perfTraceEnabled);
	const auto restoreCallTiming = qScopeGuard([previousCallTiming]() {
		LuaRuntime::setProtectedCallTiming(previousCallTiming);
	});
	LuaRuntime::Binding luaBinding(room->roomRuntime()->lua());
	GameRng::Binding rngBinding(room->roomRuntime()->rng());
	Sanguosha->registerRoom(room);
	CrashHandler::setLuaState(room->getLuaState());
	auto runtimeCleanup = qScopeGuard([]() {
		CrashHandler::setLuaState(nullptr);
		Sanguosha->unregisterRoom();
	});
	if (m_perfTraceEnabled) {
		m_triggerDispatchProfile.gameStartNs = perfNowNs();
		perfTraceTickStart = m_triggerDispatchProfile.gameStartNs;
		perfTraceWallStart = perfWallNs();
		m_triggerDispatchProfile.luaProtectedCallsAtStart = LuaRuntime::protectedCallCount();
		m_triggerDispatchProfile.luaCCallsAtStart = perfLuaCCalls;
		if (room->getLuaState())
			lua_sethook(room->getLuaState(), &perfLuaCallHook, LUA_MASKCALL, 0);
	}
	bool turnReclamationRegistered = false;
	auto turnReclaimCleanup = qScopeGuard([this, &turnReclamationRegistered]() {
		if (turnReclamationRegistered)
			globalCardLifetimeManager().endTurnReclamation(room->roomRuntime());
	});
	auto workerFinal = qScopeGuard([this]() {
        // Nested resolution RAII has now committed final damage and unwound.
        room->freezeBattleStatistics();
		// finalizeWorker() closes the room's Lua states, so the crash handler
		// has to drop its lua_State before that and not after.
		CrashHandler::setLuaState(nullptr);
		room->roomRuntime()->finalizeWorker();
	});
	// Keep this domain out of opportunistic/global drains until worker-final
	// cleanup has completed. Only this registered worker may drain at turn end.
	turnReclamationRegistered = globalCardLifetimeManager().beginTurnReclamation(room->roomRuntime());
	if (!turnReclamationRegistered) {
		qWarning("Cannot register the Room worker for turn-end Card reclamation");
		return;
	}
    try {
	if (m_managedLab) {
        m_managedLab->run(*this);
        return;
    }
	if (room->getPlayers().size() > 20 && room->getLuaState()) {
		// Large rooms create many short-lived Lua argument wrappers. Collect them
		// during play instead of leaving a long finalizer backlog for lua_close.
		// Switch at the idle worker boundary under the normal Lua lifetime pin.
		LuaRuntime::LuaInvocationScope invocation(room->roomRuntime()->lua());
		lua_gc(room->getLuaState(), LUA_GCGEN, 0, 0);
	}

	const bool legacyLinkedCards = Sanguosha->getTriggerSkill(QStringLiteral("#shixinrumo_global")) != nullptr;
	for (const TriggerSkill *triggerSkill : Sanguosha->getGlobalTriggerSkills()) {
		if (legacyLinkedCards && triggerSkill->objectName() == QLatin1String("#linked-card-rule")) continue;
		addTriggerSkill(triggerSkill);
	}

	static QList<const EquipCard*> equips = Sanguosha->findChildren<const EquipCard*>();
	foreach (const EquipCard*e, equips) {
        // The card keeps its canonical name; imported equipment owns an heg_
        // definition. Register records before installation/removal can occur.
        const Skill *equipmentSkill = Sanguosha->getSkill(e);
        addTriggerSkill(qobject_cast<const TriggerSkill *>(equipmentSkill));
        if (equipmentSkill && Config.EnableHegemony
            && equipmentSkill->objectName().startsWith(QLatin1String("heg_"))) {
            // A ViewAsSkill root (for example WoodenOx) may have trigger-only
            // companions even though the root itself is not a TriggerSkill.
            for (const Skill *related : Sanguosha->getRelatedSkills(equipmentSkill->objectName()))
                addTriggerSkill(qobject_cast<const TriggerSkill *>(related));
        }
    }

	GameRule *game_rule = Config.EnableHegemony ? new HegemonyRule(this)
		: (room->getMode() == "04_1v3" ? new HulaoPassMode(this) : new GameRule(this));
	addTriggerSkill(game_rule);

	// start game
	try {
		QList<ServerPlayer*> warm, cool, first, second;
		if (room->getMode() == "06_3v3") {
			foreach (ServerPlayer*player, room->getPlayers()) {
				switch (player->getRoleEnum()) {
				case Player::Lord: warm.prepend(player); break;
				case Player::Loyalist: warm.append(player); break;
				case Player::Renegade: cool.prepend(player); break;
				case Player::Rebel: cool.append(player); break;
				}
			}
			if (room->askForOrder(cool.first(), "cool") == "warm") {
				second = cool;
				first = warm;
			} else {
				first = cool;
				second = warm;
			}
		}
		room->removeDerivativeCards();
		room->beginBattleStatistics();
		room->beginNumericStateHistory();
		constructTriggerTable();
		trigger(GameReady, room, nullptr);
		room->markGameReadyCompleted();
        if (m_sampleOpening) {
            qInfo() << "OPENING_READY_RETURNED";
            profileOpeningHistory("ready");
        }
		if (room->getMode() == "06_3v3") {
			run3v3(first, second, game_rule, first.first());
		} else if (room->getMode() == "04_1v3") {
			ServerPlayer*shenlvbu = room->getLord();
			QList<ServerPlayer*> league = room->getAlivePlayers();
			league.removeOne(shenlvbu);
			room->setCurrent(league.first());
			actionHulaoPass(shenlvbu, league, game_rule, 1);
		} else {
			if (room->getMode() == "02_1v1") {
				ServerPlayer*first = room->getAlivePlayers().first();
				trigger(Debut, room, first);
				trigger(Debut, room, first->getNext());
				room->setCurrent(first);
			}
			actionNormal(game_rule);
		}
	}catch (TriggerEvent triggerEvent) {
		if (triggerEvent == GameFinished) {
			return;
		} else if (triggerEvent == TurnBroken || triggerEvent == StageChange) { // caused in Debut trigger
			ServerPlayer*first = room->getAlivePlayers().first();
			if (first->getRole() != "renegade")
				first = room->getAlivePlayers().at(1);
			room->setCurrent(first);
			actionNormal(game_rule);
		} else
			Q_ASSERT(false);
	}
    } catch (TriggerEvent event) {
        if (event != GameFinished) throw;
    }
}

const QList<EventTriplet>*RoomThread::getEventStack() const
{
	return &event_stack;
}

void RoomThread::sortTriggerSkills(TriggerEvent triggerEvent, Room *targetRoom, bool includeLose,
                                   const SeatScan *scan)
{
    if (suppressOptionalDispatch()) return;
    checkTriggerDispatchAbort();
    const bool independent = m_dispatchBudget.depth() == 0;
    if (independent) beginTriggerDispatch(triggerEvent, nullptr, false);
    const quint64 budgetGeneration = m_budgetGeneration;
    const auto budgetGuard = qScopeGuard([this, independent, budgetGeneration]() {
        if (independent) { leaveTriggerDispatch(budgetGeneration); m_discardOptionalFrames.remove(0); }
    });
	TriggerTable &skills = skill_table[triggerEvent];
	if (skills.length() < 2)
		return;

	const QList<ServerPlayer *> players = targetRoom->getAllPlayers(true);
	// Cache ownership only. Validity (marks, flags, invalidity skills) remains a
	// live hasSkill() query, and the existing generation tracks instance changes.
	const qint64 perfIndexStartNs = m_perfTraceEnabled ? perfNowNs() : 0;
	bool rebuilt = false;
	const auto owners = SkillOwnerIndex::forPlayers(targetRoom, players, &rebuilt);
	const quint64 generation = owners.generation;
	if (m_perfTraceEnabled && rebuilt) ++m_triggerDispatchProfile.sortIndexRebuilds;
	if (m_perfTraceEnabled) m_triggerDispatchProfile.sortIndexNs += quint64(perfNowNs() - perfIndexStartNs);
	// Seat weighting asks hasSkill(name, false) of every candidate owner. For a
	// server player that answer is a function of the skill instances (skill-set
	// generation) and of room state that advances RoomRuntime's state revision:
	// marks, flags, hp, tags (SkillInvalidityRecords), shown generals,
	// disable-show, phase, life state and card moves, which is everything the
	// hegemony gate and the InvaliditySkill callbacks read. The result is
	// therefore memoized per (player, skill) until either counter moves; both
	// counters are re-read on every lookup, so a callback that mutates state in
	// the middle of a sort invalidates the memo at once. The include-lose form
	// (addTriggerSkill) is ownership only and stays live.
	RoomRuntime *memoRuntime = targetRoom->roomRuntime();
	// v2cand diagnostic: break one hasSkill call into its three component
	// lookups plus the call itself; only runs with RoomThreadPerfTrace on.
	const auto dbgProbeHasSkill = [&](ServerPlayer *player, const QString &name, bool lose) {
		++m_triggerDispatchProfile.dbgHasSkillCalls;
		const qint64 t0 = perfNowNs();
		(void)player->ownsSkill(name);
		const qint64 t1 = perfNowNs();
		(void)player->hasShownSkill(name);
		const qint64 t2 = perfNowNs();
		(void)player->isSkillInvalid(name);
		const qint64 t3 = perfNowNs();
		m_triggerDispatchProfile.dbgOwnsNs += quint64(t1 - t0);
		m_triggerDispatchProfile.dbgShownNs += quint64(t2 - t1);
		m_triggerDispatchProfile.dbgInvalidNs += quint64(t3 - t2);
		const bool has = player->hasSkill(name, lose);
		m_triggerDispatchProfile.dbgHasSkillNs += quint64(perfNowNs() - t3);
		return has;
	};
	const auto refreshSortMemo = [&](quint64 memoGeneration, quint64 memoRevision) {
		if (m_sortMemoRoom != targetRoom || m_sortMemoGeneration != memoGeneration
			|| m_sortMemoRevision != memoRevision) {
			m_sortHasSkillMemo.clear();
			m_sortWeights.clear();
			m_sortMemoRoom = targetRoom;
			m_sortMemoGeneration = memoGeneration;
			m_sortMemoRevision = memoRevision;
			if (m_perfTraceEnabled) ++m_triggerDispatchProfile.sortMemoResets;
		}
	};
	const auto memoHasSkill = [&](ServerPlayer *player, const QString &name) {
		if (includeLose || !memoRuntime)
			return m_perfTraceEnabled ? dbgProbeHasSkill(player, name, includeLose)
				: player->hasSkill(name, includeLose);
		const quint64 memoGeneration = SkillSet::generation();
		const quint64 memoRevision = memoRuntime->stateRevision();
		refreshSortMemo(memoGeneration, memoRevision);
		const auto key = qMakePair(player, name);
		const auto cached = m_sortHasSkillMemo.constFind(key);
		if (cached != m_sortHasSkillMemo.constEnd()) {
			if (m_perfTraceEnabled) ++m_triggerDispatchProfile.sortMemoHits;
			return cached.value();
		}
		if (m_perfTraceEnabled) ++m_triggerDispatchProfile.sortMemoMisses;
		const bool has = m_perfTraceEnabled ? dbgProbeHasSkill(player, name, false)
			: player->hasSkill(name, false);
		// Keep the entry only if hasSkill itself left both counters untouched.
		if (SkillSet::generation() == memoGeneration && memoRuntime->stateRevision() == memoRevision)
			m_sortHasSkillMemo.insert(key, has);
		return has;
	};
    // Seat bonuses depend on the same state as memoHasSkill plus the rotated
    // roster. A change during a callback invalidates the rest of this pass.
    // Keep the full per-owner walk when collecting detailed owner timings.
    const auto seatWeight = [&](const QString &skillName) -> SeatBonus {
        const bool cache = !includeLose && memoRuntime && !m_perfTraceEnabled
            && generation == SkillSet::generation();
        const quint64 revision = cache ? memoRuntime->stateRevision() : 0;
        if (cache) {
            refreshSortMemo(generation, revision);
            if (!m_sortWeightSeats.isSharedWith(players) || m_sortWeightSeats.size() != players.size()) {
                m_sortWeightSeats = players;
                m_sortWeights.clear();
            }
            const auto found = m_sortWeights.constFind(skillName);
            if (found != m_sortWeights.cend()) return found.value();
        }
        double weight = 0;
		QString baseName;
		const int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
		const auto candidates = owners.byName.value(instanceId > 0 ? baseName : skillName);
		if (m_perfTraceEnabled) {
			m_triggerDispatchProfile.dbgCandTotal += candidates.size();
			if (SkillSet::generation() != generation) ++m_triggerDispatchProfile.dbgGenChanged;
		}
		int candidate = 0;
		for (int seat = 0; seat < players.size(); ++seat) {
			if (SkillSet::generation() == generation) {
				if (candidate == candidates.size()) break;
				const auto &owner = candidates.at(candidate++);
				seat = owner.seat;
				if (instanceId > 0 && !owner.ids.contains(instanceId)) continue;
			}
			if (memoHasSkill(players.at(seat), skillName)) {
                weight = (players.size() - seat) / 100.0;
				break;
			}
		}
        if (cache && generation == SkillSet::generation() && revision == memoRuntime->stateRevision()
            && m_sortMemoRoom == targetRoom && m_sortMemoGeneration == generation
            && m_sortMemoRevision == revision && m_sortWeightSeats.isSharedWith(players)
            && m_sortWeightSeats.size() == players.size())
            m_sortWeights.insert(skillName, SeatBonus{weight, candidates.isEmpty()});
        return {weight, candidates.isEmpty()};
    };

    // Run every live priority callback. Usually both lists are already in
    // order, so compare adjacent entries without building a pointer hash.
    const auto original = skills;
    const quint64 revision = m_triggerTableRevision[triggerEvent];
    // Same keys as the name-based seat memo, plus definition mutations
    // and the actual sorted table. Retain a value copy across nested calls.
    const bool trackRow = scan && !includeLose && memoRuntime && !m_perfTraceEnabled;
    const quint64 board = trackRow ? memoRuntime->stateRevision() : 0;
    const quint64 definitions = trackRow ? Skill::definitionMutationSerial() : 0;
    const auto *row = trackRow ? &scan->weights : nullptr;
    const bool sameOwners = row && row->room == targetRoom && row->generation == generation
        && row->definitions == definitions
        && row->seats.isSharedWith(players) && row->seats.size() == players.size()
        && row->skills.isSharedWith(original) && row->bonuses.size() == original.size();
    const bool reuse = sameOwners && row->revision == board;
    const auto previous = sameOwners ? row->bonuses : QList<SeatBonus>();
    QList<SeatBonus> bonuses;
    if (trackRow && !reuse) bonuses.reserve(original.size());
    const auto ownersCurrent = [&] {
        return generation == SkillSet::generation() && definitions == Skill::definitionMutationSerial();
    };
    QVarLengthArray<double, 256> scores;
    scores.reserve(original.size());
    bool ordered = true, previousEquipOrRule = false;
    for (qsizetype i = 0; i < original.size(); ++i) {
        const auto *traits = original.at(i);
        TriggerSkill *skill = traits->definition;
        const bool authored = !traits->gameRule;
        const bool equipOrRule = traits->equipOrRule;
        if (authored && (!scan || !scan->sharedCharge)) triggerDispatchStep(triggerEvent, nullptr, skill->objectName());
        // Exact Lua wrapper types read a native integer table and cannot
        // call out. Still read each current priority in order, retaining the
        // callback boundary for subclasses, cancellations and settlement.
        const bool direct = !authored || (traits->storedPriority && !m_settlementOwner
            && !suppressOptionalDispatch() && !m_discardOptionalFrames.contains(event_stack.size()));
        if (!direct && !enterCallbackOrigin(skill, triggerEvent, nullptr, QStringLiteral("priority"))) {
            scores.append(0);
            ordered = false;
            continue;
        }
        const auto originGuard = qScopeGuard([&] { if (!direct) m_callbackOrigins.removeLast(); });
        double priority = 0;
        const qint64 perfPriorityStartNs = m_perfTraceEnabled ? perfNowNs() : 0;
        if (direct) priority = skill->getPriority(triggerEvent);
        else invokeAuthorCallback([&]() {
            priority = skill->getPriority(triggerEvent);
        });
        checkTriggerDispatchAbort();
        const qint64 perfOwnerStartNs = m_perfTraceEnabled ? perfNowNs() : 0;
        if (m_perfTraceEnabled) m_triggerDispatchProfile.sortPriorityNs += quint64(perfOwnerStartNs - perfPriorityStartNs);
        // A mark or flag may invalidate a holder, but cannot give an
        // unowned definition a holder. A zero from failed hasSkill checks
        // must still be recomputed on a new board. Recheck after getPriority.
        const bool known = sameOwners && ownersCurrent()
            && (previous.at(i).noOwners || (reuse && board == memoRuntime->stateRevision()));
        const auto bonus = known ? previous.at(i) : seatWeight(skill->objectName());
        priority += bonus.weight;
        if (trackRow && !reuse) bonuses.append(bonus);
		if (m_perfTraceEnabled) {
			m_triggerDispatchProfile.sortOwnerNs += quint64(perfNowNs() - perfOwnerStartNs);
			++m_triggerDispatchProfile.sortOwnerChecks;
		}
        if (!scores.isEmpty() && (scores.last() < priority
                || (scores.last() == priority && previousEquipOrRule && !equipOrRule)))
            ordered = false;
        scores.append(priority);
        previousEquipOrRule = equipOrRule;
    }
    if (m_perfTraceEnabled) {
        ++m_triggerDispatchProfile.priorityRebuildCount;
        m_triggerDispatchProfile.prioritySkillCount += skills.length();
    }
    // V2 is the stable subsequence of the main table. Nested registration or
    // reordering requires both lists to be checked against the original scores.
    if (ordered && revision == m_triggerTableRevision[triggerEvent]) {
        if (trackRow && !reuse && ownersCurrent() && board == memoRuntime->stateRevision()
            && bonuses.size() == original.size())
            scan->weights = {targetRoom, generation, board, definitions, players, original, std::move(bonuses)};
        return;
    }
    QHash<const TriggerSkillTraits *, double> priorities;
    priorities.reserve(original.size());
    for (qsizetype i = 0; i < original.size(); ++i)
        priorities.insert(original.at(i), scores.at(i));

	const auto compareByPriority = [&priorities](const TriggerSkillTraits *a, const TriggerSkillTraits *b) {
		const double aPriority = priorities.value(a);
		const double bPriority = priorities.value(b);
		if (aPriority != bPriority)
			return aPriority > bPriority;

		return !a->equipOrRule && b->equipOrRule;
	};

	// Consecutive seat notifications usually keep exactly the same order.
	// Only a reorder or registration requires a nested iterator to restart.
	const auto sortIfNeeded = [&](auto &table) {
		if (std::is_sorted(table.cbegin(), table.cend(), compareByPriority)) return false;
		std::stable_sort(table.begin(), table.end(), compareByPriority);
		return true;
	};
	const bool sortedSkills = sortIfNeeded(skills);
	const bool sortedV2 = sortIfNeeded(v2_skill_table[triggerEvent]);
	if (sortedSkills || sortedV2) ++m_triggerTableRevision[triggerEvent];

    if (m_perfTraceEnabled)
        m_triggerDispatchProfile.prioritySortCount += int(sortedSkills) + int(sortedV2);
}

static QStringList mergeSkillNames(const QStringList &names)
{
	QStringList result;
	QMap<QString, int> count;
	foreach (const QString &name, names) {
		QString skillName = name;
		int multiplier = 1;
		int split = -1;
		if ((split = name.indexOf('*')) != -1) {
			skillName = name.left(split);
			multiplier = name.mid(split + 1).toInt();
		}
		count[skillName] += multiplier;
	}
	QMap<QString, int>::iterator it;
	for (it = count.begin(); it != count.end(); ++it) {
		if (it.value() > 1)
			result << QString("%1*%2").arg(it.key()).arg(it.value());
		else
			result << it.key();
	}
	return result;
}

static bool usesV2EventPriority(const TriggerSkillV2 *v2)
{
    return v2 && (v2->isEquipSkill() || v2->usesEventPriority());
}

// Freeze the order for this selection. A callback may reallocate or sort
// either live list; retries keep the original rows and recheck live state.
struct RoomThread::V2Selection {
    QVarLengthArray<const TriggerSkillTraits *, 32> entries;

    template<typename Predicate>
    void select(const RoomThread &thread, TriggerEvent event, Predicate accepts)
    {
        entries.clear();
        const auto definitions = thread.v2_skill_table[event];
        for (const auto *row : definitions)
            if (accepts(row)) entries.append(row);
    }
};

static QString skillInstanceRuntimeKey(const ServerPlayer *owner, const QString &skillName, int instanceId)
{
	return QString("%1|%2#%3").arg(owner ? owner->objectName() : QString(), skillName)
		.arg(instanceId);
}

bool RoomThread::triggerSkillSources(TriggerEvent event, Room *room, ServerPlayer *target,
    QVariant &data, const QList<SkillInstanceRef> &sources)
{
    if (suppressOptionalDispatch()) return false;
    checkTriggerDispatchAbort();
    if (!room || sources.isEmpty()) return false;
    beginTriggerDispatch(event, target);
    const quint64 budgetGeneration = m_budgetGeneration;
    const auto budgetGuard = qScopeGuard([this, budgetGeneration]() {
        leaveTriggerDispatch(budgetGeneration);
    });
    V2Selection selected;
    selected.select(*this, event, [&](const TriggerSkillTraits *row) {
        auto *skill = row->v2;
        for (const SkillInstanceRef &ref : sources) {
            if (skill->objectName() == ref.key.skillName
                || Sanguosha->getMainSkill(skill->objectName()) == Sanguosha->getSkill(ref.key.skillName)) {
                for (const auto *entry : std::as_const(selected.entries))
                    if (entry->v2 == skill) return false;
                return true;
            }
        }
        return false;
    });
    // Keep nested callbacks inside this initialization event until it unwinds.
    event_stack << EventTriplet(event, room, target);
    const int frameDepth = event_stack.size();
    const bool hadZeroDiscard = m_discardOptionalFrames.contains(0);
    bool stacked = true;
    const auto stackGuard = qScopeGuard([&]() {
        m_discardOptionalFrames.remove(frameDepth);
        if (!hadZeroDiscard) m_discardOptionalFrames.remove(0);
        if (stacked) event_stack.removeLast();
    });
    try {
        bool broken = false;
        if (!invokeAuthorCallback([&]() {
            broken = triggerV2Skills(event, room, target, data, selected, V2Pass::Group, &sources);
        })) return false;
        checkTriggerDispatchAbort();
        stacked = false;
        event_stack.removeLast();
        flushOutermostDeferredWork(room);
        checkTriggerDispatchAbort();
        return broken;
    } catch (const TriggerCascadeBreak &cancel) {
        if (suppressOptionalDispatch()) return false;
        if (m_operationRootActive || m_joinOnlyDepth || m_authorCallbackDepth || m_nativeCommitDepth
            || cancel.cascadeId != m_cascadeId) throw;
        MandatoryCleanupScope cleanup(*this);
        room->finishTriggerCascade(m_cascadeId, true);
        m_dispatchBudget.resetCascade();
        m_dispatchAbortReported = false;
        return false;
    }
}

namespace {
template <typename T>
void restoreTypedPhysicalIdentity(QVariant &data, const QVariant &physicalIdentity)
{
    const PhysicalEquipSource &admitted = static_cast<const T *>(physicalIdentity.constData())->physicalEquipSource;
    if (static_cast<const T *>(data.constData())->physicalEquipSource == admitted) return;
    static_cast<T *>(data.data())->physicalEquipSource = admitted;
}

// Restore between author callbacks, so the next interceptor observes admission
// identity while retaining mutations to cancellation, targets and effect values.
// Select once for the original type. A callback can replace the payload and
// another can change it back, so check the live type at each restoration.
auto physicalIdentityRestorer(QVariant &data)
{
    const int typeId = data.typeId();
    void (*restore)(QVariant &, const QVariant &) = nullptr;
    if (typeId == qMetaTypeId<SkillContext>()) restore = restoreTypedPhysicalIdentity<SkillContext>;
    else if (typeId == qMetaTypeId<CardUseStruct>()) restore = restoreTypedPhysicalIdentity<CardUseStruct>;
    else if (typeId == qMetaTypeId<CardEffectStruct>()) restore = restoreTypedPhysicalIdentity<CardEffectStruct>;
    else if (typeId == qMetaTypeId<CardResponseStruct>()) restore = restoreTypedPhysicalIdentity<CardResponseStruct>;
    return [&data, original = data, typeId, restore] {
        if (restore && data.typeId() == typeId) restore(data, original);
    };
}
}

bool RoomThread::triggerV2Skills(TriggerEvent triggerEvent, Room *room, ServerPlayer *target, QVariant &data,
                                V2Selection &selection, V2Pass pass,
                                const QList<SkillInstanceRef> *allowedSources,
                                bool repeatedDealSeat, bool scanPrecharged)
{
    const auto restoreIdentity = physicalIdentityRestorer(data);
    const auto invokeOrigin = [&](const TriggerSkill *definition, const QString &site,
                                  const SkillContext *context, const auto &callback) {
        if (!enterCallbackOrigin(definition, triggerEvent, target, site, context)) return false;
        const auto originGuard = qScopeGuard([&] { m_callbackOrigins.removeLast(); });
        return invokeAuthorCallback(callback);
    };
    const auto physicalGuard = qScopeGuard([&] { restoreIdentity(); });
    if (pass == V2Pass::Ordinary) {
        // Equipment keeps its position relative to legacy rules (notably BuryVictim).
        selection.entries.reserve(v2_skill_table[triggerEvent].size());
        selection.select(*this, triggerEvent, [](const TriggerSkillTraits *row) {
            return !usesV2EventPriority(row->v2);
        });
    }
    const auto &v2_skills = selection.entries;
	if (m_perfTraceEnabled) {
		++m_triggerDispatchProfile.v2DispatchCount;
		m_triggerDispatchProfile.v2CandidateCount += v2_skills.length();
	}
	if (v2_skills.isEmpty()) {
		if (m_perfTraceEnabled)
			++m_triggerDispatchProfile.v2EmptyDispatchCount;
		return false;
	}

	QMap<QString, int> triggerCounts;
	QMap<QString, int> maxMultipliers;
	QSet<QString> triggeredSkills;
	QSet<ServerPlayer *> declinedOwners;
	QMap<QString, QStringList> consumedEquipmentTargets;
	QMap<QString, QStringList> consumedContextTargets;

	// Perf trace: the scan phases (record pass, triggerable/context collection)
	// run before any player choice, so their time is pure dispatch overhead.
	// Nested dispatches insert into the hash, so look the entry up on each use.
	const bool perfEvent = m_perfTraceEnabled;
	const auto perfEv = [&]() -> TriggerDispatchProfile::EventProfile & {
		return m_triggerDispatchProfile.events[int(triggerEvent)];
	};
	if (perfEvent) perfEv().v2Candidates += quint64(v2_skills.length());
	const auto perfRecord = [&](const auto &call) {
		if (!perfEvent) { call(); return; }
		const qint64 startNs = perfNowNs();
		const bool outer = LuaRuntime::protectedCallDepth() == 0;
		const quint64 luaBefore = LuaRuntime::protectedCallOuterNs();
		call();
		auto &event = perfEv();
		++event.recordCalls;
		event.recordNs += quint64(perfNowNs() - startNs);
		if (outer) {
			++m_triggerDispatchProfile.recordOuterCalls;
			m_triggerDispatchProfile.recordLuaOuterNs += LuaRuntime::protectedCallOuterNs() - luaBefore;
		}
	};
	qint64 perfScanStartNs = perfEvent ? perfNowNs() : 0;
	const auto perfEndScan = [&](bool recordPass) {
		if (!perfEvent) return;
		const quint64 scanNs = quint64(perfNowNs() - perfScanStartNs);
		perfEv().v2ScanNs += scanNs;
		if (recordPass) perfEv().recordPassNs += scanNs;
		m_triggerDispatchProfile.v2ScanNs += scanNs;
	};
	const QList<ServerPlayer *> perfPlayers = perfEvent ? room->getAllPlayers(true) : QList<ServerPlayer *>();

	// Run once per recorded event and provide full context for each current player instance.
    MoveSample *sample = m_moveSample && m_moveSample->depth == event_stack.size() ? m_moveSample : nullptr;
    const bool fastScan = !perfEvent && !allowedSources && !m_settlementOwner
        && (triggerEvent == BeforeCardsMove || triggerEvent == CardsMoveOneTime || repeatedDealSeat);
    const bool checkEmptyRecord = fastScan && (repeatedDealSeat
        || AIWorldView::usesHighSeatCountRules(m_profileMode));
    for (const auto *traits : v2_skills) {
        auto *v2 = traits->v2;
        if (!repeatedDealSeat && !scanPrecharged) triggerDispatchStep(triggerEvent, target, v2->objectName());
        // An inherited empty record cannot observe any owner. Keep the normal
        // owner-step accounting outside a repeated delivery.
        const bool emptyRecord = checkEmptyRecord && v2->usesDefaultRecord();
        if (emptyRecord && repeatedDealSeat && v2->usesDefaultEventRecord()) continue;
        // The event's own step has already been paid. Check ownership live:
        // another seat's callback can attach the skill during this move.
        if (fastScan && v2->eventRecordRequiresOwner(triggerEvent)
            && (!target || !target->ownsSkill(v2->objectName()))) continue;
        const auto start = sample ? perfWallNs() : 0;
        const auto timeRecord = qScopeGuard([&]() {
            if (sample) sample->records[v2] += perfWallNs() - start;
        });
        if ((traits->luaTrigger && !traits->luaTrigger->on_record)
            || (traits->luaEquip && !traits->luaEquip->on_record)) {
            if (perfEvent) ++perfEv().emptyRecordSkips;
            continue;
        }
        const auto *admission = traits->admission.get();
        const bool missingMoveTag = triggerEvent == CardsMoveOneTime && admission
            && !admission->recordMoveTag.isEmpty() && !room->getTag(admission->recordMoveTag).isValid();
        // Global Lua rules run on_record inside recordEvent, before the ordinary
        // per-instance filters. The mark lookup follows getAlivePlayers().
        if (triggerEvent == CardsMoveOneTime && admission && traits->luaTrigger
            && traits->luaTrigger->canCollectTriggerContexts()
            && (missingMoveTag || admission->rejectsMoveRecord(data) || (!admission->recordMoveMark.isEmpty()
                && !room->hasAlivePlayerMark(admission->recordMoveMark)))
            && (admission->recordAfterTag.isEmpty() || room->getTag(admission->recordAfterTag).toBool())) continue;
        bool recorded = false;
        // For an exact (non-rule) LuaTriggerSkillV2 with on_record present,
        // recordEvent always returns false. Its authored callback is record below.
        if ((!fastScan || !v2->usesDefaultEventRecord())
            && (!traits->luaTrigger
                || traits->luaTrigger->canCollectTriggerContexts())) {
            perfRecord([&]() { invokeOrigin(v2, QStringLiteral("v2-recordEvent"), nullptr,
                         [&]() { recorded = v2->recordEvent(triggerEvent, room, target, data); }); });
        }
        checkTriggerDispatchAbort();
        restoreIdentity();
        if (recorded || (emptyRecord && repeatedDealSeat)) continue;
        // An on_record may also bootstrap hidden instances. Its predicates
        // become sufficient only while the live initialization tag is set.
        const bool rejected = admission
            && (((missingMoveTag || admission->rejectsRecord(triggerEvent, target, data))
                    && (admission->recordAfterTag.isEmpty() || room->getTag(admission->recordAfterTag).toBool()))
                || (!admission->recordUnlessTag.isEmpty() && room->getTag(admission->recordUnlessTag).toBool())
                || (!admission->recordUnlessPrefix.isEmpty()
                    && room->getTag(admission->recordUnlessPrefix + v2->objectName()).toBool()));
        // A full-charge walk still visits each holder and pays its step.
        // No source resolution or context is needed for the base no-op.
        const bool skipRecord = emptyRecord || rejected;
        if (skipRecord && repeatedDealSeat) continue;
		if (v2->isEquipSkill()) {
			if (skipRecord) continue;
			// Card cleanup must run even after onUninstall has detached the skill.
			// This is one event record, not a synthetic Player skill instance.
			SkillContext recordCtx;
			recordCtx.skill_name = v2->objectName();
			recordCtx.owner = target;
			recordCtx.invoker = target;
			recordCtx.original_data = &data;
			recordCtx.current_event = triggerEvent;
			perfRecord([&]() { invokeOrigin(v2, QStringLiteral("v2-record"), &recordCtx, [&]() { v2->record(triggerEvent, room, target, recordCtx); }); });
			checkTriggerDispatchAbort();
			restoreIdentity();
			continue;
		}
        const bool once = target && !allowedSources && v2->isGlobal() && v2->recordsOncePerEvent();
        const auto recordPlayers = once ? QList<ServerPlayer *>() : room->getAllPlayers(true);
        const QString recordName = v2->objectName();
        const auto recordOwners = once ? SkillOwnerIndex() : SkillOwnerIndex::forPlayers(room, recordPlayers);
        if (!recordOwners.byName.contains(recordName)) {
            // No seat holds this global skill, or its record reads only the event.
            // Record once for the event target; a targetless or source-scoped
            // dispatch keeps the per-holder records.
            if (!skipRecord && target && v2->isGlobal() && !v2->isEquipSkill()) {
                SkillContext recordCtx;
                recordCtx.skill_name = v2->objectName();
                recordCtx.owner = target;
                recordCtx.invoker = target;
                recordCtx.original_data = &data;
                recordCtx.current_event = triggerEvent;
                recordCtx.amount = v2->getBaseAmount();
                perfRecord([&]() { invokeOrigin(v2, QStringLiteral("v2-record"), &recordCtx, [&]() { v2->record(triggerEvent, room, target, recordCtx); }); });
                checkTriggerDispatchAbort();
                restoreIdentity();
            }
            continue;
        }
        // Only a repeated, already charged walk can omit other holders.
        // A duplicated name must keep the authored name comparison, and
        // before global initialization every seat can still do real work.
        int ownerSeat = -1;
        quint64 names = 0;
        const auto ownerFilterActive = [&] {
            return v2->recordsAtOwnerSeat() || (admission && !admission->ownerTargetAfter.isEmpty()
                && room->getTag(admission->ownerTargetAfter).toBool());
        };
        if (fastScan && repeatedDealSeat && target && ownerFilterActive()
            && recordOwners.byName.value(recordName).size() >= 16
            && RoomRoster::playersByName(room->getPlayers()).value(target->objectName()) == target) {
            names = Player::objectNameGeneration();
            ownerSeat = int(RoomRoster::actionOrder(recordPlayers).value(target, -1));
        }
        recordOwners.visitOwners(recordPlayers, v2, recordName,
                [&](ServerPlayer *owner, const QList<int> &instanceIds, bool indexed) {
			for (int instanceId : instanceIds) {
                if (!repeatedDealSeat || !indexed) triggerDispatchStep(triggerEvent, owner, v2->objectName());
                if (skipRecord) continue;
                // Match the native record's pointer comparison, after its step.
                if (fastScan && owner != target && v2->recordsAtOwnerSeat()) continue;
                // A package may need its first record to attach the rule to all
                // seats. Once initialized only matching owners can do work.
                // Read both the tag and names live, including after nested calls.
                if (target && admission && !admission->ownerTargetAfter.isEmpty()
                    && owner != target && owner->objectName() != target->objectName()
                    && room->getTag(admission->ownerTargetAfter).toBool()) continue;
				SkillContext recordCtx;
				recordCtx.skill_name = v2->objectName();
				recordCtx.owner = owner;
				recordCtx.invoker = target;
				recordCtx.instanceID = instanceId;
				recordCtx.activationRef = SkillInstanceRef(
					owner->objectName(), SkillInstanceKey(recordCtx.skill_name, instanceId));
                if (room->isAcceptedViewAsEffect(recordCtx.activationRef)) continue;
                recordCtx.sourceRef = room->resolveSkillInstanceRootRef(recordCtx.activationRef);
                if (!recordCtx.sourceRef.isValid()) continue;
                if (allowedSources) {
                    const SkillInstanceRef root = SkillInstanceUtils::resolveRootRef(recordCtx.activationRef,
                        [room](const SkillInstanceRef &source) -> const SkillInstance * {
                            const ServerPlayer *sourceOwner = room->findPlayerByObjectName(source.ownerObjectName, true);
                            return sourceOwner ? sourceOwner->findSkillInstance(source.key.skillName, source.key.instanceID) : nullptr;
                        }, false);
                    if (!allowedSources->contains(recordCtx.activationRef) && !allowedSources->contains(root)) continue;
                }
				bool amountOk = false;
				recordCtx.amount = room->getSkillInstanceAmount(recordCtx.activationRef, &amountOk);
				if (!amountOk) recordCtx.amount = v2->getBaseAmount();
				recordCtx.original_data = &data;
				recordCtx.current_event = triggerEvent;
				perfRecord([&]() { invokeOrigin(v2, QStringLiteral("v2-record"), &recordCtx, [&]() { v2->record(triggerEvent, room, target, recordCtx); }); });
				checkTriggerDispatchAbort();
				restoreIdentity();
			}
            // A callback may rename a player, revoke the initialization tag,
            // or attach a skill. Resume the original walk at the next seat.
            return ownerSeat >= 0 && indexed && names == Player::objectNameGeneration()
                && recordOwners.generation == SkillSet::generation()
                && recordName == v2->objectName() && ownerFilterActive();
        }, qMax(0, ownerSeat));
	}
	perfEndScan(true);

	bool broken = false;

	while (!broken) {
        const bool repeatedScan = repeatedDealSeat;
        const bool firstScanPaid = scanPrecharged;
        scanPrecharged = false;
        if (!repeatedScan) triggerDispatchStep(triggerEvent, target);
        repeatedDealSeat = false; // Retries and context expansion always consume the shared budget.
        if (perfEvent) perfScanStartNs = perfNowNs();
		if (pass == V2Pass::Group && (triggerEvent == EnterDying || triggerEvent == Dying
			|| triggerEvent == AskForPeaches)) {
			const ServerPlayer *dying = data.value<DyingStruct>().who;
			if (!dying || !dying->hasFlag("Global_Dying")) break;
		}
		QList<SkillContext> skillContexts;
        const auto appendContext = [&](const SkillContext &ctx) {
            // Collecting a choice does not invoke a callback. Only a retained
            // cancellation can reject either of the two later callback sites.
            if (m_settlementOwner) {
                const auto *definition = Sanguosha->getTriggerSkill(TriggerSkillV2::parseSkillName(ctx.skill_name), ctx.instanceID);
                if (isCallbackQuarantined(definition, triggerEvent, target, QStringLiteral("v2-source"), &ctx)
                    || isCallbackQuarantined(definition, triggerEvent, target, QStringLiteral("v2-selected"), &ctx)) return;
            }
            if (m_dispatchBudget.checkContexts(quint64(skillContexts.size())) != TriggerDispatchBudget::Failure::None)
                abortTriggerDispatch(triggerEvent, ctx.owner, ctx.skill_name);
            skillContexts << ctx;
        };
		QMap<QString, QStringList> equipmentTargetPrefixes;
		QMap<QString, QStringList> contextTargetPrefixes;
		QSet<const TriggerSkillV2 *> contextSelectors;
		bool has_compulsory = false;

        for (const auto *traits : v2_skills) {
        auto *v2 = traits->v2;
        const qint64 perfCandidateStartNs = perfEvent ? perfNowNs() : (sample ? perfWallNs() : 0);
        const auto perfCandidateGuard = qScopeGuard([&]() {
            if (perfEvent) perfEv().candidateNs += quint64(perfNowNs() - perfCandidateStartNs);
            else if (sample) sample->candidates[v2] += perfWallNs() - perfCandidateStartNs;
        });
        const qint64 perfStepStartNs = perfEvent ? perfNowNs() : 0;
        if (!repeatedScan && !firstScanPaid) triggerDispatchStep(triggerEvent, target, v2->objectName());
        if ((traits->luaTrigger && (!traits->luaTrigger->can_trigger
             || (!target && !traits->luaTrigger->canCollectTriggerContexts())))
            || (traits->luaEquip && !traits->luaEquip->can_trigger)) {
            if (perfEvent) ++perfEv().emptyTriggerSkips;
            continue;
        }
        if (traits->admission
            && traits->admission->rejects(triggerEvent, *room, target, data, *v2)) {
            if (perfEvent) {
                ++perfEv().nativeTriggerSkips;
                auto &skill = m_triggerDispatchProfile.skills[v2->objectName()];
                ++skill.nativeSkips;
                skill.global = v2->isGlobal() ? 1 : 0;
            }
            continue;
        }
        const qint64 perfCollectStartNs = perfEvent ? perfNowNs() : 0;
        QList<SkillContext> supplied;
        bool collected = false;
        // The default collector is a no-op; only definitions with a selector pay
        // for the callback origin and cascade checkpoint.
        if (v2->canCollectTriggerContexts()) {
            invokeOrigin(v2, QStringLiteral("v2-collect"), nullptr,
                         [&]() { collected = v2->collectTriggerContexts(triggerEvent, room, target, data, supplied); });
            checkTriggerDispatchAbort();
        }
        const qint64 perfRestoreStartNs = perfEvent ? perfNowNs() : 0;
        restoreIdentity();
        if (perfEvent) {
            m_triggerDispatchProfile.candStepNs += quint64(perfCollectStartNs - perfStepStartNs);
            m_triggerDispatchProfile.candCollectNs += quint64(perfRestoreStartNs - perfCollectStartNs);
            m_triggerDispatchProfile.candRestoreNs += quint64(perfNowNs() - perfRestoreStartNs);
        }
        if (collected) {
            QMap<QString, QStringList> precedingTargets;
            QSet<QString> compulsoryOrderedKeys;
            for (SkillContext ctx : supplied) {
                triggerDispatchStep(triggerEvent, ctx.owner, v2->objectName());
                const QString definitionName = TriggerSkillV2::parseSkillName(ctx.skill_name);
                const auto *definition = dynamic_cast<const TriggerSkillV2 *>(Sanguosha->getTriggerSkill(definitionName));
                if (!definition || !ctx.owner) continue;
                if (room->isAcceptedViewAsEffect(ctx.activationRef)) continue;
                ServerPlayer *decisionMaker = nullptr;
                invokeOrigin(definition, QStringLiteral("v2-source"), &ctx,
                             [&] { decisionMaker = definition->triggerOrderPlayer(room, ctx); });
                if (!decisionMaker || declinedOwners.contains(decisionMaker)) continue;
                const QString key = skillInstanceRuntimeKey(ctx.owner, definitionName, ctx.instanceID)
                    + '|' + (ctx.invoker ? ctx.invoker->objectName() : QString());
                const QString orderedKey = key + '|' + QString::number(ctx.trigger_count);
                if (ctx.preferredTarget) {
                    const QString targetName = ctx.preferredTarget->objectName();
                    precedingTargets[orderedKey] << targetName;
                    if (consumedContextTargets.value(orderedKey).contains(targetName)) continue;
                    contextTargetPrefixes.insert(orderedKey + '|' + ctx.skill_name, precedingTargets.value(orderedKey));
                } else if (ctx.trigger_count < triggerCounts.value(key)) {
                    continue;
                }
                Skill::Frequency frequency = Skill::NotFrequent;
                invokeOrigin(definition, QStringLiteral("v2-source"), &ctx,
                             [&] { frequency = definition->getFrequency(ctx.owner); });
                const bool orderedCompulsory = ctx.preferredTarget
                    && !room->isGeneralHiddenForSkill(ctx.activationRef)
                    && (frequency == Skill::Compulsory || frequency == Skill::Wake);
                if (orderedCompulsory && compulsoryOrderedKeys.contains(orderedKey)) continue;
                bool prepared = false;
                invokeOrigin(definition, QStringLiteral("v2-source"), &ctx,
                             [&] { prepared = definition->prepareSource(room, ctx); });
                if (prepared) {
                    if (orderedCompulsory) compulsoryOrderedKeys.insert(orderedKey);
                    contextSelectors.insert(definition);
                    appendContext(ctx);
                }
            }
            continue;
        }
        if (fastScan && v2->usesDefaultTriggerList()) continue;
		TriggerList list;
        {
            const qint64 startNs = perfEvent ? perfNowNs() : 0;
            const quint64 cCallsBefore = perfLuaCCalls;
            const bool luaOuter = perfEvent && LuaRuntime::protectedCallDepth() == 0;
            const quint64 luaOuterBefore = luaOuter ? LuaRuntime::protectedCallOuterNs() : 0;
            invokeOrigin(v2, QStringLiteral("v2-triggerable"), nullptr,
                         [&]() { list = v2->triggerable(triggerEvent, room, target, data); });
            if (perfEvent) {
                const quint64 ns = quint64(perfNowNs() - startNs);
                if (luaOuter) {
                    ++m_triggerDispatchProfile.triggerableOuterCalls;
                    m_triggerDispatchProfile.triggerableLuaOuterNs += LuaRuntime::protectedCallOuterNs() - luaOuterBefore;
                }
                const quint64 cCalls = perfLuaCCalls - cCallsBefore;
                bool hit = false;
                for (auto it = list.cbegin(); it != list.cend(); ++it)
                    if (!it.value().isEmpty()) { hit = true; break; }
                auto &event = perfEv();
                ++event.triggerableCalls;
                event.triggerableNs += ns;
                event.triggerableCCalls += cCalls;
                if (hit) ++event.triggerableHits;
                if (v2->isGlobal()) {
                    ++event.globalCandidates;
                } else {
                    const auto owners = SkillOwnerIndex::forPlayers(room, perfPlayers);
                    if (!owners.byName.contains(v2->objectName())) {
                        ++event.ownerlessCandidates;
                        if (hit) ++event.ownerlessHits;
                    }
                }
                m_triggerDispatchProfile.luaCCallsInTriggerable += cCalls;
                auto &skill = m_triggerDispatchProfile.skills[v2->objectName()];
                ++skill.calls;
                skill.ns += ns;
                skill.cCalls += cCalls;
                skill.global = v2->isGlobal() ? 1 : 0;
                if (hit) ++skill.hits;
            }
        }
		{
			const qint64 perfRestoreStartNs = perfEvent ? perfNowNs() : 0;
			checkTriggerDispatchAbort();
			restoreIdentity();
			if (perfEvent) m_triggerDispatchProfile.candRestoreNs += quint64(perfNowNs() - perfRestoreStartNs);
		}

            // Most candidates miss. Mutable QMap iterators allocate storage
            // even for a default-constructed, empty trigger list.
			for (auto it = list.cbegin(); it != list.cend(); ++it) {
				ServerPlayer *p = it.key();
				if (!p || declinedOwners.contains(p)) continue;
				const QStringList &skills = it.value();
				if (!skills.isEmpty()) {
					for (const QString &skill : skills) {
                        triggerDispatchStep(triggerEvent, p, v2->objectName());
                        if (perfEvent) ++m_triggerDispatchProfile.hitPairs;
						QString skillName = skill;
						int multiplier = 1;
						int split = skillName.indexOf('*');
						if (split != -1) {
							multiplier = skillName.mid(split + 1).toInt();
							skillName = skillName.left(split);
						}
						QString baseName;
						int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
						skillName = baseName;
						QString orderedTargets;
						if (v2->isEquipSkill() || skill.contains("->"))
							skillName = TriggerSkillV2::parseSkillName(skill, nullptr, &orderedTargets,
								&multiplier, &instanceId);
                        // Removal callbacks belong to the public event definition, never a
                        // surviving same-named instance on the other general.
                        bool removalSource = false;
                        if (!v2->isEquipSkill() && instanceId == 0 && p == target
                            && skillName == v2->objectName() && v2->acceptsRemovalEvent(triggerEvent, data)) {
                            if (triggerEvent == GeneralRemoved) {
                                const General *removed = Sanguosha->getGeneral(data.toString());
                                removalSource = removed && removed->hasSkill(skillName, true);
                            } else if (triggerEvent == EventLoseSkill) {
                                SkillChangeStruct change;
                                removalSource = change.tryParse(data) && change.skillName == skillName
                                    && change.instanceID > 0 && !p->hasSkillInstance(skillName, change.instanceID);
                            }
                        }
                        if (v2->acceptsRemovalEvent(triggerEvent, data) && !removalSource) continue;
                        QList<int> instanceIds;
                        if (removalSource) {
                            instanceIds << 0;
                        } else if (v2->isEquipSkill()) {
							// Equipment eligibility is authoritative in its selector, including
							// virtual armor and effects pending after the card has left play.
							if (instanceId != 0 || skillName != v2->objectName()) continue;
							if (!orderedTargets.isEmpty()) {
								// Retain target identity across refreshes: discarding a target's
								// last card must not shift the next target out of the queue.
								const QString key = skillInstanceRuntimeKey(p, skillName, 0);
								const QStringList targets = orderedTargets.split('+', Qt::SkipEmptyParts);
								for (int i = 0; i < targets.size(); ++i) {
                                    triggerDispatchStep(triggerEvent, p, v2->objectName());
									if (consumedEquipmentTargets.value(key).contains(targets.at(i))) continue;
									ServerPlayer *effectTarget = room->findPlayerByObjectName(targets.at(i), true);
									if (!effectTarget) continue;
									SkillContext ctx;
									ctx.skill_name = skillName + "->" + targets.at(i) + '&' + QString::number(i + 1);
									ctx.owner = p;
									ctx.invoker = target;
									ctx.targets << effectTarget;
									ctx.preferredTarget = effectTarget;
									ctx.preferredTargetSeat = effectTarget->getSeat();
									ctx.original_data = &data;
									ctx.current_event = triggerEvent;
									ctx.amount = v2->getBaseAmount();
									ctx.trigger_count = triggerCounts.value(key);
                                    bool prepared = false;
                                    invokeOrigin(v2, QStringLiteral("v2-source"), &ctx,
                                                 [&] { prepared = v2->prepareSource(room, ctx); });
                                    if (prepared) appendContext(ctx);
									// Selecting a later target declines the preceding targets.
									equipmentTargetPrefixes.insert(p->objectName() + '|' + ctx.skill_name,
										targets.mid(0, i + 1));
                                    Skill::Frequency frequency = Skill::NotFrequent;
                                    invokeOrigin(v2, QStringLiteral("v2-source"), &ctx,
                                                 [&] { frequency = v2->getFrequency(p); });
                                    if (frequency == Skill::Compulsory && p->hasShownSkill(v2)) break;
								}
								continue;
							}
							instanceIds << 0;
						} else if (instanceId > 0) {
							const qint64 perfValidityStartNs = perfEvent ? perfNowNs() : 0;
							if (p->hasSkillInstance(skillName, instanceId)
								&& !p->isSkillInvalid(skillName, instanceId))
								instanceIds << instanceId;
							if (perfEvent) m_triggerDispatchProfile.hitValidityNs += quint64(perfNowNs() - perfValidityStartNs);
						} else {
							const qint64 perfValidityStartNs = perfEvent ? perfNowNs() : 0;
							instanceIds = p->getValidSkillInstanceIds(skillName);
							if (perfEvent) m_triggerDispatchProfile.hitValidityNs += quint64(perfNowNs() - perfValidityStartNs);
                            if (instanceIds.isEmpty() && skillName == v2->objectName()
                                && v2->isGlobal() && !v2->isEquipSkill())
                                instanceIds << 0;
						}

						foreach (int resolvedId, instanceIds) {
							const SkillInstanceRef ref(p->objectName(), SkillInstanceKey(skillName, resolvedId));
                            // Accepted continuation leaves authorize only their response prompt.
                            if (room->isAcceptedViewAsEffect(ref)) continue;
							QString key = skillInstanceRuntimeKey(p, skillName, resolvedId);
							if (!orderedTargets.isEmpty()) {
								// "name->a+b": one invocation per target, so declining one keeps the rest.
								// Unlike equipment, targets are independent: resolving one consumes only it.
								const QStringList targets = orderedTargets.split('+', Qt::SkipEmptyParts);
								for (int i = 0; i < targets.size(); ++i) {
                                    triggerDispatchStep(triggerEvent, p, v2->objectName());
									if (consumedEquipmentTargets.value(key).contains(targets.at(i))) continue;
									ServerPlayer *effectTarget = room->findPlayerByObjectName(targets.at(i), true);
									if (!effectTarget) continue;
									SkillContext ctx;
									ctx.skill_name = skillName + "->" + targets.at(i) + '&' + QString::number(i + 1);
									ctx.owner = p;
									ctx.invoker = target;
									ctx.instanceID = resolvedId;
									if (!removalSource) ctx.activationRef = ref;
									ctx.sourceRef = room->resolveSkillInstanceRootRef(ctx.activationRef);
									if (ctx.activationRef.isValid() && !ctx.sourceRef.isValid()) continue;
									bool amountOk = false;
									ctx.amount = room->getSkillInstanceAmount(ctx.activationRef, &amountOk);
									if (!amountOk) ctx.amount = v2->getBaseAmount();
									ctx.targets << effectTarget;
									ctx.preferredTarget = effectTarget;
									ctx.preferredTargetSeat = effectTarget->getSeat();
									ctx.trigger_count = triggerCounts.value(key);
									ctx.original_data = &data;
									ctx.current_event = triggerEvent;
                                    bool prepared = false;
                                    invokeOrigin(v2, QStringLiteral("v2-source"), &ctx,
                                                 [&] { prepared = v2->prepareSource(room, ctx); });
                                    if (prepared) appendContext(ctx);
									equipmentTargetPrefixes.insert(p->objectName() + '|' + ctx.skill_name,
										QStringList{targets.at(i)});
                                    Skill::Frequency frequency = Skill::NotFrequent;
                                    invokeOrigin(v2, QStringLiteral("v2-source"), &ctx,
                                                 [&] { frequency = v2->getFrequency(p); });
                                    if (frequency == Skill::Compulsory && p->hasShownSkill(v2)) break;
								}
								continue;
							}
							int currentTriggerCount = triggerCounts.value(key, 0);
							int effectiveMultiplier = qMax(multiplier, maxMultipliers.value(key, 0));
							if (currentTriggerCount >= effectiveMultiplier)
								continue;
							for (int i = 0; i < effectiveMultiplier - currentTriggerCount; ++i) {
                                triggerDispatchStep(triggerEvent, p, v2->objectName());
								SkillContext ctx;
								ctx.skill_name = skillName;
								ctx.owner = p;
								ctx.invoker = target;
								ctx.instanceID = resolvedId;
								if (!v2->isEquipSkill() && !removalSource) ctx.activationRef = ref;
								const qint64 perfResolveStartNs = perfEvent ? perfNowNs() : 0;
								ctx.sourceRef = room->resolveSkillInstanceRootRef(ctx.activationRef);
                                if (ctx.activationRef.isValid() && !ctx.sourceRef.isValid()) continue;
								bool amountOk = false;
								if (!v2->isEquipSkill())
									ctx.amount = room->getSkillInstanceAmount(ctx.activationRef, &amountOk);
								if (!amountOk) ctx.amount = v2->getBaseAmount();
								if (perfEvent) m_triggerDispatchProfile.hitResolveNs += quint64(perfNowNs() - perfResolveStartNs);
								ctx.trigger_count = currentTriggerCount + i;
								ctx.multiplier = effectiveMultiplier;
								ctx.original_data = &data;
								ctx.current_event = triggerEvent;
                                bool prepared = false;
								const qint64 perfPrepareStartNs = perfEvent ? perfNowNs() : 0;
                                invokeOrigin(v2, QStringLiteral("v2-source"), &ctx,
                                             [&] { prepared = v2->prepareSource(room, ctx); });
								const qint64 perfAppendStartNs = perfEvent ? perfNowNs() : 0;
                                if (prepared) appendContext(ctx);
								if (perfEvent) {
									m_triggerDispatchProfile.hitPrepareNs += quint64(perfAppendStartNs - perfPrepareStartNs);
									m_triggerDispatchProfile.hitAppendNs += quint64(perfNowNs() - perfAppendStartNs);
									++m_triggerDispatchProfile.hitInstances;
								}
							}
						}
					}
				}
			}
		}


        if (allowedSources) {
            // A helper belongs to its exact root grant; a sibling with the same
            // name is never initialized merely because the definition matches.
            for (int i = skillContexts.size() - 1; i >= 0; --i) {
                const SkillInstanceRef ref = skillContexts.at(i).activationRef;
                const SkillInstanceRef root = SkillInstanceUtils::resolveRootRef(ref,
                    [room](const SkillInstanceRef &source) -> const SkillInstance * {
                        const ServerPlayer *owner = room->findPlayerByObjectName(source.ownerObjectName, true);
                        return owner ? owner->findSkillInstance(source.key.skillName, source.key.instanceID) : nullptr;
                    }, false);
                if (!allowedSources->contains(ref) && !allowedSources->contains(root))
                    skillContexts.removeAt(i);
            }
        }
		if (perfEvent) perfEv().contexts += quint64(skillContexts.size());
		perfEndScan(false);
		if (skillContexts.isEmpty())
			break;

        // Resolve each context's decision maker once for this selection pass.
        // Owners, invokers and effect targets may all be different. Keep the
        // original rotated seat order, then the original order within that seat.
        ServerPlayer *chooser = nullptr;
        {
            const auto seats = room->getAllPlayers(true);
            if (seats.isEmpty()) break;
            const auto positions = RoomRoster::actionOrder(seats);
            qsizetype first = seats.size();
            QVarLengthArray<ServerPlayer *, 16> decisionMakers;
            decisionMakers.reserve(skillContexts.size());
            for (const SkillContext &ctx : std::as_const(skillContexts)) {
                const auto *definition = dynamic_cast<const TriggerSkillV2 *>(
                    Sanguosha->getTriggerSkill(TriggerSkillV2::parseSkillName(ctx.skill_name)));
                ServerPlayer *decisionMaker = nullptr;
                if (definition) invokeOrigin(definition, QStringLiteral("v2-source"), &ctx,
                                             [&] { decisionMaker = definition->triggerOrderPlayer(room, ctx); });
                decisionMakers.append(decisionMaker);
                const qsizetype seat = positions.value(decisionMaker, seats.size());
                if (seat < first) {
                    first = seat;
                    chooser = decisionMaker;
                }
            }
            if (!chooser) break;
            qsizetype kept = 0;
            for (qsizetype i = 0; i < skillContexts.size(); ++i) {
                if (decisionMakers.at(i) != chooser) continue;
                if (kept != i) skillContexts[kept] = std::move(skillContexts[i]);
                ++kept;
            }
            skillContexts.resize(kept);
        }

		foreach (const SkillContext &ctx, skillContexts) {
			// A concealed compulsory copy remains optional. A revealed sibling
			// must not force this source to reveal as well.
			if (room->isGeneralHiddenForSkill(ctx.activationRef)) continue;
			const QString definitionName = TriggerSkillV2::parseSkillName(ctx.skill_name);
			const TriggerSkill *ts = Sanguosha->getTriggerSkill(definitionName, ctx.instanceID);
			// Awakening and this invocation's forced flag also remove the order
			// dialog's cancel option; concealed sources keep the gate above.
            Skill::Frequency frequency = Skill::NotFrequent;
            if (ts) invokeOrigin(ts, QStringLiteral("v2-source"), &ctx,
                                 [&] { frequency = ts->getFrequency(ctx.owner); });
			if (ctx.is_forced || frequency == Skill::Compulsory || frequency == Skill::Wake) {
				has_compulsory = true;
				break;
			}
			if (ctx.owner) {
				const auto marks = ctx.owner->markSnapshot();
				for (auto it = marks.cbegin(); it != marks.cend(); ++it) {
					if (it.key().contains(QStringLiteral("_force")) && it.key().contains(definitionName)) {
						has_compulsory = true;
						break;
					}
				}
				if (has_compulsory) break;
			}
		}

		// Return format: "skillName" or "skillName:ownerObjectName".
		QString reason = "GameRule:TriggerOrder";
		QString name;
		bool globalRule = false;
		// Global rule/record/cleanup callbacks are not player ordering choices,
		// even when Lua leaves their frequency at the default NotFrequent.
		// Resolve them through the normal cost/effect path before offering skills;
		// a concealed general source still requires its owner's reveal consent.
		for (const SkillContext &ctx : skillContexts) {
			const TriggerSkill *skill = Sanguosha->getTriggerSkill(TriggerSkillV2::parseSkillName(ctx.skill_name));
			const auto *ruleSkill = qobject_cast<const TriggerSkillV2 *>(skill);
			if (skill && (skill->isGlobal() || (ruleSkill && ruleSkill->resolvesAsRule()))
				&& !room->isGeneralHiddenForSkill(ctx.activationRef)) {
				name = SkillInstanceUtils::formatName(ctx.skill_name, ctx.instanceID);
				if (ctx.owner != chooser) name += ':' + ctx.owner->objectName();
				globalRule = true;
				break;
			}
		}
		if (name.isEmpty())
			name = room->askForTriggerOrder(chooser, reason, skillContexts, !has_compulsory, data);

		if (name == "cancel" || name.isEmpty()) {
			// Declining ends only this owner's skills; later owners still choose.
			declinedOwners.insert(chooser);
			continue;
		}

		// Parse the return value into skillName and ownerObjectName.
		QString ownerObjectName;
		QString skillName = name;
		int split = -1;
		if ((split = name.indexOf(':')) != -1) {
			skillName = name.left(split);           // Format 2: skillName:ownerObjectName.
			ownerObjectName = name.mid(split + 1);
		}

		if ((split = skillName.indexOf('*')) != -1)
			skillName = skillName.left(split);

		QString baseName;
		int instanceId = SkillInstanceUtils::parseName(skillName, baseName);
		skillName = baseName;
		const QString selectedName = skillName;
		skillName = TriggerSkillV2::parseSkillName(selectedName);

		const TriggerSkill *result_skill = Sanguosha->getTriggerSkill(skillName, instanceId);
		if (!result_skill) continue;

		TriggerSkillV2 *v2 = const_cast<TriggerSkillV2 *>(qobject_cast<const TriggerSkillV2 *>(result_skill));
		if (!v2) continue;
        triggerDispatchStep(triggerEvent, target, v2->objectName());

		// Format 2: match selected_ctx by ownerObjectName.
		SkillContext *selected_ctx = nullptr;
		for (int i = 0; i < skillContexts.size(); ++i) {
			if (skillContexts[i].skill_name == selectedName &&
				skillContexts[i].instanceID == instanceId) {
				// Format 1: ownerObjectName is empty; match owner == chooser.
				// Format 2: ownerObjectName is set; match owner->objectName() == ownerObjectName.
				if (ownerObjectName.isEmpty()) {
                    ServerPlayer *decisionMaker = nullptr;
                    invokeOrigin(v2, QStringLiteral("v2-source"), &skillContexts[i],
                                 [&] { decisionMaker = v2->triggerOrderPlayer(room, skillContexts[i]); });
                    if (decisionMaker == chooser) {
						selected_ctx = &skillContexts[i];
						break;
					}
				} else {
					if (skillContexts[i].owner && skillContexts[i].owner->objectName() == ownerObjectName) {
						selected_ctx = &skillContexts[i];
						break;
					}
				}
			}
		}
		if (!selected_ctx) {
			continue;
		}

		ServerPlayer *skill_owner = selected_ctx->owner;
		if (!skill_owner) continue;
        if (!enterCallbackOrigin(v2, triggerEvent, target, QStringLiteral("v2-selected"), selected_ctx)) {
            return false; // appendContext normally removes this exact source before selection.
        }
        const auto originGuard = qScopeGuard([&] { m_callbackOrigins.removeLast(); });
		const bool equipment = v2->isEquipSkill();
		// Hidden global rule/record callbacks are not player skill invocations. They keep
		// cost/effect and every context state, but skip the six skill observer events.
		// So is a visible global skill run for a seat with no instance or equipment of it:
		// history does not record it as skill_invoked either, and in 50p these
		// per-seat callbacks multiplied every card move by 6 full observer dispatches.
		const bool sourcelessRule = !equipment && !selected_ctx->activationRef.isValid()
			&& !selected_ctx->physicalEquipSource.isValid() && !v2->acceptsRemovalEvent(triggerEvent, data);
		const bool silentRule = globalRule && (v2->isGlobal() || v2->resolvesAsRule())
			&& (!v2->isVisible() || sourcelessRule);
		const SkillInstanceRef selectedSource = selected_ctx->activationRef;
        // Keep the admitted source immutable across cost/interceptor callbacks.
        const SkillContext sourceContext = *selected_ctx;
        const auto sourceAvailable = [&]() {
            return v2->isSourceAvailable(room, sourceContext);
        };
		if (!sourceAvailable()) continue;

		QString key = skillInstanceRuntimeKey(skill_owner, skillName, instanceId);
        if (contextSelectors.contains(v2)) {
            key += '|' + (selected_ctx->invoker ? selected_ctx->invoker->objectName() : QString());
            const QString orderedKey = key + '|' + QString::number(selected_ctx->trigger_count);
            consumedContextTargets[orderedKey] << contextTargetPrefixes.value(orderedKey + '|' + selected_ctx->skill_name);
            selected_ctx->skill_name = skillName;
        }
		if (equipment || selected_ctx->skill_name.contains("->")) {
			consumedEquipmentTargets[key] << equipmentTargetPrefixes.value(
				skill_owner->objectName() + '|' + selected_ctx->skill_name);
			// UI choices include an ordered target; callbacks use the definition ID.
			selected_ctx->skill_name = skillName;
		}
		triggerCounts[key] = triggerCounts.value(key, 0) + 1;
		triggeredSkills.insert(key);

        if (m_openingBatch && triggerEvent != NonTrigger && event_stack.size() == 2)
            ++m_openingBatch->selected[v2];
		// Format 2: use selected_ctx->owner (the skill owner) as the player for cost.
		Room::ResolutionScope resolution(*room, skillName);
		ResolutionHistoryEventGuard skillHistory(
			room->resolutionHistory(), QStringLiteral("skill"),
			room->historySkillContext(*selected_ctx), room->historyRecordingEnabled());
		triggerDispatchStep(triggerEvent, skill_owner, v2->objectName());
		bool do_cost = false;
        if (!invokeAuthorCallback([&]() {
            Room::AiSkillContextScope aiContext(*room, *selected_ctx);
            do_cost = v2->cost(triggerEvent, room, skill_owner, *selected_ctx);
        })) return false;
		checkTriggerDispatchAbort();
		restoreIdentity();
        selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
		if (!do_cost) {
			// A declined invocation also declines this event's remaining repeats.
			triggerCounts[key] = qMax(triggerCounts.value(key, 0), sourceContext.multiplier);
			skillHistory.finish(QStringLiteral("cancelled"));
			continue;
		}

		selected_ctx->current_event = EventSkillWillInvoke;
		QVariant ctx_data = QVariant::fromValue(*selected_ctx);
		if (!silentRule) trigger(EventSkillWillInvoke, room, skill_owner, ctx_data);
		*selected_ctx = ctx_data.value<SkillContext>();
		skillHistory.update(room->historySkillContext(*selected_ctx));
		maxMultipliers[key] = qMax(maxMultipliers.value(key, 0), selected_ctx->multiplier);
		if (selected_ctx->is_canceled) {
			skillHistory.finish(QStringLiteral("cancelled"));
			continue;
		}

		const bool paymentBypassed = selected_ctx->bypass_cost;
		if (!paymentBypassed) {
			selected_ctx->current_event = EventSkillPay;
			ctx_data = QVariant::fromValue(*selected_ctx);
			if (!silentRule) trigger(EventSkillPay, room, skill_owner, ctx_data);
			*selected_ctx = ctx_data.value<SkillContext>();
			skillHistory.update(room->historySkillContext(*selected_ctx));

			// Cost/interceptor callbacks may retire or block the selected source.
			// Do not pay for a replacement instance or reveal a different sibling.
			if (selected_ctx->is_canceled) {
				skillHistory.finish(QStringLiteral("cancelled"));
				continue;
			}
			if (!sourceAvailable()) {
				skillHistory.finish(QStringLiteral("source_unavailable"));
				continue;
			}
			triggerDispatchStep(triggerEvent, skill_owner, v2->objectName());
			bool do_pay = false;
            if (!invokeAuthorCallback([&]() {
                Room::AiSkillContextScope aiContext(*room, *selected_ctx);
                do_pay = v2->pay(triggerEvent, room, skill_owner, *selected_ctx);
            })) return false;
			checkTriggerDispatchAbort();
			restoreIdentity();
            selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
			if (!do_pay) {
				skillHistory.finish(QStringLiteral("pay_failed"));
				continue;
			}
		}

		selected_ctx->current_event = EventSkillTargetConfirming;
		selected_ctx->updated_targets = selected_ctx->targets;
		ctx_data = QVariant::fromValue(*selected_ctx);
		if (!silentRule) trigger(EventSkillTargetConfirming, room, skill_owner, ctx_data);
		*selected_ctx = ctx_data.value<SkillContext>();
		selected_ctx->targets = selected_ctx->updated_targets;
		skillHistory.update(room->historySkillContext(*selected_ctx));

		const bool sourceWasAlive = skill_owner->isAlive();
        if (selectedSource.isValid() && (!sourceAvailable() || !room->showGeneralForSkill(selectedSource)
            || (sourceWasAlive && !skill_owner->isAlive()) || !sourceAvailable())) {
			skillHistory.finish(QStringLiteral("source_unavailable"));
			continue;
		}
        bool invocationStarted = false;
        bool completionStarted = false;
        bool contextEventInFlight = false;
        const auto finishInvocation = [&]() {
            if (!invocationStarted || completionStarted) return;
            // Set before notifying: a completion handler may itself throw or
            // invoke another skill. This invocation must never finish twice.
            completionStarted = true;
            if (contextEventInFlight) *selected_ctx = ctx_data.value<SkillContext>();
            selected_ctx->sourceRef = sourceContext.sourceRef;
            selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
            selected_ctx->activationRef = sourceContext.activationRef;
            selected_ctx->owner = sourceContext.owner;
            selected_ctx->instanceID = sourceContext.instanceID;
            selected_ctx->current_event = EventSkillEffectFinished;
            QVariant finishedData = QVariant::fromValue(*selected_ctx);
            // Finished observers can mutate the final targets and then throw.
            // Read back on both exits while all context storage is still live.
            const auto historyGuard = qScopeGuard([&]() {
                *selected_ctx = finishedData.value<SkillContext>();
                selected_ctx->sourceRef = sourceContext.sourceRef;
                selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
                selected_ctx->activationRef = sourceContext.activationRef;
                selected_ctx->owner = sourceContext.owner;
                selected_ctx->instanceID = sourceContext.instanceID;
                skillHistory.update(room->historySkillContext(*selected_ctx));
            });
            if (!silentRule) {
                if (m_seatBroadcast)
                    m_seatBroadcast->notifyStage(EventSkillEffectFinished, v2, skill_owner, finishedData);
                else trigger(EventSkillEffectFinished, room, skill_owner, finishedData);
            }
        };
        const auto completionGuard = qScopeGuard([&]() {
            // Normal exits finish explicitly below. On unwinding, preserve the
            // original control/exception even if a cleanup observer also throws.
            try {
                finishInvocation();
            } catch (...) {
            }
        });
        if (paymentBypassed) {
            // Waiving payment never waives the quota of this accepted invocation.
            if (!invokeAuthorCallback([&]() {
                Room::AiSkillContextScope aiContext(*room, *selected_ctx);
                v2->payBypassed(triggerEvent, room, skill_owner, *selected_ctx);
            })) return false;
            checkTriggerDispatchAbort();
            restoreIdentity();
            selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
        }
        selected_ctx->current_event = EventSkillInvoking;
        ctx_data = QVariant::fromValue(*selected_ctx);
        invocationStarted = true;
        contextEventInFlight = true;
        if (!silentRule) {
            if (m_seatBroadcast)
                m_seatBroadcast->notifyStage(EventSkillInvoking, v2, skill_owner, ctx_data);
            else trigger(EventSkillInvoking, room, skill_owner, ctx_data);
        }
        *selected_ctx = ctx_data.value<SkillContext>();
        contextEventInFlight = false;
        skillHistory.update(room->historySkillContext(*selected_ctx));

        selected_ctx->current_event = EventSkillEffect;
        ctx_data = QVariant::fromValue(*selected_ctx);
        contextEventInFlight = true;
        bool skip_effect = !silentRule && trigger(EventSkillEffect, room, skill_owner, ctx_data);
        *selected_ctx = ctx_data.value<SkillContext>();
        contextEventInFlight = false;
        // Acceptance already committed payment/quota. Cancellation suppresses
        // the effect without rolling back that accepted invocation.
        skip_effect = skip_effect || selected_ctx->is_canceled;

        // Interceptors may remove the exact grant after revelation as well.
        if (!sourceAvailable()) {
            finishInvocation();
            skillHistory.finish(QStringLiteral("source_unavailable"));
            continue;
        }
        if (!skip_effect) {
            if (!invokeAuthorCallback([&]() {
                Room::AiSkillContextScope aiContext(*room, *selected_ctx);
                broken = v2->effect(triggerEvent, room, skill_owner, *selected_ctx);
            })) return false;
            checkTriggerDispatchAbort();
            restoreIdentity();
            selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;

            if (!broken && !selected_ctx->manual_effect && !selected_ctx->targets.isEmpty()) {
                foreach (ServerPlayer *t, selected_ctx->targets) {
                    triggerDispatchStep(triggerEvent, t, v2->objectName());
                    bool target_broken = false;
                    if (!invokeAuthorCallback([&]() {
                        Room::AiSkillContextScope aiContext(*room, *selected_ctx);
                        target_broken = v2->skillEffect(triggerEvent, room, skill_owner, *selected_ctx, t);
                    })) return false;
                    checkTriggerDispatchAbort();
                    restoreIdentity();
                    selected_ctx->physicalEquipSource = sourceContext.physicalEquipSource;
                    if (target_broken)
                        broken = true;
                }
            }
        }
        finishInvocation();
		skillHistory.finish(skip_effect ? QStringLiteral("skipped")
			: (broken ? QStringLiteral("broken") : QStringLiteral("completed")));
	}

	return broken;
}

void RoomThread::refreshDistanceCacheIfDirty(Room *room)
{
	if (suppressOptionalDispatch()) return;
	if (!room || !m_distanceCacheDirty) return;
	// These properties only feed client displays. A room seated entirely by
	// robots has no client to show them to; stay dirty so a later refresh still
	// runs if that changes.
    const auto roster = room->getPlayers();
    const quint64 generation = Player::controlStateGeneration();
    if (m_robotOnlyGeneration == generation && m_robotOnlyRoster.isSharedWith(roster)
        && m_robotOnlyRoster.size() == roster.size()) return;
    if (std::all_of(roster.cbegin(), roster.cend(), [](const ServerPlayer *player) {
            return player->getState() == QLatin1String("robot");
        })) {
        m_robotOnlyRoster = roster;
        m_robotOnlyGeneration = generation;
        return;
    }

	// Clear before rebuilding so nested events can schedule a later refresh.
	m_distanceCacheDirty = false;
	QList<ServerPlayer *> players = room->getAlivePlayers();
	foreach (ServerPlayer *player, players)
		distancePropertyName(player);

	foreach(ServerPlayer *from, players) {
		// Shutdown need not finish a presentation-only all-pairs refresh.
		if (isInterruptionRequested()) return;
		QHash<const ServerPlayer *, int> &lastDistances = m_lastBroadcastDistances[from];
		foreach(ServerPlayer *to, players) {
			if (from == to) continue;

			const int distance = from->distanceTo(to, 0);

			const QByteArray &propertyName = distancePropertyName(to);
			const auto lastDistance = lastDistances.constFind(to);
			const bool unchanged = lastDistance != lastDistances.constEnd()
				&& lastDistance.value() == distance;
			if (unchanged) continue;

			room->safeSetPlayerProperty(from, propertyName.constData(), distance);
			room->broadcastProperty(from, propertyName.constData());
			lastDistances.insert(to, distance);
		}
	}
}

void RoomThread::preparePlayers()
{
    // Keep skill creation and notifications immediate, but project only the
    // completed roster at startGame's existing final presentation boundary.
    QScopedValueRollback<bool> preparing(m_preparingPlayerUiState, true);
    m_playerUiStateDirty = true;
    room->preparePlayers();
}

bool RoomThread::deferPlayerUiState(ServerPlayer *player)
{
    if (suppressOptionalDispatch()) {
        m_pendingPlayerUiState.insert(player);
        return true;
    }
    // Shutdown must not spend another turn rebuilding Lua-backed presentation.
    if (isInterruptionRequested()) return true;
    if (m_flushingPlayerUiState || (event_stack.isEmpty() && !m_preparingPlayerUiState)) return false;
    m_pendingPlayerUiState.insert(player);
    return true;
}

void RoomThread::flushPlayerUiState()
{
    if (suppressOptionalDispatch()) return;
    if (isRunning() && QThread::currentThread() != this) return;
    if (!room || isInterruptionRequested() || m_flushingPlayerUiState || m_preparingPlayerUiState) return;
    const bool allPlayers = m_playerUiStateDirty;
    const bool descriptions = m_skillDescriptionsDirty.exchange(false);
    const auto pending = m_pendingPlayerUiState;
    m_playerUiStateDirty = false;
    m_pendingPlayerUiState.clear();
    if (!allPlayers && !descriptions && pending.isEmpty()) return;
    QScopedValueRollback<bool> flushing(m_flushingPlayerUiState, true);
    QScopedValueRollback<bool> refreshing(m_refreshingSkillDescriptions, true);
    // Full UI refresh already includes descriptions. Evaluate each player once,
    // retaining the live-roster order and clearing dead players' stale summaries.
    foreach (ServerPlayer *player, room->getAllPlayers(true)) {
        if (isInterruptionRequested()) return;
        if (player->isAlive() && player->getGeneral() && (allPlayers || pending.contains(player)))
            player->refreshUIState();
        else if (descriptions || allPlayers)
            player->refreshSkillDescriptionState();
    }
}

void RoomThread::markSkillDescriptionsDirty()
{
    // Signals may originate outside the room worker. Only mark here, never run Lua.
    m_skillDescriptionsDirty.store(true);
}

void RoomThread::refreshSkillDescriptions()
{
    if (isRunning() && QThread::currentThread() != this) return;
    if (m_refreshingSkillDescriptions) return;
    // Requests use the same batch boundary as ordinary deferred presentation.
    flushPlayerUiState();
}

void RoomThread::flushOutermostDeferredWork(Room *room)
{
    if (suppressOptionalDispatch()) return;
    checkTriggerDispatchAbort();
    if (!room || !event_stack.isEmpty() || isInterruptionRequested()) return;
    const bool hadDiscard = m_discardOptionalFrames.contains(0);
    const auto discardGuard = qScopeGuard([&]() {
        if (!hadDiscard) m_discardOptionalFrames.remove(0);
    });
    room->processPendingPreshows();
    checkTriggerDispatchAbort();
    room->flushHegemonyReveals();
    m_deferredReveals.clear();
    checkTriggerDispatchAbort();
    flushPlayerUiState();
    checkTriggerDispatchAbort();

	refreshDistanceCacheIfDirty(room);
    checkTriggerDispatchAbort();

	if (room->hasPendingSummons())
		room->processPendingSummons();

	checkTriggerDispatchAbort();
	room->processPendingAnytimeSkills();
    m_deferredAnytime.clear();
    checkTriggerDispatchAbort();
}

// Ordinary notifications publish the hand limit before skills run.
static bool syncsHandLimit(TriggerEvent triggerEvent)
{
	switch (triggerEvent) {
	case HpChanged:
	case MaxHpChanged:
	case CardsMoveOneTime:
	case EventAcquireSkill:
	case EventLoseSkill:
	case MarkChanged:
	case KingdomChanged:
	case Death:
	case Revive:
	case TurnStart:
	case GameStart:
		return true;
	default:
		return false;
	}
}

static bool invalidatesDistanceCache(TriggerEvent triggerEvent)
{
	switch (triggerEvent) {
	case HpChanged:
	case MaxHpChanged:
	case CardsMoveOneTime:
	case EventAcquireSkill:
	case EventLoseSkill:
	case GeneralShown:
	case GeneralHidden:
	case GeneralRemoved:
	case EventSkillAmountChanged:
	case MarkChanged:
	case KingdomChanged:
	case Death:
	case Revive:
	case TurnStart:
	case GameStart:
		return true;
	default:
		return false;
	}
}

namespace {
void recordTurnHpSnapshot(Room *room, qint64 turnId, const QString &boundary, const QString &completion);

bool useHasTarget(const CardUseStruct &use, ServerPlayer *seat)
{
    // The next observer may see a different target list after a callback.
    // The roster index follows the exact list buffer and keeps the first rank.
    return use.to.size() < 16 ? use.to.contains(seat)
                              : RoomRoster::actionOrder(use.to, RoomRoster::Order::CardTargets).contains(seat);
}
}
// ResolutionHistory facts recorded around one dispatch. The turn event guard
// itself stays in trigger() because it must span dispatchTrigger().
qint64 RoomThread::recordTriggerHistoryBefore(TriggerEvent triggerEvent, Room *room, ServerPlayer *target, const QVariant &data)
{
    // Record accepted invocations, not skill scopes opened before cost/payment.
    // Legacy adapters also emit SkillTriggered; record that path only once.
    if (room->historyRecordingEnabled()
        && (triggerEvent == EventSkillInvoking || triggerEvent == SkillTriggered)) {
        QVariantMap invocation;
        if (triggerEvent == EventSkillInvoking) {
            const SkillContext context = data.value<SkillContext>();
            if ((context.activationRef.isValid() || context.physicalEquipSource.isValid() || context.use_card)
                && !context.extra_data.toMap().value(QStringLiteral("legacy_activation")).toBool()) {
                invocation = room->historySkillContext(context);
                invocation.insert(QStringLiteral("invoked_skill"), context.activationRef.isValid()
                    ? context.activationRef.key.skillName : context.skill_name);
            }
        } else {
            invocation.insert(QStringLiteral("invoked_skill"), data.toString());
            // The legacy notification identifies its actor, not an exact source.
            invocation.insert(QStringLiteral("attribution_complete"), false);
        }
        if (!invocation.isEmpty() && target) {
            invocation.insert(QStringLiteral("player"), target->objectName());
            room->resolutionHistory().appendFact(room->currentHistoryEventId(),
                QStringLiteral("skill_invoked"), invocation);
        }
    }
	// Capture the enclosing use before callbacks can open nested uses. The
	// accepted-use fact keeps its original targets; completion is a new fact.
	const qint64 targetUseEventId = triggerEvent == TargetSpecified && room->historyRecordingEnabled()
		? room->resolutionHistory().currentEventIdOfKind(QStringLiteral("use_card")) : 0;
    // A stage fact records reaching this dispatch, even when a listener later
    // prevents its result or interrupts it. Do not infer it from actual damage.
    if (room->historyRecordingEnabled()
        && (triggerEvent == DamageCaused || triggerEvent == DamageInflicted)
        && data.canConvert<DamageStruct>()) {
        const DamageStruct damage = data.value<DamageStruct>();
        const qint64 eventId = room->resolutionHistory().currentEventIdOfKind(QStringLiteral("damage"));
        if (eventId > 0) {
            QVariantMap fact = room->historyCause(CardMoveReason(CardMoveReason::S_REASON_UNKNOWN,
                damage.from ? damage.from->objectName() : QString(), damage.reason, QString()));
            fact.insert(QStringLiteral("damage_event_id"), eventId);
            fact.insert(QStringLiteral("player"), target ? target->objectName() : QString());
            fact.insert(QStringLiteral("from"), damage.from ? damage.from->objectName() : QString());
            fact.insert(QStringLiteral("to"), damage.to ? damage.to->objectName() : QString());
            fact.insert(QStringLiteral("requested_amount"), damage.damage);
            fact.insert(QStringLiteral("nature"), int(damage.nature));
            fact.insert(QStringLiteral("chain"), damage.chain);
            fact.insert(QStringLiteral("transfer"), damage.transfer);
            fact.insert(QStringLiteral("card"), room->historyCardSnapshot(damage.card));
            room->resolutionHistory().appendFact(eventId,
                triggerEvent == DamageCaused ? QStringLiteral("damage_caused") : QStringLiteral("damage_inflicted"), fact);
        }
    } else if (room->historyRecordingEnabled() && triggerEvent == TargetConfirmed
               && target && data.canConvert<CardUseStruct>()) {
        // Observer seats still dispatch TargetConfirmed. They never write a
        // fact, so avoid copying the card leases and materializing the parent.
        const bool exact = data.userType() == qMetaTypeId<CardUseStruct>();
        if (exact) {
            const auto &live = *static_cast<const CardUseStruct *>(data.constData());
            if (!live.card || !useHasTarget(live, target)) return targetUseEventId;
        }
        const CardUseStruct use = data.value<CardUseStruct>();
        if (!exact && (!use.card || !useHasTarget(use, target))) return targetUseEventId;
        const qint64 eventId = room->resolutionHistory().currentEventIdOfKind(QStringLiteral("use_card"));
        if (eventId > 0) {
            const auto targets = RoomRoster::targetNames(use.to);
            CardMoveReason reason(CardMoveReason::S_REASON_USE,
                use.from ? use.from->objectName() : QString(), use.card->getSkillName(), QString());
            reason.m_useStruct = use;
            QVariantMap fact = room->historyCause(reason);
            fact.insert(QStringLiteral("use_event_id"), eventId);
            fact.insert(QStringLiteral("player"), target->objectName());
            fact.insert(QStringLiteral("to"), target->objectName());
            fact.insert(QStringLiteral("from"), use.from ? use.from->objectName() : QString());
            fact.insert(QStringLiteral("card"), room->historyCardSnapshot(use.card));
            room->resolutionHistory().appendFact(eventId, QStringLiteral("target_confirmed"), fact, &targets);
        }
    }
	return targetUseEventId;
}

QVariantMap RoomThread::turnHistoryData(TriggerEvent triggerEvent, Room *room, ServerPlayer *target) const
{
	QVariantMap turnData;
	if (triggerEvent == TurnStart && room) {
		turnData.insert(QStringLiteral("player"), target ? target->objectName() : QString());
		turnData.insert(QStringLiteral("extra_turn"), room->isCurrentExtraTurn());
		if (room->isCurrentExtraTurn()) {
			turnData.insert(QStringLiteral("reason"), room->getCurrentExtraTurnReason());
			const SkillInstanceRef source = room->getCurrentExtraTurnSourceRef();
			turnData.insert(QStringLiteral("cause_event_id"), room->getCurrentExtraTurnCauseEventId());
			turnData.insert(QStringLiteral("skill_name"), source.key.skillName);
			turnData.insert(QStringLiteral("skill_owner"), source.ownerObjectName);
			turnData.insert(QStringLiteral("instance_id"), source.key.instanceID);
		}
	}
	return turnData;
}

void RoomThread::recordTriggerHistoryAfter(Room *room, qint64 targetUseEventId, const QVariant &data)
{
	if (targetUseEventId > 0 && data.canConvert<CardUseStruct>()) {
		const CardUseStruct use = data.value<CardUseStruct>();
		if (use.from && use.card) {
			const auto targets = RoomRoster::targetNames(use.to);
			room->resolutionHistory().appendFact(targetUseEventId, "use_card_targets",
				{{"use_event_id", targetUseEventId}, {"from", use.from->objectName()},
				 {"player", use.from->objectName()}, {"card", room->historyCardSnapshot(use.card)},
				 {"attribution_complete", true}}, &targets);
		}
	}
}

bool RoomThread::trigger(TriggerEvent triggerEvent, Room*room, ServerPlayer*target, QVariant &data)
{
    return triggerInternal(triggerEvent, room, target, data, nullptr);
}

RoomThread::SeatBroadcast::SeatBroadcast(RoomThread *thread, TriggerEvent event, qsizetype size)
    : thread(thread), event(event)
{
    if (size < 2 || size > 1000 || thread->m_settlementOwner || !thread->m_cascadeId
        || !AIWorldView::isLargeIdentityMode(thread->m_profileMode) || thread->event_stack.isEmpty()) return;
    const auto root = thread->event_stack.constFirst().event();
    // A turn may contain several independent moves, including extra turns.
    // The caller creates a fresh walk per batch, typed move or confirmed use.
    if (root != GameReady) {
        if (root != TurnStart) return;
        if (event != BeforeCardsMoveBatch && event != PreCardsMoveBatch && event != CardsMoveBatch
            && event != BeforeCardsMove && event != CardsMoveOneTime && event != TargetConfirmed) return;
    }
    if ((event == DrawNCards || event == AfterDrawNCards || event == GameStart)
        && thread->event_stack.size() != 1) return;
    depth = thread->event_stack.size();
    count = int(size);
    cascade = thread->m_cascadeId;
}

bool RoomThread::hasCardLeavingPlace(Room &room, const CardsMoveOneTimeStruct &move,
                                     Player::Place from, const char *kind)
{
    if (move.to_place == from) return false;
    const auto *thread = room.getThread();
    auto *walk = thread ? thread->m_seatBroadcast : nullptr;
    if (walk && (walk->event != CardsMoveOneTime || walk->cascade != thread->m_cascadeId
        || thread->event_stack.size() != walk->depth + 1 || thread->m_settlementOwner))
        walk = nullptr;

    // Each broadcast belongs to one native move. Card replacement/reset bumps
    // the room revision, while an in-place payload edit detaches its Qt lists.
    const quint64 revision = walk ? room.roomRuntime()->stateRevision() : 0;
    if (walk && walk->moveMiss) {
        const auto &miss = *walk->moveMiss;
        if (miss.revision == revision && miss.from == from && miss.kind == kind
            && miss.cards.size() == move.card_ids.size() && miss.cards.constData() == move.card_ids.constData()
            && miss.origins.size() == move.from_places.size() && miss.origins.constData() == move.from_places.constData())
            return false;
    }

    bool sawKind = false;
    for (qsizetype i = 0; i < move.card_ids.size(); ++i) {
        if (move.from_places.value(i) != from) continue;
        const int id = move.card_ids.at(i);
        if (!Sanguosha->getCard(id)->isKindOf(kind)) continue;
        sawKind = true;
        if (room.getCardPlace(id) == move.to_place && room.getCardOwner(id) == move.to) return true;
    }
    if (walk && !sawKind && revision == room.roomRuntime()->stateRevision())
        walk->moveMiss = SeatBroadcast::MoveMiss{move.card_ids, move.from_places, from, kind, revision};
    return false;
}

bool RoomThread::SeatBroadcast::deliver(SeatScan &scan, TriggerEvent stage, ServerPlayer *target,
                                        QVariant &data, bool mayReuse)
{
    const quint64 revision = thread->m_triggerTableRevision[stage];
    const auto &table = thread->skill_table[stage];
    const bool same = scan.lastDelivery && scan.revision == revision && scan.tableSize == table.size();
    // A second invocation of a skill at the same seat is new work. Never
    // discount its observers or a retry just because the definition matches.
    const bool reuse = mayReuse && same && scan.lastDelivery != delivery;
    scan.lastDelivery = delivery;
    const bool stopped = thread->triggerInternal(stage, thread->room, target, data, reuse ? &scan : nullptr);
    if (stopped || revision != thread->m_triggerTableRevision[stage] || cascade != thread->m_cascadeId
        || thread->m_settlementOwner || thread->isCascadeCancelled() || thread->suppressOptionalDispatch()) {
        scan.lastDelivery = 0;
    } else if (!same) {
        scan.revision = revision;
        scan.sharedCharge = thread->m_profileMode == QLatin1String("1000p");
        scan.tableSize = table.size();
    }
    return stopped;
}

bool RoomThread::SeatBroadcast::notify(ServerPlayer *target, QVariant &data, bool mayReuse)
{
    if (!cascade || cascade != thread->m_cascadeId || thread->m_settlementOwner
        || thread->event_stack.size() != depth || ++delivery > count) {
        cascade = 0;
        return thread->trigger(event, thread->room, target, data);
    }
    QScopedValueRollback<SeatBroadcast *> scope(thread->m_seatBroadcast, mayReuse ? this : nullptr);
    return deliver(primary, event, target, data, mayReuse);
}

bool RoomThread::SeatBroadcast::notifyStage(TriggerEvent stage, const TriggerSkillV2 *definition,
                                            ServerPlayer *owner, QVariant &data)
{
    // Only direct V2 observers of this seat delivery can use its cache.
    // An observer's own descendants, direct triggers and other definitions
    // cannot consume or invalidate the outer slot.
    QScopedValueRollback<SeatBroadcast *> scope(thread->m_seatBroadcast, nullptr);
    if (thread->event_stack.size() != depth + 1 || thread->event_stack.constLast().event() != event
        || thread->m_cascadeId != cascade || thread->m_settlementOwner)
        return thread->trigger(stage, thread->room, owner, data);
    auto &scans = stage == EventSkillInvoking ? invoking : finished;
    return deliver(scans[definition], stage, owner, data, true);
}

void RoomThread::broadcastTargetConfirmed(Room *targetRoom, QVariant &data)
{
    // The native CardUsed loop notifies observers as well as targets. Keep
    // its fixed order and pass every edit on to the next seat. Only observers
    // in the same native CardUsed loop can reuse its registration table.
    const auto seats = targetRoom->getAllPlayers();
    const bool nativeUse = targetRoom == room && m_cascadeId && !m_settlementOwner
        && AIWorldView::isLargeIdentityMode(m_profileMode) && seats.size() <= 1000 && !event_stack.isEmpty()
        && event_stack.constLast().event() == CardUsed
        && (event_stack.constFirst().event() == GameReady || event_stack.constFirst().event() == TurnStart);
    if (!nativeUse) {
        for (ServerPlayer *seat : seats) trigger(TargetConfirmed, targetRoom, seat, data);
        return;
    }
    SeatBroadcast broadcast(this, TargetConfirmed, seats.size());
    for (ServerPlayer *seat : seats) {
        const auto *use = data.userType() == qMetaTypeId<CardUseStruct>()
            ? static_cast<const CardUseStruct *>(data.constData()) : nullptr;
        broadcast.notify(seat, data, use && !useHasTarget(*use, seat));
    }
}

bool RoomThread::triggerInternal(TriggerEvent triggerEvent, Room*room, ServerPlayer*target, QVariant &data,
                                 const SeatScan *scan)
{
    if (isMandatoryCleanup() && (triggerEvent == GameOverJudge || triggerEvent == BuryVictim))
        return triggerMandatoryGameRule(triggerEvent, target, data);
    if (suppressOptionalDispatch()) return false;
    // Registered definitions are shared only by this native fixed-size
    // seat walk. All other events, including nested notifications, still
    // pay event and depth charges even on a registration cache hit.
    const bool rootRepeat = scan && scan->sharedCharge
        && (triggerEvent == BeforeCardsMove || triggerEvent == CardsMoveOneTime)
        && event_stack.size() == 1 && event_stack.constFirst().event() == GameReady
        && m_openingMoveCascade && m_openingMoveCascade == m_cascadeId;
    beginTriggerDispatch(triggerEvent, target, !rootRepeat);
    const quint64 budgetGeneration = m_budgetGeneration;
    const auto budgetGuard = qScopeGuard([this, budgetGeneration]() {
        leaveTriggerDispatch(budgetGeneration);
    });
    // Other large modes keep the full charge for each seat and definition.
    if (scan && scan->sharedCharge) triggerDispatchStep(triggerEvent, target);
    // Physical provenance is native admission data. Hooks may change effect state,
    // but cannot replace this receipt with another equipment or an empty identity.
    const auto restorePhysicalIdentity = qScopeGuard(physicalIdentityRestorer(data));
	// Room APIs used by TakeoverRule must update containers and notifications
	// without replaying historical gameplay triggers during reconstruction.
	if (room && room->isRestoringTakeoverSnapshot())
		return false;
	if (!room)
		return dispatchTrigger(triggerEvent, room, target, data);
	room->processPendingPreshows();
    checkTriggerDispatchAbort();

    const qint64 targetUseEventId = recordTriggerHistoryBefore(triggerEvent, room, target, data);
    // Effects can ask for a card inside CardUsed. Bind retained AI selections
    // to this use before callbacks; the general event recorder stays post-effect.
    if (triggerEvent == CardUsed && data.canConvert<CardUseStruct>())
        room->roomRuntime()->ai().observeOriginalSDUse(triggerEvent, data.value<CardUseStruct>());
	const bool outerTurn = triggerEvent == TurnStart && event_stack.isEmpty();
    if (m_sampleOpening && outerTurn && target) qInfo() << "OPENING_TURN_BEGIN" << target->getSeat();
	// Long games: a snapshot every ten turns keeps partial runs measurable.
	if (m_perfTraceEnabled && outerTurn && ++m_triggerDispatchProfile.outerTurns % 10 == 0)
		emitPerfTrace();
	ResolutionHistoryEventGuard turnHistory(room->resolutionHistory(), QStringLiteral("turn"),
		turnHistoryData(triggerEvent, room, target), room->historyRecordingEnabled() && triggerEvent == TurnStart);
    if (turnHistory.id() != 0) recordTurnHpSnapshot(room, turnHistory.id(), "start", "running");
	bool broken = false;
	try {
		broken = dispatchTrigger(triggerEvent, room, target, data, scan);
	} catch (TriggerEvent) {
		if (triggerEvent == TurnStart && turnHistory.id() != 0)
			rememberInterruptedTurn(turnHistory.id());
		throw;
	}
	recordTriggerHistoryAfter(room, targetUseEventId, data);
	if (turnHistory.id() != 0)
        recordTurnHpSnapshot(room, turnHistory.id(), "end", broken ? "broken" : "completed");
    turnHistory.finish(broken ? QStringLiteral("broken") : QStringLiteral("completed"));
	// dispatchTrigger's CardLifetimeScope and deferred work must finish first.
	// Exceptions skip this point: the guard records an aborted turn while the
	// mode-specific phase cleanup remains responsible for control flow.
	if (outerTurn)
		reclaimCompletedTurn();
    if (m_sampleOpening && outerTurn && target) {
        qInfo() << "OPENING_TURN_RETURNED" << target->getSeat() << "broken" << broken;
        if (!m_firstTurnProfiled) {
            m_firstTurnProfiled = true;
            profileOpeningHistory("turn");
        }
    }
	// Only completed effects may settle work objectives. This is outside
	// dispatchTrigger's catch/pop cleanup; gameOver throws GameFinished.
	if (room->isWorkSession() && (triggerEvent == CardFinished || triggerEvent == DamageComplete
		|| triggerEvent == GameReady || triggerEvent == EventPhaseStart
		|| triggerEvent == EventPhaseEnd || triggerEvent == EventPhaseProceeding || outerTurn)) {
		bool enclosingEffect = false;
		for (const auto &event : event_stack) {
			// Turn/phase drivers enclose user actions; other nested effects must
			// return to their caller before a goal is allowed to terminate play.
			if (event.event() != TurnStart && event.event() != EventPhaseProceeding) {
				enclosingEffect = true;
				break;
			}
		}
		if (!enclosingEffect)
			room->evaluateWorkObjectives();
	}
    checkTriggerDispatchAbort();
	return broken;
}

void RoomThread::reclaimCompletedTurn()
{
	if (room && event_stack.isEmpty() && room->roomRuntime())
		room->roomRuntime()->reclaimTurnCards();
}

namespace {
void recordTurnHpSnapshot(Room *room, qint64 turnId, const QString &boundary,
                          const QString &completion)
{
    if (!room || !turnId || !room->historyRecordingEnabled()) return;
    ResolutionHistoryContextGuard context(room->resolutionHistory(), turnId, true);
    const QString actor = room->historyEvent(turnId).value("data").toMap().value("player").toString();
    for (ServerPlayer *player : room->getAllPlayers(true)) {
        room->resolutionHistory().appendFact(turnId, "turn_hp_snapshot",
            {{"player", player->objectName()}, {"hp", player->getHp()}, {"alive", player->isAlive()},
             {"phase", int(player->getPhase())}, {"turn_owner", actor}, {"boundary", boundary},
             {"completion", completion}, {"attribution_complete", true}});
    }
}
}

void RoomThread::rememberInterruptedTurn(qint64 eventId)
{
	m_interruptedTurnEventId = eventId;
}

qint64 RoomThread::takeInterruptedTurn()
{
	const qint64 eventId = m_interruptedTurnEventId;
	m_interruptedTurnEventId = 0;
	return eventId;
}

qint64 RoomThread::interruptedTurn() const
{
	return m_interruptedTurnEventId;
}

void RoomThread::clearInterruptedTurn()
{
    recordTurnHpSnapshot(room, m_interruptedTurnEventId, "end", "interrupted");
	m_interruptedTurnEventId = 0;
}

void RoomThread::rememberInterruptedPhase(qint64 eventId)
{
	m_interruptedPhaseEventId = eventId;
}

qint64 RoomThread::takeInterruptedPhase()
{
	const qint64 eventId = m_interruptedPhaseEventId;
	m_interruptedPhaseEventId = 0;
	return eventId;
}

qint64 RoomThread::interruptedPhase() const
{
	return m_interruptedPhaseEventId;
}

void RoomThread::clearInterruptedPhase()
{
	m_interruptedPhaseEventId = 0;
}

// A definition gets one monotonically assigned number per RoomThread. The
// same definition may occur again after a reorder or a nested registration.
// Each dispatch owns its bits, including while an inner dispatch is running.
struct RoomThread::DispatchFrame {
    V2Selection selection;
    void clear()
    {
        selection.entries.clear();
        words.clear();
    }
    bool hasVisited(int registration) const
    {
        const int word = registration / 64;
        return word < words.size() && (words.at(word) & (quint64(1) << (registration % 64)));
    }
    void markVisited(int registration)
    {
        const int word = registration / 64;
        if (word >= words.size()) {
            const auto previous = words.size();
            words.resize(word + 1);
            std::fill(words.begin() + previous, words.end(), quint64(0));
        }
        words[word] |= quint64(1) << (registration % 64);
    }
private:
    QVarLengthArray<quint64, 64> words;
};

bool RoomThread::dispatchTrigger(TriggerEvent triggerEvent, Room*room, ServerPlayer*target, QVariant &data,
                                 const SeatScan *scan)
{
    const auto restoreIdentity = physicalIdentityRestorer(data);
	if (room)
		room->throwIfStopRequested();
	CardLifetimeScope cardScope(globalCardLifetimeManager());
	if (m_perfTraceEnabled)
		++m_triggerDispatchProfile.triggerCount;
	const qint64 perfStartNs = m_perfTraceEnabled ? perfNowNs() : 0;
	if (m_perfTraceEnabled) m_triggerDispatchProfile.childNsStack << 0;
	const auto perfGuard = qScopeGuard([this, perfStartNs, triggerEvent]() {
		if (!m_perfTraceEnabled) return;
		auto &profile = m_triggerDispatchProfile;
		const quint64 inclusive = quint64(perfNowNs() - perfStartNs);
		const quint64 child = profile.childNsStack.takeLast();
		auto &event = profile.events[int(triggerEvent)];
		++event.dispatches;
		event.inclusiveNs += inclusive;
		event.exclusiveNs += inclusive > child ? inclusive - child : 0;
		if (profile.childNsStack.isEmpty()) profile.topLevelInclusiveNs += inclusive;
		else profile.childNsStack.last() += inclusive;
	});
	// push it to event stack
	EventTriplet triplet(triggerEvent, room, target);
	event_stack.push_back(triplet);
	bool stacked = true;
    const int frameDepth = event_stack.size();
    // An ordinary sort charges each authored definition before visiting its
    // priority. Reuse that charge within this event only, never for retries or
    // expansion. A mark raised by a move still runs its own complete sort.
    const quint64 initialRevision = m_triggerTableRevision[triggerEvent];
    if (scan && (scan->revision != initialRevision || m_settlementOwner
                 || scan->tableSize != skill_table[triggerEvent].size())) scan = nullptr;
    bool chargeAtSort = false;
    if (!scan && !m_settlementOwner && frameDepth > 1 && m_profileMode == QLatin1String("1000p")
        && skill_table[triggerEvent].size() >= 2) {
        const auto root = event_stack.constFirst().event();
        chargeAtSort = root == GameReady;
        if (root == TurnStart) {
            // Move records can set marks at each seat. A mark and its direct
            // V2 observers each pay for their own table, even on a retry.
            const bool observer = triggerEvent == EventSkillInvoking || triggerEvent == EventSkillEffectFinished;
            const int markIndex = frameDepth - (observer ? 2 : 1);
            if (markIndex > 1 && event_stack.at(markIndex - 1).event() == CardsMoveOneTime) {
                const auto mark = event_stack.at(markIndex).event();
                chargeAtSort = mark == MarkChange || mark == MarkChanged;
            }
        }
    }
    const bool hadZeroDiscard = m_discardOptionalFrames.contains(0);
    const auto stackGuard = qScopeGuard([this, &stacked, frameDepth, hadZeroDiscard]() {
        m_discardOptionalFrames.remove(frameDepth);
        if (!hadZeroDiscard) m_discardOptionalFrames.remove(0);
        if (stacked) event_stack.pop_back();
    });
	bool broken = false;
    // A deferred flush can re-enter after the event stack has been popped.
    // Keep a separate depth until this function has completely unwound.
    // Only storage is reused. No selected definitions or visit bits survive.
    if (m_activeDispatchFrames == m_dispatchFrames.size())
        m_dispatchFrames.append(std::make_shared<DispatchFrame>());
    auto &frame = *m_dispatchFrames.at(m_activeDispatchFrames++);
    const auto frameGuard = qScopeGuard([&]() {
        frame.clear();
        --m_activeDispatchFrames;
    });
    MoveSample *moveSample = m_moveSample && m_moveSample->depth == frameDepth ? m_moveSample : nullptr;
    qint64 edge = moveSample ? perfWallNs() : 0;
    const auto sampleUntil = [&edge](qint64 &ns) {
        const auto now = perfWallNs();
        ns += now - edge;
        edge = now;
    };
    try {
	{
		const qint64 sortStartNs = m_perfTraceEnabled ? perfNowNs() : 0;
		sortTriggerSkills(triggerEvent, room, false, scan);
		if (m_perfTraceEnabled) {
			const quint64 sortNs = quint64(perfNowNs() - sortStartNs);
			m_triggerDispatchProfile.sortNs += sortNs;
			m_triggerDispatchProfile.events[int(triggerEvent)].sortNs += sortNs;
		}
	}
    if (moveSample) sampleUntil(moveSample->sortNs);
	if (invalidatesDistanceCache(triggerEvent)) {
		m_playerUiStateDirty = true;
		markDistanceCacheDirty();
	}
    // A repeated move seat has already dirtied the full UI above. Coalesce
    // only that display pass into the existing pre-request / outer flush.
    // The first seat, split moves and ordinary rules queries stay live.
    const bool deferHandDisplay = scan && triggerEvent == CardsMoveOneTime
        && initialRevision == m_triggerTableRevision[triggerEvent]
        && AIWorldView::usesHighSeatCountRules(m_profileMode);
	if (!deferHandDisplay && syncsHandLimit(triggerEvent) && ServerPlayer::handMaxObserved(room)) {
		foreach (ServerPlayer *player, room->getAlivePlayers())
			player->broadcastHandMax();
	}
        if (moveSample) sampleUntil(moveSample->syncNs);
        const bool scanPrecharged = chargeAtSort && initialRevision == m_triggerTableRevision[triggerEvent];
        const bool stableScan = scan && initialRevision == m_triggerTableRevision[triggerEvent];
        const bool repeatedDealSeat = stableScan && scan->sharedCharge;
		invokeAuthorCallback([&]() {
            broken = triggerV2Skills(triggerEvent, room, target, data, frame.selection, V2Pass::Ordinary, nullptr,
                                     repeatedDealSeat, scanPrecharged);
        });
		if (broken) {
			stacked = false;
			event_stack.pop_back();
			flushOutermostDeferredWork(room);
            checkTriggerDispatchAbort();
			return broken;
		}
        if (moveSample) sampleUntil(moveSample->v2Ns);
		// This is membership only; event order still comes from skill_table.
		for (int i = 0; i < skill_table[triggerEvent].length(); i++) {
            // Non-const operator[] detaches the table shared with the seat
            // weight row, invalidating the next seat's order check on read.
            const auto *traits = skill_table[triggerEvent].at(i);
            TriggerSkill *ts = traits->definition;
            const bool cachedEntry = stableScan && initialRevision == m_triggerTableRevision[triggerEvent];
            const bool repeatedEntry = cachedEntry && repeatedDealSeat;
            const bool filterDispatched = scanPrecharged && initialRevision == m_triggerTableRevision[triggerEvent];
            if (!repeatedEntry && !filterDispatched)
                triggerDispatchStep(triggerEvent, target, ts->objectName());
            const int registration = traits->registration;
            const bool authored = !traits->gameRule;
            const auto *v2 = traits->v2;
            if (m_discardOptionalFrames.contains(event_stack.size()) && authored) continue;
            // The initial V2 pass already visited ordinary entries. Legacy
            // callbacks and separate priority groups still pay their own steps.
            const bool priorityGroup = usesV2EventPriority(v2);
            if (v2 && !priorityGroup) {
                if (m_perfTraceEnabled) {
                    ++m_triggerDispatchProfile.mainTableCandidateVisitCount;
                    ++m_triggerDispatchProfile.events[int(triggerEvent)].mainTableVisits;
                }
                continue;
            }
            // A priority group inserts all of its members on the first visit.
            // Later entries are membership probes only on this stable scan.
            if ((repeatedEntry || filterDispatched) && priorityGroup && frame.hasVisited(registration)) continue;
            if (filterDispatched) triggerDispatchStep(triggerEvent, target, ts->objectName());
            if (authored && !enterCallbackOrigin(ts, triggerEvent, target, QStringLiteral("v1-lifecycle"))) continue;
            const auto originGuard = qScopeGuard([&] { if (authored) m_callbackOrigins.removeLast(); });
			if (m_perfTraceEnabled) {
				++m_triggerDispatchProfile.mainTableCandidateVisitCount;
				++m_triggerDispatchProfile.events[int(triggerEvent)].mainTableVisits;
			}
            if (frame.hasVisited(registration)) continue;
            frame.markVisited(registration);
            const quint64 tableRevision = m_triggerTableRevision[triggerEvent];
            if (triggerEvent == EnterDying || triggerEvent == Dying || triggerEvent == AskForPeaches) {
                if (!data.value<DyingStruct>().who->hasFlag("Global_Dying")) break;
            }
            if (priorityGroup) {
                if (!invokeAuthorCallback([&]() {
                    const int priority = ts->getPriority(triggerEvent);
                    // This table is the stable V2 subsequence of the live
                    // skill order. Read every live priority in the same order.
                    frame.selection.select(*this, triggerEvent, [&](const TriggerSkillTraits *row) {
                        auto *member = row->v2;
                        if (!usesV2EventPriority(member) || member->getPriority(triggerEvent) != priority) return false;
                        const int id = row->registration;
                        if (member != ts && frame.hasVisited(id)) return false;
                        frame.markVisited(id);
                        return true;
                    });
                    const bool paid = filterDispatched && initialRevision == m_triggerTableRevision[triggerEvent];
                    broken = triggerV2Skills(triggerEvent, room, target, data, frame.selection,
                                             V2Pass::Group, nullptr, repeatedEntry, paid);
                })) continue;
                if (broken) break;
                if (tableRevision != m_triggerTableRevision[triggerEvent]) i = -1;
                continue;
            }
            MoveSample *sample = m_moveSample && m_moveSample->depth == event_stack.size() ? m_moveSample : nullptr;
            const auto start = sample ? perfWallNs() : 0;
            const auto timeLegacy = qScopeGuard([&]() {
                if (sample) sample->candidates[ts] += perfWallNs() - start;
            });
            bool eligible = false;
            if (!authored) eligible = ts->triggerable(target, room, triggerEvent, target, data);
            else {
                const qint64 v1StartNs = m_perfTraceEnabled ? perfNowNs() : 0;
                const bool admitted = invokeAuthorCallback([&]() { eligible = ts->triggerable(target, room, triggerEvent, target, data); });
                if (m_perfTraceEnabled) {
                    auto &event = m_triggerDispatchProfile.events[int(triggerEvent)];
                    ++event.v1TriggerableCalls;
                    event.v1TriggerableNs += quint64(perfNowNs() - v1StartNs);
                }
                if (!admitted) continue;
            }
			if (eligible) {
                Skill::Frequency frequency = Skill::NotFrequent;
                if (!authored) frequency = ts->getFrequency(target);
                else if (!invokeAuthorCallback([&]() { frequency = ts->getFrequency(target); })) continue;
                if (frequency == Skill::Wake) {
                    bool canWake = false;
                    if (!invokeAuthorCallback([&]() { canWake = ts->canWake(triggerEvent, target, data, room); }) || !canWake) continue;
                }
				room->tryPause();
				const QString skillName = ts->objectName();
				Room::ResolutionScope resolution(*room, skillName);
				const bool isRule = !authored || skillName == QLatin1String("game_rule")
					|| skillName == QLatin1String("hulaopass_mode");
				const bool recordSkill = !isRule && room->historyRecordingEnabled();
                QVariantMap legacySkillData;
                if (recordSkill) {
                    // Only immutable definition metadata is shared. Each invocation
                    // keeps its own history ID, parent, timing and result.
                    legacySkillData = m_legacyHistoryTemplates.value(skillName);
                    if (legacySkillData.isEmpty()) {
                        legacySkillData = {
                            {QStringLiteral("skill_name"), skillName},
                            {QStringLiteral("skill_owner"), QString()},
                            {QStringLiteral("invoker"), QString()},
                            {QStringLiteral("instance_id"), 0},
                            {QStringLiteral("execution_id"), 0},
                            {QStringLiteral("attribution_complete"), false}};
                        if (!skillName.isEmpty() && m_legacyHistoryTemplates.size() < 512
                            && qgetenv("QSAN_HISTORY_PAYLOAD_SHARING") != QByteArrayLiteral("0"))
                            m_legacyHistoryTemplates.insert(skillName, legacySkillData);
                    }
                }
				ResolutionHistoryEventGuard skillHistory(
					room->resolutionHistory(), QStringLiteral("skill"), legacySkillData, recordSkill);
                LegacyExecutionFrame legacyFrame;
                legacyFrame.skillName = skillName;
                legacyFrame.event = triggerEvent;
                legacyFrame.target = target;
                legacyFrame.data = &data;
                // Pin only sources that exist at callback entry. The index
                // supplies ownership, never the mutable lifecycle opt-in.
                const auto players = room->getAllPlayers(true);
                const auto *memo = cachedEntry ? scan : nullptr;
                const quint64 generation = SkillSet::generation();
                QString notifyKey;
                if (memo) {
                    if (memo->checkedGeneration != generation || memo->checkedSeats.size() != players.size()
                        || !memo->checkedSeats.isSharedWith(players)) {
                        memo->checkedSeats = players;
                        memo->checkedGeneration = generation;
                        memo->unattachedNotifyKeys.clear();
                    }
                    notifyKey = memo->unattachedNotifyKeys.value(skillName);
                }
                if (notifyKey.isNull()) {
                    bool attached = false;
                    const auto owners = SkillOwnerIndex::forPlayers(room, players);
                    QString baseName;
                    const int requestedId = SkillInstanceUtils::parseName(legacyFrame.skillName, baseName);
                    const auto candidates = owners.byName.value(baseName);
                    for (const auto &candidate : candidates) {
                        ServerPlayer *owner = players.at(candidate.seat);
                        for (int instanceId : candidate.ids) {
                            if (requestedId > 0 && requestedId != instanceId) continue;
                            const SkillInstance *instance = owner->findSkillInstance(legacyFrame.skillName, instanceId);
                            if (!instance || instance->source != SourceAttached) continue;
                            attached = true;
                            if (owner->getSkillInstanceStateValue(legacyFrame.skillName, instanceId,
                                    QStringLiteral("legacy_activation_lifecycle")).toBool()) {
                                legacyFrame.sources[owner->objectName()] << SkillInstanceRef(
                                    owner->objectName(), instance->key());
                            }
                        }
                    }
                    if (memo && !attached && generation == SkillSet::generation()) {
                        notifyKey = QStringLiteral("notifyInvoked:") + skillName;
                        memo->unattachedNotifyKeys.insert(skillName, notifyKey);
                    }
                }
                m_legacyExecutionFrames.append(std::move(legacyFrame));
                const auto legacyFrameGuard = qScopeGuard([&]() { m_legacyExecutionFrames.removeLast(); });
                if (!isRule) {
                    if (!invokeAuthorCallback([&]() { broken = ts->trigger(triggerEvent, room, target, data); })) {
                        skillHistory.finish(QStringLiteral("cascade_cancelled"));
                        continue;
                    }
                } else if (!m_operationRootActive && m_authorCallbackDepth == 0
                    && (triggerEvent == TurnStart || triggerEvent == EventPhaseProceeding)) {
                    DriverBudgetScope driverBudget(*this);
                    if (triggerEvent == EventPhaseProceeding && target && target->getPhase() == Player::Judge)
                        invokeAuthorCallback([&]() { broken = ts->trigger(triggerEvent, room, target, data); }, true);
                    else
                        broken = ts->trigger(triggerEvent, room, target, data);
                } else {
                    noteDyingNativeRule(triggerEvent, target, data);
                    if (triggerEvent == BuryVictim) {
                        // The native corpse/mode transition must finish once
                        // started. Author callbacks unwind independently;
                        // the latched receipt is checked after native commit.
                        NativeCommitScope commit(*this);
                        ++m_nativeDeathCommitDepth;
                        const auto deathCommit = qScopeGuard([&] { --m_nativeDeathCommitDepth; });
                        broken = ts->trigger(triggerEvent, room, target, data);
                    } else {
                        broken = ts->trigger(triggerEvent, room, target, data);
                    }
                }
                checkTriggerDispatchAbort();
                restoreIdentity();
				skillHistory.finish(broken ? QStringLiteral("broken") : QStringLiteral("completed"));
                if (triggerEvent != SkillTriggered) {
                    const QString currentName = ts->objectName();
                    if (notifyKey.isNull() || currentName != skillName)
                        notifyKey = QStringLiteral("notifyInvoked:") + currentName;
                    if (room->getTag(notifyKey).toBool()) {
                        room->removeTag(notifyKey);
                        QVariant invokedName = ts->objectName();
                        trigger(SkillTriggered, room, target, invokedName);
                    }
                }
				if(broken) break;
				// Nested dispatch or newly registered skills may reorder this table.
				// A stable table can continue directly instead of rescanning its prefix.
				if (tableRevision != m_triggerTableRevision[triggerEvent]) i = -1;
			}
		}
		checkTriggerDispatchAbort();
        if (triggerEvent == ChoiceMade && room->m_managedState && room->m_managedState->running()) {
            auto &store = *room->m_managedState->m_store;
            QString journalError;
            if (GameState::validateValue(data, store.state(), &journalError)) {
                auto &timeline = store.timeline();
                const auto token = timeline.issueRequest(target ? target->objectName() : QStringLiteral("room"),
                                                          QStringLiteral("ChoiceMade"));
                if (!timeline.acceptDecision(token, {{"value", data}}, QStringLiteral("game-accepted"), &journalError))
                    invalidateManagedTurns(journalError);
            } else invalidateManagedTurns(journalError);
        }
        if (moveSample) sampleUntil(moveSample->mainNs);
		room->recordAiEvent(int(triggerEvent), target, data);
        if (moveSample) sampleUntil(moveSample->eventNs);
        if (!Config.EnableHegemony && target) {
            // The rotating sample rarely sees the seat doing hand valuation.
            // Time that callback separately without exposing any card data.
            auto *batch = m_openingBatch && frameDepth == 2 && triggerEvent == CardsMoveOneTime
                && data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>() ? m_openingBatch : nullptr;
            const bool receiving = batch && static_cast<const CardsMoveOneTimeStruct *>(data.constData())->to == target;
            const qint64 start = batch ? perfWallNs() : 0;
            target->getSmartAI()->filterEvent(triggerEvent, target, data);
            if (batch) {
                (receiving ? batch->recipientNs : batch->observerNs) += perfWallNs() - start;
                ++(receiving ? batch->recipientCalls : batch->observerCalls);
            }
        }
        if (moveSample) sampleUntil(moveSample->filterNs);
		stacked = false;
		event_stack.pop_back();// pop event stack
		flushOutermostDeferredWork(room);

    } catch (const TriggerCascadeBreak &cancel) {
        if (suppressOptionalDispatch()) return false;
        if (m_nativeCommitDepth) throw;
        if (m_operationRootActive || m_joinOnlyDepth || m_authorCallbackDepth
            || cancel.cascadeId != m_cascadeId) throw;
        {
            MandatoryCleanupScope cleanup(*this);
            room->finishTriggerCascade(m_cascadeId, true);
        }
        m_dispatchBudget.resetCascade();
        m_dispatchAbortReported = false;
        m_discardOptionalFrames.insert(event_stack.size());
        // Optional observers are discarded; an unexecuted native turn/phase
        // driver must still run so cancellation does not skip the turn.
        for (const auto *row : std::as_const(skill_table[triggerEvent])) {
            if (frame.hasVisited(row->registration)) continue;
            if (auto *rule = qobject_cast<GameRule *>(row->definition)) {
                DriverBudgetScope ruleBudget(*this);
                if (triggerEvent == EventPhaseProceeding && target && target->getPhase() == Player::Judge)
                    invokeAuthorCallback([&]() { rule->trigger(triggerEvent, room, target, data); }, true);
                else
                    rule->trigger(triggerEvent, room, target, data);
            }
        }
        return false;
    }catch (TriggerEvent throwed_event) {
        checkTriggerDispatchAbort();
        if (!stacked) throw;
        try {
            room->recordAiEvent(int(triggerEvent), target, data);
			if (!Config.EnableHegemony && target)
				target->getSmartAI()->filterEvent(triggerEvent, target, data);
            checkTriggerDispatchAbort();
            stacked = false;
            event_stack.pop_back();
            flushOutermostDeferredWork(room);
        } catch (...) {
            // A cleanup observer must not replace the interrupted turn/stage.
            // A sticky safety abort always takes precedence over recovery.
            checkTriggerDispatchAbort();
        }
        throw throwed_event;
	}
	//room->tryPause();
    checkTriggerDispatchAbort();
	return broken;
}

bool RoomThread::isLegacySkillActivationActive(const SkillInstanceRef &source) const
{
    return source.isValid() && m_activeLegacySources.contains(source);
}

bool LegacySkillActivation::isAvailable(Room *room, ServerPlayer *owner, const QString &skillName)
{
    if (!room || !owner || !room->getThread()) return true;
    const RoomThread *thread = room->getThread();
    if (thread->m_legacyExecutionFrames.isEmpty()) return true;
    const RoomThread::LegacyExecutionFrame &frame = thread->m_legacyExecutionFrames.last();
    if (frame.skillName != skillName || !frame.sources.contains(owner->objectName())) return true;
    for (const SkillInstanceRef &ref : frame.sources.value(owner->objectName())) {
        if (owner->getValidSkillInstanceIds(ref.key.skillName).contains(ref.key.instanceID)) return true;
    }
    return false;
}

LegacySkillActivation::LegacySkillActivation(Room *room, ServerPlayer *owner,
                                           const QString &skillName)
    : m_room(room), m_uncaughtExceptions(std::uncaught_exceptions())
{
    if (!room || !owner || !room->getThread()) return;
    RoomThread *thread = room->getThread();
    if (thread->m_legacyExecutionFrames.isEmpty()) return;
    // A helper called by another skill must not claim that skill's borrowed grant.
    const RoomThread::LegacyExecutionFrame frame = thread->m_legacyExecutionFrames.last();
    if (frame.skillName != skillName || !frame.sources.contains(owner->objectName())) return;
    const QList<SkillInstanceRef> pinned = frame.sources.value(owner->objectName());
    QList<SkillInstanceRef> available;
    for (const SkillInstanceRef &ref : pinned) {
        if (owner->getValidSkillInstanceIds(ref.key.skillName).contains(ref.key.instanceID))
            available << ref;
    }
    // The previous iteration may have consumed this projection. Never silently
    // fall back to a newly attached same-name source during the old callback.
    if (available.isEmpty()) { m_allowed = false; return; }
    SkillInstanceRef activation = available.first();
    if (available.size() > 1) {
        QStringList choices;
        for (const SkillInstanceRef &ref : available)
            choices << SkillInstanceUtils::formatName(ref.key.skillName, ref.key.instanceID);
        const QString choice = room->askForChoice(owner, skillName, choices.join("+"));
        const int index = choices.indexOf(choice);
        if (index < 0) { m_allowed = false; return; }
        activation = available.at(index);
    }
    const SkillInstanceRef source = room->resolveSkillInstanceRootRef(activation);
    if (!source.isValid() || !owner->getValidSkillInstanceIds(skillName).contains(activation.key.instanceID)
        || !room->showGeneralForSkill(activation)
        || !owner->getValidSkillInstanceIds(skillName).contains(activation.key.instanceID)) {
        m_allowed = false;
        return;
    }
    std::unique_ptr<SkillContext> context(new SkillContext);
    context->skill_name = skillName;
    context->owner = owner;
    context->invoker = owner;
    context->initiator = frame.target;
    context->instanceID = activation.key.instanceID;
    context->activationRef = activation;
    context->sourceRef = source;
    context->original_data = frame.data;
    context->extra_data = QVariantMap{{QStringLiteral("trigger_event"), int(frame.event)},
                                    {QStringLiteral("legacy_activation"), true}};
    context->current_event = EventSkillInvoking;
    QVariant payload = QVariant::fromValue(*context);
    try {
        thread->trigger(EventSkillInvoking, room, owner, payload);
    } catch (...) {
        // An interrupted accepted activation still completes exactly once.
        *context = payload.value<SkillContext>();
        context->activationRef = activation;
        context->sourceRef = source;
        context->current_event = EventSkillEffectFinished;
        QVariant finished = QVariant::fromValue(*context);
        try { thread->trigger(EventSkillEffectFinished, room, owner, finished); } catch (...) {}
        throw;
    }
    *context = payload.value<SkillContext>();
    context->activationRef = activation;
    context->sourceRef = source;
    context->owner = owner;
    context->instanceID = activation.key.instanceID;
    m_context = context.release();
    thread->m_activeLegacySources << activation;
    m_allowed = owner->getValidSkillInstanceIds(skillName).contains(activation.key.instanceID);
}

LegacySkillActivation::~LegacySkillActivation() noexcept(false)
{
    if (!m_context) return;
    std::unique_ptr<SkillContext> context(m_context);
    RoomThread *thread = m_room->getThread();
    const int activeIndex = thread->m_activeLegacySources.lastIndexOf(context->activationRef);
    if (activeIndex >= 0) thread->m_activeLegacySources.removeAt(activeIndex);
    context->current_event = EventSkillEffectFinished;
    QVariant finished = QVariant::fromValue(*context);
    if (std::uncaught_exceptions() > m_uncaughtExceptions) {
        // Completion must never replace the original interruption exception.
        try { thread->trigger(EventSkillEffectFinished, m_room, context->owner, finished); } catch (...) {}
    } else {
        thread->trigger(EventSkillEffectFinished, m_room, context->owner, finished);
    }
}

bool RoomThread::trigger(TriggerEvent triggerEvent, Room*room, ServerPlayer*target)
{
	QVariant data;
	//QVariant data = QVariant::fromValue(target);
	return trigger(triggerEvent, room, target, data);
}

void RoomThread::addTriggerSkill(const TriggerSkill*skill)
{
	if (!skill) return;
	// Claim the definition before any virtual query can register it again.
	// Only publish the row to the event tables after classification is complete.
	const auto inserted = m_triggerSkillTraits.try_emplace(skill);
	if (!inserted.second) return;
	auto &traits = inserted.first->second;
	traits.definition = const_cast<TriggerSkill *>(skill);
	traits.v2 = qobject_cast<TriggerSkillV2 *>(traits.definition);
	traits.gameRule = skill->inherits("GameRule");
	traits.equipOrRule = traits.gameRule || skill->inherits("WeaponSkill")
		|| skill->inherits("ArmorSkill") || skill->inherits("TreasureSkill")
		|| (traits.v2 && skill->isEquipSkill());
	if (traits.v2) {
		if (typeid(*skill) == typeid(LuaTriggerSkillV2))
			traits.luaTrigger = static_cast<const LuaTriggerSkillV2 *>(skill);
		else if (typeid(*skill) == typeid(LuaEquipSkillV2))
			traits.luaEquip = static_cast<const LuaEquipSkillV2 *>(skill);
		if (traits.luaTrigger || traits.luaEquip)
			traits.admission = V2TriggerAdmission::read(*skill);
	}
    traits.storedPriority = traits.luaTrigger || traits.luaEquip || typeid(*skill) == typeid(LuaTriggerSkill);
    traits.registration = m_nextTriggerRegistration++;
	foreach (TriggerEvent event, skill->getTriggerEvents()) {
		skill_table[event] << &traits;
		++m_triggerTableRevision[event];
		if (traits.v2)
			v2_skill_table[event] << &traits;
		if (skill->objectName() == QLatin1String("testoccupy"))
			qWarning("V2REGISTER testoccupy event=%d v2=%d", int(event), traits.v2 ? 1 : 0);
		if(skill_table[event].length()<2) continue;
		if (traits.gameRule || room->getTag("TurnLengthCount").toInt() > 0)
			sortTriggerSkills(event, room, true);
	}
	if (skill->isVisible()) {
		foreach (const Skill*rs, Sanguosha->getRelatedSkills(skill->objectName()))
			addTriggerSkill(qobject_cast<const TriggerSkill*>(rs));
	}
}

void RoomThread::delay(long msecs)
{
    if (msecs < 0) msecs = Config.AIDelay;
    // Scale presentation time only. Keep the room's decision deadlines,
    // configured AI policy and all control checkpoints independent of speed.
    if (Config.AIDelay > 0 && room->property("to_test").isNull()) {
        const bool accelerated = AIWorldView::usesHighSeatCountRules(m_profileMode);
        if (accelerated) msecs /= 1000;
        if (!accelerated || msecs > 0) msleep(msecs);
    }
	room->throwIfStopRequested();
	// Frequent single-player surrender check: AI passes here each step. Outside single-player or without a signal, this costs one bool check.
	room->trySinglePlayerSurrender();
	// console end-game uses this frequent safe point too: an all-AI game never waits in doRequest.
	room->tryAdminTermination();
}
