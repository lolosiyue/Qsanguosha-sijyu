#include "android-content-dialog.h"
#include "android-content-store.h"
#include "runtime-paths.h"
#include "update-transfer.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QLineEdit>
#include <QStandardPaths>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest>

using namespace QSanRuntimePaths;

class Reply final : public QNetworkReply {
    QByteArray bytes;
public:
    Reply(const QNetworkRequest &request, QByteArray body, QObject *parent)
        : QNetworkReply(parent), bytes(body) {
        setRequest(request);
        setUrl(request.url());
        const bool resume = request.hasRawHeader("Range");
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, resume ? 206 : 200);
        if (resume) {
            setRawHeader("Content-Range", "bytes 3-5/6");
            bytes.remove(0, 3);
        }
        open(ReadOnly);
        QTimer::singleShot(0, this, [this] {
            emit readyRead();
            setFinished(true);
            emit finished();
        });
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return bytes.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *out, qint64 size) override {
        const auto n = qMin<qint64>(bytes.size(), size);
        if (!n) return -1;
        memcpy(out, bytes.constData(), n);
        bytes.remove(0, n);
        return n;
    }
};

class Network final : public QNetworkAccessManager {
public:
    QByteArray range;
    QByteArray body, manifest;
    QNetworkReply *createRequest(Operation, const QNetworkRequest &req, QIODevice *) override {
        range = req.rawHeader("Range");
        return new Reply(req, req.url().path() == "/catalog" ? manifest : body, this);
    }
};

class MediaTest : public QObject {
    Q_OBJECT
    QTemporaryDir tmp;
    const QString fixtures = QDir::currentPath();
    QString bundle = tmp.filePath("bundle");
    QString profile = tmp.filePath("profile");
    const QString card = "image/system/card-back.png";
    bool install(const QString &path, bool cancelled = false) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) qFatal("Missing fixture");
        std::atomic_bool cancel{cancelled};
        QString error;
        const bool ok = AndroidContentStore::installMedia(profile, file, &cancel, {}, &error);
        if (!ok) qInfo() << error;
        refreshMediaRoot();
        return ok;
    }
