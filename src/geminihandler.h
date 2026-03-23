#ifndef GEMINIHANDLER_H
#define GEMINIHANDLER_H

#include "abstractproviderhandler.h"
#include <QJsonObject>

/**
 * GeminiHandler
 *
 * Handles Google Gemini API requests.
 *
 * Endpoints:
 *   POST /v1beta/models/{model}:generateContent       -> non-streaming
 *   POST /v1beta/models/{model}:streamGenerateContent -> streaming
 */
class GeminiHandler : public AbstractProviderHandler
{
    Q_OBJECT
public:
    explicit GeminiHandler(QSettings* settings, QObject* parent = nullptr);

    bool canHandle(const QByteArray& method, const QByteArray& path) const override;
    void handle(stefanfrings::HttpRequest& request,
                stefanfrings::HttpResponse& response) override;

private:
    void handleGemini(stefanfrings::HttpRequest& request, stefanfrings::HttpResponse& response,
                      const QString& modelId, bool stream);
    void handleGeminiStreaming(QNetworkReply* reply, stefanfrings::HttpResponse& response);

    QJsonObject geminiToOpenAi(const QJsonObject& geminiBody, const QString& modelId, QString& modelOut);
    QJsonObject openAiToGemini(const QJsonObject& openAiResp);
};

#endif // GEMINIHANDLER_H
