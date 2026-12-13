#ifndef GAME_SNAPSHOT_SERVICE_H
#define GAME_SNAPSHOT_SERVICE_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include "resolution-history.h"

class GameSnapshot;
class Room;

// Shared between the Room thread (saveSnapshot/publish) and the GUI thread
// (finalizeManifest, queries). Every member below the mutex is guarded by it.
// The one exception is the page cache inside the chunk store: only the saving
// (Room) thread touches it, and releaseHistoryPages() clears it after that
// thread has stopped.
// The service outlives its Room (the Server keeps it by player id), so it must
// not touch the Room after detachRoom().
class GameSnapshotService
{
public:
    enum class StoragePolicy { Automatic, InMemory, DiskBacked };

    explicit GameSnapshotService(Room &room,
                                 StoragePolicy policy = StoragePolicy::Automatic);
    ~GameSnapshotService();

    // Called when the Room is about to go away: stop capturing and drop the
    // in-memory snapshot bodies (the files on disk stay authoritative).
    void detachRoom();
    // Releases the journal pages the history chunk store pins for reuse. Call it
    // only once the Room's worker threads have stopped, so no save can race it.
    void releaseHistoryPages();
    void setTakeoverSession(bool takeover);
    bool isTakeoverSession() const;
    // Number of snapshot records currently retained (after budget pruning).
    int publishedSnapshotCount() const;

    void saveSnapshot(const QString &type, const QString &playerName = QString());
    QSharedPointer<GameSnapshot> getSnapshot(int turnCount) const;
    QSharedPointer<GameSnapshot> getSnapshotBySerial(quint64 turnSerial) const;
    quint64 getNextTurnSerial() const;
    QString getSnapshotDir() const;
    void setReplayPath(const QString &path);
    QString getReplayPath() const;
    QString getSessionId() const;
    bool finalizeManifest(const QString &replayPath, QString *error = nullptr) const;
    static bool copyFinalizedManifest(const QString &sourceManifestPath,
                                     const QString &replayPath, QString *error = nullptr);

private:
    friend struct GameSnapshotServiceTestAccess;

    struct SnapshotRecord {
        QSharedPointer<GameSnapshot> snapshot;
        QString path;
        QByteArray sha256;
        qint64 bytes = 0;
        quint64 turnSerial = 0;
        int turnCount = 0;
        QString currentPlayer;
        int playerTurnCount = 0;
        // Paths of the history chunk files this snapshot refers to (distinct).
        QStringList chunks;
    };

    // One history chunk file, shared by every retained snapshot that lists it.
    struct ChunkInfo {
        qint64 bytes = 0;
        int refCount = 0;
        // The store wrote the file, so it may be deleted once nobody uses it.
        bool createdHere = false;
    };

    // Requires m_snapshotMutex to be held by the caller.
    QSharedPointer<GameSnapshot> loadDiskSnapshot(const SnapshotRecord &record) const;
    // chunks are the history pages the saved file refers to, stored in chunkDir.
    bool publishSnapshot(const QSharedPointer<GameSnapshot> &snapshot,
                         const QString &path, QString *error = nullptr,
                         const QString &chunkDir = QString(),
                         const QList<ResolutionHistoryChunkRef> &chunks = QList<ResolutionHistoryChunkRef>());
    // Deletes chunk files a save created but no published snapshot refers to.
    void discardUnpublishedChunks(const QString &chunkDir,
                                  const QList<ResolutionHistoryChunkRef> &chunks);
    // Capture, write and publish one turn snapshot. Takes no lock while doing the heavy work.
    // phaseMs receives the time spent capturing the state, writing the file and publishing.
    void captureTurnSnapshot(Room *room, quint64 turnSerial, const QString &replayPath,
                             const QSharedPointer<ResolutionHistoryChunkStore> &chunkStore,
                             qint64 phaseMs[3]);
    // Requires m_snapshotMutex to be held; returns the one-line summary the first
    // time it is called for a session that had a replay path, otherwise an empty string.
    QString takeSummaryLocked();

    Room *m_room;
    mutable QMutex m_snapshotMutex;
    QList<SnapshotRecord> m_snapshots;
    // Chunk file path -> usage across m_snapshots, and the bytes of all of them.
    QHash<QString, ChunkInfo> m_chunks;
    qint64 m_chunkBytes = 0;
    // Replaced only by setReplayPath; the page cache inside it belongs to the saving thread.
    QSharedPointer<ResolutionHistoryChunkStore> m_chunkStore;
    QString m_replayPath;
    QString m_sessionId;
    quint64 m_nextTurnSerial;
    StoragePolicy m_storagePolicy;
    bool m_takeoverSession = false;
    // Set once finalizeManifest() wrote the manifest next to the snapshots, so
    // the snapshot files are part of the saved replay and must outlive this service.
    mutable bool m_manifestInPlace = false;
    bool m_summaryLogged = false;
    int m_attemptedCount = 0;
    int m_publishedCount = 0;
    int m_prunedCount = 0;
    qint64 m_maxSaveMs = 0;
    // Session totals for capture, write and publish; the room thread waits for all three.
    qint64 m_totalPhaseMs[3] = {0, 0, 0};
    mutable QSharedPointer<GameSnapshot> m_loadedSnapshot;
    mutable QString m_loadedSnapshotPath;
    mutable QByteArray m_loadedSnapshotHash;
};

#endif
