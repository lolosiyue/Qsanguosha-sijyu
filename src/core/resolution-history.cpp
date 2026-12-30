#include "resolution-history.h"
#include "snapshot-json-writer.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QQueue>
#include <QSaveFile>
#include <QSet>
#include <QSharedPointer>
#include <QStringList>
#include <QVariantList>

#include <algorithm>
#include <exception>
#include <array>
#include <limits>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <type_traits>

namespace {

// Persistent radix tree: snapshots share pages and paths. A write detaches only
// shared nodes and the affected page; an unshared journal updates in place.
template<typename T> class Records {
    static constexpr int PageSize = 256;
    struct Node {
        std::shared_ptr<Node> left, right;
        std::shared_ptr<QVector<T>> page;
    };
    std::shared_ptr<Node> root;
    // The newest page receives almost every append and completion. Keep
    // it outside the tree until full, sharing it with immutable snapshots.
    std::shared_ptr<QVector<T>> tail;
    qsizetype count = 0;
    Node &writableLeaf(qsizetype index)
    {
        // Root uniqueness alone is insufficient: descendants may still belong
        // to a retained snapshot after an earlier path was detached.
        auto *link = &root;
        const quint64 pageId = quint64(index / PageSize);
        for (int bit = 31; ; --bit) {
            if (!*link) *link = std::make_shared<Node>();
            else if (!link->unique()) *link = std::make_shared<Node>(**link);
            Node &node = **link;
            if (bit < 0) return node;
            link = ((pageId >> bit) & 1) ? &node.right : &node.left;
        }
    }
    const Node *nodeAt(qsizetype index) const
    {
        const Node *node = root.get();
        const quint64 pageId = quint64(index / PageSize);
        for (int bit = 31; bit >= 0 && node; --bit)
            node = ((pageId >> bit) & 1) ? node->right.get() : node->left.get();
        return node;
    }
    bool isTail(qsizetype page) const
    {
        return count && page == (count - 1) / PageSize;
    }
    const QVector<T> *pageAt(qsizetype index) const
    {
        if (isTail(index / PageSize)) return tail.get();
        const Node *node = nodeAt(index);
        return node ? node->page.get() : nullptr;
    }
    static QVector<T> &detachPage(std::shared_ptr<QVector<T>> &page)
    {
        if (!page.unique()) page = std::make_shared<QVector<T>>(*page);
        // QVector's implicitly shared storage detaches on actual mutation.
        return *page;
    }
public:
    qsizetype pageCount() const { return (count + PageSize - 1) / PageSize; }
    // Records the page at pageIndex holds; only the last page can be short.
    qsizetype pageRecordCount(qsizetype pageIndex) const
    {
        return qMin<qsizetype>(PageSize, count - pageIndex * PageSize);
    }
    // A page is never changed in place while anyone else holds this pointer, and
    // a held page cannot be freed, so its address identifies its content.
    std::shared_ptr<QVector<T>> sharedPage(qsizetype pageIndex) const
    {
        if (isTail(pageIndex)) return tail;
        const Node *node = nodeAt(pageIndex * PageSize);
        return node ? node->page : std::shared_ptr<QVector<T>>();
    }
    qsizetype size() const { return count; }
    const T &at(qsizetype index) const { return pageAt(index)->at(index % PageSize); }
    T &writableAt(qsizetype index)
    {
        auto &page = isTail(index / PageSize) ? tail : writableLeaf(index).page;
        return detachPage(page)[index % PageSize];
    }
    void set(qsizetype index, const T &value) { writableAt(index) = value; }
    void append(const T &value)
    {
        if (count % PageSize == 0) {
            auto next = std::make_shared<QVector<T>>();
            next->reserve(PageSize);
            if (count) writableLeaf(count - 1).page = std::move(tail);
            tail = std::move(next);
        }
        detachPage(tail).append(value);
        ++count;
    }
    struct Iterator {
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = qsizetype;
        using pointer = const T *;
        using reference = const T &;
        const Records *records;
        qsizetype index;
        const T &operator*() const { return records->at(index); }
        const T *operator->() const { return &records->at(index); }
        Iterator &operator++() { ++index; return *this; }
        bool operator==(const Iterator &other) const { return index == other.index; }
        bool operator!=(const Iterator &other) const { return !(*this == other); }
    };
    Iterator begin() const { return {this, 0}; }
    Iterator end() const { return {this, count}; }
    Iterator cbegin() const { return begin(); }
    Iterator cend() const { return end(); }
};

// These are closed vocabularies. Store the labels once, with the most
// frequent value first. The indices never cross a query or save boundary.
static const QString eventNames[] = {
    QStringLiteral("skill"), QStringLiteral("game"), QStringLiteral("round"),
    QStringLiteral("turn"), QStringLiteral("phase"), QStringLiteral("use_card"),
    QStringLiteral("respond_card"), QStringLiteral("damage"), QStringLiteral("move_cards"),
    QStringLiteral("extra_turn"), QStringLiteral("death"), QStringLiteral("dying"),
    QStringLiteral("pindian"), QStringLiteral("recover"), QStringLiteral("draw"),
    QStringLiteral("judge"), QStringLiteral("player_state"), QStringLiteral("lose_hp"),
    QStringLiteral("show_cards")
};
static const QString terminalNames[] = {
    QStringLiteral("completed"), QStringLiteral("cancelled"), QStringLiteral("skipped"),
    QStringLiteral("broken"), QStringLiteral("interrupted"), QStringLiteral("aborted"),
    QStringLiteral("pay_failed"), QStringLiteral("prevented")
};
static constexpr quint8 InvalidLabel = 255;

template<std::size_t Size>
static quint8 labelIndex(const QString &name, const QString (&labels)[Size])
{
    static_assert(Size < InvalidLabel, "history label index overflow");
    for (std::size_t i = 0; i < Size; ++i)
        if (name == labels[i]) return quint8(i);
    return InvalidLabel;
}

struct EventRecord {
    qint64 id = 0;
    qint64 parentId = 0;
    qint64 roundId = 0;
    qint64 turnId = 0;
    qint64 phaseId = 0;
    quint8 kindIndex = InvalidLabel;
    quint8 resultIndex = InvalidLabel;
    bool emptyOutcome = false;
    QVariantMap data;

    const QString &kindName() const { return eventNames[kindIndex]; }
    bool active() const { return resultIndex == InvalidLabel; }
    QString statusName() const { return active() ? QStringLiteral("active") : QStringLiteral("finished"); }
    QString outcomeName() const
    {
        // Imported active records can have either a null or an empty string.
        if (active()) return emptyOutcome ? QStringLiteral("") : QString();
        return terminalNames[resultIndex];
    }
};

struct FactRecord {
    const QString &kindName() const { return kind; }
    qint64 id = 0;
    qint64 sequence = 0;
    qint64 eventId = 0;
    QString kind;
    qint64 roundId = 0;
    qint64 turnId = 0;
    qint64 phaseId = 0;
    QVariantMap data;
};

struct Journal {
    Records<EventRecord> events;
    Records<FactRecord> facts;
    QVector<qint64> active;
    qint64 nextId = 1;
    qint64 nextSequence = 1;
    qint64 roundScopeId = 0;
    qint64 contextEventId = 0;
    bool complete = true;
    // Coverage is an origin guarantee, never inferred from observed records.
    QSet<QString> coveredEvents;
    QSet<QString> coveredFacts;
};

// One rejected payload used to disable every negative-count rule (keji and
// friends) for the rest of the game with no trace. Unknown is a valid answer;
// an unexplained switch to unknown is not.
static void markJournalIncomplete(Journal &journal, const char *site, const QString &detail)
{
    if (!journal.complete) return;
    journal.complete = false;
    qWarning().noquote() << "[HISTORY] journal complete=false at" << site
                         << (detail.isEmpty() ? QStringLiteral("-") : detail)
                         << "active=" << journal.active.size()
                         << "events=" << journal.events.size();
}

struct Scope {
    qint64 roundId = 0;
    qint64 turnId = 0;
    qint64 phaseId = 0;
};

static QString idString(qint64 id)
{
    return QString::number(id);
}

static bool parseScopeId(const QVariant &value, qint64 *id)
{
    if (!value.isValid() || value.isNull()) return false;
    if (value.userType() != QMetaType::QString && value.userType() != QMetaType::LongLong
        && value.userType() != QMetaType::Int && value.userType() != QMetaType::UInt
        && value.userType() != QMetaType::ULongLong) return false;
    const QString text = value.toString();
    // Signed 64-bit IDs have at most 19 decimal digits; never round via double.
    if (text.isEmpty() || text.size() > 19) return false;
    for (QChar digit : text) if (digit < QLatin1Char('0') || digit > QLatin1Char('9')) return false;
    bool ok = false;
    const qint64 parsed = text.toLongLong(&ok);
    if (!ok || parsed < 0) return false;
    if (id) *id = parsed;
    return true;
}

static bool parseId(const QVariant &value, qint64 *id)
{
    qint64 parsed = 0;
    if (!parseScopeId(value, &parsed) || parsed == 0) return false;
    if (id) *id = parsed;
    return true;
}

static const QSet<QString> &eventKinds()
{
    static const QSet<QString> kinds = [] {
        QSet<QString> names;
        for (const QString &item : eventNames) names.insert(item);
        return names;
    }();
    return kinds;
}

static bool eventKind(const QString &kind) { return eventKinds().contains(kind); }

static const QSet<QString> &factKinds()
{
    static const QSet<QString> kinds = {QStringLiteral("actual_damage"), QStringLiteral("move"),
        QStringLiteral("use_card"), QStringLiteral("respond_card"), QStringLiteral("damage_component"),
        QStringLiteral("skill_invoked"), QStringLiteral("use_card_targets"),
        QStringLiteral("death"), QStringLiteral("turn_hp_snapshot"),
        QStringLiteral("dying_start"), QStringLiteral("dying_result"),
        QStringLiteral("pindian_start"), QStringLiteral("pindian_result"), QStringLiteral("actual_recover"),
        QStringLiteral("draw_start"), QStringLiteral("draw_result"),
        QStringLiteral("judge_start"), QStringLiteral("judge_result"), QStringLiteral("player_state"), QStringLiteral("hp_lost"),
        QStringLiteral("damage_caused"), QStringLiteral("damage_inflicted"), QStringLiteral("target_confirmed"),
        QStringLiteral("show_cards")};
    return kinds;
}

static bool factKind(const QString &kind) { return factKinds().contains(kind); }

static QVariantList coverageList(const QSet<QString> &kinds)
{
    QStringList ordered = kinds.values();
    ordered.sort();
    QVariantList result;
    for (const QString &kind : ordered) result.append(kind);
    return result;
}

static QVariantMap coverageMap(const Journal &journal)
{
    return {{QStringLiteral("events"), coverageList(journal.coveredEvents)},
            {QStringLiteral("facts"), coverageList(journal.coveredFacts)}};
}

static bool queryCovered(const QVariantMap &filter, const QSet<QString> &covered,
                         const QSet<QString> &supported)
{
    if (filter.contains(QStringLiteral("kind")))
        return covered.contains(filter.value(QStringLiteral("kind")).toString());
    for (const QString &kind : supported)
        if (!covered.contains(kind)) return false;
    return true;
}

static bool terminalOutcome(const QString &outcome)
{
    return labelIndex(outcome, terminalNames) != InvalidLabel;
}

static bool pureValue(const QVariant &value, QVariant *result, int depth = 0)
{
    if (depth > 32) return false;
    // Qt 5.6 represents JSON null as an invalid QVariant, without a Nullptr metatype.
    if (!value.isValid()
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        || value.userType() == QMetaType::Nullptr
#endif
    ) {
        *result = QVariant();
        return true;
    }
    const int type = value.userType();
    if (type == QMetaType::Bool || type == QMetaType::Int || type == QMetaType::UInt
        || type == QMetaType::LongLong || type == QMetaType::ULongLong
        || type == QMetaType::Double || type == QMetaType::QString) {
        if (type == QMetaType::Double && !std::isfinite(value.toDouble())) return false;
        *result = value;
        return true;
    }
    if (type == QMetaType::QVariantList) {
        QVariantList list;
        for (const QVariant &item : value.toList()) {
            QVariant clean;
            if (!pureValue(item, &clean, depth + 1))
                return false;
            list.append(clean);
        }
        *result = list;
        return true;
    }
    if (type == QMetaType::QVariantMap) {
        QVariantMap map;
        const QVariantMap source = value.toMap();
        for (auto it = source.cbegin(); it != source.cend(); ++it) {
            QVariant clean;
            if (!pureValue(it.value(), &clean, depth + 1))
                return false;
            map.insert(it.key(), clean);
        }
        *result = map;
        return true;
    }
    return false;
}

static QVariantMap cleanMap(const QVariantMap &source, bool *valid = nullptr)
{
    // Flat scalar metadata (including legacy skill entries) is already
    // canonical. Complex payloads still take the complete recursive validator.
    const bool scalar = std::all_of(source.cbegin(), source.cend(), [](const QVariant &v) {
        const int type = v.userType();
        return type == QMetaType::QString || type == QMetaType::Int || type == QMetaType::Bool;
    });
    if (scalar) {
        if (valid) *valid = true;
        return source;
    }
    QVariant clean;
    const bool ok = pureValue(source, &clean);
    if (valid) *valid = ok;
    if (!ok)
        return {};
    return clean.toMap();
}

// Share only the backing storage of equal, already-validated payloads. Every
// event/fact keeps its own identity, scope, sequence and place in the journal.
// This bounded, room-local optimization never belongs to a snapshot.
class PayloadCache {
    static constexpr int MaxEntries = 4096;
    static constexpr int MaxKeyBytes = 4096;
    static constexpr int MaxTotalKeyBytes = 8 * 1024 * 1024;
    static constexpr int MaxNodes = 128;
    static constexpr int MaxStringUnits = 1536;

