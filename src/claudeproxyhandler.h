#ifndef CLAUDEPROXYHANDLER_H
#define CLAUDEPROXYHANDLER_H

#include <QList>
#include <QSettings>
#include "httprequesthandler.h"
#include "httprequest.h"
#include "httpresponse.h"
#include "abstractproviderhandler.h"

class ClaudeProxyHandler : public stefanfrings::HttpRequestHandler
{
    Q_OBJECT
public:
    explicit ClaudeProxyHandler(QSettings* settings, QObject* parent = nullptr);
    void service(stefanfrings::HttpRequest& request,
                 stefanfrings::HttpResponse& response) override;

private:
    void handleNotFound(stefanfrings::HttpResponse& response);

    QList<AbstractProviderHandler *> m_handlers;
};

#endif // CLAUDEPROXYHANDLER_H
