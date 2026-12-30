#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>
#include <QVariantMap>

#include "webhost/web-host-feature.h"
#if QSAN_ENABLE_WEBHOST
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#endif

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(Q_OS_UNIX)
#include <csignal>
#endif

#include "core/asset-manifest.h"
#include "core/engine-bootstrap.h"
#include "core/engine.h"
#include "core/general.h"
#include "core/skill.h"
#include "core/rules-bundle-exporter.h"
#include "core/runtime-paths.h"
#include "core/settings.h"
#include "core/version.h"
#include "server/server-command-line.h"
#include "server/server-config.h"
#include "server/server-health.h"
#include "server/server-console.h"
#include "server/server-core.h"
#include "server/server-logger.h"
#include "crashhandler.h"
#include "websocket-gateway.h"
#if QSAN_ENABLE_WEBHOST
#include "core/protocol/rules-bundle-identity.h"
#include "webhost/web-host.h"
#endif

namespace
{
constexpr int CliUsageExitCode = 64;
constexpr int LogFileExitCode = 73;
constexpr int ConfigErrorExitCode = 78;

#if defined(Q_OS_WIN)
volatile LONG shutdownSignal = -1;

BOOL WINAPI requestShutdown(DWORD controlType)
{
    switch (controlType) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        InterlockedExchange(&shutdownSignal, static_cast<LONG>(controlType));
        return TRUE;
    default:
        return FALSE;
    }
}

int requestedShutdownCode()
{
    return static_cast<int>(InterlockedCompareExchange(&shutdownSignal, -1, -1));
}
#elif defined(Q_OS_UNIX)
volatile std::sig_atomic_t shutdownSignal = -1;

void requestShutdown(int signal)
{
    shutdownSignal = signal;
}

int requestedShutdownCode()
{
    return static_cast<int>(shutdownSignal);
}
#endif

void printCommandLineError(const QString &error)
{
    QTextStream err(stderr);
    err << QCoreApplication::applicationName() << ": error: " << error << Qt::endl;
    err << "Try '" << QCoreApplication::applicationName() << " --help' for usage."
        << Qt::endl;
}

void printConfigurationErrors(const QStringList &errors)
{
    QTextStream err(stderr);
    for (const QString &error : errors)
        err << QCoreApplication::applicationName() << ": configuration error: "
            << error << Qt::endl;
}

bool applyCommandLineOptions(const ServerCommandLineOptions &options, QString &error)
{
    if (options.gameMode) {
        const GameModeStruct mode = Sanguosha->getGameMode(*options.gameMode);
        if (!mode.isValid()) {
            error = QStringLiteral("unknown game mode '%1'").arg(*options.gameMode);
            return false;
        }
        Config.GameMode = mode;
    }
    if (options.port)
        Config.ServerPort = *options.port;
    if (options.websocketPort)
        Config.WebSocketPort = *options.websocketPort;
    if (options.bindAddress)
        Config.BindAddress = *options.bindAddress;
    if (options.serverName)
        Config.ServerName = *options.serverName;
    if (options.forceGeneral) {
        if (!Sanguosha->getGeneral(*options.forceGeneral)) {
            error = QStringLiteral("unknown general '%1'").arg(*options.forceGeneral);
            return false;
        }
        Server::forcedGeneral = *options.forceGeneral;
    }
    if (options.operationTimeout) {
        Config.OperationNoLimit = *options.operationTimeout == 0;
        if (*options.operationTimeout > 0)
            Config.OperationTimeout = *options.operationTimeout;
    }
    if (options.aiEnabled)
        Config.EnableAI = *options.aiEnabled;
    if (options.aiDelay) {
        Config.OriginAIDelay = *options.aiDelay;
        Config.AIDelay = *options.aiDelay;
    }
    if (options.autotestLog)
        Server::setHeadlessLogFile(*options.autotestLog);

    // Settings::init() records the persisted configuration. Refresh the crash
    // summary after applying one-shot CLI overrides.
    stashGameConfigForCrash();
    return true;
}

void printAvailableGameModes(QTextStream &out)
{
    out << "ID\tPLAYERS\tNAME" << Qt::endl;
    const QMap<QString, GameModeStruct> modes = Sanguosha->getAvailableModes();
    for (auto it = modes.cbegin(); it != modes.cend(); ++it) {
        out << it.key() << '\t' << it.value().player_count << '\t'
            << it.value().display_name << Qt::endl;
    }
}

