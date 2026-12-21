#include "runtime-paths.h"
#include "package-catalog.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#ifdef QSAN_APPLE_MEDIA
#include <QFile>
#include <QUuid>
#include <QTemporaryDir>
#include <memory>
#ifdef Q_OS_IOS
#include <CoreFoundation/CoreFoundation.h>
#endif
#endif

#ifdef Q_OS_ANDROID
#include "android_assets.h"
#endif

#ifndef QSAN_BIN_TO_DATA_RELATIVE
// Location of share/qsanguosha/ relative to bin/, computed by CMake from GNUInstallDirs.
// Deliberately a relative path instead of CMAKE_INSTALL_FULL_DATADIR: no absolute path may
// be burned into the binary; the install tree must keep working after being moved or
// unpacked anywhere.
#define QSAN_BIN_TO_DATA_RELATIVE "../share/qsanguosha"
#endif

namespace
{
using QSanRuntimePaths::AssetRootSource;

QSanRuntimePaths::Resolution g_resolution;
#ifdef QSAN_APPLE_MEDIA
QString g_mediaRoot;
std::unique_ptr<QTemporaryDir> g_legacyView;
#endif
QMutex g_packageDiagnosticMutex;
QSet<QString> g_packageDiagnostics;

// What qualifies a directory as the asset root: the engine bootstrap must be able to open
// these two files, otherwise it exits with exit(1) in its constructor. Using them as
// markers lets us fail before "wrong root chosen, then die quietly".
bool looksLikeAssetRoot(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QDir dir(path);
    return dir.exists()
        && QFileInfo::exists(dir.filePath(QStringLiteral("lua/config.lua")))
        && QFileInfo::exists(dir.filePath(QStringLiteral("lua/sanguosha.lua")));
}

QString cleanedAbsolutePath(const QString &path)
{
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// --asset-root <path> / --asset-root=<path>
QString commandLineOverride(const QStringList &arguments, const QString &name, bool *present)
{
    *present = false;
    const QString flag = QStringLiteral("--") + name;
    const QString flagEquals = flag + QLatin1Char('=');
    for (int i = 1; i < arguments.size(); ++i) {
        const QString &argument = arguments.at(i);
        if (argument.startsWith(flagEquals)) {
            *present = true;
            return argument.mid(flagEquals.size());
        }
        if (argument == flag) {
            *present = true;
            return i + 1 < arguments.size() ? arguments.at(i + 1) : QString();
        }
    }
    return QString();
}

void recordCandidate(const QString &source, const QString &path, const QString &verdict)
{
    g_resolution.candidates.append(
        QStringLiteral("%1=%2=%3").arg(source, path.isEmpty() ? QStringLiteral("<unset>") : path, verdict));
}

// An explicitly specified root (CLI/env) that fails validation is a hard error. Falling
// back silently would turn "I did pass --asset-root" into a bug that is nearly impossible
// to trace.
bool acceptExplicitRoot(const QString &raw, const QString &sourceLabel, AssetRootSource source,
                        bool *failed)
{
    *failed = false;
    if (raw.isEmpty())
        return false;
    const QString absolute = cleanedAbsolutePath(raw);
    if (!QDir(absolute).exists()) {
        // "Does not exist" and "exists but is not a directory" are two different typos (the
        // latter usually points at a file); being precise is what actually helps.
        const bool existsButNotADirectory = QFileInfo::exists(absolute);
        recordCandidate(sourceLabel, absolute,
                        existsButNotADirectory ? QStringLiteral("not-a-directory")
                                               : QStringLiteral("missing"));
        g_resolution.error = existsButNotADirectory
            ? QStringLiteral("%1 is not a directory: %2").arg(sourceLabel, absolute)
            : QStringLiteral("%1 points at a directory that does not exist: %2")
                  .arg(sourceLabel, absolute);
        *failed = true;
        return false;
    }
    if (!looksLikeAssetRoot(absolute)) {
        recordCandidate(sourceLabel, absolute, QStringLiteral("no-lua-config"));
        g_resolution.error =
            QStringLiteral("%1 is not a QSanguosha asset root (lua/config.lua and "
                           "lua/sanguosha.lua are missing): %2")
                .arg(sourceLabel, absolute);
        *failed = true;
        return false;
    }
    recordCandidate(sourceLabel, absolute, QStringLiteral("accepted"));
    g_resolution.assetRoot = absolute;
    g_resolution.assetRootSource = source;
    return true;
}

bool tryCandidate(const QString &path, const QString &sourceLabel, AssetRootSource source)
{
    if (path.isEmpty())
        return false;
    const QString absolute = cleanedAbsolutePath(path);
    if (!looksLikeAssetRoot(absolute)) {
        recordCandidate(sourceLabel, absolute,
                        QDir(absolute).exists() ? QStringLiteral("no-lua-config")
                                                : QStringLiteral("missing"));
        return false;
    }
    recordCandidate(sourceLabel, absolute, QStringLiteral("accepted"));
    g_resolution.assetRoot = absolute;
    g_resolution.assetRootSource = source;
    return true;
}

// An installed/packaged asset root must not be written to (AppImage is a read-only
// squashfs, /usr/share is usually not user-owned). The dev tree keeps the old behavior:
// record/AiData stay in the working directory, so the files developers are used to do not
// suddenly move away.
bool assetRootIsPackaged(AssetRootSource source)
{
    switch (source) {
    case AssetRootSource::CommandLine:
    case AssetRootSource::Environment:
    case AssetRootSource::InstalledPrefix:
    case AssetRootSource::PortableBundle:
    case AssetRootSource::AndroidApplicationData:
        return true;
    case AssetRootSource::WorkingDirectory:
    case AssetRootSource::ApplicationDir:
    case AssetRootSource::ApplicationParent:
    case AssetRootSource::None:
        break;
    }
    return false;
}

QString xdgUserDataRoot()
{
#ifdef QSAN_APPLE_MEDIA
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#elif defined(Q_OS_ANDROID)
    // Keep settings/logs and the editable Lua runtime separate, all under app-private storage.
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return appData.isEmpty() ? QString() : QDir(appData).filePath(QStringLiteral("userdata"));
#else
    // Deliberately not based on QCoreApplication's organizationName/applicationName: those
    // two may differ between the GUI and the dedicated server, yet both must write into
    // the same user data directory.
    const QString generic =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (generic.isEmpty())
        return QDir::homePath() + QStringLiteral("/.local/share/QSanguosha");
    return generic + QStringLiteral("/QSanguosha");
#endif
}
}

namespace QSanRuntimePaths
{
bool resolve(const QStringList &arguments, QString *error)
{
    if (g_resolution.resolved) {
        if (error != nullptr)
            *error = g_resolution.error;
        return g_resolution.error.isEmpty();
    }

    g_resolution.applicationDir = QCoreApplication::instance() != nullptr
        ? QCoreApplication::applicationDirPath()
        : QString();

    bool present = false;
    bool failed = false;
    const QString cliRoot = commandLineOverride(arguments, QStringLiteral("asset-root"), &present);
    if (present && cliRoot.isEmpty()) {
        g_resolution.error = QStringLiteral("--asset-root requires a directory argument");
    } else if (present) {
        acceptExplicitRoot(cliRoot, QStringLiteral("--asset-root"), AssetRootSource::CommandLine,
                           &failed);
    }

    if (g_resolution.error.isEmpty() && g_resolution.assetRoot.isEmpty()) {
        const QString envRoot = qEnvironmentVariable("QSAN_ASSET_ROOT");
        if (!envRoot.isEmpty())
            acceptExplicitRoot(envRoot, QStringLiteral("QSAN_ASSET_ROOT"),
                               AssetRootSource::Environment, &failed);
    }

#ifdef Q_OS_ANDROID
    if (g_resolution.error.isEmpty() && g_resolution.assetRoot.isEmpty()) {
        // QApplication exists; on each launch, add only missing bundled files and preserve user extensions.
        // If materialization fails, do not fall back to another ruleset or construct Engine with a partial runtime.
        const QString prepared = QCoreApplication::instance()
            ? QCoreApplication::instance()->property("androidRuntimeRoot").toString() : QString();
        const QString root = prepared.isEmpty() ? AndroidAssets::getWritableDataPath() : prepared;
        // The content store has already composed this immutable tree. Never patch
        // a live version in place: unchanged files may share hardlinked inodes.
        if (prepared.isEmpty() && !AndroidAssets::copyAssetsToWritableLocation(&g_resolution.error)) {
            recordCandidate(QStringLiteral("android-app-data"), root,
                            QStringLiteral("extraction-failed"));
        } else if (!tryCandidate(root, QStringLiteral("android-app-data"),
                                 AssetRootSource::AndroidApplicationData)) {
            g_resolution.error = QStringLiteral("The Android runtime is missing core Lua files: %1")
                                     .arg(root);
        }
    }
#endif

    if (g_resolution.error.isEmpty() && g_resolution.assetRoot.isEmpty()
        && !g_resolution.applicationDir.isEmpty()) {
        const QDir appDir(g_resolution.applicationDir);
        // Installed/portable layouts come first: a packaged binary must not use the assets
        // of some old source tree just because the user happened to launch it from inside
        // one.
#ifdef QSAN_APPLE_MEDIA
        // Contents/MacOS on macOS, flat .app on iOS.
        tryCandidate(appDir.filePath(QStringLiteral("../Resources")), QStringLiteral("apple-resources"),
                     AssetRootSource::PortableBundle)
            || tryCandidate(g_resolution.applicationDir, QStringLiteral("apple-bundle"),
                            AssetRootSource::PortableBundle)
            ||
#endif
        tryCandidate(appDir.filePath(QStringLiteral(QSAN_BIN_TO_DATA_RELATIVE)),
                     QStringLiteral("installed-prefix"), AssetRootSource::InstalledPrefix)
            || tryCandidate(appDir.filePath(QStringLiteral("share/qsanguosha")),
                            QStringLiteral("portable-bundle"), AssetRootSource::PortableBundle)
#if defined(Q_OS_MACOS)
            // The executable lives in Contents/MacOS; game data is copied into Contents/Resources.
            || tryCandidate(appDir.filePath(QStringLiteral("../Resources")),
                            QStringLiteral("macos-bundle-resources"),
                            AssetRootSource::ApplicationDir)
#endif
            || tryCandidate(QDir::currentPath(), QStringLiteral("working-directory"),
                            AssetRootSource::WorkingDirectory)
            // application-parent ranks above application-dir: a build output directory
            // (relwithdebinfo/) sometimes only has the lua/ copied over by deploy-server,
            // an incomplete tree; the real complete source tree is one level up. A true flat
            // deployment directory (exe next to lua/) has no lua/config.lua one level up,
            // so it falls through to application-dir as usual.
            || tryCandidate(appDir.filePath(QStringLiteral("..")),
                            QStringLiteral("application-parent"),
                            AssetRootSource::ApplicationParent)
            || tryCandidate(g_resolution.applicationDir, QStringLiteral("application-dir"),
                            AssetRootSource::ApplicationDir);
    }

    if (g_resolution.error.isEmpty() && g_resolution.assetRoot.isEmpty()) {
        g_resolution.error = QStringLiteral(
            "Unable to locate the QSanguosha data directory. Pass --asset-root <path> or set "
            "QSAN_ASSET_ROOT to a directory that contains lua/config.lua.");
    }

#ifdef Q_OS_IOS
    const QString userOverride; // Always use the app container on iOS.
#else
    const QString userOverride = qEnvironmentVariable("QSAN_USER_DATA_ROOT");
#endif
    if (!userOverride.isEmpty())
        g_resolution.userDataRoot = cleanedAbsolutePath(userOverride);
#ifndef QSAN_APPLE_MEDIA
    else if (assetRootIsPackaged(g_resolution.assetRootSource))
        g_resolution.userDataRoot = cleanedAbsolutePath(xdgUserDataRoot());
    else if (!g_resolution.assetRoot.isEmpty())
        g_resolution.userDataRoot = g_resolution.assetRoot;
#endif
    else
        g_resolution.userDataRoot = cleanedAbsolutePath(xdgUserDataRoot());

#ifdef QSAN_APPLE_MEDIA
    // Resolve Apple's /var alias before applying the store's no-symlink checks.
    if (!g_resolution.userDataRoot.isEmpty() && QDir().mkpath(g_resolution.userDataRoot))
        g_resolution.userDataRoot = QFileInfo(g_resolution.userDataRoot).canonicalFilePath();
#endif
    g_resolution.resolved = true;

    if (g_resolution.error.isEmpty()) {
        // Transitional bridge: the engine and skin bank still use relative paths like
        // "lua/..." and "image/...". Switch CWD once so they point at the resolved asset
        // root instead of the user's CWD.
        if (!QDir::setCurrent(g_resolution.assetRoot))
            g_resolution.error = QStringLiteral("Unable to enter the QSanguosha data directory: %1")
                                     .arg(g_resolution.assetRoot);
#ifdef QSAN_APPLE_MEDIA
        else
            refreshMediaRoot();
#endif
    }

    if (error != nullptr)
        *error = g_resolution.error;
    return g_resolution.error.isEmpty();
}

bool isResolved()
{
    return g_resolution.resolved;
}

const Resolution &resolution()
{
    return g_resolution;
}

QString applicationDir()
{
    return g_resolution.applicationDir;
}

QString assetRoot()
{
    return g_resolution.assetRoot;
}

QString userDataRoot()
{
    return g_resolution.userDataRoot;
}

#ifdef QSAN_APPLE_MEDIA
QString prepareMediaCache(const QString &userRoot, QString *error)
{
    const QString cache = QDir(userRoot).filePath(QStringLiteral("media-cache"));
    if (userRoot.isEmpty() || !QDir::isAbsolutePath(userRoot) || QFileInfo(cache).isSymLink()
        || !QDir().mkpath(cache) || QFileInfo(cache).canonicalFilePath() != cache) {
        if (error) *error = QCoreApplication::translate("RuntimePaths", "Cannot create the media cache.");
        return {};
    }
#ifdef Q_OS_IOS
    const QByteArray path = QFile::encodeName(cache);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr,
        reinterpret_cast<const UInt8 *>(path.constData()), path.size(), true);
    const bool excluded = url && CFURLSetResourcePropertyForKey(url,
        kCFURLIsExcludedFromBackupKey, kCFBooleanTrue, nullptr);
    if (url) CFRelease(url);
    if (!excluded) {
        if (error) *error = QCoreApplication::translate("RuntimePaths", "Cannot exclude media from iCloud backup.");
        return {};
    }
#endif
    return cache;
}

bool hasFullMedia(const QString &root)
{
    // Match the skin bank's card-back probe and also check a base UI sound.
    for (const auto &name : {QStringLiteral("image/system/card-back.png"),
                             QStringLiteral("audio/system/button-down.ogg")}) {
        const QFileInfo file(root.isEmpty() ? assetPath(name) : QDir(root).filePath(name));
        if (!file.isFile() || !file.isReadable() || file.size() <= 0) return false;
    }
    return true;
}

void refreshMediaRoot()
{
    if (g_legacyView) {
        QDir::setCurrent(assetRoot());
        g_legacyView.reset();
    }
    g_mediaRoot.clear();
    if (userDataRoot().isEmpty() || assetRoot().isEmpty()) return;
    const QString cache = userDataRoot() + "/media-cache";
    QFile pointer(cache + "/current");
    if (QFileInfo(cache).isSymLink() || QFileInfo(pointer).isSymLink()
        || !pointer.open(QIODevice::ReadOnly)) return;
    const QString id = QString::fromLatin1(pointer.read(37));
    if (QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id) return;
    const QString path = cache + '/' + id;
    if (QFileInfo(path).isSymLink() || !hasFullMedia(path)) return;
    g_mediaRoot = path;

    // Old HTML, QML and audio probes still open CWD-relative files. Give each
    // process a fresh view so links to a relocated bundle never persist across
    // updates. Explicit package and Lua resolution keeps the original assetRoot.
    auto view = std::make_unique<QTemporaryDir>();
    if (!view->isValid()) {
        qWarning() << "Cannot create legacy media view:" << view->errorString();
        return;
    }
    const QDir bundle(assetRoot());
    QMap<QString, QString> links;
    for (const QString &name : bundle.entryList(QDir::AllEntries | QDir::NoDotAndDotDot))
        links.insert(name, bundle.filePath(name));
    for (const QString &name : {QStringLiteral("image"), QStringLiteral("audio"), QStringLiteral("font")}) {
        const QString media = path + '/' + name;
        if (QFileInfo(media).isDir() && !QFileInfo(media).isSymLink()) links.insert(name, media);
    }
    for (auto it = links.cbegin(); it != links.cend(); ++it) {
        const QString &source = it.value();
        const QString &name = it.key();
        if (!QFile::link(source, view->filePath(name))) {
            qWarning() << "Cannot link legacy asset:" << name;
            return;
        }
    }
    if (QDir::setCurrent(view->path())) g_legacyView = std::move(view);
}
#endif

QString assetPath(const QString &relative)
{
    const QString root = assetRoot();
    if (relative.isEmpty())
        return root;
#ifdef QSAN_APPLE_MEDIA
    if (!g_mediaRoot.isEmpty() && (relative == "image" || relative == "audio" || relative == "font"
        || relative.startsWith("image/") || relative.startsWith("audio/")
        || relative.startsWith("font/")) && !relative.contains('\\') && !relative.contains(':')
        && !relative.contains(QChar::Null) && QDir::cleanPath(relative) == relative) {
        const QFileInfo file(g_mediaRoot + '/' + relative);
        if (file.exists() && file.canonicalFilePath().startsWith(g_mediaRoot + '/'))
            return file.absoluteFilePath();
    }
#endif
    if (relative.startsWith(QLatin1String("package://"))
        || relative.startsWith(QLatin1String("image/")) || relative.startsWith(QLatin1String("audio/"))) {
        QString error;
        const QString resolved = QSanPackages::resolve(root, relative, &error);
        if (!error.isEmpty()) {
            // Explicit package references never search another package on failure.
            QMutexLocker lock(&g_packageDiagnosticMutex);
            if (g_packageDiagnostics.size() < 128 && !g_packageDiagnostics.contains(error)) {
                g_packageDiagnostics.insert(error);
                qWarning().noquote() << "Package asset:" << error;
            }
        }
        return resolved;
    }
    if (root.isEmpty())
        return relative;
    return QDir(root).filePath(relative);
}

QString userDataPath(const QString &relative)
{
    QString root = userDataRoot();
    if (root.isEmpty())
        root = QDir::currentPath();
    if (relative.isEmpty()) {
        QDir().mkpath(root);
        return root;
    }
    const QString full = QDir(root).filePath(relative);
    const QString parent = QFileInfo(full).absolutePath();
    if (!parent.isEmpty())
        QDir().mkpath(parent);
    return full;
}

QString recordDir()
{
    const QString path = userDataPath(QStringLiteral("record"));
    QDir().mkpath(path);
    return path;
}

QString readablePath(const QString &relative)
{
    if (relative.isEmpty())
        return QString();
    const QString root = userDataRoot();
    if (!root.isEmpty()) {
        const QString candidate = QDir(root).filePath(relative);
        if (QFileInfo::exists(candidate))
            return candidate;
    }
    const QString bundled = assetPath(relative);
    if (QFileInfo::exists(bundled))
        return bundled;
    return root.isEmpty() ? bundled : QDir(root).filePath(relative);
}

QString customSceneDir()
{
    const QString path = userDataPath(QStringLiteral("etc/customScenes"));
    QDir().mkpath(path);
    return path;
}

bool isPackaged()
{
    return assetRootIsPackaged(g_resolution.assetRootSource);
}

QString sourceName(AssetRootSource source)
{
    switch (source) {
    case AssetRootSource::CommandLine:
        return QStringLiteral("command-line");
    case AssetRootSource::Environment:
        return QStringLiteral("environment");
    case AssetRootSource::InstalledPrefix:
        return QStringLiteral("installed-prefix");
    case AssetRootSource::PortableBundle:
        return QStringLiteral("portable-bundle");
    case AssetRootSource::WorkingDirectory:
        return QStringLiteral("working-directory");
    case AssetRootSource::ApplicationDir:
        return QStringLiteral("application-dir");
    case AssetRootSource::ApplicationParent:
        return QStringLiteral("application-parent");
    case AssetRootSource::AndroidApplicationData:
        return QStringLiteral("android-app-data");
    case AssetRootSource::None:
        break;
    }
    return QStringLiteral("none");
}

QVariantMap describe()
{
    QVariantMap map;
    map.insert(QStringLiteral("resolved"), g_resolution.resolved);
    map.insert(QStringLiteral("application_dir"), g_resolution.applicationDir);
    map.insert(QStringLiteral("asset_root"), g_resolution.assetRoot);
    map.insert(QStringLiteral("asset_root_source"), sourceName(g_resolution.assetRootSource));
    map.insert(QStringLiteral("user_data_root"), g_resolution.userDataRoot);
    map.insert(QStringLiteral("packaged"), assetRootIsPackaged(g_resolution.assetRootSource));
    map.insert(QStringLiteral("candidates"), g_resolution.candidates);
    {
        QMutexLocker lock(&g_packageDiagnosticMutex);
        map.insert(QStringLiteral("package_asset_errors"), QStringList(g_packageDiagnostics.values()));
    }
    if (!g_resolution.error.isEmpty())
        map.insert(QStringLiteral("error"), g_resolution.error);
    return map;
}

void resetForTesting()
{
#ifdef QSAN_APPLE_MEDIA
    if (g_legacyView && QDir::currentPath() == g_legacyView->path()) QDir::setCurrent(assetRoot());
    g_legacyView.reset();
    g_mediaRoot.clear();
#endif
    g_resolution = Resolution();
    QSanPackages::clearCatalog();
    QMutexLocker lock(&g_packageDiagnosticMutex);
    g_packageDiagnostics.clear();
}
}
