#include "settings.h"
//#include "photo.h"
//#include "card.h"
#include "engine.h"
#include "package.h"
#include "package-selection-policy.h"
#include "crashhandler.h"
#include <QMutexLocker>
#include <atomic>
#ifdef Q_OS_IOS
#include <QDir>
#include <QStandardPaths>
#endif
#if !defined(QSAN_ENGINE_BUILD)
#include <QApplication>
#include <QStyleFactory>
#include <QStyleHints>
#include <QGuiApplication>
#endif

Settings Config;

#ifdef Q_OS_IOS
namespace {
QString iosConfigFile()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (!dir.isEmpty())
        QDir().mkpath(dir);
    return dir.isEmpty()
        ? QStringLiteral("config.ini")
        : QDir(dir).filePath(QStringLiteral("config.ini"));
}
}
#endif

#if !defined(QSAN_ENGINE_BUILD)
// Build the light/dark base palette without relying on standardPalette().
// 0 follows the system, 1 forces light, and 2 forces dark.
static QPalette buildColorSchemePalette(int scheme)
{
    int s = qBound(0, scheme, 2);
    Qt::ColorScheme systemScheme = QGuiApplication::styleHints()->colorScheme();
    bool dark = (s == 2) || (s == 0 && systemScheme == Qt::ColorScheme::Dark);

    // Create a fresh Fusion style so standardPalette() has no cached state.
    // Reusing the previous style would carry its old palette forward.
    QStyle *fusion = QStyleFactory::create("Fusion");
    qApp->setStyle(fusion);
    QPalette pal;
    if (dark) {
        // Dark palette follows Qt's official example, with softer gray text and a neutral blue-gray highlight.
        // The system accent is too bright against the dark background.
        const QColor softText(0xcf, 0xcf, 0xcf);
        const QColor softDisabled(0x80, 0x80, 0x80);
        pal.setColor(QPalette::Window, QColor(0x35, 0x35, 0x35));
        pal.setColor(QPalette::WindowText, softText);
        pal.setColor(QPalette::Base, QColor(0x1e, 0x1e, 0x1e));
        pal.setColor(QPalette::AlternateBase, QColor(0x35, 0x35, 0x35));
        pal.setColor(QPalette::ToolTipBase, QColor(0x35, 0x35, 0x35));
        pal.setColor(QPalette::ToolTipText, softText);
        pal.setColor(QPalette::Text, softText);
        pal.setColor(QPalette::Button, QColor(0x35, 0x35, 0x35));
        pal.setColor(QPalette::ButtonText, softText);
        pal.setColor(QPalette::BrightText, QColor(0xff, 0x45, 0x45));
        pal.setColor(QPalette::Link, QColor(0x2a, 0x82, 0xda));
        pal.setColor(QPalette::Highlight, QColor(0x2a, 0x82, 0xda));
        pal.setColor(QPalette::HighlightedText, Qt::black);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, softDisabled);
        pal.setColor(QPalette::Disabled, QPalette::Text, softDisabled);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, softDisabled);
        pal.setColor(QPalette::Disabled, QPalette::Button, QColor(0x2b, 0x2b, 0x2b));
    } else {
        // Set explicit Fusion light values even when the system is dark; otherwise
        // standardPalette() would return dark colors.
        const QColor button(0xef, 0xef, 0xef);
        const QColor text(Qt::black);
        const QColor disabled(0x80, 0x80, 0x80);
        pal.setColor(QPalette::Window, button);
        pal.setColor(QPalette::WindowText, text);
        pal.setColor(QPalette::Base, Qt::white);
        pal.setColor(QPalette::AlternateBase, QColor(0xe7, 0xe7, 0xe7));
        pal.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xdc));
        pal.setColor(QPalette::ToolTipText, text);
        pal.setColor(QPalette::Text, text);
        pal.setColor(QPalette::Button, button);
        pal.setColor(QPalette::ButtonText, text);
        pal.setColor(QPalette::BrightText, Qt::white);
        pal.setColor(QPalette::Link, QColor(0x00, 0x00, 0xff));
        pal.setColor(QPalette::Highlight, QColor(0x30, 0x8c, 0xc6));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
        pal.setColor(QPalette::Disabled, QPalette::Text, disabled);
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
        pal.setColor(QPalette::Disabled, QPalette::Button, button);
    }
    // Route every branch through setPalette so switching light -> dark -> light updates the palette.
    return pal;
}