void printAcceptanceCatalog(QTextStream &out)
{
    // Query the loaded registry, including referenced and related skills. Do
    // not infer V2 adoption from class names (most concrete skills lack Q_OBJECT).
    QMap<QString, const General *> generals;
    for (const General *general : Sanguosha->getAllGenerals())
        generals.insert(general->objectName(), general);
    QJsonArray rows;
    for (const General *general : generals) {
        QMap<QString, const Skill *> skills;
        QSet<QString> direct;
        QList<const Skill *> pending = general->getSkillList();
        for (const Skill *skill : pending) direct.insert(skill->objectName());
        while (!pending.isEmpty()) {
            const Skill *skill = pending.takeFirst();
            if (!skill || skills.contains(skill->objectName())) continue;
            skills.insert(skill->objectName(), skill);
            pending.append(Sanguosha->getRelatedSkills(skill->objectName()));
        }
        QJsonArray definitions;
        for (const Skill *skill : skills) {
            const bool v2 = dynamic_cast<const AmountSkillV2 *>(skill)
                || dynamic_cast<const ProhibitSkillV2 *>(skill);
            definitions.append(QJsonObject{{"name", skill->objectName()},
                {"translation", Sanguosha->translate(skill->objectName())},
                {"description", Sanguosha->translate(":" + skill->objectName())},
                {"visible", skill->isVisible()}, {"direct", direct.contains(skill->objectName())},
                {"v2", v2}, {"lord", skill->isLordSkill()}});
        }
        rows.append(QJsonObject{{"name", general->objectName()},
            {"translation", Sanguosha->translate(general->objectName())},
            {"package", general->getPackage()}, {"kingdom", general->getKingdom()},
            {"hidden", general->isHidden()}, {"totally_hidden", general->isTotallyHidden()},
            {"skills", definitions}});
    }
    QJsonArray modes;
    const auto available = Sanguosha->getAvailableModes();
    for (auto it = available.cbegin(); it != available.cend(); ++it)
        modes.append(QJsonObject{{"id", it.key()}, {"players", it.value().player_count}});
    const QJsonObject catalog{{"schema", 1}, {"generals", rows}, {"modes", modes},
        {"code_identity", QSanRules::exportCodeIdentity()}};
    out << QString::fromUtf8(QJsonDocument(catalog).toJson(QJsonDocument::Indented));
}

QVariantMap effectiveServerConfiguration()
{
    QVariantMap values = defaultServerConfigValues();
    for (auto it = values.begin(); it != values.end(); ++it)
        it.value() = Config.value(it.key(), it.value());
    for (const QString &key : Config.allKeys()) {
        if (isKnownServerConfigKey(key))
            values.insert(key, Config.value(key));
    }
    const QVariantMap overrides = Config.valueOverrides();
    for (auto it = overrides.cbegin(); it != overrides.cend(); ++it)
        values.insert(it.key(), it.value());

    values.insert(QStringLiteral("ServerName"), Config.ServerName);
    values.insert(QStringLiteral("GameMode"), Config.GameMode.mode_id);
    values.insert(QStringLiteral("ServerPort"), Config.ServerPort);
    values.insert(QStringLiteral("WebSocketPort"), Config.WebSocketPort);
    values.insert(QStringLiteral("DetectorPort"), Config.DetectorPort);
    values.insert(QStringLiteral("BindAddress"), Config.BindAddress);
    values.insert(QStringLiteral("Address"), Config.Address);
    values.insert(QStringLiteral("OperationTimeout"), Config.OperationTimeout);
    values.insert(QStringLiteral("OperationNoLimit"), Config.OperationNoLimit);
    values.insert(QStringLiteral("CountDownSeconds"), Config.CountDownSeconds);
    values.insert(QStringLiteral("NullificationCountDown"), Config.NullificationCountDown);
    values.insert(QStringLiteral("BanPackages"), Config.BanPackages);
    values.insert(QStringLiteral("RandomSeat"), Config.RandomSeat);
    values.insert(QStringLiteral("EnableCheat"), Config.EnableCheat);
    values.insert(QStringLiteral("FreeChoose"), Config.FreeChoose);
    values.insert(QStringLiteral("FreeAssignSelf"), Config.FreeAssignSelf);
    values.insert(QStringLiteral("ForbidSIMC"), Config.ForbidSIMC);
    values.insert(QStringLiteral("DisableChat"), Config.DisableChat);
    values.insert(QStringLiteral("Enable2ndGeneral"), Config.Enable2ndGeneral);
    values.insert(QStringLiteral("EnableHegemony"), Config.EnableHegemony);
    values.insert(QStringLiteral("EnableMeleeMode"), Config.EnableMeleeMode);
    values.insert(QStringLiteral("MaxHpScheme"), Config.MaxHpScheme);
    values.insert(QStringLiteral("Scheme0Subtraction"), Config.Scheme0Subtraction);
    values.insert(QStringLiteral("PreventAwakenBelow3"), Config.PreventAwakenBelow3);
    values.insert(QStringLiteral("EnableAI"), Config.EnableAI);
    values.insert(QStringLiteral("OriginAIDelay"), Config.OriginAIDelay);
    values.insert(QStringLiteral("AlterAIDelayAD"), Config.AlterAIDelayAD);
    values.insert(QStringLiteral("AIDelayAD"), Config.AIDelayAD);
    values.insert(QStringLiteral("SurrenderAtDeath"), Config.SurrenderAtDeath);
    values.insert(QStringLiteral("EnableLuckCard"), Config.EnableLuckCard);
    values.insert(QStringLiteral("DisableLua"), Config.DisableLua);
    values.insert(QStringLiteral("AddGodGeneral"), Config.AddGodGeneral);
    return values;
}