    QHash<QByteArray, QVariantMap> entries;
    QQueue<QByteArray> insertionOrder;
    QHash<QString, QByteArray> recentSkillKeys;
    int keyBytes = 0;
    const bool enabled = qgetenv("QSAN_HISTORY_PAYLOAD_SHARING") != QByteArrayLiteral("0");

    static bool fits(const QVariant &value, int &nodes, int &stringUnits, int depth = 0)
    {
        // Bound transient encoding work as well as retained cache entries.
        // Large/deep payloads remain valid journal records and simply bypass it.
        if (depth > 16 || ++nodes > MaxNodes) return false;
        const int type = value.userType();
        if (type == QMetaType::QString) {
            const QString text = value.toString();
            const auto units = qMax(text.size(), text.capacity());
            if (units > MaxStringUnits - stringUnits) return false;
            stringUnits += int(units);
        } else if (type == QMetaType::QVariantList) {
            const QVariantList list = value.toList();
            if (list.size() > MaxNodes - nodes) return false;
            for (const QVariant &item : list)
                if (!fits(item, nodes, stringUnits, depth + 1)) return false;
        } else if (type == QMetaType::QVariantMap) {
            const QVariantMap map = value.toMap();
            if (map.size() > MaxNodes - nodes) return false;
            for (auto it = map.cbegin(); it != map.cend(); ++it) {
                const auto units = qMax(it.key().size(), it.key().capacity());
                if (units > MaxStringUnits - stringUnits) return false;
                stringUnits += int(units);
                if (!fits(it.value(), nodes, stringUnits, depth + 1)) return false;
            }
        }
        return true;
    }

    static bool sameString(const QString &left, const QString &right)
    {
        return left.isNull() == right.isNull() && left == right;
    }

    static bool sameValue(const QVariant &left, const QVariant &right)
    {
        if (left.userType() != right.userType() || left.isNull() != right.isNull()) return false;
        switch (left.userType()) {
        case QMetaType::UnknownType: return !left.isValid() && !right.isValid();
        case QMetaType::QString: return sameString(left.toString(), right.toString());
        case QMetaType::Double: {
            const double a = left.toDouble(), b = right.toDouble();
            return std::memcmp(&a, &b, sizeof(double)) == 0;
        }
        case QMetaType::QVariantMap: {
            const QVariantMap a = left.toMap(), b = right.toMap();
            if (a.isSharedWith(b)) return true;
            if (a.size() != b.size()) return false;
            auto bi = b.cbegin();
            for (auto ai = a.cbegin(); ai != a.cend(); ++ai, ++bi)
                if (!sameString(ai.key(), bi.key()) || !sameValue(ai.value(), bi.value())) return false;
            return true;
        }
        case QMetaType::QVariantList: {
            const QVariantList a = left.toList(), b = right.toList();
            if (a.size() != b.size()) return false;
            for (int i = 0; i < a.size(); ++i)
                if (!sameValue(a.at(i), b.at(i))) return false;
            return true;
        }
        default: return left == right; // Remaining validated scalar types are exact.
        }
    }

public:
    QVariantMap intern(const QVariantMap &clean)
    {
        if (!enabled || clean.isEmpty()) return clean;
        // A seat broadcast repeats the same legacy payload for many skills.
        // A name only suggests an existing entry. Check every typed field,
        // including nullness and double bits, before reusing the stored map.
        const QVariant skill = clean.value(QStringLiteral("skill_name"));
        const QString name = skill.userType() == QMetaType::QString ? skill.toString() : QString();
        const QVariantMap *previous = nullptr;
        if (!name.isEmpty()) {
            const auto recent = recentSkillKeys.constFind(name);
            if (recent != recentSkillKeys.cend()) {
                const auto entry = entries.constFind(recent.value());
                if (entry != entries.cend()) previous = &entry.value();
            }
        }
        // A shared QMap already passed the bounded check on insertion.
        if (previous && previous->isSharedWith(clean)) return clean;
        int nodes = 0, stringUnits = 0;
        if (!fits(clean, nodes, stringUnits)) return clean;
        if (previous && sameValue(clean, *previous)) return *previous;
        QByteArray key;
        QDataStream stream(&key, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_5_6);
        stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
        stream << clean;
        if (stream.status() != QDataStream::Ok || key.size() > MaxKeyBytes) return clean;
        if (!name.isEmpty()) {
            if (recentSkillKeys.size() >= 512) recentSkillKeys.clear();
            recentSkillKeys.insert(name, key);
        }
        const auto found = entries.constFind(key);
        if (found != entries.cend()) {
            // Typed bytes and a full equality check both have to agree. Never
            // coalesce int/uint/int64, null/empty strings, or signed double zero.
            return sameValue(clean, found.value()) ? found.value() : clean;
        }
        while (!insertionOrder.isEmpty()
               && (entries.size() >= MaxEntries || keyBytes + key.size() > MaxTotalKeyBytes)) {
            const QByteArray oldest = insertionOrder.dequeue();
            keyBytes -= oldest.size();
            entries.remove(oldest);
        }
        entries.insert(key, clean);
        insertionOrder.enqueue(key);
        keyBytes += key.size();
        return clean;
    }

    void clear()
    {
        entries.clear();
        insertionOrder.clear();
        recentSkillKeys.clear();
        keyBytes = 0;
    }
};

static QVariantMap eventMap(const EventRecord &event)
{
    QVariantMap result;
    result.insert(QStringLiteral("id"), idString(event.id));
    result.insert(QStringLiteral("parent_id"), idString(event.parentId));
    result.insert(QStringLiteral("kind"), event.kindName());
    result.insert(QStringLiteral("round_id"), idString(event.roundId));
    result.insert(QStringLiteral("turn_id"), idString(event.turnId));
    result.insert(QStringLiteral("phase_id"), idString(event.phaseId));
    result.insert(QStringLiteral("status"), event.statusName());
    result.insert(QStringLiteral("outcome"), event.outcomeName());
    result.insert(QStringLiteral("data"), event.data);
    return result;
}

static QVariantMap factMap(const FactRecord &fact)
{
    QVariantMap result;
    result.insert(QStringLiteral("id"), idString(fact.id));
    result.insert(QStringLiteral("sequence"), idString(fact.sequence));
    result.insert(QStringLiteral("event_id"), idString(fact.eventId));
    result.insert(QStringLiteral("kind"), fact.kind);
    result.insert(QStringLiteral("round_id"), idString(fact.roundId));
    result.insert(QStringLiteral("turn_id"), idString(fact.turnId));
    result.insert(QStringLiteral("phase_id"), idString(fact.phaseId));
    result.insert(QStringLiteral("data"), fact.data);
    return result;
}

// Event IDs increase strictly, with gaps occupied by facts. Store a new
// run only at a gap. Restored journals use the same validated ordering.
// This avoids a hash entry for every seat's identical skill notification.
class EventPositions {
    struct Run { qint64 first; qsizetype position; };
    QVector<Run> runs;
    qsizetype count = 0;

public:
    void append(qint64 id)
    {
        if (runs.isEmpty() || id - runs.constLast().first != count - runs.constLast().position)
            runs.append(Run{id, count});
        ++count;
    }

