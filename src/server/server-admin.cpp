#include "server-admin.h"
#include "admin-store.h"
#include "server-status.h"
#include "server-command-line.h"
#include "../core/settings.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

// --config is read before runtime asset discovery can change the working directory.
static const QDir invocationDirectory = QDir::current();

#ifdef Q_OS_UNIX
static QString passwordHashFile(const ServerCommandLineOptions &options)
{
    if (Config.hasValueOverride("AdminPasswordHash"))
        return options.configFile ? invocationDirectory.absoluteFilePath(*options.configFile) : QString();

    QStringList paths{Config.fileName()};
    if (Config.fallbacksEnabled() && !Config.organizationName().isEmpty()) {
        const auto org = Config.organizationName();
        paths << QSettings(Config.format(), QSettings::UserScope, org).fileName()
              << QSettings(Config.format(), QSettings::SystemScope, org, Config.applicationName()).fileName()
              << QSettings(Config.format(), QSettings::SystemScope, org).fileName();
    }
    for (const auto &path : paths) {
        QSettings source(path, Config.format());
        source.setFallbacksEnabled(false);
        if (source.contains("AdminPasswordHash"))
            return path;
    }
    return {};
}
#endif

class AdminListenerProcess final : public QProcess
{
public:
    using QProcess::QProcess;

    ~AdminListenerProcess() override
    {
        if (state() == NotRunning)
            return;

        // The listener exits on stdin EOF. No more RPC replies during teardown.
        disconnect(this, &QProcess::readyReadStandardOutput, this, nullptr);
        closeWriteChannel();
        if (!waitForFinished(1000) && state() != NotRunning) {
            terminate();
            if (!waitForFinished(500) && state() != NotRunning) {
                kill();
                waitForFinished(1000);
            }
        }
    }
};

void startServerAdmin(QObject *owner, const ServerStatusSnapshot &snapshot)
{
    bool valid = false;
    const int port = Config.value("AdminPort", 0).toString().toInt(&valid);
    if (!valid || port <= 0 || port > 65535 || (port >= 9526 && port <= 9530)
        || port == snapshot.port || port == snapshot.websocketPort
        || port == Config.ServerPort || port == Config.WebSocketPort
        || port == Config.DetectorPort || port == Config.value("HealthPort").toInt())
        return;

    QFile script(":/admin/listener.py"), html(":/admin/index.html");
#ifdef QSAN_BIN_TO_DATA_RELATIVE
    const QString installed = QDir(QCoreApplication::applicationDirPath()).filePath(
        QStringLiteral(QSAN_BIN_TO_DATA_RELATIVE "/admin-ui/index.html"));
    if (QFile::exists(installed))
        html.setFileName(installed);
#endif
    if (!script.open(QIODevice::ReadOnly) || !html.open(QIODevice::ReadOnly))
        return;
    const auto options = parseServerCommandLine(QCoreApplication::arguments()).options;
#ifdef Q_OS_UNIX
    if (!privateAdminCredentialFile(passwordHashFile(options))) {
        qWarning("Admin listener requires a private local credential file");
        return;
    }
#endif
    QJsonObject effective{{"ServerName", Config.ServerName}, {"RandomSeat", Config.RandomSeat},
        {"OperationTimeout", int(Config.OperationTimeout)}, {"OperationNoLimit", Config.OperationNoLimit},
        {"CountDownSeconds", int(Config.CountDownSeconds)}, {"NullificationCountDown", int(Config.NullificationCountDown)}};
    QJsonObject sources;
    for (const auto &key : effective.keys()) {
        const bool cli = (key == "ServerName" && options.serverName)
            || (key == "OperationNoLimit" && options.operationTimeout)
            || (key == "OperationTimeout" && options.operationTimeout && *options.operationTimeout > 0);
        sources[key] = cli ? "cli" : Config.hasValueOverride(key) ? "overlay"
            : Config.contains(key) ? "qsettings" : "default";
    }
    // An organization or system key can supply the next start value when
    // the normal user store has no entry. Capture only the six API keys.
    QJsonObject inherited;
    if (Config.fallbacksEnabled() && !Config.organizationName().isEmpty()) {
        QSettings organization(Config.format(), QSettings::UserScope, Config.organizationName());
        organization.setFallbacksEnabled(false);
        QSettings system(Config.format(), QSettings::SystemScope, Config.organizationName(), Config.applicationName());
        for (const auto &key : effective.keys()) {
            const QVariant value = organization.value(key, system.value(key));
            if (value.isValid()) {
                const auto type = effective.value(key);
                inherited[key] = type.isBool() ? QJsonValue(value.toBool())
                    : type.isDouble() ? QJsonValue(value.toInt()) : QJsonValue(value.toString());
            }
        }
    }
    const QVariant hash = Config.value("AdminPasswordHash");
    const QJsonObject startup{{"port", port}, {"address", Config.value("AdminBindAddress", "127.0.0.1").toString()},
        {"username", Config.value("AdminUsername").toString()},
        {"hash", hash.userType() == QMetaType::QStringList ? hash.toStringList().join(',') : hash.toString()},
        {"html", QString::fromUtf8(html.readAll())}};

    // Only code travels via argv. The private bootstrap and parent lifetime use stdin.
    auto *worker = new AdminListenerProcess(owner);
    worker->setStandardErrorFile(QProcess::nullDevice());
    QObject::connect(worker, &QProcess::errorOccurred, owner, [](QProcess::ProcessError) {
        qWarning("Admin listener process unavailable");
    });
    QObject::connect(worker, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), owner,
        [](int code, QProcess::ExitStatus) { if (code) qWarning("Admin listener unavailable"); });
    auto *store = new AdminStore(worker, Config.fileName(), Config.format(),
        Config.tr("%1's server").arg(Config.UserName), effective, sources,
        options.configFile && QFileInfo(invocationDirectory, *options.configFile) == QFileInfo(Config.fileName()), inherited);
    QObject::connect(worker, &QProcess::readyReadStandardOutput, worker, [worker, store]() {
        while (worker->canReadLine()) {
            const auto request = QJsonDocument::fromJson(worker->readLine());
            if (request.isObject())
                worker->write(QJsonDocument(store->handle(request.object())).toJson(QJsonDocument::Compact) + '\n');
        }
    });
    worker->start("python3", {"-I", "-B", "-c", QString::fromUtf8(script.readAll())});
    worker->write(QJsonDocument(startup).toJson(QJsonDocument::Compact) + '\n');
}
