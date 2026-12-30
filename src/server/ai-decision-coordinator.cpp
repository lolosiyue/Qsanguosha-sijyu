#include "external-agent.h"
#include "ai-decision-coordinator.h"
#include "qt-collection-utils.h"
#include "ai-runtime.h"
#include "card-lifetime-manager.h"
#include "lua.hpp"

#include "engine.h"
#include "hegemony-mode.h"
#include "h-formation.h"
#include "room.h"
#include "room-roster.h"
#include "roomthread.h"
#include "room-state.h"
#include "server-info.h"
#include "settings.h"
#include "skill-runtime-coordinator.h"
#include "standard.h"
#include "maneuvering.h"
#include "inovation.h"
#include "yingbian.h"
#include "wrapped-card.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <typeinfo>
#include <utility>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include "ai-probe.h"
#include "skill-set-generation.h"
#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QJsonObject>

namespace {
// The event log is bounded so a long game cannot grow the snapshot without limit.
const int AiEventLogLimit = 64;
// Above this many alive players isolated faults are contained instead of handed to SmartAI.
const int AiLargeRoomAlive = 16;

bool cannotUseNullification(const ServerPlayer *player)
{
    // Only explicit player restrictions give an early negative proof. Engine
    // limitation callbacks and conversion availability stay in the regular ask.
    QStringList usePatterns;
    for (const QVariant &entry : player->getCardLimitationDetails()) {
        const QVariantMap rule = entry.toMap();
        if (rule.value(QStringLiteral("method")).toInt() != int(Card::MethodUse)) continue;
        QString pattern = rule.value(QStringLiteral("pattern")).toString();
        pattern.chop(2);
        usePatterns << pattern;
    }
    const auto couldUse = [&](const Card *card) {
        if (!card) return true;
        if (!card->isKindOf("Nullification")) return false;
        return card->canRecast() || card->getHandlingMethod() != Card::MethodUse
            || std::none_of(usePatterns.cbegin(), usePatterns.cend(), [&](const QString &pattern) {
                return Sanguosha->matchExpPattern(pattern, player, card);
            });
    };
    for (const Card *card : player->getHandcards())
        if (couldUse(card)) return false;
    for (int id : player->getHandPile())
        if (couldUse(Sanguosha->getCard(id))) return false;
    // The native fallback also considers equipped physical cards.
    for (const Card *card : player->getEquips())
        if (couldUse(card)) return false;

    for (const Skill *skill : player->getVisibleSkillList(true))
        if (ViewAsSkill::parseViewAsSkill(skill)) return false;
    for (const SkillInstance &instance : player->getSkillInstances())
        if (Sanguosha->getViewAsSkill(instance.skillName)) return false;
    if (!player->property("View_As_Equips_List").toString().isEmpty()) return false;
    for (const ViewAsEquipSkill *provider : player->viewAsEquipCandidates())
        if (provider && player->hasSkill(provider->objectName(), true)) return false;
    for (const EffectiveEquip &source : player->getEffectiveEquips()) {
        const Card *card = Sanguosha->getCard(source.cardId);
        const auto *equip = card ? qobject_cast<const EquipCard *>(card->getRealCard()) : nullptr;
        if (!equip || ViewAsSkill::parseViewAsSkill(Sanguosha->getSkill(equip))) return false;
    }
    return true;
}

bool deferPrototypeRulesFor(AIRequest::DecisionKind kind, const QString &mode)
{
    // Choice menus often need no card rules. Both policy and isolated
    // callbacks use the same revision-checked resolver as PlayerChosen.
    if (kind == AIRequest::Kingdom || kind == AIRequest::Suit || kind == AIRequest::PlayersChosen
        || kind == AIRequest::AmazingGrace)
        return AIWorldView::isLargeIdentityMode(mode);
    return kind == AIRequest::Activate || kind == AIRequest::UseCard
        || kind == AIRequest::RespondCard || kind == AIRequest::CardChosen
        || kind == AIRequest::SkillInvoke || kind == AIRequest::PlayerChosen
        || kind == AIRequest::Discard || kind == AIRequest::Choice;
}

// Opt-in, exclusive timings within projectWorldView. The public-board build is
// measured separately by AI_WV; no gameplay query is added or skipped here.
class AiWorldProjectionProbe
{
public:
    enum Section { Facts, Prototypes, Players, CardRules, DiscardRules, Availability, Distances, History, Policy, Count };

    AiWorldProjectionProbe()
        : m_enabled(qEnvironmentVariableIntValue("QSAN_AI_WV_DETAIL") == 1),
          m_unrestrictedAtStart(s_unrestrictedCards)
    {
        if (m_enabled) m_timer.start();
    }

    static void countUnrestrictedCard() { ++s_unrestrictedCards; }
    int sharedSkillSeats = 0;
    bool sharedPublicEvents = false;

    void section(Section next)
    {
        if (!m_enabled) return;
        const qint64 now = m_timer.nsecsElapsed();
        m_durations[m_section] += now - m_checkpoint;
        m_checkpoint = now;
        m_section = next;
    }

    template <typename Operation>
    void measure(Section next, Operation operation)
    {
        const Section previous = m_section;
        section(next);
        operation();
        section(previous);
    }

    void report(const AIWorldView &world, bool eventOnly)
    {
        if (!m_enabled) return;
        section(m_section);
        qInfo().noquote() << "[AI_WV_DETAIL]"
            << "viewer=" << world.self.objectName << "revision=" << world.revision
            << "event_only=" << eventOnly << "players=" << world.players.size() + 1
            << "hand=" << world.handCards.size() << "total_us=" << m_checkpoint / 1000
            << "facts_us=" << m_durations[Facts] / 1000
            << "prototypes_us=" << m_durations[Prototypes] / 1000
            << "players_us=" << m_durations[Players] / 1000
            << "card_rules_us=" << m_durations[CardRules] / 1000
            << "unrestricted_cards=" << s_unrestrictedCards - m_unrestrictedAtStart
            << "shared_skill_seats=" << sharedSkillSeats << "shared_public_events=" << int(sharedPublicEvents)
            << "discard_rules_us=" << m_durations[DiscardRules] / 1000
            << "availability_us=" << m_durations[Availability] / 1000
            << "distances_us=" << m_durations[Distances] / 1000
            << "history_us=" << m_durations[History] / 1000
            << "policy_us=" << m_durations[Policy] / 1000;
    }

private:
    inline static thread_local quint64 s_unrestrictedCards = 0;
    bool m_enabled;
    quint64 m_unrestrictedAtStart;
    QElapsedTimer m_timer;
    qint64 m_checkpoint = 0;
    qint64 m_durations[Count] = {};
    Section m_section = Facts;
};
}

// Hegemony decisions must expose the distinction between an isolated envelope
// that passed its stamp checks and the authority domain that accepted it.  Keep
// this audit local to the coordinator so no legacy/native callback can be
// mistaken for an isolated success by the observation stream.
class AiDecisionAudit
{
public:
    AiDecisionAudit(const Room &room, const ServerPlayer *player,
                    const AIRequest &request, const QString &callback)
        : m_enabled(Config.EnableHegemony), m_traceEnabled(qgetenv("QSAN_DECISION_TRACE") == "1"),
          m_request(request), m_callback(callback),
          m_player(player ? player->objectName() : QStringLiteral("?")),
          m_historyEvent(room.currentHistoryEventId()),
          m_source(room.externalAgent(m_player) ? QStringLiteral("external_or_isolated")
                                                : QStringLiteral("isolated")),
          m_traceSource(QStringLiteral("unknown")),
          m_route(Config.EnableAI
              ? routeName(const_cast<Room &>(room).roomRuntime()->ai().routes().routeFor(
                  request.kind, callback, request.choiceOptions.reason))
              : QStringLiteral("legacy_direct")), m_nativeRoomId(room.getId()),
          m_phase(player ? int(player->getPhase()) : -1)
    {
        if (!m_traceEnabled) return;
        if (m_route == QLatin1String("isolated")) m_traceSource = QStringLiteral("isolated");
        else if (m_route == QLatin1String("legacy_direct")) m_traceSource = QStringLiteral("legacy_direct");
        m_traceRunId = QString::fromUtf8(qgetenv("QSAN_TRACE_RUN_ID")).left(128);
        m_roomMatchId = room.statisticsRootMatchId();
        m_generation = room.statisticsGeneration();
        m_scopes = room.historyScopes();
        m_elapsed.start();
    }

    ~AiDecisionAudit()
    {
        if (!m_enabled && !m_traceEnabled) return;
        if (!m_accepted && m_error.isEmpty()) {
            m_stage = QStringLiteral("authority");
            m_error = QStringLiteral("authority_rejected");
        }
        if (m_traceEnabled) {
            QJsonObject record;
            record.insert(QStringLiteral("schema"), 1);
            record.insert(QStringLiteral("trace_run_id"), m_traceRunId);
            record.insert(QStringLiteral("decision_id"), QString::number(m_request.decisionId));
            record.insert(QStringLiteral("revision"), QString::number(m_request.stateRevision));
            record.insert(QStringLiteral("generation"), QString::number(m_generation));
            record.insert(QStringLiteral("room_id"), m_roomMatchId);
            record.insert(QStringLiteral("native_room_id"), QString::number(m_nativeRoomId));
            record.insert(QStringLiteral("player"), m_player);
            record.insert(QStringLiteral("kind"), int(m_request.kind));
            record.insert(QStringLiteral("callback"), m_callback);
            record.insert(QStringLiteral("reason"), m_request.choiceOptions.reason.left(128));
            record.insert(QStringLiteral("configured_route"), m_route);
            record.insert(QStringLiteral("actual_source"), m_traceSource);
            record.insert(QStringLiteral("stage"), m_stage);
            record.insert(QStringLiteral("result"), m_traceResult);
            record.insert(QStringLiteral("accepted"), m_accepted);
            record.insert(QStringLiteral("error"), m_error.left(160));
            record.insert(QStringLiteral("attempts"), m_attempts);
            record.insert(QStringLiteral("elapsed_ms"), m_elapsed.elapsed());
            record.insert(QStringLiteral("history_event"), QString::number(m_historyEvent));
            for (const QString &scope : {QStringLiteral("round"), QStringLiteral("turn"), QStringLiteral("phase")})
                record.insert(scope, QString::number(m_scopes.value(scope + QStringLiteral("_id")).toLongLong()));
            record.insert(QStringLiteral("phase_value"), m_phase);
            int candidateCount = m_request.cardCandidates.size() + m_request.cardConversions.size();
            int usableCount = 0;
            const bool cardAction = m_request.kind == AIRequest::Activate || m_request.kind == AIRequest::UseCard;
            bool complete = (cardAction || m_request.choiceOptions.candidatesComplete)
                && m_request.conversionsEnumerated && m_request.equipmentActionsComplete;
            if (m_request.personaProjection && !cardAction)
                complete = m_request.choiceOptions.candidatesComplete;
            for (const AICardCandidateView &candidate : m_request.cardCandidates) {
                if (candidate.available && !candidate.limited && !candidate.jilei
                    && (candidate.feasibleWithNoTarget || !candidate.targetCombinations.isEmpty()))
                    ++usableCount;
                if (candidate.available && !candidate.completeCoverage) complete = false;
            }
            for (const AICardConversionView &conversion : m_request.cardConversions) {
                if (conversion.available && !conversion.jilei && conversion.activationQuotaAvailable
                    && conversion.sourceQuotaAvailable
                    && (conversion.feasibleWithNoTarget || !conversion.targetCombinations.isEmpty()))
                    ++usableCount;
                if (conversion.available && !conversion.completeCoverage) complete = false;
            }
            candidateCount += m_request.activeSkillCandidates.size();
            for (const auto &action : m_request.activeSkillCandidates) {
                if (action.completeCoverage
                    && (action.feasibleWithNoTarget || !action.targetCombinations.isEmpty()))
                    ++usableCount;
                if (!action.completeCoverage) complete = false;
            }
            if (candidateCount == 0) {
                candidateCount = qMax(m_request.choiceOptions.cardIds.size(),
                    qMax(m_request.choiceOptions.playerNames.size(), m_request.choiceOptions.choices.size()));
                usableCount = candidateCount;
            }
            if ((m_request.hybridActionProjection || m_request.hasSkillActionContext
                 || !m_request.skillActions.isEmpty())
                && !m_request.stagedActionsComplete) complete = false;
            if (!m_request.physicalClassOrderComplete && !m_request.physicalClassOrder.isEmpty()) complete = false;
            record.insert(QStringLiteral("candidate_count"), candidateCount);
            record.insert(QStringLiteral("candidates_complete"), complete);
            record.insert(QStringLiteral("usable_offered_action_count"), usableCount);
            qInfo().noquote() << "[AI_DECISION_TRACE]" << QJsonDocument(record).toJson(QJsonDocument::Compact);
        }
        if (!m_enabled) return;
        qInfo().noquote() << QString("[AI_HEGEMONY_DECISION] decision=%1 revision=%2 kind=%3 "
                                    "callback=%4 reason=%5 route=%6 source=%7 stage=%8 result=%9 "
                                    "error=%10 accepted=%11 player=%12 history_event=%13")
            .arg(m_request.decisionId)
            .arg(m_request.stateRevision)
            .arg(int(m_request.kind))
            .arg(m_callback)
            .arg(m_request.choiceOptions.reason)
            .arg(m_route)
            .arg(m_source)
            .arg(m_stage)
            .arg(m_result)
            .arg(m_error)
            .arg(m_accepted ? QStringLiteral("true") : QStringLiteral("false"))
            .arg(m_player).arg(m_historyEvent);
    }

    void setSource(const QString &source)
    {
        m_traceSource = source;
        m_source = source == QLatin1String("external_agent") ? QStringLiteral("external") : source;
    }
    QString traceSource() const { return m_traceSource; }

    void attempt(const QString &source, const QString &stage, const QString &result,
                 const QString &error, bool accepted = false)
    {
        if (!m_traceEnabled) return;
        QJsonObject entry;
        entry.insert(QStringLiteral("source"), source);
        entry.insert(QStringLiteral("stage"), stage);
        entry.insert(QStringLiteral("result"), result);
        entry.insert(QStringLiteral("error"), error.left(160));
        entry.insert(QStringLiteral("accepted"), accepted);
        m_attempts.append(entry);
    }

    void envelope(const AIResult &result)
    {
        m_stage = QStringLiteral("envelope");
        m_result = QString::number(int(result.kind));
        m_traceResult = result.kind == AIResult::Pass ? QStringLiteral("pass")
            : result.kind == AIResult::Answer ? QStringLiteral("answer")
            : result.kind == AIResult::UseCard ? QStringLiteral("use_card")
            : QStringLiteral("unknown");
        m_error = result.errorCode;
        attempt(m_traceSource, m_stage, m_traceResult, m_error, false);
        if (m_traceEnabled && !result.isolatedDiagnostics.isEmpty()) {
            QJsonObject entry = m_attempts.last().toObject();
            entry.insert(QStringLiteral("isolated_diagnostics"), result.isolatedDiagnostics);
            m_attempts.replace(m_attempts.size() - 1, entry);
        }
    }

    void reject(const QString &error)
    {
        m_stage = QStringLiteral("authority");
        m_error = error;
        m_accepted = false;
        attempt(m_traceSource, m_stage, m_traceResult, m_error, false);
    }

    void accept(const QString &result)
    {
        m_stage = QStringLiteral("authority");
        m_result = result;
        m_traceResult = result;
        if (result == QLatin1String("card")) {
            if (m_request.kind == AIRequest::Activate || m_request.kind == AIRequest::UseCard)
                m_traceResult = QStringLiteral("use_card");
            else if (m_request.kind == AIRequest::RespondCard)
                m_traceResult = QStringLiteral("response_card");
        }
        m_error.clear();
        m_accepted = true;
        attempt(m_traceSource, m_stage, m_traceResult, QString(), true);
    }

private:
    static QString routeName(AiRoute route)
    {
        switch (route) {
        case AiRouteLegacyDirect: return QStringLiteral("legacy_direct");
        case AiRouteLegacyAdapted: return QStringLiteral("legacy_adapted");
        case AiRouteIsolated: return QStringLiteral("isolated");
        }
        return QStringLiteral("unknown");
    }

    bool m_enabled;
    bool m_traceEnabled;
    const AIRequest &m_request;
    QString m_callback;
    QString m_player;
    qint64 m_historyEvent;
    QString m_route;
    QString m_source;
    QString m_traceSource;
    QString m_stage = QStringLiteral("authority");
    QString m_result = QStringLiteral("none");
    QString m_traceResult = QStringLiteral("none");
    QString m_error;
    QString m_traceRunId;
    QJsonArray m_attempts;
    int m_nativeRoomId = -1;
    int m_phase = -1;
    QString m_roomMatchId;
    QVariantMap m_scopes;
    quint64 m_generation = 0;
    QElapsedTimer m_elapsed;
    bool m_accepted = false;
};

namespace {


static QString aiMarkVisibilityKey(const QString &ownerName, const QString &mark)
{
    return ownerName + QChar(0x1f) + mark;
}

static const int AiStateMaxDepth = 8;
static const int AiStateMaxValues = 1024;
static const int AiStateMaxStringBytes = 64 * 1024;
static const qint64 AiStateMaxExactInteger = Q_INT64_C(9007199254740991);

static bool aiStateStringFits(const QString &text)
{
    // Each UTF-16 unit needs at most three UTF-8 bytes (a pair uses four).
    // Only strings near the byte limit need an actual encoding here.
    return text.size() <= AiStateMaxStringBytes / 3 || text.toUtf8().size() <= AiStateMaxStringBytes;
}

static bool makeAIStateValue(const QVariant &source, QJsonValue &target,
                             int depth, int &remaining)
{
    if (depth > AiStateMaxDepth || remaining <= 0)
        return false;
    --remaining;
    if (!source.isValid() || source.isNull()) {
        target = QJsonValue::Null;
        return true;
    }

    switch (source.userType()) {
    case QMetaType::Bool:
        target = source.toBool();
        return true;
    case QMetaType::Char:
    case QMetaType::SChar:
    case QMetaType::Short:
    case QMetaType::Int:
    case QMetaType::Long:
    case QMetaType::LongLong: {
        const qint64 value = source.toLongLong();
        if (value < -AiStateMaxExactInteger || value > AiStateMaxExactInteger)
            return false;
        target = double(value);
        return true;
    }
    case QMetaType::UChar:
    case QMetaType::UShort:
    case QMetaType::UInt:
    case QMetaType::ULong:
    case QMetaType::ULongLong: {
        const quint64 value = source.toULongLong();
        if (value > quint64(AiStateMaxExactInteger))
            return false;
        target = double(value);
        return true;
    }
    case QMetaType::Float:
    case QMetaType::Double: {
        const double value = source.toDouble();
        if (!std::isfinite(value))
            return false;
        target = value;
        return true;
    }
    case QMetaType::QString: {
        const QString value = source.toString();
        if (!aiStateStringFits(value))
            return false;
        target = value;
        return true;
    }
    case QMetaType::QStringList: {
        QJsonArray array;
        foreach (const QString &value, source.toStringList()) {
            if (remaining <= 0)
                break;
            QJsonValue item;
            if (makeAIStateValue(value, item, depth + 1, remaining))
                array.append(item);
        }
        target = array;
        return true;
    }
    case QMetaType::QVariantList: {
        QJsonArray array;
        foreach (const QVariant &value, source.toList()) {
            if (remaining <= 0)
                break;
            QJsonValue item;
            if (makeAIStateValue(value, item, depth + 1, remaining))
                array.append(item);
            else
                array.append(QJsonValue::Null);
        }
        target = array;
        return true;
    }
    case QMetaType::QVariantMap: {
        QJsonObject object;
        const QVariantMap values = source.toMap();
        for (auto value = values.constBegin(); value != values.constEnd(); ++value) {
            if (remaining <= 0)
                break;
            if (!aiStateStringFits(value.key()))
                continue;
            QJsonValue item;
            if (makeAIStateValue(value.value(), item, depth + 1, remaining))
                object.insert(value.key(), item);
        }
        target = object;
        return true;
    }
    case QMetaType::QJsonArray:
        return makeAIStateValue(source.toJsonArray().toVariantList(), target,
                                depth, remaining);
    case QMetaType::QJsonObject:
        return makeAIStateValue(source.toJsonObject().toVariantMap(), target,
                                depth, remaining);
    default:
        return false;
    }
}

static QJsonObject makeAIStateObject(const QVariantMap &source)
{
    if (source.isEmpty()) return {};
    int remaining = AiStateMaxValues;
    QJsonValue value;
    if (!makeAIStateValue(source, value, 0, remaining) || !value.isObject())
        return QJsonObject();
    return value.toObject();
}

// Physical cards and conversion previews on the same board need the same
// ordered flag lists. Return by value so a nested preview can replace the cache
// without replacing the caller's baseline. Managed restore also changes the
// room revision and skill generation when it swaps the raw player flags.
static QList<QStringList> projectionFlags(const QList<ServerPlayer *> &alive,
                                          quint64 revision, quint64 generation, quint64 flags)
{
    static thread_local QList<ServerPlayer *> seats;
    static thread_local QList<QStringList> snapshot;
    static thread_local quint64 lastRevision = 0, lastGeneration = 0, lastFlags = 0;
    if (lastRevision != revision || lastGeneration != generation || lastFlags != flags
        || !seats.isSharedWith(alive) || seats.size() != alive.size()) {
        snapshot.clear();
        snapshot.reserve(alive.size());
        for (const ServerPlayer *player : alive) snapshot.append(player->getFlagList());
        seats = alive;
        lastRevision = revision;
        lastGeneration = generation;
        lastFlags = flags;
    }
    return snapshot;
}

// Legal candidates for one card of the asking player, computed on the authority
// for this request. Bounded read-only hypotheses use the same projection without
// issuing submission authority or exposing Engine/Player objects.
// Who this card may be aimed at, and whether that list is the whole story. Physical
// candidates and authorized conversions are described by this one function: a card the
// authority converted is still a card, and giving it a second target algorithm is how
// the two would quietly drift apart.
static void describeCardTargets(Room &room, ServerPlayer *player, const Card *card,
                                bool &targetFixed, bool &feasibleWithNoTarget,
                                bool &completeCoverage, QStringList &legalTargets,
                                QMap<QString, int> &maxVotes,
                                QList<QStringList> &combinations, int &requestBudget,
                                bool actionTargetsOnly = false,
                                const QStringList *selectedTargets = nullptr)
{
    const auto projectionRevision = room.roomRuntime()->stateRevision();
    const auto projectionSkillGeneration = SkillSet::generation();
    const auto projectionDefinitions = room.roomRuntime()->definitions().skillDefinitionVersion();
    const auto alive = room.getAlivePlayers();
    quint64 checkedFlagGeneration = Player::flagGeneration();
    const auto sourceFlags = player->getFlagList();
    const auto aliveFlags = projectionFlags(alive, projectionRevision, projectionSkillGeneration, checkedFlagGeneration);
    const Card *real = card->getRealCard();
    const auto cardFlags = card->getFlags();
    const auto realFlags = real ? real->getFlags() : QStringList();
    const char *projectionFailure = "none";
    const int initialRequestBudget = requestBudget;
    int probesLeft = qBound(1, Config.value(QStringLiteral("AiTargetProjectionBudget"), 2048).toInt(), 2048);
    const int initialProbes = probesLeft;
    // Observe every exit without issuing extra rule queries or changing budgets.
    const auto projectionDiagnostic = qScopeGuard([&] {
        if (!completeCoverage && qEnvironmentVariableIntValue("QSAN_AI_DIAGNOSTICS") == 1)
            qInfo().noquote() << "[AI_TARGET_PROJECTION_INCOMPLETE] player=" << player->objectName()
                << "card=" << card->objectName() << "id=" << card->getEffectiveId()
                << "class=" << card->getClassName() << "native_type=" << (real ? typeid(*real).name() : "null")
                << "revision=" << projectionRevision << "current_revision=" << room.roomRuntime()->stateRevision()
                << "reason=" << projectionFailure << "probes_initial=" << initialProbes
                << "probes_left=" << probesLeft << "request_initial=" << initialRequestBudget
                << "request_left=" << requestBudget << "legal_targets=" << legalTargets
                << "target_fixed=" << targetFixed;
    });
    const auto stableProjection = [&]() {
        if (room.roomRuntime()->stateRevision() != projectionRevision
            || SkillSet::generation() != projectionSkillGeneration
            || room.roomRuntime()->definitions().skillDefinitionVersion() != projectionDefinitions
            || room.getAlivePlayers() != alive
            || card->getRealCard() != real || card->getFlags() != cardFlags
            || (real && real->getFlags() != realFlags)) { projectionFailure = "unstable_projection"; return false; }
        const quint64 flagsNow = Player::flagGeneration();
        if (flagsNow != checkedFlagGeneration) {
            // Rule hooks can temporarily change flags and then restore them.
            if (!player->matchesFlagList(sourceFlags)) { projectionFailure = "unstable_projection"; return false; }
            for (int i = 0; i < alive.size(); ++i)
                if (!alive.at(i)->matchesFlagList(aliveFlags.at(i))) { projectionFailure = "target_flags_changed"; return false; }
            checkedFlagGeneration = flagsNow;
        }
        return true;
    };
    targetFixed = card->targetFixed();
    completeCoverage = false;
    legalTargets.clear();
    maxVotes.clear();
    combinations.clear();
    // Operators/tests may lower the budget; the hard ceiling cannot be raised.
    const auto spend = [&]() {
        if (--probesLeft < 0) { projectionFailure = "card_probe_budget"; return false; }
        if (--requestBudget < 0) { projectionFailure = "request_probe_budget"; return false; }
        return true;
    };
    if (!spend()) return;
    feasibleWithNoTarget = card->targetsFeasible({}, player);
    if (!stableProjection()) return;
    if (targetFixed) {
        if (feasibleWithNoTarget) combinations << QStringList();
        completeCoverage = true;
        return;
    }
    // Only exact native implementations prove an upper bound. A subclass can
    // override targetFilter while retaining the printed name and QObject metadata.
    const bool nativeWrapper = card == real || typeid(*card) == typeid(WrappedCard);
    const bool nativeSlash = nativeWrapper && real && (typeid(*real) == typeid(Slash)
        || typeid(*real) == typeid(NatureSlash) || typeid(*real) == typeid(FireSlash)
        || typeid(*real) == typeid(ThunderSlash));
    const bool singleTarget = nativeWrapper && real && (typeid(*real) == typeid(Indulgence)
        || typeid(*real) == typeid(SupplyShortage) || typeid(*real) == typeid(KeyTrick));
    const bool globallyModified = nativeWrapper && real && (typeid(*real) == typeid(Duel)
        || typeid(*real) == typeid(FireAttack) || typeid(*real) == typeid(Snatch)
        || typeid(*real) == typeid(Dismantlement) || typeid(*real) == typeid(Zhujinqiyuan));
    qint64 terminalCount = -1;
    if (!selectedTargets && singleTarget) {
        terminalCount = 1;
    } else if (!selectedTargets && (nativeSlash || globallyModified)) {
        if (!spend()) return;
        const qint64 globalCount = qint64(1)
            + Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, player, real);
        if (!stableProjection()) return;
        terminalCount = qMax(qint64(0),globalCount);
        // Slash also considers candidate-specific V2 extra targets. These
        // tricks use only the global count in their native target filters.
        if (nativeSlash) {
            for (ServerPlayer *target : alive) {
                if (!spend()) return;
                const qint64 candidateCount = qint64(1)
                    + Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, player, real, target);
                terminalCount = qMax(terminalCount,candidateCount);
                if (!stableProjection()) return;
            }
        }
    }
    QList<const Player *> prefix;
    QStringList names;
    // Preserve order. Two individually legal first targets need not form a legal pair.
    // Current submit protocol rejects repeated names, so vote-repeating cards stay
    // unsupported instead of claiming their distinct-name subset is complete.
    const auto visit = [&](const auto &descend) -> bool {
        if (!stableProjection()) return false;
        if (!spend()) return false;
        if (card->targetsFeasible(prefix, player) && (!selectedTargets || names == *selectedTargets)) {
            if (combinations.size() >= 128) { projectionFailure = "combination_limit"; return false; }
            combinations << names;
        }
        // A selected-sequence query explores only that path. Its completion says
        // nothing about coverage of the whole action space or other sequences.
        if (selectedTargets && prefix.size() == selectedTargets->size()) return true;
        // Beyond this exact native upper bound, every next target is rejected.
        // Avoid rescanning all 50 seats at each otherwise terminal leaf.
        if (terminalCount >= 0 && prefix.size() >= terminalCount) return true;
        // Scan the whole level before descending, so the first level always lists
        // every legal target. Each next target's subtree costs at least its own visit
        // plus, below the native bound, one filter probe per seat; a level that cannot
        // fit the remaining budget fails now instead of after spending it.
        QList<ServerPlayer *> next;
        for (ServerPlayer *target : alive) {
            if (selectedTargets && target->objectName() != selectedTargets->at(prefix.size())) continue;
            if (!spend()) return false;
            int votes = 0;
            card->targetFilter(prefix, target, player, votes);
            const auto selectedCount = prefix.count(target);
            if (votes <= selectedCount) continue;
            // Bare skill actions validate through canSelectTarget, not a second
            // prohibition query against the generic ActiveSkillCard proxy.
            if (!actionTargetsOnly) {
                if (!spend()) return false;
                if (room.isProhibited(player, target, card, prefix)) continue;
            }
            if (names.isEmpty()) {
                legalTargets << target->objectName();
                if (votes > 1) maxVotes.insert(target->objectName(), votes);
            }
            if (votes > 1 || selectedCount || prefix.size() >= 8) {
                projectionFailure = votes > 1 ? "repeated_votes" : selectedCount ? "repeated_target" : "prefix_depth";
                return false;
            }
            next << target;
        }
        const qint64 childScan = terminalCount >= 0 && prefix.size() + 1 >= terminalCount
            ? 0 : selectedTargets ? 1 : alive.size();
        if (qint64(next.size()) * (1 + childScan) > qMin(probesLeft, requestBudget)) {
            projectionFailure = probesLeft <= requestBudget ? "card_child_scan_budget" : "request_child_scan_budget";
            return false;
        }
        for (ServerPlayer *target : next) {
            prefix << target;
            names << target->objectName();
            if (!descend(descend)) return false;
            prefix.removeLast();
            names.removeLast();
        }
        return true;
    };
    completeCoverage = visit(visit) && stableProjection();
    if (!completeCoverage) combinations.clear();
}

static AICardCandidateView checkAICardCandidate(const ServerPlayer *player, const Card *card,
                                                Card::HandlingMethod method, AIRequest::DecisionKind kind,
                                                const QString &pattern, const AICardView *ownerRules = nullptr)
{
    AICardCandidateView candidate;
    if (!player || !card)
        return candidate;
    candidate.cardId = card->getEffectiveId();
    // Play asks "may this card be played now"; a response asks "does this card answer
    // the pattern I was given". Using Card::isAvailable for both is what silently
    // hides every legal response, so the question decides which gate applies.
    if (kind == AIRequest::Activate) {
        candidate.available = ownerRules ? ownerRules->available : card->isAvailable(player);
    } else {
        // The dispatcher keeps the trailing "!" of a compulsory pattern in its registry
        // key; the pattern itself never carries it.
        QString matched = pattern;
        if (matched.endsWith(QLatin1Char('!')))
            matched.chop(1);
        candidate.available = matched.isEmpty()
            || Sanguosha->matchPattern(matched, player, card);
    }
    candidate.limited = ownerRules ? ownerRules->limits.value(int(method)) : player->isCardLimited(card, method);
    candidate.jilei = ownerRules ? ownerRules->jilei
        : (method == Card::MethodDiscard ? candidate.limited : player->isJilei(card));
    // An unavailable card has a known empty action space.
    candidate.completeCoverage = !candidate.available || candidate.limited;
    return candidate;
}

static void projectAICardCandidateTargets(AICardCandidateView &candidate, Room &room,
                                          ServerPlayer *player, const Card *card,
                                          AIRequest::DecisionKind kind, int &projectionBudget)
{
    if (kind == AIRequest::RespondCard) {
        // askForCard/nullification/peach select a response, not play-phase targets.
        // A Slash response must not inherit Slash's play target requirement.
        candidate.targetFixed = true;
        candidate.feasibleWithNoTarget = true;
        candidate.completeCoverage = true;
        return;
    }
    describeCardTargets(room, player, card, candidate.targetFixed,
                        candidate.feasibleWithNoTarget, candidate.completeCoverage,
                        candidate.legalTargets, candidate.maxVotes,
                        candidate.targetCombinations, projectionBudget);
    candidate.extraTargetKnown = true;
    candidate.extraTargetCount = Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, player, card);
    for (ServerPlayer *target : room.getAlivePlayers()) {
        candidate.extraTargetByPlayer.insert(target->objectName(),
            Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, player, card, target));
        candidate.targetFilterEmpty.insert(target->objectName(), card->targetFilter({}, target, player));
    }
    // Match the standard AOE/GlobalEffect::onUse auto-target contract without
    // executing a card or a trigger. Custom onUse implementations stay unknown.
    const QString className = card->getClassName();
    const bool standardAoe = className == QStringLiteral("SavageAssault")
        || className == QStringLiteral("ArcheryAttack");
    const bool standardGlobal = className == QStringLiteral("AmazingGrace")
        || className == QStringLiteral("GodSalvation");
    if (standardAoe || standardGlobal) {
        candidate.affectedTargetsKnown = true;
        const auto targets = standardAoe ? room.getOtherPlayers(player) : room.getAllPlayers();
        for (ServerPlayer *target : targets) {
            if (--projectionBudget < 0) {
                candidate.affectedTargetsKnown = false;
                candidate.affectedTargets.clear();
                break;
            }
            if (!room.isProhibited(player, target, card))
                candidate.affectedTargets << target->objectName();
        }
    }
}

static AICardCandidateView makeAICardCandidate(Room &room, ServerPlayer *player,
                                               const Card *card, Card::HandlingMethod method,
                                               AIRequest::DecisionKind kind,
                                               const QString &pattern, int &projectionBudget,
                                               const AICardView *ownerRules = nullptr)
{
    AICardCandidateView candidate = checkAICardCandidate(player, card, method, kind, pattern, ownerRules);
    if (candidate.available && !candidate.limited)
        projectAICardCandidateTargets(candidate, room, player, card, kind, projectionBudget);
    return candidate;
}

// Whether viewer may see card id where it lies now, by the world view's rules.
static bool cardVisibleTo(const Room &room, int id, const ServerPlayer *viewer)
{
    const ServerPlayer *owner = room.getCardOwner(id);
    if (owner == viewer) return true;
    switch (room.getCardPlace(id)) {
    case Player::PlaceEquip: case Player::PlaceDelayedTrick:
    case Player::DiscardPile: case Player::PlaceTable:
        return true;
    case Player::PlaceSpecial:
        return owner && owner->pileOpen(owner->getPileName(id), viewer->objectName());
    case Player::PlaceHand: {
        const Card *card = Sanguosha->getCard(id);
        return owner && (viewer->canSeeHandcard(owner) || (card && (card->hasFlag(QStringLiteral("visible"))
            || card->hasFlag(QStringLiteral("visible_%1_%2").arg(viewer->objectName(), owner->objectName())))));
    }
    default:
        return false;
    }
}

// Material a V2 skill may take beyond the player's own "he", as Room accepts it from
// a human: the hand pile when the skill answers a response or use, and the expand
// pile. A card the viewer cannot see is left out and clears visible: a ticket would
// disclose it.
static QList<int> extraConversionMaterialIds(const Room &room, const ServerPlayer *player,
                                             const ViewAsSkill *skill, bool &visible)
{
    QList<int> ids;
    if (skill->isResponseOrUse()) ids << player->getHandPile();
    ids << skill->getExpandPileCardIds(player);
    // A "#pile" also offers the cards its owner was shown, kept in "<pile>ForAI".
    QSet<int> shown;
    foreach (const QString &pile, skill->getExpandPile().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!pile.startsWith(QLatin1Char('#'))) continue;
        foreach (const QVariant &id, player->getTag(pile.mid(1) + QStringLiteral("ForAI")).toList())
            shown.insert(id.toInt());
    }
    QList<int> result;
    for (int id : ids) {
        if (result.contains(id)) continue;
        if (shown.contains(id) || cardVisibleTo(room, id, player)) result << id;
        else visible = false;
    }
    return result;
}

// SmartAI's askForCard discovers response classes from the viewer's own cards: the
// pattern's single hand/equipped place (else "he"), then hand piles, before any
// limit or availability filter. A Slash subclass counts as Slash. The fallback scan
// of askForUseCard (use) always reads "he" and matches with matchExpPattern.
static void projectResponseClassOrder(ServerPlayer *player, AIRequest &request, bool use)
{
    QString pattern = request.pattern;
    if (pattern.endsWith(QLatin1Char('!')))
        pattern.chop(1);
    const auto matches = [&](const Card *card) {
        return use ? Sanguosha->matchExpPattern(pattern, player, card)
                   : Sanguosha->matchPattern(pattern, player, card);
    };
    QString source = QStringLiteral("he");
    const QStringList fields = pattern.split(QLatin1Char('|'));
    if (!use && fields.size() >= 4) {
        const QStringList places = fields.at(3).split(QLatin1Char(','));
        if (places.size() == 1 && places.first() == QStringLiteral("hand"))
            source = QStringLiteral("h");
        else if (places.size() == 1 && places.first() == QStringLiteral("equipped"))
            source = QStringLiteral("e");
    }
    QList<const Card *> cards = player->getCards(source);
    for (int id : player->getHandPile())
        cards << Sanguosha->getCard(id);
    request.physicalClassOrderComplete = true;
    for (const Card *card : cards) {
        if (!card) {
            request.physicalClassOrderComplete = false;
            continue;
        }
        const QString className = card->isKindOf("Slash") ? QStringLiteral("Slash") : card->getClassName();
        if (!request.physicalClassOrder.contains(className)
            && (pattern.contains(card->objectName()) || matches(card)))
            request.physicalClassOrder << className;
    }
    // Then patterns(true): each engine card class under its last registered name,
    // kept when the name is in the pattern or its prototype matches it. Only a
    // conversion can answer from this pass.
    if (request.cardConversions.isEmpty())
        return;
    QStringList classes;
    QHash<QString, QString> names;
    for (int id = 0; id < Sanguosha->getCardCount(); ++id) {
        const Card *card = Sanguosha->getEngineCard(id);
        if (!card) continue;
        if (!names.contains(card->getClassName())) classes << card->getClassName();
        names.insert(card->getClassName(), card->objectName());
    }
    for (const QString &className : classes) {
        const QString name = names.value(className);
        bool matched = !name.isEmpty() && pattern.contains(name);
        if (!matched) {
            if (Card *prototype = Sanguosha->cloneCard(name)) {
                matched = matches(prototype);
                prototype->deleteLater();
            }
        }
        if (matched)
            request.catalogClassOrder.append(QJsonObject{{"class_name", className},
                {"card_name", name}, {"matches_response_pattern", true}});
    }
    request.catalogClassOrderComplete = true;
}

static AICardView makeAICardView(const Card *card)
{
    AICardView view;
    if (!card)
        return view;
    view.cardId = card->getId();
    view.effectiveId = card->getEffectiveId();
    view.objectName = card->objectName();
    view.className = card->getClassName();
    view.subtype = card->getSubtype();
    if (!card->isVirtualCard())
        view.legacyStringKey = card->toString();
    view.nameLength = card->nameLength();
    view.sourceSkillName = card->getSourceSkillName();
    view.canRecast = card->canRecast();
    view.transferable = card->isTransferable();
    const Card *printed = card->getEffectiveId() >= 0 ? Sanguosha->getEngineCard(card->getEffectiveId()) : nullptr;
    view.printedTransferable = printed && printed->isTransferable();
    view.willThrow = card->willThrow();
    view.singleTarget = card->isSingleTargetCard();
    view.suit = int(card->getSuit());
    view.number = card->getNumber();
    view.skillName = card->getSkillName(false);
    view.red = card->isRed();
    view.black = card->isBlack();
    view.kindOfNames = card->getKindOfNames();
    view.typeId = int(card->getTypeId());
    if (const auto *equip = dynamic_cast<const EquipCard *>(card))
        view.equipSlot = int(equip->location());
    if (const auto *weapon = dynamic_cast<const Weapon *>(card))
        view.weaponRange = weapon->getRange();
    view.handlingMethod = int(card->getHandlingMethod());
    view.virtualCard = card->isVirtualCard();
    view.targetFixed = card->targetFixed();
    view.damageCard = card->isDamageCard();
    view.subcardIds = card->getSubcards();
    view.flags = card->getFlags();
    return view;
}

struct AICardAdmissionChecks {
    const AICardCandidateView &candidate;
    Card::HandlingMethod method;
    AIRequest::DecisionKind kind;
};

static void projectOwnPlayRules(AICardView &view, const ServerPlayer *owner, const Card *card,
                                const AICardCandidateView *playCandidate = nullptr)
{
    // A play candidate has already asked Card::isAvailable. A response
    // candidate checked its pattern, so its printed-card availability is separate.
    view.available = playCandidate ? playCandidate->available : card->isAvailable(owner);
    view.targetModResidue = Sanguosha->correctCardTarget(TargetModSkill::Residue, owner, card);
    view.targetModDistance = Sanguosha->correctCardTarget(TargetModSkill::DistanceLimit, owner, card);
    view.targetModExtra = Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, owner, card);
}

// The owner's rules for a card it holds: availability, target corrections, limits
// (inHand also in the hand) and prohibitions.
static void projectOwnCardRules(AICardView &view, const ServerPlayer *owner, const Card *card,
                                bool inHand, const AICardAdmissionChecks *admission = nullptr)
{
    view.ownerRulesKnown = true;
    if (card->isKindOf("Analeptic")) {
        // The static rule passes self as Residue's target and omits BasicCard's
        // extra availability checks. Preserve the exact card, including its face.
        view.analepticStaticKnown = true;
        view.analepticStaticAvailable = Analeptic::IsAvailable(owner, card);
    }
    if (!view.ownerPlayRulesDeferred)
        projectOwnPlayRules(view, owner, card,
            admission && admission->kind == AIRequest::Activate ? &admission->candidate : nullptr);
    // With no local patterns, Peach prevention or applicable rule skills,
    // both handling-method tables are known in full. Check after play rules,
    // which may invoke gameplay hooks, and never carry admission across cards.
    if (!admission && view.ownerSeatRulesDeferred && AIWorldView::isLargeIdentityMode(owner->getRoom()->getMode())
        && !Sanguosha->hasApplicableCardLimitSkills(owner)
        && !(card->inherits("Peach") && owner->getMark(QStringLiteral("Global_PreventPeach")) > 0)
        && !owner->hasCardLimitations()) {
        static const QMap<int, bool> unrestricted = [] {
            QMap<int, bool> methods;
            for (int method = int(Card::MethodNone); method <= int(Card::MethodGet); ++method)
                methods.insert(method, false);
            return methods;
        }();
        AiWorldProjectionProbe::countUnrestrictedCard();
        view.limits = unrestricted;
        if (inHand) view.limitsHand = unrestricted;
        return;
    }
    // HandlingMethod also includes Effect, Play, Move and Get after Ignore.
    // All exact-card producers share this map; preserve the full native domain.
    for (int method = int(Card::MethodNone); method <= int(Card::MethodGet); ++method) {
        bool limited;
        if (admission && method == int(admission->method))
            limited = admission->candidate.limited;
        else if (admission && method == int(Card::MethodDiscard))
            limited = admission->candidate.jilei;
        else
            limited = owner->isCardLimited(card, Card::HandlingMethod(method), false);
        view.limits.insert(method, limited);
        if (inHand)
            view.limitsHand.insert(method, owner->isCardLimited(card, Card::HandlingMethod(method), true));
    }
    if (view.ownerSeatRulesDeferred) return;
    for (const ServerPlayer *target : owner->getRoom()->getAlivePlayers())
        view.prohibited.insert(target->objectName(),
                               owner->getRoom()->isProhibited(owner, target, card) != nullptr);
    if ((card->targetFixed() && card->getTypeId() < Card::TypeTrick) || card->isDamageCard()) {
        const QList<ServerPlayer *> targets = card->targetFixed()
            ? QList<ServerPlayer *>{const_cast<ServerPlayer *>(owner)}
            : owner->getRoom()->getAlivePlayers();
        for (const ServerPlayer *target : targets)
            view.targetResidue.insert(target->objectName(),
                Sanguosha->correctCardTarget(TargetModSkill::Residue, owner, card, target));
    }
}

// What only the owner knows about one of its own physical cards. asHandCard also
// projects the in-hand limits of a card the owner is about to take. withRules false
// leaves out the owner rules, which cost about one rule query per alive player.
static void projectOwnCardState(AICardView &view, const ServerPlayer *owner, bool asHandCard = false,
                                bool withRules = true, bool deferSeatRules = false, bool deferPlayRules = false)
{
    const Card *card = Sanguosha->getCard(view.effectiveId);
    if (!card || card->isVirtualCard())
        return;
    view.ownerStateKnown = true;
    view.skillNames = card->getSkillNames();
    view.locked = owner->isLocked(card);
    view.jilei = owner->isJilei(card);
    view.usingCard = card->hasFlag(QStringLiteral("using"));
    if (const Card *engineCard = Sanguosha->getEngineCard(view.effectiveId)) {
        view.engineClassName = engineCard->getClassName();
        view.gift = engineCard->isGift() && engineCard->objectName() == card->objectName();
    }
    if (withRules) {
        view.ownerSeatRulesDeferred = deferSeatRules && owner->getRoom()->getCardOwner(view.effectiveId) == owner;
        view.ownerPlayRulesDeferred = deferPlayRules && view.ownerSeatRulesDeferred;
        projectOwnCardRules(view, owner, card, asHandCard || owner->handCards().contains(view.effectiveId));
    }
}

static QJsonObject publicDecisionCard(const Card *card, const ServerPlayer *ruleViewer = nullptr)
{
    if (!card) return {};
    // A declared/judgement card is public; its backing IDs and subcards are not
    // needed by a policy and must never expose a hidden payment card.
    // A physical card being used or judged is on the table; its id is public.
    const int publicId = card->isVirtualCard() ? -1 : card->getEffectiveId();
    QJsonObject result{{"name", card->objectName()}, {"class_name", card->getClassName()},
        {"id", publicId}, {"effective_id", publicId},
        {"target_fixed", card->targetFixed()}, {"virtual_card", card->isVirtualCard()},
        {"kind_of", QJsonArray::fromStringList(card->getKindOfNames())},
        {"type_id", int(card->getTypeId())}, {"suit", int(card->getSuit())},
        {"subtype", card->getSubtype()},
        {"damage_card", card->isDamageCard()},
        {"skill_name", card->getSkillName(false)},
        {"skill_names", QJsonArray::fromStringList(card->getSkillNames())},
        {"skill_names_complete", true},
        {"flags", QJsonArray::fromStringList(card->getFlags())}, // As makeAICardView.
        {"number", card->getNumber()}, {"red", card->isRed()}, {"black", card->isBlack()}};
    if (const auto *weapon = dynamic_cast<const Weapon *>(card))
        result.insert("weapon_range", weapon->getRange());
    // Public card flags (for example zhashicardflag) are part of the declared
    // card, not a hidden hand. Empty means no flag, not an unknown set.
    QJsonArray flags;
    for (const QString &flag : card->getFlags())
        flags.append(flag);
    if (!flags.isEmpty())
        result.insert(QStringLiteral("flags"), flags);
    if (ruleViewer) {
        // Only a private, current decision supplies a viewer. Keep the public
        // face unchanged: these are query facts, never hidden costs or authority.
        AICardView view;
        const bool inHand = !card->isVirtualCard()
            && ruleViewer->handCards().contains(card->getEffectiveId());
        projectOwnCardRules(view, ruleViewer, card, inHand);
        QJsonObject limits, limitsHand, prohibited, residueByTarget;
        for (auto it = view.limits.constBegin(); it != view.limits.constEnd(); ++it)
            limits.insert(QString::number(it.key()), it.value());
        for (auto it = view.limitsHand.constBegin(); it != view.limitsHand.constEnd(); ++it)
            limitsHand.insert(QString::number(it.key()), it.value());
        for (auto it = view.prohibited.constBegin(); it != view.prohibited.constEnd(); ++it)
            prohibited.insert(it.key(), it.value());
        for (auto it = view.targetResidue.constBegin(); it != view.targetResidue.constEnd(); ++it)
            residueByTarget.insert(it.key(), it.value());
        QJsonObject rules{{"limits", limits}, {"available", view.available},
            {"prohibited", prohibited}, {"target_mod_residue", view.targetModResidue},
            {"target_mod_distance", view.targetModDistance}, {"target_mod_extra", view.targetModExtra}};
        if (!residueByTarget.isEmpty())
            result.insert(QStringLiteral("target_residue"), residueByTarget);
        if (inHand) rules.insert(QStringLiteral("limits_hand"), limitsHand);
        if (view.analepticStaticKnown)
            rules.insert(QStringLiteral("analeptic_static_available"), view.analepticStaticAvailable);
        result.insert(QStringLiteral("evaluation_owner"), ruleViewer->objectName());
        result.insert(QStringLiteral("evaluation_rules"), rules);
    }
    return result;
}

static QJsonValue playerName(const ServerPlayer *player)
{
    return player ? QJsonValue(player->objectName()) : QJsonValue(QString());
}

// Tags outlive what their raw pointers name. Follow a pointer only while the room
// still owns it: a seated player, a physical card, or a card the lifetime manager
// tracks as live. Nothing can vouch for a JudgeStruct* or DamageStruct*.
struct AIStateRefs
{
    QSet<const void *> players;
    const RoomState *roomState = nullptr;
    mutable QSet<const void *> cards; // Physical cards, collected on first use.
    bool player(const void *value) const { return !value || players.contains(value); }
    bool isProjectable(const Card *value) const
    {
        if (!value || (roomState && roomState->isProjectableCard(value))) return true;
        // Catalog cards are stable; a lifetime-manager live bit alone is not proof
        // that a historical pointer can still be followed safely.
        for (int id = 0; id < Sanguosha->getCardCount(); ++id)
            if (value == Sanguosha->getEngineCard(id)) return true;
        return false;
    }
    bool card(const Card *value) const
    {
        if (!value || globalCardLifetimeManager().isLive(value)) return true;
        if (cards.isEmpty()) {
            for (int id = 0; id < Sanguosha->getCardCount(); ++id) {
                cards.insert(Sanguosha->getCard(id));
                cards.insert(Sanguosha->getEngineCard(id));
            }
        }
        return cards.contains(value);
    }
};

static AIStateRefs liveStateRefs(const Room &room)
{
    AIStateRefs refs;
    refs.roomState = &const_cast<Room &>(room).roomRuntime()->state();
    // Only membership is shared. Card liveness is checked at the original
    // projection boundary, even if a nested callback just replaced the board.
    static thread_local QList<ServerPlayer *> roster;
    static thread_local QSet<const void *> seated;
    const auto players = room.getPlayers();
    if (!roster.isSharedWith(players) || roster.size() != players.size()) {
        roster = players;
        seated.clear();
        seated.reserve(players.size());
        for (const ServerPlayer *player : players) seated.insert(player);
    }
    refs.players = seated;
    return refs;
}

static QJsonObject damageValue(const DamageStruct &damage)
{
    return QJsonObject{{"from", playerName(damage.from)}, {"to", playerName(damage.to)},
        {"amount", damage.damage}, {"nature", int(damage.nature)}, {"reason", damage.reason},
        {"card", publicDecisionCard(damage.card)},
        {"card_name", damage.card ? damage.card->objectName() : QString()}};
}

static bool publicMoveDestination(Player::Place place)
{
    return place == Player::PlaceEquip || place == Player::PlaceDelayedTrick
        || place == Player::DiscardPile || place == Player::PlaceTable;
}

// One tag or property value. Gameplay structs become the same value objects the
// decision context uses; anything else goes through the JSON-safe state rules.
static bool makeAIOwnStateValue(const QVariant &source, QJsonValue &target, int &remaining,
                                const AIStateRefs &refs)
{
    if (remaining <= 0) return false;
    // Inspect exact-type payloads in place: copying a history struct can register
    // stale auxiliary Card pointers before refs validates the projected fields.
    if (source.userType() == qMetaTypeId<CardUseStruct>()) {
        const CardUseStruct &use = *static_cast<const CardUseStruct *>(source.constData());
        if (!refs.player(use.from) || !refs.isProjectable(use.card)) return false;
        for (const ServerPlayer *to : use.to) if (!refs.player(to)) return false;
        QJsonArray targets;
        for (const ServerPlayer *to : use.to) targets.append(playerName(to));
        target = QJsonObject{{"from", playerName(use.from)}, {"to", targets},
            {"card", publicDecisionCard(use.card)},
            {"nullified_list", QJsonArray::fromStringList(use.nullified_list)}};
    } else if (source.userType() == qMetaTypeId<DamageStruct>()) {
        const DamageStruct &damage = *static_cast<const DamageStruct *>(source.constData());
        if (!refs.player(damage.from) || !refs.player(damage.to) || !refs.card(damage.card)) return false;
        target = damageValue(damage);
    } else if (source.userType() == qMetaTypeId<CardEffectStruct>()) {
        const CardEffectStruct &effect = *static_cast<const CardEffectStruct *>(source.constData());
        if (!refs.player(effect.from) || !refs.player(effect.to) || !refs.card(effect.card)) return false;
        target = QJsonObject{{"from", playerName(effect.from)}, {"to", playerName(effect.to)},
            {"card", publicDecisionCard(effect.card)},
            {"card_name", effect.card ? effect.card->objectName() : QString()},
            {"offset_num", effect.offset_num}, {"nullified", effect.nullified},
            {"no_respond", effect.no_respond}, {"no_offset", effect.no_offset}};
    } else if (source.userType() == qMetaTypeId<DyingStruct>()) {
        const DyingStruct dying = source.value<DyingStruct>();
        if (!refs.player(dying.who)) return false;
        target = QJsonObject{{"who", playerName(dying.who)}};
    } else if (source.userType() == qMetaTypeId<RecoverStruct>()) {
        const RecoverStruct &recover = *static_cast<const RecoverStruct *>(source.constData());
        if (!refs.player(recover.who) || !refs.card(recover.card)) return false;
        target = QJsonObject{{"who", playerName(recover.who)}, {"recover", recover.recover},
            {"reason", recover.reason}, {"card", publicDecisionCard(recover.card)}};
    } else if (source.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(source.constData());
        if (!refs.player(move.from) || !refs.player(move.to)) return false;
        QJsonArray ids;
        if (publicMoveDestination(move.to_place)) for (int id : move.card_ids) ids.append(id);
        target = QJsonObject{{"from", playerName(qobject_cast<const ServerPlayer *>(move.from))},
            {"to", playerName(qobject_cast<const ServerPlayer *>(move.to))},
            {"to_place", int(move.to_place)}, {"card_ids", ids},
            {"reason", QJsonObject{{"reason", move.reason.m_reason},
                {"skill_name", move.reason.m_skillName}}}};
    } else if (source.userType() == qMetaTypeId<ServerPlayer *>()) {
        if (!refs.player(source.value<ServerPlayer *>())) return false;
        target = playerName(source.value<ServerPlayer *>());
    } else if (source.userType() == qMetaTypeId<QList<int>>()) {
        QJsonArray ids;
        for (int id : source.value<QList<int>>()) ids.append(id);
        target = ids;
    } else if (source.userType() == qMetaTypeId<const Card *>()) {
        if (!refs.card(source.value<const Card *>())) return false;
        target = publicDecisionCard(source.value<const Card *>());
    } else if (source.userType() == qMetaTypeId<JudgeStruct *>()) {
        return false;
    } else {
        return makeAIStateValue(source, target, 0, remaining);
    }
    --remaining;
    return true;
}

}

bool AiDecisionCoordinator::evaluateTargetSequence(Room &room, const AIRequest &request,
                                                   const QJsonObject &spec, bool &accepted,
                                                   int &projectionBudget, QString &error)
{
    accepted = false;
    const auto reject = [&](const char *reason) { error = QString::fromLatin1(reason); return false; };
    static const QSet<QString> fields = {"operation", "viewer", "decision_id", "state_revision",
        "candidate_id", "card_id", "targets"};
    for (auto it = spec.constBegin(); it != spec.constEnd(); ++it)
        if (!fields.contains(it.key())) return reject("unknown target sequence field");
    if (spec.value("operation").toString() != QStringLiteral("target_sequence")
        || spec.value("viewer").toString() != request.viewerObjectName
        || spec.value("decision_id").toString() != request.getDecisionId()
        || spec.value("state_revision").toString() != request.getStateRevision()
        || room.roomRuntime()->stateRevision() != request.stateRevision)
        return reject("target sequence request is stale or belongs to another viewer");
    if ((request.kind != AIRequest::Activate && request.kind != AIRequest::UseCard)
        || request.handlingMethod != Card::MethodUse)
        return reject("target sequence requires a card-use request");
    for (const char *field : {"candidate_id", "card_id"}) {
        const QJsonValue value = spec.value(QLatin1String(field));
        if (!value.isDouble() || value.toDouble() < 0 || value.toDouble() > INT_MAX
            || value.toDouble() != std::floor(value.toDouble()))
            return reject("target sequence ticket is invalid");
    }
    const int ticket = spec.value("candidate_id").toInt();
    const int cardId = spec.value("card_id").toInt();
    const AICardCandidateView *issued = nullptr;
    // makeRequest issues one-based tickets in list order. Still require both
    // identifiers, and preserve lookup for filtered or reordered requests.
    if (ticket > 0 && ticket <= request.cardCandidates.size()
        && request.cardCandidates.at(ticket - 1).candidateId == ticket) {
        const auto &candidate = request.cardCandidates.at(ticket - 1);
        if (candidate.cardId == cardId) issued = &candidate;
    }
    if (!issued) {
        for (const auto &candidate : request.cardCandidates)
            if (candidate.candidateId == ticket && candidate.cardId == cardId) { issued = &candidate; break; }
    }
    if (!issued || !issued->available || issued->limited)
        return reject("target sequence candidate was not offered for use");
    ServerPlayer *viewer = room.findPlayerByObjectName(request.viewerObjectName);
    if (!viewer || !viewer->isAlive() || request.worldView.self.objectName != request.viewerObjectName
        || room.getCardOwner(issued->cardId) != viewer)
        return reject("target sequence candidate owner changed");
    const bool held = viewer->handCards().contains(issued->cardId) || viewer->getHandPile().contains(issued->cardId)
        || room.getCardPlace(issued->cardId) == Player::PlaceEquip;
    const Card *card = held ? Sanguosha->getCard(issued->cardId) : nullptr;
    if (!card || card->isVirtualCard()) return reject("target sequence candidate is not a held physical card");
    const QJsonValue rawTargets = spec.value("targets");
    if (!rawTargets.isArray() && !(rawTargets.isObject() && rawTargets.toObject().isEmpty()))
        return reject("target sequence is not a list");
    const QJsonArray values = rawTargets.toArray();
    if (values.size() > 8) return reject("target sequence exceeds projection depth");
    QStringList selected;
    for (const QJsonValue &value : values) {
        if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 128)
            return reject("target sequence name is invalid");
        if (selected.contains(value.toString())) return reject("target sequence repeats a player");
        selected << value.toString();
    }
    EngineRuntimeContextScope contextScope(*Sanguosha, &room);
    LuaRuntime::Binding nativeBinding(room.roomRuntime()->lua(), false);
    RoomState *roomState = room.getRoomState();
    const auto oldReason = roomState->getCurrentCardUseReason();
    const auto oldPattern = roomState->getCurrentCardUsePattern();
    const auto restoreContext = qScopeGuard([&] {
        roomState->setCurrentCardUseReason(oldReason);
        roomState->setCurrentCardUsePattern(oldPattern);
    });
    roomState->setCurrentCardUseReason(request.reason);
    roomState->setCurrentCardUsePattern(request.pattern);
    bool fixed = false, empty = false, pathComplete = false;
    QStringList legal;
    QMap<QString, int> votes;
    QList<QStringList> paths;
    describeCardTargets(room, viewer, card, fixed, empty, pathComplete, legal, votes,
                        paths, projectionBudget, false, &selected);
    if (!pathComplete || room.roomRuntime()->stateRevision() != request.stateRevision)
        return reject("target sequence projection is incomplete or changed state");
    accepted = paths.contains(selected);
    return true;
}

bool AiDecisionCoordinator::evaluateCard(Room &room, const AIRequest &request,
                                         QJsonObject &spec, AIChoiceCardEvaluation &evaluation,
                                         int &projectionBudget, QString &error, std::unique_ptr<Card> *evaluatedCard)
{
    const auto reject = [&](const char *reason) { error = QString::fromLatin1(reason); return false; };
    static const QSet<QString> fields = {"viewer", "decision_id", "state_revision", "source_key",
        "name", "skill", "instance_id", "suit", "number", "subcards", "can_recast"};
    for (auto it = spec.constBegin(); it != spec.constEnd(); ++it)
        if (!fields.contains(it.key())) return reject("unknown card evaluation field");
    if (spec.value("viewer").toString() != request.viewerObjectName
        || spec.value("decision_id").toString() != request.getDecisionId()
        || spec.value("state_revision").toString() != request.getStateRevision()
        || room.roomRuntime()->stateRevision() != request.stateRevision)
        return reject("card evaluation request is stale or belongs to another viewer");
    ServerPlayer *viewer = room.findPlayerByObjectName(request.viewerObjectName);
    if (!viewer || !viewer->isAlive() || request.worldView.self.objectName != request.viewerObjectName)
        return reject("card evaluation owner is unavailable");
    EngineRuntimeContextScope contextScope(*Sanguosha, &room);
    LuaRuntime::Binding nativeBinding(room.roomRuntime()->lua(), false);
    const quint64 generation = SkillSet::generation();
    const auto definitions = room.roomRuntime()->definitions().skillDefinitionVersion();
    const auto alive = room.getAlivePlayers();
    const auto flags = projectionFlags(alive, request.stateRevision, generation, Player::flagGeneration());
    const QString name = spec.value("name").toString(), spelling = spec.value("skill").toString();
    const QString sourceKey = spec.value("source_key").toString();
    if (name.isEmpty() || name.size() > 128 || !spec.value("skill").isString() || spelling.size() > 128
        || sourceKey.isEmpty() || sourceKey.size() > 128)
        return reject("card evaluation source or printing is incomplete");
    // Resolve the native source separately from the policy's printed skill name.
    // Old equipment policies print the card class; use the engine's equipment
    // mapping rather than lowercasing names or treating a label as ownership.
    QString skillName = spelling.startsWith('_') ? spelling.mid(1) : spelling;
    const bool hasSource = !spelling.isEmpty();
    const Skill *definition = hasSource ? Sanguosha->getSkill(skillName) : nullptr;
    if (hasSource && !definition) {
        const std::unique_ptr<Card> prototype(Sanguosha->cloneCard(skillName));
        const auto *equip = prototype ? qobject_cast<const EquipCard *>(prototype.get()) : nullptr;
        definition = equip ? Sanguosha->getSkill(equip) : nullptr;
        if (definition) skillName = definition->objectName();
    }
    const auto *equipment = definition
        ? dynamic_cast<const ViewAsSkillV2 *>(ViewAsSkill::parseViewAsSkill(definition)) : nullptr;
    const auto integer = [](const QJsonValue &value, int low, int high) {
        const double n = value.toDouble(double(low) - 1);
        return value.isDouble() && std::isfinite(n) && std::floor(n) == n && n >= low && n <= high;
    };
    if (!integer(spec.value("suit"), int(Card::SuitToBeDecided), int(Card::NoSuit))
        || !integer(spec.value("number"), -1, 13)
        || (spec.contains("instance_id") && !integer(spec.value("instance_id"), 0, hasSource ? INT_MAX : 0))
        || (spec.contains("can_recast") && !spec.value("can_recast").isBool()))
        return reject("card evaluation printing or instance is invalid");
    const int requestedInstance = spec.value("instance_id").toInt();
    int activationInstance = 0;
    if (hasSource && (!spec.contains("instance_id") || requestedInstance > 0)) {
        for (const AISkillView &skill : request.worldView.self.skills) {
            if (skill.skillName != skillName || skill.invalid || skill.instanceId <= 0
                || (requestedInstance > 0 && skill.instanceId != requestedInstance)) continue;
            if (activationInstance > 0) return reject("card evaluation requires an explicit skill instance");
            activationInstance = skill.instanceId;
        }
    }
    SkillInstanceRef activationRef(viewer->objectName(), SkillInstanceKey(skillName, activationInstance));
    SkillInstanceRef sourceRef;
    if (hasSource && activationInstance > 0) {
        if (viewer->isSkillInvalid(skillName, activationInstance)
            || !viewer->hasSkill(skillName + '#' + QString::number(activationInstance)))
            return reject("card evaluation source instance is not owned and effective");
        sourceRef = room.resolveSkillInstanceRootRef(activationRef);
        if (!sourceRef.isValid()) return reject("card evaluation source root is unavailable");
    } else if (hasSource) {
        // Equipment has no invented positive skill instance. Reuse the same
        // native source preparation as skill actions, including virtual grants.
        // An explicit missing positive instance must never fall through here.
        if (requestedInstance > 0 || !equipment || !equipment->isEquipSkill())
            return reject("card evaluation source instance is not owned and effective");
        SkillContext source;
        source.owner = source.invoker = source.initiator = viewer;
        if (!equipment->prepareEquipSource(&room, source)
            || (!source.physicalEquipSource.isValid() && !source.sourceRef.isValid()))
            return reject("card evaluation equipment source is not owned and effective");
        activationRef = source.activationRef;
        sourceRef = source.sourceRef;
    }
    const QJsonValue rawMaterials = spec.value("subcards");
    // The bounded Lua value reader represents an empty table as an empty object.
    if (!rawMaterials.isArray() && !(rawMaterials.isObject() && rawMaterials.toObject().isEmpty()))
        return reject("card evaluation materials are not a list");
    const QJsonArray materialValues = rawMaterials.toArray();
    // A catalog clone has printing but no skill or payment capability. Material
    // hypotheses still require an owned, effective native source above.
    if (!hasSource && !materialValues.isEmpty()) return reject("printed card evaluation cannot carry materials");
    if (materialValues.size() > 64) return reject("card evaluation material limit exceeded");
    QSet<int> visible, hand, equips, piles, seen;
    for (const AICardView &card : request.worldView.handCards) hand.insert(card.effectiveId);
    for (const AICardView &card : request.worldView.self.equips) equips.insert(card.effectiveId);
    for (const AICardPileView &pile : request.worldView.self.piles)
        if (pile.open) for (int id : pile.cardIds) piles.insert(id);
    visible = hand | equips | piles;
    QList<int> materials;
    for (const QJsonValue &value : materialValues) {
        if (!integer(value, 0, INT_MAX)) return reject("card evaluation material ID is invalid");
        const int id = value.toInt();
        if (seen.contains(id) || !visible.contains(id) || room.getCardOwner(id) != viewer)
            return reject("card evaluation material is duplicate or not owner-visible");
        const Player::Place place = room.getCardPlace(id);
        if (!((hand.contains(id) && place == Player::PlaceHand)
            || (equips.contains(id) && place == Player::PlaceEquip)
            || (piles.contains(id) && place == Player::PlaceSpecial)))
            return reject("card evaluation material changed zone");
        seen.insert(id);
        materials << id;
    }
    bool catalogued = false;
    for (int id = 0; id < Sanguosha->getCardCount(); ++id) {
        const Card *printed = Sanguosha->getEngineCard(id);
        if (printed && printed->objectName() == name && printed->getTypeId() != Card::TypeSkill) {
            catalogued = true;
            break;
        }
    }
    if (!catalogued) return reject("card evaluation name is outside the ordinary card catalog");
    if (--projectionBudget < 0) return reject("card evaluation enumeration budget exhausted");
    TargetModMemoScope memo([&room]() { return room.roomRuntime()->stateRevision(); });
    // A hypothetical Play query does not inherit an outer response/AG pattern.
    // These are request-context fields, not gameplay state, and are always restored.
    RoomState *roomState = room.getRoomState();
    const auto oldReason = roomState->getCurrentCardUseReason();
    const QString oldPattern = roomState->getCurrentCardUsePattern();
    const auto restoreContext = qScopeGuard([&] {
        roomState->setCurrentCardUseReason(oldReason);
        roomState->setCurrentCardUsePattern(oldPattern);
    });
    roomState->setCurrentCardUseReason(CardUseStruct::CARD_USE_REASON_PLAY);
    roomState->setCurrentCardUsePattern(QString());
    std::unique_ptr<Card> card(Sanguosha->cloneCard(name, Card::Suit(spec.value("suit").toInt()),
                                                       spec.value("number").toInt()));
    if (!card || !card->isVirtualCard() || card->getTypeId() == Card::TypeSkill)
        return reject("card evaluation did not construct an ordinary virtual card");
    card->setSkillName(spelling);
    if (hasSource) {
        card->setSkillInstanceId(activationInstance);
        card->setActivationSkill(activationRef.key.skillName, activationRef.key.instanceID);
        card->setSourceSkill(sourceRef.key.skillName, sourceRef.key.instanceID);
    }
    card->addSubcards(materials);
    if (spec.contains("can_recast")) card->setCanRecast(spec.value("can_recast").toBool());
    evaluation.card = makeAICardView(card.get());
    evaluation.card.legacyStringKey = card->toString(); // all materials were owner-visible
    projectOwnCardRules(evaluation.card, viewer, card.get(), !materials.isEmpty() && (seen - hand).isEmpty());
    evaluation.candidate = makeAICardCandidate(room, viewer, card.get(), Card::MethodUse,
                                               AIRequest::Activate, QString(), projectionBudget);
    // No candidateId is assigned. The temporary object and its rules are knowledge,
    // not proof that this skill can produce or submit the requested combination.
    if (room.roomRuntime()->stateRevision() != request.stateRevision || SkillSet::generation() != generation
        || room.roomRuntime()->definitions().skillDefinitionVersion() != definitions || room.getAlivePlayers() != alive)
        return reject("card evaluation state changed during projection");
    for (int index = 0; index < alive.size(); ++index)
        if (!alive.at(index)->matchesFlagList(flags.at(index)))
            return reject("card evaluation flags changed during projection");
    spec.insert("instance_id", activationInstance);
    if (evaluatedCard) *evaluatedCard = std::move(card);
    return true;
}

bool AiDecisionCoordinator::evaluateOwnerRangeCard(Room &room, const AIRequest &request,
    const QJsonObject &spec, AIChoiceCardEvaluation &evaluation, QJsonObject &queries,
    int &projectionBudget, QString &error)
{
    const auto reject = [&](const char *reason) { error = QString::fromLatin1(reason); return false; };
    static const QSet<QString> fields = {"id", "name", "suit", "number", "rawskill", "subcards",
        "can_recast", "flags", "can_slash_target", "distance_limit", "range_fix", "target_prefix", "target"};
    for (auto it = spec.begin(); it != spec.end(); ++it)
        if (!fields.contains(it.key())) return reject("unsupported range query field");
    ServerPlayer *owner = room.findPlayerByObjectName(request.viewerObjectName);
    if (!owner || !owner->isAlive() || room.roomRuntime()->stateRevision() != request.stateRevision)
        return reject("range query owner or revision changed");
    EngineRuntimeContextScope contextScope(*Sanguosha, &room);
    LuaRuntime::Binding nativeBinding(room.roomRuntime()->lua(), false);
    const quint64 generation = SkillSet::generation();
    const auto definitions = room.roomRuntime()->definitions().skillDefinitionVersion();
    const auto alive = room.getAlivePlayers();
    std::unique_ptr<Card> temporary;
    const Card *card = nullptr;
    if (spec.contains("id")) {
        const double number = spec.value("id").toDouble(-1);
        if (!spec.value("id").isDouble() || number < 0 || number >= Sanguosha->getCardCount()
            || std::floor(number) != number) return reject("range physical ID is invalid");
        const int id = int(number);
        bool visible = false;
        for (const AICardView &held : request.worldView.handCards) visible |= held.effectiveId == id;
        for (const AICardView &held : request.worldView.self.equips) visible |= held.effectiveId == id;
        if (!visible || room.getCardOwner(id) != owner
            || (room.getCardPlace(id) != Player::PlaceHand && room.getCardPlace(id) != Player::PlaceEquip))
            return reject("range physical card is outside owner visible zones");
        card = Sanguosha->getCard(id);
        evaluation.card = makeAICardView(card);
        projectOwnCardRules(evaluation.card, owner, card, room.getCardPlace(id) == Player::PlaceHand);
        evaluation.candidate = makeAICardCandidate(room, owner, card, Card::MethodUse,
                                                   AIRequest::Activate, QString(), projectionBudget);
    } else {
        const QJsonValue flags = spec.value("flags");
        if (!((flags.isArray() && flags.toArray().isEmpty()) || (flags.isObject() && flags.toObject().isEmpty())))
            return reject("range virtual flag provenance is unavailable");
        QJsonObject printing{{"viewer", request.viewerObjectName}, {"decision_id", request.getDecisionId()},
            {"state_revision", request.getStateRevision()}, {"source_key", "owner_range"},
            {"name", spec.value("name")}, {"skill", spec.value("rawskill")}, {"suit", spec.value("suit")},
            {"number", spec.value("number")}, {"subcards", spec.value("subcards")}, {"can_recast", spec.value("can_recast")}};
        if (!evaluateCard(room, request, printing, evaluation, projectionBudget, error, &temporary)) return false;
        card = temporary.get();
    }
    // Every result remains evaluation-only. Exact physical rules and virtual
    // construction use the same projectors as ordinary card evaluation.
    evaluation.card.ownerStateKnown = true;
    evaluation.card.locked = owner->isLocked(card);
    evaluation.card.jilei = owner->isJilei(card);
    QJsonObject slashMap;
    for (const ServerPlayer *target : alive) {
        QJsonObject distances;
        for (bool limited : {false, true}) {
            QJsonObject fixes;
            for (int fix = 0; fix <= 2; ++fix) {
                if (--projectionBudget < 0) return reject("range query budget exhausted");
                fixes.insert(QString::number(fix), owner->canSlash(target, card, limited, fix));
            }
            distances.insert(limited ? "true" : "false", fixes);
        }
        slashMap.insert(target->objectName(), distances);
    }
    queries.insert("can_slash_map", slashMap);
    if (spec.contains("can_slash_target")) {
        const auto *target = room.findPlayerByObjectName(spec.value("can_slash_target").toString());
        const double fix = spec.value("range_fix").toDouble(1001);
        if (!alive.contains(const_cast<ServerPlayer *>(target)) || !spec.value("distance_limit").isBool()
            || !std::isfinite(fix) || std::floor(fix) != fix || fix < -1000 || fix > 1000)
            return reject("invalid range Slash query");
        queries.insert("can_slash", owner->canSlash(target, card, spec.value("distance_limit").toBool(), int(fix)));
    }
    if (spec.contains("target_prefix")) {
        const auto rawPrefix = spec.value("target_prefix");
        if ((!rawPrefix.isArray() && !(rawPrefix.isObject() && rawPrefix.toObject().isEmpty()))
            || rawPrefix.toArray().size() > 8)
            return reject("invalid range target prefix");
        QList<const Player *> prefix;
        for (const QJsonValue &name : spec.value("target_prefix").toArray()) {
            const auto *target = room.findPlayerByObjectName(name.toString());
            if (!name.isString() || !alive.contains(const_cast<ServerPlayer *>(target)) || prefix.contains(target))
                return reject("range target prefix is outside living roster");
            prefix << target;
        }
        const auto *target = room.findPlayerByObjectName(spec.value("target").toString());
        if (!alive.contains(const_cast<ServerPlayer *>(target))) return reject("invalid range target");
        queries.insert("target_filter", card->targetFilter(prefix, target, owner));
    }
    if (room.roomRuntime()->stateRevision() != request.stateRevision || SkillSet::generation() != generation
        || room.roomRuntime()->definitions().skillDefinitionVersion() != definitions || room.getAlivePlayers() != alive)
        return reject("range rule projection changed state");
    return true;
}

AiDecisionCoordinator::AiDecisionCoordinator(Room &room,
                                             SkillRuntimeCoordinator &skillRuntime)
    : m_room(room), m_skillRuntime(skillRuntime)
{
}

bool AiDecisionCoordinator::isMarkVisibleTo(const ServerPlayer *owner, const QString &mark,
                                            const ServerPlayer *viewer) const
{
    if (!owner || owner == viewer)
        return true;
    const auto grant = m_markViewers.constFind(aiMarkVisibilityKey(owner->objectName(), mark));
    return grant != m_markViewers.cend()
        && (grant->isEmpty() || grant->contains(viewer ? viewer->objectName() : QString()));
}

void AiDecisionCoordinator::setMarkVisibility(const ServerPlayer *owner, const QString &mark,
                                              int value,
                                              const QList<ServerPlayer *> &viewers)
{
    const QString key = aiMarkVisibilityKey(owner->objectName(), mark);
    if (value == 0) {
        if (m_markViewers.remove(key)) ++m_markVisibilityVersion;
        return;
    }

    QSet<QString> viewerNames;
    foreach (ServerPlayer *viewer, viewers) {
        if (viewer)
            viewerNames.insert(viewer->objectName());
    }
    const auto old = m_markViewers.constFind(key);
    if (old != m_markViewers.cend() && old.value() == viewerNames) return;
    m_markViewers.insert(key, viewerNames);
    ++m_markVisibilityVersion;
}

void AiDecisionCoordinator::recordEvent(int triggerEvent, ServerPlayer *target,
                                        const QVariant &data)
{
    if (triggerEvent == CardFinished && data.canConvert<CardUseStruct>())
        m_room.roomRuntime()->ai().observeOriginalSDUse(triggerEvent, data.value<CardUseStruct>());
    // One bounded, value-only log per Room. Nothing here keeps a pointer: the structs
    // are read once, while they are still valid, and only names and ids are kept.
    AIEventView event{};
    event.sequence = ++m_eventSequence;
    event.revision = m_room.roomRuntime()->stateRevision();
    event.triggerEvent = triggerEvent;
    event.kind = QStringLiteral("other");
    if (target) {
        event.to = target->objectName();
        if (data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
            // The notification seat is independent of the move destination.
            // Share only this public name, never a hand, pile or movement ID.
            const quint64 names = Player::objectNameGeneration();
            if (m_moveTargetNames != names) {
                m_moveTargets.clear();
                m_moveTargetNames = names;
            }
            auto &details = m_moveTargets[event.to];
            if (details.isEmpty()) details.insert(QStringLiteral("player"), event.to);
            event.details = details;
        } else {
            event.details.insert(QStringLiteral("player"), event.to);
        }
    }
    const auto describeCard = [&event](const Card *card) {
        if (!card) return;
        event.cardClass = card->getClassName();
        event.cardSkill = card->getSkillName(false);
        event.details.insert("card", publicDecisionCard(card));
        event.details.insert("card_skills", QJsonArray::fromStringList(card->getSkillNames()));
        // These flags describe the published action, not a player's private flags.
        event.intentionSuppressed = card->hasFlag("AIGlobal_ComboFallback")
            || card->hasFlag("meihuomoyan") || card->hasFlag("sgkgodshunshi")
            || card->hasFlag("kenewmieyao");
    };
    const auto describeUse = [&](const CardUseStruct &use) {
        // Keep the pre-observation targets, including their order and any duplicates.
        // Reading card metadata must not carry a reference into a mutable event.
        const auto targets = use.to;
        const Card *card = use.card;
        event.kind = QStringLiteral("card_use");
        event.from = use.from ? use.from->objectName() : QString();
        describeCard(card);
        event.targets = RoomRoster::targetNames(targets);
        if (card) {
            event.cardName = card->objectName();
            if (!card->isVirtualCard()) event.cardIds << card->getEffectiveId();
        }
    };
    const auto describeMove = [&event](const CardsMoveOneTimeStruct &move) {
        event.kind = QStringLiteral("card_move");
        event.from = move.from ? move.from->objectName() : QString();
        event.to = move.to ? move.to->objectName() : QString();
        event.place = int(move.to_place);
        event.amount = move.card_ids.size();
        if (publicMoveDestination(move.to_place)) {
            event.cardIds = move.card_ids;
        } else if (move.to_place == Player::PlaceHand || move.to_place == Player::PlaceSpecial) {
            event.privateCardIds = move.card_ids;
            event.privateViewer = event.to;
        }
    };
    if (data.canConvert<DamageStruct>()) {
        const DamageStruct damage = data.value<DamageStruct>();
        event.kind = QStringLiteral("damage");
        event.from = damage.from ? damage.from->objectName() : QString();
        event.to = damage.to ? damage.to->objectName() : QString();
        event.amount = damage.damage;
        event.nature = int(damage.nature);
        event.reason = damage.reason;
        event.chain = damage.chain;
        event.transfer = damage.transfer;
        event.byUser = damage.by_user;
        event.details.insert("prevented", damage.prevented);
        describeCard(damage.card);
        if (damage.card) {
            event.cardName = damage.card->objectName();
            if (!damage.card->isVirtualCard())
                event.cardIds << damage.card->getEffectiveId();
        }
    } else if (data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        // Read the live payload without copying the reason and its card references per seat.
        describeMove(*static_cast<const CardsMoveOneTimeStruct *>(data.constData()));
    } else if (data.canConvert<CardsMoveOneTimeStruct>()) {
        describeMove(data.value<CardsMoveOneTimeStruct>());
    } else if (data.canConvert<CardEffectStruct>()) {
        const CardEffectStruct effect = data.value<CardEffectStruct>();
        event.kind = QStringLiteral("card_effect");
        event.from = effect.from ? effect.from->objectName() : QString();
        event.to = effect.to ? effect.to->objectName() : QString();
        event.details.insert("offset_num", effect.offset_num);
        event.details.insert("no_respond", effect.no_respond);
        event.details.insert("no_offset", effect.no_offset);
        if (effect.card) {
            describeCard(effect.card);
            event.cardName = effect.card->objectName();
            if (!effect.card->isVirtualCard())
                event.cardIds << effect.card->getEffectiveId();
        }
    } else if (data.canConvert<JudgeStruct *>()) {
        const JudgeStruct *judge = data.value<JudgeStruct *>();
        if (judge) {
            event.kind = QStringLiteral("judge");
            event.to = judge->who ? judge->who->objectName() : QString();
            event.reason = judge->reason;
            event.good = judge->good;
            if (judge->card) {
                describeCard(judge->card);
                event.cardName = judge->card->objectName();
                event.cardIds << judge->card->getEffectiveId();
            }
        }
    } else if (data.canConvert<RecoverStruct>()) {
        const RecoverStruct recover = data.value<RecoverStruct>();
        event.kind = QStringLiteral("recover");
        event.from = recover.who ? recover.who->objectName() : QString();
        event.amount = recover.recover;
        event.reason = recover.reason;
        if (recover.card) event.cardName = recover.card->objectName();
        describeCard(recover.card);
    } else if (data.canConvert<DeathStruct>()) {
        const DeathStruct death = data.value<DeathStruct>();
        event.kind = QStringLiteral("death");
        event.to = death.who ? death.who->objectName() : QString();
        if (death.damage) {
            event.from = death.damage->from ? death.damage->from->objectName() : QString();
            event.reason = death.damage->reason;
            if (death.damage->card) event.cardName = death.damage->card->objectName();
            describeCard(death.damage->card);
        }
    } else if (data.canConvert<DyingStruct>()) {
        const DyingStruct dying = data.value<DyingStruct>();
        event.kind = QStringLiteral("dying");
        event.to = dying.who ? dying.who->objectName() : QString();
    } else if (data.userType() == qMetaTypeId<CardUseStruct>()) {
        // Pin the variant's existing payload and card leases across description.
        // TargetConfirmed visits every seat, even for a single equipment card.
        const QVariant snapshot = data;
        describeUse(*static_cast<const CardUseStruct *>(snapshot.constData()));
    } else if (data.canConvert<CardUseStruct>()) {
        describeUse(data.value<CardUseStruct>());
    }
    if (triggerEvent == ChoiceMade && data.userType() == QMetaType::QString) {
        // Admit public choices only. Serialized response/Yiji card IDs may be
        // hidden, so never copy the raw ChoiceMade string into a public event.
        const QStringList choice = data.toString().split(QChar(':'));
        const QString kind = choice.value(0);
        if (kind == QStringLiteral("playerChosen") || kind == QStringLiteral("Yiji")) {
            event.kind = QStringLiteral("choice");
            event.from = target ? target->objectName() : QString();
            event.reason = choice.value(1);
            event.details.insert("choice_kind", kind);
            // playerChosen carries only player names; Yiji also carries card IDs.
            if (kind == QStringLiteral("playerChosen"))
                event.details.insert("prompt_list", QJsonArray::fromStringList(choice));
            for (const QString &name : choice.value(2).split(QChar('+'), Qt::SkipEmptyParts)) {
                if (m_room.findPlayerByObjectName(name, true)) event.targets << name;
            }
        } else if (kind == QStringLiteral("skillInvoke") || kind == QStringLiteral("skillChoice")) {
            event.kind = QStringLiteral("choice");
            event.from = target ? target->objectName() : QString();
            // This internal notification does not prove the answer was broadcast.
            event.privateEvent = true;
            event.privateViewer = event.from;
            event.reason = choice.value(1);
            event.details.insert("choice_kind", kind);
            event.details.insert("answer", choice.value(2));
            const auto *observation = m_room.m_aiChoiceContext;
            if (kind == QStringLiteral("skillChoice") && event.reason == QStringLiteral("known_both")
                && observation && observation->payload == &data && observation->input
                && observation->player == target && observation->reason == event.reason
                && observation->answer == choice.value(2)
                && observation->input->canConvert<ServerPlayer *>()) {
                const auto *revealed = observation->input->value<ServerPlayer *>();
                if (revealed && liveStateRefs(m_room).player(revealed))
                    event.details.insert(QStringLiteral("original_known_both_target"), revealed->objectName());
            }
        }
    }
    if (Config.EnableHegemony && (triggerEvent == CardUsed || triggerEvent == CardResponded
        || triggerEvent == CardFinished || triggerEvent == CardsMoveOneTime
        || triggerEvent == CardEffected || triggerEvent == DamageComplete || triggerEvent == HpRecover)) {
        // Observation only: an accepted AI answer is never evidence of payment.
        // Keep native stages and history parents explicit for offline comparison.
        QJsonObject audit{{"event", triggerEvent}, {"kind", event.kind},
            {"revision", double(event.revision)}, {"history_event", double(m_room.currentHistoryEventId())},
            {"use_event", double(m_room.historyParent(m_room.currentHistoryEventId(),
                QStringLiteral("use_card"), true).value("id").toLongLong())},
            {"from", event.from}, {"to", event.to},
            {"targets", QJsonArray::fromStringList(event.targets)}, {"amount", event.amount}};
        if (event.details.contains("card")) audit.insert("card", event.details.value("card"));
        const auto material = [](const Card *card) {
            QJsonArray ids;
            if (card) {
                const QList<int> cards = card->isVirtualCard() ? card->getSubcards()
                    : QList<int>{card->getEffectiveId()};
                for (int id : cards) if (id >= 0) ids.append(id);
            }
            return ids;
        };
        if (data.canConvert<CardUseStruct>()) audit.insert("materials", material(data.value<CardUseStruct>().card));
        else if (data.canConvert<CardResponseStruct>()) {
            const CardResponseStruct response = data.value<CardResponseStruct>();
            audit.insert("kind", "card_response");
            audit.insert("from", target ? target->objectName() : QString());
            audit.insert("card", publicDecisionCard(response.m_card));
            audit.insert("materials", material(response.m_card));
        } else if (data.canConvert<CardsMoveOneTimeStruct>()) {
            const CardsMoveOneTimeStruct move = data.value<CardsMoveOneTimeStruct>();
            QJsonArray ids, places;
            // Match the existing public-destination boundary. Hidden draws stay
            // count-only in this observer log as well.
            for (int id : event.cardIds) ids.append(id);
            for (Player::Place place : move.from_places) places.append(int(place));
            audit.insert("cards", ids); audit.insert("from_places", places);
            audit.insert("to_place", int(move.to_place));
            audit.insert("move_reason", move.reason.m_reason);
            audit.insert("move_skill", move.reason.m_skillName);
        }
        qInfo().noquote() << "[AI_HEGEMONY_OBSERVED]"
            << QJsonDocument(audit).toJson(QJsonDocument::Compact);
    }
    // Large seat walks advance this 64-entry window for every notification.
    // Leave space for a full window of appends between list relocations.
    if (m_events.isEmpty() && AIWorldView::usesHighSeatCountRules(m_room.getMode()))
        m_events.reserve(2 * AiEventLogLimit);
    while (m_events.size() >= AiEventLogLimit)
        m_events.removeFirst();
    m_publicEventsReady = false;

    // Consume at the event boundary, never by replaying the truncated diagnostic
    // log. One canonical stage per action prevents duplicate intention updates.
    const bool canonical = triggerEvent == TargetSpecified || triggerEvent == DamageInflicted
        || triggerEvent == HpRecover || triggerEvent == Death
        || (triggerEvent == ChoiceMade && event.kind == QStringLiteral("choice"));
    if (!canonical || !Config.EnableAI || !m_room.roomRuntime()->ai().lua().rawState()) {
        m_events.append(std::move(event));
        return;
    }
    // A nested event can evict this record while observers are still reading it.
    m_events.append(event);
    // Keep both immutable payloads local to this broadcast. The log retains
    // the recipient for future queries. Each Lua call gets fresh tables.
    const QString recipient = event.privateViewer;
    event.privateViewer.clear();
    std::optional<AIEventView> publicEvent;
    if (!event.privateCardIds.isEmpty()) {
        publicEvent.emplace(event);
        publicEvent->privateCardIds.clear();
    }
    const auto observers = m_room.getAlivePlayers();
    for (ServerPlayer *observer : observers) {
        if (event.privateEvent && recipient != observer->objectName()) continue;
        AIWorldView world = buildWorldView(observer, true, true, false, false, !ServerInfo.EnableHegemony);
        // A policy hook may have nested into gameplay. Check the name at the
        // same boundary as the card-visibility decision.
        const auto &visible = publicEvent && recipient != observer->objectName() ? *publicEvent : event;
        QString error;
        if (!m_room.roomRuntime()->ai().processEvent(world, visible,
                                                     m_room.roomRuntime()->lua(), &error, this))
            qWarning().noquote() << "Isolated AI event rejected:" << event.sequence
                                  << observer->objectName() << error;
    }
}

AiDecisionCoordinator::PublicBoard AiDecisionCoordinator::publicBoard(bool deferSeatStats) const
{
    static const bool probe = qEnvironmentVariableIntValue("QSAN_AI_WV_PROBE") > 0;
    const quint64 revision = m_room.roomRuntime()->stateRevision();
    const quint64 generation = SkillSet::generation();
    const quint64 definitions = m_room.roomRuntime()->definitions().skillDefinitionVersion();
    const quint64 eventSequence = m_eventSequence;
    const auto players = m_room.getPlayers();
    const auto alivePlayers = m_room.getAlivePlayers();
    if (m_publicBoardValid && m_publicBoard.revision == revision && m_publicBoard.seatStatsDeferred == deferSeatStats
        && m_publicBoardGeneration == generation
        && m_publicBoardDefinitions == definitions
        && m_publicBoardPlayers == players && m_publicBoardAlivePlayers == alivePlayers) {
        if (probe) qInfo() << "[AI_WV] public_board hit revision=" << revision
                           << "event=" << eventSequence;
        return m_publicBoard;
    }

    // Invalidate before calling gameplay hooks. Keep a local value: a nested
    // request must not overwrite the snapshot an outer projection is using.
    m_publicBoardValid = false;
    QElapsedTimer timer;
    if (probe) timer.start();
    const PublicBoard board = buildPublicBoard(deferSeatStats);
    m_publicBoardValid = revision == m_room.roomRuntime()->stateRevision()
        && generation == SkillSet::generation()
        && definitions == m_room.roomRuntime()->definitions().skillDefinitionVersion()
        && players == m_room.getPlayers()
        && alivePlayers == m_room.getAlivePlayers();
    if (m_publicBoardValid) {
        m_publicBoard = board;
        m_publicBoardGeneration = generation;
        m_publicBoardDefinitions = definitions;
        m_publicBoardPlayers = players;
        m_publicBoardAlivePlayers = alivePlayers;
        m_publicSkills.clear();
        ++m_publicBoardStamp;
    }
    if (probe) qInfo() << "[AI_WV] public_board build revision=" << revision
                       << "event=" << eventSequence << "ms=" << timer.elapsed()
                       << "reusable=" << m_publicBoardValid;
    return board;
}

bool AiDecisionCoordinator::publicBoardCurrent() const
{
    return m_publicBoardValid
        && m_publicBoard.revision == m_room.roomRuntime()->stateRevision()
        && m_publicBoardGeneration == SkillSet::generation()
        && m_publicBoardDefinitions == m_room.roomRuntime()->definitions().skillDefinitionVersion()
        && m_publicBoardPlayers == m_room.getPlayers()
        && m_publicBoardAlivePlayers == m_room.getAlivePlayers();
}

QHash<QString, QJsonObject> AiDecisionCoordinator::prototypeRules() const
{
    // Reused for exactly as long as the cached board it was built with.
    if (m_prototypeRulesValid && m_prototypeRulesStamp == m_publicBoardStamp && publicBoardCurrent())
        return m_prototypeRules;
    m_prototypeRulesValid = false;
    const quint64 stamp = m_publicBoardStamp;
    const QHash<QString, QJsonObject> rules = buildPrototypeRules();
    if (stamp == m_publicBoardStamp && publicBoardCurrent()) {
        m_prototypeRules = rules;
        m_prototypeRulesStamp = stamp;
        m_prototypeRulesValid = true;
    }
    return rules;
}

QMap<QString, QMap<QString, int>> AiDecisionCoordinator::lordDistances() const
{
    if (m_lordDistancesValid && m_lordDistancesStamp == m_publicBoardStamp && publicBoardCurrent())
        return m_lordDistances;
    m_lordDistancesValid = false;
    const quint64 stamp = m_publicBoardStamp;
    QMap<QString, QMap<QString, int>> rows;
    const auto alive = m_room.getAlivePlayers();
    for (ServerPlayer *lord : alive) {
        if (!lord->isLord()) continue;
        for (ServerPlayer *player : alive)
            if (player != lord) rows[player->objectName()].insert(lord->objectName(), player->distanceTo(lord));
    }
    if (stamp == m_publicBoardStamp && publicBoardCurrent()) {
        m_lordDistances = rows;
        m_lordDistancesStamp = stamp;
        m_lordDistancesValid = true;
    }
    return rows;
}

namespace {

const QStringList aiBasicPrototypes{QStringLiteral("slash"), QStringLiteral("jink"),
    QStringLiteral("peach"), QStringLiteral("analeptic"), QStringLiteral("nullification")};

QJsonObject readPrototypeRule(const ServerPlayer *player, const Card *prototype)
{
    return {{"use_limited", player->isCardLimited(prototype, Card::MethodUse)},
            {"response_limited", player->isCardLimited(prototype, Card::MethodResponse)},
            {"available", prototype->isAvailable(player)},
            {"target_mod_residue", Sanguosha->correctCardTarget(TargetModSkill::Residue, player, prototype)},
            {"residue_unlimited", Sanguosha->hasResidueUnlimited(player, prototype)},
            {"target_mod_distance", Sanguosha->correctCardTarget(TargetModSkill::DistanceLimit, player, prototype)},
            {"target_mod_extra", Sanguosha->correctCardTarget(TargetModSkill::ExtraTarget, player, prototype)}};
}

}

QHash<QString, QJsonObject> AiDecisionCoordinator::buildPrototypeRules() const
{
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    // One clone of each basic prototype, released with this function.
    QList<const Card *> prototypes;
    for (const QString &name : aiBasicPrototypes) {
        if (Card *prototype = Sanguosha->cloneCard(name)) {
            prototype->deleteLater();
            prototypes << prototype;
        }
    }
    QHash<QString, QJsonObject> result;
    for (ServerPlayer *player : m_room.getAllPlayers(true)) {
        QJsonObject byClass;
        for (const Card *prototype : prototypes)
            byClass.insert(prototype->getClassName(), readPrototypeRule(player, prototype));
        result.insert(player->objectName(), byClass);
    }
    return result;
}

static bool hasPublicSourceArmorLimit(const Player &beneficiary, const Player &source)
{
    const QString ownerName = beneficiary.objectName();
    const QString sourceName = source.objectName();
    if (beneficiary.hasFlag(QStringLiteral("ikaoxue_bound_") + sourceName)
        || source.property("mobilexianzhen_targets").toString().split(QLatin1Char('+')).contains(ownerName))
        return true;

    const QString pattern = QStringLiteral("Armor|.|.|.|target:") + sourceName;
    const auto receipts = QJsonDocument::fromJson(source.property("XianzhenEffects").toByteArray()).array();
    for (const QJsonValue &entry : receipts) {
        const QJsonObject receipt = entry.toObject();
        if (receipt.value("target").toString() == ownerName && receipt.value("armor_pattern").toString() == pattern)
            return true;
    }
    return false;
}

AiDecisionCoordinator::PublicBoard AiDecisionCoordinator::buildPublicBoard(bool deferSeatStats) const
{
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    // Native skill queries must use the same Room's gameplay callbacks.
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    PublicBoard board;
    board.seatStatsDeferred = deferSeatStats;
    board.modeId = m_room.getMode();
    board.revision = m_room.roomRuntime()->stateRevision();
    ServerPlayer *current = m_room.getCurrent();
    board.currentPlayer = current ? current->objectName() : QString();
    board.currentPhase = current ? int(current->getPhase()) : int(Player::NotActive);
    const auto players = m_room.getPlayers();
    board.playerOrder.reserve(players.size());
    for (ServerPlayer *player : players)
        board.playerOrder << player->objectName();
    const auto alivePlayers = m_room.getAlivePlayers();
    board.alivePlayerOrder.reserve(alivePlayers.size());
    for (ServerPlayer *player : alivePlayers)
        board.alivePlayerOrder << player->objectName();
    if (AIWorldView::isLargeIdentityMode(board.modeId))
        board.alivePlayerNames = QSet<QString>(board.alivePlayerOrder.cbegin(), board.alivePlayerOrder.cend());

    const auto allPlayers = m_room.getAllPlayers(true);
    board.players.reserve(allPlayers.size());
    board.playerRows.reserve(allPlayers.size());
    QHash<QString, QString> controllerLinks;
    QHash<QString, QString> controllerRoots;
    const bool hasControlLinks = ServerPlayer::hasControllerLinks(allPlayers);
    if (hasControlLinks) {
        controllerLinks.reserve(allPlayers.size());
        for (ServerPlayer *player : allPlayers)
            controllerLinks.insert(player->objectName(), player->getTag(QStringLiteral("Controller_Name")).toString());
    }
    // Resolve each control edge once. Cycles keep their entry identity, matching the
    // old read-only walk; resolving a snapshot must never repair gameplay state.
    for (auto link = controllerLinks.cbegin(); link != controllerLinks.cend(); ++link) {
        if (link.value().isEmpty()) continue;
        QString currentName = link.key();
        if (controllerRoots.contains(currentName)) continue;
        QStringList path;
        QHash<QString, int> positions;
        while (!controllerRoots.contains(currentName) && !positions.contains(currentName)) {
            positions.insert(currentName, path.size());
            path << currentName;
            const QString next = controllerLinks.value(currentName);
            if (next.isEmpty() || !controllerLinks.contains(next)) {
                controllerRoots.insert(currentName, currentName);
                break;
            }
            currentName = next;
        }
        const QString root = controllerRoots.value(currentName, currentName);
        const int cycleStart = controllerRoots.contains(currentName) ? path.size()
            : positions.value(currentName);
        for (int index = 0; index < path.size(); ++index)
            controllerRoots.insert(path.at(index), index >= cycleStart ? path.at(index) : root);
    }
    QHash<const QMetaObject *, QStringList> skillClasses;
    for (ServerPlayer *player : allPlayers) {
        PublicPlayer row;
        row.player = player;
        AIPlayerView &playerView = row.view;
        playerView.objectName = player->objectName();
        // Resolve control links without getActualController's repair/mutation path.
        playerView.controller = controllerRoots.value(playerView.objectName, playerView.objectName);
        playerView.seat = player->getSeat();
        playerView.hp = player->getHp();
        playerView.maxHp = player->getMaxHp();
        playerView.handcardCount = player->getHandcardNum();
        playerView.phase = int(player->getPhase());
        playerView.alive = player->isAlive();
        playerView.dead = player->isDead();
        playerView.removed = player->isRemoved();
        playerView.inYinniState = player->inYinniState();
        playerView.turnOpen = player->isTurnOpen();
        playerView.playOpen = player->isPlayOpen();
        // Room::setPlayerFlag broadcasts every flag change to all clients.
        playerView.privateFlagsVisible = true;
        playerView.privateFlags = player->getFlagList();
        for (int phase = int(Player::RoundStart); phase <= int(Player::Finish); ++phase)
            playerView.skippedPhases.insert(phase, player->isSkipped(Player::Phase(phase)));
        if (!deferSeatStats) {
            playerView.attackRangeWithoutWeapon = player->getAttackRange(false);
            playerView.maxCards = player->getMaxCards();
            playerView.attackRange = player->getAttackRange();
        }
        playerView.hasJudgeArea = player->hasJudgeArea();
        for (int area = 0; area < 5; ++area)
            if (player->hasEquipArea(area)) playerView.equipAreas << area;
        for (const QByteArray &name : player->dynamicPropertyNames()) {
            const QString key = QString::fromUtf8(name);
            if (key.startsWith(QStringLiteral("ChangeSkill_")) && key.endsWith(QStringLiteral("_State")))
                playerView.changeSkillStates.insert(key.mid(12, key.size() - 18),
                                                    player->property(name.constData()).toInt());
        }
        playerView.kongcheng = player->isKongcheng();
        playerView.wounded = player->isWounded();
        playerView.faceUp = player->faceUp();
        playerView.chained = player->isChained();
        playerView.playerState = player->getState();
        playerView.hujia = player->getHujia();
        playerView.gender = int(player->getGender());
        playerView.lord = player->isLord();
        if (const ServerPlayer *beneficiary = m_room.getEquipAreaBeneficiary(player))
            playerView.equipAreaBeneficiary = beneficiary->objectName();
        playerView.offensiveHorseCorrection = player->getEffectiveHorseCorrection(false, nullptr);
        playerView.defensiveHorseCorrection = player->getEffectiveHorseCorrection(true, nullptr);
        const auto limitations = player->getCardLimitationDetails();
        const bool hasSourceLimit = std::any_of(limitations.cbegin(), limitations.cend(), [](const QVariant &entry) {
            const QVariantMap fields = entry.toMap();
            return fields.value("method").toInt() == int(Card::MethodEffect)
                && fields.value("pattern").toString().contains(QStringLiteral("|target:"));
        });
        QStringList physicalArmorNames;
        for (const EffectiveEquip &source : player->getEffectiveEquips()) {
            const Card *card = Sanguosha->getCard(source.cardId);
            const auto *equip = card ? qobject_cast<const EquipCard *>(card->getRealCard()) : nullptr;
            if (!equip || !source.areaOwner) continue;
            const int slot = equip->location();
            const bool active = player->isAlive()
                && (source.areaOwner->hasEquipArea(slot)
                    || source.areaOwner->getMark(QStringLiteral("IgnoreArea%1").arg(slot)) > 0)
                && !player->isEquipsNullified(equip, nullptr, source.areaOwner);
            const auto *weapon = qobject_cast<const Weapon *>(equip);
            AIEffectiveEquipView equipment{source.cardId, source.areaOwner->objectName(),
                                           playerView.objectName, active,
                                           weapon ? weapon->getRange(player) : -1, {}};
            if (active && hasSourceLimit) {
                for (const ServerPlayer *attacker : alivePlayers)
                    if (player->isEquipsNullified(equip, attacker, source.areaOwner))
                        equipment.nullifiedSources << attacker->objectName();
            }
            row.hasEquipExclusions |= !equipment.nullifiedSources.isEmpty();
            playerView.effectiveEquips.append(std::move(equipment));
            if (active && slot == EquipCard::ArmorLocation)
                physicalArmorNames << equip->objectName();
        }
        // Armor visibility still depends on the viewer in hegemony. The blocking
        // scan and the physical armor do not, so they are resolved once.
        bool armorBlocked = false;
        // Same 50p cost trap as Player::viewAsEquipSources: scan the small
        // ViewAsEquipSkill list instead of every attached skill instance.
        for (const ViewAsEquipSkill *skill : player->viewAsEquipCandidates()) {
            if (!skill) continue;
            const QString skillName = skill->objectName();
            if (!player->hasSkill(skillName)) continue;
            for (int id : player->getSkillInstanceIds(skillName)) {
                if (!player->isSkillInvalid(skillName, id)) {
                    armorBlocked = true;
                    break;
                }
            }
            if (armorBlocked) break;
        }
        row.armorBasis = !armorBlocked
            && player->property("View_As_Equips_List").toString().isEmpty();
        if (row.armorBasis) {
            physicalArmorNames.removeDuplicates();
            row.armorEffectNames = physicalArmorNames;
            row.activeArmorName = physicalArmorNames.value(0);
        } else {
            // A view-as equipment source: ask the full query for every armor name
            // the player could have (physical, or granted by property or skill).
            QStringList names = physicalArmorNames;
            names << player->property("View_As_Equips_List").toString().split('+', Qt::SkipEmptyParts);
            for (const ViewAsEquipSkill *skill : player->viewAsEquipCandidates())
                if (skill && player->hasSkill(skill->objectName()))
                    names << skill->viewAsEquip(player).split(',', Qt::SkipEmptyParts);
            names.removeDuplicates();
            for (const QString &name : names)
                if (player->hasArmorEffect(name)) row.armorEffectNames << name;
        }
        for (int slot = 0; slot < 5; ++slot) {
            if (const EquipCard *equip = player->getEquip(slot))
                playerView.equipSlots.insert(slot, equip->getEffectiveId());
        }

        if (playerView.alive) {
            QSet<int> usableWoodenOxCards;
            for (const int id : player->getHandPile()) {
                const ServerPlayer *holder = m_room.getCardOwner(id);
                if (holder && m_room.getCardPlace(id) == Player::PlaceSpecial
                    && holder->getPileName(id) == QLatin1String("wooden_ox"))
                    usableWoodenOxCards.insert(id);
            }
            playerView.usableWoodenOxCount = usableWoodenOxCards.size();
        }

        row.kingdom = player->getKingdom();
        row.hegemonyKingdom = player->getHegemonyKingdom();
        row.hasActualGeneral1 = player->getActualGeneral1() != nullptr;
        row.shownOneGeneral = player->hasShownOneGeneral();
        row.shownGeneral = player->hasShownGeneral();
        row.shownGeneral2 = player->hasShownGeneral2();
        row.generalName = player->getGeneralName();
        row.general2Name = player->getGeneral2Name();
        row.actualGeneral1Name = player->getActualGeneral1Name();
        row.actualGeneral2Name = player->getActualGeneral2Name();
        row.role = player->getRole();
        row.roleRevealed = m_room.isRoleRevealed(player);
        board.customRoles = board.customRoles || player->getRoleEnum() == Player::UnknownRole;

        foreach (const Card *card, player->getEquips())
            playerView.equips << makeAICardView(card);
        foreach (const Card *card, player->getJudgingArea())
            playerView.judgingArea << makeAICardView(card);
        // Preserve the owner's entire snapshot. Only unconditional grants
        // belong in the common view. The recipient list can change even if
        // assigning the same numeric amount did not advance the room revision.
        row.marks = player->markSnapshot();
        row.markVisibilityVersion = m_markVisibilityVersion;
        for (auto mark = row.marks.cbegin(); mark != row.marks.cend(); ++mark) {
            const auto grant = m_markViewers.constFind(aiMarkVisibilityKey(playerView.objectName, mark.key()));
            if (grant == m_markViewers.cend()) continue;
            if (grant->isEmpty()) playerView.publicMarks.insert(mark.key(), mark.value());
            else row.restrictedMarks.insert(mark.key(), mark.value());
        }

        foreach (const QString &pileName, player->getPileNames()) {
            PublicPile pile;
            pile.name = pileName;
            pile.cardIds = player->getPile(pileName);
            pile.handPile = pileName == QStringLiteral("wooden_ox")
                || pileName.startsWith(QChar('&'));
            foreach (const int cardId, pile.cardIds) {
                if (const Card *card = Sanguosha->getCard(cardId))
                    pile.cards << makeAICardView(card);
            }
            row.piles << pile;
        }
        // Display cards are shown to the table, so their ids are public.
        const QString displayProperty = player->property("display_cards").toString();
        if (!displayProperty.isEmpty()) {
            foreach (const QString &idText, displayProperty.split(QChar('+'))) {
                bool parsed = false;
                const int cardId = idText.toInt(&parsed);
                if (parsed && player->handCards().contains(cardId))
                    playerView.displayCards << cardId;
            }
        }

        auto instances = player->getSkillInstances();
        for (SkillInstance &instance : instances) {
            if (!instance.visible) continue;
            const Skill *skill = Sanguosha->getSkill(instance.skillName);
            if (!skill || !skill->isVisible()) continue;
            PublicSkill cached;
            AISkillView &skillView = cached.view;
            skillView.skillName = instance.skillName;
            skillView.instanceId = instance.instanceID;
            skillView.source = int(instance.source);
            skillView.invalid = player->isSkillInvalid(skill, instance.instanceID);
            skillView.hasAmountOverride = instance.hasAmountOverride;
            skillView.amount = instance.hasAmountOverride ? instance.amountOverride : 0;
            skillView.hasViewAsSkill = ViewAsSkill::parseViewAsSkill(skill) != nullptr;
            if (const ViewAsEquipSkill *equipSkill = Sanguosha->getViewAsEquipSkill(instance.skillName)) {
                skillView.viewAsEquipKnown = true;
                skillView.viewAsEquipNames = equipSkill->viewAsEquip(player).split(',', Qt::SkipEmptyParts);
            }
            skillView.description = skill->getDescription();
            skillView.limitMark = skill->getLimitMark();
            skillView.families = skill->familyList();
            if (const TriggerSkill *trigger = Sanguosha->getTriggerSkill(instance.skillName))
                for (TriggerEvent event : trigger->getTriggerEvents())
                    skillView.triggerEvents << int(event);
            const auto *type = skill->metaObject();
            auto &classes = skillClasses[type];
            if (classes.isEmpty())
                for (const QMetaObject *meta = type; meta; meta = meta->superClass())
                    classes << QString::fromLatin1(meta->className());
            skillView.skillClasses = classes;
            skillView.frequency = int(skill->getFrequency(player));
            skillView.lordSkill = skill->isLordSkill();
            skillView.attachedLordSkill = skill->isAttachedLordSkill();
            // A lord skill only works while its owner is the lord of a played kingdom.
            skillView.lordSkillEffective = skill->isLordSkill()
                && player->hasLordSkill(skill->objectName());
            skillView.correctState = makeAIStateObject(instance.correctState);
            cached.instance = std::move(instance);
            row.skills.append(std::move(cached));
        }
        if (playerView.dead) board.deadRows.append(board.players.size());
        if (!board.playerRows.contains(player)) board.playerRows.insert(player, board.players.size());
        board.players.append(std::move(row));
    }
    if (deferSeatStats && AIWorldView::isLargeIdentityMode(board.modeId)) {
        auto &roster = board.policyRoster;
        roster.seats.reserve(board.players.size());
        roster.sortedRows.reserve(board.players.size());
        for (const auto &row : std::as_const(board.players)) {
            roster.append(row.view.objectName);
            if (row.view.lord && board.alivePlayerNames.contains(row.view.objectName))
                roster.aliveLords.append(row.view.objectName);
        }
        std::stable_sort(roster.sortedRows.begin(), roster.sortedRows.end(), [&](qsizetype a, qsizetype b) {
            return board.players.at(a).view.objectName < board.players.at(b).view.objectName;
        });
        // Ambiguous names require stable viewer-first insertion order.
        for (qsizetype i = 1; i < roster.sortedRows.size(); ++i) {
            if (board.players.at(roster.sortedRows.at(i - 1)).view.objectName
                == board.players.at(roster.sortedRows.at(i)).view.objectName) {
                roster = {};
                return board;
            }
        }
        // Encode the two public ID lists once per board, never per recipient.
        const auto encode = [](const QStringList &names) {
            QList<QByteArray> keys;
            keys.reserve(names.size());
            for (const QString &name : names) keys.append(name.toUtf8());
            return keys;
        };
        roster.playerOrder = encode(board.playerOrder);
        roster.alivePlayerOrder = board.alivePlayerOrder == board.playerOrder
            ? roster.playerOrder : encode(board.alivePlayerOrder);
    }
    return board;
}

static QJsonObject makeAIHegemonyFacts(const Room &room, const ServerPlayer *viewer)
{
    QJsonObject facts{{"enabled", true},
        {"first_show_reward", Config.value("RewardTheFirstShowingPlayer", true).toBool()},
        {"enable_lord_conversion", Config.value("EnableLordConvertion", false).toBool()},
        {"owner_can_recover", viewer->canRecover()},
        {"owner_slash_count", viewer->getSlashCount()},
        {"owner_extra_slash_specific_assignee", viewer->property("extra_slash_specific_assignee").toString()}};
    QString ownKingdom = viewer->getSeemingKingdom();
    if (ownKingdom.isEmpty()) {
        ownKingdom = viewer->getRole().startsWith("careerist")
            ? viewer->getRole() : viewer->getHegemonyKingdom();
    }
    facts.insert("own_kingdom", ownKingdom);
    const General *ownHead = viewer->getActualGeneral1();
    facts.insert("owner_head_kingdom", ownHead ? ownHead->getKingdom() : QString());
    const Player *ownLord = viewer->getLord();
    facts.insert("owner_hegemony_lord", ownLord ? ownLord->objectName() : QString());
    const int uses = room.countHistoryCards(viewer);
    const int responses = room.countHistoryCards(viewer, QStringLiteral("turn"), QString(), true);
    // An incomplete history stays absent rather than being turned into zero.
    if (uses >= 0) facts.insert("owner_card_used_times", uses);
    if (responses >= 0) facts.insert("owner_card_responded_times", responses);

    QJsonObject players, publicLords, friendships, jadeSeal, generalPiles, definitions, souls;
    const QList<ServerPlayer *> roster = room.getPlayers();
    for (const QString &kingdom : Sanguosha->getKingdoms())
        publicLords.insert(kingdom, QString());
    QJsonObject cardCounts = const_cast<Room &>(room).roomRuntime()->ai().publicCardCounts();
    cardCounts.insert(QStringLiteral("ban_packages"),
                      QJsonArray::fromStringList(Sanguosha->getBanPackages()));
    QJsonObject discardEngineKinds;
    for (const int cardId : const_cast<Room &>(room).getDiscardPile()) {
        const Card *engineCard = Sanguosha->getEngineCard(cardId);
        if (engineCard)
            discardEngineKinds.insert(QString::number(cardId),
                QJsonArray::fromStringList(engineCard->getKindOfNames()));
    }
    cardCounts.insert(QStringLiteral("discard_engine_kinds"), discardEngineKinds);

    // getKnownCard(..., "h") observes hand and Wooden Ox only. Preserve that
    // domain and its plain class/suit/color keys; public equips are not hand cards.
    auto incrementVisibleCard = [](QJsonObject &counts, const Card *card) {
        if (!card) return;
        QSet<QString> kinds;
        for (const QString &name : card->getKindOfNames()) kinds.insert(name);
        kinds.insert(card->getSuitString());
        const QString color = card->isRed() ? QStringLiteral("red")
            : card->isBlack() ? QStringLiteral("black") : QString();
        if (!color.isEmpty()) {
            kinds.insert(color);
        }
        for (const QString &key : kinds)
            counts.insert(key, counts.value(key).toInt() + 1);
    };
    QJsonObject visibleCounts;
    for (const ServerPlayer *player : roster) {
        QSet<int> seen;
        QJsonObject counts;
        int handVisibleCount = 0;
        int woodenOxVisibleCount = 0;
        const auto addCard = [&](int cardId, bool woodenOx) {
            if (seen.contains(cardId) || !cardVisibleTo(room, cardId, viewer)) return;
            const Card *card = Sanguosha->getCard(cardId);
            if (!card) return;
            seen.insert(cardId);
            if (woodenOx) ++woodenOxVisibleCount;
            else ++handVisibleCount;
            incrementVisibleCard(counts, card);
        };
        for (const Card *card : player->getHandcards()) {
            if (!card || !cardVisibleTo(room, card->getEffectiveId(), viewer)) continue;
            addCard(card->getEffectiveId(), false);
        }
        for (const int cardId : player->getPile(QStringLiteral("wooden_ox")))
            addCard(cardId, true);
        visibleCounts.insert(player->objectName(), QJsonObject{
            {"hand_visible_count", handVisibleCount},
            {"wooden_ox_visible_count", woodenOxVisibleCount},
            {"counts", counts}});
    }
    cardCounts.insert(QStringLiteral("visible_counts"), visibleCounts);
    facts.insert(QStringLiteral("card_counts"), cardCounts);

    const General *actualHead = viewer->getActualGeneral1();
    const General *actualDeputy = viewer->getActualGeneral2();
    const auto generalGender = [](const General *general) -> QJsonValue {
        return general ? QJsonValue(QJsonObject{{"male", general->isMale()},
                                                {"female", general->isFemale()}})
                       : QJsonValue(false);
    };
    // Raw means Player::getGeneral[2], including its concealed placeholder;
    // actual means the owner's private selected general. They are not aliases.
    facts.insert(QStringLiteral("owner_raw_head"), generalGender(viewer->getGeneral()));
    facts.insert(QStringLiteral("owner_raw_deputy"), generalGender(viewer->getGeneral2()));
    facts.insert(QStringLiteral("owner_actual_head"), generalGender(actualHead));
    facts.insert(QStringLiteral("owner_actual_deputy"), generalGender(actualDeputy));
    const auto addGeneral = [&definitions](const QString &name) {
        if (name.isEmpty() || definitions.contains(name)) return;
        const General *general = Sanguosha->getGeneral(name);
        if (!general) return;
        QJsonArray skills;
        for (const Skill *skill : general->getVisibleSkillList())
            skills.append(QJsonObject{{"name", skill->objectName()},
                {"description", skill->getDescription()}, {"frequency", int(skill->getFrequency())}});
        definitions.insert(name, QJsonObject{{"exists", true}, {"kingdom", general->getKingdom()},
            {"kingdoms", general->getKingdoms()}, {"double_kingdoms", general->isDoubleKingdoms()},
            {"male", general->isMale()}, {"female", general->isFemale()}, {"skills", skills}});
    };
    addGeneral(QStringLiteral("anjiang"));
    for (const ServerPlayer *player : roster) {
        const bool owner = player == viewer;
        const bool headShown = player->hasShownGeneral();
        const bool deputyShown = player->hasShownGeneral2();
        const QString head = owner ? player->getActualGeneral1Name()
            : headShown ? player->getGeneralName() : QStringLiteral("anjiang");
        const QString deputy = owner ? player->getActualGeneral2Name()
            : deputyShown ? player->getGeneral2Name() : QStringLiteral("anjiang");
        const QString publicHead = headShown ? player->getGeneralName() : QStringLiteral("anjiang");
        const QString publicDeputy = deputyShown ? player->getGeneral2Name() : QStringLiteral("anjiang");
        addGeneral(head);
        addGeneral(deputy);
        const General *knownHead = Sanguosha->getGeneral(head);
        QJsonObject row{{"shown_head", headShown}, {"shown_deputy", deputyShown},
            {"shown_one", player->hasShownOneGeneral()}, {"shown_all", player->hasShownAllGenerals()},
            {"public_kingdom", player->getSeemingKingdom()},
            {"public_careerist", player->hasShownRole() && player->getRole() == "careerist"},
            {"head", head}, {"deputy", deputy}, {"public_head", publicHead}, {"public_deputy", publicDeputy},
            {"head_kingdom", knownHead ? knownHead->getKingdom() : QString()}};
        // Duanchang announces these slots publicly without revealing their generals.
        const QStringList viewed = viewer->getTag(QStringLiteral("KnownBoth_") + player->objectName())
            .toString().split('+', Qt::KeepEmptyParts);
        bool seen = false;
        for (const QString &slot : viewed) seen = seen || !slot.isEmpty();
        row.insert("known_both_seen", seen ? 1 : 0);
        row.insert("duanchang", QJsonArray::fromStringList(
            player->property("Duanchang").toString().split(',', Qt::SkipEmptyParts)));
        QJsonObject shownSkills, skillSlots;
        for (const SkillInstance &instance : player->getSkillInstances()) {
            const Skill *skill = Sanguosha->getSkill(instance.skillName);
            if (!instance.visible || !skill || !skill->isVisible()) continue;
            if (!SkillRuntimeCoordinator::canReceiveSkillInstance(room, viewer, player, instance)) continue;
            QJsonObject slot = skillSlots.value(instance.skillName).toObject();
            slot.insert("head", slot.value("head").toBool() || instance.bindHead == 1);
            slot.insert("deputy", slot.value("deputy").toBool() || instance.bindHead == 2);
            skillSlots.insert(instance.skillName, slot);
            // The owner receives concealed instances too. Only publicly shown
            // roots enter shown_skills, preserving same-name slot identities.
            const Player *sourceOwner = player;
            const SkillInstance *source = &instance;
            QSet<QString> visited;
            while (source && source->source == SourceAttached) {
                const QString ref = sourceOwner->objectName() + QChar(0x1f) + source->key().toString();
                if (visited.contains(ref)) { source = nullptr; break; }
                visited.insert(ref);
                sourceOwner = room.findPlayerByObjectName(source->parentRef.ownerObjectName, true);
                source = sourceOwner ? sourceOwner->findSkillInstance(source->parentRef.key.skillName,
                    source->parentRef.key.instanceID) : nullptr;
            }
            if (!source || source->source == SourceHelper || !source->visible) continue;
            if (source->source == SourceInnate && !HegemonyMode::innateGeneralShown(sourceOwner, source->bindHead)) continue;
            const QString general = source->bindHead == 1 ? sourceOwner->getGeneralName()
                : source->bindHead == 2 ? sourceOwner->getGeneral2Name() : QString();
            QJsonObject entry{{"general", general}, {"head", source->bindHead == 1},
                {"bind_head", source->bindHead}, {"instance_id", instance.instanceID},
                {"source_owner", sourceOwner->objectName()}};
            QJsonObject previous = shownSkills.value(instance.skillName).toObject();
            QJsonArray instances = previous.value("instances").toArray();
            instances.append(entry);
            const bool boundHere = sourceOwner == player && (source->bindHead == 1 || source->bindHead == 2);
            const int previousSlot = previous.value("bind_head").toInt();
            const bool previouslyBoundHere = previous.value("source_owner").toString() == player->objectName()
                && (previousSlot == 1 || previousSlot == 2);
            // An unbound acquired/foreign attached instance must not replace a
            // same-name general source. Exact consumers retain every instance.
            if (!previous.isEmpty() && (!boundHere || (previouslyBoundHere && previousSlot <= source->bindHead)))
                entry = previous;
            entry.insert("instances", instances);
            shownSkills.insert(instance.skillName, entry);
        }
        row.insert("shown_skills", shownSkills);
        row.insert("slots", skillSlots);
        if (owner) row.insert("can_show", QJsonObject{{"head", player->canShowGeneral("h")},
            {"deputy", player->canShowGeneral("d")}, {"h", player->canShowGeneral("h")}, {"d", player->canShowGeneral("d")}});
        QJsonObject friends, siege;
        for (const ServerPlayer *other : roster) {
            friends.insert(other->objectName(), player->isFriendWith(other));
            siege.insert(other->objectName(), player->isAlive() && other->isAlive()
                && player->inSiegeRelation(player, other));
        }
        row.insert("siege_targets", siege);
        friendships.insert(player->objectName(), friends);
        players.insert(player->objectName(), row);
        jadeSeal.insert(player->objectName(), player->hasShownOneGeneral() && player->hasTreasure("JadeSeal"));
        if (headShown && player->isAlive() && player->isHegemonyLord())
            publicLords.insert(player->getKingdom(), player->objectName());

        QJsonObject open, piles, lookup;
        QJsonArray names;
        for (const QString &name : player->getGeneralPileNames()) {
            const bool visible = owner || player->generalPileOpen(name, viewer->objectName());
            if (!visible) continue;
            // Closed general-pile names and contents remain private too.
            names.append(name);
            open.insert(name, true);
            const QStringList contents = player->getGeneralPile(name);
            piles.insert(name, QJsonArray::fromStringList(contents));
            for (const QString &general : contents) {
                addGeneral(general);
                // A private duplicate must not change this viewer's answer.
                if (!lookup.contains(general)) lookup.insert(general, name);
            }
        }
        generalPiles.insert(player->objectName(), QJsonObject{{"complete", true},
            {"open", open}, {"names", names}, {"piles", piles}, {"lookup", lookup}});
        const bool soulVisible = owner || player->generalPileOpen("soul", viewer->objectName());
        QJsonObject soul{{"known", soulVisible}, {"visible", soulVisible}};
        if (soulVisible) soul.insert("names", QJsonArray::fromStringList(player->getGeneralPile("soul")));
        souls.insert(player->objectName(), soul);
    }
    facts.insert("players", players);
    facts.insert("public_friends", friendships);
    facts.insert("public_lords", publicLords);
    facts.insert("jade_seal", jadeSeal);
    facts.insert("kingdoms", QJsonArray::fromStringList(Sanguosha->getKingdoms()));
    facts.insert("general_piles", generalPiles);
    facts.insert("general_definitions", definitions);
    facts.insert("soul_piles", souls);
    facts.insert("soul_general_definitions", definitions);
    return facts;
}

static void projectViewerPrototypeRules(QJsonObject &prototypes, const Room &room, const ServerPlayer *viewer)
{
    // The printed wine and empty-prefix Slash queries include private source restrictions.
    const QString analepticClass = QStringLiteral("Analeptic");
    if (prototypes.contains(analepticClass)) {
        if (Card *analeptic = Sanguosha->cloneCard(QStringLiteral("analeptic"))) {
            analeptic->deleteLater();
            QJsonObject rules = prototypes.value(analepticClass).toObject();
            rules.insert("analeptic_static_available", Analeptic::IsAvailable(viewer, analeptic));
            prototypes.insert(analepticClass, rules);
        }
    }
    const QString slashClass = QStringLiteral("Slash");
    if (viewer->isAlive() && prototypes.contains(slashClass)) {
        if (Card *slash = Sanguosha->cloneCard(QStringLiteral("slash"))) {
            slash->deleteLater();
            QJsonObject rules = prototypes.value(slashClass).toObject();
            QJsonObject filters;
            for (ServerPlayer *target : room.getAlivePlayers())
                filters.insert(target->objectName(), slash->targetFilter({}, target, viewer));
            rules.insert("target_filter_empty", filters);
            rules.insert("extra_target", rules.value("target_mod_extra"));
            prototypes.insert(slashClass, rules);
        }
    }
}

QJsonObject AiDecisionCoordinator::resolvePrototypeRules(const QString &playerName, const QString &viewerName,
                                                        quint64 revision, const QString &prototypeClass) const
{
    if (m_room.roomRuntime()->stateRevision() != revision) return {};
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    QJsonObject rules;
    if (prototypeClass.isEmpty()) {
        rules = prototypeRules().value(playerName);
    } else if (m_prototypeRulesValid && m_prototypeRulesStamp == m_publicBoardStamp && publicBoardCurrent()) {
        const QJsonValue rule = m_prototypeRules.value(playerName).value(prototypeClass);
        if (!rule.isUndefined()) rules.insert(prototypeClass, rule);
    } else if (const ServerPlayer *player = m_room.findPlayerByObjectName(playerName, true)) {
        // The room may override a printed template. Use its actual class and
        // the same last-definition precedence as the full table.
        for (auto name = aiBasicPrototypes.crbegin(); name != aiBasicPrototypes.crend(); ++name) {
            if (Card *prototype = Sanguosha->cloneCard(*name)) {
                prototype->deleteLater();
                if (prototype->getClassName() == prototypeClass) {
                    rules.insert(prototypeClass, readPrototypeRule(player, prototype));
                    break;
                }
            }
        }
    }
    if (playerName == viewerName) {
        if (const ServerPlayer *viewer = m_room.findPlayerByObjectName(viewerName, true))
            projectViewerPrototypeRules(rules, m_room, viewer);
    }
    return rules;
}

template <typename Query>
static QJsonValue queryOwnedCardRule(Room &room, const AIWorldView &world, const AICardView &issued, Query query)
{
    const auto current = [&] {
        return world.revision == room.roomRuntime()->stateRevision()
            && world.ownerRuleSkillGeneration == SkillSet::generation()
            && world.ownerRuleDefinitionVersion == room.roomRuntime()->definitions().skillDefinitionVersion();
    };
    const QJsonValue unknown(QJsonValue::Undefined);
    if (!world.ownerSeatRulesDeferred || !issued.ownerSeatRulesDeferred || !current()) return unknown;
    EngineRuntimeContextScope contextScope(*Sanguosha, &room);
    LuaRuntime::Binding nativeBinding(room.roomRuntime()->lua(), false);
    ServerPlayer *owner = room.findPlayerByObjectName(world.self.objectName, true);
    const Card *card = Sanguosha->getCard(issued.effectiveId);
    if (!owner || !card || card->isVirtualCard()
        || room.getCardOwner(issued.effectiveId) != owner
        || card->objectName() != issued.objectName || card->getClassName() != issued.className
        || int(card->getSuit()) != issued.suit || card->getNumber() != issued.number
        || card->getFlags() != issued.flags || card->getSkillNames() != issued.skillNames)
        return unknown;

    RoomState *state = room.getRoomState();
    const auto reason = state->getCurrentCardUseReason();
    const auto pattern = state->getCurrentCardUsePattern();
    const auto restore = qScopeGuard([&] {
        state->setCurrentCardUseReason(reason);
        state->setCurrentCardUsePattern(pattern);
    });
    state->setCurrentCardUseReason(world.ownerRuleReason);
    state->setCurrentCardUsePattern(world.ownerRulePattern);
    const QJsonValue result = query(owner, card);
    return current() ? result : unknown;
}

bool AiDecisionCoordinator::resolveOwnPlayRules(const AIWorldView &world, const AICardView &issued,
                                               AICardView &result) const
{
    if (!issued.ownerPlayRulesDeferred) return false;
    return queryOwnedCardRule(m_room, world, issued, [&](ServerPlayer *owner, const Card *card) {
        projectOwnPlayRules(result, owner, card);
        return QJsonValue(true);
    }).toBool();
}

QJsonValue AiDecisionCoordinator::resolveOwnCardSeatRule(const AIWorldView &world, const AICardView &issued,
                                                        const QString &targetName, bool residue) const
{
    if (residue && (!issued.hasTargetResidue()
        || (issued.targetFixed && targetName != world.self.objectName))) return QJsonValue(QJsonValue::Undefined);
    if (!(residue && issued.targetFixed) && !world.hasAlivePlayer(targetName)) return QJsonValue(QJsonValue::Undefined);

    const ServerPlayer *target = m_room.findPlayerByObjectName(targetName, true);
    if (!target) return QJsonValue(QJsonValue::Undefined);
    return queryOwnedCardRule(m_room, world, issued, [&](ServerPlayer *owner, const Card *card) {
        return residue ? QJsonValue(Sanguosha->correctCardTarget(TargetModSkill::Residue, owner, card, target))
                       : QJsonValue(m_room.isProhibited(owner, target, card) != nullptr);
    });
}

static QList<AICardView> projectKnownHand(const ServerPlayer *player, const ServerPlayer *viewer, bool handVisible)
{
    QList<AICardView> cards;
    if (player == viewer) return cards;
    const auto hand = player->getHandcards();
    if (hand.isEmpty()) return cards;
    const QString visibleFlag = handVisible ? QString()
        : QStringLiteral("visible_%1_%2").arg(viewer->objectName(), player->objectName());
    for (const Card *card : hand) {
        if (card && (handVisible || card->hasFlag(QStringLiteral("visible")) || card->hasFlag(visibleFlag)))
            cards << makeAICardView(card);
    }
    return cards;
}

QList<AICardPileView> AiDecisionCoordinator::projectVisiblePiles(const PublicPlayer &row, const ServerPlayer *viewer)
{
    QList<AICardPileView> piles;
    for (const PublicPile &pile : row.piles) {
        AICardPileView view;
        view.name = pile.name;
        view.count = pile.cardIds.size();
        view.handPile = pile.handPile;
        view.open = row.player == viewer || row.player->pileOpen(pile.name, viewer->objectName());
        if (view.open) {
            view.cardIds = pile.cardIds;
            view.cards = pile.cards;
        }
        piles << view;
    }
    return piles;
}

static QMap<QString, QMap<QString, bool>> projectDiscardRules(const Room &room, const ServerPlayer *viewer)
{
    QMap<QString, QMap<QString, bool>> rules;
    for (const ServerPlayer *other : room.getAllPlayers()) {
        // Compound zones succeed if any constituent zone permits a discard.
        const bool hand = viewer->canDiscard(other, QStringLiteral("h"));
        const bool equip = viewer->canDiscard(other, QStringLiteral("e"));
        const bool judge = viewer->canDiscard(other, QStringLiteral("j"));
        QMap<QString, bool> row{{QStringLiteral("h"), hand}, {QStringLiteral("e"), equip},
            {QStringLiteral("j"), judge}, {QStringLiteral("he"), hand || equip},
            {QStringLiteral("hj"), hand || judge}, {QStringLiteral("ej"), equip || judge},
            {QStringLiteral("hej"), hand || equip || judge}};
        // An existential zone answer exposes no hidden card identities.
        for (const Card *card : other->getCards("hej")) {
            if (!card) continue;
            const int id = card->getEffectiveId();
            if (id >= 0 && cardVisibleTo(room, id, viewer))
                row.insert(QStringLiteral("id:%1").arg(id), viewer->canDiscard(other, id));
        }
        rules.insert(other->objectName(), row);
    }
    return rules;
}

bool AiDecisionCoordinator::resolveEventPlayerField(const AIWorldView &world, const AIPlayerView &seat,
                                                     AIEventPlayerField field, EventFieldValue &detail) const
{
    const auto current = [&] {
        return world.revision == m_room.roomRuntime()->stateRevision()
            && world.ownerRuleSkillGeneration == SkillSet::generation()
            && world.ownerRuleDefinitionVersion == m_room.roomRuntime()->definitions().skillDefinitionVersion()
            && world.ownerRuleReason == m_room.getRoomState()->getCurrentCardUseReason()
            && world.ownerRulePattern == m_room.getRoomState()->getCurrentCardUsePattern();
    };
    const bool deferred = isSeatStatistic(field) ? world.seatStatsDeferred : field == AIEventPlayerField::CanDiscard
        ? world.defersDiscardRules() : world.eventPlayerFieldsDeferred;
    if (!deferred || !current()) return false;
    EngineRuntimeContextScope context(*Sanguosha, &m_room);
    LuaRuntime::Binding nativeBinding(m_room.roomRuntime()->lua(), false);
    const auto *viewer = m_room.findPlayerByObjectName(world.self.objectName, true);
    const auto *player = m_room.findPlayerByObjectName(seat.objectName, true);
    if (!viewer || !player) return false;
    const bool own = viewer == player;
    switch (field) {
    case AIEventPlayerField::MaxCards:
        detail.statistic = player->getMaxCards();
        break;
    case AIEventPlayerField::AttackRange:
        detail.statistic = player->getAttackRange();
        break;
    case AIEventPlayerField::AttackRangeWithoutWeapon:
        detail.statistic = player->getAttackRange(false);
        break;
    case AIEventPlayerField::Hand:
        if (!own) return false;
        for (const Card *card : viewer->getHandcards()) {
            AICardView view = makeAICardView(card);
            projectOwnCardState(view, viewer, false, false);
            detail.cards.append(std::move(view));
        }
        break;
    case AIEventPlayerField::KnownCards:
        detail.cards = projectKnownHand(player, viewer, seat.handVisible);
        break;
    case AIEventPlayerField::Equips:
        detail.cards = seat.equips;
        if (own) for (AICardView &card : detail.cards) projectOwnCardState(card, viewer, false, false);
        break;
    case AIEventPlayerField::JudgingArea:
        detail.cards = seat.judgingArea;
        break;
    case AIEventPlayerField::Piles: {
        const auto board = publicBoard(world.seatStatsDeferred);
        const auto row = board.playerRows.constFind(player);
        if (row == board.playerRows.cend()) return false;
        detail.piles = projectVisiblePiles(board.players.at(row.value()), viewer);
        if (own) for (auto &pile : detail.piles)
            for (auto &card : pile.cards) projectOwnCardState(card, viewer, false, false);
        break;
    }
    case AIEventPlayerField::CanDiscard:
        if (!own) return false;
        detail.canDiscard = projectDiscardRules(m_room, viewer);
        break;
    case AIEventPlayerField::CanSlashWithoutCrossbow:
        if (!own) return false;
        detail.canSlashWithoutCrossbow = viewer->canSlashWithoutCrossbow();
        break;
    }
    return current();
}

std::optional<int> AiDecisionCoordinator::resolveWorldDistance(const AIWorldView &world,
                                                              const QString &from, const QString &to) const
{
    const auto current = [&] {
        return world.revision == m_room.roomRuntime()->stateRevision()
            && world.ownerRuleSkillGeneration == SkillSet::generation()
            && world.ownerRuleDefinitionVersion == m_room.roomRuntime()->definitions().skillDefinitionVersion()
            && world.ownerRuleReason == m_room.getRoomState()->getCurrentCardUseReason()
            && world.ownerRulePattern == m_room.getRoomState()->getCurrentCardUsePattern();
    };
    if (!world.distancesDeferred || from == to || !current()) return std::nullopt;
    const bool lordScope = world.distanceScope == QStringLiteral("lord");
    if (!lordScope) {
        const QString &viewer = world.self.objectName;
        if (from != viewer && to != viewer) return std::nullopt;
        if (!world.hasAlivePlayer(from == viewer ? to : from)) return std::nullopt;
    }
    EngineRuntimeContextScope context(*Sanguosha, &m_room);
    LuaRuntime::Binding nativeBinding(m_room.roomRuntime()->lua(), false);
    const auto *source = m_room.findPlayerByObjectName(from, true);
    const auto *target = m_room.findPlayerByObjectName(to, true);
    if (!source || !target) return std::nullopt;
    const quint64 stamp = m_publicBoardStamp;
    if (lordScope) {
        if (!target->isLord() || !world.hasAlivePlayer(from)
            || !world.hasAlivePlayer(to)) return std::nullopt;
        if (publicBoardCurrent() && m_lordDistancesStamp == stamp) {
            const auto row = m_lordDistances.constFind(from);
            if (row != m_lordDistances.cend()) {
                const auto value = row->constFind(to);
                if (value != row->cend()) return value.value();
            }
        }
    }
    const int distance = source->distanceTo(target);
    if (!current()) return std::nullopt;
    if (lordScope && stamp == m_publicBoardStamp && publicBoardCurrent()) {
        if (m_lordDistancesStamp != stamp) {
            m_lordDistances.clear();
            m_lordDistancesStamp = stamp;
            m_lordDistancesValid = false; // The eager projection still requires a complete matrix.
        }
        m_lordDistances[from].insert(to, distance);
    }
    return distance;
}

// Count the actual mode string once, independently of the viewer's knowledge
// of dead seats. Invalid mode letters still make the composition unknown.
static QJsonObject publicRoleComposition(const QString &roles)
{
    static thread_local QString previous;
    static thread_local QJsonObject counts;
    if (!counts.isEmpty() && previous == roles) return counts;
    int lord = 0, loyalist = 0, rebel = 0, renegade = 0;
    for (QChar role : roles) {
        switch (role.unicode()) {
        case 'Z': ++lord; break;
        case 'C': ++loyalist; break;
        case 'F': ++rebel; break;
        case 'N': ++renegade; break;
        default: return {};
        }
    }
    previous = roles;
    counts = QJsonObject{{"lord", lord}, {"loyalist", loyalist}, {"rebel", rebel}, {"renegade", renegade}};
    return counts;
}

AIWorldView AiDecisionCoordinator::projectWorldView(const PublicBoard &board, ServerPlayer *viewer,
                                                    bool compactPolicy, bool eventOnly, bool deferPrototypeRules,
                                                    bool deferOwnerSeatRules, bool deferEventPlayerFields,
                                                    bool deferViewerDistances) const
{
    AiWorldProjectionProbe probe;
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    AIWorldView world;
    world.modeId = board.modeId;
    world.seatStatsDeferred = board.seatStatsDeferred;
    world.revision = board.revision;
    world.ownerSeatRulesDeferred = deferOwnerSeatRules && !eventOnly;
    world.eventPlayerFieldsDeferred = eventOnly && deferEventPlayerFields;
    world.distancesDeferred = compactPolicy && !ServerInfo.EnableHegemony
        && ((!eventOnly && deferViewerDistances) || (world.isLargeIdentityRoom()
            && (world.ownerSeatRulesDeferred || world.eventPlayerFieldsDeferred)));
    if (world.ownerSeatRulesDeferred || world.eventPlayerFieldsDeferred || world.distancesDeferred) {
        world.ownerRuleReason = m_room.getRoomState()->getCurrentCardUseReason();
        world.ownerRulePattern = m_room.getRoomState()->getCurrentCardUsePattern();
        world.ownerRuleSkillGeneration = SkillSet::generation();
        world.ownerRuleDefinitionVersion = m_room.roomRuntime()->definitions().skillDefinitionVersion();
    }
    world.currentPlayer = board.currentPlayer;
    world.currentPhase = board.currentPhase;
    world.playerOrder = board.playerOrder;
    if (world.eventPlayerFieldsDeferred && !board.policyRoster.seats.isEmpty()) {
        world.policyRoster = board.policyRoster;
        world.policyViewerRow = board.playerRows.value(viewer, -1);
    }
    world.alivePlayerOrder = board.alivePlayerOrder;
    world.alivePlayerNames = board.alivePlayerNames;
    world.customRoles = board.customRoles;
    world.turnCount = m_room.getTag(QStringLiteral("TurnLengthCount")).toInt();
    world.drawPileCount = m_room.getDrawPile().size();
    if (const ServerPlayer *dying = m_room.getCurrentDyingPlayer())
        world.currentDying = dying->objectName();
    if (!eventOnly) {
        // A card use is public once announced. Skip a use whose pointers the room no
        // longer owns.
        const AIStateRefs refs = liveStateRefs(m_room);
        int remaining = AiStateMaxValues;
        const QVariantMap tags = m_room.getAllTags();
        const QString prefix = QStringLiteral("UseHistory");
        for (auto it = tags.lowerBound(prefix); it != tags.cend() && it.key().startsWith(prefix); ++it) {
            if (it.value().userType() != qMetaTypeId<CardUseStruct>()) continue;
            QJsonValue value;
            if (makeAIOwnStateValue(it.value(), value, remaining, refs))
                world.useHistory.insert(it.key().mid(10), value);
        }
    }
    world.enableHegemony = ServerInfo.EnableHegemony;
    world.aiHumanized = !AIWorldView::usesHighSeatCountRules(board.modeId)
        && Config.value(QStringLiteral("AIHumanized"), true).toBool();
    world.originAiDelay = Config.OriginAIDelay;
    if (!viewer || viewer->getRoom() != &m_room) return world;
    world.aiChatEnabled = viewer->getState() == QStringLiteral("robot")
        && Config.OriginAIDelay > 0 && world.aiHumanized;

    // The mode's role composition is public; subtract the dead whose roles this
    // viewer can see. Any hidden dead role leaves the living counts unknown.
    const QString roles = Sanguosha->getRoles(board.modeId);
    QJsonObject roleCounts = !board.customRoles && roles.size() == board.players.size()
        ? publicRoleComposition(roles) : QJsonObject();
    bool roleCountsKnown = !roleCounts.isEmpty();
    for (qsizetype index : board.deadRows) {
        if (!roleCountsKnown) break;
        const auto &row = board.players.at(index);
        if (!m_room.canSeeRole(viewer, row.player) || !roleCounts.contains(row.role)) {
            roleCountsKnown = false;
            break;
        }
        roleCounts.insert(row.role, roleCounts.value(row.role).toInt() - 1);
    }
    world.roleCountsKnown = roleCountsKnown;
    if (roleCountsKnown) world.roleCounts = roleCounts;

    const bool hegemony = ServerInfo.EnableHegemony;
    // Only the isolated Nullification response supplies deferViewerDistances. Its physical
    // candidates match a response pattern independently of main-phase play legality.
    const bool deferPlayRules = deferViewerDistances && world.isLargeIdentityRoom() && !hegemony;
    // Only public skill rows are observer-independent in identity mode. A nested
    // callback can replace the cached board, or change skill state mid-projection.
    const quint64 boardStamp = m_publicBoardStamp;
    const bool sharePublicSkills = !hegemony && AIWorldView::isLargeIdentityMode(world.modeId)
        && board.players.constData() == m_publicBoard.players.constData() && publicBoardCurrent();
    const auto skillRowsCurrent = [&] {
        return sharePublicSkills && m_publicBoardValid && boardStamp == m_publicBoardStamp
            && world.revision == m_room.roomRuntime()->stateRevision()
            && m_publicBoardGeneration == SkillSet::generation()
            && m_publicBoardDefinitions == m_room.roomRuntime()->definitions().skillDefinitionVersion();
    };
    // Basic prototype rules cost several skill scans per player. Selected
    // isolated decisions query individual rules on demand.
    probe.section(AiWorldProjectionProbe::Prototypes);
    const QHash<QString, QJsonObject> prototypes = eventOnly || deferPrototypeRules
        ? QHash<QString, QJsonObject>() : prototypeRules();
    probe.section(AiWorldProjectionProbe::Players);
    world.players.reserve(board.players.size());
    for (const PublicPlayer &row : board.players) {
        ServerPlayer *player = row.player;
        if (!player) continue;
        AIPlayerView playerView = row.view;
        if (!prototypes.isEmpty()) playerView.prototypeRules = prototypes.value(player->objectName());
        // Query the equipped armor only. A virtual armor skill needs its own
        // visible projection; do not clone hypothetical equipment for the AI.
        playerView.armorEffectKnown = row.armorBasis && (player == viewer || !hegemony);
        if (playerView.armorEffectKnown)
            playerView.activeArmorName = row.activeArmorName;
        playerView.armorEffectNamesKnown = player == viewer || !hegemony;
        if (playerView.armorEffectNamesKnown)
            playerView.armorEffectNames = row.armorEffectNames;

        // Card limitations are normally notified only to the affected seat.
        // Other seats can confirm exclusions backed by public skill receipts.
        playerView.equipSourceEffectsKnown = player == viewer;
        // Keep the common, unrestricted equipment list implicitly shared.
        if (!playerView.equipSourceEffectsKnown && row.hasEquipExclusions) {
            for (AIEffectiveEquipView &equipment : playerView.effectiveEquips) {
                if (equipment.nullifiedSources.isEmpty()) continue;
                const Card *card = Sanguosha->getCard(equipment.cardId);
                QStringList publicSources;
                if (card && card->isKindOf("Armor")) {
                    for (const QString &name : std::as_const(equipment.nullifiedSources)) {
                        const ServerPlayer *source = m_room.findPlayerByObjectName(name);
                        if (source && hasPublicSourceArmorLimit(*player, *source))
                            publicSources << name;
                    }
                }
                equipment.nullifiedSources = publicSources;
            }
        } else if (playerView.equipSourceEffectsKnown && !row.armorBasis) {
            // A virtual armor can share a name with a physical one. Ask the
            // engine for the union on the beneficiary's own view.
            for (const QString &name : board.alivePlayerOrder) {
                const ServerPlayer *source = m_room.findPlayerByObjectName(name);
                if (!source) continue;
                QStringList effects;
                for (const QString &armor : row.armorEffectNames)
                    if (player->hasArmorEffect(armor, source)) effects << armor;
                playerView.armorEffectsBySource.insert(name, effects);
            }
        }

        const bool seesIdentity = player == viewer || !hegemony
            || row.shownOneGeneral || playerView.dead;
        if (seesIdentity)
            playerView.kingdom = hegemony && player == viewer && !row.shownOneGeneral
                && row.hasActualGeneral1 ? row.hegemonyKingdom : row.kingdom;
        playerView.roleRevealed = row.roleRevealed;
        playerView.roleVisible = m_room.canSeeRole(viewer, player);
        if (playerView.roleVisible)
            playerView.role = row.role;
        if (player == viewer || !hegemony || row.shownGeneral || playerView.dead)
            playerView.generalName = hegemony && player == viewer
                ? row.actualGeneral1Name : row.generalName;
        if (player == viewer || !hegemony || row.shownGeneral2 || playerView.dead)
            playerView.general2Name = hegemony && player == viewer
                ? row.actualGeneral2Name : row.general2Name;

        if (player == viewer) {
            playerView.publicMarks = row.marks;
        } else if (!row.marks.isEmpty()) {
            const bool sameGrants = row.markVisibilityVersion == m_markVisibilityVersion
                && playerView.objectName == player->objectName();
            if (!sameGrants) playerView.publicMarks.clear();
            const auto &check = sameGrants ? row.restrictedMarks : row.marks;
            for (auto mark = check.cbegin(); mark != check.cend(); ++mark)
                if (isMarkVisibleTo(player, mark.key(), viewer))
                    playerView.publicMarks.insert(mark.key(), mark.value());
        }

        // Card zones. Only what this viewer may see crosses, and an open-but-empty zone
        // stays distinguishable from one that is simply not visible. Hand flags are
        // read live: card flags do not bump the room revision.
        playerView.handVisible = player == viewer || viewer->canSeeHandcard(player);
        if (!world.eventPlayerFieldsDeferred) {
            playerView.knownCards = projectKnownHand(player, viewer, playerView.handVisible);
            playerView.piles = projectVisiblePiles(row, viewer);
        }
        if (player == viewer && !eventOnly) {
            playerView.usableHandPileKnown = true;
            QSet<int> seen;
            for (int id : player->getHandPile()) {
                if (seen.contains(id)) continue;
                seen.insert(id);
                const Card *card = Sanguosha->getCard(id);
                if (!card || !cardVisibleTo(m_room, id, viewer)) {
                    playerView.usableHandPileKnown = false;
                    playerView.usableHandPile.clear();
                    break;
                }
                playerView.usableHandPile << makeAICardView(card);
            }
        }

        playerView.marksComplete = player == viewer;
        const bool publicSkills = player != viewer && skillRowsCurrent();
        const auto shared = publicSkills ? m_publicSkills.constFind(player) : m_publicSkills.cend();
        if (shared != m_publicSkills.cend()) {
            playerView.skills = shared.value();
            ++probe.sharedSkillSeats;
        } else {
            for (const PublicSkill &cached : row.skills) {
                if (hegemony && !SkillRuntimeCoordinator::canReceiveSkillInstance(
                        m_room, viewer, player, cached.instance)) {
                    playerView.skillsComplete = false;
                    continue;
                }
                AISkillView skillView = cached.view;
                skillView.hasPrivateState = player == viewer;
                skillView.state = makeAIStateObject(skillView.hasPrivateState
                    ? player->getSkillInstanceState(cached.instance.skillName, cached.instance.instanceID)
                    : player->getSkillInstancePublicState(cached.instance.skillName, cached.instance.instanceID));
                if (skillView.hasPrivateState) {
                    // Play/response availability is decision data; an attached Slash
                    // view-as runs targetFilter on every alive player.
                    const ViewAsSkill *viewAs = eventOnly ? nullptr
                        : Sanguosha->getViewAsSkill(cached.instance.skillName);
                    if (viewAs) {
                        probe.section(AiWorldProjectionProbe::Availability);
                        skillView.viewAsKnown = true;
                        skillView.viewAsV2 = dynamic_cast<const ViewAsSkillV2 *>(viewAs) != nullptr;
                        skillView.enabledAtPlay = viewAs->isEnabledAtPlay(player);
                        static const QStringList responsePatterns{QStringLiteral("slash"),
                            QStringLiteral("jink"), QStringLiteral("peach"), QStringLiteral("analeptic"),
                            QStringLiteral("nullification"), QStringLiteral("peach+analeptic")};
                        for (const QString &pattern : responsePatterns)
                            skillView.enabledAtResponse.insert(pattern, viewAs->isEnabledAtResponse(player, pattern));
                        probe.section(AiWorldProjectionProbe::Players);
                    }
                }
                playerView.skills.append(std::move(skillView));
            }
            // Building another seat's public list only reads native instance state.
            if (publicSkills && skillRowsCurrent()) m_publicSkills.insert(player, playerView.skills);
        }

        if (player == viewer) {
            probe.section(AiWorldProjectionProbe::Availability);
            if (!eventOnly && !deferPrototypeRules)
                projectViewerPrototypeRules(playerView.prototypeRules, m_room, viewer);
            // Own-card rules are decision data; events skip them like prototype rules.
            probe.section(AiWorldProjectionProbe::Players);
            if (!world.eventPlayerFieldsDeferred) {
                for (AICardView &card : playerView.equips)
                    probe.measure(AiWorldProjectionProbe::CardRules, [&] {
                        projectOwnCardState(card, viewer, false, !eventOnly, world.ownerSeatRulesDeferred, deferPlayRules);
                    });
                for (AICardPileView &pile : playerView.piles)
                    for (AICardView &card : pile.cards)
                        probe.measure(AiWorldProjectionProbe::CardRules, [&] {
                            projectOwnCardState(card, viewer, false, !eventOnly, world.ownerSeatRulesDeferred, deferPlayRules);
                        });
            }
            const QHash<QString, int> history = player->getHistory();
            for (auto entry = history.cbegin(); entry != history.cend(); ++entry)
                playerView.usedHistory.insert(entry.key(), player->usedTimes(entry.key()));
            playerView.usedHistoryVisible = true;
            int remaining = AiStateMaxValues;
            const AIStateRefs refs = liveStateRefs(m_room);
            const QVariantMap tags = player->getAllTags();
            for (auto entry = tags.cbegin(); entry != tags.cend(); ++entry) {
                QJsonValue value;
                if (makeAIOwnStateValue(entry.value(), value, remaining, refs))
                    playerView.tags.insert(entry.key(), value);
            }
            for (const QByteArray &name : player->dynamicPropertyNames()) {
                QJsonValue value;
                if (makeAIOwnStateValue(player->property(name.constData()), value, remaining, refs))
                    playerView.properties.insert(QString::fromUtf8(name), value);
            }
            playerView.ownStateVisible = true;
            if (!world.eventPlayerFieldsDeferred) {
                playerView.canSlashWithoutCrossbow = player->canSlashWithoutCrossbow();
                if (!world.defersDiscardRules()) {
                    probe.measure(AiWorldProjectionProbe::DiscardRules, [&] {
                        playerView.canDiscard = projectDiscardRules(m_room, viewer);
                    });
                }
                for (const Card *card : player->getHandcards()) {
                    AICardView view = makeAICardView(card);
                    probe.measure(AiWorldProjectionProbe::CardRules, [&] {
                        projectOwnCardState(view, viewer, false, !eventOnly, world.ownerSeatRulesDeferred, deferPlayRules);
                    });
                    world.handCards.append(std::move(view));
                }
            }
            world.self = std::move(playerView);
        } else {
            world.players.append(std::move(playerView));
        }
    }
    probe.section(AiWorldProjectionProbe::Distances);
    const auto distancePlayers = m_room.getAlivePlayers();
    const auto distanceSkills = !eventOnly && (!compactPolicy || hegemony)
        ? Sanguosha->getDistanceSkills() : QList<const DistanceSkill *>();
    const quint64 distanceRevision = m_room.roomRuntime()->stateRevision();
    const quint64 skillGeneration = SkillSet::generation();
    if (eventOnly) {
        // Events skip the matrix, but the identity game process reads every known
        // rebel's distance to the lord; without it each such event failed its hook.
        world.distanceScope = QStringLiteral("lord");
        if (!world.distancesDeferred) world.distances = lordDistances();
    } else if (compactPolicy && !hegemony) {
        // Outside Hegemony, retain viewer-relative geometry. Keep both directions:
        // distance modifiers can be asymmetric. Other pairs remain explicitly absent.
        world.distanceScope = QStringLiteral("viewer");
        if (!world.distancesDeferred) {
            QMap<QString, int> outgoing;
            for (ServerPlayer *other : distancePlayers) {
                if (other == viewer) continue;
                outgoing.insert(other->objectName(), viewer->distanceTo(other));
                world.distances.insert(other->objectName(),
                    QMap<QString, int>{{viewer->objectName(), other->distanceTo(viewer)}});
            }
            world.distances.insert(viewer->objectName(), outgoing);
        }
    // Hegemony policies also compare two other players. These aggregate values
    // are already broadcast by refreshDistanceCacheIfDirty; no modifier sources
    // or concealed skill identities are included in the full matrix.
    } else if (m_distanceCacheValid && m_distanceRevision == distanceRevision
        && m_distanceSkillGeneration == skillGeneration
        && m_distancePlayers == distancePlayers && m_distanceSkills == distanceSkills) {
        world.distances = m_worldDistances;
    } else {
        foreach (ServerPlayer *from, distancePlayers) {
            QMap<QString, int> row;
            foreach (ServerPlayer *to, distancePlayers) {
                if (from != to)
                    row.insert(to->objectName(), from->distanceTo(to));
            }
            world.distances.insert(from->objectName(), row);
        }
        // A callback that mutates gameplay must never publish a reusable stale table.
        m_distanceCacheValid = distanceRevision == m_room.roomRuntime()->stateRevision()
            && skillGeneration == SkillSet::generation();
        if (m_distanceCacheValid) {
            m_distanceRevision = distanceRevision;
            m_distanceSkillGeneration = skillGeneration;
            m_distancePlayers = distancePlayers;
            m_distanceSkills = distanceSkills;
            m_worldDistances = world.distances;
        }
    }
    probe.section(AiWorldProjectionProbe::History);
    if (!eventOnly) foreach (const int cardId, m_room.getDiscardPile()) {
        if (const Card *card = Sanguosha->getCard(cardId))
            world.discardPile << makeAICardView(card);
    }
    if (!eventOnly) {
        const QString viewerName = viewer->objectName();
        const bool shareEvents = AIWorldView::isLargeIdentityMode(world.modeId);
        if (shareEvents && !m_publicEventsReady) {
            // All responders read this same sequence until recordEvent appends a
            // value. A private recipient still gets their original filtered view.
            m_publicEvents.clear();
            m_viewersWithPrivateEvents.clear();
            for (const AIEventView &event : std::as_const(m_events)) {
                if (event.privateEvent || !event.privateCardIds.isEmpty())
                    m_viewersWithPrivateEvents.insert(event.privateViewer);
                if (event.privateEvent) continue;
                AIEventView visible = event;
                visible.privateCardIds.clear();
                visible.privateViewer.clear();
                m_publicEvents.append(std::move(visible));
            }
            m_publicEventsReady = true;
        }
        if (shareEvents && !m_viewersWithPrivateEvents.contains(viewerName)) {
            world.events = m_publicEvents;
            probe.sharedPublicEvents = true;
        } else {
            for (const AIEventView &event : std::as_const(m_events)) {
                if (event.privateEvent && event.privateViewer != viewerName) continue;
                AIEventView visible = event;
                if (visible.privateViewer != viewerName) visible.privateCardIds.clear();
                visible.privateViewer.clear();
                world.events.append(std::move(visible));
            }
        }
    }
    if (world.enableHegemony)
        world.hegemonyFacts = makeAIHegemonyFacts(m_room, viewer);
    probe.section(AiWorldProjectionProbe::Policy);
    AiLuaRuntime::evaluateModePolicy(m_room.roomRuntime()->lua(), world, compactPolicy,
                                     deferPrototypeRules ? this : nullptr,
                                     world.ownerSeatRulesDeferred ? this : nullptr,
                                     world.defersDiscardRules() || world.distancesDeferred ? this : nullptr);
    probe.report(world, eventOnly);
    return world;
}

AIWorldView AiDecisionCoordinator::buildWorldView(ServerPlayer *viewer, bool compactPolicy,
                                                  bool eventOnly, bool deferPrototypeRules,
                                                  bool deferOwnerSeatRules, bool deferEventPlayerFields,
                                                  bool deferViewerDistances) const
{
    AIWorldView world;
    world.modeId = m_room.getMode();
    world.revision = m_room.roomRuntime()->stateRevision();
    if (!viewer || viewer->getRoom() != &m_room) return world;
    const bool deferSeatStats = world.isLargeIdentityRoom()
        && (eventOnly ? deferEventPlayerFields : deferOwnerSeatRules);
    return projectWorldView(publicBoard(deferSeatStats), viewer, compactPolicy, eventOnly, deferPrototypeRules,
                            deferOwnerSeatRules, deferEventPlayerFields, deferViewerDistances);
}

AIRequest AiDecisionCoordinator::makeRequestHeader(ServerPlayer *player,
                                                   AIRequest::DecisionKind kind,
                                                   CardUseStruct::CardUseReason reason,
                                                   const QString &pattern,
                                                   const QString &prompt,
                                                   Card::HandlingMethod method) const
{
    AIRequest request;
    request.kind = kind;
    request.decisionId = m_room.roomRuntime()->nextDecisionId();
    request.stateRevision = m_room.roomRuntime()->stateRevision();
    request.viewerObjectName = player ? player->objectName() : QString();
    request.reason = reason;
    request.pattern = pattern;
    request.prompt = prompt;
    request.handlingMethod = method;
    return request;
}

AIRequest AiDecisionCoordinator::makeRequest(ServerPlayer *player,
                                             AIRequest::DecisionKind kind,
                                             CardUseStruct::CardUseReason reason,
                                             const QString &pattern,
                                             const QString &prompt,
                                             Card::HandlingMethod method,
                                             bool hybridNeedsWorldView,
                                             const AiSkillActionContext *personaSkillScope,
                                             bool deferViewerDistances) const
{
    AIRequest request = makeRequestHeader(player, kind, reason, pattern, prompt, method);
    AiDecisionPhase requestPhase(request, "make_request");
    // --ai off selects the native fallback. It must not build the quadratic
    // isolated snapshot or allow an isolated Lua handler to override that AI.
    if (!Config.EnableAI && (!player || !m_room.externalAgent(player->objectName())))
        return request;
    // Build the request from a read-only board snapshot; within one revision, evaluate matching distance, attack-range, and target-modifier queries once.
    TargetModMemoScope targetModMemo([this]() { return m_room.roomRuntime()->stateRevision(); }, &m_targetModCarry);
    // Temporary 10P diagnosis: bracket request construction, which AI_PROBE excludes.
    const bool lagProbe = qgetenv("QSAN_10P_LAG_PROBE") == "1";
    QElapsedTimer lagTimer;
    if (lagProbe) {
        lagTimer.start();
        qWarning().noquote() << "[LAG_PROBE] begin request" << request.decisionId
                             << request.viewerObjectName << int(kind);
    }
    // Trigger ordering offers skill names, not card/target actions. Use the
    // existing event snapshot contract: public/private facts and mode policy,
    // without eagerly evaluating every viewer distance or copying card history.
    // Unsupported isolated callbacks still fall back through runAnswer.
    const auto endpoint = player ? m_room.externalAgent(player->objectName()) : nullptr;
    request.personaProjection = endpoint && endpoint->personaEnabled();
    if (request.personaProjection && personaSkillScope) {
        request.hasSkillActionContext = true;
        request.skillActionContext = *personaSkillScope;
    }
    request.hybridActionProjection = endpoint && endpoint->boundedHybrid()
        && (kind == AIRequest::Activate || kind == AIRequest::UseCard);
    const bool hasPlaybook = (hybridNeedsWorldView || request.hybridActionProjection) && endpoint
        && endpoint->hasCharacterPlaybook(player->getGeneralName());
    if (endpoint && !endpoint->requiresWorldView(kind)
        && !(hybridNeedsWorldView && hasPlaybook)) {
        // An explicitly opted-in local adapter needs the decision's authority
        // tickets, not a board observation. Native fallback reads the live Room.
        // Ordinary external and isolated requests retain their complete projection.
        request.worldView.modeId = m_room.getMode();
        request.worldView.revision = request.stateRevision;
        request.worldView.self.objectName = request.viewerObjectName;
        request.worldView.distanceScope = QStringLiteral("none");
        request.worldView.modePolicy.insert(QStringLiteral("projection_scope"),
                                            QStringLiteral("local_decision"));
    } else {
        const bool orderEvent = kind == AIRequest::TriggerOrder && !request.personaProjection;
        const QString mode = m_room.getMode();
        // Trigger order already uses an event snapshot. Serve its seat fields
        // through the event resolver for local high-seat-count decisions too.
        const bool deferOrderFields = orderEvent && !endpoint && !Config.EnableHegemony && !ServerInfo.EnableHegemony
            && AIWorldView::isLargeIdentityMode(mode);
        request.worldView = buildWorldView(player, true, orderEvent,
            deferPrototypeRulesFor(kind, mode) && !endpoint, !endpoint && !Config.EnableHegemony,
            deferOrderFields, !endpoint && deferViewerDistances);
    }
    if (hasPlaybook && (request.hybridActionProjection || kind == AIRequest::Discard))
        projectPriorRescueMaterials(player, request);
    if (lagProbe)
        qWarning().noquote() << "[LAG_PROBE] world request" << request.decisionId
                             << lagTimer.elapsed() << "ms";
    if (player && (kind == AIRequest::Activate || kind == AIRequest::UseCard
                   || kind == AIRequest::RespondCard)) {
        EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
        LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
        foreach (const SkillInstance &instance, player->getSkillInstances()) {
            if (request.hasSkillActionContext
                && (instance.skillName != request.skillActionContext.getActivationSkillName()
                    || instance.instanceID != request.skillActionContext.getActivationInstanceId()))
                continue;
            AiSkillActionContext actionContext;
            if (buildSkillActionContext(player, instance, reason, pattern, actionContext))
                request.skillActions << actionContext;
        }
        // The same native equipment source resolver serves physical and granted
        // equipment buttons. A zero-ID entry carries this receipt, never ownership
        // of an invented SkillInstance.
        QMap<QString, const ViewAsSkill *> equipmentEntries;
        for (const EffectiveEquip &source : player->getEffectiveEquips()) {
            const Card *card = Sanguosha->getCard(source.cardId);
            const auto *equip = card ? qobject_cast<const EquipCard *>(card->getRealCard()) : nullptr;
            const Skill *definition = equip ? Sanguosha->getSkill(equip) : nullptr;
            const ViewAsSkill *entry = definition ? ViewAsSkill::parseViewAsSkill(definition) : nullptr;
            if (entry) equipmentEntries.insert(entry->objectName(), entry);
        }
        QSet<QString> equipmentNames;
        for (const QString &name : player->property("View_As_Equips_List").toString().split('+', Qt::SkipEmptyParts))
            equipmentNames.insert(name);
        for (const ViewAsEquipSkill *provider : player->viewAsEquipCandidates()) {
            if (!provider || !player->hasSkill(provider->objectName())) continue;
            for (const QString &name : provider->viewAsEquip(player).split(',', Qt::SkipEmptyParts))
                equipmentNames.insert(name);
        }
        for (const QString &name : equipmentNames) {
            const ViewAsSkill *entry = Sanguosha->getViewAsSkill(name);
            if (entry) equipmentEntries.insert(entry->objectName(), entry);
            else request.equipmentActionsComplete = false;
        }
        if (request.hasSkillActionContext) equipmentEntries.clear();
        for (const ViewAsSkill *viewAs : equipmentEntries) {
            const auto *skill = dynamic_cast<const ViewAsSkillV2 *>(viewAs);
            if (!skill || !skill->isEquipSkill()) {
                if (viewAs) request.equipmentActionsComplete = false;
                continue;
            }
            ActiveSkillRequest activation;
            activation.reason = reason;
            activation.pattern = pattern;
            activation.initiator = player;
            activation.activationRef = SkillInstanceRef(player->objectName(), SkillInstanceKey(skill->objectName(), 0));
            if (!skill->canActivateRequest(activation)) continue;
            SkillContext source;
            source.owner = source.invoker = source.initiator = player;
            if (!skill->prepareEquipSource(&m_room, source)) {
                request.equipmentActionsComplete = false;
                continue;
            }
            // A virtual equipment source can be represented by both its real
            // positive-ID skill instance and the zero-ID equipment button. A
            // physical source has a different identity and must remain beside
            // a virtual grant of the same equipment/skill name. Compare the
            // receipt/source, never only the display name or instance zero.
            bool duplicateSource = false;
            if (source.physicalEquipSource.isValid()) {
                for (const AiSkillActionContext &existing : request.skillActions) {
                    if (existing.physicalEquipSource.isValid()
                        && existing.physicalEquipSource == source.physicalEquipSource) {
                        duplicateSource = true;
                        break;
                    }
                }
            } else if (source.sourceRef.isValid()) {
                for (const AiSkillActionContext &existing : request.skillActions) {
                    // A positive-ID action names the admitted instance in
                    // activationRef, while its sourceRef may already be
                    // canonicalized to the quota root. Either exact witness
                    // denotes this same virtual equipment source.
                    if (existing.getActivationSkillName() == viewAs->objectName()
                        && ((existing.sourceRef.isValid() && existing.sourceRef == source.sourceRef)
                            || (existing.activationRef.isValid()
                                && existing.activationRef == source.sourceRef))) {
                        duplicateSource = true;
                        break;
                    }
                }
            } else {
                // Property grants intentionally have no source ref. If their
                // attached positive-ID action is present, it is the precise
                // action and the zero-ID probe would be invalid/ambiguous.
                for (const AiSkillActionContext &existing : request.skillActions) {
                    if (existing.getActivationSkillName() == viewAs->objectName()
                        && existing.sourceRef.isValid()) {
                        duplicateSource = true;
                        break;
                    }
                }
            }
            if (duplicateSource) continue;
            AiSkillActionContext action;
            action.activationRef = source.activationRef;
            action.sourceRef = source.sourceRef;
            action.equipmentActivation = true;
            action.physicalEquipSource = source.physicalEquipSource;
            if (!action.isValid()) {
                request.equipmentActionsComplete = false;
                continue;
            }
            activation.activationRef = source.activationRef;
            if (!skill->isUsable(source)) continue;
            action.activationQuotaAvailable = action.sourceQuotaAvailable = true;
            request.skillActions << action;
        }
        int projectionBudget = 16384;
        if (!request.hasSkillActionContext) {
            const AIWorldView &world = request.worldView;
            QHash<int, const AICardView *> heldRules;
            const auto rulesCurrent = [&] {
                return world.revision == m_room.roomRuntime()->stateRevision()
                    && world.ownerRuleSkillGeneration == SkillSet::generation()
                    && world.ownerRuleDefinitionVersion == m_room.roomRuntime()->definitions().skillDefinitionVersion()
                    && world.ownerRuleReason == m_room.getRoomState()->getCurrentCardUseReason()
                    && world.ownerRulePattern == m_room.getRoomState()->getCurrentCardUsePattern();
            };
            if ((kind == AIRequest::Activate || (deferViewerDistances && kind == AIRequest::RespondCard))
                && world.ownerSeatRulesDeferred && rulesCurrent()) {
                heldRules.reserve(world.handCards.size() + world.self.equips.size());
                const auto index = [&](const QList<AICardView> &cards) {
                    for (const auto &card : cards) {
                        if (card.ownerStateKnown && card.ownerRulesKnown && card.ownerSeatRulesDeferred
                            && card.limits.contains(int(method)))
                            heldRules.insert(card.effectiveId, &card);
                    }
                };
                index(world.handCards);
                index(world.self.equips);
                for (const auto &pile : world.self.piles) index(pile.cards);
            }
            const bool measure = lagProbe && kind == AIRequest::Activate;
            QElapsedTimer candidateTimer;
            if (measure) candidateTimer.start();
            int reused = 0;
            const auto append = [&](const Card *card) {
                const AICardView *rules = card ? heldRules.value(card->getEffectiveId()) : nullptr;
                if (rules && (!rulesCurrent() || card->isVirtualCard()
                    || m_room.getCardOwner(card->getEffectiveId()) != player
                    || card->objectName() != rules->objectName || card->getClassName() != rules->className
                    || int(card->getSuit()) != rules->suit || card->getNumber() != rules->number
                    || card->getFlags() != rules->flags || card->getSkillNames() != rules->skillNames))
                    rules = nullptr;
                if (rules) ++reused;
                request.cardCandidates << makeAICardCandidate(m_room, player, card, method,
                                                              kind, pattern, projectionBudget, rules);
            };
            const auto hand = player->getHandcards();
            request.cardCandidates.reserve(hand.size() + world.self.equips.size());
            QJsonObject cardMoves;
            for (const Card *card : hand) {
                append(card);
                if (!endpoint || kind != AIRequest::Activate) continue;
                const Card *real = card->getRealCard();
                const QVariant move = real->property("chosenCardMoveMethod");
                if (!move.isValid()) continue;
                QJsonObject rule{{"destination", move.toInt() == Card::MethodGet ? "actorHand" : "discard"},
                                 {"targetZones", chosenCardMoveZones(m_room.getMode())}};
                if (real->property("discardHandCardPerTarget").toBool()) {
                    QJsonArray payments;
                    for (const Card *held : hand)
                        if (held->getEffectiveId() != card->getEffectiveId() && !player->isJilei(held, true))
                            payments.append(held->getEffectiveId());
                    rule.insert("discardOneHandPerTarget", payments);
                }
                cardMoves.insert(QString::number(card->getEffectiveId()), rule);
            }
            if (!cardMoves.isEmpty()) request.choiceOptions.context.insert("chosenCardMoves", cardMoves);
            if (!request.hybridActionProjection || kind != AIRequest::Activate) {
                foreach (const Card *card, player->getEquips())
                    append(card);
            }
            // A hidden hand-pile card is not offered; conversion coverage records the gap.
            foreach (int id, player->getHandPile()) {
                const Card *card = Sanguosha->getCard(id);
                if (card && cardVisibleTo(m_room, id, player))
                    append(card);
            }
            if (measure)
                qInfo().noquote() << "[AI_PLAY_CANDIDATES]" << request.decisionId
                    << request.cardCandidates.size() << reused << candidateTimer.nsecsElapsed() / 1000;
        }
        // The authorization tickets are handed out last, so every candidate this
        // request offered carries one and nothing outside the list can claim one.
        for (int index = 0; index < request.cardCandidates.size(); ++index)
            request.cardCandidates[index].candidateId = index + 1;
        buildCardConversions(player, request, projectionBudget);
        if (request.hybridActionProjection) {
            for (const auto &candidate : request.cardCandidates)
                if (candidate.available && !candidate.limited && !candidate.completeCoverage)
                    request.stagedActionsComplete = false;
        }
        if (kind == AIRequest::RespondCard && !pattern.isEmpty())
            projectResponseClassOrder(player, request, false);
        // askForUseCard reaches its class scan only for a use pattern that is not an
        // "@" prompt.
        else if (kind == AIRequest::UseCard && method == Card::MethodUse
                 && !pattern.isEmpty() && !pattern.startsWith(QLatin1Char('@')))
            projectResponseClassOrder(player, request, true);
        if (request.personaProjection) {
            const auto addDescription = [&](const QString &name) {
                if (name.isEmpty() || request.cardDescriptions.contains(name)) return;
                const QString key = QLatin1Char(':') + name;
                const QString description = Sanguosha->translate(key);
                if (!description.isEmpty() && description != key)
                    request.cardDescriptions.insert(name, description.left(2048));
            };
            for (const auto &candidate : request.cardCandidates) {
                if (!candidate.available || candidate.limited) continue;
                if (const Card *card = Sanguosha->getCard(candidate.cardId))
                    addDescription(card->objectName());
            }
            for (const auto &conversion : request.cardConversions)
                addDescription(conversion.producedCard.objectName);
            if (kind != AIRequest::RespondCard)
                projectDecisionContext(player, QVariant(), request);
        }
    }
    if (lagProbe)
        qWarning().noquote() << "[LAG_PROBE] end request" << request.decisionId
                             << lagTimer.elapsed() << "ms";
    return request;
}

// Conversions this request authorizes. Only skills the player actually holds are
// asked, only the skill's own createCard() names the produced card, and the cost is
// whatever the skill accepted - never what the AI will later claim it paid.
//
// Fixed costs use bounded ordered prefixes; independent recipes may instead carry
// a parameterized ticket. Variable costs use exact sampled prefixes and leave
// enumeration incomplete. Every declaration and implicit cost comes from the skill.
bool AiDecisionCoordinator::buildCardConversions(ServerPlayer *player,
                                                 AIRequest &request, int &projectionBudget) const
{
    request.cardConversions.clear();
    request.activeSkillCandidates.clear();
    request.conversionsEnumerated = false;
    request.stagedActionsComplete = false;
    request.conversionTargetBudget = 0;
    if (!player) return false;
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    static const bool enableDeferredTargets = !qEnvironmentVariableIsSet("QSAN_AI_LAZY_CONVERSION_TARGETS")
        || qEnvironmentVariableIntValue("QSAN_AI_LAZY_CONVERSION_TARGETS") == 1;
    const bool mayDeferTargets = enableDeferredTargets && !Config.EnableHegemony
        && request.kind == AIRequest::Activate && request.handlingMethod == Card::MethodUse
        && !request.hasSkillActionContext && !m_room.externalAgent(player->objectName())
        && m_room.roomRuntime()->ai().routes().routeFor(request.kind, QStringLiteral("activate")) == AiRouteIsolated;
    int deferredTargets = 0;
    if (mayDeferTargets) {
        request.conversionTargetSkillGeneration = SkillSet::generation();
        request.conversionTargetDefinitionVersion = m_room.roomRuntime()->definitions().skillDefinitionVersion();
    }
    bool enumerated = request.equipmentActionsComplete;
    bool staged = request.personaProjection || !request.hasSkillActionContext;
    int probesLeft = 512;

    // A hand-pile card the viewer cannot see is neither candidate nor material.
    foreach (int id, player->getHandPile())
        if (!cardVisibleTo(m_room, id, player)) enumerated = false;
    QSet<QString> instanceSkills;
    for (const SkillInstance &instance : player->getSkillInstances())
        instanceSkills.insert(instance.skillName);
    for (const EffectiveEquip &source : player->getEffectiveEquips()) {
        const Card *equip = Sanguosha->getCard(source.cardId);
        const auto *realEquip = equip ? qobject_cast<const EquipCard *>(equip->getRealCard()) : nullptr;
        const Skill *equipSkill = realEquip ? Sanguosha->getSkill(realEquip) : nullptr;
        const ViewAsSkill *viewAs = equipSkill ? ViewAsSkill::parseViewAsSkill(equipSkill) : nullptr;
        if (viewAs && !dynamic_cast<const ViewAsSkillV2 *>(viewAs)
            && !instanceSkills.contains(equipSkill->objectName())) enumerated = false;
    }

    // A view-as skill matters only where the engine would offer it here: a V2 skill
    // has an action in this request; a V1 skill is enabled by isEnabledAtPlay for
    // play or isEnabledAtResponse(pattern) for a response, nullification included.
    // Any other reason stays unknown. V1 skills are not ticketed.
    const bool reasonKnown = request.reason == CardUseStruct::CARD_USE_REASON_PLAY
        || request.reason == CardUseStruct::CARD_USE_REASON_RESPONSE
        || request.reason == CardUseStruct::CARD_USE_REASON_RESPONSE_USE;
    for (const SkillInstance &instance : player->getSkillInstances()) {
        if (request.hasSkillActionContext
            && (instance.skillName != request.skillActionContext.getActivationSkillName()
                || instance.instanceID != request.skillActionContext.getActivationInstanceId()))
            continue;
        const ViewAsSkill *skill = Sanguosha->getViewAsSkill(instance.skillName);
        if (!skill) continue;
        const bool v2 = dynamic_cast<const ViewAsSkillV2 *>(skill) != nullptr;
        bool offered = false;
        if (v2) {
            for (const AiSkillActionContext &action : request.skillActions)
                offered = offered || (action.getActivationSkillName() == instance.skillName
                                      && action.getActivationInstanceId() == instance.instanceID);
        } else {
            offered = !player->isSkillInvalid(instance.skillName, instance.instanceID)
                && (!reasonKnown || skill->isAvailable(player, request.reason, request.pattern));
        }
        if (offered && !v2) {
            enumerated = false;
            if (Config.EnableHegemony && reasonKnown)
                qInfo().noquote() << QString("[AI_HEGEMONY_V1_AVAILABLE] decision=%1 player=%2 skill=%3 instance=%4 reason=%5")
                    .arg(request.decisionId).arg(player->objectName()).arg(instance.skillName)
                    .arg(instance.instanceID).arg(int(request.reason));
        }
    }

    QList<int> payable = player->handCards();
    foreach (const Card *equip, player->getEquips())
        if (equip) payable << equip->getEffectiveId();

    for (AiSkillActionContext &action : request.skillActions) {
        if (probesLeft <= 0 || projectionBudget <= 0
            || request.cardConversions.size() + request.activeSkillCandidates.size() >= 64) {
            enumerated = false;
            break;
        }
        const ViewAsSkillV2 *skill = dynamic_cast<const ViewAsSkillV2 *>(
            Sanguosha->getViewAsSkill(action.getActivationSkillName()));
        // A skill this side cannot ask is a skill whose conversions are unknown, not
        // one that has none.
        if (!skill || (!action.equipmentActivation
            && !player->hasSkillInstance(action.getActivationSkillName(), action.getActivationInstanceId()))) {
            enumerated = false;
            continue;
        }
        ActiveSkillRequest base;
        base.reason = request.reason;
        base.pattern = request.pattern;
        base.initiator = player;
        base.activationRef = action.activationRef;
        QList<int> canonicalSelection;
        const bool canonical = request.personaProjection
            && skill->canonicalCardSelection(base, canonicalSelection);
        const int cost = skill->getN();
        if (cost < 0 && !canonical) { enumerated = false; continue; }
        if (!request.personaProjection && (cost > 1 || skill->declaresCardName())) staged = false;
        const bool parameterized = !canonical && cost >= 2 && skill->hasIndependentAIConversion();
        const QList<int> extra = extraConversionMaterialIds(m_room, player, skill, enumerated);
        if (parameterized && !extra.isEmpty()) enumerated = false;
        QList<int> materials = payable;
        for (int id : extra)
            if (!request.hybridActionProjection || !materials.contains(id)) materials << id;
        QList<int> eligible;
        const auto spend = [&] {
            if (probesLeft <= 0 || projectionBudget <= 0) {
                enumerated = false;
                return false;
            }
            --probesLeft;
            --projectionBudget;
            return true;
        };
        const auto roomForTicket = [&] {
            if (request.cardConversions.size() + request.activeSkillCandidates.size() >= 64) {
                enumerated = false;
                return false;
            }
            return true;
        };
        const auto emitOne = [&](const ActiveSkillRequest &built, const QList<int> &selection,
                                 const QString &declaration) {
            if (!skill->cardSelectionFeasible(built)) return;
            const Card *produced = skill->createCard(built);
            if (!produced) { enumerated = false; return; }
            // A skill that produces a bare proxy is a skill action, not a card
            // conversion: it is already carried by the skill action path and its
            // selected cards. Skipping it is classification, not a coverage gap.
            if (produced->objectName().isEmpty()) {
                const auto *bareProxy = dynamic_cast<const ActiveSkillCard *>(produced);
                const bool regularTicket = cost == 1 && selection.size() == 1;
                const bool personaTicket = request.personaProjection && !parameterized
                    && std::all_of(selection.cbegin(), selection.cend(),
                        [&](int id) { return cardVisibleTo(m_room, id, player); });
                if (request.hybridActionProjection && !action.equipmentActivation && bareProxy
                    && (personaTicket || (regularTicket && !request.hasSkillActionContext
                        && cardVisibleTo(m_room, selection.first(), player)))
                    && !skill->declaresCardName() && produced->getSubcards() == selection
                    && bareProxy->getUserString().isEmpty()) {
                    Card *proxy = const_cast<Card *>(produced);
                    proxy->setActivationSkill(action.getActivationSkillName(), action.getActivationInstanceId());
                    proxy->setSourceSkill(action.getSourceSkillName(), action.getSourceInstanceID());
                    if (player->isCardLimited(proxy, proxy->getHandlingMethod())) {
                        proxy->deleteLater();
                        return;
                    }
                    AIActiveSkillCandidateView candidate;
                    candidate.activationRef = action.activationRef;
                    candidate.sourceRef = action.sourceRef;
                    candidate.description = skill->getDescription();
                    candidate.selectedCardIds = selection;
                    bool targetFixed = false;
                    QStringList legalTargets;
                    QMap<QString, int> maxVotes;
                    describeCardTargets(m_room, player, proxy, targetFixed,
                        candidate.feasibleWithNoTarget, candidate.completeCoverage,
                        legalTargets, maxVotes, candidate.targetCombinations, projectionBudget, true);
                    if (!candidate.completeCoverage) staged = false;
                    if (candidate.completeCoverage && (candidate.feasibleWithNoTarget
                        || !candidate.targetCombinations.isEmpty()))
                        request.activeSkillCandidates << candidate;
                    proxy->deleteLater();
                    return;
                }
                // A zero-input proxy describes this offered action's targets.
                // Its native skill owns costs; generic Card::isAvailable,
                // MethodUse limitation and jilei are not action payment gates.
                if (cost == 0 && !skill->declaresCardName() && selection.isEmpty()
                    && produced->getSubcards().isEmpty()
                    && bareProxy) {
                    Card *proxy = const_cast<Card *>(produced);
                    proxy->setActivationSkill(action.activationRef.key.skillName,
                                              action.activationRef.key.instanceID);
                    if (action.sourceRef.isValid())
                        proxy->setSourceSkill(action.sourceRef.key.skillName,
                                              action.sourceRef.key.instanceID);
                    AICardCandidateView candidate;
                    candidate.available = action.activationQuotaAvailable && action.sourceQuotaAvailable;
                    describeCardTargets(m_room, player, proxy, candidate.targetFixed,
                        candidate.feasibleWithNoTarget, candidate.completeCoverage,
                        candidate.legalTargets, candidate.maxVotes,
                        candidate.targetCombinations, projectionBudget, true);
                    for (ServerPlayer *target : m_room.getAlivePlayers()) {
                        if (--projectionBudget < 0) {
                            candidate.completeCoverage = false;
                            candidate.targetCombinations.clear();
                            candidate.targetFilterEmpty.clear();
                            break;
                        }
                        candidate.targetFilterEmpty.insert(target->objectName(),
                            proxy->targetFilter({}, target, player));
                    }
                    action.emptySelectionCard = makeAICardView(proxy);
                    action.emptySelectionCard.legacyStringKey = proxy->toString();
                    action.emptySelectionCandidate = candidate;
                    action.hasEmptySelectionEvaluation = true;
                }
                staged = false;
                const_cast<Card *>(produced)->deleteLater();
                return;
            }
            // Keep UI-selected inputs separate from native fixed material.
            // The ticket still binds the actual produced subcards exactly.
            const QList<int> actualCosts = produced->getSubcards();
            ActiveSkillRequest normalized = built;
            normalized.setCardSelection(produced);
            if (normalized.selectedCardIds != selection) {
                ActiveSkillRequest actual = built;
                actual.selectedCardIds.clear();
                QSet<int> unique;
                bool knownCosts = true;
                for (int id : normalized.selectedCardIds) {
                    const Card *payment = Sanguosha->getCard(id);
                    if (!spend() || unique.contains(id)
                        || !payment || (!payable.contains(id) && !extra.contains(id))
                        || !skill->canSelectCard(actual, payment)) {
                        knownCosts = false;
                        break;
                    }
                    unique.insert(id);
                    actual.selectedCardIds << id;
                }
                if (!knownCosts || !skill->cardSelectionFeasible(actual)) {
                    enumerated = false;
                    const_cast<Card *>(produced)->deleteLater();
                    return;
                }
            }
            if (produced->getTypeId() == Card::TypeSkill || produced->getSubcards() != selection
                || (parameterized && !request.personaProjection))
                staged = false;
            // An "@@skill" prompt asks for that skill's product, which canActivate and
            // createCard have already accepted; it is not a card pattern to match.
            const QString cardPattern = request.pattern.startsWith(QLatin1String("@@"))
                ? QString() : request.pattern;
            AICardCandidateView candidate = checkAICardCandidate(player, produced,
                request.handlingMethod, request.kind, cardPattern);
            if (!candidate.available || candidate.limited) {
                const_cast<Card *>(produced)->deleteLater();
                return;
            }

            AICardConversionView view;
            view.producedCard = makeAICardView(produced);
            const QList<int> ownerHand = player->handCards();
            bool inHand = !produced->isVirtualCard() ? ownerHand.contains(produced->getEffectiveId())
                : !produced->getSubcards().isEmpty();
            if (produced->isVirtualCard())
                for (int id : produced->getSubcards()) if (!ownerHand.contains(id)) inHand = false;
            const AICardAdmissionChecks admission{candidate, request.handlingMethod, request.kind};
            projectOwnCardRules(view.producedCard, player, produced, inHand, &admission);
            view.conversionId = request.cardConversions.size() + 1;
            view.declaredName = declaration;
            view.activationRef = action.activationRef;
            view.sourceRef = action.sourceRef;
            view.equipmentActivation = action.equipmentActivation;
            view.physicalEquipSource = action.physicalEquipSource;
            view.activationQuotaAvailable = action.activationQuotaAvailable;
            view.sourceQuotaAvailable = action.sourceQuotaAvailable;
            view.subcardIds = actualCosts;
            view.activationCardIds = normalized.selectedCardIds;
            view.costCount = parameterized ? cost : 0;
            view.eligibleSubcardIds = eligible;
            // Exact conversions can be reconstructed from their ticket. Keep
            // parameterized, fixed-target and custom skill products eager.
            view.targetsDeferred = mayDeferTargets && !parameterized && produced->isVirtualCard()
                && produced->getTypeId() != Card::TypeSkill && !produced->targetFixed();
            if (view.targetsDeferred) {
                ++deferredTargets;
            } else {
                projectAICardCandidateTargets(candidate, m_room, player, produced, request.kind, projectionBudget);
            }
            view.available = true;
            view.jilei = candidate.jilei;
            // Outside play a candidate's availability is its pattern match.
            view.matchesResponsePattern = request.kind != AIRequest::Activate;
            // Issued costs are already disclosed to this viewer; keep their exact
            // face and sort identity in the shared card DTO, not a second copy.
            view.producedCard.legacyStringKey = produced->toString();
            view.producedCard.locked = player->isLocked(produced);
            view.targetFixed = candidate.targetFixed;
            view.feasibleWithNoTarget = candidate.feasibleWithNoTarget;
            view.completeCoverage = candidate.completeCoverage;
            if (!view.completeCoverage) staged = false;
            view.legalTargets = candidate.legalTargets;
            view.maxVotes = candidate.maxVotes;
            view.extraTargetKnown = candidate.extraTargetKnown;
            view.extraTargetCount = candidate.extraTargetCount;
            view.extraTargetByPlayer = candidate.extraTargetByPlayer;
            view.targetFilterEmpty = candidate.targetFilterEmpty;
            view.targetCombinations = candidate.targetCombinations;
            view.affectedTargetsKnown = candidate.affectedTargetsKnown;
            view.affectedTargets = candidate.affectedTargets;
            // The projection is a value. Nothing native survives this function, so a
            // conversion can never be a handle the AI holds onto.
            const_cast<Card *>(produced)->deleteLater();
            request.cardConversions << view;
        };
        const auto emitSelection = [&](const QList<int> &selection) {
            if (!roomForTicket() || !spend()) return;
            ActiveSkillRequest built = base;
            built.selectedCardIds = selection;
            const QStringList declarations = skill->declaresCardName()
                ? skill->usableNames(built) : QStringList{QString()};
            for (const QString &declaration : declarations) {
                if (!roomForTicket() || !spend()) return;
                built.userString = declaration;
                ActiveSkillRequest checked = built;
                checked.selectedCardIds.clear();
                bool selectable = true;
                for (int id : selection) {
                    if (!spend()) return;
                    const Card *payment = Sanguosha->getCard(id);
                    if (!payment || !skill->canSelectCard(checked, payment)) {
                        selectable = false;
                        break;
                    }
                    checked.selectedCardIds << id;
                }
                if (selectable) emitOne(built, selection, declaration);
            }
        };
        if (canonical) {
            QSet<int> seen;
            bool visible = true;
            for (int id : canonicalSelection) {
                if (seen.contains(id) || !materials.contains(id) || !cardVisibleTo(m_room, id, player)) {
                    visible = false;
                    break;
                }
                seen.insert(id);
            }
            if (visible) emitSelection(canonicalSelection);
            else enumerated = false;
        } else if (parameterized) {
            // Keep the existing cost-independent recipe contract. Every material
            // is independently admitted; one representative describes its face.
            for (int id : payable) {
                if (!spend()) break;
                const Card *payment = Sanguosha->getCard(id);
                if (payment && skill->canSelectCard(base, payment)) eligible << id;
            }
            if (eligible.size() >= cost) emitSelection(eligible.mid(0, cost));
        } else if (cost > 0) {
            // Fixed costs use bounded ordered prefixes. Emit as we go, so budget
            // exhaustion preserves earlier exact tickets instead of losing them.
            if (skill->cardSelectionFeasible(base)) emitSelection({});
            std::function<void(ActiveSkillRequest &)> visit;
            visit = [&](ActiveSkillRequest &selected) {
                if (!roomForTicket() || probesLeft <= 0 || projectionBudget <= 0) {
                    enumerated = false;
                    return;
                }
                if (selected.selectedCardIds.size() == cost) {
                    emitSelection(selected.selectedCardIds);
                    return;
                }
                if (!selected.selectedCardIds.isEmpty()) emitSelection(selected.selectedCardIds);
                for (int id : materials) {
                    if (selected.selectedCardIds.contains(id)) continue;
                    if (!spend()) return;
                    const Card *payment = Sanguosha->getCard(id);
                    // Declaration-specific material predicates are checked only
                    // after the exact declared name is known in emitSelection.
                    if (!payment || (!skill->declaresCardName()
                        && !skill->canSelectCard(selected, payment))) continue;
                    selected.selectedCardIds << id;
                    visit(selected);
                    selected.selectedCardIds.removeLast();
                    if (probesLeft <= 0 || projectionBudget <= 0 || !roomForTicket()) return;
                }
            };
            ActiveSkillRequest selected = base;
            visit(selected);
        } else {
            emitSelection({});
            // getN()==0 also represents variable-material skills. Sample every
            // singleton and a growing legal prefix, not variable-size subsets.
            // These are exact native products; sampling never claims enumeration.
            ActiveSkillRequest growing = base;
            bool variableMaterials = false;
            for (int id : materials) {
                if (!roomForTicket() || !spend()) break;
                const Card *payment = Sanguosha->getCard(id);
                if (!payment) continue;
                if (skill->declaresCardName() || skill->canSelectCard(base, payment)) {
                    variableMaterials = true;
                    emitSelection(QList<int>{id});
                }
                if (!spend()) break;
                if (skill->declaresCardName() || skill->canSelectCard(growing, payment)) {
                    growing.selectedCardIds << id;
                    if (growing.selectedCardIds.size() > 1) emitSelection(growing.selectedCardIds);
                }
            }
            if (variableMaterials) enumerated = false;
        }
    }
    request.conversionsEnumerated = enumerated;
    request.stagedActionsComplete = enumerated && staged;
    if (deferredTargets > 0) {
        request.conversionTargetBudget = qMax(0, projectionBudget);
        if (qgetenv("QSAN_10P_LAG_PROBE") == "1")
            qWarning().noquote() << "[AI_CONVERSION_TARGETS_DEFERRED]" << request.decisionId << deferredTargets;
    }
    return enumerated;
}

bool AiDecisionCoordinator::buildSkillActionContext(
    ServerPlayer *player, const SkillInstance &instance,
    CardUseStruct::CardUseReason reason, const QString &pattern,
    AiSkillActionContext &actionContext) const
{
    if (!player || !player->hasSkillInstance(instance.skillName, instance.instanceID)) return false;
    const ViewAsSkillV2 *skill = dynamic_cast<const ViewAsSkillV2 *>(
        Sanguosha->getViewAsSkill(instance.skillName));
    if (!skill) return false;

    ActiveSkillRequest request;
    request.reason = reason;
    request.pattern = pattern;
    request.initiator = player;
    request.activationRef = SkillInstanceRef(player->objectName(), instance.key());
    if (!skill->canActivateRequest(request)) return false;

    SkillContext context;
    context.initiator = player;
    context.invoker = player;
    context.owner = player;
    context.activationRef = request.activationRef;
    context.sourceRef = m_skillRuntime.resolveSkillInstanceRootRef(request.activationRef);
    if (!context.sourceRef.isValid()) return false;
    context.instanceID = instance.instanceID;
    bool amountOk = false;
    context.amount = m_skillRuntime.getSkillInstanceAmount(skill->getAmountRef(context),
                                                           &amountOk);
    if (!amountOk) context.amount = skill->getBaseAmount();
    const bool quotaAvailable = skill->isUsable(context);
    if (!quotaAvailable) return false;

    actionContext.activationRef = request.activationRef;
    actionContext.sourceRef = context.sourceRef;
    actionContext.activationQuotaAvailable = quotaAvailable;
    actionContext.sourceQuotaAvailable = quotaAvailable;
    return true;
}

bool AiDecisionCoordinator::buildSkillActionRequest(
    ServerPlayer *player, const SkillInstance &instance,
    CardUseStruct::CardUseReason reason, const QString &pattern,
    const QString &prompt, Card::HandlingMethod method, AIRequest &aiRequest, bool project) const
{
    AiSkillActionContext actionContext;
    if (!buildSkillActionContext(player, instance, reason, pattern, actionContext))
        return false;
    aiRequest = project
        ? makeRequest(player, AIRequest::UseCard, reason, pattern, prompt, method, false, &actionContext)
        : makeRequestHeader(player, AIRequest::UseCard, reason, pattern, prompt, method);
    aiRequest.hasSkillActionContext = true;
    aiRequest.skillActionContext = actionContext;
    if (aiRequest.hybridActionProjection && !aiRequest.personaProjection) {
        aiRequest.activeSkillCandidates.clear();
        aiRequest.stagedActionsComplete = false;
    }
    return true;
}

Card *AiDecisionCoordinator::buildSpecCard(ServerPlayer *player, const AIRequest &request,
                                           const AICardSpec &spec, bool attachSkillIdentity) const
{
    // Authorization comes from one place: a conversion ticket this very request issued.
    //
    // It used to come from the spec itself, and three forgeries went through. Any
    // globally registered view-as skill name passed, whether or not the player held it;
    // any engine card name was cloned, whatever the named skill actually produces; and
    // the skill was addressed by bare name, so neither the instance nor its quota was
    // ever checked. A name is a request. It is not a permission.
    if (!player || !spec.isValid()) return nullptr;
    const AICardConversionView *authorized = nullptr;
    foreach (const AICardConversionView &conversion, request.cardConversions) {
        if (conversion.conversionId == spec.conversionId) {
            authorized = &conversion;
            break;
        }
    }
    if (!authorized || !authorized->available || !authorized->activationQuotaAvailable
        || !authorized->sourceQuotaAvailable) return nullptr;

    // Everything the author wrote is compared against the authority's own record. A
    // disagreement is a forged name, suit, number, skill or cost - never something to
    // reconcile in the author's favour. An unset suit or number means "as issued".
    const AICardView &issuedCard = authorized->producedCard;
    if (spec.name != issuedCard.objectName) return nullptr;
    if (spec.suit != int(Card::SuitToBeDecided) && spec.suit != issuedCard.suit)
        return nullptr;
    if (spec.number != 0 && spec.number != issuedCard.number) return nullptr;
    if (!spec.skillName.isEmpty()
        && spec.skillName != authorized->activationRef.key.skillName)
        return nullptr;
    if (authorized->costCount == 0) {
        if (spec.subcardIds != authorized->subcardIds) return nullptr;
    } else {
        if (spec.subcardIds.size() != authorized->costCount) return nullptr;
        QSet<int> unique;
        foreach (int id, spec.subcardIds) {
            if (unique.contains(id) || !authorized->eligibleSubcardIds.contains(id)
                || !player->handCards().contains(id)) return nullptr;
            unique.insert(id);
        }
    }

    // The ticket was issued when the request was built; the answer arrives after the AI
    // has had its turn to think, so the instance and its quota are checked again here.
    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    const ViewAsSkillV2 *skill = dynamic_cast<const ViewAsSkillV2 *>(
        Sanguosha->getViewAsSkill(authorized->activationRef.key.skillName));
    if (!skill) return nullptr;
    if (!authorized->equipmentActivation
        && !player->hasSkillInstance(authorized->activationRef.key.skillName,
                                      authorized->activationRef.key.instanceID))
        return nullptr;
    ActiveSkillRequest activation;
    activation.reason = request.reason;
    activation.pattern = request.pattern;
    activation.initiator = player;
    activation.activationRef = authorized->activationRef;
    activation.userString = authorized->declaredName;
    if (!skill->canActivateRequest(activation)) return nullptr;
    if (authorized->costCount > 0 && !skill->hasIndependentAIConversion()) return nullptr;
    // A reply binds produced material; only the ticket/native skill supplies
    // reconstruction inputs. Parameterized recipes still select their hand costs.
    const QList<int> selection = authorized->costCount > 0 ? spec.subcardIds : authorized->activationCardIds;
    foreach (int id, selection) {
        const Card *payment = Sanguosha->getCard(id);
        if (!payment || !skill->canSelectCard(activation, payment)) return nullptr;
        activation.selectedCardIds << id;
    }
    if (!skill->cardSelectionFeasible(activation)) return nullptr;
    if (!authorized->declaredName.isEmpty()
        && !skill->canDeclare(activation, authorized->declaredName)) return nullptr;

    SkillContext context;
    context.initiator = player;
    context.invoker = player;
    context.owner = player;
    context.activationRef = authorized->activationRef;
    if (authorized->equipmentActivation) {
        if (!skill->isEquipSkill() || !skill->prepareEquipSource(&m_room, context)
            || context.activationRef != authorized->activationRef
            || context.sourceRef != authorized->sourceRef
            || context.physicalEquipSource != authorized->physicalEquipSource)
            return nullptr;
    } else {
        context.sourceRef = m_skillRuntime.resolveSkillInstanceRootRef(authorized->activationRef);
        // A borrowed entry must still resolve to the root that pays its quota.
        if (!context.sourceRef.isValid() || context.sourceRef != authorized->sourceRef)
            return nullptr;
    }
    context.instanceID = authorized->activationRef.key.instanceID;
    bool amountOk = false;
    context.amount = m_skillRuntime.getSkillInstanceAmount(skill->getAmountRef(context),
                                                           &amountOk);
    if (!amountOk) context.amount = skill->getBaseAmount();
    // Quota is spent against the source, so an exhausted root refuses every borrowed
    // entry sharing it, not only the entry that spent it.
    if (!skill->isUsable(context)) return nullptr;

    // The authority builds the card, from the skill, again. The spec was only ever used
    // to pick which authorized conversion the AI meant.
    const Card *produced = skill->createCard(activation);
    if (!produced) return nullptr;
    if (produced->getSubcards() != spec.subcardIds
        || produced->isVirtualCard() != issuedCard.virtualCard
        || (!issuedCard.virtualCard && produced->getEffectiveId() != issuedCard.effectiveId)
        || produced->objectName() != issuedCard.objectName
        || int(produced->getSuit()) != issuedCard.suit
        || produced->getNumber() != issuedCard.number) {
        const_cast<Card *>(produced)->deleteLater();
        return nullptr;
    }
    Card *card = const_cast<Card *>(produced);
    // Identity is common to play and response. A serialized skill name never
    // chooses the instance or the borrowed root that pays its quota.
    if (attachSkillIdentity) {
        card->setActivationSkill(authorized->activationRef.key.skillName,
                                 authorized->activationRef.key.instanceID);
        card->setSourceSkill(authorized->sourceRef.key.skillName,
                             authorized->sourceRef.key.instanceID);
    }
    return card;
}

bool AiDecisionCoordinator::projectConversionTargets(const AIRequest &request, int conversionId,
                                                      AICardCandidateView &targets, int &projectionBudget) const
{
    const auto current = [&]() {
        return m_room.roomRuntime()->stateRevision() == request.stateRevision
            && SkillSet::generation() == request.conversionTargetSkillGeneration
            && m_room.roomRuntime()->definitions().skillDefinitionVersion() == request.conversionTargetDefinitionVersion;
    };
    if (request.kind != AIRequest::Activate || projectionBudget <= 0 || !current()) return false;
    const auto issued = std::find_if(request.cardConversions.cbegin(), request.cardConversions.cend(),
        [conversionId](const AICardConversionView &view) { return view.conversionId == conversionId; });
    if (issued == request.cardConversions.cend() || !issued->targetsDeferred) return false;
    ServerPlayer *viewer = m_room.findPlayerByObjectName(request.viewerObjectName);
    if (!viewer || !viewer->isAlive() || request.worldView.self.objectName != request.viewerObjectName)
        return false;

    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding nativeBinding(m_room.roomRuntime()->lua(), false);
    RoomState *roomState = m_room.getRoomState();
    const auto reason = roomState->getCurrentCardUseReason();
    const auto pattern = roomState->getCurrentCardUsePattern();
    const auto restoreContext = qScopeGuard([&] {
        roomState->setCurrentCardUseReason(reason);
        roomState->setCurrentCardUsePattern(pattern);
    });
    roomState->setCurrentCardUseReason(request.reason);
    roomState->setCurrentCardUsePattern(request.pattern);
    TargetModMemoScope memo([this]() { return m_room.roomRuntime()->stateRevision(); }, &m_targetModCarry);

    AICardSpec spec;
    spec.conversionId = conversionId;
    spec.name = issued->producedCard.objectName;
    spec.subcardIds = issued->subcardIds;
    // Project the skill's product as issued. Only a submitted use gets the
    // additional native activation/source annotations.
    Card *card = buildSpecCard(viewer, request, spec, false);
    if (!card) return false;
    const auto retire = qScopeGuard([card] { card->deleteLater(); });
    if (!current() || card->getClassName() != issued->producedCard.className
        || card->targetFixed() != issued->targetFixed || card->getFlags() != issued->producedCard.flags
        || card->toString() != issued->producedCard.legacyStringKey)
        return false;
    projectAICardCandidateTargets(targets, m_room, viewer, card, request.kind, projectionBudget);
    return current();
}

// Physical cards a play-phase legacy answer may name. A concrete card must be in the
// player's hand or hand pile; a converted card's materials may also be the player's own
// equipment or pile cards. SkillCards keep their own activation/payment validation.
static bool legacyPlayCardHeld(const Room &room, const ServerPlayer *player, const Card *card)
{
    if (!card || card->getTypeId() == Card::TypeSkill) return true;
    const QList<int> handPile = player->getHandPile();
    const auto held = [&](int id, bool material) {
        if (handPile.contains(id)) return true;
        if (room.getCardOwner(id) != player) return false;
        const Player::Place place = room.getCardPlace(id);
        return place == Player::PlaceHand
            || (material && (place == Player::PlaceEquip || place == Player::PlaceSpecial));
    };
    if (!card->isVirtualCard()) return held(card->getEffectiveId(), false);
    foreach (int id, card->getSubcards()) {
        if (!held(id, true)) return false;
    }
    return true;
}

bool AiDecisionCoordinator::applyResult(ServerPlayer *player, const AIRequest &request,
                                        const AIResult &result,
                                        CardUseStruct &cardUse, bool externalProxy) const
{
    if (!player || !result.handled || !result.errorCode.isEmpty()
        || result.decisionId != request.decisionId
        || result.stateRevision != request.stateRevision)
        return false;
    if (request.stateRevision != m_room.roomRuntime()->stateRevision()) return false;

    CardUseStruct candidate = cardUse;
    candidate.from = player;
    candidate.card = nullptr;
    candidate.to.clear();
    const auto commitCandidate = [&]() {
        cardUse = candidate;
        m_room.roomRuntime()->ai().commitOriginalSDChoices(request, result, candidate);
        if (Config.EnableHegemony && candidate.card) {
            QJsonArray costs;
            const QList<int> material = candidate.card->isVirtualCard() ? candidate.card->getSubcards()
                : QList<int>{candidate.card->getEffectiveId()};
            for (int id : material) if (id >= 0) costs.append(id);
            QStringList targets;
            for (const ServerPlayer *target : candidate.to) targets << target->objectName();
            const auto *skillCard = dynamic_cast<const SkillCard *>(candidate.card->getRealCard());
            QString declaration = skillCard ? skillCard->getUserString() : QString();
            if (result.action.hasCardSpec) {
                for (const AICardConversionView &conversion : request.cardConversions)
                    if (conversion.conversionId == result.action.cardSpec.conversionId)
                        declaration = conversion.declaredName;
            }
            const QJsonObject audit{{"decision", double(request.decisionId)},
                {"revision", double(request.stateRevision)}, {"player", player->objectName()},
                {"card", publicDecisionCard(candidate.card)}, {"materials", costs},
                {"targets", QJsonArray::fromStringList(targets)},
                {"declaration", declaration},
                {"activation_skill", candidate.activationRef.key.skillName},
                {"activation_instance", candidate.activationRef.key.instanceID},
                {"source_skill", candidate.sourceRef.key.skillName},
                {"source_instance", candidate.sourceRef.key.instanceID}};
            qInfo().noquote() << "[AI_HEGEMONY_ACCEPTED_CARD]"
                << QJsonDocument(audit).toJson(QJsonDocument::Compact);
        }
        return true;
    };
    // Every target below was chosen by an AI, so Room::useCard must re-run the ordered
    // targetFilter/targetsFeasible/prohibit contract on it. CardUseStruct::parse sets
    // this for the legacy string answer; the value-typed card_id answer had no such
    // path, so an out-of-range or prohibited target reached gameplay unchecked.
    candidate.m_validateTargets = true;
    if (result.kind == AIResult::Pass) {
        return commitCandidate();
    }

    QSet<QString> targetNames;
    foreach (const QString &targetName, result.action.selectedTargetNames) {
        if (targetNames.contains(targetName)) return false;
        ServerPlayer *target = m_room.findPlayerByObjectName(targetName);
        if (!target) return false;
        targetNames.insert(targetName);
        candidate.to << target;
    }

    if (result.action.useCardId >= 0) {
        // Playing one concrete card: the player must actually hold it, and the card
        // itself comes from the Engine, not from anything the AI built.
        const int useCardId = result.action.useCardId;
        bool owned = player->handCards().contains(useCardId)
            || player->getHandPile().contains(useCardId);
        // Play may directly use only hand/hand-pile cards. An equipped card stays
        // a response candidate or conversion material, not a playable physical ID.
        if (!owned && request.kind != AIRequest::Activate) {
            foreach (const Card *equip, player->getEquips()) {
                if (equip && equip->getEffectiveId() == useCardId) {
                    owned = true;
                    break;
                }
            }
        }
        const Card *played = owned ? Sanguosha->getCard(useCardId) : nullptr;
        if (!played) return false;
        // Owning the card is not the same as having been offered it for this question.
        // A request that never listed this card as a candidate never authorized it, so
        // a candidate list that does carry one must be matched against.
        if (!request.cardCandidates.isEmpty()) {
            bool offered = false;
            foreach (const AICardCandidateView &offeredCandidate, request.cardCandidates) {
                if (offeredCandidate.cardId != useCardId)
                    continue;
                // A ticket naming a different candidate is not this candidate's ticket.
                if (result.action.candidateId >= 0
                    && result.action.candidateId != offeredCandidate.candidateId)
                    continue;
                offered = true;
                break;
            }
            if (!offered) return false;
        }
        candidate.card = played;
        return commitCandidate();
    }
    if (result.action.hasCardSpec) {
        Card *built = buildSpecCard(player, request, result.action.cardSpec);
        if (!built) return false;
        // The instance identity comes from the authorized conversion, never from the
        // spec: that is what makes two instances of one skill name distinguishable and
        // what keeps a borrowed entry pointing at the root that pays for it.
        const AICardConversionView *authorized = nullptr;
        foreach (const AICardConversionView &conversion, request.cardConversions) {
            if (conversion.conversionId == result.action.cardSpec.conversionId) {
                authorized = &conversion;
                break;
            }
        }
        if (!authorized) {
            built->deleteLater();
            return false;
        }
        candidate.hasSkillActivationRequest = true;
        candidate.activationRef = authorized->activationRef;
        candidate.sourceRef = authorized->sourceRef;
        candidate.physicalEquipSource = authorized->physicalEquipSource;
        candidate.setOwnedCard(built);
        return commitCandidate();
    }
    if (!result.action.legacyCardString.isEmpty()) {
        candidate.parse(result.action.legacyCardString, &m_room);
        if (!candidate.card) return false;
        // A play-phase card string names physical cards by ID; check them against the
        // room's card mapping, not the hand list alone. In 07p (seed 20261150) sgs3's
        // hand list still named GudingBlade 296 while the room mapped it to an equip
        // area, so each "use" re-equipped it and the play loop asked again forever.
        if (request.kind == AIRequest::Activate
            && !legacyPlayCardHeld(m_room, player, candidate.card))
            return false;
        if (!result.action.selectedTargetNames.isEmpty()) {
            candidate.to.clear();
            foreach (const QString &targetName, result.action.selectedTargetNames)
                candidate.to << m_room.findPlayerByObjectName(targetName);
        }
        if (request.hasSkillActionContext) {
            const AiSkillActionContext &context = request.skillActionContext;
            const QString skillName = candidate.card->getSkillName();
            if (skillName != context.getActivationSkillName()
                && skillName != context.getSourceSkillName()) {
                // SkillCard::toString loses the skill name of the shared V2 proxy.
                // Only restore it for the exact @@skill request issued by the room.
                // The normal use path still rebuilds and validates the selection.
                const auto &reply = result.action.skillActionContext;
                const auto *state = m_room.getRoomState();
                if (externalProxy || request.kind != AIRequest::UseCard || result.kind != AIResult::UseCard
                    || request.reason != CardUseStruct::CARD_USE_REASON_RESPONSE_USE
                    || request.pattern != QStringLiteral("@@") + context.getActivationSkillName()
                    || state->getCurrentCardUseReason() != request.reason
                    || state->getCurrentCardUsePattern() != request.pattern
                    || typeid(*candidate.card) != typeid(ActiveSkillCard)
                    || skillName != QLatin1String("activeskill")
                    || !result.action.hasSkillActionContext || reply.activationRef != context.activationRef
                    || reply.sourceRef != context.sourceRef || !context.isValid() || context.equipmentActivation
                    || context.getActivationOwner() != player->objectName()
                    || !player->hasSkillInstance(context.getActivationSkillName(), context.getActivationInstanceId())
                    || m_skillRuntime.resolveSkillInstanceRootRef(context.activationRef) != context.sourceRef
                    || !dynamic_cast<const ViewAsSkillV2 *>(Sanguosha->getViewAsSkill(context.getActivationSkillName())))
                    return false;
                const_cast<Card *>(candidate.card)->setSkillName(context.getActivationSkillName());
            }
            candidate.hasSkillActivationRequest = true;
            candidate.activationRef = context.activationRef;
            candidate.sourceRef = context.sourceRef;
            Card *mutableCard = const_cast<Card *>(candidate.card);
            mutableCard->setActivationSkill(context.getActivationSkillName(),
                context.getActivationInstanceId());
            mutableCard->setSourceSkill(context.getSourceSkillName(),
                context.getSourceInstanceID());
        }
        return commitCandidate();
    }

    if (!result.action.hasSkillActionContext)
        return false;
    if (externalProxy) {
        if (!ExternalAgentEndpoint::validateShape(request, result)) return false;
        EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
        LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
        const auto &context = result.action.skillActionContext;
        const auto *skill = dynamic_cast<const ViewAsSkillV2 *>(Sanguosha->getViewAsSkill(
            context.getActivationSkillName()));
        if (!skill || m_skillRuntime.resolveSkillInstanceRootRef(context.activationRef) != context.sourceRef)
            return false;
        ActiveSkillRequest activation;
        activation.reason = request.reason;
        activation.pattern = request.pattern;
        activation.initiator = player;
        activation.activationRef = context.activationRef;
        activation.selectedCardIds = result.action.selectedCardIds;
        activation.selectedTargetNames = result.action.selectedTargetNames;
        const Card *built = m_room.resolveActiveSkillRequest(player, skill, activation);
        if (!built) return false;
        const auto *proxy = dynamic_cast<const ActiveSkillCard *>(built);
        if (!proxy || !proxy->objectName().isEmpty() || !proxy->getUserString().isEmpty()
            || proxy->getSubcards() != activation.selectedCardIds
            || player->isCardLimited(proxy, proxy->getHandlingMethod())
            || m_room.roomRuntime()->stateRevision() != request.stateRevision) {
            const_cast<Card *>(built)->deleteLater();
            return false;
        }
        candidate.hasSkillActivationRequest = true;
        candidate.activationRef = context.activationRef;
        candidate.sourceRef = context.sourceRef;
        candidate.setOwnedCard(const_cast<Card *>(built));
        return commitCandidate();
    }
    if (result.action.skillActionContext.equipmentActivation) {
        // The reply selects an offered equipment button. Only the request holds
        // its native receipt; the reply cannot supply a new equipment/source ID.
        SkillInstanceRef claimed = result.action.skillActionContext.activationRef;
        if (claimed.ownerObjectName.isEmpty()) claimed.ownerObjectName = player->objectName();
        const AiSkillActionContext *offered = nullptr;
        for (const AiSkillActionContext &action : request.skillActions)
            if (action.equipmentActivation && action.activationRef == claimed) { offered = &action; break; }
        if (!offered || !offered->isValid()) return false;
        const auto *skill = dynamic_cast<const ViewAsSkillV2 *>(Sanguosha->getViewAsSkill(claimed.key.skillName));
        SkillContext source;
        source.owner = source.invoker = source.initiator = player;
        if (!skill || !skill->isEquipSkill() || !skill->prepareEquipSource(&m_room, source)
            || source.activationRef != offered->activationRef || source.sourceRef != offered->sourceRef
            || source.physicalEquipSource != offered->physicalEquipSource || !skill->isUsable(source))
            return false;
        ActiveSkillRequest activation;
        activation.reason = request.reason;
        activation.pattern = request.pattern;
        activation.initiator = player;
        activation.activationRef = offered->activationRef;
        activation.selectedCardIds = result.action.selectedCardIds;
        activation.selectedTargetNames = result.action.selectedTargetNames;
        activation.userString = result.action.userString;
        const Card *built = m_room.resolveActiveSkillRequest(player, skill, activation);
        if (!built) return false;
        candidate.hasSkillActivationRequest = true;
        candidate.activationRef = offered->activationRef;
        candidate.sourceRef = offered->sourceRef;
        candidate.physicalEquipSource = offered->physicalEquipSource;
        candidate.setOwnedCard(const_cast<Card *>(built));
        return commitCandidate();
    }
    AIRequest playRequest;
    if (!request.hasSkillActionContext) {
        // Activate requests during play do not carry skill context. For a V2 active skill, the AI result identifies the instance,
        // so rebuild and revalidate its ownership, canActivate, and usage count before creating the proxy.
        SkillInstanceRef claimed = result.action.skillActionContext.activationRef;
        if (claimed.ownerObjectName.isEmpty())
            claimed.ownerObjectName = player->objectName();
        if (claimed.ownerObjectName != player->objectName())
            return false;
        if (request.kind != AIRequest::Activate) {
            bool offered = false;
            foreach (const AiSkillActionContext &candidate, request.skillActions) {
                if (candidate.activationRef == claimed) {
                    offered = true;
                    break;
                }
            }
            if (!offered)
                return false;
        }
        const SkillInstance *instance = player->findSkillInstance(claimed.key.skillName,
                                                                  claimed.key.instanceID);
        if (!instance
            || !buildSkillActionRequest(player, *instance, request.reason, request.pattern,
                                        request.prompt, request.handlingMethod, playRequest, false)
            || playRequest.skillActionContext.activationRef != claimed)
            return false;
    } else if (result.action.skillActionContext.activationRef != request.skillActionContext.activationRef
        || result.action.skillActionContext.sourceRef != request.skillActionContext.sourceRef) {
        return false;
    }
    const AiSkillActionContext &context = request.hasSkillActionContext
        ? request.skillActionContext : playRequest.skillActionContext;
    const ViewAsSkillV2 *skill = dynamic_cast<const ViewAsSkillV2 *>(
        Sanguosha->getViewAsSkill(context.getActivationSkillName()));
    if (!skill) return false;
    QSet<int> selectedCards;
    foreach (int cardId, result.action.selectedCardIds) {
        if (selectedCards.contains(cardId)) return false;
        selectedCards.insert(cardId);
    }
    candidate.hasSkillActivationRequest = true;
    candidate.activationRef = context.activationRef;
    candidate.sourceRef = context.sourceRef;
    ActiveSkillCard *proxy = new ActiveSkillCard;
    proxy->setActiveSkill(skill);
    proxy->setSkillName(skill->objectName());
    proxy->setActivationSkill(context.getActivationSkillName(), context.getActivationInstanceId());
    proxy->setSourceSkill(context.getSourceSkillName(), context.getSourceInstanceID());
    proxy->addSubcards(result.action.selectedCardIds);
    proxy->setUserString(result.action.userString);
    candidate.setOwnedCard(proxy);
    return commitCandidate();
}

static AIChoiceCardEvaluation projectChoiceCard(Room &room, ServerPlayer *player, const Card *card,
                                                bool printed, int &projectionBudget)
{
    AIChoiceCardEvaluation evaluation;
    evaluation.card = makeAICardView(card);
    if (printed) projectOwnCardRules(evaluation.card, player, card, true);
    else projectOwnCardState(evaluation.card, player, true);
    evaluation.candidate = makeAICardCandidate(room, player, card, Card::MethodUse,
                                               AIRequest::Activate, QString(), projectionBudget);
    return evaluation;
}

bool AiDecisionCoordinator::defersChoiceCardEvaluations(const AIRequest &request)
{
    return request.kind == AIRequest::AmazingGrace && request.worldView.ownerSeatRulesDeferred
        && !request.choiceOptions.cards.isEmpty();
}

bool AiDecisionCoordinator::resolveChoiceCardEvaluation(const AIRequest &request, const QString &key,
                                                         bool printed, AIChoiceCardEvaluation &evaluation,
                                                         int &projectionBudget) const
{
    const AIWorldView &world = request.worldView;
    const auto current = [&] {
        return request.stateRevision == m_room.roomRuntime()->stateRevision()
            && world.ownerRuleSkillGeneration == SkillSet::generation()
            && world.ownerRuleDefinitionVersion == m_room.roomRuntime()->definitions().skillDefinitionVersion();
    };
    if (!defersChoiceCardEvaluations(request) || !current()) return false;
    const auto &offered = request.choiceOptions.cards;
    const auto issued = std::find_if(offered.cbegin(), offered.cend(), [&](const AICardView &row) {
        return printed ? row.objectName == key : QString::number(row.effectiveId) == key;
    });
    if (issued == offered.cend()) return false;

    EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    ServerPlayer *viewer = m_room.findPlayerByObjectName(request.viewerObjectName);
    const Card *card = Sanguosha->getCard(issued->cardId);
    if (!viewer || !card || card->getEffectiveId() != issued->effectiveId
        || card->objectName() != issued->objectName || card->getClassName() != issued->className
        || int(card->getSuit()) != issued->suit || card->getNumber() != issued->number
        || card->getFlags() != issued->flags)
        return false;
    RoomState *state = m_room.getRoomState();
    const auto reason = state->getCurrentCardUseReason();
    const auto pattern = state->getCurrentCardUsePattern();
    const auto restore = qScopeGuard([&] {
        state->setCurrentCardUseReason(reason);
        state->setCurrentCardUsePattern(pattern);
    });
    state->setCurrentCardUseReason(world.ownerRuleReason);
    state->setCurrentCardUsePattern(world.ownerRulePattern);
    TargetModMemoScope memo([this]() { return m_room.roomRuntime()->stateRevision(); }, &m_targetModCarry);
    const std::unique_ptr<Card> prototype(printed ? Sanguosha->cloneCard(issued->objectName) : nullptr);
    if (printed && !prototype) return false;
    evaluation = projectChoiceCard(m_room, viewer, printed ? prototype.get() : card, printed, projectionBudget);
    return current();
}

AIRequest AiDecisionCoordinator::makeChoiceRequest(ServerPlayer *player,
                                                   AIRequest::DecisionKind kind,
                                                   const AIChoiceOptions &options) const
{
    const bool phaseDiscard = player && kind == AIRequest::Discard
        && player->getPhase() == Player::Discard && options.reason == QLatin1String("gamerule");
    AIRequest request = makeRequest(player, kind, CardUseStruct::CARD_USE_REASON_UNKNOWN,
                                    QString(), QString(), Card::MethodNone, phaseDiscard);
    request.choiceOptions = options;
    if (request.personaProjection && (!options.choices.isEmpty() || !options.playerNames.isEmpty()))
        request.choiceOptions.candidatesComplete = true;
    AiDecisionPhase choicePhase(request, "choice_projection");
    // These questions reveal their offered cards to this viewer. CardChosen is
    // deliberately excluded: another player's hidden hand is count-only.
    if (kind == AIRequest::Discard || kind == AIRequest::AmazingGrace
        || kind == AIRequest::Yiji || kind == AIRequest::Guanxing) {
        request.choiceOptions.candidatesComplete = true;
        for (int cardId : options.cardIds) {
            const Card *card = Sanguosha->getCard(cardId);
            if (card) request.choiceOptions.cards << makeAICardView(card);
            else request.choiceOptions.candidatesComplete = false;
        }
    }
    if (player && options.reason == QLatin1String("sy_quanqing")
        && (kind == AIRequest::AmazingGrace || kind == AIRequest::PlayerChosen)) {
        // This tag is the live source selected by the same player's skill,
        // carried in the corresponding human-facing prompt.
        const auto source = player->getTag(QStringLiteral("sy_quanqing_target")).value<ServerPlayer *>();
        const bool live = source && liveStateRefs(m_room).player(source) && source->isAlive();
        auto &context = request.choiceOptions.context;
        context.insert("mojiang_quanqing_target", live ? QJsonValue(source->objectName()) : QJsonValue(false));
        if (live && kind == AIRequest::AmazingGrace) {
            EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
            LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
            QJsonObject allowed;
            for (const auto &choice : request.choiceOptions.cards) {
                const std::unique_ptr<Card> card(Sanguosha->cloneCard(choice.objectName, Card::NoSuit, 0));
                if (!card) continue;
                card->setSkillName(QStringLiteral("sy_quanqing_USECARD"));
                allowed.insert(QString::number(choice.cardId), !source->isProhibited(player, card.get()));
            }
            context.insert("mojiang_quanqing_allowed_against_self", allowed);
        }
    }
    // A card this viewer may take is evaluated as the viewer would hold it, with the
    // same rules and play candidate its own hand cards get. An AG may also name a
    // card to use, so each offered name's printed card is evaluated the same way.
    // Guanxing's disclosed cards may be drawn by the viewer next, so they get the
    // same held-card view, but no printed-card evaluation.
    if (!defersChoiceCardEvaluations(request)
        && (kind == AIRequest::AmazingGrace || kind == AIRequest::Guanxing) && player
        && (Config.EnableAI || m_room.externalAgent(player->objectName()))) {
        TargetModMemoScope targetModMemo([this]() { return m_room.roomRuntime()->stateRevision(); }, &m_targetModCarry);
        EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
        LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
        int projectionBudget = 16384;
        QSet<QString> names;
        for (int cardId : options.cardIds) {
            const Card *card = Sanguosha->getCard(cardId);
            if (!card) continue;
            request.choiceOptions.acquiredCards << projectChoiceCard(m_room, player, card, false, projectionBudget);
            if (kind != AIRequest::AmazingGrace || names.contains(card->objectName())) continue;
            names.insert(card->objectName());
            const std::unique_ptr<Card> printed(Sanguosha->cloneCard(card->objectName()));
            if (!printed) continue;
            request.choiceOptions.printedCards << projectChoiceCard(m_room, player, printed.get(), true, projectionBudget);
        }
    }
    return request;
}

AIResult AiDecisionCoordinator::legacyAnswerResult(const AIRequest &request,
                                                   const QString &answer)
{
    AIResult result;
    result.decisionId = request.decisionId;
    result.stateRevision = request.stateRevision;
    result.handled = true;
    // An empty legacy answer is a refusal, not an answer of "".
    if (answer.isEmpty())
        return result;
    result.kind = AIResult::Answer;
    result.action.userString = answer;
    return result;
}

// The isolated shared defaults (false, random, pass) answer every value question,
// which would leave no refusal for SmartAI's per-reason hooks to take over. Report
// whether this room VM's SmartAI keeps a hook for the reason, using the same table
// and key spelling SmartAI's own lookup uses.
static bool hasLegacyReasonHook(LuaRuntime &runtime, const QString &callbackName,
                                const QString &reason)
{
    static const struct {
        const char *callback;
        const char *table;
        bool normalizeDash;
    } hooks[] = {
        {"askForSkillInvoke", "ai_skill_invoke", true},
        {"askForChoice", "ai_skill_choice", false},
        {"askForSuit", "ai_skill_suit", false},
        {"askForGeneral", "ai_general_choice", false},
        {"askForDiscard", "ai_skill_discard", false},
        {"askForAG", "ai_skill_askforag", true},
        {"askForCardChosen", "ai_skill_cardchosen", true},
        {"askForYiji", "ai_skill_askforyiji", true},
        {"askForPlayerChosen", "ai_skill_playerchosen", true},
        {"askForPlayersChosen", "ai_skill_playerschosen", false},
    };
    if (reason.isEmpty() || !runtime.rawState()) return false;
    for (const auto &hook : hooks) {
        if (callbackName != QLatin1String(hook.callback)) continue;
        QString key = reason;
        if (hook.normalizeDash) key.replace(QLatin1Char('-'), QLatin1Char('_'));
        LuaRuntime::Binding binding(runtime, false);
        lua_State *state = runtime.state();
        const int top = lua_gettop(state);
        bool found = false;
        lua_getglobal(state, "sgs");
        if (lua_istable(state, -1)) {
            lua_getfield(state, -1, hook.table);
            if (lua_istable(state, -1)) {
                lua_pushstring(state, key.toUtf8().constData());
                lua_rawget(state, -2);
                found = !lua_isnil(state, -1);
            }
        }
        lua_settop(state, top);
        return found;
    }
    return false;
}

static void logExternalNativeDuration(const ServerPlayer *player, const AIRequest &request,
                                     const QElapsedTimer &timer)
{
    qInfo() << "[EXTERNAL_AGENT] native callback done" << player->objectName()
            << "decision" << request.decisionId << "kind" << int(request.kind)
            << "elapsed_ns" << timer.nsecsElapsed();
}

static void projectPersonaGlossary(AIRequest &request)
{
    const auto translated = [](const QString &key) {
        const QString text = Sanguosha->translate(key);
        return text == key ? QString() : text;
    };
    const auto subjectName = [](QString key) {
        while (key.startsWith(QLatin1Char('@'))) key.remove(0, 1);
        if (key.endsWith(QLatin1Char('!'))) key.chop(1);
        return key.section(QLatin1Char(':'), 0, 0).section(QLatin1Char('#'), 0, 0);
    };
    QJsonObject choices, skills, cards;
    const auto addSkill = [&](const QString &name) {
        if (name.isEmpty() || skills.contains(name)) return;
        const Skill *skill = Sanguosha->getSkill(name);
        if (!skill) return;
        skills.insert(name, QJsonObject{{"label", translated(name)},
            {"description", skill->getDescription().left(2048)}});
    };
    const auto addCard = [&](const QString &name) {
        if (name.isEmpty() || cards.contains(name)) return;
        const QString description = request.cardDescriptions.value(name).toString(
            translated(QLatin1Char(':') + name).left(2048));
        cards.insert(name, QJsonObject{{"label", translated(name)}, {"description", description}});
    };
    const QString reason = request.choiceOptions.reason.isEmpty() ? request.pattern : request.choiceOptions.reason;
    const QString subject = subjectName(reason);
    addSkill(subject);
    for (const QString &choice : request.choiceOptions.choices) {
        QString label = translated(subject + QLatin1Char(':') + choice);
        if (label.isEmpty()) label = translated(choice);
        if (!label.isEmpty()) choices.insert(choice, label.left(512));
        if (request.kind == AIRequest::SkillInvoke || request.kind == AIRequest::Choice
            || request.kind == AIRequest::TriggerOrder)
            addSkill(subjectName(choice));
    }
    for (const auto &skill : request.worldView.self.skills)
        if (!skill.invalid) addSkill(skill.skillName);
    for (const auto &action : request.skillActions) addSkill(action.getActivationSkillName());
    for (const auto &card : request.worldView.handCards) addCard(card.objectName);
    for (const auto &card : request.worldView.self.equips) addCard(card.objectName);
    for (const auto &card : request.choiceOptions.cards) addCard(card.objectName);
    for (const auto &conversion : request.cardConversions) addCard(conversion.producedCard.objectName);
    addCard(request.choiceOptions.context.value(QStringLiteral("card_name")).toString());

    // Explain only already-visible public skills of players implicated by the question.
    // A room with hundreds of possible targets can still use candidate names and board
    // facts without a duplicate dictionary of every seat's complete rules text.
    const auto relatedPlayer = [&](const QString &name) {
        if (name == request.worldView.currentPlayer || name == request.worldView.currentDying)
            return true;
        return request.choiceOptions.playerNames.size() <= 6
            && request.choiceOptions.playerNames.contains(name);
    };
    for (const auto &view : request.worldView.players) {
        if (!relatedPlayer(view.objectName)) continue;
        for (const auto &skill : view.skills)
            if (!skill.invalid) addSkill(skill.skillName);
        for (const auto &card : view.equips) addCard(card.objectName);
        for (const auto &card : view.judgingArea) addCard(card.objectName);
    }
    QJsonObject reasonView = skills.value(subject).toObject();
    reasonView.insert(QStringLiteral("name"), reason);
    if (!reasonView.contains(QStringLiteral("label")))
        reasonView.insert(QStringLiteral("label"), translated(subject));
    if (!reasonView.contains(QStringLiteral("description")))
        reasonView.insert(QStringLiteral("description"), translated(QLatin1Char(':') + subject).left(2048));
    request.personaGlossary = QJsonObject{{"reason", reasonView}, {"choices", choices},
        {"skills", skills}, {"cards", cards}};
}

bool AiDecisionCoordinator::externalAnswer(ServerPlayer *player, const AIRequest &request,
    AIResult &result, const std::function<bool(const AIResult &)> &validate,
    AiDecisionAudit *audit, bool validationIsAuthority) const
{
    auto endpoint = m_room.externalAgent(player->objectName());
    if (!endpoint) return false;
    if (request.personaProjection) {
        EngineRuntimeContextScope contextScope(*Sanguosha, &m_room);
        AIRequest persona = request;
        projectPersonaGlossary(persona);
        endpoint->begin(persona);
    } else {
        endpoint->begin(request);
    }
    while (true) {
        const auto outcome = endpoint->awaitReply(result);
        if (outcome == ExternalAgentEndpoint::Fallback) {
            if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("transport"),
                                      QStringLiteral("fallback"), QStringLiteral("disconnected"));
            endpoint->finish();
            qInfo() << (Config.EnableHegemony
                ? "[EXTERNAL_AGENT] disconnect; isolated route remains required"
                : "[EXTERNAL_AGENT] disconnect SmartAI fallback") << player->objectName()
                    << "decision" << request.decisionId << "kind" << int(request.kind);
            return false;
        }
        if (outcome == ExternalAgentEndpoint::Cancelled) {
            if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("transport"),
                                      QStringLiteral("aborted"), QStringLiteral("cancelled"));
            endpoint->finish();
            m_room.requestStopGameThreads();
            throw GameFinished;
        }
        if (request.stateRevision != m_room.roomRuntime()->stateRevision()) {
            // Never restamp a snapshot or silently choose for an obsolete prompt.
            endpoint->reject(QStringLiteral("stale-world"));
            if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("authority"),
                                      QStringLiteral("retry"), QStringLiteral("stale-world"));
            if (endpoint->boundedHybrid()) {
                endpoint->disconnect();
                endpoint->finish();
                return false;
            }
            endpoint->cancel();
            continue;
        }
        if (outcome == ExternalAgentEndpoint::Local) {
            if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("transport"),
                                      QStringLiteral("native_local"), QString());
            if (audit && !Config.EnableHegemony) audit->setSource(QStringLiteral("native_local"));
            endpoint->finish();
            qInfo() << (Config.EnableHegemony
                ? "[EXTERNAL_AGENT] explicit local route rejected in isolated mode"
                : "[EXTERNAL_AGENT] explicit local SmartAI route") << player->objectName()
                    << "decision" << request.decisionId << "kind" << int(request.kind)
                    << "revision" << request.stateRevision;
            return false; // non-Hegemony callers retain their existing native callback
        }
        if (validate(result)) {
            if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("authority"),
                validationIsAuthority ? QStringLiteral("validated") : QStringLiteral("envelope_validated"),
                QString(), validationIsAuthority);
            endpoint->finish();
            return true;
        }
        endpoint->reject(QStringLiteral("illegal-action"));
        if (audit) audit->attempt(QStringLiteral("external_agent"), QStringLiteral("authority"),
                                  QStringLiteral("retry"), QStringLiteral("illegal-action"));
        if (endpoint->boundedHybrid()) {
            endpoint->disconnect();
            endpoint->finish();
            return false;
        }
    }
}

bool AiDecisionCoordinator::runAnswer(ServerPlayer *player, const AIRequest &request,
                                      const QString &callbackName, const LegacyAnswer &legacy,
                                      AIResult &result, AiDecisionAudit &audit, bool *fromIsolated) const
{
    AiDecisionPhase answerPhase(request, "answer_route");
    if (fromIsolated)
        *fromIsolated = false;
    if (!player || !player->getAI()) return false;
    if (externalAnswer(player, request, result, [](const AIResult &) { return true; }, &audit, false)) {
        audit.setSource(QStringLiteral("external_agent"));
        audit.envelope(result);
        if (fromIsolated) *fromIsolated = true; // strict candidate/count gates
        return true;
    }
    // Hegemony never crosses into a native or SmartAI callback after an
    // external answer fails.  Its only local source is the isolated route;
    // malformed, stale, unsupported, or fault-contained results reject here.
    if (Config.EnableHegemony) {
        audit.setSource(QStringLiteral("isolated"));
        const AiRoute strictRoute = Config.EnableAI
            ? m_room.roomRuntime()->ai().routes().routeFor(
                request.kind, callbackName, request.choiceOptions.reason)
            : AiRouteLegacyDirect;
        if (strictRoute != AiRouteIsolated) {
            audit.reject(QStringLiteral("strict_route_not_isolated"));
            return false;
        }
        AIRequest isolated = request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        result = decideIsolatedContained(player, isolated, faultContained);
        audit.envelope(result);
        if (faultContained) {
            audit.reject(result.errorCode.isEmpty() ? QStringLiteral("isolated_fault_contained") : result.errorCode);
            return false;
        }
        const bool isolatedAnswer = result.handled && result.errorCode.isEmpty()
            && result.kind != AIResult::UseCard
            && result.decisionId == request.decisionId
            && result.stateRevision == request.stateRevision
            && request.stateRevision == m_room.roomRuntime()->stateRevision();
        if (!isolatedAnswer) {
            audit.reject(result.errorCode.isEmpty() ? QStringLiteral("isolated_envelope_rejected") : result.errorCode);
            return false;
        }
        if (fromIsolated)
            *fromIsolated = true;
        return true;
    }
    const AiRoute route = Config.EnableAI
        ? m_room.roomRuntime()->ai().routes().routeFor(
            request.kind, callbackName, request.choiceOptions.reason)
        : AiRouteLegacyDirect;
    bool isolatedAnswer = false;
    if (m_room.externalAgent(player->objectName())) {
        if (audit.traceSource() != QLatin1String("native_local"))
            audit.setSource(QStringLiteral("native_fallback"));
        QElapsedTimer nativeTimer;
        nativeTimer.start();
        result = legacy(request);
        logExternalNativeDuration(player, request, nativeTimer);
    } else if (route == AiRouteIsolated) {
        // Isolated reason handlers still answer first; only its shared default
        // steps aside, so the refusal reaches SmartAI's hook below.
        const bool deferDefault = qobject_cast<LuaAI *>(player->getAI())
            && hasLegacyReasonHook(m_room.roomRuntime()->lua(), callbackName,
                                   request.choiceOptions.reason);
        AIRequest hinted;
        if (deferDefault) {
            hinted = request;
            hinted.choiceOptions.context.insert(QStringLiteral("legacy_hook"), true);
        }
        AIRequest isolated = deferDefault ? hinted : request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        result = decideIsolatedContained(player, isolated, faultContained);
        if (faultContained)
            return false;
        // An isolated answer counts only while it still belongs to this decision and
        // this board state. A stale one is dropped and the legacy AI answers instead;
        // the stamp is never rewritten to make an old answer acceptable.
        isolatedAnswer = result.handled && result.errorCode.isEmpty()
            && result.kind != AIResult::UseCard
            && result.decisionId == request.decisionId
            && result.stateRevision == request.stateRevision
            && request.stateRevision == m_room.roomRuntime()->stateRevision();
        if (!isolatedAnswer) {
            audit.reject(result.errorCode.isEmpty() ? QStringLiteral("isolated_envelope_rejected") : result.errorCode);
            audit.setSource(QStringLiteral("native_fallback"));
            result = legacy(request);
        }
    } else {
        audit.setSource(QStringLiteral("native_local"));
        result = legacy(request);
    }
    if (!result.handled || !result.errorCode.isEmpty()) {
        audit.reject(result.errorCode.isEmpty() ? QStringLiteral("native_unhandled") : result.errorCode);
        return false;
    }
    if (result.kind == AIResult::UseCard)
    {
        audit.reject(QStringLiteral("native_wrong_result_kind"));
        return false; // A card action is not an answer to a value-typed question.
    }
    if (isolatedAnswer) {
        if (fromIsolated)
            *fromIsolated = true;
        return true;
    }
    // The legacy callback ran live on this Room, so its answer belongs to the revision
    // it produced, exactly like the LegacyAdapted card path.
    result.decisionId = request.decisionId;
    result.stateRevision = m_room.roomRuntime()->stateRevision();
    if (!isolatedAnswer && audit.traceSource() != QLatin1String("native_local"))
        audit.setSource(QStringLiteral("native_fallback"));
    return true;
}

AIResult AiDecisionCoordinator::decideIsolatedContained(ServerPlayer *player,
                                                        const AIRequest &request,
                                                        bool &faultContained) const
{
    AiDecisionPhase decisionPhase(request, "isolated_with_retry");
    faultContained = false;
    AiLuaRuntime &ai = m_room.roomRuntime()->ai();
    const AiDecisionCoordinator *projectionSource = deferPrototypeRulesFor(request.kind, m_room.getMode())
        && !m_room.externalAgent(player->objectName()) ? this : nullptr;
    const auto *fieldSource = request.worldView.ownerSeatRulesDeferred || request.worldView.eventPlayerFieldsDeferred
        ? this : nullptr;
    AIResult result = ai.decideIsolated(request, projectionSource, 1, fieldSource);
    if (result.errorCode.isEmpty() || m_room.alivePlayerCount() <= AiLargeRoomAlive)
        return result;
    if (result.errorCode == QStringLiteral("AI_INSTRUCTION_LIMIT")) {
        AiDecisionPhase retryPhase(request, "instruction_retry", 2);
        result = ai.decideIsolated(request, projectionSource, 2, fieldSource);
    }
    if (!result.errorCode.isEmpty()) {
        faultContained = true;
        qWarning().noquote() << "Isolated AI fault contained:" << player->objectName()
                             << "kind" << int(request.kind) << request.choiceOptions.reason
                             << result.errorCode;
    }
    return result;
}

void AiDecisionCoordinator::projectDecisionContext(ServerPlayer *viewer, const QVariant &data,
                                                   AIRequest &request) const
{
    AiDecisionPhase contextPhase(request, "decision_context");
    if (!viewer || (!Config.EnableAI && !m_room.externalAgent(viewer->objectName()))) return;
    EngineRuntimeContextScope scope(*Sanguosha, &m_room);
    LuaRuntime::Binding luaBinding(m_room.roomRuntime()->lua(), false);
    QJsonObject &context = request.choiceOptions.context;
    const auto projectUse = [this, viewer](const QVariant &value, bool knownActualUse = false) -> QJsonValue {
        if (!value.canConvert<CardUseStruct>()) return QJsonValue();
        const CardUseStruct use = value.value<CardUseStruct>();
        const AIStateRefs refs = liveStateRefs(m_room);
        if (!use.from || !use.card || !refs.player(use.from) || !refs.card(use.card))
            return QJsonValue();
        QJsonArray targets;
        for (const ServerPlayer *target : use.to) {
            if (!target || !refs.player(target)) return QJsonValue();
            targets.append(target->objectName());
        }
        QJsonObject result{{"from", use.from->objectName()}, {"to", targets},
            {"card", publicDecisionCard(use.card, knownActualUse ? viewer : nullptr)}};
        if (knownActualUse) {
            result.insert(QStringLiteral("response_list_known"), true);
            result.insert(QStringLiteral("no_respond_list"), QJsonArray::fromStringList(use.no_respond_list));
            // Read only this viewer's slots from the current native use. A tag
            // snapshot or a hypothetical card cannot witness a Jink requirement.
            if (use.card->isKindOf("Slash") && use.to.contains(viewer)) {
                const QStringList jinks = use.from->getTag(
                    QStringLiteral("Jink_") + use.card->toString()).toStringList();
                double expected = 1;
                bool known = true;
                for (int index = 0; index < use.to.size(); ++index) {
                    if (use.to.at(index) != viewer) continue;
                    bool numeric = false;
                    const double count = jinks.value(index).toDouble(&numeric);
                    if (!numeric || !std::isfinite(count) || count < 0) {
                        known = false;
                        break;
                    }
                    if (count == 0) { expected = 0; break; }
                    expected = qMax(expected, count);
                }
                // Missing/uninitialized native data stays unknown, never 1.
                if (known) result.insert(QStringLiteral("expected_jink_num"), expected);
            }
        }
        return result;
    };
    // QVariant conversion of a different payload yields the default SlashEffect;
    // distinguish that known absence from an unprojected actual effect.
    if (data.isValid() || !context.contains(QStringLiteral("slash_effect_present"))) {
        context.remove(QStringLiteral("slash_effect"));
        const bool hasSlashEffect = data.canConvert<SlashEffectStruct>();
        context.insert(QStringLiteral("slash_effect_present"), hasSlashEffect);
        if (hasSlashEffect) {
            const SlashEffectStruct effect = data.value<SlashEffectStruct>();
            const AIStateRefs refs = liveStateRefs(m_room);
            if (refs.player(effect.from) && refs.player(effect.to) && refs.card(effect.slash)) {
                context.insert(QStringLiteral("slash_effect"), QJsonObject{
                    {"from", effect.from ? effect.from->objectName() : QString()},
                    {"to", effect.to ? effect.to->objectName() : QString()},
                    {"card_present", effect.slash != nullptr}, {"card", publicDecisionCard(effect.slash, viewer)},
                    {"nature", int(effect.nature)}, {"jink_num", effect.jink_num}, {"drank", effect.drank},
                    {"multiple", effect.multiple}, {"nullified", effect.nullified},
                    {"no_respond", effect.no_respond}, {"no_offset", effect.no_offset}});
            }
        }
    }
    QString formationPattern = request.pattern;
    if (formationPattern.endsWith('!')) formationPattern.chop(1);
    if (formationPattern == QStringLiteral("@@heg_ziliang")) {
        const QVariant tagged = viewer->getTag(QStringLiteral("ziliang_aidata"));
        if (tagged.canConvert<DamageStruct>()) {
            const DamageStruct damage = tagged.value<DamageStruct>();
            if (damage.to && m_room.getAllPlayers().contains(damage.to)) {
                QJsonObject formation = context.value("original_formation").toObject();
                formation.insert("ziliang_damage", QJsonObject{{"to", damage.to->objectName()}});
                context.insert("original_formation", formation);
            }
        }
    } else if (formationPattern == QStringLiteral("@@heg_qianhuan")) {
        const QVariant tagged = viewer->getTag(QStringLiteral("qianhuan_data"));
        QJsonObject formation = context.value("original_formation").toObject();
        if (tagged.canConvert<CardUseStruct>()) {
            const CardUseStruct use = tagged.value<CardUseStruct>();
            const AIStateRefs refs = liveStateRefs(m_room);
            bool live = refs.card(use.card) && refs.player(use.from);
            QJsonArray targets;
            for (const ServerPlayer *target : use.to) {
                live = live && target && refs.player(target);
                if (target) targets.append(target->objectName());
            }
            if (live) formation.insert("qianhuan_use", QJsonObject{
                {"from", use.from ? use.from->objectName() : QString()},
                {"to", targets}, {"card", publicDecisionCard(use.card)}});
        } else if (tagged.metaType().id() == QMetaType::QVariantList) {
            const QVariantList moves = tagged.toList();
            if (moves.size() == 1 && moves.first().canConvert<CardsMoveOneTimeStruct>()) {
                const CardsMoveOneTimeStruct move = moves.first().value<CardsMoveOneTimeStruct>();
                if (move.to && liveStateRefs(m_room).player(move.to)
                    && move.to_place == Player::PlaceDelayedTrick && move.card_ids.size() == 1)
                    formation.insert("qianhuan_use", false);
            }
        }
        if (!formation.isEmpty()) context.insert("original_formation", formation);
    }
    if (data.canConvert<JudgeStruct *>()) {
        const JudgeStruct *judge = data.value<JudgeStruct *>();
        if (!judge || !judge->who) return;
        const auto visibleSkillsComplete = [&request, viewer](const ServerPlayer *player) {
            if (player == viewer) return true;
            for (const AIPlayerView &view : request.worldView.players)
                if (view.objectName == player->objectName()) return view.skillsComplete;
            return false;
        };
        const auto judgmentFace = [&](const ServerPlayer *player, int id,
                                      QJsonObject &face, bool *outcome) {
            if (!visibleSkillsComplete(player)) return false;
            // updateCardsChange/filterCards refilters a moved judgment card from
            // its printed face, not the previous holder's filtered wrapper.
            const Card *printed = Sanguosha->getEngineCard(id);
            if (!printed) return false;
            const Card *filtered = printed;
            const auto cleanup = qScopeGuard([&] {
                if (filtered != printed) const_cast<Card *>(filtered)->deleteLater();
            });
            for (const Skill *skill : player->getSkillList(true, false)) {
                const auto *filter = dynamic_cast<const FilterSkill *>(skill);
                if (!filter || !player->hasSkill(skill->objectName())) continue;
                const Card *next = nullptr;
                if (!filter->projectAIJudgmentCard(printed, next)) return false;
                // Native filterCards asks every filter about the same base card;
                // only the last matching result survives. Do not compose faces.
                if (next) {
                    if (filtered != printed) const_cast<Card *>(filtered)->deleteLater();
                    filtered = next;
                }
            }
            face = publicDecisionCard(filtered, viewer);
            face.insert(QStringLiteral("judgment_source_id"), id);
            face.insert(QStringLiteral("judgment_target"), player->objectName());
            if (outcome) *outcome = judge->isGood(filtered);
            return true;
        };
        bool complete = visibleSkillsComplete(judge->who);
        QList<ServerPlayer *> lightningHolders;
        if (judge->reason != QStringLiteral("lightning")) {
            for (ServerPlayer *holder : m_room.getAllPlayers())
                if (holder->containsTrick(QStringLiteral("lightning"))) lightningHolders << holder;
        }
        bool lightningReserveComplete = true;
        QList<int> owned = viewer->handCards();
        for (const Card *equip : viewer->getEquips())
            if (equip) owned << equip->getEffectiveId();
        // Response candidates already carry the authority's pattern/method gates.
        // Invocation/choice outcomes describe owned cards, not skill-cost legality.
        const QSet<int> ownedSet = qsanToSet(owned);
        const QList<int> candidates = request.kind == AIRequest::RespondCard
            ? request.choiceOptions.cardIds : owned;
        QJsonObject outcomes, filteredCards, filteredSuits, filteredNumbers;
        QMap<QString, QJsonObject> lightningCandidates;
        for (int id : candidates) {
            if (!ownedSet.contains(id)) continue;
            const Card *card = Sanguosha->getCard(id);
            if (!card) {
                complete = false;
                lightningReserveComplete = false;
                break;
            }
            if (viewer->isCardLimited(card, request.handlingMethod)) continue;
            const QString key = QString::number(id);
            QJsonObject face;
            bool good = false;
            if (judgmentFace(judge->who, id, face, &good)) {
                outcomes.insert(key, good);
                filteredCards.insert(key, face);
                filteredSuits.insert(key, face.value(QStringLiteral("suit")));
                filteredNumbers.insert(key, face.value(QStringLiteral("number")));
            } else complete = false;
            for (const ServerPlayer *holder : lightningHolders) {
                QJsonObject lightningFace;
                if (!judgmentFace(holder, id, lightningFace, nullptr)) {
                    lightningReserveComplete = false;
                    continue;
                }
                if (lightningFace.value(QStringLiteral("suit")).toInt() == Card::Spade
                    && lightningFace.value(QStringLiteral("number")).toInt() >= 2
                    && lightningFace.value(QStringLiteral("number")).toInt() <= 9)
                    lightningCandidates[holder->objectName()].insert(key, true);
            }
        }
        if (!complete) {
            outcomes = QJsonObject();
            filteredCards = filteredSuits = filteredNumbers = QJsonObject();
        }
        // Lua first applies its retrial policy, then reserves one eligible card
        // per holder. Preserve holder order and each policy's candidate scan order.
        QJsonObject judgment{{"who", judge->who->objectName()},
            {"reason", judge->reason}, {"pattern", judge->pattern}, {"good", judge->isGood()},
            {"negative", judge->negative}, {"card", publicDecisionCard(judge->card, viewer)},
            {"outcome_by_id", outcomes}, {"outcomes_complete", complete},
            {"filtered_cards", filteredCards}, {"filtered_complete", complete},
            {"filtered_suit_by_id", filteredSuits}, {"filtered_number_by_id", filteredNumbers},
            {"lightning_candidate_ids", QJsonObject()},
            {"lightning_holder_count", lightningHolders.size()},
            {"lightning_reserve_complete", lightningReserveComplete}};
        if (lightningReserveComplete) {
            QJsonArray rows;
            for (const ServerPlayer *holder : lightningHolders)
                rows.append(QJsonObject{{"holder", holder->objectName()},
                    {"candidate_ids", lightningCandidates.value(holder->objectName())}});
            judgment.insert(QStringLiteral("lightning_reserve_rows"), rows);
        }
        context.insert("judge", judgment);
    } else if (request.personaProjection && data.canConvert<RecoverStruct>()) {
        const RecoverStruct recover = data.value<RecoverStruct>();
        const AIStateRefs refs = liveStateRefs(m_room);
        QJsonObject recovery{{"amount", recover.recover}, {"reason", recover.reason}};
        if (recover.who && refs.player(recover.who))
            recovery.insert(QStringLiteral("from"), recover.who->objectName());
        if (const RoomThread *thread = m_room.getThread()) {
            const auto *stack = thread->getEventStack();
            for (auto event = stack->crbegin(); event != stack->crend(); ++event) {
                if (event->event() != StartHpRecover && event->event() != PreHpRecover
                    && event->event() != HpRecover) continue;
                if (event->target() && refs.player(event->target()))
                    recovery.insert(QStringLiteral("to"), event->target()->objectName());
                break;
            }
        }
        if (recover.card && refs.card(recover.card) && (recover.card->isVirtualCard()
            || cardVisibleTo(m_room, recover.card->getEffectiveId(), viewer)))
            recovery.insert(QStringLiteral("card"), publicDecisionCard(recover.card));
        context.insert(QStringLiteral("recover"), recovery);
    } else if (data.canConvert<DamageStruct>()) {
        const DamageStruct damage = data.value<DamageStruct>();
        context.insert("damage", QJsonObject{
            {"from", damage.from ? damage.from->objectName() : QString()},
            {"to", damage.to ? damage.to->objectName() : QString()},
            {"amount", damage.damage}, {"nature", int(damage.nature)},
            {"chain", damage.chain}, {"transfer", damage.transfer},
            {"by_user", damage.by_user}, {"reason", damage.reason},
            {"card", publicDecisionCard(damage.card, viewer)},
            {"card_name", damage.card ? damage.card->objectName() : QString()}});
    } else if (data.canConvert<DyingStruct>()) {
        const DyingStruct dying = data.value<DyingStruct>();
        QJsonObject dyingObject;
        if (dying.who)
            dyingObject.insert(QStringLiteral("who"), dying.who->objectName());
        if (dying.damage) {
            const DamageStruct &damage = *dying.damage;
            dyingObject.insert(QStringLiteral("damage"), QJsonObject{
                {"from", damage.from ? damage.from->objectName() : QString()},
                {"to", damage.to ? damage.to->objectName() : QString()},
                {"amount", damage.damage}, {"nature", int(damage.nature)},
                {"chain", damage.chain}, {"transfer", damage.transfer},
                {"by_user", damage.by_user},
                {"reason", damage.reason}, {"card", publicDecisionCard(damage.card, viewer)},
                {"card_name", damage.card ? damage.card->objectName() : QString()}});
        }
        context.insert(QStringLiteral("dying"), dyingObject);
    } else if (data.canConvert<CardEffectStruct>()) {
        const CardEffectStruct effect = data.value<CardEffectStruct>();
        const QJsonObject effectCard = publicDecisionCard(effect.card, viewer);
        // Nullification's top-level card and typed effect are the same actual
        // question card. Refresh both here, under the request's runtime binding.
        if (request.choiceOptions.reason == QStringLiteral("nullification"))
            context.insert(QStringLiteral("card"), effectCard);
        context.insert("effect", QJsonObject{
            {"from", effect.from ? effect.from->objectName() : QString()},
            {"to", effect.to ? effect.to->objectName() : QString()},
            {"card", effectCard},
            {"card_name", effect.card ? effect.card->objectName() : QString()},
            {"offset_num", effect.offset_num}, {"no_respond", effect.no_respond},
            {"no_offset", effect.no_offset}});
        if (Config.EnableHegemony
            && (request.choiceOptions.reason == QStringLiteral("heg_nullification")
                || request.choiceOptions.reason == QStringLiteral("nullification"))
            && effect.card) {
            const AIStateRefs refs = liveStateRefs(m_room);
            const auto *chain = m_room.m_aiNullificationContext;
            const bool witnessed = chain && chain->complete && chain->trick == effect.card
                && chain->from == effect.from && chain->to == effect.to
                && chain->positive == effect.nullified && chain->rootEffect.card
                && refs.card(chain->rootEffect.card) && chain->rootEffect.to
                && refs.player(chain->rootEffect.to)
                && (!chain->rootEffect.from || refs.player(chain->rootEffect.from));
            const Card *rootCard = witnessed ? chain->rootEffect.card : effect.card;
            QJsonObject nullification;
            if (witnessed) {
                nullification = QJsonObject{
                    {"source", QStringLiteral("native_nullification_chain")}, {"chain_known", true},
                    {"times", chain->times}, {"type", chain->all},
                    {"root_effect", QJsonObject{
                        {"from", chain->rootEffect.from ? chain->rootEffect.from->objectName() : QString()},
                        {"to", chain->rootEffect.to->objectName()},
                        {"card", publicDecisionCard(rootCard, viewer)}}}};
            }
            // The root trick owns the target list. A counter-nullification's
            // own use/history describes a different action and has no such list.
            const QVariant tagged = m_room.getTag(QStringLiteral("UseHistory") + rootCard->toString());
            if (tagged.canConvert<CardUseStruct>()) {
                const CardUseStruct use = tagged.value<CardUseStruct>();
                // Physical uses store the wrapper while Card::use emits its real
                // card. Preserve exact object identity for virtual/root chains.
                const CardEffectStruct &root = witnessed ? chain->rootEffect : effect;
                bool live = use.card && refs.card(use.card) && refs.card(rootCard)
                    && (use.card == rootCard || use.card->getRealCard() == rootCard)
                    && refs.player(use.from) && use.from == root.from
                    && root.to && use.to.contains(root.to);
                QJsonArray targets;
                for (const ServerPlayer *target : use.to) {
                    live = live && target && refs.player(target);
                    if (target) targets.append(target->objectName());
                }
                if (live) {
                    context.insert("heg_nullification", QJsonObject{
                        {"source", QStringLiteral("current_trick_use")},
                        {"targets_present", true}, {"targets", targets}});
                    nullification.insert(QStringLiteral("targets"), targets);
                    if (rootCard->isKindOf("HAwaitExhausted")) {
                        QJsonObject choiceBody = context.value(QStringLiteral("choice_body")).toObject();
                        choiceBody.insert(QStringLiteral("await_exhausted"),
                            QJsonObject{{"targets", targets}});
                        context.insert(QStringLiteral("choice_body"), choiceBody);
                    }
                }
            }
            if (!nullification.isEmpty())
                context.insert(QStringLiteral("original26_nullification"), nullification);
        }
    } else if (data.userType() == qMetaTypeId<CardsMoveOneTimeStruct>()) {
        const auto &move = *static_cast<const CardsMoveOneTimeStruct *>(data.constData());
        QJsonArray ids;
        if (publicMoveDestination(move.to_place)) for (int id : move.card_ids) ids.append(id);
        context.insert("move", QJsonObject{
            {"from", move.from ? move.from->objectName() : QString()},
            {"to", move.to ? move.to->objectName() : QString()},
            {"to_place", int(move.to_place)}, {"count", move.card_ids.size()}, {"card_ids", ids},
            {"reason", QJsonObject{{"reason", move.reason.m_reason},
                {"skill_name", move.reason.m_skillName}}}});
    } else if (data.canConvert<CardUseStruct>()) {
        context.remove(QStringLiteral("use"));
        // Only this supplied live use witnesses its response list, including an
        // empty list. Neither historical tags nor card names can confer it.
        const QJsonValue use = projectUse(data, true);
        if (use.isObject()) context.insert(QStringLiteral("use"), use);
    } else if (data.canConvert<ServerPlayer *>()) {
        const ServerPlayer *target = data.value<ServerPlayer *>();
        // Only reference the player in the viewer's existing world snapshot.
        if (target) context.insert("player", target->objectName());
    } else if (data.userType() == QMetaType::QString) {
        context.insert("value", data.toString());
    } else if (data.userType() == QMetaType::QStringList) {
        context.insert("string_list", QJsonArray::fromStringList(data.toStringList()));
    } else if (data.userType() == QMetaType::Int || data.userType() == QMetaType::Bool) {
        context.insert("value", QJsonValue::fromVariant(data));
    }
    // Some asks pass only a player, and keep the surrounding struct in a room tag
    // for the duration of that question. Project those tags as the same value
    // objects; do not invent a struct the tag does not currently hold.
    // Extensions may leave these tags behind; follow only pointers the room owns.
    const AIStateRefs refs = liveStateRefs(m_room);
    if (!context.contains(QStringLiteral("damage"))) {
        const QVariant tagged = m_room.getTag(QStringLiteral("CurrentDamageStruct"));
        if (!tagged.isValid())
            context.insert(QStringLiteral("current_damage_present"), false);
        const DamageStruct damage = tagged.canConvert<DamageStruct>() ? tagged.value<DamageStruct>() : DamageStruct();
        if (tagged.canConvert<DamageStruct>() && damage.to
            && refs.player(damage.from) && refs.player(damage.to)
            && refs.card(damage.card)) {
            context.insert(QStringLiteral("current_damage_present"), true);
            context.insert(QStringLiteral("damage"), QJsonObject{
                {"from", damage.from ? damage.from->objectName() : QString()},
                {"to", damage.to ? damage.to->objectName() : QString()},
                {"amount", damage.damage}, {"nature", int(damage.nature)},
                {"chain", damage.chain}, {"transfer", damage.transfer},
                {"by_user", damage.by_user},
                {"reason", damage.reason}, {"card", publicDecisionCard(damage.card, viewer)},
                {"card_name", damage.card ? damage.card->objectName() : QString()}});
        }
    }
    if (!context.contains(QStringLiteral("use"))) {
        const QVariant tagged = m_room.getTag(QStringLiteral("CurrentUseStruct"));
        const CardUseStruct use = tagged.canConvert<CardUseStruct>() ? tagged.value<CardUseStruct>() : CardUseStruct();
        bool live = tagged.canConvert<CardUseStruct>() && refs.player(use.from) && refs.card(use.card);
        for (const ServerPlayer *target : use.to) live = live && refs.player(target);
        if (live) {
            QJsonArray targets;
            for (const ServerPlayer *target : use.to)
                if (target) targets.append(target->objectName());
            context.insert(QStringLiteral("use"), QJsonObject{
                {"from", use.from ? use.from->objectName() : QString()},
                {"to", targets}, {"card", publicDecisionCard(use.card, viewer)}});
        }
    }

    // Hegemony's old Lua policies consume a small, named set of surrounding
    // values.  Project only those exact native equivalents; never serialize
    // the player's private tag map or manufacture an absent value.  The
    // current V2 skills still expose three of these receipts while the rest
    // were removed with their legacy prompt paths.
    const QString reason = request.choiceOptions.reason;
    const auto putR25 = [&context](const QString &name, const QJsonValue &value) {
        QJsonObject frame = context.value(QStringLiteral("original25")).toObject();
        QJsonObject tags = frame.value(QStringLiteral("tags")).toObject();
        tags.insert(name, value);
        frame.insert(QStringLiteral("tags"), tags);
        context.insert(QStringLiteral("original25"), frame);
    };
    const auto putR25Player = [&context](const QString &name, const QString &objectName) {
        if (objectName.isEmpty()) return;
        QJsonObject frame = context.value(QStringLiteral("original25")).toObject();
        QJsonObject players = frame.value(QStringLiteral("players")).toObject();
        players.insert(name, objectName);
        frame.insert(QStringLiteral("players"), players);
        context.insert(QStringLiteral("original25"), frame);
    };
    const auto putR26 = [&context](const QString &name, const QJsonValue &value) {
        QJsonObject frame = context.value(QStringLiteral("original26")).toObject();
        QJsonObject tags = frame.value(QStringLiteral("tags")).toObject();
        tags.insert(name, value);
        frame.insert(QStringLiteral("tags"), tags);
        context.insert(QStringLiteral("original26"), frame);
    };
    const auto exactTag = [&viewer](const QString &name) {
        return viewer ? viewer->getTag(name) : QVariant();
    };
    const auto projectDamage = [this](const QVariant &value) -> QJsonValue {
        if (!value.canConvert<DamageStruct>()) return QJsonValue();
        const DamageStruct damage = value.value<DamageStruct>();
        const AIStateRefs refs = liveStateRefs(m_room);
        if (!refs.player(damage.from) || !refs.player(damage.to) || !refs.card(damage.card))
            return QJsonValue();
        return QJsonObject{{"from", damage.from ? damage.from->objectName() : QString()},
            {"to", damage.to ? damage.to->objectName() : QString()}, {"damage", damage.damage},
            {"nature", int(damage.nature)}, {"chain", damage.chain},
            {"transfer", damage.transfer}, {"by_user", damage.by_user},
            {"reason", damage.reason},
            {"card", publicDecisionCard(damage.card)},
            {"card_name", damage.card ? damage.card->objectName() : QString()}};
    };
    const auto useFromContext = [&context]() -> QJsonValue {
        return context.value(QStringLiteral("use"));
    };
    const bool dataIsUse = data.canConvert<CardUseStruct>();
    const bool dataIsDamage = data.canConvert<DamageStruct>();
    const SkillContext *inquiry = Config.EnableHegemony ? m_room.m_aiSkillInquiryContext : nullptr;
    // A surrounding callback is usable only for its own question and asker.
    // This is a borrowed live frame, not a lookup of a potentially stale tag.
    const bool ownInquiry = inquiry && inquiry->skill_name == reason
        && (inquiry->owner == viewer || inquiry->invoker == viewer);
    const QVariant inquiryData = ownInquiry && inquiry->original_data
        ? *inquiry->original_data : QVariant();
    // Reuse the native callback's existing borrowed scope for helper reasons.
    // Match seat, exact source skill and event; another nested ask cannot inherit
    // a stale use. These values score candidates and confer no target authority.
    const bool useQuestion = inquiry && (inquiry->owner == viewer || inquiry->invoker == viewer)
        && ((reason == QStringLiteral("_heg_kenshang")
                && inquiry->skill_name == QStringLiteral("#heg_kenshang-effect")
                && inquiry->current_event == TargetSpecifying)
            || (reason == QStringLiteral("wushuang_extra")
                && inquiry->skill_name == QStringLiteral("heg_wushuang_lvlingqi")
                && inquiry->current_event == TargetSpecifying)
            || (reason == QStringLiteral("heg_Halberd")
                && inquiry->skill_name == QStringLiteral("heg_Halberd")
                && inquiry->current_event == ChangeSlash));
    if (useQuestion && inquiry->original_data) {
        const QJsonValue useValue = projectUse(*inquiry->original_data, true);
        if (useValue.isObject()) {
            context.insert(QStringLiteral("use"), useValue);
            if (reason == QStringLiteral("_heg_kenshang")) {
                const CardUseStruct use = inquiry->original_data->value<CardUseStruct>();
                QList<ServerPlayer *> replacements;
                for (ServerPlayer *target : m_room.getUseExtraTargets(use, false))
                    if (!viewer->inMyAttackRange(target)) replacements << target;
                for (ServerPlayer *target : use.to)
                    if (!viewer->inMyAttackRange(target) && !replacements.contains(target)) replacements << target;
                QJsonArray names;
                for (ServerPlayer *target : replacements) names.append(target->objectName());
                context.insert(QStringLiteral("extra_targets"), names);
            }
        }
    }
    if (request.pattern == QStringLiteral("@@heg_Triblade") && inquiry
        && inquiry->skill_name == QStringLiteral("heg_Triblade")
        && (inquiry->owner == viewer || inquiry->invoker == viewer)) {
        // The weapon callback owns these exact offered targets and restores the
        // flags after its ask. Never infer this selection from a previous damage.
        QJsonArray targets;
        for (const ServerPlayer *target : m_room.getOtherPlayers(viewer)) {
            if (target->hasFlag(QStringLiteral("TribladeCanBeSelected")))
                targets.append(target->objectName());
        }
        context.insert(QStringLiteral("heg_triblade"), QJsonObject{{"targets", targets}});
    }
    const auto addR25Use = [&](const QString &tagName) {
        QJsonValue use = projectUse(exactTag(tagName));
        // A player-only ask must not inherit an unrelated CurrentUseStruct.
        if ((use.isUndefined() || use.isNull()) && dataIsUse) use = useFromContext();
        if (use.isUndefined() || use.isNull()) use = projectUse(inquiryData);
        if (use.isObject()) putR25(tagName, use);
    };
    const auto addR25Damage = [&](const QString &tagName) {
        QJsonValue damage = projectDamage(exactTag(tagName));
        // CurrentDamageStruct may be stale during DamageCaused/skill-cost asks;
        // only a typed DamageStruct supplied by this question may supplement a tag.
        if ((damage.isUndefined() || damage.isNull()) && dataIsDamage)
            damage = projectDamage(data);
        if (damage.isUndefined() || damage.isNull()) damage = projectDamage(inquiryData);
        if (damage.isObject()) putR25(tagName, damage);
    };
    if (reason == QStringLiteral("heg_zhente")) addR25Use(QStringLiteral("ZhenteUsedata"));
    else if (reason == QStringLiteral("heg_qiao")) addR25Use(QStringLiteral("QiaoUsedata"));
    else if (reason == QStringLiteral("heg_shejian")) addR25Use(QStringLiteral("ShejianUsedata"));
    else if (reason == QStringLiteral("heg_anyong")) addR25Damage(QStringLiteral("AnyongDamagedata"));
    else if (reason == QStringLiteral("heg_zhiman")) addR25Damage(QStringLiteral("zhiman_data"));
    else if (reason == QStringLiteral("heg_fudi")) {
        const QVariant target = exactTag(QStringLiteral("FudiTarget"));
        if (target.canConvert<ServerPlayer *>()) {
            const ServerPlayer *targetPlayer = target.value<ServerPlayer *>();
            if (liveStateRefs(m_room).player(targetPlayer))
                putR25Player(QStringLiteral("FudiTarget"), targetPlayer->objectName());
        }
    } else if (reason == QStringLiteral("heg_fengshix")) {
        QJsonValue use = projectUse(exactTag(QStringLiteral("FengshixUsedata")));
        if (use.isObject()) putR26(QStringLiteral("FengshixUsedata"), use);
    } else if (reason == QStringLiteral("known_both")) {
        const QJsonValue target = context.value(QStringLiteral("player"));
        if (target.isString()) context.insert(QStringLiteral("original_known_both_target"), target);
    } else if (reason == QStringLiteral("jinghe_skill") && inquiry
               && inquiry->skill_name == QStringLiteral("heg_jinghe")
               && inquiry->targets.contains(viewer)) {
        // The recipient may observe the accepted recipients of this very grant.
        // Do not recover a target list from another execution or from choices.
        const auto *execution = m_skillRuntime.findSkillExecution(inquiry->executionID);
        const AIStateRefs refs = liveStateRefs(m_room);
        bool live = execution && !execution->finished && inquiry->invoker
            && refs.player(inquiry->invoker);
        QStringList names;
        for (const ServerPlayer *target : inquiry->targets) {
            live = live && target && refs.player(target);
            if (target) names << target->objectName();
        }
        if (live) putR26(QStringLiteral("JingheTargets"), names.join(QLatin1Char('+')));
    }
}

bool AiDecisionCoordinator::decideSkillInvoke(ServerPlayer *player, const QString &skillName,
                                              const QVariant &data, bool &invoked) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = skillName;
    options.choices << QStringLiteral("yes") << QStringLiteral("no");
    options.optional = true;
    options.defaultChoice = QStringLiteral("no");
    options.hasDefaultChoice = true;
    // Skill frequency is public definition metadata, not an invocation decision.
    // Preserve SmartAI's normalized lookup without leaking native Skill objects.
    QString normalizedSkill = skillName;
    normalizedSkill.replace(QLatin1Char('-'), QLatin1Char('_'));
    const Skill *skill = Sanguosha->getSkill(normalizedSkill);
    options.context.insert(QStringLiteral("skill_frequency"),
                           skill ? static_cast<int>(skill->getFrequency()) : -1);
    AIRequest request = makeChoiceRequest(player, AIRequest::SkillInvoke, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForSkillInvoke"));
    projectDecisionContext(player, data, request);
    AI *ai = player->getAI();
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForSkillInvoke"),
                   [ai, &skillName, &data](const AIRequest &request) {
                       return legacyAnswerResult(request,
                           ai->askForSkillInvoke(skillName, data) ? QStringLiteral("yes")
                                                                  : QString());
                   }, result, audit))
        return false;
    audit.envelope(result);
    // Pass is the refusal; only an explicit "yes" invokes the skill.
    invoked = result.kind == AIResult::Answer
        && result.action.userString == QStringLiteral("yes");
    audit.accept(invoked ? QStringLiteral("yes") : QStringLiteral("no"));
    return true;
}

bool AiDecisionCoordinator::decideChoice(ServerPlayer *player, const QString &skillName,
                                         const QString &choices, const QVariant &data,
                                         QString &answer) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = skillName;
    options.choices = choices.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    AIRequest request = makeChoiceRequest(player, AIRequest::Choice, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForChoice"));
    projectDecisionContext(player, data, request);
    AI *ai = player->getAI();
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForChoice"),
                   [ai, &skillName, &choices, &data](const AIRequest &request) {
                       return legacyAnswerResult(request,
                           ai->askForChoice(skillName, choices, data));
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind != AIResult::Answer || result.action.userString.isEmpty())
        return false; // A refusal leaves the call site's own default in place.
    answer = result.action.userString;
    audit.accept(QStringLiteral("answer"));
    return true;
}

bool AiDecisionCoordinator::decideSuit(ServerPlayer *player, const QString &reason,
                                       Card::Suit &suit) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    for (int index = 0; index < 4; ++index)
        options.choices << Card::Suit2String(Card::AllSuits[index]);
    AIRequest request = makeChoiceRequest(player, AIRequest::Suit, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForSuit"));
    AI *ai = player->getAI();
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForSuit"),
                   [ai, &reason](const AIRequest &request) {
                       return legacyAnswerResult(request, Card::Suit2String(ai->askForSuit(reason)));
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind != AIResult::Answer) return false;
    // Suits cross as their names; an unknown name is refused, never guessed.
    for (int index = 0; index < 4; ++index) {
        if (Card::Suit2String(Card::AllSuits[index]) == result.action.userString) {
            suit = Card::AllSuits[index];
            audit.accept(QStringLiteral("suit"));
            return true;
        }
    }
    return false;
}

bool AiDecisionCoordinator::decideKingdom(ServerPlayer *player, const QString &reason,
                                          const QStringList &kingdoms, QString &answer) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.choices = kingdoms;
    AIRequest request = makeChoiceRequest(player, AIRequest::Kingdom, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForKingdom"));
    AI *ai = player->getAI();
    // The legacy split between askForKingdom and askForChoice is the call site's rule;
    // it is reproduced here so the route change alone cannot alter which one runs.
    const bool useKingdomCallback = reason.isEmpty() || reason.contains(QStringLiteral("gamerule_"));
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForKingdom"),
                   [ai, &reason, &kingdoms, useKingdomCallback](const AIRequest &request) {
                       return legacyAnswerResult(request, useKingdomCallback
                           ? ai->askForKingdom(kingdoms)
                           : ai->askForChoice(reason, kingdoms.join(QStringLiteral("+")), QVariant()));
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind != AIResult::Answer || result.action.userString.isEmpty())
        return false;
    answer = result.action.userString;
    audit.accept(QStringLiteral("kingdom"));
    return true;
}

bool AiDecisionCoordinator::decideGeneral(ServerPlayer *player, const QStringList &generals,
                                          const QString &defaultChoice, const QString &reason,
                                          QString &answer, bool externalOnly,
                                          const QStringList &draftSelected, int draftCount) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.choices = generals;
    options.defaultChoice = defaultChoice;
    options.hasDefaultChoice = !defaultChoice.isEmpty();
    // The offered generals' public definitions, and the shown lord's kingdom.
    QJsonObject catalog;
    QJsonObject pairs;
    QStringList legalNames = generals + draftSelected;
    if (reason == QLatin1String("for_hegemony_pair")) {
        legalNames.clear();
        for (const QString &pair : generals) {
            const QStringList members = pair.split(QLatin1Char('+'));
            pairs.insert(pair, QJsonArray::fromStringList(members));
            legalNames << members;
        }
        options.context.insert(QStringLiteral("general_pairs"), pairs);
    }
    legalNames.removeDuplicates();
    QStringList blindChoices;
    for (const QString &name : legalNames) {
        const General *general = Sanguosha->getGeneral(name);
        QJsonObject row{{"exists", general != nullptr}};
        if (general) {
            row.insert("kingdom", general->getKingdom());
            row.insert("max_hp", general->getMaxHp());
            row.insert("skill_description", general->getSkillDescription(true));
        }
        if (reason == QLatin1String("for_1v1_take") && !general && name.startsWith(QLatin1Char('x')))
            blindChoices << name;
        catalog.insert(name, row);
    }
    options.context.insert("general_catalog", catalog);
    if (!blindChoices.isEmpty())
        options.context.insert(QStringLiteral("draft_blind_choices"), QJsonArray::fromStringList(blindChoices));
    if (reason == QLatin1String("for_1v1_take") || reason == QLatin1String("for_3v3_take"))
        options.context.insert(QStringLiteral("draft_owned"), QJsonArray::fromStringList(player->getSelected()));
    if (draftCount > 0) {
        options.context.insert(QStringLiteral("draft_selected"), QJsonArray::fromStringList(draftSelected));
        options.context.insert(QStringLiteral("draft_count"), draftCount);
        options.context.insert(QStringLiteral("draft_slot"), draftSelected.size() + 1);
    }
    if (Config.EnableHegemony && reason == QStringLiteral("heg_huashen")) {
        // Owner-private souls, public definitions only. The Lua policy decides
        // which supplier to consume; no foreign pile or hidden general is read.
        QJsonObject souls;
        for (const QString &name : player->property("Huashens").toString().split('+', Qt::SkipEmptyParts)) {
            const General *general = Sanguosha->getGeneral(name);
            if (!general) continue;
            QJsonArray skills;
            for (const Skill *skill : general->getVisibleSkillList()) {
                const Skill::Frequency frequency = skill->getFrequency(player);
                if ((frequency != Skill::Frequent && frequency != Skill::NotFrequent)
                    || skill->relateToPlace(true) || skill->relateToPlace(false)
                    || dynamic_cast<const HArraySummon *>(ViewAsSkill::parseViewAsSkill(skill))
                    || skill->objectName() == QStringLiteral("heg_huashen")) continue;
                skills.append(skill->objectName());
            }
            souls.insert(name, skills);
        }
        options.context.insert("huashen_soul_skills", souls);
    }
    const ServerPlayer *lord = m_room.getLord();
    if (lord && lord->getGeneral())
        options.context.insert("lord_general_kingdom", lord->getGeneral()->getKingdom());
    AIRequest request = makeChoiceRequest(player, AIRequest::General, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForGeneral"));
    AI *ai = player->getAI();
    AIResult result;
    if (externalOnly) {
        if (!request.personaProjection || !externalAnswer(player, request, result,
            [&](const AIResult &reply) {
                return reply.kind == AIResult::Answer && generals.contains(reply.action.userString);
            }, &audit)) return false;
        audit.setSource(QStringLiteral("external_agent"));
        audit.envelope(result);
        answer = result.action.userString;
        audit.accept(QStringLiteral("general"));
        return true;
    }
    if (!runAnswer(player, request,
                   QStringLiteral("askForGeneral"),
                   [ai, &generals, &defaultChoice, &reason](const AIRequest &request) {
                       return legacyAnswerResult(request,
                           ai->askForGeneral(generals, defaultChoice, reason));
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind != AIResult::Answer || result.action.userString.isEmpty())
        return false;
    answer = result.action.userString;
    audit.accept(QStringLiteral("general"));
    return true;
}

bool AiDecisionCoordinator::decidePersonaGeneralDraft(ServerPlayer *player, const QStringList &offered,
    const QString &reason, int count, QStringList &selected) const
{
    if (!player || count <= 0 || offered.size() < count) return false;
    const auto endpoint = m_room.externalAgent(player->objectName());
    if (!endpoint || !endpoint->personaEnabled()) return false;
    QStringList remaining = offered;
    remaining.removeDuplicates();
    if (remaining.size() < count) return false;
    QStringList picked;
    while (picked.size() < count) {
        QString answer;
        if (remaining.size() == 1) {
            answer = remaining.first();
        } else if (!decideGeneral(player, remaining, QString(), reason, answer, true, picked, count)) {
            return false;
        }
        if (!remaining.removeOne(answer)) return false;
        picked << answer;
    }
    selected = picked;
    return true;
}

bool AiDecisionCoordinator::decideDiscard(ServerPlayer *player, const QString &reason,
                                          int discardNum, int minNum, bool optional,
                                          bool includeEquip, const QString &pattern,
                                          const QList<int> &candidates, QList<int> &cards) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    // The call site already filtered out jilei and limited cards, so this list is the
    // authoritative candidate set; equips are in it only when the question allows them.
    options.cardIds = candidates;
    options.optional = optional;
    options.minCount = minNum;
    options.maxCount = discardNum;
    options.context = QJsonObject{{"include_equip", includeEquip}, {"pattern", pattern},
                                  {"reason", reason},
                                  {"exchange", player->hasFlag(QStringLiteral("Global_AIDiscardExchanging"))}};
    AIRequest request = makeChoiceRequest(player, AIRequest::Discard, options);
    request.pattern = pattern;
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForDiscard"));
    projectDecisionContext(player, QVariant(), request);
    AI *ai = player->getAI();
    AIResult result;
    bool fromIsolated = false;
    if (!runAnswer(player, request, QStringLiteral("askForDiscard"),
                   [ai, &reason, discardNum, minNum, optional, includeEquip, &pattern]
                   (const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       const QList<int> discarded = ai->askForDiscard(reason, discardNum, minNum,
                           optional, includeEquip, pattern);
                       if (discarded.isEmpty())
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedCardIds = discarded;
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (fromIsolated && result.kind == AIResult::Pass && optional) {
        cards.clear();
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer) return false;
    if (fromIsolated) {
        // Only cards the question offered may come back, in the amount it allows.
        const QSet<int> offered = qsanToSet(candidates);
        QSet<int> seen;
        foreach (const int cardId, result.action.selectedCardIds) {
            if (!offered.contains(cardId) || seen.contains(cardId))
                return false;
            seen.insert(cardId);
        }
        const int picked = result.action.selectedCardIds.size();
        if (picked > discardNum || (picked < minNum && !(optional && picked == 0)))
            return false;
    }
    cards = result.action.selectedCardIds;
    audit.accept(QStringLiteral("discard"));
    return true;
}

bool AiDecisionCoordinator::decideAmazingGrace(ServerPlayer *player, const QList<int> &cardIds,
                                               bool refusable, const QString &reason,
                                               int &cardId) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.cardIds = cardIds;
    options.optional = refusable;
    AIRequest request = makeChoiceRequest(player, AIRequest::AmazingGrace, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForAG"));
    AI *ai = player->getAI();
    AIResult result;
    bool fromIsolated = false;
    int legacyCardId = -1;
    if (!runAnswer(player, request,
                   QStringLiteral("askForAG"),
                   [ai, &cardIds, refusable, &reason, &legacyCardId](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       const int chosen = ai->askForAG(cardIds, refusable, reason);
                       legacyCardId = chosen;
                       if (chosen < 0)
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedCardIds << chosen;
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (!fromIsolated) {
        if (legacyCardId < 0) return false;
        cardId = legacyCardId;
        audit.accept(QStringLiteral("card"));
        return true;
    }
    if (result.kind == AIResult::Pass && refusable) {
        cardId = -1;
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer || result.action.selectedCardIds.size() != 1)
        return false;
    if (!cardIds.contains(result.action.selectedCardIds.first()))
        return false;
    cardId = result.action.selectedCardIds.first();
    audit.accept(QStringLiteral("card"));
    return true;
}

bool AiDecisionCoordinator::decideCardChosen(ServerPlayer *player, ServerPlayer *who,
                                             const QString &flags, const QString &reason,
                                             Card::HandlingMethod method, int &cardId,
                                             const QList<int> &disabledIds, bool canCancel) const
{
    if (!player || !player->getAI() || !who) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.optional = canCancel;
    // Public zones and viewer-visible hand members may be offered below. Hidden
    // hand identities stay out of both metadata and the candidate set.
    options.playerNames << who->objectName();
    options.choices << flags;
    AIRequest request = makeChoiceRequest(player, AIRequest::CardChosen, options);
    request.handlingMethod = method;
    // A face-down hand is not an enumerable set of card identities. Offer only
    // visible members of the requested zones and say when the set is incomplete.
    request.choiceOptions.candidatesComplete = true;
    request.choiceOptions.context = QJsonObject{{"target", who->objectName()},
        {"who", who->objectName()}, {"flags", flags}, {"method", int(method)}, {"reason", reason}};
    projectDecisionContext(player, QVariant(), request);
    const AIPlayerView *targetView = who == player ? &request.worldView.self : nullptr;
    if (!targetView) {
        for (const AIPlayerView &view : request.worldView.players) {
            if (view.objectName == who->objectName()) { targetView = &view; break; }
        }
    }
    QSet<int> disclosedCardIds;
    if (targetView) {
        QList<AICardView> visible;
        if (flags.contains(QLatin1Char('e'))) visible << targetView->equips;
        if (flags.contains(QLatin1Char('j'))) visible << targetView->judgingArea;
        if (flags.contains(QLatin1Char('h'))) {
            visible << (who == player ? request.worldView.handCards : targetView->knownCards);
            if (!targetView->handVisible) request.choiceOptions.candidatesComplete = false;
        }
        for (const AICardView &card : visible) {
            disclosedCardIds.insert(card.effectiveId);
            if (disabledIds.contains(card.effectiveId)) continue;
            if (method == Card::MethodDiscard && !player->canDiscard(who, card.effectiveId)) continue;
            if (method == Card::MethodGet && !player->canGet(who, card.effectiveId)) continue;
            request.choiceOptions.cardIds << card.effectiveId;
            request.choiceOptions.cards << card;
        }
    } else {
        request.choiceOptions.candidatesComplete = false;
    }
    // Opaque ordered domains let isolated policy sample face-down hands without
    // receiving identities. Keep Original's full-domain order distinct from the
    // generic legal domain; both are rechecked against this exact request below.
    QJsonObject randomChoices;
    for (const QString &zone : {QStringLiteral("h"), QStringLiteral("e"), QStringLiteral("j"),
             QStringLiteral("he"), QStringLiteral("hj"), QStringLiteral("ej"), QStringLiteral("hej")}) {
        bool subset = true;
        for (QChar c : zone) if (!flags.contains(c)) subset = false;
        if (!subset) continue;
        QList<int> full, legal;
        for (const Card *card : who->getCards(zone)) {
            const int id = card->getEffectiveId();
            full << id;
            // Prior opaque picks stay native; do not disclose disabled IDs.
            if (disabledIds.contains(id)) continue;
            if (method == Card::MethodDiscard && !player->canDiscard(who, id)) continue;
            if (method == Card::MethodGet && !player->canGet(who, id)) continue;
            legal << id;
        }
        for (bool original : {false, true}) {
            const QString key = original ? "original:" + zone : zone;
            const QString token = QStringLiteral("card-choice/%1/%2").arg(request.decisionId).arg(key);
            const QList<int> &domain = original ? full : legal;
            request.opaqueCardDomains.insert(token, domain);
            QJsonObject visibleIndices;
            for (int index = 0; index < domain.size(); ++index)
                if (disclosedCardIds.contains(domain.at(index)))
                    visibleIndices.insert(QString::number(domain.at(index)), index + 1);
            randomChoices.insert(key, QJsonObject{{"token", token}, {"count", domain.size()},
                {"complete", true}, {"original_full_domain", original}, {"visible_card_indices", visibleIndices}});
        }
    }
    request.choiceOptions.context.insert("random_card_choices", randomChoices);
    if (request.personaProjection && targetView && flags.contains(QLatin1Char('h'))) {
        QList<int> hidden;
        for (const Card *card : who->getCards(QStringLiteral("h"))) {
            const int id = card->getEffectiveId();
            if (disclosedCardIds.contains(id) || disabledIds.contains(id)) continue;
            if (method == Card::MethodDiscard && !player->canDiscard(who, id)) continue;
            if (method == Card::MethodGet && !player->canGet(who, id)) continue;
            hidden << id;
        }
        if (!hidden.isEmpty()) {
            request.personaHiddenCardToken = QStringLiteral("blind-card/%1").arg(request.decisionId);
            request.opaqueCardDomains.insert(request.personaHiddenCardToken, hidden);
            request.choiceOptions.context.insert(QStringLiteral("hidden_card_choice"), QJsonObject{
                {"token", request.personaHiddenCardToken}, {"count", hidden.size()}});
        }
        request.choiceOptions.candidatesComplete = true;
    }
    if (request.personaProjection && std::any_of(flags.cbegin(), flags.cend(),
        [](QChar zone) { return zone != QLatin1Char('h') && zone != QLatin1Char('e') && zone != QLatin1Char('j'); }))
        request.choiceOptions.candidatesComplete = false;
    AI *ai = player->getAI();
    AIResult result;
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForCardChosen"));
    bool fromIsolated = false;
    int legacyCardId = -1;
    if (!runAnswer(player, request, QStringLiteral("askForCardChosen"),
                   [ai, who, &flags, &reason, method, &legacyCardId](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       const int chosen = ai->askForCardChosen(who, flags, reason, method);
                       legacyCardId = chosen;
                       if (chosen < 0)
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedCardIds << chosen;
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (!fromIsolated) {
        if (legacyCardId < 0) return false;
        cardId = legacyCardId;
        audit.accept(QStringLiteral("card"));
        return true;
    }
    if (result.kind == AIResult::Pass && canCancel) {
        cardId = -1;
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer) return false;
    if (!result.randomCardToken.isEmpty()) {
        const auto domain = request.opaqueCardDomains.constFind(result.randomCardToken);
        if (domain == request.opaqueCardDomains.cend() || !result.action.selectedCardIds.isEmpty()
            || result.randomCardIndex < 1 || result.randomCardIndex > domain->size()) return false;
        const int index = result.randomCardToken == request.personaHiddenCardToken
            ? qsanRandomBounded(domain->size()) : result.randomCardIndex - 1;
        cardId = domain->at(index);
        bool stillOwned = false;
        for (const Card *card : who->getCards(flags)) if (card->getEffectiveId() == cardId) stillOwned = true;
        if (!stillOwned) return false;
    } else {
        if (result.action.selectedCardIds.size() != 1) return false;
        cardId = result.action.selectedCardIds.first();
        if (!request.choiceOptions.cardIds.contains(cardId)) return false;
    }
    if (disabledIds.contains(cardId)) return false;
    if (method == Card::MethodDiscard && !player->canDiscard(who, cardId)) return false;
    if (method == Card::MethodGet && !player->canGet(who, cardId)) return false;
    audit.accept(QStringLiteral("card"));
    return true;
}

bool AiDecisionCoordinator::decideYiji(ServerPlayer *player, const QList<int> &cards,
                                       const QString &reason,
                                       const QList<ServerPlayer *> &candidates,
                                       ServerPlayer *&target, int &cardId) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.cardIds = cards;
    foreach (ServerPlayer *candidate, candidates) {
        if (candidate)
            options.playerNames << candidate->objectName();
    }
    options.optional = true;
    AIRequest request = makeChoiceRequest(player, AIRequest::Yiji, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForYiji"));
    AI *ai = player->getAI();
    AIResult result;
    bool fromIsolated = false;
    ServerPlayer *legacyReceiver = nullptr;
    int legacyCardId = -1;
    if (!runAnswer(player, request,
                   QStringLiteral("askForYiji"),
                   [ai, &cards, &reason, &legacyReceiver, &legacyCardId](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       ServerPlayer *receiver = ai->askForYiji(cards, reason, legacyCardId);
                       legacyReceiver = receiver;
                       if (!receiver || legacyCardId < 0)
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedCardIds << legacyCardId;
                       legacyResult.action.selectedTargetNames << receiver->objectName();
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (!fromIsolated) {
        if (!legacyReceiver || legacyCardId < 0) return false;
        target = legacyReceiver;
        cardId = legacyCardId;
        audit.accept(QStringLiteral("card"));
        return true;
    }
    if (result.kind == AIResult::Pass) {
        target = nullptr;
        cardId = -1;
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer || result.action.selectedCardIds.size() != 1
        || result.action.selectedTargetNames.size() != 1)
        return false;
    if (!cards.contains(result.action.selectedCardIds.first()))
        return false;
    // The receiver is resolved inside the offered list, never by a Room-wide lookup.
    foreach (ServerPlayer *candidate, candidates) {
        if (candidate && candidate->objectName() == result.action.selectedTargetNames.first()) {
            target = candidate;
            cardId = result.action.selectedCardIds.first();
            audit.accept(QStringLiteral("card"));
            return true;
        }
    }
    return false;
}

bool AiDecisionCoordinator::decidePlayerChosen(ServerPlayer *player,
                                               const QList<ServerPlayer *> &targets,
                                               const QString &reason,
                                               ServerPlayer *&choice, bool optional) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    options.optional = optional;
    foreach (ServerPlayer *target, targets) {
        if (target)
            options.playerNames << target->objectName();
    }
    AIRequest request = makeChoiceRequest(player, AIRequest::PlayerChosen, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForPlayerChosen"));
    projectDecisionContext(player, QVariant(), request);
    AI *ai = player->getAI();
    AIResult result;
    bool fromIsolated = false;
    ServerPlayer *legacyChoice = nullptr;
    if (!runAnswer(player, request,
                   QStringLiteral("askForPlayerChosen"),
                   [ai, &targets, &reason, &legacyChoice](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       ServerPlayer *chosen = ai->askForPlayerChosen(targets, reason);
                       legacyChoice = chosen;
                       if (!chosen)
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedTargetNames << chosen->objectName();
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (!fromIsolated) {
        if (!legacyChoice) return false;
        choice = legacyChoice;
        audit.accept(QStringLiteral("player"));
        return true;
    }
    if (result.kind == AIResult::Pass && optional) {
        choice = nullptr;
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer || result.action.selectedTargetNames.size() != 1)
        return false;
    foreach (ServerPlayer *target, targets) {
        if (target && target->objectName() == result.action.selectedTargetNames.first()) {
            choice = target;
            audit.accept(QStringLiteral("player"));
            return true;
        }
    }
    return false;
}

bool AiDecisionCoordinator::decidePlayersChosen(ServerPlayer *player,
                                                const QList<ServerPlayer *> &targets,
                                                const QString &reason, int maxNum, int minNum,
                                                QList<ServerPlayer *> &chosen) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = reason;
    foreach (ServerPlayer *target, targets) {
        if (target)
            options.playerNames << target->objectName();
    }
    options.minCount = minNum;
    options.maxCount = maxNum;
    options.optional = minNum <= 0;
    AIRequest request = makeChoiceRequest(player, AIRequest::PlayersChosen, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForPlayersChosen"));
    projectDecisionContext(player, QVariant(), request);
    AI *ai = player->getAI();
    AIResult result;
    bool fromIsolated = false;
    QList<ServerPlayer *> legacyPicked;
    if (!runAnswer(player, request,
                   QStringLiteral("askForPlayersChosen"),
                   [ai, &targets, &reason, maxNum, minNum, &legacyPicked](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       const QList<ServerPlayer *> picked = ai->askForPlayersChosen(targets,
                           reason, maxNum, minNum);
                       legacyPicked = picked;
                       if (picked.isEmpty())
                           return legacyResult;
                       legacyResult.kind = AIResult::Answer;
                       foreach (ServerPlayer *target, picked) {
                           if (target)
                               legacyResult.action.selectedTargetNames << target->objectName();
                       }
                       return legacyResult;
                   }, result, audit, &fromIsolated))
        return false;
    audit.envelope(result);
    if (!fromIsolated) {
        if (legacyPicked.isEmpty()) return false;
        chosen = legacyPicked;
        return true;
    }
    if (result.kind == AIResult::Pass && minNum <= 0) {
        // Callers may prefill this list with every candidate. A deliberate decline
        // must clear it, rather than leave that default looking like an AI choice.
        chosen.clear();
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer) return false;
    QList<ServerPlayer *> picked;
    QHash<QString, ServerPlayer *> offered;
    for (ServerPlayer *target : targets)
        if (target) offered.insert(target->objectName(), target);
    QSet<QString> seen;
    foreach (const QString &name, result.action.selectedTargetNames) {
        ServerPlayer *match = offered.value(name, nullptr);
        if (!match || seen.contains(name))
            return false; // Unknown or repeated targets are refused, not trimmed.
        seen.insert(name);
        picked << match;
    }
    if (picked.size() > maxNum || picked.size() < minNum)
        return false;
    chosen = picked;
    audit.accept(QStringLiteral("players"));
    return true;
}

bool AiDecisionCoordinator::decideGuanxing(ServerPlayer *player, const QList<int> &cards,
                                           int guanxingType, QList<int> &up,
                                           QList<int> &bottom) const
{
    if (!player || !player->getAI()) return false;
    AIChoiceOptions options;
    options.reason = QStringLiteral("guanxing");
    options.question = QStringLiteral("askForGuanxing");
    options.cardIds = cards;
    options.minCount = 0;
    options.maxCount = cards.size();
    options.defaultChoice = QString::number(guanxingType);
    options.hasDefaultChoice = true;
    AIRequest request = makeChoiceRequest(player, AIRequest::Guanxing, options);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForGuanxing"));
    AI *ai = player->getAI();
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForGuanxing"),
                   [ai, &cards, guanxingType](const AIRequest &legacyRequest) {
                       AIResult legacyResult;
                       legacyResult.decisionId = legacyRequest.decisionId;
                       legacyResult.stateRevision = legacyRequest.stateRevision;
                       legacyResult.handled = true;
                       QList<int> legacyUp, legacyBottom;
                       ai->askForGuanxing(cards, legacyUp, legacyBottom, guanxingType);
                       legacyResult.kind = AIResult::Answer;
                       legacyResult.action.selectedCardIds = legacyUp;
                       legacyResult.action.bottomCardIds = legacyBottom;
                       return legacyResult;
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind != AIResult::Answer) return false;
    // Both piles together must be exactly the cards the question offered, in some order.
    QList<int> seen = result.action.selectedCardIds;
    seen << result.action.bottomCardIds;
    if (seen.size() != cards.size())
        return false;
    const QSet<int> expected = qsanToSet(cards);
    const QSet<int> actual = qsanToSet(seen);
    if (actual.size() != seen.size() || actual != expected) return false;
    up = result.action.selectedCardIds;
    bottom = result.action.bottomCardIds;
    audit.accept(QStringLiteral("guanxing"));
    return true;
}

bool AiDecisionCoordinator::decideTriggerOrder(ServerPlayer *player, const QString &reason,
                                               const QStringList &candidates,
                                               QMap<ServerPlayer *, QStringList> &skills,
                                               bool optional, const QVariant &data,
                                               QString &answer) const
{
    if (!player || !player->getAI()) return false;
    // Initial dealing emits many nested trigger menus. Use the established
    // SmartAI policy here without constructing a snapshot/isolated facade for
    // each menu. The caller still normalizes candidates and gates hidden skills.
    if (const RoomThread *thread = m_room.getThread()) {
        for (const EventTriplet &event : *thread->getEventStack()) {
            if (event.event() == GameReady && !Config.EnableHegemony
                && !m_room.externalAgent(player->objectName())) {
                static const bool probe = qEnvironmentVariableIntValue("QSAN_AI_WV_PROBE") > 0;
                if (probe) qInfo() << "[AI_WV] trigger_order startup_legacy choices="
                                   << candidates.size() << "optional=" << optional;
                answer = player->getAI()->askForTriggerOrder(reason, skills, optional, data);
                return true;
            }
        }
    }
    AIChoiceOptions options;
    options.reason = reason;
    options.choices = candidates;
    options.optional = optional;
    AIRequest request = makeChoiceRequest(player, AIRequest::TriggerOrder, options);
    if (request.personaProjection) projectDecisionContext(player, data, request);
    AiDecisionAudit audit(m_room, player, request, QStringLiteral("askForTriggerOrder"));
    AI *ai = player->getAI();
    AIResult result;
    if (!runAnswer(player, request,
                   QStringLiteral("askForTriggerOrder"),
                   [ai, &reason, &skills, optional, &data](const AIRequest &legacyRequest) {
                       return legacyAnswerResult(legacyRequest,
                           ai->askForTriggerOrder(reason, skills, optional, data));
                   }, result, audit))
        return false;
    audit.envelope(result);
    if (result.kind == AIResult::Pass && optional) {
        answer = QStringLiteral("cancel");
        audit.accept(QStringLiteral("pass"));
        return true;
    }
    if (result.kind != AIResult::Answer || result.action.userString.isEmpty())
        return false;
    // The call site normalizes the skill/owner spelling, so the string passes through.
    answer = result.action.userString;
    audit.accept(QStringLiteral("trigger_order"));
    return true;
}

const Card *AiDecisionCoordinator::decideResponse(ServerPlayer *player, const AIRequest &request,
                                                  const QString &callbackName,
                                                  const LegacyCard &legacy) const
{
    if (!player || !player->getAI()) return nullptr;
    AiDecisionAudit audit(m_room, player, request, callbackName);
    AIResult externalResult;
    const Card *externalCard = nullptr;
    if (externalAnswer(player, request, externalResult, [&](const AIResult &answer) {
            if (answer.kind == AIResult::Pass) return request.choiceOptions.optional;
            externalCard = responseCard(player, request, answer);
            return externalCard != nullptr;
        }, &audit)) {
        audit.setSource(QStringLiteral("external_agent"));
        audit.accept(externalResult.kind == AIResult::Pass
            ? QStringLiteral("pass") : QStringLiteral("card"));
        return externalCard;
    }
    if (Config.EnableHegemony) {
        const AiRoute strictRoute = Config.EnableAI
            ? m_room.roomRuntime()->ai().routes().routeFor(
                request.kind, callbackName, request.choiceOptions.reason)
            : AiRouteLegacyDirect;
        audit.setSource(QStringLiteral("isolated"));
        if (strictRoute != AiRouteIsolated) {
            audit.reject(QStringLiteral("strict_route_not_isolated"));
            return nullptr;
        }
        AIRequest isolated = request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        const AIResult result = decideIsolatedContained(player, isolated, faultContained);
        audit.envelope(result);
        if (faultContained) {
            audit.reject(result.errorCode.isEmpty()
                ? QStringLiteral("isolated_fault_contained") : result.errorCode);
            return nullptr;
        }
        if (result.handled && result.errorCode.isEmpty() && result.kind == AIResult::Pass
            && request.choiceOptions.optional && result.decisionId == request.decisionId
            && result.stateRevision == request.stateRevision
            && request.stateRevision == m_room.roomRuntime()->stateRevision()) {
            audit.accept(QStringLiteral("pass"));
            return nullptr;
        }
        const Card *answered = responseCard(player, request, result);
        if (answered) {
            audit.accept(QStringLiteral("card"));
            return answered;
        }
        audit.reject(QStringLiteral("authority_rejected"));
        return nullptr;
    }
    if (m_room.externalAgent(player->objectName())) {
        if (audit.traceSource() != QLatin1String("native_local"))
            audit.setSource(QStringLiteral("native_fallback"));
        QElapsedTimer nativeTimer;
        nativeTimer.start();
        const Card *card = legacy();
        logExternalNativeDuration(player, request, nativeTimer);
        audit.accept(card ? QStringLiteral("card") : QStringLiteral("pass"));
        return card;
    }
    const AiRoute route = Config.EnableAI
        ? m_room.roomRuntime()->ai().routes().routeFor(
            request.kind, callbackName, request.choiceOptions.reason)
        : AiRouteLegacyDirect;
    if (route == AiRouteIsolated) {
        audit.setSource(QStringLiteral("isolated"));
        AIRequest isolated = request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        const AIResult result = decideIsolatedContained(player, isolated, faultContained);
        if (faultContained) {
            audit.reject(result.errorCode.isEmpty() ? QStringLiteral("isolated_fault_contained") : result.errorCode);
            return nullptr;
        }
        // A deliberate, current decline is an isolated decision. The fault guard
        // below must never override it or count as successful isolated coverage.
        if (result.handled && result.errorCode.isEmpty() && result.kind == AIResult::Pass
            && request.choiceOptions.optional && result.decisionId == request.decisionId
            && result.stateRevision == request.stateRevision
            && request.stateRevision == m_room.roomRuntime()->stateRevision()) {
            audit.accept(QStringLiteral("pass"));
            return nullptr;
        }
        const Card *answered = responseCard(player, request, result);
        if (answered) {
            audit.accept(QStringLiteral("card"));
            return answered;
        }
        audit.reject(result.errorCode.isEmpty() ? QStringLiteral("authority_rejected") : result.errorCode);
        // Fault containment only: unhandled/stale/invalid answers are isolated
        // failures. Keeping the legacy pointer here does not complete that decision.
    }
    audit.setSource(route == AiRouteIsolated ? QStringLiteral("native_fallback")
                                             : QStringLiteral("native_local"));
    const Card *fallback = legacy();
    audit.accept(fallback ? QStringLiteral("card") : QStringLiteral("pass"));
    return fallback;
}

const Card *AiDecisionCoordinator::responseCard(ServerPlayer *player, const AIRequest &request,
                                                const AIResult &result) const
{
    if (!player || !result.handled || !result.errorCode.isEmpty()) return nullptr;
    if (request.kind != AIRequest::RespondCard || result.kind != AIResult::Answer
        || !result.action.selectedTargetNames.isEmpty()
        || !result.action.bottomCardIds.isEmpty()
        || !result.action.userString.isEmpty() || !result.action.legacyCardString.isEmpty()
        || result.action.useCardId >= 0)
        return nullptr;
    if (result.decisionId != request.decisionId
        || result.stateRevision != request.stateRevision
        || request.stateRevision != m_room.roomRuntime()->stateRevision())
        return nullptr;
    QString pattern = request.pattern;
    if (pattern.endsWith(QLatin1Char('!'))) pattern.chop(1);
    if (result.action.hasCardSpec) {
        if (!result.action.selectedCardIds.isEmpty()
            || request.choiceOptions.question == QStringLiteral("askForCardShow")
            || request.choiceOptions.question == QStringLiteral("askForPindian")) return nullptr;
        Card *card = buildSpecCard(player, request, result.action.cardSpec);
        if (!card) return nullptr;
        // An issued @@skill ticket was built by that skill's canActivate and
        // createCard for this exact request. Its product is not a card pattern.
        if (player->isCardLimited(card, request.handlingMethod)
            || (!pattern.isEmpty() && !request.pattern.startsWith(QLatin1String("@@"))
                && !Sanguosha->matchPattern(pattern, player, card))) {
            card->deleteLater();
            return nullptr;
        }
        // The response API returns a raw pointer. Queue reclamation without a drain
        // so the caller can first acquire its CardResponseStruct lease. Existing
        // decision/turn scopes reclaim it at the next safe point.
        CardLifetimeManager &lifetime = globalCardLifetimeManager();
        if (lifetime.mode() == CardLifetimeMode::ObserveOnly)
            card->deleteLater(); // ObserveOnly requires the ordinary QObject queue.
        else
            lifetime.requestNativeDelete(card);
        return card;
    }
    if (result.action.selectedCardIds.size() != 1) return nullptr;
    const int cardId = result.action.selectedCardIds.first();
    if (!request.choiceOptions.cardIds.contains(cardId)) return nullptr;
    // Room accepts a hand-pile card as a response exactly like a hand card.
    if (!player->handCards().contains(cardId) && !player->getHandPile().contains(cardId)) {
        bool equipped = false;
        foreach (const Card *equip, player->getEquips()) {
            if (equip && equip->getEffectiveId() == cardId) {
                equipped = true;
                break;
            }
        }
        if (!equipped)
            return nullptr;
    }
    const Card *card = Sanguosha->getCard(cardId);
    if (!card || player->isCardLimited(card, request.handlingMethod)) return nullptr;
    if (!pattern.isEmpty() && !Sanguosha->matchPattern(pattern, player, card)) return nullptr;
    return card;
}

AIRequest AiDecisionCoordinator::makeResponseRequest(ServerPlayer *player,
                                                     const QString &question,
                                                     const QString &reason,
                                                     const QString &pattern,
                                                     const QString &prompt,
                                                     Card::HandlingMethod method) const
{
    AIChoiceOptions options;
    options.question = question;
    options.reason = reason;
    options.optional = question != QStringLiteral("askForCardShow")
        && question != QStringLiteral("askForPindian");
    // Build candidates with the actual question, not a late-overwritten empty pattern.
    AIRequest request = makeRequest(player, AIRequest::RespondCard,
        method == Card::MethodUse ? CardUseStruct::CARD_USE_REASON_RESPONSE_USE
                                 : CardUseStruct::CARD_USE_REASON_RESPONSE,
        pattern, prompt, method, question == QLatin1String("askForSinglePeach"), nullptr,
        question == QLatin1String("askForNullification"));
    // Both physical cards and issued conversion tickets can answer a response.
    // Showing and pindian intentionally retain their physical-only contract.
    const bool physicalOnly = question == QStringLiteral("askForCardShow")
        || question == QStringLiteral("askForPindian");
    options.candidatesComplete = physicalOnly
        || (request.conversionsEnumerated
            && (!request.personaProjection || request.stagedActionsComplete));
    QList<int> hand = player ? player->handCards() : QList<int>();
    // A response may also take a hand-pile card, as Room accepts it; showing and
    // pindian take the hand only.
    if (player && !physicalOnly) hand << player->getHandPile();
    const QSet<int> handSet = qsanToSet(hand);
    for (const AICardCandidateView &candidate : request.cardCandidates) {
        // Showing/pindian/physical responses choose the viewer's hand. Equipment is
        // still available as a conversion cost, never as an arbitrary shown card.
        if (!candidate.available || candidate.limited || !handSet.contains(candidate.cardId)) continue;
        const Card *card = Sanguosha->getCard(candidate.cardId);
        if (!card) { options.candidatesComplete = false; continue; }
        options.cardIds << candidate.cardId;
        options.cards << makeAICardView(card);
    }
    request.choiceOptions = options;
    return request;
}

const Card *AiDecisionCoordinator::decideResponseCard(ServerPlayer *player,
                                                      const QString &pattern,
                                                      const QString &prompt,
                                                      const QVariant &data,
                                                      Card::HandlingMethod method) const
{
    if (!player || !player->getAI()) return nullptr;
    AI *ai = player->getAI();
    AIRequest request = makeResponseRequest(player, QStringLiteral("askForCard"),
                                            pattern, pattern, prompt, method);
    projectDecisionContext(player, data, request);
    // SmartAI reads this data as a CardEffect (data:toCardEffect()); other data is a
    // known absence of one, not an unprojected effect.
    request.choiceOptions.context.insert(QStringLiteral("effect_present"),
                                         data.canConvert<CardEffectStruct>());
    return decideResponse(player, request,
        QStringLiteral("askForCard"),
        [ai, &pattern, &prompt, &data, method]() {
            return ai->askForCard(pattern, prompt, data, method);
        });
}

const Card *AiDecisionCoordinator::decideNullification(ServerPlayer *player, const Card *trick,
                                                       ServerPlayer *from, ServerPlayer *to,
                                                       bool positive) const
{
    if (!player || !player->getAI()) return nullptr;
    AI *ai = player->getAI();
    // The caller already ran TrickCardCanceling and shuffled the complete
    // responder list. Read current custody here, before creating an AI request.
    if (Config.EnableAI && !Config.EnableHegemony && !ServerInfo.EnableHegemony
        && !player->isOnline() && !m_room.externalAgent(player->objectName())
        && m_room.roomRuntime()->ai().routes().routeFor(AIRequest::RespondCard,
            QStringLiteral("askForNullification"), QStringLiteral("nullification")) == AiRouteIsolated
        && cannotUseNullification(player)) {
        if (qEnvironmentVariableIntValue("QSAN_10P_LAG_PROBE") == 1)
            qInfo().noquote() << "[AI_NULLIFICATION_PREFILTER]" << player->objectName()
                << (trick ? trick->objectName() : QString());
        return nullptr;
    }
    AIRequest request = makeResponseRequest(player, QStringLiteral("askForNullification"),
                                            QStringLiteral("nullification"),
                                            QStringLiteral("nullification"), QString(),
                                            Card::MethodUse);
    // Only names cross: the trick and its endpoints are identified, never handed over.
    if (trick)
        request.choiceOptions.choices << trick->objectName();
    if (from)
        request.choiceOptions.playerNames << from->objectName();
    if (to)
        request.choiceOptions.playerNames << to->objectName();
    request.choiceOptions.context = QJsonObject{
        {"from", from ? from->objectName() : QString()},
        {"to", to ? to->objectName() : QString()},
        {"card_name", trick ? trick->objectName() : QString()},
        {"card", publicDecisionCard(trick)},
        {"positive", positive}};
    request.choiceOptions.defaultChoice = positive ? QStringLiteral("positive")
                                                   : QStringLiteral("negative");
    request.choiceOptions.hasDefaultChoice = true;
    // _askForNullification supplies these exact endpoints while the response
    // is live.  Keep the typed effect in the request so Hegemony projections
    // can join it to UseHistory without reading a generic private tag dump.
    CardEffectStruct effect;
    effect.card = trick;
    effect.from = from;
    effect.to = to;
    effect.nullified = positive;
    projectDecisionContext(player, QVariant::fromValue(effect), request);
    return decideResponse(player, request, QStringLiteral("askForNullification"),
        [ai, trick, from, to, positive]() {
            return ai->askForNullification(trick, from, to, positive);
        });
}

const Card *AiDecisionCoordinator::decideCardShow(ServerPlayer *player, ServerPlayer *requestor,
                                                  const QString &reason) const
{
    if (!player || !player->getAI()) return nullptr;
    AI *ai = player->getAI();
    AIRequest request = makeResponseRequest(player, QStringLiteral("askForCardShow"), reason, QString(),
                                            QString(), Card::MethodNone);
    if (requestor)
        request.choiceOptions.playerNames << requestor->objectName();
    return decideResponse(player, request, QStringLiteral("askForCardShow"),
        [ai, requestor, &reason]() { return ai->askForCardShow(requestor, reason); });
}

const Card *AiDecisionCoordinator::decidePindian(ServerPlayer *player, ServerPlayer *requestor,
                                                 const QString &reason) const
{
    if (!player || !player->getAI()) return nullptr;
    AI *ai = player->getAI();
    AIRequest request = makeResponseRequest(player, QStringLiteral("askForPindian"), reason, QString(),
                                            QString(), Card::MethodPindian);
    if (requestor)
        request.choiceOptions.playerNames << requestor->objectName();
    return decideResponse(player, request, QStringLiteral("askForPindian"),
        [ai, requestor, &reason]() { return ai->askForPindian(requestor, reason); });
}

void AiDecisionCoordinator::rememberRescueMaterials(ServerPlayer *player, const AIRequest &request) const
{
    const auto endpoint = m_room.externalAgent(player->objectName());
    if (!endpoint || !endpoint->hasCharacterPlaybook(player->getGeneralName())
        || !request.choiceOptions.candidatesComplete
        || !request.stagedActionsComplete || request.choiceOptions.playerNames.size() != 1
        || request.stateRevision != m_room.roomRuntime()->stateRevision())
        return;

    QList<RescueMaterialWitness> witnesses;
    const auto owned = request.worldView.handCards + request.worldView.self.equips;
    for (const auto &conversion : request.cardConversions) {
        if (!conversion.available || !conversion.matchesResponsePattern || conversion.costCount != 0
            || !conversion.activationQuotaAvailable || !conversion.sourceQuotaAvailable
            || conversion.equipmentActivation || conversion.producedCard.objectName != QLatin1String("peach")
            || conversion.subcardIds.size() != 1 || conversion.subcardIds != conversion.activationCardIds)
            continue;
        for (const auto &material : owned) {
            if (material.cardId != conversion.subcardIds.first()) continue;
            witnesses.append(RescueMaterialWitness{material.cardId, material.objectName, material.suit,
                material.number, conversion.activationRef, conversion.sourceRef});
            break;
        }
    }
    m_rescueMaterialWitnesses.insert(player->objectName(), RescueMaterialHistory{
        m_room.statisticsRootMatchId(), m_room.statisticsGeneration(), witnesses});
}

void AiDecisionCoordinator::projectPriorRescueMaterials(ServerPlayer *player, AIRequest &request) const
{
    const auto entry = m_rescueMaterialWitnesses.constFind(player->objectName());
    if (entry == m_rescueMaterialWitnesses.cend()
        || entry->matchId != m_room.statisticsRootMatchId()
        || entry->generation != m_room.statisticsGeneration())
        return;

    const auto owned = request.worldView.handCards + request.worldView.self.equips;
    for (const auto &witness : entry->candidates) {
        const Player::Place place = m_room.getCardPlace(witness.cardId);
        if (request.priorRescueMaterialIds.contains(witness.cardId)
            || m_room.getCardOwner(witness.cardId) != player
            || (place != Player::PlaceHand && place != Player::PlaceEquip)
            || !player->hasSkillInstance(witness.activationRef.key.skillName, witness.activationRef.key.instanceID)
            || player->isSkillInvalid(witness.activationRef.key.skillName, witness.activationRef.key.instanceID)
            || m_skillRuntime.resolveSkillInstanceRootRef(witness.activationRef) != witness.sourceRef)
            continue;
        for (const auto &material : owned) {
            if (material.cardId != witness.cardId || !material.ownerStateKnown || material.usingCard
                || material.objectName != witness.cardName || material.suit != witness.suit
                || material.number != witness.number)
                continue;
            request.priorRescueMaterialIds << witness.cardId;
            break;
        }
    }
}

const Card *AiDecisionCoordinator::decideSinglePeach(ServerPlayer *player,
                                                     ServerPlayer *dying) const
{
    if (!player || !player->getAI()) return nullptr;
    AI *ai = player->getAI();
    AIRequest request = makeResponseRequest(player, QStringLiteral("askForSinglePeach"),
                                            QStringLiteral("single_peach"),
                                            player == dying
                                                ? QStringLiteral("peach+analeptic")
                                                : QStringLiteral("peach"),
                                            QString(), Card::MethodUse);
    if (dying && liveStateRefs(m_room).player(dying)) {
        request.choiceOptions.playerNames << dying->objectName();
        // The request knows who is dying, but does not carry a DyingStruct's
        // damage pointer. Project the live room damage separately, never invent it.
        request.choiceOptions.context.insert(QStringLiteral("dying"),
                                             QJsonObject{{"who", dying->objectName()}});
    }
    projectDecisionContext(player, QVariant(), request);
    rememberRescueMaterials(player, request);
    return decideResponse(player, request, QStringLiteral("askForSinglePeach"),
        [ai, dying]() { return ai->askForSinglePeach(dying); });
}

bool AiDecisionCoordinator::aiCardUseIsLegal(ServerPlayer *player, const AIRequest &request,
                                             const CardUseStruct &candidate) const
{
    if (!candidate.card) return true;
    if (player->isCardLimited(candidate.card, request.handlingMethod)) return false;
    if (request.kind == AIRequest::Activate && !candidate.card->isAvailable(player)) return false;
    if (request.kind == AIRequest::UseCard && !candidate.hasSkillActivationRequest) {
        QString pattern = request.pattern;
        if (pattern.endsWith(QLatin1Char('!'))) pattern.chop(1);
        // "@"/"@@skill" prompts name a skill, not a CardPattern: matchPattern has no
        // entry for them and always says no. The response paths skip them the same way
        // (player-decision-service.cpp askForUseCard, card-use-service.cpp resolveCardUse).
        if (!pattern.isEmpty() && !pattern.startsWith(QLatin1Char('@'))
            && !Sanguosha->matchPattern(pattern, player, candidate.card))
            return false;
    }
    QList<const Player *> targets;
    for (const auto *target : candidate.to) {
        if (!target || m_room.isProhibited(player, target, candidate.card, targets)
            || !candidate.card->targetFilter(targets, target, player)) return false;
        targets << target;
    }
    return candidate.card->targetsFeasible(targets, player);
}

bool AiDecisionCoordinator::decide(ServerPlayer *player, const AIRequest &request,
                                   CardUseStruct &cardUse) const
{
    if (!player || !player->getAI()) return false;
    const QString callbackName = request.kind == AIRequest::Activate
        ? QStringLiteral("activate") : QStringLiteral("askForUseCard");
    AiDecisionAudit audit(m_room, player, request, callbackName);
    AIResult externalResult;
    const auto validateAction = [&](const AIResult &answer, bool externalProxy) {
            CardUseStruct candidate = cardUse;
            if (!applyResult(player, request, answer, candidate, externalProxy)) return false;
            if (candidate.card && !externalProxy) {
                if (player->isCardLimited(candidate.card, request.handlingMethod)) return false;
                if (request.kind == AIRequest::Activate && !candidate.card->isAvailable(player)) return false;
                if (request.kind == AIRequest::UseCard && !candidate.hasSkillActivationRequest) {
                    QString pattern = request.pattern;
                    if (pattern.endsWith(QLatin1Char('!'))) pattern.chop(1);
                    if (!pattern.isEmpty() && !Sanguosha->matchPattern(pattern, player, candidate.card))
                        return false;
                }
                QList<const Player *> targets;
                for (const auto *target : candidate.to) {
                    if (m_room.isProhibited(player, target, candidate.card, targets)
                        || !candidate.card->targetFilter(targets, target, player)) return false;
                    targets << target;
                }
                if (!candidate.card->targetsFeasible(targets, player)) return false;
            }
            cardUse = candidate;
            return true;
        };
    if (externalAnswer(player, request, externalResult, [&](const AIResult &answer) {
            return validateAction(answer, request.hybridActionProjection && answer.action.hasSkillActionContext);
        }, &audit)) {
        audit.setSource(QStringLiteral("external_agent"));
        audit.accept(externalResult.kind == AIResult::Pass
            ? QStringLiteral("pass") : QStringLiteral("card"));
        return true;
    }
    if (Config.EnableHegemony) {
        const QString skillName = request.hasSkillActionContext
            ? request.skillActionContext.getActivationSkillName() : QString();
        const AiRoute strictRoute = Config.EnableAI
            ? m_room.roomRuntime()->ai().routes().routeFor(request.kind, callbackName, skillName)
            : AiRouteLegacyDirect;
        audit.setSource(QStringLiteral("isolated"));
        if (strictRoute != AiRouteIsolated) {
            audit.reject(QStringLiteral("strict_route_not_isolated"));
            return false;
        }
        AIRequest isolated = request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        const AIResult result = decideIsolatedContained(player, isolated, faultContained);
        audit.envelope(result);
        if (faultContained) {
            audit.reject(result.errorCode.isEmpty()
                ? QStringLiteral("isolated_fault_contained") : result.errorCode);
            return false;
        }
        if (!result.handled || !result.errorCode.isEmpty()) {
            audit.reject(result.errorCode.isEmpty()
                ? QStringLiteral("isolated_envelope_rejected") : result.errorCode);
            return false;
        }
        if (!validateAction(result, false)) {
            audit.reject(QStringLiteral("authority_rejected"));
            return false;
        }
        audit.accept(result.kind == AIResult::Pass
            ? QStringLiteral("pass") : QStringLiteral("card"));
        return true;
    }
    if (qgetenv("QSAN_10P_LAG_PROBE") == "1")
        qWarning().noquote() << "[LAG_PROBE] begin decide" << request.decisionId
                             << player->objectName() << callbackName;
    // Diagnostic probe for AI-decision duration and hot-call counts; enabled only by QSAN_AI_PROBE=1.
    QElapsedTimer probeTimer;
    if (AiProbe::enabled()) {
        AiProbe::reset();
        probeTimer.start();
    }
    struct ProbeGuard {
        const QElapsedTimer &timer;
        const ServerPlayer *who;
        const QString &callback;
        const AIRequest &req;
        ~ProbeGuard()
        {
            if (!AiProbe::enabled()) return;
            const qint64 ms = timer.elapsed();
            if (ms < AiProbe::reportThresholdMs()) return;
            qWarning().noquote() << QString("[AI_PROBE] %1 method=%2 pattern=%3 prompt=%4 elapsed=%5ms %6")
                .arg(who ? who->objectName() : QStringLiteral("?"))
                .arg(callback)
                .arg(req.pattern.isEmpty() ? QStringLiteral("-") : req.pattern)
                .arg(req.prompt.isEmpty() ? QStringLiteral("-") : req.prompt)
                .arg(ms)
                .arg(AiProbe::report() + QString(" skillgen=%1").arg(SkillSet::generation()));
        }
    } probeGuard{probeTimer, player, callbackName, request};
    const QString skillName = request.hasSkillActionContext
        ? request.skillActionContext.getActivationSkillName() : QString();
    const AiRoute route = Config.EnableAI && !m_room.externalAgent(player->objectName())
        ? m_room.roomRuntime()->ai().routes().routeFor(request.kind, callbackName, skillName)
        : AiRouteLegacyDirect;
    if (route == AiRouteLegacyDirect) {
        if (request.hasSkillActionContext)
            return false;
        QElapsedTimer nativeTimer;
        if (m_room.externalAgent(player->objectName())) nativeTimer.start();
        CardUseStruct directUse = cardUse;
        directUse.from = player;
        directUse.card = nullptr;
        directUse.to.clear();
        if (request.kind == AIRequest::Activate) {
            player->getAI()->activate(directUse);
        } else {
            const QString answer = player->getAI()->askForUseCard(
                request.pattern, request.prompt, request.handlingMethod);
            if (!answer.isEmpty() && answer != QStringLiteral("."))
                directUse.parse(answer, &m_room);
        }
        cardUse = directUse;
        if (nativeTimer.isValid()) logExternalNativeDuration(player, request, nativeTimer);
        if (audit.traceSource() != QLatin1String("native_local"))
            audit.setSource(m_room.externalAgent(player->objectName())
                ? QStringLiteral("native_fallback") : QStringLiteral("legacy_direct"));
        audit.accept(directUse.card ? QStringLiteral("use_card") : QStringLiteral("pass"));
        return true;
    }

    AIResult result;
    bool liveLegacyResult = route == AiRouteLegacyAdapted;
    bool isolatedFaultContained = false;
    bool isolatedFallback = false;
    QString isolatedError;
    if (route == AiRouteIsolated) {
        audit.setSource(QStringLiteral("isolated"));
        AIRequest isolated = request;
        projectDecisionContext(player, QVariant(), isolated);
        bool faultContained = false;
        result = decideIsolatedContained(player, isolated, faultContained);
        audit.envelope(result);
        isolatedFaultContained = faultContained;
        if (faultContained) {
            // Decline: Pass ends the play phase, or refuses askForUseCard.
            result = AIResult();
            result.handled = true;
            result.kind = AIResult::Pass;
            result.decisionId = request.decisionId;
            result.stateRevision = request.stateRevision;
            audit.reject(QStringLiteral("isolated_fault_contained"));
        } else if (!result.handled || !result.errorCode.isEmpty()) {
            isolatedError = result.errorCode;
            audit.reject(isolatedError.isEmpty() ? QStringLiteral("isolated_envelope_rejected") : isolatedError);
            isolatedFallback = true;
            result = player->getAI()->decide(request);
            liveLegacyResult = true;
        }
    } else {
        result = player->getAI()->decide(request);
    }
    if (liveLegacyResult) {
        audit.setSource(isolatedFallback ? QStringLiteral("native_fallback")
                                         : QStringLiteral("native_local"));
        // Live Lua already ran on the current Room. getTurnUse / fillSkillCards
        // may bump stateRevision (marks, skill instance, card moves). Stamping the
        // pre-callback revision then fail-closes a filled turnUse as Pass, which
        // ends Play and goes straight to discard.
        result.decisionId = request.decisionId;
        result.stateRevision = m_room.roomRuntime()->stateRevision();
        AIRequest liveRequest = request;
        liveRequest.stateRevision = result.stateRevision;
        if (isolatedError.isEmpty()) {
            const bool applied = applyResult(player, liveRequest, result, cardUse);
            if (applied) audit.accept(cardUse.card ? QStringLiteral("use_card") : QStringLiteral("pass"));
            else audit.reject(QStringLiteral("authority_rejected"));
            return applied;
        }
        // The isolated VM faulted (e.g. AI_INSTRUCTION_LIMIT in a room at or below
        // AiLargeRoomAlive) and this live answer replaces it unseen. Hold it to the
        // contract external answers meet; an illegal answer becomes Pass instead of a
        // no-op use that the play loop would ask for again.
        CardUseStruct checked = cardUse;
        if (applyResult(player, liveRequest, result, checked)
            && aiCardUseIsLegal(player, liveRequest, checked)) {
            cardUse = checked;
            audit.setSource(QStringLiteral("native_fallback"));
            audit.accept(cardUse.card ? QStringLiteral("use_card") : QStringLiteral("pass"));
            return true;
        }
        if (!result.handled) return false;
        qWarning().noquote() << "Isolated AI fallback answer rejected:" << player->objectName()
                             << "kind" << int(request.kind) << isolatedError
                             << (result.action.legacyCardString.isEmpty()
                                     ? QString::number(result.action.useCardId)
                                     : result.action.legacyCardString);
        AIResult pass;
        pass.handled = true;
        pass.kind = AIResult::Pass;
        pass.decisionId = liveRequest.decisionId;
        pass.stateRevision = liveRequest.stateRevision;
        audit.setSource(QStringLiteral("native_fallback"));
        audit.reject(QStringLiteral("fallback_rejected"));
        return applyResult(player, liveRequest, pass, cardUse);
    }
    const bool applied = applyResult(player, request, result, cardUse);
    if (applied && !isolatedFaultContained)
        audit.accept(cardUse.card ? QStringLiteral("use_card") : QStringLiteral("pass"));
    else if (isolatedFaultContained)
        audit.reject(QStringLiteral("isolated_fault_contained"));
    else audit.reject(result.errorCode.isEmpty() ? QStringLiteral("authority_rejected") : result.errorCode);
    return applied;
}

bool AiDecisionCoordinator::decideSkillAction(
    ServerPlayer *player, CardUseStruct::CardUseReason reason,
    const QString &pattern, const QString &prompt, Card::HandlingMethod method,
    CardUseStruct &cardUse) const
{
    if (!Config.EnableAI || !player || !player->getAI()) return false;
    foreach (const SkillInstance &instance, player->getSkillInstances()) {
        AIRequest request;
        if (!buildSkillActionRequest(player, instance, reason, pattern, prompt, method, request))
            continue;
        CardUseStruct candidate = cardUse;
        if (decide(player, request, candidate) && candidate.card) {
            cardUse = candidate;
            return true;
        }
    }
    return false;
}

int AiDecisionCoordinator::skillActionInstanceId(ServerPlayer *player,
                                                 const QString &skillName) const
{
    if (!player) return -1;
    const ViewAsSkillV2 *skill = dynamic_cast<const ViewAsSkillV2 *>(
        Sanguosha->getViewAsSkill(skillName));
    if (!skill) return 0; // Not a V2 skill: keep the legacy ai_fill_skill path unchanged.

    foreach (const SkillInstance &instance, player->getSkillInstances()) {
        if (instance.skillName != skillName) continue;
        AIRequest request;
        if (buildSkillActionRequest(player, instance, CardUseStruct::CARD_USE_REASON_PLAY,
            QString(), QString(), Card::MethodUse, request, false))
            return instance.instanceID;
    }
    return -1;
}

AiLegacyRequestView AiDecisionCoordinator::skillActionContext(
    ServerPlayer *player, const QString &skillName, CardUseStruct::CardUseReason reason,
    const QString &pattern, const QString &prompt, Card::HandlingMethod method) const
{
    AIRequest request;
    if (!player) return AiLegacyRequestView();
    foreach (const SkillInstance &instance, player->getSkillInstances()) {
        if (instance.skillName != skillName) continue;
        // Legacy Lua reads only the source instance and quota; it does not read the board or candidates.
        if (buildSkillActionRequest(player, instance, reason, pattern, prompt, method, request, false))
            return AiLegacyRequestView(request, player);
    }
    return AiLegacyRequestView();
}