    qsizetype position(qint64 id) const
    {
        if (runs.isEmpty() || id < runs.constFirst().first) return -1;
        if (id >= runs.constLast().first) {
            const auto &run = runs.constLast();
            const qint64 offset = id - run.first;
            return offset < count - run.position ? run.position + qsizetype(offset) : -1;
        }
        const auto next = std::upper_bound(runs.cbegin(), runs.cend(), id,
            [](qint64 key, const Run &run) { return key < run.first; });
        const auto &run = *(next - 1);
        const qint64 offset = id - run.first;
        return offset < next->position - run.position ? run.position + qsizetype(offset) : -1;
    }
};

struct Index {
    EventPositions byId;
    QHash<QString, QVector<qsizetype>> byKind;
    QHash<qint64, QVector<qsizetype>> byRound, byTurn, byPhase, byEvent;
    QHash<QString, QVector<qsizetype>> movesFrom, movesTo;
    bool completeMoveEndpoints = true;

    void indexMove(const QVariantMap &data, qsizetype position) {
        if (!completeMoveEndpoints) return;
        const auto from = data.constFind(QStringLiteral("from"));
        const auto to = data.constFind(QStringLiteral("to"));
        const auto attribution = data.constFind(QStringLiteral("attribution_complete"));
        // A nonmatching row can still invalidate attribution. Also preserve
        // QVariant equality for non-string fields from imported journals.
        if ((attribution != data.cend() && !attribution->toBool())
            || (from != data.cend() && from->userType() != QMetaType::QString)
            || (to != data.cend() && to->userType() != QMetaType::QString)) {
            completeMoveEndpoints = false;
            movesFrom.clear();
            movesTo.clear();
            return;
        }
        if (from != data.cend()) movesFrom[from->toString()].append(position);
        if (to != data.cend()) movesTo[to->toString()].append(position);
    }

    template<typename T> void add(const T &record, qsizetype position, qint64 eventId = 0) {
        if (eventId) byEvent[eventId].append(position);
        else byId.append(record.id);
        byKind[record.kindName()].append(position);
        if constexpr (std::is_same_v<T, FactRecord>) {
            if (record.kindName() == QLatin1String("move")) indexMove(record.data, position);
        }
        // An opening broadcast precedes all three scopes. Queries for a
        // zero scope still match the stored row, using another index or the
        // journal directly instead of retaining three copies of every offset.
        if (record.roundId) byRound[record.roundId].append(position);
        if (record.turnId) byTurn[record.turnId].append(position);
        if (record.phaseId) byPhase[record.phaseId].append(position);
    }
};

static Scope scopeFor(const Journal &journal, const Index &index)
{
    Scope scope;
    if (journal.contextEventId) {
        const auto position = index.byId.position(journal.contextEventId);
        if (position >= 0) {
            const EventRecord &event = journal.events.at(position);
            scope = {event.roundId, event.turnId, event.phaseId};
        }
    }
    for (qint64 id : journal.active) {
        const auto position = index.byId.position(id);
        if (position < 0) continue;
        const EventRecord &event = journal.events.at(position);
        if (event.kindName() == QLatin1String("round")) scope.roundId = id;
        if (event.kindName() == QLatin1String("turn")) { scope.turnId = id; scope.phaseId = 0; }
        if (event.kindName() == QLatin1String("phase")) scope.phaseId = id;
    }
    if (!journal.contextEventId && journal.roundScopeId) scope.roundId = journal.roundScopeId;
    return scope;
}

static bool matchText(const QVariantMap &filter, const QString &key, const QString &actual)
{
    return !filter.contains(key) || filter.value(key).toString() == actual;
}

static bool matchScope(const QVariantMap &filter, const QString &key, qint64 actual)
{
    if (!filter.contains(key)) return true;
    qint64 wanted = 0;
    return parseScopeId(filter.value(key), &wanted) && wanted == actual;
}

static bool matchDataField(const QVariantMap &filter, const QVariantMap &data, const QString &key)
{
    if (!filter.contains(key)) return true;
    const QVariant wanted = filter.value(key);
    const QVariant actual = data.value(key);
    return actual.isValid() && actual == wanted;
}

static bool matchAttribution(const QVariantMap &filter, const QVariantMap &data)
{
    return matchDataField(filter, data, QStringLiteral("from"))
        && matchDataField(filter, data, QStringLiteral("to"))
        && matchDataField(filter, data, QStringLiteral("player"))
        && matchDataField(filter, data, QStringLiteral("skill_owner"))
        && matchDataField(filter, data, QStringLiteral("skill_name"));
}

static bool validEventReferences(const QVariant &value, const QHash<qint64, const EventRecord *> &events,
                                 const QString &key = QString())
{
    if (key == QLatin1String("cause_event_id") || key == QLatin1String("parent_event_id")) {
        qint64 id = 0;
        return parseScopeId(value, &id) && (id == 0 || events.contains(id));
    }
    if (key == QLatin1String("execution_id")) return parseScopeId(value, nullptr);
    if (value.userType() == QMetaType::QVariantMap) {
        const QVariantMap map = value.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it)
            if (!validEventReferences(it.value(), events, it.key())) return false;
    } else if (value.userType() == QMetaType::QVariantList) {
        for (const QVariant &item : value.toList()) if (!validEventReferences(item, events)) return false;
    }
    return true;
}

static bool validateJournal(const Journal &journal, QString *error)
{
    auto fail = [error](const char *message) {
        if (error) *error = QString::fromLatin1(message);
        return false;
    };
    if (!journal.complete || journal.contextEventId) return fail("incomplete or unsafe journal");
    QHash<qint64, const EventRecord *> events;
    QHash<qint64, qint64> nearestTurns;
    qint64 previousId = 0, maxId = 0;
    for (const EventRecord &event : journal.events) {
        if (event.id <= previousId || event.kindIndex >= std::size(eventNames)
            || (!event.active() && event.resultIndex >= std::size(terminalNames)))
            return fail("invalid event identity, order or status");
        if (event.parentId && (event.parentId >= event.id || !events.contains(event.parentId)))
            return fail("invalid event ancestry");
        events.insert(event.id, &event);
        nearestTurns.insert(event.id, event.kindName() == QLatin1String("turn")
            ? event.id : nearestTurns.value(event.parentId));
        previousId = event.id;
        maxId = event.id;
    }
    auto validScope = [&events](qint64 id, const char *kind) {
        const auto it = events.constFind(id);
        return id == 0 || (it != events.cend() && it.value()->kindName() == QLatin1String(kind));
    };
    auto scopes = [&validScope](qint64 round, qint64 turn, qint64 phase) {
        return validScope(round, "round") && validScope(turn, "turn") && validScope(phase, "phase");
    };
    QSet<qint64> active;
    for (qint64 id : journal.active) {
        const auto it = events.constFind(id);
        if (active.contains(id) || it == events.cend() || it.value()->kindName() != QLatin1String("round")
            || !it.value()->active()) return fail("unsafe active scope");
        active.insert(id);
    }
    if (journal.roundScopeId) {
        const auto it = events.constFind(journal.roundScopeId);
        if (it == events.cend() || it.value()->kindName() != QLatin1String("round")
            || !it.value()->active()) return fail("invalid round scope");
    }
    for (const EventRecord &event : journal.events) {
        if (!validEventReferences(event.data, events) || !scopes(event.roundId, event.turnId, event.phaseId)
            || event.turnId > event.id || event.phaseId > event.id
            || (event.kindName() != QLatin1String("turn") && event.roundId > event.id)
            || (event.kindName() == QLatin1String("round") && event.roundId != event.id)
            || (event.kindName() == QLatin1String("turn") && event.turnId != event.id)
            || (event.kindName() == QLatin1String("phase") && event.phaseId != event.id))
            return fail("invalid event scope references");
        const EventRecord *parent = events.value(event.parentId, nullptr);
        if (event.kindName() == QLatin1String("turn")) {
            // Inserted turns keep causal ancestry but start their own range.
            if (event.phaseId != 0) return fail("turn cannot inherit a phase");
        } else if (event.kindName() == QLatin1String("phase")) {
            if (event.turnId != nearestTurns.value(event.parentId))
                return fail("phase belongs to a different turn");
        } else if (event.kindName() != QLatin1String("round")) {
            if (event.turnId != (parent ? parent->turnId : 0)
                || event.phaseId != (parent ? parent->phaseId : 0))
                return fail("event does not inherit its parent scope");
        }
        if (event.active() && !active.contains(event.id)
            && event.id != journal.roundScopeId) return fail("untracked active event");
    }
    previousId = 0;
    qint64 previousSequence = 0;
    for (const FactRecord &fact : journal.facts) {
        if (fact.id <= previousId || events.contains(fact.id) || !factKind(fact.kind)
            || !validEventReferences(fact.data, events)
            || fact.sequence != previousSequence + 1 || !events.contains(fact.eventId)
            || fact.eventId >= fact.id || !scopes(fact.roundId, fact.turnId, fact.phaseId)
            || fact.roundId >= fact.id || fact.turnId >= fact.id || fact.phaseId >= fact.id)
            return fail("invalid fact identity, order or scope references");
        const EventRecord *owner = events.value(fact.eventId);
        if (fact.turnId != owner->turnId || fact.phaseId != owner->phaseId)
            return fail("fact belongs to a different event scope");
        // Round is deliberately not compared: beginRound can update the first
        // turn's header after earlier facts were emitted, without rewriting them.
        previousId = fact.id;
        previousSequence = fact.sequence;
        maxId = qMax(maxId, fact.id);
    }
    // Every ID is allocated exactly once; rejecting holes also detects silently
    // dropped history records in a purportedly complete takeover checkpoint.
    if (maxId == std::numeric_limits<qint64>::max()
        || journal.nextId != maxId + 1
        || journal.nextId - 1 != journal.events.size() + journal.facts.size()
        || journal.nextSequence != previousSequence + 1) return fail("invalid history counters");
    return true;
}

