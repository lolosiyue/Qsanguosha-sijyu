#include "web-host.h"

#include "web-host-server.h"

#include <QDir>
#include <QFileInfo>

namespace
{
QString absoluteClean(const QString &path)
{
    return path.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}
}

WebHost::WebHost(QObject *parent)
    : QObject(parent)
{
    m_thread.setObjectName(QStringLiteral("qsan-web-host"));
}

WebHost::~WebHost()
{
    stop();
}

bool WebHost::start(const WebHostOptions &options, QString *error)
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (m_server)
        return fail(QStringLiteral("the web host is already running"));
    if (options.bindAddress.isNull())
        return fail(QStringLiteral("the web host needs a valid bind address"));

    WebHostOptions resolved = options;
    resolved.webRoot = absoluteClean(options.webRoot);
    resolved.mediaRoot = absoluteClean(options.mediaRoot);
    resolved.packagesRoot = absoluteClean(options.packagesRoot);
    if (!QFileInfo(resolved.webRoot + QStringLiteral("/index.html")).isFile())
        return fail(QStringLiteral("web root '%1' does not contain index.html")
                        .arg(resolved.webRoot));

    // The server is built here but only ever touched by the host thread afterwards.
    m_server = new WebHostServer(resolved);
    m_server->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_server, &QObject::deleteLater);
    m_thread.start();

    QString message;
    bool started = false;
    WebHostServer *server = m_server;
    QMetaObject::invokeMethod(server, [server, &message] { return server->initialize(&message); },
                              Qt::BlockingQueuedConnection, &started);
    if (!started) {
        stop();
        return fail(message);
    }
    m_address = server->address();
    m_port = server->port();
    return true;
}

void WebHost::setPartyJson(const QByteArray &json)
{
    if (!m_server)
        return;
    WebHostServer *server = m_server;
    QMetaObject::invokeMethod(server, [server, json] { server->setPartyJson(json); },
                              Qt::BlockingQueuedConnection);
}

void WebHost::stop()
{
    if (m_server && m_thread.isRunning()) {
        WebHostServer *server = m_server;
        QMetaObject::invokeMethod(server, [server] { server->shutdown(); },
                                  Qt::BlockingQueuedConnection);
    }
    m_thread.quit();
    m_thread.wait();
    // The finished() connection deleted the server on its own thread.
    m_server = nullptr;
    m_address.clear();
    m_port = 0;
}
