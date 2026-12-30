#include "server-command-line.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>

namespace
{
void configureParser(QCommandLineParser &parser)
{
    parser.setApplicationDescription(QStringLiteral("QSanguosha dedicated headless server"));
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
    parser.addOption(QCommandLineOption({QStringLiteral("h"), QStringLiteral("help")},
        QStringLiteral("Show this help and exit.")));
    parser.addOption(QCommandLineOption({QStringLiteral("v"), QStringLiteral("version")},
        QStringLiteral("Show the server version and exit.")));
    parser.addOption(QCommandLineOption({QStringLiteral("p"), QStringLiteral("port")},
        QStringLiteral("Listen on TCP port <port> (0-65535; 0 selects an ephemeral port)."),
        QStringLiteral("port")));
    parser.addOption(QCommandLineOption(QStringLiteral("websocket-port"),
        QStringLiteral("Listen for WebSocket clients on TCP port <port> (0-65535; 0 selects an ephemeral port)."),
        QStringLiteral("port")));
    parser.addOption(QCommandLineOption(QStringLiteral("bind-address"),
        QStringLiteral("Bind to an IP address, any, any-ipv4, or any-ipv6."),
        QStringLiteral("address")));
    parser.addOption(QCommandLineOption({QStringLiteral("m"), QStringLiteral("game-mode")},
        QStringLiteral("Use game mode <id> for this run."), QStringLiteral("id")));
    parser.addOption(QCommandLineOption({QStringLiteral("n"), QStringLiteral("server-name")},
        QStringLiteral("Advertise <name> as the server name."), QStringLiteral("name")));
    parser.addOption(QCommandLineOption(QStringLiteral("force-general"),
        QStringLiteral("Give general <name> to the room owner (else the lord) in every game (acceptance runs)."),
        QStringLiteral("name")));
    parser.addOption(QCommandLineOption(QStringLiteral("operation-timeout"),
        QStringLiteral("Set the operation timeout in seconds; 0 disables it."),
        QStringLiteral("seconds")));
    parser.addOption(QCommandLineOption(QStringLiteral("ai"),
        QStringLiteral("Enable or disable server AI (on|off)."), QStringLiteral("state")));
    parser.addOption(QCommandLineOption(QStringLiteral("ai-delay"),
        QStringLiteral("Set the AI delay in milliseconds (0-600000)."),
        QStringLiteral("milliseconds")));
    parser.addOption(QCommandLineOption({QStringLiteral("s"), QStringLiteral("seed")},
        QStringLiteral("Use an unsigned 64-bit deterministic game seed."),
        QStringLiteral("seed")));
    parser.addOption(QCommandLineOption(QStringLiteral("autotest-log"),
        QStringLiteral("Write automation markers to <path>."), QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("record-dir"),
        QStringLiteral("Record each room and recipient in a new replay directory."), QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("log-level"),
        QStringLiteral("Set the minimum log level (debug|info|warning|error)."),
        QStringLiteral("level"), QStringLiteral("info")));
    parser.addOption(QCommandLineOption(QStringLiteral("log-file"),
        QStringLiteral("Append operational logs to <path> instead of stdout."),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("log-format"),
        QStringLiteral("Set the operational log format (text|json)."),
        QStringLiteral("format"), QStringLiteral("text")));
    parser.addOption(QCommandLineOption({QStringLiteral("c"), QStringLiteral("config")},
        QStringLiteral("Overlay server settings from an INI <path>."), QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("list-game-modes"),
        QStringLiteral("List available game modes and exit.")));
    parser.addOption(QCommandLineOption(QStringLiteral("acceptance-catalog"),
        QStringLiteral("Export the loaded general/skill acceptance catalog as JSON and exit.")));
    parser.addOption(QCommandLineOption(QStringLiteral("check-config"),
        QStringLiteral("Validate the effective server configuration and exit.")));
    parser.addOption(QCommandLineOption(QStringLiteral("print-config"),
        QStringLiteral("Print the effective server configuration and exit.")));
    parser.addOption(QCommandLineOption(QStringLiteral("json"),
        QStringLiteral("Use JSON output with --print-config.")));
    parser.addOption(QCommandLineOption(QStringLiteral("asset-root"),
        QStringLiteral("Load game data from <path> instead of the detected install tree."),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("asset-manifest"),
        QStringLiteral("Check assets against <path> instead of the installed manifest."),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("asset-report"),
        QStringLiteral("Print the resolved runtime layout and asset manifest state, then exit.")));
#if QSAN_ENABLE_WEBHOST
    parser.addOption(QCommandLineOption(QStringLiteral("web-root"),
        QStringLiteral("Serve the built web client in <dir> (must contain index.html) over HTTP."),
        QStringLiteral("dir")));
    parser.addOption(QCommandLineOption(QStringLiteral("web-port"),
        QStringLiteral("Serve the web client on TCP port <port> (0-65535; 0 selects an ephemeral port). Requires --web-root."),
        QStringLiteral("port")));
    parser.addOption(QCommandLineOption(QStringLiteral("web-media-root"),
        QStringLiteral("Serve the web client's image/ and audio/ from <dir> instead of the asset root. Requires --web-root."),
        QStringLiteral("dir")));
#endif
}

bool rejectDuplicateValue(const QCommandLineParser &parser, const QString &name, QString &error)
{
    if (parser.values(name).size() <= 1)
        return true;
    error = QStringLiteral("option '--%1' may only be specified once").arg(name);
    return false;
}

bool parseBoundedInteger(const QCommandLineParser &parser, const QString &name,
                         qlonglong minimum, qlonglong maximum, qlonglong &result,
                         QString &error)
{
    if (!rejectDuplicateValue(parser, name, error))
        return false;
    bool ok = false;
    result = parser.value(name).toLongLong(&ok, 10);
    if (!ok || result < minimum || result > maximum) {
        error = QStringLiteral("invalid --%1 value '%2' (expected %3-%4)")
            .arg(name, parser.value(name))
            .arg(minimum)
            .arg(maximum);
        return false;
    }
    return true;
}

bool parseSeed(const QCommandLineParser &parser, quint64 &seed, QString &error)
{
    const QString name = QStringLiteral("seed");
    if (!rejectDuplicateValue(parser, name, error))
        return false;
    const QString value = parser.value(name);
    if (value.isEmpty()) {
        error = QStringLiteral("invalid --seed value: an unsigned integer is required");
        return false;
    }
    for (const QChar character : value) {
        if (character < QLatin1Char('0') || character > QLatin1Char('9')) {
            error = QStringLiteral("invalid --seed value '%1' (expected an unsigned 64-bit integer)")
                .arg(value);
            return false;
        }
    }
    bool ok = false;
    seed = value.toULongLong(&ok, 10);
    if (!ok) {
        error = QStringLiteral("invalid --seed value '%1' (expected an unsigned 64-bit integer)")
            .arg(value);
        return false;
    }
    return true;
}

bool parseBindAddress(const QCommandLineParser &parser, QString &address, QString &error)
{
    const QString name = QStringLiteral("bind-address");
    if (!rejectDuplicateValue(parser, name, error))
        return false;
    const QString value = parser.value(name).trimmed();
    const QString normalized = value.toLower();
    if (normalized == QLatin1String("any")
        || normalized == QLatin1String("any-ipv4")
        || normalized == QLatin1String("any-ipv6")) {
        address = normalized;
        return true;
    }
    QHostAddress parsed;
    if (value.isEmpty() || !parsed.setAddress(value)) {
        error = QStringLiteral("invalid --bind-address value '%1' (expected an IP address)")
            .arg(value);
        return false;
    }
    address = parsed.toString();
    return true;
}

#if QSAN_ENABLE_WEBHOST
bool parseWebOptions(const QCommandLineParser &parser, ServerCommandLineResult &result)
{
    const QString rootName = QStringLiteral("web-root");
    const QString portName = QStringLiteral("web-port");
    const QString mediaRootName = QStringLiteral("web-media-root");
    for (const QString &name : {portName, mediaRootName}) {
        if (parser.isSet(name) && !parser.isSet(rootName)) {
            result.error = QStringLiteral("option '--%1' requires '--web-root'").arg(name);
            return false;
        }
    }
    if (parser.isSet(portName)) {
        qlonglong port = 0;
        if (!parseBoundedInteger(parser, portName, 0, 65535, port, result.error))
            return false;
        result.options.webPort = static_cast<quint16>(port);
    }

    const auto parseDirectory = [&parser, &result](const QString &name, bool requireIndex,
                                                    std::optional<QString> &target) {
        if (!parser.isSet(name))
            return true;
        if (!rejectDuplicateValue(parser, name, result.error))
            return false;
        const QString value = parser.value(name).trimmed();
        if (value.isEmpty()) {
            result.error = QStringLiteral("option '--%1' requires a non-empty value").arg(name);
            return false;
        }
        // Startup later changes the working directory to the asset root.
        const QString directory = QDir::cleanPath(QFileInfo(value).absoluteFilePath());
        if (!QFileInfo(directory).isDir()) {
            result.error = QStringLiteral("option '--%1' directory '%2' does not exist")
                .arg(name, directory);
            return false;
        }
        if (requireIndex && !QFileInfo(QDir(directory).filePath(QStringLiteral("index.html"))).isFile()) {
            result.error = QStringLiteral("option '--%1' directory '%2' does not contain index.html")
                .arg(name, directory);
            return false;
        }
        target = directory;
        return true;
    };
    return parseDirectory(rootName, true, result.options.webRoot)
        && parseDirectory(mediaRootName, false, result.options.webMediaRoot);
}
#endif
}