static QVariant persistentPayload(const QVariant &value, const QString &key = QString())
{
    // Only these metadata IDs cross JSON as decimal strings. Card IDs and skill
    // instance IDs retain their existing value types and interpretation.
    if (key == QLatin1String("cause_event_id") || key == QLatin1String("execution_id")) {
        qint64 id = 0;
        // Preserve malformed input so strict restore rejects it, rather than
        // laundering a floating-point ID into a seemingly precise string.
        return parseScopeId(value, &id) ? QVariant(idString(id)) : value;
    }
    if (value.userType() == QMetaType::QVariantMap) {
        QVariantMap map = value.toMap();
        for (auto it = map.begin(); it != map.end(); ++it)
            it.value() = persistentPayload(it.value(), it.key());
        return map;
    }
    if (value.userType() == QMetaType::QVariantList) {
        QVariantList list = value.toList();
        for (QVariant &item : list) item = persistentPayload(item);
        return list;
    }
    return value;
}

static QVariantList recordsToVariant(const Records<EventRecord> &events)
{
    QVariantList result;
    for (const EventRecord &event : events) {
        QVariantMap map = eventMap(event);
        map.insert(QStringLiteral("data"), persistentPayload(event.data));
        result.append(map);
    }
    return result;
}

static bool writeEventRecord(SnapshotJsonWriter &writer, const EventRecord &event)
{
    return writer.beginObject()
        && writer.field(QStringLiteral("id"), idString(event.id))
        && writer.field(QStringLiteral("parent_id"), idString(event.parentId))
        && writer.field(QStringLiteral("kind"), event.kindName())
        && writer.field(QStringLiteral("round_id"), idString(event.roundId))
        && writer.field(QStringLiteral("turn_id"), idString(event.turnId))
        && writer.field(QStringLiteral("phase_id"), idString(event.phaseId))
        && writer.field(QStringLiteral("status"), event.statusName())
        && writer.field(QStringLiteral("outcome"), event.outcomeName())
        && writer.field(QStringLiteral("data"), persistentPayload(event.data))
        && writer.endObject();
}

static bool writeFactRecord(SnapshotJsonWriter &writer, const FactRecord &fact)
{
    return writer.beginObject()
        && writer.field(QStringLiteral("id"), idString(fact.id))
        && writer.field(QStringLiteral("sequence"), idString(fact.sequence))
        && writer.field(QStringLiteral("event_id"), idString(fact.eventId))
        && writer.field(QStringLiteral("kind"), fact.kind)
        && writer.field(QStringLiteral("round_id"), idString(fact.roundId))
        && writer.field(QStringLiteral("turn_id"), idString(fact.turnId))
        && writer.field(QStringLiteral("phase_id"), idString(fact.phaseId))
        && writer.field(QStringLiteral("data"), persistentPayload(fact.data))
        && writer.endObject();
}

static void remapPlayers(QVariant &value, const QMap<QString, QString> &mapping, const QString &key = QString())
{
    if (value.userType() == QMetaType::QVariantMap) {
        QVariantMap map = value.toMap();
        // Equipment provenance stores the player under holder, not skill_owner.
        if (key == QLatin1String("physical_equipment") && mapping.contains(map.value("holder").toString()))
            map["holder"] = mapping.value(map.value("holder").toString());
        for (auto it = map.begin(); it != map.end(); ++it) remapPlayers(it.value(), mapping, it.key());
        value = map;
    } else if (value.userType() == QMetaType::QVariantList) {
        QVariantList list = value.toList(); for (QVariant &item : list) remapPlayers(item, mapping, key); value = list;
    } else if (value.userType() == QMetaType::QString && mapping.contains(value.toString())
               && (key == QLatin1String("from") || key == QLatin1String("to") || key == QLatin1String("player")
                   || key == QLatin1String("target") || key == QLatin1String("actor") || key == QLatin1String("owner")
                   || key == QLatin1String("skill_owner") || key == QLatin1String("player_id")
                   || key == QLatin1String("targets") || key == QLatin1String("players") || key == QLatin1String("viewers")
                   || key == QLatin1String("source") || key == QLatin1String("invoker")
                   || key == QLatin1String("activation_owner") || key == QLatin1String("reason_player")
                   || key == QLatin1String("first_player") || key == QLatin1String("source_owner")
                   || key == QLatin1String("victim") || key == QLatin1String("killer")
                   || key == QLatin1String("turn_owner"))) {
        value = mapping.value(value.toString());
    }
}

} // namespace

struct ResolutionHistorySnapshot::Data : public QSharedData {
    QSharedPointer<Journal> journal;
};

struct ResolutionHistoryService::Data : public QSharedData {
    QSharedPointer<Journal> journal = QSharedPointer<Journal>::create();
    Index events, facts;
    PayloadCache payloadCache;
    QStringList lastTargetNames;
    QVariantList lastTargets;

    const QVariantList &targetValues(const QStringList &names) {
        if (lastTargetNames.size() != names.size() || lastTargetNames.constData() != names.constData()) {
            QVariantList values;
            values.reserve(names.size());
            for (const QString &name : names) values.append(name);
            lastTargetNames = names;
            lastTargets.swap(values);
        }
        return lastTargets;
    }

    const EventRecord *findParent(qint64 id, const QString &kind, bool includeSelf) const {
        while (id) {
            const auto position = events.byId.position(id);
            if (position < 0) return nullptr;
            const EventRecord &record = journal->events.at(position);
            if (includeSelf && record.kindName() == kind) return &record;
            includeSelf = true;
            id = record.parentId;
        }
        return nullptr;
    }

    Data() = default;
    // A detached service starts with an empty cache; journal values still share
    // their immutable backing maps through the existing persistent pages.
    Data(const Data &other) : QSharedData(other), journal(QSharedPointer<Journal>::create(*other.journal)), events(other.events), facts(other.facts) {}
    void rebuild() {
        events = Index(); facts = Index();
        for (qsizetype i = 0; i < journal->events.size(); ++i) events.add(journal->events.at(i), i);
        for (qsizetype i = 0; i < journal->facts.size(); ++i) facts.add(journal->facts.at(i), i, journal->facts.at(i).eventId);
    }
};

ResolutionHistorySnapshot::ResolutionHistorySnapshot() : d(new Data)
{
    auto journal = QSharedPointer<Journal>::create(); journal->complete = false; d->journal = journal;
}

ResolutionHistorySnapshot::ResolutionHistorySnapshot(const QSharedDataPointer<Data> &data) : d(data) {}
ResolutionHistorySnapshot::ResolutionHistorySnapshot(const ResolutionHistorySnapshot &other) = default;
ResolutionHistorySnapshot &ResolutionHistorySnapshot::operator=(const ResolutionHistorySnapshot &other) = default;
ResolutionHistorySnapshot::~ResolutionHistorySnapshot() = default;

QVariantMap ResolutionHistorySnapshot::serialize() const
{
    QVariantMap result;
    if (!d || !d->journal) { result.insert(QStringLiteral("complete"), false); return result; }
    result.insert(QStringLiteral("version"), 2);
    result.insert(QStringLiteral("coverage"), coverageMap(*d->journal));
    result.insert(QStringLiteral("complete"), isComplete());
    result.insert(QStringLiteral("next_id"), idString(d->journal->nextId));
    result.insert(QStringLiteral("next_sequence"), idString(d->journal->nextSequence));
    result.insert(QStringLiteral("round_scope_id"), idString(d->journal->roundScopeId));
    result.insert(QStringLiteral("events"), recordsToVariant(d->journal->events));
    QVariantList facts;
    for (const FactRecord &fact : d->journal->facts) {
        QVariantMap map = factMap(fact);
        map.insert(QStringLiteral("data"), persistentPayload(fact.data));
        facts.append(map);
    }
    result.insert(QStringLiteral("facts"), facts);
    QVariantList active; for (qint64 id : d->journal->active) active.append(idString(id));
    result.insert(QStringLiteral("active"), active);
    return result;
}

bool ResolutionHistorySnapshot::writeJson(SnapshotJsonWriter &writer) const
{
    if (!d || !d->journal) {
        return writer.beginObject()
            && writer.field(QStringLiteral("complete"), false)
            && writer.endObject();
    }
    if (!writer.beginObject()) return false;
    if (!writer.field(QStringLiteral("version"), 2)
        || !writer.field(QStringLiteral("coverage"), coverageMap(*d->journal))
        || !writer.field(QStringLiteral("complete"), isComplete())
        || !writer.field(QStringLiteral("next_id"), idString(d->journal->nextId))
        || !writer.field(QStringLiteral("next_sequence"), idString(d->journal->nextSequence))
        || !writer.field(QStringLiteral("round_scope_id"), idString(d->journal->roundScopeId))) return false;
    if (!writer.key(QStringLiteral("events")) || !writer.beginArray()) return false;
    for (const EventRecord &event : d->journal->events)
        if (!writeEventRecord(writer, event)) return false;
    if (!writer.endArray() || !writer.key(QStringLiteral("facts")) || !writer.beginArray()) return false;
    for (const FactRecord &fact : d->journal->facts)
        if (!writeFactRecord(writer, fact)) return false;
    if (!writer.endArray() || !writer.key(QStringLiteral("active")) || !writer.beginArray()) return false;
    for (qint64 id : d->journal->active)
        if (!writer.value(idString(id))) return false;
    return writer.endArray() && writer.endObject();
}