private slots:
    void initTestCase() {
        QVERIFY(tmp.isValid());
        for (const QString &name : QStringList{"lua/config.lua", "lua/sanguosha.lua", card, "image/fallback.png"}) {
            QFile file(bundle + '/' + name);
            QVERIFY(QDir().mkpath(QFileInfo(file).path()));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("bundle"), 6);
        }
        QVERIFY(QDir().mkpath(profile));
        // QTemporaryDir reports /var, while Apple media stores the canonical /private/var path.
        bundle = QFileInfo(bundle).canonicalFilePath();
        profile = QFileInfo(profile).canonicalFilePath();
        QStandardPaths::setTestModeEnabled(true);
        qunsetenv("QSAN_USER_DATA_ROOT");
        QVERIFY(resolve({"app", "--asset-root", bundle}));
        QCOMPARE(userDataRoot(), QFileInfo(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).canonicalFilePath());
        resetForTesting();
        qputenv("QSAN_USER_DATA_ROOT", profile.toUtf8());
        QVERIFY(resolve({"app", "--asset-root", bundle}));
        QCOMPARE(userDataRoot(), profile);
        QCOMPARE(assetPath(card), bundle + '/' + card);
    }
    void textFallback() {
        QTimer::singleShot(0, [] {
            auto *page = QApplication::activeModalWidget();
            if (!page) qFatal("startup page missing");
            for (auto button : page->findChildren<QPushButton *>())
                if (button->text().contains("text cards")) { button->click(); return; }
            qFatal("text option missing");
        });
        QCOMPARE(AndroidContentDialog::prepareMedia(), AndroidContentDialog::Choice::Text);
    }
    void oneClickDownload() {
        QFile zip(fixtures + "/valid.zip");
        QVERIFY(zip.open(QIODevice::ReadOnly));
        Network network;
        network.body = zip.readAll();
        const auto digest = QCryptographicHash::hash(network.body, QCryptographicHash::Sha256).toHex();
        network.manifest = QJsonDocument(QJsonObject{
            {"schema_version", 1}, {"role", "media"}, {"size", network.body.size()},
            {"url", "https://example.invalid/media.zip"}, {"sha256", QString::fromLatin1(digest)}
        }).toJson();
        QTimer::singleShot(0, [] {
            auto *page = QApplication::activeModalWidget();
            if (!page) qFatal("startup page missing");
            page->findChild<QLineEdit *>()->setText("https://example.invalid/catalog");
            for (auto button : page->findChildren<QPushButton *>())
                if (button->text().contains("R2")) { button->click(); return; }
            qFatal("download option missing");
        });
        QCOMPARE(AndroidContentDialog::prepareMedia(&network), AndroidContentDialog::Choice::Ready);
        QVERIFY(hasFullMedia());
        QVERIFY(!QFileInfo::exists(profile + "/media-cache/update-downloads/" + digest + "/package.zip"));
    }
    void media() {
        QVERIFY(install(fixtures + "/valid.zip"));
        const QString active = assetPath(card);
        QVERIFY(active.startsWith(profile + "/media-cache/"));
        QCOMPARE(QFileInfo(card).canonicalFilePath(), active);
        QCOMPARE(QFileInfo("lua/config.lua").canonicalFilePath(), bundle + "/lua/config.lua");
        QVERIFY(assetPath("font").startsWith(profile));
        QVERIFY(assetPath("audio/system/button-down.ogg").startsWith(profile));
        QVERIFY(assetPath("font/test.ttf").startsWith(profile));
        QCOMPARE(assetPath("lua/config.lua"), bundle + "/lua/config.lua");
        QCOMPARE(assetPath("image/fallback.png"), bundle + "/image/fallback.png");
        QVERIFY(assetPath("image/../lua/config.lua").isEmpty());
        QCOMPARE(AndroidContentDialog::prepareMedia(), AndroidContentDialog::Choice::Ready);
        for (const auto name : {"escape", "lua", "corrupt", "duplicate"}) {
            QVERIFY(!install(fixtures + '/' + name + ".zip"));
            QCOMPARE(assetPath(card), active);
        }
        QVERIFY(!install(fixtures + "/valid.zip", true));
        resetForTesting();
        QVERIFY(resolve({"app", "--asset-root", bundle}));
        QCOMPARE(assetPath(card), active);
        const QString full = qEnvironmentVariable("QSAN_TEST_FULL_ZIP");
        if (!full.isEmpty()) {
            QVERIFY(install(full));
            QVERIFY(QFileInfo(assetPath(card)).size() > 100);
            QVERIFY(!QFileInfo::exists(active));
        }
    }
    void transfer() {
        Network network;
        UpdateTransfer transfer(nullptr, &network);
        QSignalSpy failed(&transfer, &UpdateTransfer::failed);
        QSignalSpy ready(&transfer, &UpdateTransfer::downloadReady);
        QSignalSpy catalog(&transfer, &UpdateTransfer::catalogReady);
        const auto sha = QCryptographicHash::hash("abcdef", QCryptographicHash::Sha256).toHex();
        QJsonObject descriptor{{"schema_version", 1}, {"role", "media"}, {"size", 6},
                               {"url", "https://example.invalid/media.zip"}, {"sha256", QString::fromLatin1(sha)}};
        const QString root = profile + "/media-cache";
        const QString folder = root + "/update-downloads/" + sha;
        QVERIFY(QDir().mkpath(folder));
        QFile part(folder + "/package.zip.part");
        QVERIFY(part.open(QIODevice::WriteOnly));
        QCOMPARE(part.write("abc"), 3);
        part.close();
        transfer.catalog(QUrl("http://example.invalid/manifest"));
        QCOMPARE(failed.count(), 1);
        network.body = QJsonDocument(descriptor).toJson();
        transfer.catalog(QUrl("https://example.invalid/manifest"));
        QVERIFY(catalog.wait());
        network.body = "abcdef";
        transfer.downloadMedia(catalog.first().first().toByteArray(), root);
        QVERIFY(ready.wait());
        QCOMPARE(network.range, "bytes=3-");
        QFile result(ready.first().first().toString());
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), "abcdef");
        QVERIFY(result.remove());
        network.body = "broken";
        transfer.downloadMedia(QJsonDocument(descriptor).toJson(), root);
        QVERIFY(failed.wait());
        QCOMPARE(failed.count(), 2);
        QVERIFY(!part.exists() && !result.exists());
        descriptor["size"] = 4LL * 1024 * 1024 * 1024;
        transfer.downloadMedia(QJsonDocument(descriptor).toJson(), root);
        QCOMPARE(failed.count(), 3);
        descriptor["size"] = 6;
        descriptor["url"] = "http://example.invalid/media.zip";
        transfer.downloadMedia(QJsonDocument(descriptor).toJson(), root);
        QCOMPARE(failed.count(), 4);
    }
    void cleanupTestCase() { resetForTesting(); QDir::setCurrent(fixtures); }
};
QTEST_MAIN(MediaTest)
#include "media.moc"