// Shared entry point: set the palette and repolish the stylesheet.
// QSS palette(base/window) values are resolved when setStyleSheet() runs.
// Clear and reapply the stylesheet so tabs and buttons use the new palette.
// This repolishes tab contents and button backgrounds with the new palette.
static void applyPalette(const QPalette &pal)
{
    qApp->setPalette(pal);
    QString ss = qApp->styleSheet();
    if (!ss.isEmpty()) {
        qApp->setStyleSheet(QString());
        qApp->setStyleSheet(ss);
    }
}

void applyColorScheme(int scheme)
{
    // Headless modes such as -server, --lua-test and --headless use only
    // QCoreApplication, so skip QApplication-only style and palette APIs.
    if (!qobject_cast<QApplication *>(qApp))
        return;
    applyPalette(buildColorSchemePalette(scheme));
}

// Convert luma to grayscale (Rec. 601).
static QColor grayColor(const QColor &c)
{
    int lum = qRound(0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue());
    return QColor(lum, lum, lum, c.alpha());
}

void applyVisualMode(const QString &mode)
{
    if (!qobject_cast<QApplication *>(qApp))
        return;
    // Normal mode restores the current light/dark theme palette.
    if (mode == "normal") {
        applyColorScheme(Config.ColorScheme);
        return;
    }

    QPalette pal = buildColorSchemePalette(Config.ColorScheme);
    if (mode == "grayscale") {
        // Grayscale desaturates role colors on top of the current theme.
        const QList<QPalette::ColorRole> roles = {
            QPalette::Window, QPalette::WindowText, QPalette::Base,
            QPalette::AlternateBase, QPalette::ToolTipBase, QPalette::ToolTipText,
            QPalette::Text, QPalette::Button, QPalette::ButtonText,
            QPalette::BrightText, QPalette::Link, QPalette::Highlight,
            QPalette::HighlightedText
        };
        foreach (QPalette::ColorRole role, roles) {
            pal.setColor(role, grayColor(pal.color(role)));
            pal.setColor(QPalette::Disabled, role, grayColor(pal.color(QPalette::Disabled, role)));
        }
    } else {
        // High-contrast mode uses a black-and-white palette.
        pal.setColor(QPalette::Window, Qt::white);
        pal.setColor(QPalette::WindowText, Qt::black);
        pal.setColor(QPalette::Base, Qt::white);
        pal.setColor(QPalette::AlternateBase, QColor(0xe0, 0xe0, 0xe0));
        pal.setColor(QPalette::ToolTipBase, Qt::white);
        pal.setColor(QPalette::ToolTipText, Qt::black);
        pal.setColor(QPalette::Text, Qt::black);
        pal.setColor(QPalette::Button, Qt::white);
        pal.setColor(QPalette::ButtonText, Qt::black);
        pal.setColor(QPalette::BrightText, Qt::black);
        pal.setColor(QPalette::Link, Qt::black);
        pal.setColor(QPalette::Highlight, Qt::black);
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x80, 0x80, 0x80));
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x80, 0x80, 0x80));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x80, 0x80, 0x80));
        pal.setColor(QPalette::Disabled, QPalette::Button, QColor(0xe0, 0xe0, 0xe0));
    }
    applyPalette(pal);
}
#endif

// -1 until resolved. Read for every event by the BP event filters.
static std::atomic<int> g_bigPictureMode{-1};
static bool g_bigPictureLocked = false;

bool qsanBigPictureModeActive()
{
    const int mode = g_bigPictureMode.load(std::memory_order_relaxed);
    if (mode >= 0)
        return mode != 0;
    const QByteArray env = qgetenv("QSAN_BIG_PICTURE");
    if (!env.isEmpty())
        return env != "0" && env.toLower() != "false";
    // main.cpp normalizes --big-picture and this stored key into the env var on
    // the GUI path; reading the key here keeps the check correct for callers
    // that never passed through that normalization (tests, embedded runs).
    return Config.value(QStringLiteral("BigPicture/Enabled"), false).toBool();
}