#if QSAN_ENABLE_WEBHOST
struct WebHostStartup
{
    QString address;
    quint16 port = 0;
    QString webRoot;
    QStringList joinUrls;
};

// The same address mapping the game sockets use (src/util/nativesocket.cpp).
QHostAddress gameBindAddress(const QString &configured)
{
    const QString value = configured.trimmed().toLower();
    if (value.isEmpty() || value == QLatin1String("any"))
        return QHostAddress(QHostAddress::Any);
    if (value == QLatin1String("any-ipv4"))
        return QHostAddress(QHostAddress::AnyIPv4);
    if (value == QLatin1String("any-ipv6"))
        return QHostAddress(QHostAddress::AnyIPv6);
    QHostAddress address;
    return address.setAddress(value) ? address : QHostAddress();
}

QString joinUrl(QHostAddress address, quint16 port)
{
    address.setScopeId(QString());
    const QString host = address.protocol() == QAbstractSocket::IPv6Protocol
        ? QStringLiteral("[%1]").arg(address.toString()) : address.toString();
    return QStringLiteral("http://%1:%2/").arg(host).arg(port);
}

// A specific --bind-address is the only address a phone can use. Otherwise every
// up, non-loopback IPv4 address is offered: adapters that look virtual (VM, VPN, tunnels)
// last, and within each group private ranges first (192.168, 10, 172.16/12).
QStringList partyJoinUrls(const QHostAddress &bindAddress, quint16 port)
{
    if (bindAddress != QHostAddress::Any && bindAddress != QHostAddress::AnyIPv4
        && bindAddress != QHostAddress::AnyIPv6)
        return {joinUrl(bindAddress, port)};

    struct Candidate
    {
        QString url;
        int rank;
        bool isVirtual;
    };
    const QStringList virtualMarkers = {
        QStringLiteral("vEthernet"), QStringLiteral("VirtualBox"), QStringLiteral("VMware"),
        QStringLiteral("Hamachi"), QStringLiteral("Radmin"), QStringLiteral("TAP"),
        QStringLiteral("TUN"), QStringLiteral("WSL"), QStringLiteral("Loopback"),
        QStringLiteral("Nord"), QStringLiteral("Outline"), QStringLiteral("VPN")};
    QList<Candidate> candidates;
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &networkInterface : interfaces) {
        const QNetworkInterface::InterfaceFlags flags = networkInterface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack))
            continue;
        bool isVirtual = false;
        for (const QString &marker : virtualMarkers) {
            if (networkInterface.humanReadableName().contains(marker, Qt::CaseInsensitive))
                isVirtual = true;
        }
        for (const QNetworkAddressEntry &entry : networkInterface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback())
                continue;
            const quint32 value = ip.toIPv4Address();
            const int first = static_cast<int>(value >> 24);
            const int second = static_cast<int>((value >> 16) & 0xFF);
            if (first == 169 && second == 254)
                continue;
            int rank = 3;
            if (first == 192 && second == 168)
                rank = 0;
            else if (first == 10)
                rank = 1;
            else if (first == 172 && second >= 16 && second <= 31)
                rank = 2;
            candidates.append(Candidate{joinUrl(ip, port), rank, isVirtual});
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
        [](const Candidate &left, const Candidate &right) {
            return left.isVirtual != right.isVirtual ? left.isVirtual < right.isVirtual
                                                     : left.rank < right.rank;
        });
    QStringList urls;
    for (const Candidate &candidate : candidates) {
        if (!urls.contains(candidate.url))
            urls.append(candidate.url);
    }
    return urls;
}

QByteArray partyJson(quint16 websocketPort, const QStringList &joinUrls)
{
    return QJsonDocument(QJsonObject{
        {QStringLiteral("schema_version"), 1},
        {QStringLiteral("ws_port"), static_cast<int>(websocketPort)},
        {QStringLiteral("join_urls"), QJsonArray::fromStringList(joinUrls)}})
        .toJson(QJsonDocument::Compact);
}

