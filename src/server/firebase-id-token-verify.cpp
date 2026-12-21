#include "firebase-id-token-verify.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QLibrary>
#include <QNetworkReply>
#include <QRegularExpression>

#if __has_include(<openssl/evp.h>) && __has_include(<openssl/pem.h>)
#include <openssl/evp.h>
#include <openssl/pem.h>
#endif

#if OPENSSL_VERSION_MAJOR >= 3

namespace {
// Use the system ABI matching the build headers. No link dependency for
// deployments that never enable player authentication.
struct Crypto
{
#ifdef Q_OS_WIN
    QLibrary library{QStringLiteral("libcrypto-3-x64")};
#else
    QLibrary library{QStringLiteral("crypto"), OPENSSL_VERSION_MAJOR};
#endif
#define LOAD_API(name) decltype(&name) name##Fn = reinterpret_cast<decltype(&name)>(library.resolve(#name))
    LOAD_API(BIO_new_mem_buf);
    LOAD_API(BIO_free);
    LOAD_API(PEM_read_bio_X509);
    LOAD_API(X509_free);
    LOAD_API(X509_get_pubkey);
    LOAD_API(EVP_PKEY_free);
    LOAD_API(EVP_PKEY_is_a);
    LOAD_API(EVP_MD_CTX_new);
    LOAD_API(EVP_MD_CTX_free);
    LOAD_API(EVP_sha256);
    LOAD_API(EVP_DigestVerifyInit);
    LOAD_API(EVP_DigestVerify);
#undef LOAD_API

    bool available() const
    {
        return BIO_new_mem_bufFn && BIO_freeFn && PEM_read_bio_X509Fn && X509_freeFn
            && X509_get_pubkeyFn && EVP_PKEY_freeFn && EVP_PKEY_is_aFn && EVP_MD_CTX_newFn
            && EVP_MD_CTX_freeFn && EVP_sha256Fn && EVP_DigestVerifyInitFn && EVP_DigestVerifyFn;
    }

    bool verify(const QByteArray &pem, const QByteArray &data, const QByteArray &signature) const
    {
        BIO *bio = BIO_new_mem_bufFn(pem.constData(), int(pem.size()));
        if (!bio)
            return false;
        X509 *cert = PEM_read_bio_X509Fn(bio, nullptr, nullptr, nullptr);
        BIO_freeFn(bio);
        if (!cert)
            return false;
        EVP_PKEY *key = X509_get_pubkeyFn(cert);
        X509_freeFn(cert);
        if (!key)
            return false;
        EVP_MD_CTX *ctx = EVP_MD_CTX_newFn();
        // RSA keys default to PKCS#1 v1.5 with EVP_DigestVerifyInit.
        const bool valid = ctx && EVP_PKEY_is_aFn(key, "RSA") == 1
            && EVP_DigestVerifyInitFn(ctx, nullptr, EVP_sha256Fn(), nullptr, key) == 1
            && EVP_DigestVerifyFn(ctx, reinterpret_cast<const unsigned char *>(signature.constData()),
                                  signature.size(), reinterpret_cast<const unsigned char *>(data.constData()),
                                  data.size()) == 1;
        EVP_MD_CTX_freeFn(ctx);
        EVP_PKEY_freeFn(key);
        return valid;
    }
};
}
#endif

FirebaseIdTokenVerifier::FirebaseIdTokenVerifier(const QString &project, QObject *parent)
    : QObject(parent), project(project)
{
    retryDelay.setSingleShot(true);
    expiry.setSingleShot(true);
    connect(&expiry, &QTimer::timeout, this, [this] { certificates = {}; });
}