ServerCommandLineResult parseServerCommandLine(const QStringList &arguments)
{
    ServerCommandLineResult result;
    if (arguments.isEmpty()) {
        result.error = QStringLiteral("missing program name");
        return result;
    }

    QCommandLineParser parser;
    configureParser(parser);
    if (!parser.parse(arguments)) {
        result.error = parser.errorText();
        return result;
    }
    if (!parser.positionalArguments().isEmpty()) {
        result.error = QStringLiteral("unexpected positional argument '%1'")
            .arg(parser.positionalArguments().constFirst());
        return result;
    }

    result.options.helpRequested = parser.isSet(QStringLiteral("help"));
    result.options.versionRequested = parser.isSet(QStringLiteral("version"));
    result.options.listGameModes = parser.isSet(QStringLiteral("list-game-modes"));
    result.options.acceptanceCatalog = parser.isSet(QStringLiteral("acceptance-catalog"));
    result.options.printConfig = parser.isSet(QStringLiteral("print-config"));
    result.options.checkConfig = parser.isSet(QStringLiteral("check-config"));
    result.options.jsonOutput = parser.isSet(QStringLiteral("json"));
    result.options.assetReport = parser.isSet(QStringLiteral("asset-report"));
    if (result.options.acceptanceCatalog && (result.options.listGameModes
            || result.options.printConfig || result.options.checkConfig
            || result.options.assetReport || result.options.jsonOutput)) {
        result.error = QStringLiteral("option '--acceptance-catalog' cannot be combined with other report options");
        return result;
    }
    if (result.options.jsonOutput && !result.options.printConfig) {
        result.error = QStringLiteral("option '--json' requires '--print-config'");
        return result;
    }
    if (result.options.jsonOutput && result.options.listGameModes) {
        result.error = QStringLiteral("option '--json' cannot be combined with '--list-game-modes'");
        return result;
    }

    qlonglong integer = 0;
    if (parser.isSet(QStringLiteral("port"))) {
        if (!parseBoundedInteger(parser, QStringLiteral("port"), 0, 65535,
                                 integer, result.error))
            return result;
        result.options.port = static_cast<quint16>(integer);
    }
    if (parser.isSet(QStringLiteral("websocket-port"))) {
        if (!parseBoundedInteger(parser, QStringLiteral("websocket-port"), 0, 65535,
                                 integer, result.error))
            return result;
        result.options.websocketPort = static_cast<quint16>(integer);
    }
    if (parser.isSet(QStringLiteral("operation-timeout"))) {
        if (!parseBoundedInteger(parser, QStringLiteral("operation-timeout"), 0, 86400,
                                 integer, result.error))
            return result;
        result.options.operationTimeout = static_cast<int>(integer);
    }
    if (parser.isSet(QStringLiteral("ai-delay"))) {
        if (!parseBoundedInteger(parser, QStringLiteral("ai-delay"), 0, 600000,
                                 integer, result.error))
            return result;
        result.options.aiDelay = static_cast<int>(integer);
    }
    if (parser.isSet(QStringLiteral("seed"))) {
        quint64 seed = 0;
        if (!parseSeed(parser, seed, result.error))
            return result;
        result.options.seed = seed;
    }
    if (parser.isSet(QStringLiteral("bind-address"))) {
        QString address;
        if (!parseBindAddress(parser, address, result.error))
            return result;
        result.options.bindAddress = address;
    }

    const auto parseNonEmptyText = [&parser, &result](const QString &name,
                                                       std::optional<QString> &target) {
        if (!parser.isSet(name))
            return true;
        if (!rejectDuplicateValue(parser, name, result.error))
            return false;
        const QString value = parser.value(name).trimmed();
        if (value.isEmpty()) {
            result.error = QStringLiteral("option '--%1' requires a non-empty value").arg(name);
            return false;
        }
        target = value;
        return true;
    };
    if (!parseNonEmptyText(QStringLiteral("game-mode"), result.options.gameMode)
        || !parseNonEmptyText(QStringLiteral("server-name"), result.options.serverName)
        || !parseNonEmptyText(QStringLiteral("force-general"), result.options.forceGeneral)
        || !parseNonEmptyText(QStringLiteral("autotest-log"), result.options.autotestLog)
        || !parseNonEmptyText(QStringLiteral("record-dir"), result.options.recordDirectory)
        || !parseNonEmptyText(QStringLiteral("config"), result.options.configFile)
        || !parseNonEmptyText(QStringLiteral("log-file"), result.options.logFile)
        || !parseNonEmptyText(QStringLiteral("asset-root"), result.options.assetRoot)
        || !parseNonEmptyText(QStringLiteral("asset-manifest"), result.options.assetManifest))
        return result;

    const auto parseChoice = [&parser, &result](const QString &name,
                                                const QStringList &choices,
                                                std::optional<QString> &target) {
        if (!parser.isSet(name))
            return true;
        if (!rejectDuplicateValue(parser, name, result.error))
            return false;
        const QString value = parser.value(name).trimmed().toLower();
        if (!choices.contains(value)) {
            result.error = QStringLiteral("invalid --%1 value '%2' (expected %3)")
                .arg(name, parser.value(name), choices.join(QStringLiteral(" or ")));
            return false;
        }
        target = value;
        return true;
    };
    if (!parseChoice(QStringLiteral("log-level"),
                     {QStringLiteral("debug"), QStringLiteral("info"),
                      QStringLiteral("warning"), QStringLiteral("error")},
                     result.options.logLevel)
        || !parseChoice(QStringLiteral("log-format"),
                        {QStringLiteral("text"), QStringLiteral("json")},
                        result.options.logFormat))
        return result;

    if (parser.isSet(QStringLiteral("ai"))) {
        if (!rejectDuplicateValue(parser, QStringLiteral("ai"), result.error))
            return result;
        const QString value = parser.value(QStringLiteral("ai")).trimmed().toLower();
        if (value == QLatin1String("on") || value == QLatin1String("true")
            || value == QLatin1String("1")) {
            result.options.aiEnabled = true;
        } else if (value == QLatin1String("off") || value == QLatin1String("false")
                   || value == QLatin1String("0")) {
            result.options.aiEnabled = false;
        } else {
            result.error = QStringLiteral("invalid --ai value '%1' (expected on or off)")
                .arg(parser.value(QStringLiteral("ai")));
            return result;
        }
    }

#if QSAN_ENABLE_WEBHOST
    if (!parseWebOptions(parser, result))
        return result;
#endif

    result.success = true;
    return result;
}

QString serverCommandLineHelpText()
{
    QCommandLineParser parser;
    configureParser(parser);
    return parser.helpText();
}
