#ifndef ABSTRACTPROVIDERHANDLER_H
#define ABSTRACTPROVIDERHANDLER_H

#include <QObject>
#include <QSettings>
#include <QThreadStorage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "httprequest.h"
#include "httpresponse.h"

/**
 * AbstractProviderHandler
 *
 * Base class for all protocol-specific proxy handlers.
 * Provides shared infrastructure: per-thread NAM, upstream proxy helper,
 * and config fields (api_key, api_base, default_model).
 */
class AbstractProviderHandler : public QObject
{
    Q_OBJECT
public:
    explicit AbstractProviderHandler(QSettings* settings, QObject* parent = nullptr);
    virtual ~AbstractProviderHandler() = default;

    /** Returns true if this handler should process the given request. */
    virtual bool canHandle(const QByteArray& method, const QByteArray& path) const = 0;

    /** Process the request and write the response. */
    virtual void handle(stefanfrings::HttpRequest& request,
                        stefanfrings::HttpResponse& response) = 0;

protected:
    /** Returns a per-thread QNetworkAccessManager (thread-safe). */
    QNetworkAccessManager* nam();

    /**
     * Generic transparent upstream proxy.
     * Forwards method+body to upstreamPath on m_apiBase,
     * copies response status/content-type/body back verbatim.
     */
    void proxyToUpstream(stefanfrings::HttpRequest& request,
                         stefanfrings::HttpResponse& response,
                         const QString& upstreamPath,
                         const QByteArray& method,
                         const QByteArray& body = QByteArray());

    QString m_apiKey;
    QString m_apiBase;
    QString m_defaultModel;

private:
    QThreadStorage<QNetworkAccessManager*> m_namStorage;
};

#endif // ABSTRACTPROVIDERHANDLER_H