// web/vite.config.ts toAssetUrl, restricted to what the client may be told: only image
// files below /assets/. Absolute local paths, file: URLs and videos yield an empty string,
// which makes web/src/backdrop.ts keep its built-in default.
QString assetUrl(const QString &imagePath)
{
    QString url = imagePath.trimmed();
    if (url.startsWith(QLatin1String("image/")))
        url = QStringLiteral("/assets/") + url.mid(6);
    if (!url.startsWith(QLatin1String("/assets/")))
        return QString();
    const QStringList segments = url.mid(8).split(QLatin1Char('/'));
    QStringList encoded;
    for (const QString &segment : segments) {
        if (segment.isEmpty() || segment.startsWith(QLatin1Char('.'))
            || segment.contains(QLatin1Char('\\')) || segment.contains(QLatin1Char(':')))
            return QString();
        encoded.append(QString::fromLatin1(QUrl::toPercentEncoding(segment)));
    }
    const QStringList imageSuffixes = {QStringLiteral("png"), QStringLiteral("jpg"),
        QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("gif"),
        QStringLiteral("avif"), QStringLiteral("bmp"), QStringLiteral("svg")};
    if (!imageSuffixes.contains(QFileInfo(segments.last()).suffix().toLower()))
        return QString();
    return QStringLiteral("/assets/") + encoded.join(QLatin1Char('/'));
}

QString iniValue(const QString &text, const QString &key, const QString &fallback)
{
    const QString prefix = key + QLatin1Char('=');
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.startsWith(prefix))
            return line.mid(prefix.size()).trimmed();
    }
    return fallback;
}

QString skinString(const QString &text, const QString &key, const QString &fallback = QString())
{
    const QRegularExpression pattern(QStringLiteral("\"%1\"\\s*:\\s*\"([^\"]+)\"")
        .arg(QRegularExpression::escape(key)));
    const QRegularExpressionMatch match = pattern.match(text);
    return match.hasMatch() ? match.captured(1) : fallback;
}

// Body of /game-ui-config.json, built like serveGameUiConfig() in web/vite.config.ts from
// <mediaRoot>/config.ini and <mediaRoot>/skins/fulldefaultSkin.image.json. Without a
// config.ini every field is empty, so the client falls back to its defaults.
QByteArray gameUiConfigJson(const QString &mediaRoot)
{
    QJsonObject config{{QStringLiteral("backgroundImage"), QString()},
                       {QStringLiteral("tableBgImage"), QString()},
                       {QStringLiteral("enableAutoBackgroundChange"), true},
                       {QStringLiteral("tableBgByKingdom"), QJsonObject()}};
    QFile iniFile(QDir(mediaRoot).filePath(QStringLiteral("config.ini")));
    if (iniFile.open(QIODevice::ReadOnly)) {
        const QString ini = QString::fromUtf8(iniFile.readAll());
        QFile skinFile(QDir(mediaRoot).filePath(QStringLiteral("skins/fulldefaultSkin.image.json")));
        const QString skin = skinFile.open(QIODevice::ReadOnly)
            ? QString::fromUtf8(skinFile.readAll()) : QString();
        QJsonObject byKingdom;
        for (const QString &kingdom : {QStringLiteral("wei"), QStringLiteral("shu"),
                                       QStringLiteral("wu"), QStringLiteral("qun"),
                                       QStringLiteral("jin"), QStringLiteral("god")}) {
            const QString url = assetUrl(skinString(skin, QStringLiteral("tableBg") + kingdom));
            if (!url.isEmpty())
                byKingdom.insert(kingdom, url);
        }
        config.insert(QStringLiteral("backgroundImage"), assetUrl(iniValue(ini,
            QStringLiteral("BackgroundImage"), QStringLiteral("image/system/backdrop/2.jpg"))));
        config.insert(QStringLiteral("tableBgImage"), assetUrl(iniValue(ini,
            QStringLiteral("TableBgImage"),
            skinString(skin, QStringLiteral("tableBg"),
                       QStringLiteral("image/system/backdrop/default.jpg")))));
        config.insert(QStringLiteral("enableAutoBackgroundChange"),
            iniValue(ini, QStringLiteral("EnableAutoBackgroundChange"),
                     QStringLiteral("true")) == QLatin1String("true"));
        config.insert(QStringLiteral("tableBgByKingdom"), byKingdom);
    }
    return QJsonDocument(config).toJson(QJsonDocument::Compact);
}