struct ResolutionHistoryChunkStore::Data {
    struct Entry {
        // Pins the page: a page that is still referenced is never modified in
        // place and its address is never reused, so the pointer keys its bytes.
        std::shared_ptr<const void> page;
        QString sha256;
        qint64 bytes = 0;
        int count = 0;
    };
    QString directory;
    QHash<const void *, Entry> cache;
    QHash<const void *, Entry> pending;
    // Chunk files this store wrote, whether or not that save succeeded.
    QSet<QString> created;
};

namespace {

constexpr int MaxChunkCount = 65536;
constexpr int MaxChunkRecords = 65536;
constexpr qint64 MaxChunkBytes = 32 * 1024 * 1024;
constexpr qint64 MaxTotalChunkBytes = qint64(1024) * 1024 * 1024;

QString chunkPath(const QString &directory, const QString &sha256)
{
    return directory + QLatin1Char('/') + sha256 + QStringLiteral(".json");
}

bool isLowerHexSha256(const QString &text)
{
    if (text.size() != 64) return false;
    for (QChar ch : text) {
        const ushort code = ch.unicode();
        if (!((code >= '0' && code <= '9') || (code >= 'a' && code <= 'f'))) return false;
    }
    return true;
}

QString sha256Of(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

// Makes <sha256>.json exist with exactly these bytes. A file that is already
// there and hashes to its own name is reused untouched.
bool ensureChunkFile(const QString &directory, const QString &sha256, const QByteArray &bytes,
                     bool *wrote, QString *error)
{
    const QString path = chunkPath(directory, sha256);
    const QFileInfo existing(path);
    if (existing.exists()) {
        if (existing.isFile() && !existing.isSymLink() && existing.size() == bytes.size()) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly) && sha256Of(file.readAll()) == sha256) return true;
        }
    } else if (!QDir().mkpath(directory)) {
        *error = QStringLiteral("cannot create history chunk directory");
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        *error = QStringLiteral("cannot write history chunk: %1").arg(file.errorString());
        return false;
    }
    *wrote = true;
    return true;
}

// Stores every page of one record list, in order. refs and the shared chunks
// list grow page by page so a failure still reports what was written.
template<typename T, typename WriteRecord>
bool storeRecordPages(const Records<T> &records, ResolutionHistoryChunkStore::Data &store,
                      WriteRecord writeRecord, QList<ResolutionHistoryChunkRef> *chunks,
                      QList<ResolutionHistoryChunkRef> *refs, QString *error)
{
    for (qsizetype index = 0; index < records.pageCount(); ++index) {
        const std::shared_ptr<QVector<T>> page = records.sharedPage(index);
        if (!page || qsizetype(page->size()) != records.pageRecordCount(index)) {
            *error = QStringLiteral("inconsistent resolution history page");
            return false;
        }
        ResolutionHistoryChunkStore::Data::Entry entry;
        const auto hit = store.cache.constFind(page.get());
        if (hit != store.cache.constEnd() && QFileInfo::exists(chunkPath(store.directory, hit->sha256))) {
            entry = hit.value();
        } else {
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            SnapshotJsonWriter writer(buffer);
            bool ok = writer.beginArray();
            for (const T &record : *page) {
                if (!ok) break;
                ok = writeRecord(writer, record);
            }
            if (!ok || !writer.endArray() || !writer.finish()) {
                *error = writer.error().isEmpty()
                    ? QStringLiteral("cannot serialize resolution history page") : writer.error();
                return false;
            }
            const QByteArray &bytes = buffer.data();
            if (bytes.size() > MaxChunkBytes) {
                *error = QStringLiteral("resolution history page is too large");
                return false;
            }
            entry.page = page;
            entry.sha256 = sha256Of(bytes);
            entry.bytes = bytes.size();
            entry.count = int(page->size());
            bool wrote = false;
            if (!ensureChunkFile(store.directory, entry.sha256, bytes, &wrote, error)) return false;
            if (wrote) store.created.insert(entry.sha256);
        }
        store.pending.insert(page.get(), entry);
        ResolutionHistoryChunkRef ref;
        ref.sha256 = entry.sha256;
        ref.bytes = entry.bytes;
        ref.count = entry.count;
        ref.created = store.created.contains(entry.sha256);
        if (chunks) chunks->append(ref);
        refs->append(ref);
    }
    return true;
}

bool writeChunkList(SnapshotJsonWriter &writer, const QString &key,
                    const QList<ResolutionHistoryChunkRef> &refs)
{
    if (!writer.key(key) || !writer.beginArray()) return false;
    for (const ResolutionHistoryChunkRef &ref : refs) {
        if (!writer.beginObject()
            || !writer.field(QStringLiteral("sha256"), ref.sha256)
            || !writer.field(QStringLiteral("count"), ref.count)
            || !writer.endObject()) return false;
    }
    return writer.endArray();
}

} // namespace

ResolutionHistoryChunkStore::ResolutionHistoryChunkStore(const QString &directory) : d(new Data)
{
    d->directory = directory;
}

ResolutionHistoryChunkStore::~ResolutionHistoryChunkStore() = default;

QString ResolutionHistoryChunkStore::directory() const { return d->directory; }

void ResolutionHistoryChunkStore::finishSave(bool succeeded)
{
    if (succeeded) d->cache.swap(d->pending);
    d->pending.clear();
}

void ResolutionHistoryChunkStore::releasePages()
{
    d->cache.clear();
    d->pending.clear();
}

bool ResolutionHistorySnapshot::writeJsonChunked(SnapshotJsonWriter &writer,
                                                 ResolutionHistoryChunkStore &store,
                                                 QList<ResolutionHistoryChunkRef> *chunks,
                                                 QString *error) const
{
    QString localError;
    if (!error) error = &localError;
    if (!d || !d->journal) return writeJson(writer);
    const Journal &journal = *d->journal;
    ResolutionHistoryChunkStore::Data &state = *store.d;
    state.pending.clear();
    QList<ResolutionHistoryChunkRef> eventRefs, factRefs;
    if (!storeRecordPages(journal.events, state, writeEventRecord, chunks, &eventRefs, error)
        || !storeRecordPages(journal.facts, state, writeFactRecord, chunks, &factRefs, error))
        return false;
    if (!writer.beginObject()
        || !writer.field(QStringLiteral("version"), ChunkedHistoryVersion)
        || !writer.field(QStringLiteral("coverage"), coverageMap(journal))
        || !writer.field(QStringLiteral("complete"), isComplete())
        || !writer.field(QStringLiteral("next_id"), idString(journal.nextId))
        || !writer.field(QStringLiteral("next_sequence"), idString(journal.nextSequence))
        || !writer.field(QStringLiteral("round_scope_id"), idString(journal.roundScopeId))
        || !writeChunkList(writer, QStringLiteral("event_chunks"), eventRefs)
        || !writeChunkList(writer, QStringLiteral("fact_chunks"), factRefs)
        || !writer.key(QStringLiteral("active")) || !writer.beginArray()) {
        *error = writer.error();
        return false;
    }
    for (qint64 id : journal.active) {
        if (!writer.value(idString(id))) { *error = writer.error(); return false; }
    }
    if (!writer.endArray() || !writer.endObject()) { *error = writer.error(); return false; }
    return true;
}

namespace {

struct ChunkSpec {
    QString sha256;
    int count = 0;
};

bool readChunkList(const QJsonObject &history, const QString &key, QList<ChunkSpec> *specs,
                   QString *error)
{
    const QJsonValue value = history.value(key);
    if (!value.isArray()) {
        *error = QStringLiteral("history %1 is missing or not an array").arg(key);
        return false;
    }
    const QJsonArray array = value.toArray();
    if (array.size() > MaxChunkCount) {
        *error = QStringLiteral("history %1 lists too many chunks").arg(key);
        return false;
    }
    for (const QJsonValue &item : array) {
        const QJsonObject object = item.toObject();
        const QJsonValue sha = object.value(QStringLiteral("sha256"));
        const QJsonValue count = object.value(QStringLiteral("count"));
        if (!item.isObject() || object.size() != 2 || !sha.isString() || !count.isDouble()
            || !isLowerHexSha256(sha.toString())
            || std::floor(count.toDouble()) != count.toDouble()
            || count.toDouble() < 1 || count.toDouble() > MaxChunkRecords) {
            *error = QStringLiteral("history %1 has a malformed chunk entry").arg(key);
            return false;
        }
        ChunkSpec spec;
        spec.sha256 = sha.toString();
        spec.count = int(count.toDouble());
        specs->append(spec);
    }
    return true;
}

// Appends the verified records of every listed chunk to out.
bool readChunks(const QList<ChunkSpec> &specs, const QString &chunkDir, qint64 *totalBytes,
                QJsonArray *out, QString *error)
{
    for (const ChunkSpec &spec : specs) {
        const QString path = chunkPath(chunkDir, spec.sha256);
        const QFileInfo info(path);
        if (!info.isFile() || info.isSymLink()) {
            *error = QStringLiteral("history chunk %1 is missing or not a regular file").arg(spec.sha256);
            return false;
        }
        if (info.size() > MaxChunkBytes || *totalBytes + info.size() > MaxTotalChunkBytes) {
            *error = QStringLiteral("history chunk %1 exceeds the size limit").arg(spec.sha256);
            return false;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("history chunk %1 cannot be read").arg(spec.sha256);
            return false;
        }
        const QByteArray bytes = file.readAll();
        if (file.error() != QFileDevice::NoError || bytes.size() != info.size()) {
            *error = QStringLiteral("history chunk %1 cannot be read").arg(spec.sha256);
            return false;
        }
        *totalBytes += bytes.size();
        if (sha256Of(bytes) != spec.sha256) {
            *error = QStringLiteral("history chunk %1 failed hash verification").arg(spec.sha256);
            return false;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
            *error = QStringLiteral("history chunk %1 is not a JSON array").arg(spec.sha256);
            return false;
        }
        const QJsonArray records = document.array();
        if (records.size() != spec.count) {
            *error = QStringLiteral("history chunk %1 holds %2 records, expected %3")
                .arg(spec.sha256).arg(records.size()).arg(spec.count);
            return false;
        }
        for (const QJsonValue &record : records) out->append(record);
    }
    return true;
}

} // namespace

