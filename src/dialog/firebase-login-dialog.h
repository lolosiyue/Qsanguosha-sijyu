#pragma once

#include "client-live-session.h"
#include <QDateTime>
#include <QDialog>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QUrlQuery>
#include <utility>

// Owned by the connection dialog. Credentials never enter QSettings.
class FirebaseLoginDialog final : public QDialog
{
public:
    explicit FirebaseLoginDialog(QWidget *parent) : QDialog(parent)
    {
        setWindowTitle(QStringLiteral("Firebase 登录"));
        auto *form = new QFormLayout(this);
        form->setContentsMargins(20, 18, 20, 18);
        form->setVerticalSpacing(12);
        auto *title = new QLabel(QStringLiteral("Firebase 登录"));
        auto font = title->font();
        font.setBold(true);
        font.setPixelSize(20);
        title->setFont(font);
        form->addRow(title);
        auto *identity = new QLabel(project() + " · " + domain());
        identity->setTextFormat(Qt::PlainText);
        identity->setWordWrap(true);
        form->addRow(identity);
        form->addRow(QStringLiteral("邮箱"), &email);
        form->addRow(QStringLiteral("密码"), &password);
        password.setEchoMode(QLineEdit::Password);
        form->addRow(&status);
        submit.setText(QStringLiteral("登录"));
        form->addRow(&submit);
        setMinimumWidth(350);
        submit.setDefault(true);
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { refresh(); });
        connect(&submit, &QPushButton::clicked, this, [this] {
            if (email.text().trimmed().isEmpty() || password.text().isEmpty()) {
                status.setText(QStringLiteral("请输入邮箱和密码。"));
                return;
            }
            submit.setEnabled(false);
            status.setText(QStringLiteral("正在登录…"));
            QJsonObject body{{"email", email.text().trimmed()}, {"password", password.text()},
                             {"returnSecureToken", true}};
            password.clear();
            post(false, QJsonDocument(body).toJson(QJsonDocument::Compact));
        });
        connect(this, &QDialog::rejected, this, [this] { logout(); });
    }

    static QString project() { return qEnvironmentVariable("QSAN_FIREBASE_PROJECT_ID").trimmed(); }
    static QString domain() { return qEnvironmentVariable("QSAN_FIREBASE_AUTH_DOMAIN").trimmed(); }
    static QString key() { return qEnvironmentVariable("QSAN_FIREBASE_API_KEY").trimmed(); }
    static bool enabled()
    {
        return qEnvironmentVariable("QSAN_FIREBASE_AUTH_ENABLED") == "true"
            && !key().isEmpty() && !project().isEmpty() && !domain().isEmpty();
    }

    bool signedIn() const { return !refreshToken.isEmpty(); }

    void logout()
    {
        timer.stop();
        if (reply) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
            reply = nullptr;
        }
        id.clear();
        refreshToken.clear();
        email.clear();
        password.clear();
        status.clear();
        submit.setEnabled(true);
        ++epoch;
        complete({});
    }

    ClientLiveSession::TokenProvider provider()
    {
        QPointer<FirebaseLoginDialog> self(this);
        const auto session = epoch;
        return [self, session](ClientLiveSession::TokenCallback done) {
            if (!self || session != self->epoch || !self->signedIn())
                return done({});
            if (QDateTime::currentMSecsSinceEpoch() < self->renewAt)
                return done(self->id);
            self->waiting.append(std::move(done));
            self->refresh();
        };
    }

private:
    void complete(QString token)
    {
        const auto callbacks = std::exchange(waiting, {});
        for (const auto &callback : callbacks)
            callback(token);
    }

    void refresh()
    {
        if (reply || !signedIn())
            return;
        post(true, "grant_type=refresh_token&refresh_token=" + QUrl::toPercentEncoding(refreshToken));
    }

    void post(bool renewing, const QByteArray &body)
    {
        QUrl url(renewing ? "https://securetoken.googleapis.com/v1/token"
                          : "https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword");
        QUrlQuery query;
        query.addQueryItem("key", key());
        url.setQuery(query);
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(12000);
        request.setHeader(QNetworkRequest::ContentTypeHeader, renewing
            ? "application/x-www-form-urlencoded" : "application/json");
        reply = network.post(request, body);
        connect(reply, &QNetworkReply::finished, this, [this, renewing] {
            auto *result = std::exchange(reply, nullptr);
            result->deleteLater();
            const auto data = QJsonDocument::fromJson(result->readAll()).object();
            const auto token = data.value(renewing ? "id_token" : "idToken").toString();
            const auto next = data.value(renewing ? "refresh_token" : "refreshToken").toString();
            const int seconds = data.value(renewing ? "expires_in" : "expiresIn").toVariant().toInt();
            if (result->error() != QNetworkReply::NoError
                || result->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200
                || token.isEmpty() || next.isEmpty() || seconds <= 0 || seconds > 86400) {
                if (renewing) {
                    renewAt = 0;
                    complete({});
                } else {
                    status.setText(QStringLiteral("登录失败，请检查邮箱、密码和网络。"));
                    submit.setEnabled(true);
                }
                return;
            }
            id = token;
            refreshToken = next;
            const int delay = seconds * 1000 - qMin(60000, seconds * 100);
            renewAt = QDateTime::currentMSecsSinceEpoch() + delay;
            timer.start(delay);
            if (!renewing) {
                email.clear();
                status.clear();
                submit.setEnabled(true);
                accept();
            } else {
                complete(id);
            }
        });
    }

    QLineEdit email, password;
    QLabel status;
    QPushButton submit;
    QNetworkAccessManager network;
    QNetworkReply *reply = nullptr;
    QTimer timer;
    QString id, refreshToken;
    qint64 renewAt = 0;
    quint64 epoch = 0;
    QList<ClientLiveSession::TokenCallback> waiting;
};
