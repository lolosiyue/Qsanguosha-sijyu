#pragma once
#include <QNetworkReply>
#include <QFile>
#include <QTimer>
#include <QApplication>
#include <QWidget>
#include <QProgressDialog>

// Only linked into the isolated test executable. No sockets or URL overrides.
class FixtureReply : public QNetworkReply {
    QByteArray data;
    qint64 pos = 0;
public:
    FixtureReply(const QNetworkRequest &req, QObject *owner) : QNetworkReply(owner) {
        setUrl(req.url());
        setRequest(req);
        const QString path = req.url().path();
        QString name = path.endsWith("/releases") ? "catalog" : path.contains("/compare/") ? "compare" : "asset";
        QFile file(qEnvironmentVariable("FIXTURE") + "/" + name);
        if (!file.open(QIODevice::ReadOnly)) qFatal("fixture missing");
        data = file.readAll();
        qInfo() << "GET" << req.url() << data.size();
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, data == "429" ? 429 : 200);
        open(ReadOnly);
        if (name == "asset" && qEnvironmentVariable("FIXTURE").endsWith("/cancel")) {
            QTimer::singleShot(10, this, [] {
                for (auto *widget : QApplication::topLevelWidgets())
                    if (auto *dialog = qobject_cast<QProgressDialog *>(widget))
                        if (dialog->isVisible()) dialog->close();
            });
        }
        QTimer::singleShot(50, this, [this] {
            emit readyRead();
            setFinished(true);
            emit finished();
        });
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return data.size() - pos + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *buf, qint64 n) override {
        n = qMin(n, data.size() - pos);
        if (!n) return -1;
        memcpy(buf, data.constData() + pos, n);
        pos += n;
        return n;
    }
};
class FixtureNetwork : public QNetworkAccessManager {
    QNetworkReply *createRequest(Operation, const QNetworkRequest &req, QIODevice *) override {
        return new FixtureReply(req, this);
    }
};
inline void recordBoot(QWidget *window) {
    QFile file(qEnvironmentVariable("FIXTURE") + "/boots");
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) qFatal("missing boot log");
    file.write(QByteArray::number(QCoreApplication::applicationPid()) + " "
               + window->windowTitle().toUtf8() + "\n");
    QTimer::singleShot(30000, qApp, &QApplication::quit);
}