bool ResolutionHistorySnapshot::isChunkedJson(const QJsonObject &history)
{
    const QJsonValue version = history.value(QStringLiteral("version"));
    return version.isDouble() && version.toDouble() == ChunkedHistoryVersion;
}

bool ResolutionHistorySnapshot::expandChunkedJson(QJsonObject *history, const QString &chunkDir,
                                                  QString *error)
{
    QString localError;
    if (!error) error = &localError;
    if (!history || !isChunkedJson(*history)) return true;
    if (history->contains(QStringLiteral("events")) || history->contains(QStringLiteral("facts"))) {
        *error = QStringLiteral("chunked history must not carry inline records");
        return false;
    }
    QList<ChunkSpec> eventSpecs, factSpecs;
    if (!readChunkList(*history, QStringLiteral("event_chunks"), &eventSpecs, error)
        || !readChunkList(*history, QStringLiteral("fact_chunks"), &factSpecs, error))
        return false;
    qint64 totalBytes = 0;
    QJsonArray events, facts;
    if (!readChunks(eventSpecs, chunkDir, &totalBytes, &events, error)
        || !readChunks(factSpecs, chunkDir, &totalBytes, &facts, error))
        return false;
    history->remove(QStringLiteral("event_chunks"));
    history->remove(QStringLiteral("fact_chunks"));
    history->insert(QStringLiteral("version"), 2);
    history->insert(QStringLiteral("events"), events);
    history->insert(QStringLiteral("facts"), facts);
    return true;
}

bool ResolutionHistorySnapshot::chunkFileNames(const QJsonObject &history, QStringList *fileNames,
                                               QString *error)
{
    QString localError;
    if (!error) error = &localError;
    if (!fileNames) return false;
    fileNames->clear();
    if (!isChunkedJson(history)) return true;
    QList<ChunkSpec> specs;
    if (!readChunkList(history, QStringLiteral("event_chunks"), &specs, error)
        || !readChunkList(history, QStringLiteral("fact_chunks"), &specs, error))
        return false;
    QSet<QString> seen;
    for (const ChunkSpec &spec : specs) {
        if (seen.contains(spec.sha256)) continue;
        seen.insert(spec.sha256);
        fileNames->append(spec.sha256 + QStringLiteral(".json"));
    }
    return true;
}

bool ResolutionHistorySnapshot::deserialize(const QVariantMap &serialized, ResolutionHistorySnapshot *snapshot, QString *error)
{
    auto fail = [error](const char *message) {
        if (error) *error = QString::fromLatin1(message);
        return false;
    };
    qint64 version = 0;
    const QVariant versionValue = serialized.value(QStringLiteral("version"));
    if (versionValue.userType() == QMetaType::Double) {
        if (versionValue.toDouble() == 1.0) version = 1;
        else if (versionValue.toDouble() == 2.0) version = 2;
    } else if (!parseId(versionValue, &version)) {
        version = 0;
    }
    const bool supportedVersion = version == 1 || version == 2;
    if (!snapshot || !supportedVersion
        || serialized.value(QStringLiteral("complete")).userType() != QMetaType::Bool
        || !serialized.value(QStringLiteral("complete")).toBool()) return fail("unsupported or incomplete snapshot");
    for (const QString &key : {QStringLiteral("events"), QStringLiteral("facts"), QStringLiteral("active")})
        if (serialized.value(key).userType() != QMetaType::QVariantList) return fail("invalid snapshot collection");
    auto journal = QSharedPointer<Journal>::create();
    if (version == 1) {
        // Version 1 predates later producers. Preserve only its original
        // guaranteed kinds, even when a newer kind happens to be present.
        journal->coveredEvents = {QStringLiteral("game"), QStringLiteral("round"),
            QStringLiteral("turn"), QStringLiteral("phase"), QStringLiteral("skill"),
            QStringLiteral("use_card"), QStringLiteral("respond_card"), QStringLiteral("damage"),
            QStringLiteral("move_cards"), QStringLiteral("extra_turn")};
        journal->coveredFacts = {QStringLiteral("actual_damage"), QStringLiteral("move"),
            QStringLiteral("use_card"), QStringLiteral("respond_card"), QStringLiteral("damage_component")};
    } else {
        if (serialized.value(QStringLiteral("coverage")).userType() != QMetaType::QVariantMap)
            return fail("missing snapshot coverage");
        const QVariantMap coverage = serialized.value(QStringLiteral("coverage")).toMap();
        if (coverage.size() != 2) return fail("invalid snapshot coverage");
        const auto readCoverage = [](const QVariant &value, const QSet<QString> &supported,
                                     QSet<QString> *covered) {
            if (value.userType() != QMetaType::QVariantList) return false;
            for (const QVariant &item : value.toList()) {
                if (item.userType() != QMetaType::QString || !supported.contains(item.toString())
                    || covered->contains(item.toString())) return false;
                covered->insert(item.toString());
            }
            return true;
        };
        if (!readCoverage(coverage.value(QStringLiteral("events")), eventKinds(), &journal->coveredEvents)
            || !readCoverage(coverage.value(QStringLiteral("facts")), factKinds(), &journal->coveredFacts))
            return fail("invalid snapshot coverage kinds");
    }
    if (!parseId(serialized.value(QStringLiteral("next_id")), &journal->nextId)
        || !parseId(serialized.value(QStringLiteral("next_sequence")), &journal->nextSequence)
        || !parseScopeId(serialized.value(QStringLiteral("round_scope_id")), &journal->roundScopeId))
        return fail("invalid snapshot counters or round scope");
    auto readScopes = [](const QVariantMap &map, qint64 *round, qint64 *turn, qint64 *phase) {
        return parseScopeId(map.value(QStringLiteral("round_id")), round)
            && parseScopeId(map.value(QStringLiteral("turn_id")), turn)
            && parseScopeId(map.value(QStringLiteral("phase_id")), phase);
    };
    for (const QVariant &value : serialized.value(QStringLiteral("events")).toList()) {
        if (value.userType() != QMetaType::QVariantMap) return fail("invalid event object");
        const QVariantMap map = value.toMap();
        EventRecord record;
        if (!parseId(map.value(QStringLiteral("id")), &record.id)
            || !parseScopeId(map.value(QStringLiteral("parent_id")), &record.parentId)
            || !readScopes(map, &record.roundId, &record.turnId, &record.phaseId)
            || map.value(QStringLiteral("kind")).userType() != QMetaType::QString
            || map.value(QStringLiteral("status")).userType() != QMetaType::QString
            || map.value(QStringLiteral("outcome")).userType() != QMetaType::QString
            || map.value(QStringLiteral("data")).userType() != QMetaType::QVariantMap)
            return fail("invalid event fields");
        record.kindIndex = labelIndex(map.value(QStringLiteral("kind")).toString(), eventNames);
        const QString status = map.value(QStringLiteral("status")).toString();
        const QString outcome = map.value(QStringLiteral("outcome")).toString();
        if (record.kindIndex == InvalidLabel || (status != QLatin1String("active") && status != QLatin1String("finished"))
            || (status == QLatin1String("active") ? !outcome.isEmpty() : !terminalOutcome(outcome)))
            return fail("invalid event identity, order or status");
        record.emptyOutcome = outcome.isEmpty() && !outcome.isNull();
        if (status == QLatin1String("finished")) record.resultIndex = labelIndex(outcome, terminalNames);
        bool valid = false;
        record.data = cleanMap(map.value(QStringLiteral("data")).toMap(), &valid);
        if (!valid) return fail("invalid event payload");
        journal->events.append(record);
    }
    for (const QVariant &value : serialized.value(QStringLiteral("facts")).toList()) {
        if (value.userType() != QMetaType::QVariantMap) return fail("invalid fact object");
        const QVariantMap map = value.toMap();
        FactRecord record;
        if (!parseId(map.value(QStringLiteral("id")), &record.id)
            || !parseId(map.value(QStringLiteral("sequence")), &record.sequence)
            || !parseId(map.value(QStringLiteral("event_id")), &record.eventId)
            || !readScopes(map, &record.roundId, &record.turnId, &record.phaseId)
            || map.value(QStringLiteral("kind")).userType() != QMetaType::QString
            || map.value(QStringLiteral("data")).userType() != QMetaType::QVariantMap)
            return fail("invalid fact fields");
        record.kind = map.value(QStringLiteral("kind")).toString();
        bool valid = false;
        record.data = cleanMap(map.value(QStringLiteral("data")).toMap(), &valid);
        if (!valid) return fail("invalid fact payload");
        journal->facts.append(record);
    }
    for (const QVariant &value : serialized.value(QStringLiteral("active")).toList()) {
        qint64 id = 0;
        if (!parseId(value, &id)) return fail("invalid active scope");
        journal->active.append(id);
    }
    if (!validateJournal(*journal, error)) return false;
    auto data = QSharedDataPointer<Data>(new Data);
    data->journal = journal;
    *snapshot = ResolutionHistorySnapshot(data);
    return true;
}

bool ResolutionHistorySnapshot::isComplete() const
{
    if (!d || !d->journal || !d->journal->complete || d->journal->contextEventId) return false;
    for (qint64 activeId : d->journal->active) {
        auto it = std::find_if(d->journal->events.cbegin(), d->journal->events.cend(), [activeId](const EventRecord &event) { return event.id == activeId; });
        if (it == d->journal->events.cend() || it->kindName() != QLatin1String("round")) return false;
    }
    return true;
}

bool ResolutionHistorySnapshot::remapPlayerIds(const QMap<QString, QString> &mapping, QString *error)
{
    if (!isComplete()) { if (error) *error = QStringLiteral("snapshot is incomplete"); return false; }
    auto journal = QSharedPointer<Journal>::create(*d->journal);
    for (qsizetype i = 0; i < journal->events.size(); ++i) { EventRecord event = journal->events.at(i); QVariant value = event.data; remapPlayers(value, mapping); event.data = value.toMap(); journal->events.set(i, event); }
    for (qsizetype i = 0; i < journal->facts.size(); ++i) { FactRecord fact = journal->facts.at(i); QVariant value = fact.data; remapPlayers(value, mapping); fact.data = value.toMap(); journal->facts.set(i, fact); }
    auto data = QSharedDataPointer<Data>(new Data); data->journal = journal; d = data; return true;
}

