#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTimer>
#include <functional>

class FirebaseIdTokenVerifier final : public QObject
{
public:
    using Completion = std::function<void(QString subject, QString errorCode)>;
    FirebaseIdTokenVerifier(const QString &project, QObject *parent);
    void verify(const QString &token, QObject *receiver, Completion done);

private:
    QString project;
    QNetworkAccessManager network;
    QNetworkReply *pending = nullptr;
    QJsonObject certificates;
    QTimer expiry;
    QTimer retryDelay;
};