// Called after server.listen() succeeded: binds the web host to the game address and
// hands it a copy of everything it serves.
bool startWebHost(const ServerCommandLineOptions &options, Server &server,
                  WebHost &webHost, WebHostStartup *startup, QString *error)
{
    // Going through the server also primes the pair its first Hello reuses.
    const Server::RulesHandshake handshake = server.rulesHandshake();
    const ServerStatusSnapshot snapshot = server.statusSnapshot();
    const QJsonArray files = handshake.content.value(QStringLiteral("files")).toArray();
    if (files.isEmpty() || !QSanRules::validate(handshake.bundle)) {
        *error = QStringLiteral("this runtime root cannot seal the declared-v2 rules identity "
            "that browser clients require, so web hosting is refused (see docs/web-client.md)");
        return false;
    }
    if (snapshot.websocketPort == 0) {
        *error = QStringLiteral("the WebSocket gateway is not listening, so browser clients could not join");
        return false;
    }

    WebHostOptions hostOptions;
    for (const QJsonValue &value : files) {
        const QJsonObject file = value.toObject();
        const QString hash = file.value(QStringLiteral("sha256")).toString();
        const QString path = file.value(QStringLiteral("path")).toString();
        if (hash.size() != 64 || path.isEmpty()) {
            *error = QStringLiteral("the rules content manifest has a malformed entry");
            return false;
        }
        hostOptions.contentFiles.insert(hash.toLatin1(), QSanRuntimePaths::assetPath(path));
    }
    const QString mediaRoot = options.webMediaRoot.value_or(QSanRuntimePaths::assetRoot());
    hostOptions.webRoot = *options.webRoot;
    hostOptions.mediaRoot = mediaRoot;
    hostOptions.packagesRoot = QSanRuntimePaths::assetPath(QStringLiteral("packages"));
    hostOptions.bindAddress = gameBindAddress(Config.BindAddress);
    hostOptions.port = options.webPort.value_or(0);
    hostOptions.uiConfigJson = gameUiConfigJson(mediaRoot);
    hostOptions.partyJson = partyJson(snapshot.websocketPort, QStringList());
    if (!webHost.start(hostOptions, error))
        return false;

    // The web port may have been chosen by the OS, so the join URLs exist only now.
    startup->address = webHost.address().toString();
    startup->port = webHost.port();
    startup->webRoot = hostOptions.webRoot;
    startup->joinUrls = partyJoinUrls(hostOptions.bindAddress, webHost.port());
    webHost.setPartyJson(partyJson(snapshot.websocketPort, startup->joinUrls));
    return true;
}

QStringList webHostMessages(const WebHostStartup &startup)
{
    QStringList messages;
    messages << QStringLiteral("Web host listening on %1:%2 web_root=%3")
        .arg(startup.address, QString::number(startup.port), startup.webRoot);
    for (const QString &url : startup.joinUrls)
        messages << QStringLiteral("Party join URL: %1").arg(url);
    // A listener bound to one address does not answer on loopback.
    const QHostAddress bound(startup.address);
    const bool anyAddress = bound == QHostAddress::Any || bound == QHostAddress::AnyIPv4
        || bound == QHostAddress::AnyIPv6;
    messages << QStringLiteral("Party host page: %1host")
        .arg(joinUrl(anyAddress ? QHostAddress(QHostAddress::LocalHost) : bound, startup.port));
    return messages;
}
#endif
}

