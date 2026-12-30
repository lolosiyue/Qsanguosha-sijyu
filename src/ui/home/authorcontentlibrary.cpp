#include "authorcontentlibrary.h"

#include "engine.h"
#include "package-catalog.h"
#include "runtime-paths.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QProcess>
#include <QThread>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <limits>
#include <memory>

namespace {
struct ScanResult {
    AuthorContentCatalog::Result catalog;
    QJsonObject confirmations;
    QJsonObject faults;
    QString error;
};

QStringList packageScripts()
{
    const auto catalog = QSanPackages::activeCatalog();
    QStringList scripts;
    if (catalog.isValid()) {
        const auto descriptors = QSanPackages::extensionDescriptors(catalog);
        for (const QJsonValue &descriptor : descriptors)
            scripts.append(descriptor.toObject().value(QStringLiteral("script")).toString());
    }
    return scripts;
}

QVariantMap skillDetails(QVariantMap skill, const QJsonObject &fault)
{
    const QString name = skill.value(QStringLiteral("name")).toString();
    if (Sanguosha && skill.value(QStringLiteral("displayName")).toString() == name)
        skill.insert(QStringLiteral("displayName"), Sanguosha->translate(name));
    const int count = fault.value(QStringLiteral("faultCount")).toInt();
    const QDateTime time = QDateTime::fromString(fault.value(QStringLiteral("lastErrorAt")).toString(), Qt::ISODate);
    skill.insert(QStringLiteral("state"), count > 0 ? QStringLiteral("faulted") : QStringLiteral("ready"));
    skill.insert(QStringLiteral("faultCount"), count);
    skill.insert(QStringLiteral("lastError"), fault.value(QStringLiteral("lastError")).toString());
    skill.insert(QStringLiteral("lastErrorAtText"), time.toLocalTime().toString(Qt::ISODate));
    skill.insert(QStringLiteral("traceback"), fault.value(QStringLiteral("traceback")).toString());
    return skill;
}

QStringList confirmedCapabilities(const QJsonObject &confirmation)
{
    QStringList keys;
    for (const QJsonValue &capability : confirmation.value(QStringLiteral("capabilities")).toArray())
        keys.append(capability.toString());
    keys.sort();
    return keys;
}

QString reconfirmReason(const AuthorContentCatalog::Entry &source, const QJsonObject &confirmation)
{
    if (confirmation.isEmpty() || source.sha256.isEmpty())
        return {};
    if (source.sha256 != confirmation.value(QStringLiteral("sha256")).toString())
        return QStringLiteral("fingerprint_changed");
    if (confirmation.value(QStringLiteral("policyVersion")).toInt() != AuthorContentStore::PolicyVersion)
        return QStringLiteral("policy_changed");
    QStringList keys = source.capabilities;
    keys.sort();
    if (keys != confirmedCapabilities(confirmation))
        return QStringLiteral("capabilities_changed");
    return {};
}
}

AuthorContentLibrary::AuthorContentLibrary(QObject *parent)
    : QObject(parent)
    , m_store(QSanRuntimePaths::userDataRoot())
{
    rebuildEntries();
}

AuthorContentLibrary::~AuthorContentLibrary()
{
    if (m_worker) {
        m_worker->disconnect(this);
        m_worker->wait();
        delete m_worker;
    }
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished();
        clearSnapshot();
    }
}

bool AuthorContentLibrary::isSupported()
{
#if defined(Q_OS_ANDROID) || defined(QSAN_XP_LEGACY)
    return false;
#else
    return true;
#endif
}

bool AuthorContentLibrary::available() const
{
    return isSupported();
}

QString AuthorContentLibrary::extensionsRoot() const
{
    return m_store.extensionsRoot();
}

