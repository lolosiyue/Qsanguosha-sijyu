#pragma once

#include "author-content-catalog.h"
#include "author-content-store.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

class QProcess;
class QThread;

class AuthorContentLibrary final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString extensionsRoot READ extensionsRoot CONSTANT)
    Q_PROPERTY(QString fixedFontFamily READ fixedFontFamily CONSTANT)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QString lastScanError READ lastScanError NOTIFY lastScanErrorChanged)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY entriesChanged)
    Q_PROPERTY(QVariantMap session READ session NOTIFY sessionChanged)

public:
    explicit AuthorContentLibrary(QObject *parent = nullptr);
    ~AuthorContentLibrary() override;

    static bool isSupported();
    bool available() const;
    QString extensionsRoot() const;
    QString fixedFontFamily() const;
    bool scanning() const;
    QString lastScanError() const;
    QVariantList entries() const;
    QVariantMap summary() const;
    QVariantMap session() const;
    void setConnectionContext(const QString &connectionKind, const QString &reasonCode = {});

    Q_INVOKABLE void ensureScanned();
    Q_INVOKABLE void rescan();
    Q_INVOKABLE QVariantMap details(const QString &id) const;
    Q_INVOKABLE bool confirmAndEnable(const QString &id, const QString &reviewedSha256);
    Q_INVOKABLE bool setEnabled(const QString &id, bool enabled);
    Q_INVOKABLE bool revokeConfirmation(const QString &id);
    Q_INVOKABLE bool resetFaults(const QString &id, const QString &skillName);
    Q_INVOKABLE bool copyDiagnostics(const QString &id, const QString &skillName);
    Q_INVOKABLE bool openSourceFolder(const QString &id);
    Q_INVOKABLE void startStandaloneTest();

signals:
    void scanningChanged();
    void lastScanErrorChanged();
    void entriesChanged();
    void sessionChanged();
    void scanFinished(bool ok, const QString &error);
    void entryChanged(const QString &id);
    void skillFaulted(const QString &id, const QString &skillName, const QString &message);
    void confirmationRejected(const QString &id, const QString &reasonCode);
    void standaloneLaunchFailed(const QString &reasonCode, const QString &detail);
    void operationFailed(const QString &id, const QString &operation, const QString &reasonCode);

private:
    void beginScan();
    void rebuildEntries();
    void setLastScanError(const QString &error);
    void recordFingerprintMismatch(const AuthorContentCatalog::Entry &entry);
    bool reloadStore(const QString &id, const QString &operation);
    QString editRejection(const QString &id) const;
    void finishStandaloneTest(const QString &failure = {});
    QString clearSnapshot();
    const AuthorContentCatalog::Entry *sourceEntry(const QString &id) const;

    AuthorContentStore m_store;
    QVector<AuthorContentCatalog::Entry> m_sources;
    QVariantList m_entries;
    QVariantMap m_summary;
    QHash<QString, QVariantMap> m_details;
    QJsonObject m_confirmations;
    QJsonObject m_faults;
    QSet<QString> m_reviewMismatches;
    QString m_lastScanError;
    int m_builtinCount = 0;
    quint64 m_generation = 0;
    bool m_scanning = false;
    bool m_scanSucceeded = false;
    QThread *m_worker = nullptr;
    QProcess *m_process = nullptr;
    QString m_connectionKind = QStringLiteral("offline");
    QString m_connectionReason;
    QString m_phase = QStringLiteral("idle");
    QString m_sessionId;
    QString m_snapshotPath;
    QStringList m_activeEntries;
};
