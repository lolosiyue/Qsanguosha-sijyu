#include "game-snapshot-service.h"

#include "game-snapshot.h"
#include "room.h"
#include "settings.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace {
const qint64 IoChunk = 64 * 1024;

QByteArray hashFile(QFile &file)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(IoChunk);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError)
            return QByteArray();
        hash.addData(chunk);
    }
    return hash.result().toHex();
}

QByteArray hashPath(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? hashFile(file) : QByteArray();
}

bool copyStreaming(const QString &sourcePath, const QString &targetPath,
                   const QByteArray &expectedHash)
{
    QFile input(sourcePath);
    if (!input.open(QIODevice::ReadOnly))
        return false;
    QSaveFile output(targetPath);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(IoChunk);
        if (chunk.isEmpty() && input.error() != QFileDevice::NoError)
            return false;
        if (output.write(chunk) != chunk.size())
            return false;
        hash.addData(chunk);
    }
    // Verify the bytes actually copied before publishing the destination.
    if (expectedHash.isEmpty() || hash.result().toHex() != expectedHash)
        return false;
    input.close();
    return output.commit();
}

// Copies history chunk files into targetDir. A chunk is named after the SHA-256
// of its bytes, so the name doubles as the expected hash of the copy.
bool copyChunkFiles(const QStringList &sourcePaths, const QString &targetDir,
                    QSet<QString> *copied)
{
    for (const QString &source : sourcePaths) {
        const QFileInfo sourceInfo(source);
        const QString target = targetDir + QLatin1Char('/') + sourceInfo.fileName();
        if (copied->contains(target))
            continue;
        if (QFileInfo(targetDir).isSymLink() || !QDir().mkpath(targetDir)
            || QFileInfo(target).isSymLink())
            return false;
        // Already in place: only make sure the file is there.
        const bool inPlace = QDir::cleanPath(source) == QDir::cleanPath(target);
        if (inPlace ? !sourceInfo.isFile()
                    : !copyStreaming(source, target, sourceInfo.completeBaseName().toLatin1()))
            return false;
        copied->insert(target);
    }
    return true;
}

int playerTurnCount(const GlobalSnapshot &state)
{
    for (const PlayerSnapshot &player : state.players) {
        if (player.objectName == state.currentPlayer)
            return player.marks.value(QStringLiteral("Global_TurnCount"), 0) + 1;
    }
    return -1;
}

// Per-session cap on the files kept on disk: the snapshot files plus the history
// chunks they refer to. A turn adds a snapshot of roughly 0.8 MB and the history
// pages that changed since the previous turn.
qint64 snapshotBudgetBytes()
{
    const int megabytes = qMax(16, Config.value("recorder/snapshotBudgetMB", 128).toInt());
    return static_cast<qint64>(megabytes) * 1024 * 1024;
}

const int MaxUnsupportedReasonChars = 600;
}

GameSnapshotService::GameSnapshotService(Room &room, StoragePolicy policy)
    : m_room(&room), m_nextTurnSerial(0), m_storagePolicy(policy)
{
    if (m_storagePolicy == StoragePolicy::Automatic) {
#if QT_POINTER_SIZE == 4
        m_storagePolicy = StoragePolicy::DiskBacked;
#else
        m_storagePolicy = StoragePolicy::InMemory;
#endif
    }
}

