#include "auto-update.h"
#include "update-build.h"
#include "runtime-paths.h"
#include "update-transfer.h"
#include "version.h"
#ifdef QSAN_UPDATE_TEST_FIXTURE
#include "fixture.h"
#endif
#include <QApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QStandardPaths>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#elif !defined(Q_OS_IOS)
#include <QProcess>
#include <QTemporaryDir>
#ifdef Q_OS_WIN
#include "auto-update-windows.h"
#else
#include "auto-update-linux.h"
#endif
#endif

namespace {
using namespace QSanUpdates;
const QString api = QStringLiteral("https://api.github.com/repos/lolosiyue/Qsanguosha-sijyu/");

class AutomaticUpdate final : public QObject {
public:
    AutomaticUpdate(QWidget *window, QString root, std::function<bool()> home)
        : QObject(window), dataRoot(root), atHome(std::move(home)), progress(window)
    {
        progress.setWindowTitle(QStringLiteral("游戏更新"));
        progress.setCancelButtonText(QStringLiteral("取消"));
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.setRange(0, 1000);
        connect(&progress, &QProgressDialog::canceled, this, [this] {
            transfer.cancel();
            deleteLater();
        });
        connect(&transfer, &UpdateTransfer::failed, this, [this](const QString &why) {
            qInfo() << "Update skipped:" << why;
            deleteLater();
        });
        connect(&transfer, &UpdateTransfer::progress, this, [this](qint64 bytes, qint64 total) {
            progress.setValue(int(bytes * 1000 / total));
            if (bytes == total) progress.setLabelText(QStringLiteral("正在校验 SHA-256…"));
        });
        connect(&transfer, &UpdateTransfer::catalogReady, this, &AutomaticUpdate::catalog);
        connect(&transfer, &UpdateTransfer::downloadReady, this, &AutomaticUpdate::install);
        QTimer::singleShot(0, this, [this] {
            transfer.catalog(QUrl(api + QStringLiteral("releases?per_page=100")));
        });
    }

private:
    void catalog(const QByteArray &bytes)
    {
        if (chosen.downloadable) {
            const auto comparison = QJsonDocument::fromJson(bytes).object();
            if (comparison.value(QStringLiteral("status")).toString() != QStringLiteral("ahead")
                || comparison.value(QStringLiteral("ahead_by")).toInt() <= 0 || !atHome())
                return deleteLater();
            progress.setLabelText(QStringLiteral("正在下载 %1…").arg(chosen.name));
            progress.setValue(0);
            progress.show();
            transfer.download(chosen, dataRoot);
            return;
        }
        const auto list = releases(bytes, QString::fromLatin1(QSanVersion::Number), platform(), false);
        if (!list.valid()) return deleteLater();
        for (const Entry &entry : list.entries) {
            if (!entry.downloadable || entry.url.hasQuery()
                || entry.url.path(QUrl::FullyEncoded) != QStringLiteral("/lolosiyue/Qsanguosha-sijyu/releases/download/")
                    + entry.version + '/' + entry.name) continue;
#ifdef Q_OS_WIN
            if (!entry.name.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) continue;
            if (QFileInfo(QCoreApplication::applicationFilePath()).fileName().compare(
                    QStringLiteral("QSanguosha.exe"), Qt::CaseInsensitive)) return deleteLater();
            target = QCoreApplication::applicationDirPath();
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
            const QDir bin(QCoreApplication::applicationDirPath());
            const QString image = qEnvironmentVariable("APPIMAGE");
            if (!image.isEmpty()) {
                if (!entry.name.endsWith(QStringLiteral(".AppImage"), Qt::CaseInsensitive)) continue;
                const QFileInfo file(image);
                if (!file.isAbsolute() || !file.isExecutable() || !file.isFile() || file.isSymLink()
                    || QFileInfo(qEnvironmentVariable("APPDIR") + QStringLiteral("/usr/bin/QSanguosha")).canonicalFilePath()
                        != QCoreApplication::applicationFilePath()) return deleteLater();
                target = file.canonicalFilePath();
            } else {
                if (!entry.name.endsWith(QStringLiteral(".tar.zst"), Qt::CaseInsensitive)) continue;
                target = QFileInfo(bin.absolutePath()).absolutePath();
                if (bin.dirName() != QStringLiteral("bin")
                    || !QFileInfo(target + QStringLiteral("/QSanguosha")).isExecutable()
                    || !QFileInfo::exists(target + QStringLiteral("/share/qsanguosha/lua/config.lua")))
                    return deleteLater();
            }
#elif defined(Q_OS_ANDROID)
            dataRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
#else
            continue;
#endif
            chosen = entry;
            transfer.catalog(QUrl(api + QStringLiteral("compare/") + QString::fromLatin1(QSAN_UPDATE_COMMIT)
                                  + QStringLiteral("...") + entry.version + QStringLiteral("?per_page=1")));
            return;
        }
        deleteLater();
    }