#if defined(QSAN_XP_LEGACY) || defined(QSAN_MANAGED_SERVER_ENTRY)
int qsanStandaloneServerMain(int argc, char **argv)
#else
int main(int argc, char **argv)
#endif
{
    // QHash may initialize while parsing the command line. Select deterministic
    // hashing before QCoreApplication whenever a game seed was requested.
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--seed") == 0 || qstrncmp(argv[i], "--seed=", 7) == 0
            || qstrcmp(argv[i], "-s") == 0 || qstrncmp(argv[i], "-s=", 3) == 0) {
            qputenv("QT_HASH_SEED", "0");
            break;
        }
    }

    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qsanguosha_server"));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(QSanVersion::Number));

    const ServerCommandLineResult commandLine = parseServerCommandLine(app.arguments());
    if (!commandLine.success) {
        printCommandLineError(commandLine.error);
        return CliUsageExitCode;
    }
    const ServerCommandLineOptions &options = commandLine.options;
    QTextStream out(stdout);
    if (options.helpRequested) {
        out << serverCommandLineHelpText();
        return 0;
    }
    if (options.versionRequested) {
        out << QCoreApplication::applicationName() << ' '
            << QCoreApplication::applicationVersion() << Qt::endl;
        return 0;
    }

    if (options.configFile) {
        const ServerConfigLoadResult configFile = loadServerConfigFile(*options.configFile);
        if (!configFile.success) {
            printConfigurationErrors(configFile.errors);
            return ConfigErrorExitCode;
        }
        Config.setValueOverrides(configFile.values);
    }

    // The runtime layout must be resolved before engine bootstrap: the engine loads
    // "lua/config.lua" directly and exits with exit(1) in its constructor without a real
    // asset root.
    {
        // --asset-root is already in app.arguments(); here it is only consumed once it has
        // passed CLI validation, never silently accepting an empty value.
        QString pathError;
        if (!QSanRuntimePaths::resolve(app.arguments(), &pathError)) {
            QTextStream err(stderr);
            err << pathError << Qt::endl;
            for (const QString &line : QSanRuntimePaths::resolution().candidates)
                err << "  tried " << line << Qt::endl;
            return ConfigErrorExitCode;
        }
    }

    if (options.assetReport) {
        QVariantMap payload;
        payload.insert(QStringLiteral("schema_version"), 1);
        payload.insert(QStringLiteral("runtime_paths"), QSanRuntimePaths::describe());
        const QSanAssetManifest::Report assetReport = QSanAssetManifest::inspect(
            QString(), options.assetManifest.value_or(QString()));
        payload.insert(QStringLiteral("assets"), QSanAssetManifest::describe(assetReport));
        out << QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(payload))
                                     .toJson(QJsonDocument::Indented));
        QTextStream err(stderr);
        for (const QString &line : QSanAssetManifest::diagnostics(assetReport))
            err << line << Qt::endl;
        return assetReport.complete() ? 0 : 7;
    }

    const bool startsServer = !options.listGameModes && !options.acceptanceCatalog
        && !options.printConfig && !options.checkConfig;
    ServerLogger logger;
    QString error;
    if (startsServer) {
        ServerLogConfiguration logConfiguration;
        if (options.logLevel
            && !parseServerLogLevel(*options.logLevel, logConfiguration.level)) {
            printCommandLineError(QStringLiteral("invalid log level '%1'")
                .arg(*options.logLevel));
            return CliUsageExitCode;
        }
        if (options.logFormat
            && !parseServerLogFormat(*options.logFormat, logConfiguration.format)) {
            printCommandLineError(QStringLiteral("invalid log format '%1'")
                .arg(*options.logFormat));
            return CliUsageExitCode;
        }
        if (options.logFile)
            logConfiguration.filePath = *options.logFile;
        if (!logger.start(logConfiguration, error)) {
            printCommandLineError(error);
            return LogFileExitCode;
        }
    }

    CrashHandler::install();
    if (options.seed) {
        QString seedError;
        if (!Server::configureGameSeed(QString::number(*options.seed), &seedError)) {
            printCommandLineError(seedError);
            return CliUsageExitCode;
        }
    }

    if (!EngineBootstrap::initialize(false, &error)) {
        if (startsServer)
            logger.error(QStringLiteral("engine"), error);
        else
            QTextStream(stderr) << error << Qt::endl;
        return 1;
    }
    // The dedicated entry point owns explicit teardown after Server/Room cleanup.
    // Avoid the legacy GUI lifetime hook deleting the engine during aboutToQuit().
    QObject::disconnect(&app, SIGNAL(aboutToQuit()), Sanguosha, SLOT(deleteLater()));

    CrashHandler::setVersion(Sanguosha->getVersionNumber().toUtf8().constData());
    if (options.configFile) {
        const QVariantMap overrides = Config.valueOverrides();
        const auto mode = overrides.constFind(QStringLiteral("GameMode"));
        if (mode != overrides.cend() && !Sanguosha->getGameMode(mode->toString()).isValid()) {
            printConfigurationErrors({QStringLiteral("GameMode: unknown game mode '%1'")
                                          .arg(mode->toString())});
            EngineBootstrap::shutdown();
            return ConfigErrorExitCode;
        }
    }
    if (options.acceptanceCatalog) {
        printAcceptanceCatalog(out);
        EngineBootstrap::shutdown();
        return 0;
    }
    if (options.listGameModes && !options.printConfig && !options.checkConfig) {
        printAvailableGameModes(out);
        EngineBootstrap::shutdown();
        return 0;
    }

    Config.init();
    if (!applyCommandLineOptions(options, error)) {
        printCommandLineError(error);
        EngineBootstrap::shutdown();
        return CliUsageExitCode;
    }
    const QVariantMap effectiveConfig = effectiveServerConfiguration();
    if (options.checkConfig) {
        const QStringList configErrors = validateServerConfigValues(effectiveConfig);
        if (!configErrors.isEmpty()) {
            printConfigurationErrors(configErrors);
            EngineBootstrap::shutdown();
            return ConfigErrorExitCode;
        }
    }
    if (options.listGameModes)
        printAvailableGameModes(out);
    if (options.printConfig) {
        QVariantMap printableConfig = effectiveConfig;
        const QString tokenKey = QStringLiteral("HealthToken");
        if (!printableConfig.value(tokenKey).toString().isEmpty())
            printableConfig.insert(tokenKey, QStringLiteral("<redacted>"));
        out << (options.jsonOutput ? serverConfigJson(printableConfig)
                                  : serverConfigText(printableConfig));
    }
    if (options.checkConfig && !options.printConfig)
        out << "Configuration OK" << Qt::endl;
    if (options.listGameModes || options.printConfig || options.checkConfig) {
        EngineBootstrap::shutdown();
        return 0;
    }