QString AuthorContentLibrary::fixedFontFamily() const
{
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

bool AuthorContentLibrary::scanning() const
{
    return m_scanning;
}

QString AuthorContentLibrary::lastScanError() const
{
    return m_lastScanError;
}

QVariantList AuthorContentLibrary::entries() const
{
    return m_entries;
}

QVariantMap AuthorContentLibrary::summary() const
{
    return m_summary;
}

QVariantMap AuthorContentLibrary::session() const
{
    const bool allowed = available() && m_connectionReason.isEmpty()
        && (m_connectionKind == QLatin1String("offline") || m_connectionKind == QLatin1String("loopback"));
    return {
        {QStringLiteral("connectionKind"), m_connectionKind},
        {QStringLiteral("allowed"), allowed},
        {QStringLiteral("reasonCode"), available() ? m_connectionReason : QStringLiteral("unsupported_host")},
        {QStringLiteral("phase"), m_phase},
        {QStringLiteral("sessionId"), m_sessionId},
        {QStringLiteral("activeEntryIds"), m_activeEntries},
        {QStringLiteral("growthIsolated"), m_phase == QLatin1String("running")},
        {QStringLiteral("growthDisabled"), m_phase == QLatin1String("running")}
    };
}

void AuthorContentLibrary::setConnectionContext(const QString &connectionKind, const QString &reasonCode)
{
    if (m_connectionKind == connectionKind && m_connectionReason == reasonCode)
        return;
    m_connectionKind = connectionKind;
    m_connectionReason = reasonCode;
    emit sessionChanged();
}

void AuthorContentLibrary::ensureScanned()
{
    if (!m_scanSucceeded && !m_scanning)
        rescan();
}

void AuthorContentLibrary::rescan()
{
    if (!available()) {
        emit scanFinished(false, QStringLiteral("unavailable"));
        return;
    }
    ++m_generation;
    if (m_scanning)
        return;
    m_scanning = true;
    emit scanningChanged();
    beginScan();
}

void AuthorContentLibrary::beginScan()
{
    const quint64 generation = m_generation;
    const QString assetRoot = QSanRuntimePaths::assetRoot();
    const QStringList declared = packageScripts();
    const auto result = std::make_shared<ScanResult>();
    QThread *worker = QThread::create([store = m_store, assetRoot, declared, result]() {
        if (!store.ensureExtensionsRoot(&result->error))
            return;
        result->catalog = AuthorContentCatalog::scan(assetRoot, store.extensionsRoot(), declared);
        if (!result->catalog.error.isEmpty()) {
            result->error = result->catalog.error;
            return;
        }
        if (!store.readConfirmations(&result->confirmations, &result->error))
            return;
        store.readFaults(&result->faults, &result->error);
    });
    m_worker = worker;
    connect(worker, &QThread::finished, this, [this, worker, generation, result]() {
        m_worker = nullptr;
        worker->deleteLater();
        if (generation != m_generation) {
            beginScan();
            return;
        }

        const bool ok = result->error.isEmpty();
        m_scanSucceeded = ok;
        if (ok) {
            m_sources = std::move(result->catalog.entries);
            m_builtinCount = result->catalog.builtinCount;
            m_confirmations = result->confirmations;
            m_faults = result->faults;
        } else {
            m_sources.clear();
            m_builtinCount = 0;
            m_confirmations = {};
            m_faults = {};
        }
        setLastScanError(result->error);
        rebuildEntries();
        m_scanning = false;
        emit scanningChanged();
        emit scanFinished(ok, result->error);
        // A model notification can request another scan while this one publishes.
        if (generation != m_generation && !m_scanning)
            rescan();
    }, Qt::QueuedConnection);
    worker->start();
}

void AuthorContentLibrary::setLastScanError(const QString &error)
{
    if (error == m_lastScanError)
        return;
    m_lastScanError = error;
    emit lastScanErrorChanged();
}

const AuthorContentCatalog::Entry *AuthorContentLibrary::sourceEntry(const QString &id) const
{
    for (const auto &entry : m_sources)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

void AuthorContentLibrary::rebuildEntries()
{
    QVariantList entries;
    QHash<QString, QVariantMap> allDetails;
    int enabledCount = 0;
    int disabledCount = 0;
    int unconfirmedCount = 0;
    int changedCount = 0;
    int loadErrorCount = 0;
    int faultedCount = 0;
    int blockedCount = 0;
    for (const auto &source : m_sources) {
        const QJsonObject confirmation = m_confirmations.value(source.id).toObject();
        const QJsonObject faults = m_faults.value(source.id).toObject();
        const QString confirmedSha256 = confirmation.value(QStringLiteral("sha256")).toString();
        QString reviewReason = reconfirmReason(source, confirmation);
        if (m_reviewMismatches.contains(source.id))
            reviewReason = QStringLiteral("fingerprint_changed");
        const bool changed = !reviewReason.isEmpty();
        const bool confirmed = !changed && !source.sha256.isEmpty() && source.sha256 == confirmedSha256;
        const bool enabled = confirmed && confirmation.value(QStringLiteral("enabled")).toBool();

        QVariantList skills;
        QSet<QString> discoveredSkills;
        int faultCount = 0;
        for (const QVariant &value : source.skills) {
            const QVariantMap skill = value.toMap();
            const QString name = skill.value(QStringLiteral("name")).toString();
            discoveredSkills.insert(name);
            skills.append(skillDetails(skill, faults.value(name).toObject()));
        }
        for (auto fault = faults.constBegin(); fault != faults.constEnd(); ++fault) {
            if (!discoveredSkills.contains(fault.key())) {
                skills.append(skillDetails({{QStringLiteral("name"), fault.key()},
                                            {QStringLiteral("displayName"), fault.key()}}, fault.value().toObject()));
            }
            const int count = fault.value().toObject().value(QStringLiteral("faultCount")).toInt();
            // A record from the runtime can contain many independent counters.
            faultCount = static_cast<int>(qMin<qint64>(static_cast<qint64>(faultCount) + count,
                                                     (std::numeric_limits<int>::max)()));
        }

        int faultedSkillCount = 0;
        for (const QVariant &value : skills) {
            const QVariantMap skill = value.toMap();
            if (skill.value(QStringLiteral("faultCount")).toInt() > 0
                || skill.value(QStringLiteral("state")).toString() == QLatin1String("faulted"))
                ++faultedSkillCount;
        }

        QString state;
        QString group = QStringLiteral("attention");
        if (changed) {
            state = QStringLiteral("changed");
            ++changedCount;
        } else if (!source.loadError.isEmpty()) {
            state = QStringLiteral("load_error");
            ++loadErrorCount;
        } else if (faultCount > 0) {
            state = QStringLiteral("runtime_faulted");
            ++faultedCount;
        } else if (!confirmed) {
            state = QStringLiteral("unconfirmed");
            ++unconfirmedCount;
        } else {
            state = enabled ? QStringLiteral("enabled") : QStringLiteral("disabled");
            group = state;
            if (!enabled)
                ++disabledCount;
        }
        if (enabled)
            ++enabledCount;
        if (source.blocked)
            ++blockedCount;

        const QDateTime confirmedAt = QDateTime::fromString(
            confirmation.value(QStringLiteral("confirmedAt")).toString(), Qt::ISODate);
        const QStringList previousCapabilities = confirmedCapabilities(confirmation);
        QStringList capabilityDelta;
        for (const QString &capability : source.capabilities)
            if (!confirmation.isEmpty() && !previousCapabilities.contains(capability))
                capabilityDelta.append(capability);

        QVariantList capabilities;
        QStringList warnings;
        for (const QVariant &finding : source.findings) {
            const QVariantMap evidence = finding.toMap();
            const QString severity = evidence.value(QStringLiteral("severity")).toString();
            const QString location = tr("Line %1: %2").arg(evidence.value(QStringLiteral("line")).toInt())
                .arg(evidence.value(QStringLiteral("symbol")).toString());
            capabilities.append(QVariantMap{
                {QStringLiteral("key"), evidence.value(QStringLiteral("capability"))},
                {QStringLiteral("level"), severity},
                {QStringLiteral("blocked"), evidence.value(QStringLiteral("blocked"))},
                {QStringLiteral("evidence"), location}
            });
            if (severity == QLatin1String("warning"))
                warnings.append(location);
        }
        QVariantMap loadError;
        if (!source.loadError.isEmpty()) {
            const QString message = source.loadError == QLatin1String("file_too_large")
                ? tr("The source file exceeds 4 MiB.") : tr("The source file cannot be read safely.");
            loadError = {{QStringLiteral("code"), source.loadError},
                         {QStringLiteral("message"), message},
                         {QStringLiteral("line"), 0}};
        }
        const QVariantMap row{
            {QStringLiteral("id"), source.id},
            {QStringLiteral("fileName"), source.fileName},
            {QStringLiteral("displayName"), QFileInfo(source.fileName).completeBaseName()},
            {QStringLiteral("relativePath"), source.id},
            {QStringLiteral("absolutePath"), source.sourcePath},
            {QStringLiteral("sizeBytes"), source.fileSize},
            {QStringLiteral("sizeText"), QLocale().formattedDataSize(source.fileSize)},
            {QStringLiteral("modifiedAtText"), source.modifiedAtText},
            {QStringLiteral("sha256"), source.sha256},
            {QStringLiteral("sha256Short"), source.sha256.left(12)},
            {QStringLiteral("confirmedSha256"), confirmedSha256},
            {QStringLiteral("confirmedAtText"), confirmedAt.toLocalTime().toString(Qt::ISODate)},
            {QStringLiteral("confirmed"), confirmed},
            {QStringLiteral("enabled"), enabled},
            {QStringLiteral("activeInSession"), m_activeEntries.contains(source.id)},
            {QStringLiteral("riskLevel"), source.riskLevel},
            {QStringLiteral("capabilities"), capabilities},
            {QStringLiteral("capabilityDelta"), capabilityDelta},
            {QStringLiteral("warnings"), warnings},
            {QStringLiteral("state"), state},
            {QStringLiteral("group"), group},
            {QStringLiteral("reconfirmReason"), reviewReason},
            {QStringLiteral("loadError"), loadError},
            {QStringLiteral("faultCount"), faultCount},
            {QStringLiteral("faultedSkillCount"), faultedSkillCount},
            {QStringLiteral("skills"), skills}
        };
        entries.append(row);
        allDetails.insert(source.id, row);
    }

    std::sort(entries.begin(), entries.end(), [](const QVariant &left, const QVariant &right) {
        static const QStringList groupOrder{QStringLiteral("attention"), QStringLiteral("enabled"), QStringLiteral("disabled")};
        const QVariantMap first = left.toMap();
        const QVariantMap second = right.toMap();
        const auto firstGroup = groupOrder.indexOf(first.value(QStringLiteral("group")).toString());
        const auto secondGroup = groupOrder.indexOf(second.value(QStringLiteral("group")).toString());
        if (firstGroup != secondGroup)
            return firstGroup < secondGroup;
        return first.value(QStringLiteral("id")).toString() < second.value(QStringLiteral("id")).toString();
    });
    const QVariantMap summary{
        {QStringLiteral("builtinCount"), m_builtinCount},
        {QStringLiteral("totalCount"), static_cast<int>(entries.size())},
        {QStringLiteral("enabledCount"), enabledCount},
        {QStringLiteral("disabledCount"), disabledCount},
        {QStringLiteral("unconfirmedCount"), unconfirmedCount},
        {QStringLiteral("changedCount"), changedCount},
        {QStringLiteral("loadErrorCount"), loadErrorCount},
        {QStringLiteral("faultedCount"), faultedCount},
        {QStringLiteral("blockedCount"), blockedCount}
    };
    const auto previous = m_details;
    m_details = allDetails;
    const bool changed = entries != m_entries || summary != m_summary;
    m_entries = entries;
    m_summary = summary;
    if (changed)
        emit entriesChanged();
    for (auto entry = allDetails.constBegin(); entry != allDetails.constEnd(); ++entry) {
        const QVariantMap old = previous.value(entry.key());
        if (old == entry.value())
            continue;
        emit entryChanged(entry.key());
        if (old.isEmpty())
            continue;
        QHash<QString, QVariantMap> oldSkills;
        for (const QVariant &value : old.value(QStringLiteral("skills")).toList()) {
            const QVariantMap skill = value.toMap();
            oldSkills.insert(skill.value(QStringLiteral("name")).toString(), skill);
        }
        for (const QVariant &value : entry.value().value(QStringLiteral("skills")).toList()) {
            const QVariantMap skill = value.toMap();
            const QString name = skill.value(QStringLiteral("name")).toString();
            const int count = skill.value(QStringLiteral("faultCount")).toInt();
            if (count > oldSkills.value(name).value(QStringLiteral("faultCount")).toInt())
                emit skillFaulted(entry.key(), name, skill.value(QStringLiteral("lastError")).toString());
        }
    }
    for (auto entry = previous.constBegin(); entry != previous.constEnd(); ++entry)
        if (!allDetails.contains(entry.key()))
            emit entryChanged(entry.key());
}

QVariantMap AuthorContentLibrary::details(const QString &id) const
{
    return m_details.value(id);
}

void AuthorContentLibrary::recordFingerprintMismatch(const AuthorContentCatalog::Entry &entry)
{
    m_reviewMismatches.insert(entry.id);
    for (auto &source : m_sources) {
        if (source.id == entry.id) {
            source = entry;
            break;
        }
    }
    if (m_scanning)
        ++m_generation;
    rebuildEntries();
}

bool AuthorContentLibrary::reloadStore(const QString &id, const QString &operation)
{
    QJsonObject confirmations;
    QJsonObject faults;
    QString error;
    if (!m_store.readConfirmations(&confirmations, &error) || !m_store.readFaults(&faults, &error)) {
        setLastScanError(error);
        emit operationFailed(id, operation, QStringLiteral("storage_error"));
        rescan();
        return false;
    }
    m_confirmations = confirmations;
    m_faults = faults;
    if (m_scanning)
        ++m_generation;
    rebuildEntries();
    return true;
}

QString AuthorContentLibrary::editRejection(const QString &id) const
{
    if (!session().value(QStringLiteral("allowed")).toBool())
        return QStringLiteral("blocked");
    if (m_phase != QLatin1String("idle"))
        return QStringLiteral("session_active");
    if (!sourceEntry(id))
        return QStringLiteral("missing");
    return {};
}

bool AuthorContentLibrary::confirmAndEnable(const QString &id, const QString &reviewedSha256)
{
    const QString rejection = editRejection(id);
    if (!rejection.isEmpty()) {
        emit confirmationRejected(id, rejection);
        return false;
    }
    const auto *source = sourceEntry(id);
    const auto current = AuthorContentCatalog::inspect(id, source->sourcePath);
    if (reviewedSha256.isEmpty() || current.sha256 != reviewedSha256 || source->sha256 != reviewedSha256) {
        recordFingerprintMismatch(current);
        emit confirmationRejected(id, QStringLiteral("fingerprint_mismatch"));
        return false;
    }
    QString error;
    if (!m_store.confirmAndEnable(id, current.sha256, current.capabilities, &error)) {
        setLastScanError(error);
        emit confirmationRejected(id, QStringLiteral("storage_error"));
        return false;
    }
    m_reviewMismatches.remove(id);
    return reloadStore(id, QStringLiteral("confirmAndEnable"));
}

bool AuthorContentLibrary::setEnabled(const QString &id, bool enabled)
{
    const QString operation = QStringLiteral("setEnabled");
    const QString rejection = editRejection(id);
    if (!rejection.isEmpty()) {
        emit operationFailed(id, operation, rejection);
        return false;
    }
    const QJsonObject confirmation = m_confirmations.value(id).toObject();
    const QString reviewed = confirmation.value(QStringLiteral("sha256")).toString();
    if (enabled) {
        if (reviewed.isEmpty()) {
            emit operationFailed(id, operation, QStringLiteral("unconfirmed"));
            return false;
        }
        const auto current = AuthorContentCatalog::inspect(id, sourceEntry(id)->sourcePath);
        if (current.sha256 != reviewed) {
            recordFingerprintMismatch(current);
            emit operationFailed(id, operation, QStringLiteral("fingerprint_mismatch"));
            return false;
        }
        if (!reconfirmReason(current, confirmation).isEmpty() || m_reviewMismatches.contains(id)) {
            emit operationFailed(id, operation, QStringLiteral("unconfirmed"));
            return false;
        }
    }
    QString error;
    if (!m_store.setEnabled(id, reviewed, enabled, &error)) {
        const bool unconfirmed = error == QLatin1String("confirmation_required");
        if (!unconfirmed)
            setLastScanError(error);
        emit operationFailed(id, operation, unconfirmed ? QStringLiteral("unconfirmed") : QStringLiteral("storage_error"));
        return false;
    }
    return reloadStore(id, operation);
}

bool AuthorContentLibrary::revokeConfirmation(const QString &id)
{
    const QString operation = QStringLiteral("revokeConfirmation");
    const QString rejection = editRejection(id);
    if (!rejection.isEmpty()) {
        emit operationFailed(id, operation, rejection);
        return false;
    }
    QString error;
    if (!m_store.revokeConfirmation(id, &error)) {
        setLastScanError(error);
        emit operationFailed(id, operation, QStringLiteral("storage_error"));
        return false;
    }
    m_reviewMismatches.remove(id);
    return reloadStore(id, operation);
}

bool AuthorContentLibrary::resetFaults(const QString &id, const QString &skillName)
{
    const QString operation = QStringLiteral("resetFaults");
    const QString rejection = editRejection(id);
    if (!rejection.isEmpty()) {
        emit operationFailed(id, operation, rejection);
        return false;
    }
    QString error;
    if (!m_store.resetFaults(id, skillName, &error)) {
        setLastScanError(error);
        emit operationFailed(id, operation, QStringLiteral("storage_error"));
        return false;
    }
    return reloadStore(id, operation);
}

bool AuthorContentLibrary::copyDiagnostics(const QString &id, const QString &skillName)
{
    QVariantMap diagnostic = details(id);
    if (diagnostic.isEmpty()) {
        emit operationFailed(id, QStringLiteral("copyDiagnostics"), QStringLiteral("missing"));
        return false;
    }
    if (!skillName.isEmpty()) {
        QVariantList skills;
        for (const QVariant &value : diagnostic.value(QStringLiteral("skills")).toList())
            if (value.toMap().value(QStringLiteral("name")).toString() == skillName)
                skills.append(value);
        if (skills.isEmpty()) {
            emit operationFailed(id, QStringLiteral("copyDiagnostics"), QStringLiteral("missing"));
            return false;
        }
        diagnostic.insert(QStringLiteral("skills"), skills);
    }
    QClipboard *clipboard = QApplication::clipboard();
    if (!clipboard) {
        emit operationFailed(id, QStringLiteral("copyDiagnostics"), QStringLiteral("clipboard_unavailable"));
        return false;
    }
    clipboard->setText(QString::fromUtf8(QJsonDocument::fromVariant(diagnostic).toJson()));
    return true;
}

bool AuthorContentLibrary::openSourceFolder(const QString &id)
{
    const auto *source = sourceEntry(id);
    const QString folder = source ? QFileInfo(source->sourcePath).absolutePath() : extensionsRoot();
    QString error;
    if (!available() || (!id.isEmpty() && !source)
        || (id.isEmpty() && !m_store.ensureExtensionsRoot(&error))
        || !AuthorContentStore::safePath(folder) || !QDir(folder).exists()
        || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder))) {
        emit operationFailed(id, QStringLiteral("openSourceFolder"), QStringLiteral("open_failed"));
        return false;
    }
    return true;
}

