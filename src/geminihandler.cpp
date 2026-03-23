#include "geminihandler.h"
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>

using namespace stefanfrings;

GeminiHandler::GeminiHandler(QSettings* settings, QObject* parent)
    : AbstractProviderHandler(settings, parent)
{}

bool GeminiHandler::canHandle(const QByteArray& method, const QByteArray& path) const
{
    if (method != "POST") return false;
    QString p = QString::fromUtf8(path);
    if (!p.startsWith("/v1beta/models/")) return false;
    return p.contains(":generateContent") || p.contains(":streamGenerateContent");
}

void GeminiHandler::handle(HttpRequest& request, HttpResponse& response)
{
    QString p = QString::fromUtf8(request.getPath());
    int colon = p.lastIndexOf(':');
    QString modelId = p.mid(15, colon - 15);
    bool stream = p.mid(colon + 1) == "streamGenerateContent";
    handleGemini(request, response, modelId, stream);
}

void GeminiHandler::handleGemini(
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
    QString modelOut;
    QJsonObject openAiBody = geminiToOpenAi(doc.object(), modelId, modelOut);
    if (stream) openAiBody["stream"] = true;

    QUrl url(m_apiBase + "/v1/chat/completions");
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (m_apiKey != "none" && !m_apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
    if (stream) req.setRawHeader("Accept", "text/event-stream");

    QNetworkReply* reply = nam()->post(req, QJsonDocument(openAiBody).toJson(QJsonDocument::Compact));

    if (stream) { handleGeminiStreaming(reply, response); return; }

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
    response.write(QJsonDocument(openAiToGemini(respDoc.object())).toJson(QJsonDocument::Compact), true);
}
void GeminiHandler::handleGeminiStreaming(QNetworkReply* reply, HttpResponse& response)
{
    response.setHeader("Content-Type", "text/event-stream");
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
            QJsonObject part; part["text"] = text;
            QJsonObject content; content["parts"] = QJsonArray{part}; content["role"] = "model";
            QJsonObject candidate;
            candidate["content"] = content;
            candidate["index"] = 0;
            if (done) candidate["finishReason"] = "STOP";
            QJsonObject out; out["candidates"] = QJsonArray{candidate};
            response.write("data: " + QJsonDocument(out).toJson(QJsonDocument::Compact) + "\n\n", false);
        }
    });

    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timeout.start();
    loop.exec();
    reply->deleteLater();
    response.write("", true);
}

QJsonObject GeminiHandler::geminiToOpenAi(const QJsonObject& body, const QString& modelId, QString& modelOut)
{
    modelOut = body.contains("model") ? body["model"].toString() : modelId;
    if (modelOut.isEmpty()) modelOut = m_defaultModel;

    QJsonArray messages;
    // system instruction
    if (body.contains("systemInstruction")) {
        QJsonObject si = body["systemInstruction"].toObject();
        QString sysText;
        for (const QJsonValue& p : si["parts"].toArray())
            sysText += p.toObject()["text"].toString();
        if (!sysText.isEmpty()) {
            QJsonObject msg; msg["role"] = "system"; msg["content"] = sysText;
            messages.append(msg);
        }
    }
    // contents
    for (const QJsonValue& cv : body["contents"].toArray()) {
        QJsonObject c = cv.toObject();
        QString role = c["role"].toString();
        if (role == "model") role = "assistant";
        else if (role.isEmpty()) role = "user";
        QString text;
        for (const QJsonValue& pv : c["parts"].toArray())
            text += pv.toObject()["text"].toString();
        QJsonObject msg; msg["role"] = role; msg["content"] = text;
        messages.append(msg);
    }

    QJsonObject out;
    out["model"] = modelOut;
    out["messages"] = messages;

    // generation config
    if (body.contains("generationConfig")) {
        QJsonObject gc = body["generationConfig"].toObject();
        if (gc.contains("maxOutputTokens")) out["max_tokens"] = gc["maxOutputTokens"].toInt();
        if (gc.contains("temperature"))    out["temperature"] = gc["temperature"].toDouble();
        if (gc.contains("topP"))           out["top_p"] = gc["topP"].toDouble();
        if (gc.contains("stopSequences")) out["stop"] = gc["stopSequences"].toArray();
    }
    return out;
}

QJsonObject GeminiHandler::openAiToGemini(const QJsonObject& resp)
{
    QJsonArray choices = resp["choices"].toArray();
    if (choices.isEmpty()) {
        QJsonObject out;
        out["candidates"] = QJsonArray{};
        out["usageMetadata"] = QJsonObject{};
        return out;
    }
    QJsonObject choice = choices.first().toObject();
    QJsonObject msg = choice["message"].toObject();
    QString text = msg["content"].toString();
    QString finishReason = choice["finish_reason"].toString();
    QString geminiFinish = (finishReason == "stop") ? "STOP" :
                           (finishReason == "length") ? "MAX_TOKENS" : "OTHER";

    QJsonObject part; part["text"] = text;
    QJsonObject content; content["parts"] = QJsonArray{part}; content["role"] = "model";
    QJsonObject candidate;
    candidate["content"] = content;
    candidate["finishReason"] = geminiFinish;
    candidate["index"] = 0;

    QJsonObject usage = resp["usage"].toObject();
    QJsonObject usageMeta;
    usageMeta["promptTokenCount"]     = usage["prompt_tokens"].toInt();
    usageMeta["candidatesTokenCount"] = usage["completion_tokens"].toInt();
    usageMeta["totalTokenCount"]      = usage["total_tokens"].toInt();

    QJsonObject out;
    out["candidates"]   = QJsonArray{candidate};
    out["usageMetadata"] = usageMeta;
    return out;
}