#if defined(Q_OS_WIN)
    if (!SetConsoleCtrlHandler(requestShutdown, TRUE)) {
        logger.error(QStringLiteral("server"),
            QStringLiteral("Unable to install the Windows console control handler"));
        EngineBootstrap::shutdown();
        return 1;
    }
#elif defined(Q_OS_UNIX)
    std::signal(SIGINT, requestShutdown);
    std::signal(SIGTERM, requestShutdown);
#endif
    Server::isHeadlessMode = true;
    int result;
    {
#if QSAN_ENABLE_WEBSOCKETS
        qsanLinkWebSocketGateway();
#endif
        bool running = false;
        Server server(&app);
        ServerConsole console(&server, &logger, &app);
#if QSAN_ENABLE_WEBHOST
        // Declared after the server so it is also destroyed before it.
        WebHost webHost;
        WebHostStartup webHostStartup;
#endif
#if defined(Q_OS_UNIX) || defined(Q_OS_WIN)
        QTimer shutdownTimer;
        shutdownTimer.setInterval(100);
        QObject::connect(&shutdownTimer, &QTimer::timeout, &app,
            [&app, &console, &logger, &shutdownTimer]() {
                const int shutdownCode = requestedShutdownCode();
                if (shutdownCode < 0)
                    return;
                shutdownTimer.stop();
#if defined(Q_OS_WIN)
                const QString message = QStringLiteral(
                    "Shutdown requested by console control %1").arg(shutdownCode);
                const QVariantMap details {
                    {QStringLiteral("control_event"), shutdownCode},
                };
#else
                const QString message = QStringLiteral("Shutdown requested by signal %1")
                    .arg(shutdownCode);
                const QVariantMap details {
                    {QStringLiteral("signal"), shutdownCode},
                };
#endif
                logger.info(QStringLiteral("server"), message, -1, QString(), details);
                if (console.isInteractive())
                    console.writeLog(message);
                app.quit();
            });
        shutdownTimer.start();
#endif
        QObject::connect(&server, &Server::logMessage, &app,
            [&console, &logger](const QString &message) {
                logger.info(QStringLiteral("server"), message);
                if (console.isInteractive())
                    console.writeLog(message);
            });
        QObject::connect(&server, &Server::roomLogMessage, &app,
            [&console, &logger](int roomId, const QString &message) {
                logger.info(QStringLiteral("room"), message, roomId);
                if (console.isInteractive())
                    console.writeLog(message);
            });
        QObject::connect(&server, &Server::playerJoined, &app,
            [&logger](const QString &playerId, const QString &playerName, int roomId) {
                logger.info(QStringLiteral("player"), QStringLiteral("joined"), roomId,
                    playerId, {{QStringLiteral("name"), playerName}});
            });
        QObject::connect(&server, &Server::roomGameStarted, &app,
            [&logger](int roomId, const QString &mode) {
                logger.info(QStringLiteral("room"), QStringLiteral("game_started"),
                    roomId, QString(), {{QStringLiteral("mode"), mode}});
                Server::writeHeadlessLog("[AUTOTEST] game start");
            });
        QObject::connect(&server, &Server::roomGameOver, &app,
            [&logger](int roomId, const QString &mode, const QString &winner) {
                logger.info(QStringLiteral("room"), QStringLiteral("game_over"),
                    roomId, QString(), {{QStringLiteral("mode"), mode},
                                      {QStringLiteral("winner"), winner}});
                Server::writeHeadlessLog(QString("[AUTOTEST] game over %1").arg(winner));
            });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &server,
            [&logger, &running]() {
                running = false;
                logger.info(QStringLiteral("server"), QStringLiteral("stopping"));
            });

        if (!server.listen()) {
            logger.error(QStringLiteral("server"),
                QObject::tr("Unable to listen on the configured server endpoint"),
                -1, QString(), {{QStringLiteral("address"), Config.BindAddress},
                                {QStringLiteral("port"), Config.ServerPort},
                                {QStringLiteral("websocket_port"), Config.WebSocketPort}});
            result = 2;
        }