void AuthorContentLibrary::startStandaloneTest()
{
    if (m_phase != QLatin1String("idle")) {
        emit standaloneLaunchFailed(QStringLiteral("busy"), tr("An author content test is already active."));
        return;
    }
    const QVariantMap context = session();
    if (!context.value(QStringLiteral("allowed")).toBool()) {
        emit standaloneLaunchFailed(QStringLiteral("blocked"), context.value(QStringLiteral("reasonCode")).toString());
        return;
    }
    if (m_summary.value(QStringLiteral("enabledCount")).toInt() == 0) {
        emit standaloneLaunchFailed(QStringLiteral("no_enabled_entries"), QString());
        return;
    }
    QJsonObject confirmations;
    QJsonObject faults;
    QString error;
    if (!m_store.readConfirmations(&confirmations, &error) || !m_store.readFaults(&faults, &error)) {
        setLastScanError(error);
        emit standaloneLaunchFailed(QStringLiteral("launch_failed"), error);
        return;
    }

    QJsonArray entries;
    QVector<AuthorContentCatalog::Entry> mismatches;
    QStringList activeEntries;
    for (const QVariant &value : m_entries) {
        const QVariantMap row = value.toMap();
        if (!row.value(QStringLiteral("enabled")).toBool())
            continue;
        const QString id = row.value(QStringLiteral("id")).toString();
        const QString reviewed = row.value(QStringLiteral("confirmedSha256")).toString();
        const auto *source = sourceEntry(id);
        const auto current = AuthorContentCatalog::inspect(id, source->sourcePath);
        const QJsonObject saved = confirmations.value(id).toObject();
        if (current.sha256 != reviewed || saved.value(QStringLiteral("sha256")).toString() != reviewed
            || !reconfirmReason(current, saved).isEmpty()) {
            mismatches.append(current);
            continue;
        }
        if (!saved.value(QStringLiteral("enabled")).toBool())
            continue;
        entries.append(QJsonObject{
            {QStringLiteral("id"), id}, {QStringLiteral("sourcePath"), current.sourcePath},
            {QStringLiteral("sha256"), current.sha256},
            {QStringLiteral("faults"), faults.value(id).toObject()}
        });
        activeEntries.append(id);
    }
    if (!mismatches.isEmpty()) {
        for (const auto &mismatch : mismatches)
            recordFingerprintMismatch(mismatch);
        emit standaloneLaunchFailed(QStringLiteral("fingerprint_mismatch"), mismatches.first().id);
        return;
    }
    if (entries.isEmpty()) {
        reloadStore(QString(), QStringLiteral("startStandaloneTest"));
        emit standaloneLaunchFailed(QStringLiteral("no_enabled_entries"), QString());
        return;
    }
    QJsonObject latest;
    if (!m_store.readConfirmations(&latest, &error) || latest != confirmations) {
        if (error.isEmpty())
            error = tr("Author content confirmations changed while preparing the test.");
        rescan();
        emit standaloneLaunchFailed(QStringLiteral("launch_failed"), error);
        return;
    }

    m_sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString assetRoot = QSanRuntimePaths::assetRoot();
    const QJsonObject snapshot{
        {QStringLiteral("sessionId"), m_sessionId},
        {QStringLiteral("assetRoot"), assetRoot},
        {QStringLiteral("userDataRoot"), QSanRuntimePaths::userDataRoot()},
        {QStringLiteral("entries"), entries}
    };
    if (!m_store.writeLaunchSnapshot(m_sessionId, snapshot, &m_snapshotPath, &error)) {
        finishStandaloneTest(error);
        return;
    }

    m_phase = QStringLiteral("preparing");
    auto *process = new QProcess(this);
    m_process = process;
    process->setWorkingDirectory(assetRoot);
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(process, &QProcess::started, this, [this, activeEntries]() {
        m_activeEntries = activeEntries;
        m_phase = QStringLiteral("running");
        emit sessionChanged();
        rebuildEntries();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError errorCode) {
        if (errorCode == QProcess::FailedToStart)
            finishStandaloneTest(process->errorString());
    });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
        [this](int exitCode, QProcess::ExitStatus status) {
            const QString failure = status != QProcess::NormalExit || exitCode != 0
                ? tr("The author content test exited with code %1.").arg(exitCode) : QString();
            finishStandaloneTest(failure);
        });
    emit sessionChanged();
    process->start(QCoreApplication::applicationFilePath(),
                   {QStringLiteral("--author-standalone-session"), m_snapshotPath});
}