void FirebaseIdTokenVerifier::verify(const QString &token, QObject *receiver, Completion done)
{
    if (project.isEmpty())
        return done({}, QStringLiteral("firebase_project_missing"));
    if (token.isEmpty())
        return done({}, QStringLiteral("firebase_token_required"));
#if OPENSSL_VERSION_MAJOR >= 3
    static const Crypto crypto;
    if (!crypto.available())
        return done({}, QStringLiteral("firebase_crypto_unavailable"));

    const auto parts = token.toLatin1().split('.');
    if (parts.size() != 3)
        return done({}, QStringLiteral("firebase_token_invalid"));
    auto decode = [](const QByteArray &part) {
        const auto bytes = QByteArray::fromBase64(part, QByteArray::Base64UrlEncoding
                                                  | QByteArray::AbortOnBase64DecodingErrors);
        return bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) == part
            ? bytes : QByteArray();
    };
    const auto header = QJsonDocument::fromJson(decode(parts[0])).object();
    const auto claims = QJsonDocument::fromJson(decode(parts[1])).object();
    const auto signature = decode(parts[2]);
    const QString kid = header.value("kid").toString();
    if (header.value("alg").toString() != "RS256" || header.contains("crit")
        || kid.isEmpty() || claims.isEmpty() || signature.isEmpty())
        return done({}, QStringLiteral("firebase_token_invalid"));

    auto check = [this, done, kid, claims, signature, data = parts[0] + '.' + parts[1]] {
        if (certificates.isEmpty())
            return done({}, QStringLiteral("firebase_certificates_unavailable"));
        const auto pem = certificates.value(kid).toString().toLatin1();
        if (pem.isEmpty() || !crypto.verify(pem, data, signature))
            return done({}, QStringLiteral("firebase_signature_invalid"));
        if (claims.value("aud").toString() != project
            || claims.value("iss").toString() != QStringLiteral("https://securetoken.google.com/") + project)
            return done({}, QStringLiteral("firebase_project_mismatch"));
        const auto now = QDateTime::currentSecsSinceEpoch();
        if (claims.value("exp").toInteger() <= now)
            return done({}, QStringLiteral("firebase_token_expired"));
        const QString subject = claims.value("sub").toString();
        for (const auto &field : {"iat", "auth_time"}) {
            const auto seconds = claims.value(field).toInteger(-1);
            if (seconds < 0 || seconds > now)
                return done({}, QStringLiteral("firebase_token_invalid"));
        }
        if (subject.isEmpty() || subject.size() > 128
            || (claims.contains("nbf") && claims.value("nbf").toInteger(now + 1) > now))
            return done({}, QStringLiteral("firebase_token_invalid"));
        done(subject, {});
    };

    // Unknown kids cannot force repeated downloads during a valid cache lifetime.
    if (!certificates.isEmpty() || (!pending && retryDelay.isActive()))
        return check();
    if (!pending) {
        QNetworkRequest request(QUrl(QStringLiteral(
            "https://www.googleapis.com/robot/v1/metadata/x509/securetoken@system.gserviceaccount.com")));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        pending = network.get(request);
        QTimer::singleShot(8000, pending, &QNetworkReply::abort);
        connect(pending, &QNetworkReply::finished, this, [this] {
            auto *reply = pending;
            pending = nullptr;
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError
                || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
                retryDelay.start(5000);
                return;
            }
            certificates = QJsonDocument::fromJson(reply->readAll()).object();
            if (certificates.isEmpty())
                retryDelay.start(5000);
            static const QRegularExpression maxAge(QStringLiteral(R"((?:^|,\s*)max-age=(\d+))"),
                                                   QRegularExpression::CaseInsensitiveOption);
            const int seconds = maxAge.match(QString::fromLatin1(reply->rawHeader("Cache-Control")))
                                    .captured(1).toInt();
            expiry.start(qBound(0, seconds, 86400) * 1000);
        });
    }
    // The cache slot runs first. Abandoned handshakes automatically disconnect.
    connect(pending, &QNetworkReply::finished, receiver, check);
#else
    Q_UNUSED(receiver);
    done({}, QStringLiteral("firebase_crypto_unavailable"));
#endif
}