GameSnapshotService::~GameSnapshotService()
{
    // Nobody else can hold a reference any more, so the members are read directly
    // except for the summary helper, which documents that it expects the lock.
    QString summary;
    {
        QMutexLocker lock(&m_snapshotMutex);
        summary = takeSummaryLocked();
    }
    if (!summary.isEmpty())
        qInfo().noquote() << summary;

    // A session that never wrote its manifest next to the snapshots leaves orphan
    // files behind (the replay was not saved, or the manifest went to another folder
    // and carries its own copies). Remove exactly the files this service wrote and
    // verified by size; never recurse and never touch anything that is not listed.
    if (m_replayPath.isEmpty() || m_manifestInPlace)
        return;
    for (const SnapshotRecord &record : m_snapshots) {
        const QFileInfo info(record.path);
        if (info.isFile() && !info.isSymLink() && info.size() == record.bytes)
            QFile::remove(record.path);
    }
    // History chunks the store wrote get the same treatment; one it merely found
    // and reused was somebody else's file and stays.
    for (auto chunk = m_chunks.cbegin(); chunk != m_chunks.cend(); ++chunk) {
        if (!chunk.value().createdHere)
            continue;
        const QFileInfo info(chunk.key());
        if (info.isFile() && !info.isSymLink() && info.size() == chunk.value().bytes)
            QFile::remove(chunk.key());
    }
    // Fails harmlessly when the directory still holds anything else.
    if (m_chunkStore)
        QDir().rmdir(m_chunkStore->directory());
    QDir().rmdir(GameSnapshot::getSnapshotDir(m_replayPath));
}

void GameSnapshotService::releaseHistoryPages()
{
    QSharedPointer<ResolutionHistoryChunkStore> store;
    {
        QMutexLocker lock(&m_snapshotMutex);
        store = m_chunkStore;
    }
    // The saving thread is the only user of the page cache and has stopped.
    if (store)
        store->releasePages();
}

void GameSnapshotService::detachRoom()
{
    QList<QSharedPointer<GameSnapshot> > released;
    QSharedPointer<GameSnapshot> releasedLoaded;
    QString summary;
    {
        QMutexLocker lock(&m_snapshotMutex);
        m_room = nullptr;
        for (SnapshotRecord &record : m_snapshots) {
            if (record.snapshot)
                released << record.snapshot;
            record.snapshot.clear();
        }
        releasedLoaded = m_loadedSnapshot;
        m_loadedSnapshot.clear();
        m_loadedSnapshotPath.clear();
        m_loadedSnapshotHash.clear();
        summary = takeSummaryLocked();
    }
    // The snapshot bodies are freed here, outside the lock.
    released.clear();
    releasedLoaded.clear();
    if (!summary.isEmpty())
        qInfo().noquote() << summary;
}

void GameSnapshotService::setTakeoverSession(bool takeover)
{
    QMutexLocker lock(&m_snapshotMutex);
    m_takeoverSession = takeover;
}

bool GameSnapshotService::isTakeoverSession() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return m_takeoverSession;
}

int GameSnapshotService::publishedSnapshotCount() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return static_cast<int>(m_snapshots.size());
}

QString GameSnapshotService::takeSummaryLocked()
{
    if (m_summaryLogged || m_replayPath.isEmpty())
        return QString();
    m_summaryLogged = true;
    qint64 retainedBytes = 0;
    for (const SnapshotRecord &record : m_snapshots)
        retainedBytes += record.bytes;
    return QStringLiteral("GameSnapshotService: session %1 attempted=%2 published=%3 retained=%4 "
                          "retainedBytes=%5 pruned=%6 maxSaveMs=%7 captureMs=%8 writeMs=%9 "
                          "publishMs=%10 chunks=%11 chunkBytes=%12")
        .arg(m_sessionId)
        .arg(m_attemptedCount)
        .arg(m_publishedCount)
        .arg(m_snapshots.size())
        .arg(retainedBytes)
        .arg(m_prunedCount)
        .arg(m_maxSaveMs)
        .arg(m_totalPhaseMs[0])
        .arg(m_totalPhaseMs[1])
        .arg(m_totalPhaseMs[2])
        .arg(m_chunks.size())
        .arg(m_chunkBytes);
}

