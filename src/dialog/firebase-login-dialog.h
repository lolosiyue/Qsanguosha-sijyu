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
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QNetworkProxy>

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
        form->addRow(&destination);
        if (enabled()) {
            auto *identity = new QLabel(project() + " · " + domain());
            identity->setTextFormat(Qt::PlainText);
            identity->setWordWrap(true);
            form->addRow(identity);
            form->addRow(QStringLiteral("邮箱"), &email);
            form->addRow(QStringLiteral("密码"), &password);
            password.setEchoMode(QLineEdit::Password);
            submit.setText(QStringLiteral("登录"));
            form->addRow(&submit);
            google.setText(QStringLiteral("使用 Google 登录"));
            google.setEnabled(!googleClient().isEmpty());
            if (googleClient().isEmpty())
                google.setToolTip(QStringLiteral("未配置 Google 客户端 ID"));
            form->addRow(&google);
            connect(&google, &QPushButton::clicked, this, [this] { startGoogle(); });
        }
        manual.setEchoMode(QLineEdit::Password);
        manual.setMaxLength(16384);
        form->addRow(QStringLiteral("Firebase ID token"), &manual);
        auto *paste = new QPushButton(QStringLiteral("使用手动凭证"));
        form->addRow(paste);
        form->addRow(&status);
        connect(paste, &QPushButton::clicked, this, [this] {
            const auto token = manual.text().trimmed();
            if (token.isEmpty()) {
                status.setText(QStringLiteral("请粘贴 ID token。"));
                return;
            }
            password.clear();
            accept();
        });
        setMinimumWidth(350);
        if (enabled())
            submit.setDefault(true);
        else
            paste->setDefault(true);
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] { googleFailed(); });
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { refresh(); });
        connect(&submit, &QPushButton::clicked, this, [this] {
            if (email.text().trimmed().isEmpty() || password.text().isEmpty()) {
                status.setText(QStringLiteral("请输入邮箱和密码。"));
                return;
            }
            setBusy(true);
            status.setText(QStringLiteral("正在登录…"));
            QJsonObject body{{"email", email.text().trimmed()}, {"password", password.text()},
                             {"returnSecureToken", true}};
            password.clear();
            post(Request::Password, QJsonDocument(body).toJson(QJsonDocument::Compact));
        });
        connect(this, &QDialog::finished, this, [this](int result) {
            auto done = std::exchange(onLogin, {});
            if (result != Accepted)
                logout();
            const auto token = manual.text().trimmed();
            manual.clear();
            if (!done) return;
            if (signedIn())
                done(provider());
            else if (!token.isEmpty()) {
                logout();
                done([token](ClientLiveSession::TokenCallback send) { send(token); });
            } else
                done({});
        });
    }

    ClientLiveSession::LoginPrompt prompt()
    {
        QPointer<FirebaseLoginDialog> self(this);
        return [self](const QString &endpoint, std::function<void(ClientLiveSession::TokenProvider)> done) {
            if (!self || self->onLogin)
                return done({});
            if (self->signedIn() && self->server == endpoint)
                return done(self->provider());
            self->logout();
            self->server = endpoint;
            self->destination.setText(QStringLiteral("登录凭证将发送至 ") + endpoint);
            self->onLogin = std::move(done);
            self->open();
        };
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
        stopGoogle();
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
        manual.clear();
        status.clear();
        setBusy(false);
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
    static QString googleClient() { return qEnvironmentVariable("QSAN_FIREBASE_GOOGLE_CLIENT_ID").trimmed(); }

    void setBusy(bool busy)
    {
        submit.setEnabled(!busy);
        google.setEnabled(!busy && !googleClient().isEmpty());
    }

    static QByteArray randomString()
    {
        QByteArray bytes(32, Qt::Uninitialized);
        for (auto &byte : bytes)
            byte = static_cast<char>(QRandomGenerator::system()->generate());
        return bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    }

    void stopGoogle()
    {
        deadline.stop();
        delete listener;
        listener = nullptr;
        state.clear();
        verifier.clear();
    }

    void googleFailed()
    {
        stopGoogle();
        setBusy(false);
        status.setText(QStringLiteral("Google 登录失败或已超时，请重试。"));
    }

    void startGoogle()
    {
        password.clear();
        setBusy(true);
        listener = new QTcpServer(this);
        listener->setProxy(QNetworkProxy::NoProxy);
        if (!listener->listen(QHostAddress::LocalHost, 0))
            return googleFailed();
        state = randomString();
        verifier = randomString();
        redirect = QStringLiteral("http://127.0.0.1:%1/").arg(listener->serverPort());
        const auto challenge = QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        QUrl url("https://accounts.google.com/o/oauth2/v2/auth");
        url.setQuery(QUrlQuery({{"client_id", googleClient()}, {"redirect_uri", redirect},
            {"scope", "openid email profile"}, {"response_type", "code"}, {"state", state},
            {"code_challenge", challenge}, {"code_challenge_method", "S256"}}));
        connect(listener, &QTcpServer::newConnection, listener, [this] {
            while (listener->hasPendingConnections()) {
                auto *socket = listener->nextPendingConnection();
                socket->setReadBufferSize(16384);
                QTimer::singleShot(5000, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, listener, [this, socket] {
                    if (socket->peek(16384).contains("\r\n\r\n"))
                        handleCallback(socket);
                });
            }
        });
        deadline.start(120000);
        status.setText(QStringLiteral("请在浏览器完成登录。关闭此窗口可取消。"));
        if (!QDesktopServices::openUrl(url))
            googleFailed();
    }

    void handleCallback(QTcpSocket *socket)
    {
        const auto request = socket->readAll().split('\n');
        const auto line = request.first().split(' ');
        const auto url = QUrl::fromEncoded(line.value(1), QUrl::StrictMode);
        const QUrlQuery query(url);
        const auto code = query.queryItemValue("code", QUrl::FullyDecoded);
        bool host = false;
        for (const auto &header : request)
            if (header.toLower().startsWith("host:"))
                host = header.mid(5).trimmed() == QUrl(redirect).authority().toLatin1();
        const bool valid = host && line.value(0) == "GET" && line.value(1).startsWith("/?")
            && url.isValid() && !state.isEmpty() && query.allQueryItemValues("state") == QStringList{state};
        const bool success = valid && !query.hasQueryItem("error") && !code.isEmpty()
            && query.allQueryItemValues("code").size() == 1;
        socket->disconnect(listener);
        socket->setParent(this);
        socket->write(success ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n");
        socket->write("Content-Type: text/plain\r\nCache-Control: no-store\r\n"
                      "Referrer-Policy: no-referrer\r\nConnection: close\r\n\r\nReturn to the game.");
        socket->disconnectFromHost();
        if (!valid)
            return;
        if (!success)
            return googleFailed();
        QByteArray body = "grant_type=authorization_code&client_id=" + QUrl::toPercentEncoding(googleClient())
            + "&code=" + QUrl::toPercentEncoding(code) + "&code_verifier=" + verifier
            + "&redirect_uri=" + QUrl::toPercentEncoding(redirect);
        const auto secret = qEnvironmentVariable("QSAN_FIREBASE_GOOGLE_CLIENT_SECRET");
        if (!secret.isEmpty())
            body += "&client_secret=" + QUrl::toPercentEncoding(secret);
        stopGoogle();
        post(Request::Google, body);
    }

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
        post(Request::Refresh, "grant_type=refresh_token&refresh_token=" + QUrl::toPercentEncoding(refreshToken));
    }

    enum class Request { Password, Google, Idp, Refresh };

    void post(Request kind, const QByteArray &body)
    {
        const bool renewing = kind == Request::Refresh;
        const bool googleExchange = kind == Request::Google;
        QUrl url;
        switch (kind) {
        case Request::Google: url = QUrl("https://oauth2.googleapis.com/token"); break;
        case Request::Idp: url = QUrl("https://identitytoolkit.googleapis.com/v1/accounts:signInWithIdp"); break;
        case Request::Password: url = QUrl("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword"); break;
        case Request::Refresh: url = QUrl("https://securetoken.googleapis.com/v1/token"); break;
        }
        QUrlQuery query;
        query.addQueryItem("key", key());
        if (!googleExchange) url.setQuery(query);
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(12000);
        request.setHeader(QNetworkRequest::ContentTypeHeader, renewing || googleExchange
            ? "application/x-www-form-urlencoded" : "application/json");
        reply = network.post(request, body);
        connect(reply, &QNetworkReply::finished, this, [this, renewing, googleExchange] {
            auto *result = std::exchange(reply, nullptr);
            result->deleteLater();
            const auto data = QJsonDocument::fromJson(result->readAll()).object();
            if (googleExchange) {
                const auto googleId = data.value("id_token").toString();
                if (result->error() != QNetworkReply::NoError || googleId.isEmpty()
                    || result->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
                    return googleFailed();
                QJsonObject body{{"requestUri", "http://localhost"},
                    {"postBody", "providerId=google.com&id_token=" + QString::fromLatin1(QUrl::toPercentEncoding(googleId))},
                    {"returnSecureToken", true}};
                post(Request::Idp, QJsonDocument(body).toJson(QJsonDocument::Compact));
                return;
            }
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
                    status.setText(QStringLiteral("登录失败，请检查账号和网络。"));
                    setBusy(false);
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
                setBusy(false);
                accept();
            } else {
                complete(id);
            }
        });
    }

    std::function<void(ClientLiveSession::TokenProvider)> onLogin;
    QString server;
    QLabel destination;
    QLineEdit email, password, manual;
    QLabel status;
    QPushButton submit, google;
    QTcpServer *listener = nullptr;
    QByteArray state, verifier;
    QString redirect;
    QNetworkAccessManager network;
    QNetworkReply *reply = nullptr;
    QTimer timer, deadline;
    QString id, refreshToken;
    qint64 renewAt = 0;
    quint64 epoch = 0;
    QList<ClientLiveSession::TokenCallback> waiting;
};
