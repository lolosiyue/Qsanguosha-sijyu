#ifndef QSAN_WEB_HOST_SERVER_H
#define QSAN_WEB_HOST_SERVER_H

#include "web-host.h"
#include "web-host-http.h"
#include "web-host-path.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <memory>

class QTcpServer;
class WebHostConnection;

// The host-thread half of WebHost: owns the listener, maps request paths to files and
// builds responses. Constructed on the owning thread, then moved to the host thread;
// only initialize() onward may run there.
class WebHostServer : public QObject
{
    Q_OBJECT

public:
    explicit WebHostServer(const WebHostOptions &options);
    ~WebHostServer() override;

    bool initialize(QString *error);
    QHostAddress address() const { return m_address; }
    quint16 port() const { return m_port; }
    void setPartyJson(const QByteArray &json) { m_options.partyJson = json; }
    void shutdown();

    WebHostResponse handle(const WebHostRequest &request);
    static WebHostResponse errorResponse(int status);

private:
    struct FilePolicy
    {
        // Empty selects the type from the file name.
        QByteArray contentType;
        bool compressible = false;
        bool ranges = false;
        bool immutable = false;
    };
    struct CompressedFile
    {
        qint64 size = 0;
        qint64 modified = 0;
        std::shared_ptr<const QByteArray> data;
    };

    void acceptConnections();
    void precompress();
    bool hostAllowed(const QByteArray &hostHeader) const;
    WebHostResponse route(const WebHostRequest &request, const WebHostPath::Target &target);
    WebHostResponse jsonResponse(const QByteArray &body, const QByteArray &cacheControl) const;
    WebHostResponse serveFile(const WebHostRequest &request, const QFileInfo &info,
                              const FilePolicy &policy);
    std::shared_ptr<const QByteArray> deflated(const QFileInfo &info, QFile *file,
                                               qint64 size, qint64 modified);

    WebHostOptions m_options;
    QString m_assetsRoot;
    QString m_imageRoot;
    QString m_audioRoot;
    QTcpServer *m_listener = nullptr;
    QSet<WebHostConnection *> m_connections;
    QSet<QString> m_localAddresses;
    QHash<QString, CompressedFile> m_compressed;
    QHostAddress m_address;
    quint16 m_port = 0;
};

#endif
