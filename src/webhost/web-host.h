#ifndef QSAN_WEB_HOST_H
#define QSAN_WEB_HOST_H

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QThread>

class WebHostServer;

// Everything the host serves is copied in before start(); the host never reads Config,
// Server or any other game state.
struct WebHostOptions
{
    // Built web client: index.html, assets/, rules/, translations.json, ...
    QString webRoot;
    // Install tree that holds image/ and audio/.
    QString mediaRoot;
    // <runtime root>/packages.
    QString packagesRoot;
    QHostAddress bindAddress;
    // 0 lets the OS pick; WebHost::port() reports the bound port.
    quint16 port = 0;
    // Rules file sha256 (lowercase hex) -> absolute path, served at /rules/content/<sha256>.
    QHash<QByteArray, QString> contentFiles;
    // Bodies of /party.json and /game-ui-config.json.
    QByteArray partyJson;
    QByteArray uiConfigJson;
};

// A static HTTP/1.1 server for the browser client. The listener and every connection live
// on a private thread; the public functions are called from the owning thread.
class WebHost : public QObject
{
    Q_OBJECT

public:
    explicit WebHost(QObject *parent = nullptr);
    ~WebHost() override;

    // Binds the listener and precompresses the large client files before returning.
    bool start(const WebHostOptions &options, QString *error);
    // The address and port the listener actually bound, valid after start() succeeded.
    QHostAddress address() const { return m_address; }
    quint16 port() const { return m_port; }
    // Replaces the /party.json body; safe at any time while the host runs.
    void setPartyJson(const QByteArray &json);
    // Closes the listener and every connection and joins the thread. Always safe to call.
    void stop();

private:
    QThread m_thread;
    WebHostServer *m_server = nullptr;
    QHostAddress m_address;
    quint16 m_port = 0;
};

#endif
