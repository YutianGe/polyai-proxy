#include "azurehandler.h"
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

using namespace stefanfrings;

AzureHandler::AzureHandler(QSettings* settings, QObject* parent)
    : AbstractProviderHandler(settings, parent)
{}

bool AzureHandler::canHandle(const QByteArray& method, const QByteArray& path) const
{
    if (method != "POST") return false;
    QString p = QString::fromUtf8(path);
    return p.startsWith("/openai/deployments/") && p.endsWith("/chat/completions");
}

void AzureHandler::handle(HttpRequest& request, HttpResponse& response)
{
    QString p = QString::fromUtf8(request.getPath());
    // extract deploymentId: between /openai/deployments/ and /chat/completions
    int start = 20; // len("/openai/deployments/")
    int end = p.length() - 17; // len("/chat/completions")
    QString deploymentId = p.mid(start, end - start);
    handleChat(request, response, deploymentId);
}

void AzureHandler::handleChat(
    HttpRequest& request, HttpResponse& response,
    const QString& deploymentId)
{
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(request.getBody(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        response.setHeader("Content-Type", "application/json");
        response.setStatus(400, "Bad Request");
        response.write("{\"error\":{\"message\":\"Invalid JSON\"}}", true);
        return;
    }

    QJsonObject body = doc.object();
    if (!body.contains("model"))
        body["model"] = deploymentId;
    bool stream = body["stream"].toBool();

    // Prefer api-key header, fall back to m_apiKey
    QByteArray apiKey = request.getHeader("api-key");
    if (apiKey.isEmpty()) apiKey = m_apiKey.toUtf8();

    QUrl url(m_apiBase + "/v1/chat/completions");
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (apiKey != "none" && !apiKey.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + apiKey);
    if (stream) req.setRawHeader("Accept", "text/event-stream");

    QNetworkReply* reply = nam()->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));

    if (stream) { handleChatStreaming(reply, response); return; }

    QEventLoop loop; QTimer timeout;
    timeout.setSingleShot(true); timeout.setInterval(120000);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(); loop.exec();

    if (!reply->isFinished()) {
        reply->abort();
        response.setStatus(504, "Gateway Timeout");
        response.write("{\"error\":{\"message\":\"Upstream timeout\"}}", true);
        reply->deleteLater(); return;
    }
    QByteArray respBody = reply->readAll();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray ct = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
    reply->deleteLater();
    response.setHeader("Content-Type", ct.isEmpty() ? QByteArray("application/json") : ct);
    response.setStatus(httpStatus > 0 ? httpStatus : 502, httpStatus == 200 ? "OK" : "Error");
    response.write(respBody, true);
}

void AzureHandler::handleChatStreaming(QNetworkReply* reply, HttpResponse& response)
{
    response.setHeader("Content-Type", "text/event-stream");
    response.setHeader("Cache-Control", "no-cache");
    response.setStatus(200, "OK");

    QString pendingData;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    timeout.setInterval(120000);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);

    QObject::connect(reply, &QNetworkReply::readyRead, [&]() {
        timeout.start();
        pendingData += QString::fromUtf8(reply->readAll());
        QStringList lines = pendingData.split('\n');
        pendingData = lines.takeLast();
        for (const QString& line : lines)
            response.write(line.toUtf8() + "\n", false);
    });

    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timeout.start();
    loop.exec();
    reply->deleteLater();
    response.write("", true);
}