void GameSnapshotService::saveSnapshot(const QString &type, const QString &playerName)
{
    Q_UNUSED(playerName);
    Room *room = nullptr;
    QString replayPath;
    QSharedPointer<ResolutionHistoryChunkStore> chunkStore;
    quint64 turnSerial = 0;
    {
        QMutexLocker lock(&m_snapshotMutex);
        if (type != QStringLiteral("turn") || !m_room || m_replayPath.isEmpty())
            return;
        turnSerial = ++m_nextTurnSerial;
        if (!Config.EnableAI || Config.DisableLua)
            return;
        ++m_attemptedCount;
        room = m_room;
        replayPath = m_replayPath;
        chunkStore = m_chunkStore;
    }

    // The Room destructor waits for the room thread before the Room goes away, so
    // `room` stays valid for the whole capture even if detachRoom() ran meanwhile.
    QElapsedTimer timer;
    timer.start();
    qint64 phaseMs[3] = {0, 0, 0};
    captureTurnSnapshot(room, turnSerial, replayPath, chunkStore, phaseMs);
    const qint64 elapsedMs = timer.elapsed();
    QMutexLocker lock(&m_snapshotMutex);
    m_maxSaveMs = qMax(m_maxSaveMs, elapsedMs);
    for (int i = 0; i < 3; ++i)
        m_totalPhaseMs[i] += phaseMs[i];
}

void GameSnapshotService::captureTurnSnapshot(
    Room *room, quint64 turnSerial, const QString &replayPath,
    const QSharedPointer<ResolutionHistoryChunkStore> &chunkStore, qint64 phaseMs[3])
{
    QElapsedTimer phaseTimer;
    phaseTimer.start();
    const QString type = QStringLiteral("turn");
    room->setTag(QStringLiteral("ReplaySnapshotTurnSerial"), QString::number(turnSerial));
    QSharedPointer<GameSnapshot> snapshot(new GameSnapshot(room));
    room->removeTag(QStringLiteral("ReplaySnapshotTurnSerial"));
    phaseMs[0] = phaseTimer.restart();
    snapshot->setTurnSerial(turnSerial);
    snapshot->setSnapshotType(type);
    snapshot->setReplayPath(replayPath);
    snapshot->setDescription(QStringLiteral("Turn %1").arg(turnSerial));

    const QString snapshotDir = GameSnapshot::getSnapshotDir(replayPath);
    QDir dir;
    if (!dir.exists(snapshotDir) && !dir.mkpath(snapshotDir)) {
        qWarning() << "GameSnapshotService: failed to create snapshot directory" << snapshotDir;
        return;
    }
    const QString filename = GameSnapshot::generateSnapshotFilename(
        static_cast<int>(turnSerial), QStringLiteral("turn"));
    const QString filepath = snapshotDir + QStringLiteral("/") + filename;
    // Always stream: the room thread is blocked for the whole save at every turn start,
    // and the buffered path builds a QVariant tree, a QJsonDocument and indented bytes of
    // the full resolution history first, which costs several times the time and disk.
    // The history pages go to their own files and are written only once, so the cost
    // of a turn no longer grows with the length of the game.
    const QString chunkDir = chunkStore ? chunkStore->directory() : QString();
    QList<ResolutionHistoryChunkRef> chunks;
    if (!snapshot->save(filepath, GameSnapshot::SaveMode::Streaming, chunkStore.data(), &chunks)) {
        // Name every reason the node was rejected, not only the first one, so a
        // later node that fails for a new reason can be told apart in the log.
        QString reasons = snapshot->getState().unsupportedState.join(QStringLiteral("; "));
        if (reasons.size() > MaxUnsupportedReasonChars)
            reasons = reasons.left(MaxUnsupportedReasonChars) + QStringLiteral("...");
        qWarning() << "GameSnapshotService: failed to save eligible turn snapshot"
                   << filepath << "reason:" << snapshot->getError()
                   << "unsupportedState:" << reasons;
        discardUnpublishedChunks(chunkDir, chunks);
        return;
    }
    phaseMs[1] = phaseTimer.restart();

    QString publishError;
    if (!publishSnapshot(snapshot, filepath, &publishError, chunkDir, chunks)) {
        qWarning() << "GameSnapshotService: failed to publish eligible turn snapshot"
                   << filepath << "reason:" << publishError;
        discardUnpublishedChunks(chunkDir, chunks);
    }
    phaseMs[2] = phaseTimer.elapsed();
}