void qsanSetBigPictureMode(bool enabled)
{
    g_bigPictureMode.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

void qsanLockBigPictureMode()
{
    qsanSetBigPictureMode(qsanBigPictureModeActive());
    g_bigPictureLocked = true;
}

bool qsanBigPictureModeLocked()
{
    return g_bigPictureLocked;
}

// Settings files may be hand-edited: non-numeric, negative or >1 values must be clamped to
// a safe value instead of handing 0/NaN straight to the audio backend.
static float clampVolume(const QVariant &raw, float fallback)
{
    if (!raw.isValid())
        return fallback;
    bool ok = false;
    const float parsed = raw.toFloat(&ok);
    if (!ok || parsed != parsed) // NaN
        return fallback;
    return qBound(0.0f, parsed, 1.0f);
}

static const qreal ViewWidth = 1280 * 0.8;
static const qreal ViewHeight = 800 * 0.8;

//consts
const int Settings::S_SURRENDER_REQUEST_MIN_INTERVAL = 5000;
const int Settings::S_PROGRESS_BAR_UPDATE_INTERVAL = 200;
const int Settings::S_SERVER_TIMEOUT_GRACIOUS_PERIOD = 1000;
const int Settings::S_MOVE_CARD_ANIMATION_DURATION = 600;
const int Settings::S_JUDGE_ANIMATION_DURATION = 1200;
const int Settings::S_JUDGE_LONG_DELAY = 800;

Settings::Settings()
#if defined(QSAN_XP_LEGACY)
    // The managed helper receives this before static initialization. GUI and
    // standalone settings live in the user's profile, never the asset tree.
    : QSettings(!qEnvironmentVariable("QSAN_SESSION_SETTINGS").isEmpty()
        ? qEnvironmentVariable("QSAN_SESSION_SETTINGS")
        : (qEnvironmentVariable("QSAN_XP_SETTINGS").isEmpty()
            ? qEnvironmentVariable("APPDATA") + "/QSanguoshaXP/config.ini"
            : qEnvironmentVariable("QSAN_XP_SETTINGS")), QSettings::IniFormat)
#elif defined(Q_OS_WIN32) || defined(QSAN_WASM_RULES_FIXTURES) || defined(QSAN_WASM_CLIENT_RUNTIME)
    : QSettings(!qEnvironmentVariable("QSAN_SESSION_SETTINGS").isEmpty()
        ? qEnvironmentVariable("QSAN_SESSION_SETTINGS")
        : QStringLiteral("config.ini"), QSettings::IniFormat)
#elif defined(Q_OS_ANDROID)
    : QSettings(getAndroidConfigPath(), QSettings::IniFormat)
#elif defined(Q_OS_IOS)
    // Native CFPreferences sync during static initialization aborts on iOS.
    // A relative name would follow the process working directory, which is
    // not the app sandbox when this global is constructed.
    : QSettings(iosConfigFile(), QSettings::IniFormat)
#else
    : QSettings("QSanguosha.org", "QSanguosha")
#endif
{
}

QVariant Settings::value(const QString &key, const QVariant &defaultValue) const
{
    QString effectiveKey = key;
    if (!group().isEmpty())
        effectiveKey = group() + QLatin1Char('/') + key;
    const auto override = m_valueOverrides.constFind(effectiveKey);
    if (override != m_valueOverrides.cend())
        return override.value();
    return QSettings::value(key, defaultValue);
}

bool Settings::hasValueOverride(const QString &key) const
{
    const QString effectiveKey = group().isEmpty()
        ? key
        : group() + QLatin1Char('/') + key;
    return m_valueOverrides.contains(effectiveKey);
}

void Settings::setValueOverrides(const QVariantMap &overrides)
{
    m_valueOverrides = overrides;
}

QVariantMap Settings::valueOverrides() const
{
    return m_valueOverrides;
}

QString Settings::resolveUserName(const QString &stored, const QString &legacyStored)
{
    for (const QString &candidate : {stored, legacyStored}) {
        const QString name = candidate.trimmed();
        if (!name.isEmpty())
            return name;
    }
    // USERNAME only exists on Windows; a POSIX login has USER, and LOGNAME where even
    // that is missing.  Containers, systemd units and `env -i` can have neither.
    for (const char *variable : {"USERNAME", "USER", "LOGNAME"}) {
        const QString name = qEnvironmentVariable(variable).trimmed();
        if (!name.isEmpty())
            return name;
    }
    return QStringLiteral("Player");
}

#ifdef Q_OS_ANDROID
QString Settings::getAndroidConfigPath()
{
    // Fallback to standard Android path
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/config.ini";
}

void Settings::reinitializeConfigFile()
{
    // Check if we can now find the user's config.ini in the correct working directory
    QString userConfig = "config.ini";

    if (QFile::exists(userConfig)) {
        // Create a new QSettings object with the user's config
        QSettings userSettings(userConfig, QSettings::IniFormat);

        // Copy all values from the user settings to this object
        for (const QString &key : userSettings.allKeys())
            setValue(key, userSettings.value(key));

        // Force sync to ensure values are saved
        sync();
    }
}
#endif

bool Settings::concealOpeningHiddenGenerals() const
{
    return !NoHiddenGeneral && qgetenv("QSAN_NO_HIDDEN_GENERAL").isEmpty();
}

void Settings::init()
{
#ifdef Q_OS_ANDROID
    // First, try to reinitialize with the correct config file
    reinitializeConfigFile();
#endif
    lua_State *lua = Sanguosha->getLuaState();
    LuaLocker lua_locker;
#if !defined(QSAN_ENGINE_BUILD)
    if (!qApp->arguments().contains("-server")) {
        QString font_path = value("DefaultFontPath", "font/simli.ttf").toString();
        int font_id = QFontDatabase::addApplicationFont(font_path);
        if (font_id != -1) {
            QString font_family = QFontDatabase::applicationFontFamilies(font_id).first();
            BigFont.setFamily(font_family);
            SmallFont.setFamily(font_family);
            TinyFont.setFamily(font_family);
        } else
            // Without a font directory, automated/headless runs need a non-blocking warning to avoid hanging the client.
            qWarning("Font file %s could not be loaded; falling back to system font", qPrintable(font_path));

		BigFont.setPixelSize(GetConfigFromLuaState(lua, "big_font").toInt());
        SmallFont.setPixelSize(GetConfigFromLuaState(lua, "small_font").toInt());
        TinyFont.setPixelSize(GetConfigFromLuaState(lua, "tiny_font").toInt());

        SmallFont.setWeight(QFont::Bold);

        AppFont = value("AppFont", QApplication::font("QMainWindow")).value<QFont>();
        UIFont = value("UIFont", QApplication::font("QTextEdit")).value<QFont>();
        TextEditColor = QColor(value("TextEditColor", "white").toString());
    }
#endif

    CountDownSeconds = value("CountDownSeconds", 3).toInt();
    const QString savedModeId = value("GameMode", "02p").toString();
    GameMode = Sanguosha->getGameMode(savedModeId);
    if (!GameMode.isValid()) {
        qWarning("Saved game mode '%s' is unavailable; falling back to '02p'.",
                 qPrintable(savedModeId));
        GameMode = Sanguosha->getGameMode("02p");
        if (!hasValueOverride(QStringLiteral("GameMode")))
            setValue("GameMode", GameMode.mode_id);
    }

    QStringList selectablePackages;
    QStringList specialPackages;
    const QStringList specialPackageAdders =
        Sanguosha->getPackageMap().value(QStringLiteral("g_special_play"));
    foreach (const Package *package, Sanguosha->getPackages()) {
        const QString name = package->objectName();
        if (package->inherits("Scenario")
            || specialPackageAdders.contains(package->adderName())) {
            specialPackages << name;
        } else {
            selectablePackages << name;
        }
    }

    const bool hasBanPackagesOverride = hasValueOverride(QStringLiteral("BanPackages"));
    if (hasBanPackagesOverride) {
        // The dedicated server keeps BanPackages as its command-line/settings override contract.
        BanPackages = PackageSelectionPolicy::normalize(
            selectablePackages, value("BanPackages").toStringList());
        EnabledPackages = PackageSelectionPolicy::complement(
            selectablePackages, BanPackages);
    } else {
        const bool hasEnabledPackages = contains(QStringLiteral("EnabledPackages"));
        if (hasEnabledPackages) {
            EnabledPackages = PackageSelectionPolicy::migrateEnabledPackages(
                selectablePackages, value("EnabledPackages").toStringList(),
                value("EnabledPackagesMigrationVersion", 0).toInt());
        } else if (contains(QStringLiteral("BanPackages"))) {
            const QStringList legacyBanPackages = value("BanPackages").toStringList();
            EnabledPackages = PackageSelectionPolicy::complement(
                selectablePackages, legacyBanPackages);
        } else {
            EnabledPackages = PackageSelectionPolicy::normalize(
                selectablePackages, PackageSelectionPolicy::defaultEnabledPackages());
        }

        setValue("EnabledPackages", EnabledPackages);
        setValue("EnabledPackagesMigrationVersion", PackageSelectionPolicy::CurrentMigrationVersion);
        remove("BanPackages");
        BanPackages = PackageSelectionPolicy::complement(
            selectablePackages, EnabledPackages);
    }

    foreach (const QString &name, specialPackages) {
        if (!BanPackages.contains(name))
            BanPackages << name;
    }

    RandomSeat = value("RandomSeat", true).toBool();
    EnableCheat = value("EnableCheat", false).toBool();
    FreeChoose = EnableCheat && value("FreeChoose", false).toBool();
    ForbidSIMC = value("ForbidSIMC", false).toBool();
    DisableChat = value("DisableChat", false).toBool();
    FreeAssignSelf = EnableCheat && value("FreeAssignSelf", false).toBool();
    Enable2ndGeneral = value("Enable2ndGeneral", false).toBool();
    EnableHegemony = value("EnableHegemony", false).toBool();
    NoHiddenGeneral = value("NoHiddenGeneral", false).toBool();
    if (EnableHegemony) {
        // Hegemony always uses its own concealed two-general rules.
        Enable2ndGeneral = true;
    }
    EnableMeleeMode = value("EnableMeleeMode", false).toBool();
    MaxHpScheme = value("MaxHpScheme", 0).toInt();
    Scheme0Subtraction = value("Scheme0Subtraction", 3).toInt();
    PreventAwakenBelow3 = value("PreventAwakenBelow3", false).toBool();
    Address = value("Address", "").toString();
    EnableAI = value("EnableAI", true).toBool();
    OriginAIDelay = value("OriginAIDelay", 1000).toInt();
    AlterAIDelayAD = value("AlterAIDelayAD", false).toBool();
    AIDelayAD = value("AIDelayAD", 0).toInt();
    SurrenderAtDeath = value("SurrenderAtDeath", false).toBool();
    EnableLuckCard = value("EnableLuckCard", false).toBool();
    ServerPort = value("ServerPort", 9527u).toUInt();
    WebSocketPort = value("WebSocketPort", 9528u).toUInt();
    BindAddress = value("BindAddress", "any").toString().trimmed().toLower();
    DisableLua = value("DisableLua", false).toBool();
    AddGodGeneral = value("AddGodGeneral", true).toBool();
    GeneralVersionDedup = value("GeneralVersionDedup", false).toBool();

    // Every writer (ConnectionDialog, test-scenario startup) stores "UserName"; Linux
    // builds used to read "USERNAME", so a name chosen there was lost on restart.
    // Android has no desktop USER environment; older installations stored the
    // uppercase "USERNAME" key, which is read as the legacy fallback below.
#ifdef Q_OS_WIN32
    const QString legacyUserName;
#else
    const QString legacyUserName = value("USERNAME").toString();
#endif
    UserName = resolveUserName(value("UserName").toString(), legacyUserName);

    if (UserName == "Admin" || UserName == "Administrator")
        UserName = tr("Sanguosha-fans");
    ServerName = value("ServerName", tr("%1's server").arg(UserName)).toString();

    HostAddress = value("HostAddress", "127.0.0.1").toString();
    UserAvatar = value("UserAvatar", "shencaocao").toString();
    AutoPickGeneral = value("AutoPickGeneral", "").toString();
    AutoAddRobots = value("AutoAddRobots", false).toBool();
    HistoryIPs = value("HistoryIPs").toStringList();
    DetectorPort = value("DetectorPort", 9526u).toUInt();
    MaxCards = value("MaxCards", 15).toInt();

    EnableHotKey = value("EnableHotKey", true).toBool();
    NeverNullifyMyTrick = value("NeverNullifyMyTrick", true).toBool();
    EnableMinimizeDialog = value("EnableMinimizeDialog", false).toBool();
    EnableAutoTarget = value("EnableAutoTarget", true).toBool();
    EnableIntellectualSelection = value("EnableIntellectualSelection", true).toBool();
    EnableDoubleClick = value("EnableDoubleClick", false).toBool();
    EnableSuperDrag = value("EnableSuperDrag", false).toBool();
    EnableAutoBackgroundChange = value("EnableAutoBackgroundChange", true).toBool();
    NullificationCountDown = value("NullificationCountDown", 8).toInt();
    OperationTimeout = value("OperationTimeout", 15).toInt();
    OperationNoLimit = value("OperationNoLimit", false).toBool();
    EnableEffects = value("EnableEffects", true).toBool();
    EnablePointerEffect = value("EnablePointerEffect", true).toBool();
    EnableLastWord = value("EnableLastWord", true).toBool();
    EnableBgMusic = value("EnableBgMusic", true).toBool();
    EnableCardDescription = value("EnableCardDescription", true).toBool();
    // Volumes always pass through clampVolume(): older settings files may lack the key, or
    // it may have been hand-edited to a non-numeric value or one outside [0,1]. Every case
    // needs a stable default; the backend must never receive NaN or negatives.
    BGMVolume = clampVolume(value("BGMVolume"), 1.0f);
    EffectVolume = clampVolume(value("EffectVolume"), 1.0f);
    FrontBGMVolume = clampVolume(value("FrontBGMVolume"), 1.0f);
    MasterVolume = clampVolume(value("MasterVolume"), 1.0f);
    VoiceVolume = clampVolume(value("VoiceVolume"), 1.0f);
    AudioMuted = value("AudioMuted", false).toBool();
    EnableBackgroundVideo = value("EnableBackgroundVideo", true).toBool();

    BackgroundImage = value("BackgroundImage", "image/system/backdrop/new-version.jpg").toString();

    BubbleChatBoxKeepTime = value("BubbleChatboxKeepTime", 2000).toInt();
#ifdef Q_OS_ANDROID
    // Start with larger visible table controls; keep the player's saved scale.
    UIScale = qBound(1.0, value("UIScale", 1.25).toDouble(), 2.0);
#else
    UIScale = qBound(1.0, value("UIScale", 1.0).toDouble(), 2.0);
#endif

    VisualMode = value("VisualMode", "normal").toString();
    if (VisualMode != "normal" && VisualMode != "grayscale" && VisualMode != "highcontrast")
        VisualMode = "normal";

    ColorScheme = qBound(0, value("ColorScheme", 0).toInt(), 2);

    // Mirror of the persisted 10-foot key; activation is still
    // qsanBigPictureModeActive() (--big-picture and QSAN_BIG_PICTURE override).
    BigPictureEnabled = value("BigPicture/Enabled", false).toBool();


    //hulao_ban = GetConfigFromLuaState(lua, "hulao_ban").toStringList();
    //xmode_ban = GetConfigFromLuaState(lua, "xmode_ban").toStringList();

    if (value("Banlist/Roles").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/Roles"))) {
        setValue("Banlist/Roles", GetConfigFromLuaState(lua, "roles_ban").toStringList());
    }

    if (value("Banlist/1v1").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/1v1"))) {
        setValue("Banlist/1v1", GetConfigFromLuaState(lua, "kof_ban").toStringList());
    }

    if (value("Banlist/Doudizhu").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/Doudizhu"))) {
        setValue("Banlist/Doudizhu", GetConfigFromLuaState(lua, "doudizhu_ban").toStringList());
    }

    if (value("Banlist/Happy2v2").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/Happy2v2"))) {
        setValue("Banlist/Happy2v2", GetConfigFromLuaState(lua, "happy2v2_ban").toStringList());
    }

    if (value("Banlist/BossMode").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/BossMode"))) {
        setValue("Banlist/BossMode", GetConfigFromLuaState(lua, "bossmode_ban").toStringList());
    }

    if (value("Banlist/05_ol").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/05_ol"))) {
        setValue("Banlist/05_ol", GetConfigFromLuaState(lua, "god_ban").toStringList());
    }

    if (value("Banlist/06_ol").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/06_ol"))) {
        setValue("Banlist/06_ol", GetConfigFromLuaState(lua, "god_ban").toStringList());
    }

    if (value("Banlist/Hegemony").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/Hegemony"))) {
		QStringList hegemony_ban = GetConfigFromLuaState(lua, "hegemony_ban").toStringList();
		foreach (QString general, Sanguosha->getLimitedGeneralNames()) {
			if (!hegemony_ban.contains(general)&&Sanguosha->getGeneral(general)->getKingdom() == "god")
				hegemony_ban << general;
		}
		setValue("Banlist/Hegemony", hegemony_ban);
    }

    if (value("Banlist/Pairs").toStringList().isEmpty()
        && !hasValueOverride(QStringLiteral("Banlist/Pairs"))) {
        setValue("Banlist/Pairs", GetConfigFromLuaState(lua, "pairs_ban").toStringList());
    }

    BossGenerals = GetConfigFromLuaState(lua, "bossmode_default_boss").toStringList();
    BossLevel = BossGenerals.length();
    BossEndlessSkills = GetConfigFromLuaState(lua, "bossmode_endless_skills").toStringList();

    QVariantMap jiange_defense_kingdoms = GetConfigFromLuaState(lua, "jiange_defense_kingdoms").toMap();
    foreach(QString key, jiange_defense_kingdoms.keys())
        JianGeDefenseKingdoms[key] = jiange_defense_kingdoms[key].toString();
    QVariantMap jiange_defense_machine = GetConfigFromLuaState(lua, "jiange_defense_machine").toMap();
    foreach(QString key, jiange_defense_machine.keys())
        JianGeDefenseMachine[key] = jiange_defense_machine[key].toString().split("+");
    QVariantMap jiange_defense_soul = GetConfigFromLuaState(lua, "jiange_defense_soul").toMap();
    foreach(QString key, jiange_defense_soul.keys())
        JianGeDefenseSoul[key] = jiange_defense_soul[key].toString().split("+");

    QMap<QString, int> exp_skill_map;
    foreach (QString skill, GetConfigFromLuaState(lua, "bossmode_exp_skills").toStringList()) {
        const QStringList skill_parts = skill.split(":");
		exp_skill_map.insert(skill_parts.first(), skill_parts.last().toInt());
    }
    BossExpSkills = exp_skill_map;

    // Cache the configuration summary while Qt is healthy. Crash handling uses only
    // Win32 APIs and cannot safely access Engine or Config.
    stashGameConfigForCrash();
}

// Format the current Config state as UTF-8 for CrashHandler::setGameConfig().
// Include only fields confirmed by Settings::init(), such as enabled packages
// and game mode.
QByteArray buildGameConfigSummary()
{
    auto onOff = [](bool b) { return b ? "開" : "關"; };

    QStringList lines;
    lines << QString("伺服器: 名稱='%1'  綁定=%2:%3  局時=%4 秒  無懈=%5 秒")
        .arg(Config.ServerName)
        .arg(Config.BindAddress)
        .arg(Config.ServerPort)
        .arg(Config.CountDownSeconds)
        .arg(Config.NullificationCountDown);
    lines << QString("雙將: %1  國戰: %2")
        .arg(onOff(Config.Enable2ndGeneral),
             onOff(Config.EnableHegemony));
    lines << QString("座次/操作: 隨機座次=%1  自由選將=%2  自由分配=%3  作弊=%4")
        .arg(onOff(Config.RandomSeat),
             onOff(Config.FreeChoose),
             onOff(Config.FreeAssignSelf),
             onOff(Config.EnableCheat));
    lines << QString("規則: 禁 IP 多開=%1  禁聊=%2  防覺醒=%3  操作=%4")
        .arg(onOff(Config.ForbidSIMC),
             onOff(Config.DisableChat),
             onOff(Config.PreventAwakenBelow3),
             Config.OperationNoLimit ? "不限時" : QString("%1 秒").arg(Config.OperationTimeout));

    // Show packages disabled at runtime; persisted settings come from EnabledPackages.
    const QStringList &ban = Config.BanPackages;
    QStringList pkgs;
    foreach (const QString &name, ban) {
        QString cn = Sanguosha->translate(name);
        if (cn.isEmpty() || cn == name)
            cn = name;
        pkgs << cn;
    }
    lines << QString("禁止包(%1):").arg(pkgs.size());

    QString cur = "  ";
    foreach (const QString &p, pkgs) {
        if (cur.length() > 2 && cur.length() + p.length() + 2 > 80) {
            lines << cur;
            cur = "  ";
        }
        if (cur.length() > 2) cur += ", ";
        cur += p;
    }
    if (cur.length() > 2) lines << cur;

    return lines.join("\r\n").toUtf8();
}

void stashGameConfigForCrash()
{
    QByteArray ba = buildGameConfigSummary();
    CrashHandler::setGameConfig(ba.constData());
}
