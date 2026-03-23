#ifndef ANTHROPICHANDLER_H
#define ANTHROPICHANDLER_H

#include "abstractproviderhandler.h"
#include <QJsonObject>
#include <QJsonArray>

/**
 * AnthropicHandler
 *
 * Handles Anthropic Messages API requests and translates them to/from
 * OpenAI Chat Completions format for the upstream backend.
 *
 * Endpoints:
 *   POST /v1/messages                 -> OpenAI /v1/chat/completions
 *   POST /v1/messages/count_tokens    -> local token estimation
 *   POST /v1/messages/batches/**      -> 501 not supported
 *   GET  /v1/models                  -> proxied to backend
 *   GET  /v1/models/{id}             -> proxied to backend
 *   POST /v1/complete                -> OpenAI /v1/completions (legacy)
 *   *    /v1/files/**                -> proxied to backend
 */
class AnthropicHandler : public AbstractProviderHandler
{
    Q_OBJECT
public:
    explicit AnthropicHandler(QSettings* settings, QObject* parent = nullptr);

    bool canHandle(const QByteArray& method, const QByteArray& path) const override;
    void handle(stefanfrings::HttpRequest& request,
                stefanfrings::HttpResponse& response) override;

private:
    void handleMessages(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response);
    void handleCountTokens(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response);
    void handleModels(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response);
    void handleModelById(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response,
                         const QString& modelId);
    void handleBatchNotSupported(stefanfrings::HttpResponse& response);
    void handleFilesProxy(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response,
                          const QString& subPath);
    void handleLegacyComplete(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response);
    void handleStreamingResponse(QNetworkReply* reply, stefanfrings::HttpResponse& response,
                                 const QString& model, const QString& msgId);

    QJsonObject anthropicToOpenAi(const QJsonObject& anthropicBody, QString& modelOut);
    QJsonObject openAiToAnthropic(const QJsonObject& openAiResp, const QString& model);
    void writeAnthropicError(stefanfrings::HttpResponse& response, int statusCode,
                             const QString& type, const QString& message);
    QString generateMsgId();
    QString mapModel(const QString& anthropicModel) const;
    int estimateTokens(const QJsonObject& anthropicBody) const;
};

#endif // ANTHROPICHANDLER_H