bool GameSnapshotService::publishSnapshot(const QSharedPointer<GameSnapshot> &snapshot,
                                          const QString &path, QString *error,
                                          const QString &chunkDir,
                                          const QList<ResolutionHistoryChunkRef> &chunks)
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (!snapshot)
        return fail(QStringLiteral("snapshot is null"));
    if (path.isEmpty())
        return fail(QStringLiteral("snapshot path is empty"));

    SnapshotRecord record;
    record.path = path;
    record.turnSerial = snapshot->getTurnSerial();
    record.turnCount = snapshot->getTurnCount();
    const GlobalSnapshot state = snapshot->getState();
    record.currentPlayer = state.currentPlayer;
    record.playerTurnCount = playerTurnCount(state);
    record.sha256 = hashPath(path);
    if (record.playerTurnCount < 0 || record.sha256.isEmpty()) {
        return fail(QStringLiteral("invalid snapshot metadata or unreadable snapshot file"));
    }
    record.bytes = QFileInfo(path).size();
    if (m_storagePolicy == StoragePolicy::InMemory)
        record.snapshot = snapshot;
    // The same page can appear twice in one snapshot; a record counts it once.
    QHash<QString, ResolutionHistoryChunkRef> chunkUses;
    for (const ResolutionHistoryChunkRef &ref : chunks) {
        const QString chunkPath = chunkDir + QLatin1Char('/') + ref.sha256 + QStringLiteral(".json");
        if (chunkUses.contains(chunkPath))
            continue;
        chunkUses.insert(chunkPath, ref);
        record.chunks << chunkPath;
    }

    // Files evicted by the per-session budget are removed after the lock is released.
    QStringList evictedPaths;
    QList<QSharedPointer<GameSnapshot> > evictedBodies;
    {
        QMutexLocker lock(&m_snapshotMutex);
        // A detached service no longer pins snapshot bodies in memory.
        if (!m_room)
            record.snapshot.clear();
        // Every snapshot embeds the whole resolution history, so only the newest body
        // stays in memory; getSnapshot() reads an older node back from its file.
        if (!m_snapshots.isEmpty() && m_snapshots.last().snapshot) {
            evictedBodies << m_snapshots.last().snapshot;
            m_snapshots.last().snapshot.clear();
        }
        m_snapshots.append(record);
        ++m_publishedCount;
        // Count the new record's chunks before pruning: the prune loop must see them
        // as in use, or it would delete a page the newest snapshot still needs.
        for (auto use = chunkUses.cbegin(); use != chunkUses.cend(); ++use) {
            ChunkInfo &chunk = m_chunks[use.key()];
            if (chunk.refCount == 0) {
                chunk.bytes = use.value().bytes;
                m_chunkBytes += chunk.bytes;
            }
            ++chunk.refCount;
            chunk.createdHere = chunk.createdHere || use.value().created;
        }

        qint64 retainedBytes = m_chunkBytes;
        for (const SnapshotRecord &retained : m_snapshots)
            retainedBytes += retained.bytes;
        const qint64 budget = snapshotBudgetBytes();
        while (retainedBytes > budget && m_snapshots.size() > 1) {
            SnapshotRecord oldest = m_snapshots.takeFirst();
            retainedBytes -= oldest.bytes;
            ++m_prunedCount;
            if (m_loadedSnapshotPath == oldest.path) {
                m_loadedSnapshot.clear();
                m_loadedSnapshotPath.clear();
                m_loadedSnapshotHash.clear();
            }
            evictedPaths << oldest.path;
            if (oldest.snapshot)
                evictedBodies << oldest.snapshot;
            for (const QString &chunkPath : oldest.chunks) {
                const auto chunk = m_chunks.find(chunkPath);
                if (chunk == m_chunks.end() || --chunk->refCount > 0)
                    continue;
                retainedBytes -= chunk->bytes;
                m_chunkBytes -= chunk->bytes;
                // A file that was already there is not ours to delete.
                if (chunk->createdHere)
                    evictedPaths << chunkPath;
                m_chunks.erase(chunk);
            }
        }
    }
    evictedBodies.clear();
    for (const QString &evicted : evictedPaths)
        QFile::remove(evicted);
    return true;
}