ResolutionHistoryService::ResolutionHistoryService() : d(new Data)
{
    d->journal->coveredEvents = eventKinds();
    d->journal->coveredFacts = factKinds();
}
ResolutionHistoryService::~ResolutionHistoryService() = default;

qint64 ResolutionHistoryService::beginEvent(const QString &kind, const QVariantMap &data, bool activate)
{
    d.detach();
    Journal &j = *d->journal;
    const Scope scope = scopeFor(j, d->events);
    bool valid = false;
    const QVariantMap clean = cleanMap(data, &valid);
    const auto kindIndex = labelIndex(kind, eventNames);
    if (!valid || kindIndex == InvalidLabel || j.nextId == std::numeric_limits<qint64>::max()) {
        markJournalIncomplete(j, "beginEvent", QStringLiteral("kind=%1 clean=%2").arg(kind).arg(valid));
        return 0;
    }
    EventRecord event;
    event.id = j.nextId++;
    event.parentId = j.active.isEmpty() ? 0 : j.active.constLast();
    event.kindIndex = kindIndex;
    event.roundId = scope.roundId;
    event.turnId = scope.turnId;
    event.phaseId = scope.phaseId;
    event.data = kind == QLatin1String("skill") ? d->payloadCache.intern(clean) : clean;
    if (kind == QLatin1String("round")) event.roundId = event.id;
    if (kind == QLatin1String("turn")) { event.turnId = event.id; event.phaseId = 0; }
    if (kind == QLatin1String("phase")) event.phaseId = event.id;
    d->events.add(event, j.events.size());
    j.events.append(event);
    if (activate) j.active.append(event.id);
    return event.id;
}

void ResolutionHistoryService::finishEvent(qint64 id, const QString &outcome)
{
    const auto resultIndex = labelIndex(outcome, terminalNames);
    if (resultIndex == InvalidLabel) return;
    d.detach(); Journal &j = *d->journal;
    const auto position = d->events.byId.position(id);
    if (position < 0) return;
    if (!j.events.at(position).active()) return;
    EventRecord &record = j.events.writableAt(position);
    record.resultIndex = resultIndex;
    if (!j.active.isEmpty() && j.active.constLast() == id) j.active.removeLast();
    else j.active.removeAll(id);
    if (j.roundScopeId == id) j.roundScopeId = 0;
}

void ResolutionHistoryService::updateEvent(qint64 id, const QVariantMap &data)
{
    d.detach();
    bool valid = false; const QVariantMap clean = cleanMap(data, &valid);
    if (!valid) {
        markJournalIncomplete(*d->journal, "updateEvent", QStringLiteral("event=%1").arg(id));
        return;
    }
    const auto position = d->events.byId.position(id);
    if (position < 0) return;
    EventRecord record = d->journal->events.at(position);
    for (auto it = clean.cbegin(); it != clean.cend(); ++it) record.data.insert(it.key(), it.value());
    if (record.kindName() == QLatin1String("skill")) record.data = d->payloadCache.intern(record.data);
    d->journal->events.set(position, record);
}

qint64 ResolutionHistoryService::appendFact(qint64 eventId, const QString &kind, const QVariantMap &data,
                                             const QStringList *targets)
{
    d.detach();
    Journal &j = *d->journal;
    if (d->events.byId.position(eventId) < 0) return 0;
    bool valid = false;
    const QVariantMap clean = cleanMap(data, &valid);
    if (!valid || !factKind(kind) || j.nextId == std::numeric_limits<qint64>::max()
        || j.nextSequence == std::numeric_limits<qint64>::max()) {
        markJournalIncomplete(j, "appendFact", QStringLiteral("kind=%1 clean=%2").arg(kind).arg(valid));
        return 0;
    }
    const Scope scope = scopeFor(j, d->events);
    FactRecord fact;
    fact.id = j.nextId++;
    fact.sequence = j.nextSequence++;
    fact.eventId = eventId;
    fact.kind = kind;
    fact.roundId = scope.roundId;
    fact.turnId = scope.turnId;
    fact.phaseId = scope.phaseId;
    fact.data = kind == QLatin1String("skill_invoked") ? d->payloadCache.intern(clean) : clean;
    // The supplied names are strings by construction. The untyped payload
    // still goes through the full validator, including legacy target lists.
    if (targets) fact.data.insert(QStringLiteral("targets"), d->targetValues(*targets));
    d->facts.add(fact, j.facts.size(), fact.eventId);
    j.facts.append(fact);
    return fact.id;
}

qint64 ResolutionHistoryService::beginRound(const QVariantMap &data)
{
    d.detach();
    Journal &j = *d->journal;
    bool valid = false;
    const QVariantMap clean = cleanMap(data, &valid);
    if (!valid || j.nextId == std::numeric_limits<qint64>::max()) {
        markJournalIncomplete(j, "beginRound", QStringLiteral("clean=%1").arg(valid));
        return 0;
    }
    // A broken last turn can bypass RoundEnd. Close only the history lifecycle;
    // do not replay game callbacks or leave an orphan active round in snapshots.
    if (j.roundScopeId) finishEvent(j.roundScopeId, QStringLiteral("interrupted"));
    EventRecord round;
    round.id = j.nextId++;
    round.parentId = j.active.isEmpty() ? 0 : j.active.constLast();
    round.kindIndex = labelIndex(QStringLiteral("round"), eventNames);
    round.roundId = round.id;
    round.data = clean;
    d->events.add(round, j.events.size());
    j.events.append(round);
    j.roundScopeId = round.id;
    // Round boundaries occur inside the first turn. Only its header changes;
    // previously emitted facts retain the scope in which they occurred.
    const Scope scope = scopeFor(j, d->events);
    if (scope.turnId) {
        const qsizetype position = d->events.byId.position(scope.turnId);
        EventRecord turn = j.events.at(position);
        if (turn.active()) {
            if (turn.roundId) d->events.byRound[turn.roundId].removeAll(position);
            turn.roundId = round.id;
            auto &positions = d->events.byRound[round.id];
            positions.insert(std::lower_bound(positions.begin(), positions.end(), position), position);
            j.events.set(position, turn);
        }
    }
    return round.id;
}

void ResolutionHistoryService::endRound(const QString &outcome)
{
    const qint64 id = d->journal->roundScopeId;
    if (!id || !terminalOutcome(outcome)) return;
    finishEvent(id, outcome);
    d.detach(); d->journal->roundScopeId = 0;
}
qint64 ResolutionHistoryService::currentEventId() const { return d->journal->active.isEmpty() ? 0 : d->journal->active.constLast(); }

QVariantMap ResolutionHistoryService::event(qint64 id) const
{
    const auto position = d->events.byId.position(id);
    return position < 0 ? QVariantMap() : eventMap(d->journal->events.at(position));
}

qint64 ResolutionHistoryService::currentEventIdOfKind(const QString &kind) const
{
    const auto *record = d->findParent(currentEventId(), kind, true);
    return record ? record->id : 0;
}

QVariantMap ResolutionHistoryService::findParent(qint64 id, const QString &kind, bool includeSelf) const
{
    const auto *record = d->findParent(id, kind, includeSelf);
    return record ? eventMap(*record) : QVariantMap();
}