QString AuthorContentLibrary::clearSnapshot()
{
    if (m_snapshotPath.isEmpty())
        return {};
    const QString directory = QFileInfo(m_snapshotPath).absolutePath();
    m_snapshotPath.clear();
    if (!AuthorContentStore::safePath(directory))
        return tr("Could not remove the author content session directory: %1").arg(directory);
    QDirIterator files(directory, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        if (!AuthorContentStore::safePath(files.next()))
            return tr("Could not remove the author content session directory: %1").arg(directory);
    }
    if (!QDir(directory).removeRecursively())
        return tr("Could not remove the author content session directory: %1").arg(directory);
    return {};
}

void AuthorContentLibrary::finishStandaloneTest(const QString &failure)
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->deleteLater();
        m_process = nullptr;
    }
    const QString cleanupError = clearSnapshot();
    m_activeEntries.clear();
    m_sessionId.clear();
    m_phase = QStringLiteral("idle");
    reloadStore(QString(), QStringLiteral("startStandaloneTest"));
    emit sessionChanged();
    if (!cleanupError.isEmpty())
        emit operationFailed(QString(), QStringLiteral("startStandaloneTest"), QStringLiteral("session_cleanup_failed"));
    if (!failure.isEmpty())
        emit standaloneLaunchFailed(QStringLiteral("launch_failed"), failure);
}