void GameSnapshotService::discardUnpublishedChunks(const QString &chunkDir,
                                                   const QList<ResolutionHistoryChunkRef> &chunks)
{
    QStringList unused;
    {
        QMutexLocker lock(&m_snapshotMutex);
        for (const ResolutionHistoryChunkRef &ref : chunks) {
            const QString chunkPath = chunkDir + QLatin1Char('/') + ref.sha256 + QStringLiteral(".json");
            if (ref.created && !m_chunks.contains(chunkPath) && !unused.contains(chunkPath))
                unused << chunkPath;
        }
    }
    for (const QString &chunkPath : unused)
        QFile::remove(chunkPath);
}

QSharedPointer<GameSnapshot> GameSnapshotService::loadDiskSnapshot(
    const SnapshotRecord &record) const
{
    // Hash on every access so the one-entry cache cannot hide tampering.
    const QByteArray actualHash = hashPath(record.path);
    if (actualHash.isEmpty() || actualHash != record.sha256)
        return QSharedPointer<GameSnapshot>();
    if (m_loadedSnapshot && m_loadedSnapshotPath == record.path
        && m_loadedSnapshotHash == actualHash)
        return m_loadedSnapshot;
    m_loadedSnapshot.clear();
    m_loadedSnapshotPath.clear();
    m_loadedSnapshotHash.clear();
    QSharedPointer<GameSnapshot> snapshot(new GameSnapshot);
    if (!snapshot->load(record.path, record.sha256))
        return QSharedPointer<GameSnapshot>();
    const GlobalSnapshot state = snapshot->getState();
    if (snapshot->getTurnSerial() != record.turnSerial
        || snapshot->getTurnCount() != record.turnCount
        || state.currentPlayer != record.currentPlayer
        || playerTurnCount(state) != record.playerTurnCount)
        return QSharedPointer<GameSnapshot>();
    m_loadedSnapshot = snapshot;
    m_loadedSnapshotPath = record.path;
    m_loadedSnapshotHash = actualHash;
    return snapshot;
}

QSharedPointer<GameSnapshot> GameSnapshotService::getSnapshot(int turnCount) const
{
    QMutexLocker lock(&m_snapshotMutex);
    for (const SnapshotRecord &record : m_snapshots)
        if (record.turnCount == turnCount)
            return record.snapshot ? record.snapshot : loadDiskSnapshot(record);
    return QSharedPointer<GameSnapshot>();
}

QSharedPointer<GameSnapshot> GameSnapshotService::getSnapshotBySerial(quint64 turnSerial) const
{
    QMutexLocker lock(&m_snapshotMutex);
    for (const SnapshotRecord &record : m_snapshots)
        if (record.turnSerial == turnSerial)
            return record.snapshot ? record.snapshot : loadDiskSnapshot(record);
    return QSharedPointer<GameSnapshot>();
}

quint64 GameSnapshotService::getNextTurnSerial() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return m_nextTurnSerial + 1;
}

QString GameSnapshotService::getSnapshotDir() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return m_replayPath.isEmpty() ? QString() : GameSnapshot::getSnapshotDir(m_replayPath);
}

void GameSnapshotService::setReplayPath(const QString &path)
{
    QMutexLocker lock(&m_snapshotMutex);
    m_replayPath = path;
    if (!path.isEmpty()) {
        // The pages of one session live in one folder next to its snapshots.
        const QString chunkDir = GameSnapshot::getSnapshotDir(path) + QStringLiteral("/history");
        if (!m_chunkStore || m_chunkStore->directory() != chunkDir)
            m_chunkStore = QSharedPointer<ResolutionHistoryChunkStore>::create(chunkDir);
    }
    if (!path.isEmpty() && m_sessionId.isEmpty()) {
        m_sessionId = QUuid::createUuid().toString();
        m_sessionId.remove(QLatin1Char('{'));
        m_sessionId.remove(QLatin1Char('}'));
    }
}

QString GameSnapshotService::getReplayPath() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return m_replayPath;
}

QString GameSnapshotService::getSessionId() const
{
    QMutexLocker lock(&m_snapshotMutex);
    return m_sessionId;
}