namespace {
struct Query {
    qint64 after = 0, watermark = 0;
    int limit = 100;
};

static bool parseQuery(const QVariantMap &filter, qint64 maximum, bool facts, Query *query)
{
    static const QSet<QString> fields = {QStringLiteral("kind"), QStringLiteral("round_id"),
        QStringLiteral("turn_id"), QStringLiteral("phase_id"), QStringLiteral("from"),
        QStringLiteral("to"), QStringLiteral("player"), QStringLiteral("skill_owner"),
        QStringLiteral("skill_name"), QStringLiteral("after"), QStringLiteral("limit"),
        QStringLiteral("watermark")};
    for (auto it = filter.cbegin(); it != filter.cend(); ++it) {
        if (!fields.contains(it.key()) && !(facts && it.key() == QLatin1String("event_id"))) return false;
        if (it.key().endsWith(QLatin1String("_id")) || it.key() == QLatin1String("after")
            || it.key() == QLatin1String("watermark") || it.key() == QLatin1String("limit")) {
            qint64 value = 0;
            if (!it.value().isValid() || it.value().isNull() || !parseScopeId(it.value(), &value)) return false;
            if (it.key() == QLatin1String("after")) query->after = value;
            if (it.key() == QLatin1String("limit")) {
                if (value <= 0 || value > std::numeric_limits<int>::max()) return false;
                query->limit = int(value);
            }
        } else {
            if (it.value().userType() != QMetaType::QString) return false;
            if (it.key() == QLatin1String("kind")
                && !(facts ? factKind(it.value().toString()) : eventKind(it.value().toString()))) return false;
        }
    }
    query->watermark = maximum;
    if (filter.contains(QStringLiteral("watermark"))) {
        if (!parseScopeId(filter.value(QStringLiteral("watermark")), &query->watermark)
            || query->watermark > maximum) return false;
    }
    return true;
}

static const QVector<qsizetype> *queryCandidates(const Index &index, const QVariantMap &filter, bool facts)
{
    static const QVector<qsizetype> empty;
    const QVector<qsizetype> *best = nullptr;
    auto consider = [&best](const QVector<qsizetype> *candidate) {
        if (!best || candidate->size() < best->size()) best = candidate;
    };
    if (filter.contains(QStringLiteral("kind"))) {
        const QString kind = filter.value(QStringLiteral("kind")).toString();
        const auto it = index.byKind.constFind(kind);
        consider(it == index.byKind.cend() ? &empty : &it.value());
        if (facts && index.completeMoveEndpoints && kind == QLatin1String("move")) {
            const auto considerEndpoint = [&](const QString &field, const auto &positions) {
                const auto value = filter.constFind(field);
                if (value == filter.cend()) return;
                const auto rows = positions.constFind(value->toString());
                consider(rows == positions.cend() ? &empty : &rows.value());
            };
            considerEndpoint(QStringLiteral("from"), index.movesFrom);
            considerEndpoint(QStringLiteral("to"), index.movesTo);
        }
    }
    const std::array<std::pair<QString, const QHash<qint64, QVector<qsizetype>> *>, 4> scopes = {{
        {QStringLiteral("round_id"), &index.byRound}, {QStringLiteral("turn_id"), &index.byTurn},
        {QStringLiteral("phase_id"), &index.byPhase}, {QStringLiteral("event_id"), &index.byEvent}}};
    for (const auto &scope : scopes) {
        if (!filter.contains(scope.first)) continue;
        qint64 id = 0; parseScopeId(filter.value(scope.first), &id);
        if (!id) continue; // Zero scopes are unindexed. runQuery rechecks every requested field.
        auto it = scope.second->constFind(id);
        consider(it == scope.second->cend() ? &empty : &it.value());
    }
    return best;
}

static QVariantMap queryResult(const QString &alias, const QVariantList &items,
                               const Query &query, bool more, bool complete,
                               bool attributionComplete, bool valid, const QString &cursorKey)
{
    QVariantMap result{{alias, items}, {QStringLiteral("items"), items},
        {QStringLiteral("has_more"), more}, {QStringLiteral("complete"), complete && valid},
        {QStringLiteral("attribution_complete"), attributionComplete && valid},
        {QStringLiteral("watermark"), idString(query.watermark)},
        {QStringLiteral("next_after"), items.isEmpty() ? QVariant(idString(query.after))
            : items.constLast().toMap().value(cursorKey)}};
    if (!valid) result.insert(QStringLiteral("error"), QStringLiteral("invalid_query"));
    return result;
}

template<typename T, typename Cursor, typename Mapper>
static QVariantMap runQuery(const Records<T> &records, const Index &index,
                            const QVariantMap &filter, qint64 maximum, bool complete,
                            bool facts, Cursor cursor, Mapper mapper)
{
    Query query;
    const QString alias = facts ? QStringLiteral("facts") : QStringLiteral("events");
    const QString cursorKey = facts ? QStringLiteral("sequence") : QStringLiteral("id");
    if (!parseQuery(filter, maximum, facts, &query))
        return queryResult(alias, {}, query, false, false, false, false, cursorKey);
    const auto *candidates = queryCandidates(index, filter, facts);
    const qsizetype size = candidates ? candidates->size() : records.size();
    // Index lists are append ordered. Seek directly past the cursor so paging
    // never repeatedly walks all previous records in the selected scope.
    qsizetype low = 0, high = size;
    while (low < high) {
        const qsizetype middle = low + (high - low) / 2;
        const auto &record = records.at(candidates ? candidates->at(middle) : middle);
        if (cursor(record) <= query.after) low = middle + 1;
        else high = middle;
    }
    QVariantList result;
    bool more = false, attributionComplete = complete;
    for (qsizetype i = low; i < size; ++i) {
        const auto &record = records.at(candidates ? candidates->at(i) : i);
        if (cursor(record) > query.watermark) break;
        if (!matchText(filter, QStringLiteral("kind"), record.kindName())
            || !matchScope(filter, QStringLiteral("round_id"), record.roundId)
            || !matchScope(filter, QStringLiteral("turn_id"), record.turnId)
            || !matchScope(filter, QStringLiteral("phase_id"), record.phaseId)) continue;
        // parseQuery admits event_id only for facts. Delay map construction
        // and decimal conversion until the row actually belongs to this page.
        if constexpr (std::is_same_v<T, FactRecord>) {
            if (!matchScope(filter, QStringLiteral("event_id"), record.eventId)) continue;
        }
        // Unknown source attribution cannot become a proof of absence merely
        // because the caller requested a specific owner or skill.
        if (record.data.contains(QStringLiteral("attribution_complete"))
            && !record.data.value(QStringLiteral("attribution_complete")).toBool()) attributionComplete = false;
        if (!matchAttribution(filter, record.data)) continue;
        if (result.size() >= query.limit) { more = true; break; }
        result.append(mapper(record));
    }
    return queryResult(alias, result, query, more, complete, attributionComplete, true, cursorKey);
}
} // namespace

QVariantMap ResolutionHistoryService::queryEvents(const QVariantMap &filter) const
{
    QVariantMap result = runQuery(d->journal->events, d->events, filter, d->journal->nextId - 1,
        d->journal->complete, false, [](const EventRecord &record) { return record.id; }, eventMap);
    const bool covered = !result.contains(QStringLiteral("error"))
        && queryCovered(filter, d->journal->coveredEvents, eventKinds());
    result.insert(QStringLiteral("coverage_complete"), covered);
    result.insert(QStringLiteral("complete"), result.value(QStringLiteral("complete")).toBool() && covered);
    return result;
}

QVariantMap ResolutionHistoryService::queryFacts(const QVariantMap &filter) const
{
    QVariantMap result = runQuery(d->journal->facts, d->facts, filter, d->journal->nextSequence - 1,
        d->journal->complete, true, [](const FactRecord &record) { return record.sequence; }, factMap);
    const bool covered = !result.contains(QStringLiteral("error"))
        && queryCovered(filter, d->journal->coveredFacts, factKinds());
    result.insert(QStringLiteral("coverage_complete"), covered);
    result.insert(QStringLiteral("complete"), result.value(QStringLiteral("complete")).toBool() && covered);
    return result;
}

QVariantMap ResolutionHistoryService::currentScopes() const
{
    const Scope scope = scopeFor(*d->journal, d->events);
    return {{QStringLiteral("round_id"), idString(scope.roundId)},
        {QStringLiteral("turn_id"), idString(scope.turnId)},
        {QStringLiteral("phase_id"), idString(scope.phaseId)}};
}

ResolutionHistorySnapshot ResolutionHistoryService::snapshot() const
{
    auto data = QSharedDataPointer<ResolutionHistorySnapshot::Data>(new ResolutionHistorySnapshot::Data);
    // Journal copies only persistent roots, counters and the small active stack.
    // The growing query indexes remain owned exclusively by the live service.
    data->journal = QSharedPointer<Journal>::create(*d->journal);
    return ResolutionHistorySnapshot(data);
}

bool ResolutionHistoryService::restore(const ResolutionHistorySnapshot &snapshot, QString *error)
{
    if (d->journal->contextEventId || !snapshot.isComplete()) {
        if (error) *error = QStringLiteral("snapshot or live cleanup context is not at a safe boundary");
        return false;
    }
    if (!snapshot.d || !snapshot.d->journal || !validateJournal(*snapshot.d->journal, error)) return false;
    d.detach();
    d->journal = QSharedPointer<Journal>::create(*snapshot.d->journal);
    d->rebuild();
    d->payloadCache.clear();
    d->lastTargetNames.clear();
    d->lastTargets.clear();
    return true;
}

bool ResolutionHistoryService::hasActiveContext() const
{
    return !d || !d->journal || d->journal->contextEventId != 0;
}

void ResolutionHistoryService::swap(ResolutionHistoryService &prepared) noexcept
{
    if (this != &prepared)
        d.swap(prepared.d);
}

struct ResolutionHistoryContextGuard::Data {
    QSharedPointer<Journal> journal;
    QVector<qint64> previousActive;
    qint64 previousContext = 0;
};

ResolutionHistoryContextGuard::ResolutionHistoryContextGuard(ResolutionHistoryService &service,
                                                             qint64 eventId, bool enabled)
{
    if (!enabled) return;
    service.d.detach();
    if (service.d->events.byId.position(eventId) < 0) return;
    d = std::make_unique<Data>();
    d->journal = service.d->journal;
    d->previousActive = d->journal->active;
    d->previousContext = d->journal->contextEventId;
    // Keep causal ancestry available to findParent without reopening the event.
    d->journal->active = {eventId};
    d->journal->contextEventId = eventId;
}

ResolutionHistoryContextGuard::~ResolutionHistoryContextGuard() noexcept
{
    if (!d) return;
    // Unbalanced cleanup cannot silently leave an apparently safe checkpoint.
    if (d->journal->active.size() != 1
        || d->journal->active.constFirst() != d->journal->contextEventId) {
        // Name the abandoned context event: its kind and status identify the
        // owner that finished or replaced it inside the guard.
        QString context;
        for (const EventRecord &record : d->journal->events)
            if (record.id == d->journal->contextEventId) {
                context = record.kindName() + QLatin1Char('/') + record.statusName();
                break;
            }
        qWarning().noquote() << "[HISTORY] context guard ended unbalanced: active="
                             << d->journal->active << "context=" << d->journal->contextEventId
                             << context << "previous_active=" << d->previousActive;
        markJournalIncomplete(*d->journal, "contextGuard", context);
    }
    d->journal->active.swap(d->previousActive);
    d->journal->contextEventId = d->previousContext;
}

ResolutionHistoryEventGuard::ResolutionHistoryEventGuard(ResolutionHistoryService &history,
                                                         const QString &kind,
                                                         const QVariantMap &data,
                                                         bool enabled, bool activate)
    : service(enabled ? &history : nullptr),
      eventId(enabled ? history.beginEvent(kind, data, activate) : 0),
      uncaughtAtConstruction(std::uncaught_exceptions())
{
}

ResolutionHistoryEventGuard::~ResolutionHistoryEventGuard()
{
    if (!service || finished)
        return;
    service->finishEvent(eventId, std::uncaught_exceptions() > uncaughtAtConstruction
                                      ? QStringLiteral("aborted")
                                      : QStringLiteral("completed"));
}

qint64 ResolutionHistoryEventGuard::id() const { return eventId; }

void ResolutionHistoryEventGuard::update(const QVariantMap &data)
{
    if (service && !finished)
        service->updateEvent(eventId, data);
}

void ResolutionHistoryEventGuard::finish(const QString &outcome)
{
    if (service && !finished) {
        service->finishEvent(eventId, outcome);
        finished = true;
    }
}
