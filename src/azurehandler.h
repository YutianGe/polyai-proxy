#ifndef AZUREHANDLER_H
#define AZUREHANDLER_H

#include "abstractproviderhandler.h"

/**
 * AzureHandler
 *
 * Handles Azure OpenAI API requests.
 *
 * Endpoints:
 *   POST /openai/deployments/{deploymentId}/chat/completions
 *
 * Passes through directly to the upstream backend, translating
 * the Azure `api-key` header to `Authorization: Bearer`.
 */
class AzureHandler : public AbstractProviderHandler
{
    Q_OBJECT
public:
    explicit AzureHandler(QSettings* settings, QObject* parent = nullptr);

    bool canHandle(const QByteArray& method, const QByteArray& path) const override;
    void handle(stefanfrings::HttpRequest& request,
                stefanfrings::HttpResponse& response) override;

private:
    void handleChat(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response,
                    const QString& deploymentId);
    void handleChatStreaming(QNetworkReply* reply, stefanfrings::HttpResponse& response);
};

#endif // AZUREHANDLER_H