bool GameSnapshotService::finalizeManifest(const QString &replayPath, QString *error) const
{
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    // Work from a copy of the session state so the room thread is never blocked
    // behind the hashing and copying below.
    QList<SnapshotRecord> records;
    QString sessionId;
    QString sessionSnapshotDir;
    {
        QMutexLocker lock(&m_snapshotMutex);
        records = m_snapshots;
        sessionId = m_sessionId;
        if (!m_replayPath.isEmpty())
            sessionSnapshotDir = GameSnapshot::getSnapshotDir(m_replayPath);
    }
    if (replayPath.isEmpty()) return fail(QStringLiteral("replay path is empty"));
    if (sessionId.isEmpty()) return fail(QStringLiteral("snapshot session id is empty"));
    const QByteArray replayHash = hashPath(replayPath);
    if (replayHash.isEmpty()) return fail(QStringLiteral("cannot open replay: %1").arg(replayPath));
    const QString manifestDir = GameSnapshot::getSnapshotDir(replayPath);
    if (QFileInfo(manifestDir).isSymLink()) return fail(QStringLiteral("invalid snapshot output directory"));
    QDir dir;
    if (!dir.exists(manifestDir) && !dir.mkpath(manifestDir))
        return fail(QStringLiteral("cannot create snapshot directory: %1").arg(manifestDir));

    // The manifest sits next to the snapshots when every record already lives in
    // the manifest directory; then the files themselves are part of the saved replay.
    const QString cleanManifestDir = QDir::cleanPath(manifestDir);
    bool inPlace = records.isEmpty()
        ? QDir::cleanPath(sessionSnapshotDir) == cleanManifestDir : true;
    QSet<QString> copiedChunks;
    QJsonArray entries;
    for (const SnapshotRecord &record : records) {
        const QString name = GameSnapshot::generateSnapshotFilename(
            static_cast<int>(record.turnSerial), QStringLiteral("turn"));
        // Each record knows where its own file was written; do not recompute it
        // from the current replay path.
        const QString sourcePath = record.path;
        const QString targetPath = manifestDir + QStringLiteral("/") + name;
        if (QDir::cleanPath(QFileInfo(sourcePath).absolutePath()) != cleanManifestDir)
            inPlace = false;
        if (QFileInfo(targetPath).isSymLink()) return fail(QStringLiteral("invalid snapshot output file"));
        if (hashPath(sourcePath) != record.sha256)
            return fail(QStringLiteral("snapshot hash mismatch: %1").arg(sourcePath));
        if (QDir::cleanPath(sourcePath) != QDir::cleanPath(targetPath)
            && !copyStreaming(sourcePath, targetPath, record.sha256))
            return fail(QStringLiteral("cannot copy snapshot: %1").arg(targetPath));
        // The history pages travel with the snapshot that lists them.
        if (!copyChunkFiles(record.chunks, manifestDir + QStringLiteral("/history"), &copiedChunks))
            return fail(QStringLiteral("cannot copy history chunks of snapshot: %1").arg(targetPath));
        QJsonObject entry;
        entry.insert(QStringLiteral("file"), name);
        entry.insert(QStringLiteral("sha256"), QString::fromLatin1(record.sha256));
        entry.insert(QStringLiteral("turnSerial"), QString::number(record.turnSerial));
        entry.insert(QStringLiteral("playerName"), record.currentPlayer);
        entry.insert(QStringLiteral("playerTurnCount"), record.playerTurnCount);
        entries.append(entry);
    }
    QJsonObject manifest;
    manifest.insert(QStringLiteral("schema"), QStringLiteral("qsanguosha-takeover-manifest-v1"));
    manifest.insert(QStringLiteral("sessionId"), sessionId);
    manifest.insert(QStringLiteral("replaySha256"), QString::fromLatin1(replayHash));
    manifest.insert(QStringLiteral("snapshots"), entries);
    const QString path = manifestDir + QStringLiteral("/manifest.json");
    if (QFileInfo(path).isSymLink()) return fail(QStringLiteral("invalid snapshot manifest output"));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return fail(QStringLiteral("cannot write manifest: %1").arg(path));
    const QByteArray payload = QJsonDocument(manifest).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit())
        return fail(QStringLiteral("cannot commit manifest: %1").arg(path));
    if (inPlace) {
        // The snapshot files are now referenced by a saved manifest; the destructor
        // must leave them alone.
        QMutexLocker lock(&m_snapshotMutex);
        m_manifestInPlace = true;
    }
    return true;
}

