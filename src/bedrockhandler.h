#ifndef BEDROCKHANDLER_H
#define BEDROCKHANDLER_H

#include "abstractproviderhandler.h"
#include <QJsonObject>
#include <QJsonArray>

/**
 * BedrockHandler
 *
 * Handles AWS Bedrock Converse API requests.
 *
 * Endpoints:
 *   POST /model/{modelId}/converse        -> non-streaming
 *   POST /model/{modelId}/converse-stream -> streaming
 */
class BedrockHandler : public AbstractProviderHandler
{
    Q_OBJECT
public:
    explicit BedrockHandler(QSettings* settings, QObject* parent = nullptr);

    bool canHandle(const QByteArray& method, const QByteArray& path) const override;
    void handle(stefanfrings::HttpRequest& request,
                stefanfrings::HttpResponse& response) override;

private:
    void handleConverse(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response,
                        const QString& modelId, bool stream);
    void handleConverseStreaming(QNetworkReply* reply, stefanfrings::HttpResponse& response);

    QJsonObject bedrockToOpenAi(const QJsonObject& bedrockBody, const QString& modelId);
    QJsonObject openAiToBedrock(const QJsonObject& openAiResp);
};

#endif // BEDROCKHANDLER_H