#if QSAN_ENABLE_WEBHOST
        else if (options.webRoot
                 && !startWebHost(options, server, webHost, &webHostStartup, &error)) {
            logger.error(QStringLiteral("server"),
                QStringLiteral("Unable to start the web host: %1").arg(error),
                -1, QString(), {{QStringLiteral("web_root"), *options.webRoot}});
            result = 2;
        }
#endif
        else {
            for (const QString &message : server.startupMessages())
                logger.debug(QStringLiteral("server"), message);

            const ServerStatusSnapshot snapshot = server.statusSnapshot();
            logger.info(QStringLiteral("server"),
                QStringLiteral("Listening on %1:%2")
                    .arg(snapshot.bindAddress).arg(snapshot.port),
                -1, QString(), {{QStringLiteral("address"), snapshot.bindAddress},
                                {QStringLiteral("port"), snapshot.port},
                                {QStringLiteral("mode"), snapshot.gameMode}});
            if (snapshot.websocketPort != 0)
                logger.info(QStringLiteral("server"),
                    QStringLiteral("WebSocket listening on %1:%2")
                        .arg(snapshot.bindAddress).arg(snapshot.websocketPort),
                    -1, QString(), {{QStringLiteral("address"), snapshot.bindAddress},
                                    {QStringLiteral("websocket_port"), snapshot.websocketPort},
                                    {QStringLiteral("mode"), snapshot.gameMode}});
#if QSAN_ENABLE_WEBHOST
            QStringList webHostLines;
            if (options.webRoot) {
                webHostLines = webHostMessages(webHostStartup);
                logger.info(QStringLiteral("server"), webHostLines.constFirst(),
                    -1, QString(), {{QStringLiteral("address"), webHostStartup.address},
                                    {QStringLiteral("web_port"), webHostStartup.port},
                                    {QStringLiteral("web_root"), webHostStartup.webRoot}});
                for (int i = 1; i < webHostLines.size(); ++i)
                    logger.info(QStringLiteral("server"), webHostLines.at(i),
                        -1, QString(), {{QStringLiteral("web_port"), webHostStartup.port}});
            }
#endif
            running = true;
            ServerHealth health([&server, &running]() {
                return ServerHealth::Status{
                    running && !server.isShuttingDown(), server.isMaintenanceMode(),
                };
            }, [&server]() { return server.statusSnapshot(); },
               [&server]() { return server.roomSnapshots(); });
            bool validHealthPort = false;
            const int healthPort = effectiveConfig.value(QStringLiteral("HealthPort"))
                .toString().toInt(&validHealthPort);
            const QString healthAddress = effectiveConfig.value(QStringLiteral("HealthBindAddress"))
                .toString().trimmed().toLower();
            const QByteArray healthToken = effectiveConfig.value(QStringLiteral("HealthToken"))
                .toString().trimmed().toUtf8();
            if (!validHealthPort || healthPort < 0 || healthPort > 65535
                || !health.listen(healthAddress, static_cast<quint16>(healthPort), healthToken)) {
                logger.warning(QStringLiteral("server"),
                    QStringLiteral("Unable to start the health listener; check health configuration"));
            }
            console.start();
#if QSAN_ENABLE_WEBHOST
            if (console.isInteractive()) {
                for (const QString &line : webHostLines)
                    console.writeLog(line);
            }
#endif
            result = app.exec();
#if QSAN_ENABLE_WEBHOST
            // Phones are dropped before the rooms drain and before the Server goes away.
            webHost.stop();
#endif
            running = false;
            // Destroying a Room with a live RoomThread joins it from main, while the
            // RoomThread may be blocked in a BlockingQueuedConnection to main
            // (Room::signalSetProperty) and the join times out into qFatal. Stop the
            // rooms through the non-blocking disposal path while main still pumps.
            if (!server.shutdownComplete()) {
                server.beginShutdown();
                QEventLoop drainLoop;
                QTimer drainPoll;
                QElapsedTimer drainTimer;
                drainTimer.start();
                QObject::connect(&drainPoll, &QTimer::timeout, &drainLoop,
                    [&server, &drainLoop, &drainTimer]() {
                        if (server.shutdownComplete() || drainTimer.elapsed() >= 30000)
                            drainLoop.quit();
                    });
                drainPoll.start(25);
                drainLoop.exec();
                if (!server.shutdownComplete())
                    logger.warning(QStringLiteral("server"),
                        QStringLiteral("Rooms did not stop within the shutdown deadline"));
            }
            CrashHandler::beginShutdown();
        }
    }
#if defined(Q_OS_WIN)
    SetConsoleCtrlHandler(requestShutdown, FALSE);
#endif
    EngineBootstrap::shutdown();
    logger.info(QStringLiteral("server"), QStringLiteral("stopped"), -1, QString(),
        {{QStringLiteral("exit_code"), result}});
    return result;
}