bool GameSnapshotService::copyFinalizedManifest(const QString &sourceManifestPath,
                                                const QString &replayPath, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error) *error = message;
        return false;
    };
    QFile source(sourceManifestPath);
    if (!source.open(QIODevice::ReadOnly)) return fail(QStringLiteral("cannot open finalized snapshots or replay"));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(source.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return fail(QStringLiteral("invalid finalized snapshot manifest"));
    QJsonObject manifest = document.object();
    if (manifest.value(QStringLiteral("schema")).toString() != QStringLiteral("qsanguosha-takeover-manifest-v1")
        || manifest.value(QStringLiteral("sessionId")).toString().isEmpty()
        || !manifest.value(QStringLiteral("snapshots")).isArray())
        return fail(QStringLiteral("incomplete finalized snapshot manifest"));
    const QByteArray replayHash = hashPath(replayPath);
    if (replayHash.isEmpty()) return fail(QStringLiteral("cannot open replay: %1").arg(replayPath));
    const QString targetDir = GameSnapshot::getSnapshotDir(replayPath);
    if (QFileInfo(targetDir).isSymLink() || !QDir().mkpath(targetDir))
        return fail(QStringLiteral("invalid snapshot output directory"));
    const QDir sourceDir = QFileInfo(sourceManifestPath).absoluteDir();
    QSet<QString> copiedChunks;
    for (const QJsonValue &value : manifest.value(QStringLiteral("snapshots")).toArray()) {
        const QJsonObject entry = value.toObject();
        const QString name = entry.value(QStringLiteral("file")).toString();
        if (name.isEmpty() || QFileInfo(name).fileName() != name || name.contains(QLatin1Char(':'))
            || name.contains(QLatin1Char('\\')) || !name.endsWith(QStringLiteral(".json")))
            return fail(QStringLiteral("invalid finalized snapshot filename"));
        const QString inputPath = sourceDir.filePath(name);
        if (hashPath(inputPath) != entry.value(QStringLiteral("sha256")).toString().toLatin1())
            return fail(QStringLiteral("finalized snapshot hash mismatch"));
        const QString targetPath = QDir(targetDir).filePath(name);
        if (QFileInfo(targetPath).isSymLink()
            || !copyStreaming(inputPath, targetPath,
                              entry.value(QStringLiteral("sha256")).toString().toLatin1()))
            return fail(QStringLiteral("cannot copy finalized snapshot"));
        // The snapshot hash is verified above; its chunk names are checked here
        // and every copied page is verified against its own name.
        QStringList chunkNames;
        if (!GameSnapshot::readHistoryChunkNames(inputPath, &chunkNames))
            return fail(QStringLiteral("invalid finalized snapshot history"));
        QStringList chunkSources;
        for (const QString &chunkName : chunkNames)
            chunkSources << sourceDir.filePath(QStringLiteral("history/") + chunkName);
        if (!copyChunkFiles(chunkSources, QDir(targetDir).filePath(QStringLiteral("history")),
                            &copiedChunks))
            return fail(QStringLiteral("cannot copy finalized snapshot history"));
    }
    manifest.insert(QStringLiteral("replaySha256"), QString::fromLatin1(replayHash));
    const QString targetManifest = QDir(targetDir).filePath(QStringLiteral("manifest.json"));
    if (QFileInfo(targetManifest).isSymLink()) return fail(QStringLiteral("invalid snapshot manifest output"));
    QSaveFile output(targetManifest);
    const QByteArray bytes = QJsonDocument(manifest).toJson(QJsonDocument::Indented);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return fail(QStringLiteral("cannot write copied snapshot manifest"));
    return true;
}
