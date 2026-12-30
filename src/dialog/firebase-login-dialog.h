#pragma once

#include "client-live-session.h"
#include <QDateTime>
#include <QDialog>
#include <QVBoxLayout>
#include <QPainter>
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
        setWindowTitle(QStringLiteral("登录"));
        setStyleSheet(QStringLiteral(R"(
            QDialog, QWidget { background: white; color: #202332; font-size: 16px; }
            QPushButton { background: #444ee6; color: white; border: none; border-radius: 9px;
                          min-height: 62px; font-size: 21px; }
            QPushButton:hover { background: #343dc9; }
            QPushButton#google { background: white; color: #202124; border: 2px solid #74a4ff; min-height: 65px; }
            QPushButton#link { color: #3643cd; background: white; min-height: 36px; font-size: 16px; }
            QPushButton#google:hover, QPushButton#link:hover { background: #f2f6ff; }
            QPushButton:disabled, QPushButton#google:disabled { color: #8a90a0; background: #eff1f5; }
            QLineEdit { border: 1px solid #b9c1d3; border-radius: 7px; padding: 10px; }
            QLineEdit:focus { border: 1px solid #444ee6; }
        )"));
        auto *layout = new QVBoxLayout(this);
        layout->setSizeConstraint(QLayout::SetFixedSize);
        layout->setContentsMargins(34, 36, 34, 36);
        layout->setSpacing(0);
        for (auto *page : {&choices, &form}) {
            page->setFixedWidth(496);
            layout->addWidget(page);
        }
        status.setWordWrap(true);
        status.setFixedWidth(496);
        status.setAlignment(Qt::AlignCenter);
        layout->addWidget(&status);

        auto *main = new QVBoxLayout(&choices);
        main->setContentsMargins(0, 0, 0, 0);
        main->setSpacing(22);
        google.setObjectName("google");
        google.setText(QStringLiteral("Continue with Google"));
        google.setIcon(googleIcon());
        google.setIconSize(QSize(54, 34));
        main->addWidget(&google);
        auto *divider = new QHBoxLayout;
        divider->setSpacing(66);
        auto *label = new QLabel(QStringLiteral("OR"));
        auto font = label->font();
        font.setLetterSpacing(QFont::AbsoluteSpacing, 2);
        label->setFont(font);
        for (int i = 0; i < 2; ++i) {
            auto *rule = new QWidget;
            rule->setFixedHeight(1);
            rule->setStyleSheet("background: #e8e9ed");
            divider->addWidget(rule, 1);
            if (!i) divider->addWidget(label);
        }
        main->addLayout(divider);
        useEmail.setText(QStringLiteral("Continue with Email"));
        main->addWidget(&useEmail);

        auto *fields = new QVBoxLayout(&form);
        fields->setContentsMargins(0, 0, 0, 0);
        fields->setSpacing(12);
        back.setText(QStringLiteral("← 返回"));
        back.setObjectName("link");
        toggle.setObjectName("link");
        fields->addWidget(&back, 0, Qt::AlignLeft);
        password.setEchoMode(QLineEdit::Password);
        manual.setEchoMode(QLineEdit::Password);
        manual.setMaxLength(16384);
        fields->addWidget(&emailLabel);
        fields->addWidget(&email);
        fields->addWidget(&passwordLabel);
        fields->addWidget(&password);
        fields->addWidget(&manual);
        fields->addWidget(&submit);
        fields->addWidget(&toggle);
        for (auto *button : {&back, &toggle, &google, &useEmail})
            button->setAutoDefault(false);
        connect(&google, &QPushButton::clicked, this, [this] { startGoogle(); });
        connect(&useEmail, &QPushButton::clicked, this, [this] { showForm(true); });
        connect(&back, &QPushButton::clicked, this, [this] { showForm(false); });
        connect(&toggle, &QPushButton::clicked, this, [this] { setRegistration(!registering); });
        showForm(false);
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] { googleFailed(); });
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { refresh(); });
        connect(&submit, &QPushButton::clicked, this, [this] {
            if (!enabled()) {
                if (manual.text().trimmed().isEmpty())
                    return status.setText(QStringLiteral("请粘贴 ID token。"));
                return accept();
            }
            if (email.text().trimmed().isEmpty() || password.text().isEmpty()) {
                status.setText(QStringLiteral("请输入邮箱和密码。"));
                return;
            }
            setBusy(true);
            status.setText(QStringLiteral("正在登录…"));
            QJsonObject body{{"email", email.text().trimmed()}, {"password", password.text()},
                             {"returnSecureToken", true}};
            password.clear();
            post(registering ? Request::Register : Request::Password, QJsonDocument(body).toJson(QJsonDocument::Compact));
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
        return [self](const QString &endpoint, const QSanProtocol::FirebaseClientConfig &config,
                      std::function<void(ClientLiveSession::TokenProvider)> done) {
            if (!self || self->onLogin)
                return done({});
            if (self->signedIn() && self->server == endpoint)
                return done(self->provider());
            self->logout();
            self->server = endpoint;
            self->setWindowTitle(QStringLiteral("登录 · ") + endpoint);
            self->config = config;
            auto overrideValue = [](QString &field, const char *name) {
                const auto value = qEnvironmentVariable(name).trimmed();
                if (!value.isEmpty()) field = value;
            };
            overrideValue(self->config.apiKey, "QSAN_FIREBASE_API_KEY");
            overrideValue(self->config.projectId, "QSAN_FIREBASE_PROJECT_ID");
            overrideValue(self->config.authDomain, "QSAN_FIREBASE_AUTH_DOMAIN");
            overrideValue(self->config.googleClientId, "QSAN_FIREBASE_GOOGLE_CLIENT_ID");
            self->google.setToolTip(self->config.googleClientId.isEmpty()
                ? QStringLiteral("未配置 Google 客户端 ID") : endpoint);
            self->setBusy(false);
            self->showForm(false);
            self->onLogin = std::move(done);
            self->open();
        };
    }

    bool enabled() const
    {
        return qEnvironmentVariable("QSAN_FIREBASE_AUTH_ENABLED") != "false"
            && !config.apiKey.isEmpty() && !config.projectId.isEmpty() && !config.authDomain.isEmpty();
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
    static QIcon googleIcon()
    {
        QPixmap icon(108, 68); // Include space between the mark and button text.
        icon.fill(Qt::transparent);
        QPainter painter(&icon);
        painter.setRenderHint(QPainter::Antialiasing);
        auto arc = [&](const char *color, int start, int span) {
            painter.setPen(QPen(QColor(color), 13, Qt::SolidLine, Qt::FlatCap));
            painter.drawArc(QRectF(8, 8, 52, 52), start * 16, span * 16);
        };
        arc("#ea4335", 45, 110);
        arc("#fbbc05", 154, 53);
        arc("#34a853", 206, 106);
        arc("#4285f4", 311, 50);
        painter.fillRect(34, 28, 33, 12, QColor("#4285f4"));
        painter.end();
        return QIcon(icon);
    }

    void setRegistration(bool value)
    {
        registering = value;
        password.clear();
        status.clear();
        submit.setText(registering ? QStringLiteral("注册并登录") : QStringLiteral("登录"));
        toggle.setText(registering ? QStringLiteral("已有账号？登录") : QStringLiteral("没有账号？注册"));
    }

    void showForm(bool visible)
    {
        setRegistration(false);
        manual.clear();
        const bool available = enabled();
        emailLabel.setText(available ? QStringLiteral("邮箱") : QStringLiteral("服务器未配置邮箱登录，请粘贴 Firebase ID token"));
        email.setVisible(available);
        passwordLabel.setVisible(available);
        password.setVisible(available);
        toggle.setVisible(available);
        manual.setVisible(!available);
        choices.setVisible(!visible);
        form.setVisible(visible);
        submit.setDefault(visible);
        if (visible) (available ? email : manual).setFocus();
        else useEmail.setFocus();
    }

    void setBusy(bool busy)
    {
        email.setEnabled(!busy);
        password.setEnabled(!busy);
        submit.setEnabled(!busy);
        useEmail.setEnabled(!busy);
        toggle.setEnabled(!busy);
        back.setEnabled(!busy);
        google.setEnabled(!busy && enabled() && !config.googleClientId.isEmpty());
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
        url.setQuery(QUrlQuery({{"client_id", config.googleClientId}, {"redirect_uri", redirect},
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
        QByteArray body = "grant_type=authorization_code&client_id=" + QUrl::toPercentEncoding(config.googleClientId)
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

    enum class Request { Password, Register, Google, Idp, Refresh };

    void post(Request kind, const QByteArray &body)
    {
        const bool renewing = kind == Request::Refresh;
        const bool googleExchange = kind == Request::Google;
        QUrl url;
        switch (kind) {
        case Request::Google: url = QUrl("https://oauth2.googleapis.com/token"); break;
        case Request::Idp: url = QUrl("https://identitytoolkit.googleapis.com/v1/accounts:signInWithIdp"); break;
        case Request::Register: url = QUrl("https://identitytoolkit.googleapis.com/v1/accounts:signUp"); break;
        case Request::Password: url = QUrl("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword"); break;
        case Request::Refresh: url = QUrl("https://securetoken.googleapis.com/v1/token"); break;
        }
        QUrlQuery query;
        query.addQueryItem("key", config.apiKey);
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
                    status.setText(registering ? QStringLiteral("注册失败，请检查邮箱、密码和网络。")
                                               : QStringLiteral("登录失败，请检查账号和网络。"));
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
    QSanProtocol::FirebaseClientConfig config;
    QWidget choices, form;
    QLabel emailLabel, passwordLabel{QStringLiteral("密码")};
    QPushButton useEmail, back, toggle;
    bool registering = false;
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