    void install(const QString &file)
    {
        if (progress.wasCanceled() || !atHome()) return deleteLater();
#ifdef Q_OS_ANDROID
        const auto context = QNativeInterface::QAndroidApplication::context();
        QJniObject::callStaticMethod<void>("org/qsanguosha/game/UpdateInstaller", "install",
            "(Landroid/content/Context;Ljava/lang/String;)V", context.object(),
            QJniObject::fromString(file).object<jstring>());
        deleteLater();
#elif defined(Q_OS_IOS)
        // iOS has no QProcess, and catalog() never selects a desktop payload.
        Q_UNUSED(file);
        deleteLater();
#else
        // The helper stages the verified payload before asking the GUI to exit.
        // Keep all names out of the interpreter's program text.
        QDir parent = QFileInfo(target).absoluteDir();
        if (QDir(target).isRoot() || target == QDir::homePath()
            || target == QStringLiteral("/usr") || target == QStringLiteral("/usr/local"))
            return deleteLater();
        QTemporaryDir work(parent.filePath(QStringLiteral(".qsan-update-XXXXXX")));
        if (!work.isValid()) return deleteLater();
        const QString path = work.path();
        QProcess helper;
        helper.setWorkingDirectory(path);
        auto env = QProcessEnvironment::systemEnvironment();
        const auto args = QCoreApplication::arguments();
        if (args.contains(QStringLiteral("--mute"))) env.insert(QStringLiteral("QSAN_MUTE"), QStringLiteral("1"));
        if (!args.filter(QRegularExpression(QStringLiteral("^--asset-root(?:=|$)"))).isEmpty())
            env.insert(QStringLiteral("QSAN_ASSET_ROOT"), QSanRuntimePaths::assetRoot());
        env.insert(QStringLiteral("QSAN_PARENT"), QString::number(QCoreApplication::applicationPid()));
        env.insert(QStringLiteral("QSAN_TARGET"), QDir::toNativeSeparators(target));
        env.insert(QStringLiteral("QSAN_PAYLOAD"), QDir::toNativeSeparators(file));
        env.insert(QStringLiteral("QSAN_DIGEST"), chosen.sha256);
        helper.setProcessEnvironment(env);
#ifdef Q_OS_WIN
        helper.setProgram(qEnvironmentVariable("SystemRoot") + QStringLiteral("/System32/WindowsPowerShell/v1.0/powershell.exe"));
        const QString script = QString::fromLatin1(windowsHelper);
        const QByteArray code(reinterpret_cast<const char *>(script.utf16()), script.size() * 2);
        helper.setArguments({QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                             QStringLiteral("-EncodedCommand"), QString::fromLatin1(code.toBase64())});
#else
        helper.setProgram(QStringLiteral("/usr/bin/python3"));
        helper.setArguments({QStringLiteral("-I"), QStringLiteral("-c"), QString::fromLatin1(linuxHelper)});
#endif
        if (!helper.startDetached()) return deleteLater();
        work.setAutoRemove(false);
        progress.setLabelText(QStringLiteral("正在准备更新，完成后将自动重启…"));
        progress.setRange(0, 0);
        auto *poll = new QTimer(this);
        connect(poll, &QTimer::timeout, this, [this, path, poll] {
            if (QFile::exists(path + QStringLiteral("/failed"))) return deleteLater();
            if (!QFile::exists(path + QStringLiteral("/ready"))) return;
            poll->stop();
            if (!atHome() || progress.wasCanceled()) return deleteLater();
            QFile go(path + QStringLiteral("/go"));
            if (!go.open(QIODevice::NewOnly | QIODevice::WriteOnly)) return deleteLater();
            go.close();
            progress.hide();
            QApplication::quit();
        });
        poll->start(200);
        QTimer::singleShot(600000, this, &QObject::deleteLater);
#endif
    }

    QString dataRoot, target;
    std::function<bool()> atHome;
    QProgressDialog progress;
#ifdef QSAN_UPDATE_TEST_FIXTURE
    FixtureNetwork network;
    UpdateTransfer transfer{nullptr, &network};
#else
    UpdateTransfer transfer;
#endif
    Entry chosen;
};
}

void QSanUpdates::startAutomaticUpdate(QWidget *window, const QString &dataRoot, std::function<bool()> atHome)
{
#ifdef QSAN_UPDATE_TEST_FIXTURE
    recordBoot(window);
#endif
    if (qEnvironmentVariableIsSet("QSAN_UPDATE_RESTART")) {
        const QDir work(qEnvironmentVariable("QSAN_UPDATE_RESTART"));
        qunsetenv("QSAN_UPDATE_RESTART");
        if (work.isAbsolute() && work.dirName().startsWith(QStringLiteral(".qsan-update-"))) {
            QTimer::singleShot(0, window, [work] {
                QFile started(work.filePath(QStringLiteral("started")));
                if (!started.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                    qInfo() << "Could not signal update startup";
            });
        }
        return;
    }
    if (!QSAN_UPDATE_CLEAN_BUILD || !QRegularExpression(QStringLiteral("^[0-9a-f]{40}$"))
            .match(QString::fromLatin1(QSAN_UPDATE_COMMIT)).hasMatch()) return;
    new AutomaticUpdate(window, dataRoot, std::move(atHome));
}
