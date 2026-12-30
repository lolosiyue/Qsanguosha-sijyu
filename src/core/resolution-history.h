#ifndef RESOLUTION_HISTORY_H
#define RESOLUTION_HISTORY_H

#include <QList>
#include <QSharedDataPointer>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <memory>

class QJsonObject;
class SnapshotJsonWriter;

// One journal page stored as <directory>/<sha256>.json by a chunked snapshot.
struct ResolutionHistoryChunkRef
{
    QString sha256;
    qint64 bytes = 0;
    int count = 0;
    // True when the store wrote the file itself, so whoever owns the folder may
    // delete it again. A file that was already there and matched is not ours.
    bool created = false;
};

// Writes journal pages as content-addressed files and remembers which page
// objects it already hashed, so a snapshot only pays for pages that changed.
// Not thread-safe: use it from the one thread that saves snapshots.
class ResolutionHistoryChunkStore
{
public:
    struct Data;

    explicit ResolutionHistoryChunkStore(const QString &directory);
    ~ResolutionHistoryChunkStore();
    ResolutionHistoryChunkStore(const ResolutionHistoryChunkStore &) = delete;
    ResolutionHistoryChunkStore &operator=(const ResolutionHistoryChunkStore &) = delete;

    QString directory() const;
    // Ends the save started by ResolutionHistorySnapshot::writeJsonChunked. Only
    // a successful save replaces the page cache, so a failed one costs nothing.
    void finishSave(bool succeeded);
    // Drops every pinned page; the owner calls this once nothing can save anymore.
    void releasePages();

private:
    friend class ResolutionHistorySnapshot;
    std::unique_ptr<Data> d;
};

// Immutable, pure-value checkpoint of a ResolutionHistoryService journal.
class ResolutionHistorySnapshot
{
public:
    // Version 3 keeps the records out of line: event_chunks / fact_chunks list
    // the page files instead of events / facts. Versions 1 and 2 stay inline.
    static constexpr int ChunkedHistoryVersion = 3;

    ResolutionHistorySnapshot();
    ResolutionHistorySnapshot(const ResolutionHistorySnapshot &other);
    ResolutionHistorySnapshot &operator=(const ResolutionHistorySnapshot &other);
    ~ResolutionHistorySnapshot();

    QVariantMap serialize() const;
    bool writeJson(SnapshotJsonWriter &writer) const;
    // Writes the version 3 object. Every page file is written before the object
    // is emitted. chunks receives each referenced page as soon as it is stored,
    // so a failed call still reports the files it created.
    bool writeJsonChunked(SnapshotJsonWriter &writer, ResolutionHistoryChunkStore &store,
                          QList<ResolutionHistoryChunkRef> *chunks,
                          QString *error = nullptr) const;
    static bool isChunkedJson(const QJsonObject &history);
    // Rewrites a version 3 object as inline version 2 by reading and verifying
    // its page files from chunkDir. Any other version is left untouched.
    static bool expandChunkedJson(QJsonObject *history, const QString &chunkDir,
                                  QString *error = nullptr);
    // File names (<sha256>.json, distinct) a version 3 object refers to; empty
    // for inline history. Validates the shape of the lists only.
    static bool chunkFileNames(const QJsonObject &history, QStringList *fileNames,
                               QString *error = nullptr);
    static bool deserialize(const QVariantMap &serialized,
                            ResolutionHistorySnapshot *snapshot,
                            QString *error = nullptr);
    bool isComplete() const;
    bool remapPlayerIds(const QMap<QString, QString> &mapping, QString *error = nullptr);

private:
    struct Data;
    explicit ResolutionHistorySnapshot(const QSharedDataPointer<Data> &data);
    QSharedDataPointer<Data> d;
    friend class ResolutionHistoryService;
};

// Room-owned, dependency-free journal for authoritative resolution history.
// Values accepted by this service are copied as primitive QVariant trees only.
class ResolutionHistoryService
{
public:
    ResolutionHistoryService();
    ~ResolutionHistoryService();

    // Inactive events preserve a batch's sibling ancestry until explicitly entered.
    qint64 beginEvent(const QString &kind, const QVariantMap &data = {}, bool activate = true);
    void finishEvent(qint64 id, const QString &outcome = QStringLiteral("completed"));
    void updateEvent(qint64 id, const QVariantMap &data);
    // A typed target list can be shared across repeated confirmations. It
    // is recorded as the same ordered QVariantList as a generic payload.
    qint64 appendFact(qint64 eventId, const QString &kind, const QVariantMap &data,
                      const QStringList *targets = nullptr);

    qint64 beginRound(const QVariantMap &data = {});
    void endRound(const QString &outcome = QStringLiteral("completed"));

    qint64 currentEventId() const;
    // Nearest enclosing event of this kind, including the current event.
    qint64 currentEventIdOfKind(const QString &kind) const;
    QVariantMap event(qint64 id) const;
    QVariantMap findParent(qint64 id, const QString &kind,
                           bool includeSelf = false) const;
    // complete includes origin coverage of the requested kind(s); imported
    // older journals can be structurally valid but lack a new kind's history.
    QVariantMap queryEvents(const QVariantMap &filter) const;
    QVariantMap queryFacts(const QVariantMap &filter) const;
    QVariantMap currentScopes() const;

    ResolutionHistorySnapshot snapshot() const;
    bool restore(const ResolutionHistorySnapshot &snapshot, QString *error = nullptr);

    // True only for the temporary context used while attributing exception
    // cleanup; active event/round ancestry can still be part of a valid snapshot.
    bool hasActiveContext() const;

    // Allocation-free publication primitive. The caller must serialize access
    // and ensure no transient context/RAII event operation is active.
    void swap(ResolutionHistoryService &prepared) noexcept;

private:
    struct Data;
    QSharedDataPointer<Data> d;
    friend class ResolutionHistoryContextGuard;
};

// Re-enter only the attribution context of an already recorded event while
// exception cleanup runs; the event's terminal outcome remains unchanged.
class ResolutionHistoryContextGuard
{
public:
    ResolutionHistoryContextGuard(ResolutionHistoryService &service, qint64 eventId,
                                  bool enabled = true);
    ~ResolutionHistoryContextGuard() noexcept;
    ResolutionHistoryContextGuard(const ResolutionHistoryContextGuard &) = delete;
    ResolutionHistoryContextGuard &operator=(const ResolutionHistoryContextGuard &) = delete;
private:
    struct Data;
    std::unique_ptr<Data> d;
};

// RAII lifecycle helper for integrations that may leave resolution by exception.
class ResolutionHistoryEventGuard
{
public:
    ResolutionHistoryEventGuard(ResolutionHistoryService &service, const QString &kind,
                                const QVariantMap &data = {}, bool enabled = true,
                                bool activate = true);
    ~ResolutionHistoryEventGuard();
    ResolutionHistoryEventGuard(const ResolutionHistoryEventGuard &) = delete;
    ResolutionHistoryEventGuard &operator=(const ResolutionHistoryEventGuard &) = delete;

    qint64 id() const;
    void update(const QVariantMap &data);
    void finish(const QString &outcome = QStringLiteral("completed"));

private:
    ResolutionHistoryService *service = nullptr;
    qint64 eventId = 0;
    bool finished = false;
    int uncaughtAtConstruction = 0;
};

#endif // RESOLUTION_HISTORY_H
