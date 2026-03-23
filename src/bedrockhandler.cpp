#include "bedrockhandler.h"
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>

using namespace stefanfrings;

BedrockHandler::BedrockHandler(QSettings* settings, QObject* parent)
    : AbstractProviderHandler(settings, parent)
{}

bool BedrockHandler::canHandle(const QByteArray& method, const QByteArray& path) const
{
    if (method != "POST") return false;
    QString p = QString::fromUtf8(path);
    if (!p.startsWith("/model/")) return false;
    return p.endsWith("/converse") || p.endsWith("/converse-stream");
}

void BedrockHandler::handle(HttpRequest& request, HttpResponse& response)
{
    QString p = QString::fromUtf8(request.getPath());
    bool stream = p.endsWith("/converse-stream");
    // extract modelId: between /model/ and /converse[-stream]
    int start = 7; // len("/model/")
    int end = stream ? p.length() - 16 : p.length() - 9;
    QString modelId = p.mid(start, end - start);
    handleConverse(request, response, modelId, stream);
}

void BedrockHandler::handleConverse(
    HttpRequest& request, HttpResponse& response,
    const QString& modelId, bool stream)
{
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(request.getBody(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        response.setHeader("Content-Type", "application/json");
        response.setStatus(400, "Bad Request");
        response.write("{\"error\":{\"message\":\"Invalid JSON\"}}", true);
        return;
    }
    QJsonObject openAiBody = bedrockToOpenAi(doc.object(), modelId);
    if (stream) openAiBody["stream"] = true;

    QUrl url(m_apiBase + "/v1/chat/completions");
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (m_apiKey != "none" && !m_apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
    if (stream) req.setRawHeader("Accept", "text/event-stream");

    QNetworkReply* reply = nam()->post(req, QJsonDocument(openAiBody).toJson(QJsonDocument::Compact));

    if (stream) { handleConverseStreaming(reply, response); return; }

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
    reply->deleteLater();
    if (httpStatus != 200) {
        response.setHeader("Content-Type", "application/json");
        response.setStatus(httpStatus > 0 ? httpStatus : 502, "Error");
        response.write(respBody, true); return;
    }
    QJsonDocument respDoc = QJsonDocument::fromJson(respBody);
    if (!respDoc.isObject()) {
        response.setStatus(502, "Bad Gateway");
        response.write("{\"error\":{\"message\":\"Invalid upstream response\"}}", true); return;
    }
    response.setHeader("Content-Type", "application/json");
    response.setStatus(200, "OK");
    response.write(QJsonDocument(openAiToBedrock(respDoc.object())).toJson(QJsonDocument::Compact), true);
}
void BedrockHandler::handleConverseStreaming(QNetworkReply* reply, HttpResponse& response)
{
    response.setHeader("Content-Type", "application/vnd.amazon.eventstream");
    response.setHeader("Cache-Control", "no-cache");
    response.setStatus(200, "OK");

    QString pendingData;
    bool started = false;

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
        for (const QString& line : lines) {
            if (!line.startsWith("data:")) continue;
            QString payload = line.mid(5).trimmed();
            if (payload == "[DONE]") continue;
            QJsonDocument d = QJsonDocument::fromJson(payload.toUtf8());
            if (!d.isObject()) continue;
            QJsonObject chunk = d.object();
            QJsonArray choices = chunk["choices"].toArray();
            if (choices.isEmpty()) continue;
            QJsonObject choice = choices[0].toObject();
            QJsonObject delta = choice["delta"].toObject();
            QString text = delta["content"].toString();
            bool done = choice["finish_reason"].toString() == "stop";
            if (!started && text.isEmpty() && !done) continue;
            started = true;
            // Emit Bedrock-style newline-delimited JSON event
            QJsonObject event;
            if (!text.isEmpty()) {
                QJsonObject delta2; delta2["type"] = "text_delta"; delta2["text"] = text;
                event["type"] = "contentBlockDelta";
                event["delta"] = delta2;
            } else if (done) {
                event["type"] = "messageStop";
                event["stopReason"] = "end_turn";
            }
            if (!event.isEmpty())
                response.write(QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n", false);
        }
    });

    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timeout.start();
    loop.exec();
    reply->deleteLater();
    response.write("", true);
}

QJsonObject BedrockHandler::bedrockToOpenAi(const QJsonObject& body, const QString& modelId)
{
    QJsonArray messages;
    // system prompt
    if (body.contains("system")) {
        QString sysText;
        for (const QJsonValue& sv : body["system"].toArray())
            sysText += sv.toObject()["text"].toString();
        if (!sysText.isEmpty()) {
            QJsonObject msg; msg["role"] = "system"; msg["content"] = sysText;
            messages.append(msg);
        }
    }
    // messages
    for (const QJsonValue& mv : body["messages"].toArray()) {
        QJsonObject m = mv.toObject();
        QString role = m["role"].toString();
        QString text;
        for (const QJsonValue& cv : m["content"].toArray()) {
            QJsonObject c = cv.toObject();
            if (c["type"].toString() == "text")
                text += c["text"].toString();
        }
        QJsonObject msg; msg["role"] = role; msg["content"] = text;
        messages.append(msg);
    }

    QJsonObject out;
    out["model"] = modelId.isEmpty() ? m_defaultModel : modelId;
    out["messages"] = messages;

    if (body.contains("inferenceConfig")) {
        QJsonObject ic = body["inferenceConfig"].toObject();
        if (ic.contains("maxTokens"))   out["max_tokens"]  = ic["maxTokens"].toInt();
        if (ic.contains("temperature")) out["temperature"] = ic["temperature"].toDouble();
        if (ic.contains("topP"))        out["top_p"]       = ic["topP"].toDouble();
        if (ic.contains("stopSequences")) out["stop"]      = ic["stopSequences"].toArray();
    }
    return out;
}

QJsonObject BedrockHandler::openAiToBedrock(const QJsonObject& resp)
{
    QJsonArray choices = resp["choices"].toArray();
    if (choices.isEmpty()) {
        return QJsonObject{{"output", QJsonObject{}}, {"stopReason", "end_turn"}, {"usage", QJsonObject{}}};
    }
    QJsonObject choice = choices.first().toObject();
    QJsonObject msg = choice["message"].toObject();
    QString text = msg["content"].toString();
    QString finishReason = choice["finish_reason"].toString();
    QString stopReason = (finishReason == "stop") ? "end_turn" :
                         (finishReason == "length") ? "max_tokens" : "end_turn";

    QJsonObject contentBlock; contentBlock["text"] = text;
    QJsonObject output;
    output["message"] = QJsonObject{
        {"role", "assistant"},
        {"content", QJsonArray{contentBlock}}
    };

    QJsonObject usage = resp["usage"].toObject();
    QJsonObject metrics;
    metrics["inputTokens"]  = usage["prompt_tokens"].toInt();
    metrics["outputTokens"] = usage["completion_tokens"].toInt();

    QJsonObject out;
    out["output"]     = output;
    out["stopReason"] = stopReason;
    out["usage"]      = metrics;
    return out;
}
