#include "anthropichandler.h"
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QUuid>
#include <QDebug>
#include <QTimer>

using namespace stefanfrings;

AnthropicHandler::AnthropicHandler(QSettings* settings, QObject* parent)
    : AbstractProviderHandler(settings, parent)
{}

bool AnthropicHandler::canHandle(const QByteArray& method, const QByteArray& path) const
{
    if (path == "/v1/messages" && method == "POST") return true;
    if (path == "/v1/messages/count_tokens" && method == "POST") return true;
    if (path == "/v1/models" && method == "GET") return true;
    if (path.startsWith("/v1/models/") && method == "GET") return true;
    if (path == "/v1/complete" && method == "POST") return true;
    if (path == "/v1/messages/batches" || path.startsWith("/v1/messages/batches/")) return true;
    if (path == "/v1/files" || path.startsWith("/v1/files/")) return true;
    return false;
}

void AnthropicHandler::handle(HttpRequest& request, HttpResponse& response)
{
    QByteArray path   = request.getPath();
    QByteArray method = request.getMethod();

    if (path == "/v1/messages" && method == "POST") {
        handleMessages(request, response);
    } else if (path == "/v1/messages/count_tokens" && method == "POST") {
        handleCountTokens(request, response);
    } else if (path == "/v1/models" && method == "GET") {
        handleModels(request, response);
    } else if (path.startsWith("/v1/models/") && method == "GET") {
        handleModelById(request, response, QString::fromUtf8(path.mid(11)));
    } else if (path == "/v1/complete" && method == "POST") {
        handleLegacyComplete(request, response);
    } else if (path == "/v1/messages/batches" || path.startsWith("/v1/messages/batches/")) {
        handleBatchNotSupported(response);
    } else if (path == "/v1/files" || path.startsWith("/v1/files/")) {
        handleFilesProxy(request, response, QString::fromUtf8(path));
    }
}

void AnthropicHandler::handleMessages(HttpRequest& request, HttpResponse& response)
{
    QByteArray body = request.getBody();
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        writeAnthropicError(response, 400, "invalid_request_error", "Invalid JSON body");
        return;
    }
    QJsonObject anthropicBody = doc.object();
    bool stream = anthropicBody.value("stream").toBool(false);
    QString model;
    QJsonObject openAiBody = anthropicToOpenAi(anthropicBody, model);
    QString msgId = generateMsgId();

    QUrl url(m_apiBase + "/v1/chat/completions");
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (m_apiKey != "none" && !m_apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
    if (stream)
        req.setRawHeader("Accept", "text/event-stream");

    QNetworkReply* reply = nam()->post(req, QJsonDocument(openAiBody).toJson(QJsonDocument::Compact));

    if (stream) {
        handleStreamingResponse(reply, response, model, msgId);
        return;
    }

    QEventLoop loop; QTimer timeout;
    timeout.setSingleShot(true); timeout.setInterval(120000);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(); loop.exec();

    if (!reply->isFinished()) {
        reply->abort();
        writeAnthropicError(response, 504, "server_error", "Upstream request timed out");
        reply->deleteLater(); return;
    }
    QByteArray respBody = reply->readAll();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->deleteLater();

    if (httpStatus != 200) {
        QJsonDocument errDoc = QJsonDocument::fromJson(respBody);
        QString msg = "Upstream error";
        if (errDoc.isObject())
            msg = errDoc.object()["error"].toObject()["message"].toString();
        if (msg.isEmpty()) msg = QString::fromUtf8(respBody).left(300);
        writeAnthropicError(response, httpStatus, "upstream_error", msg);
        return;
    }
    QJsonDocument openAiDoc = QJsonDocument::fromJson(respBody);
    if (!openAiDoc.isObject()) {
        writeAnthropicError(response, 502, "server_error", "Invalid response from upstream");
        return;
    }
    QJsonObject anthropicResp = openAiToAnthropic(openAiDoc.object(), model);
    anthropicResp["id"] = msgId;
    response.setHeader("Content-Type", "application/json");
    response.setStatus(200, "OK");
    response.write(QJsonDocument(anthropicResp).toJson(QJsonDocument::Compact), true);
}

void AnthropicHandler::handleCountTokens(HttpRequest& request, HttpResponse& response)
{
    QByteArray body = request.getBody();
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        writeAnthropicError(response, 400, "invalid_request_error", "Invalid JSON body");
        return;
    }
    QJsonObject resp;
    resp["input_tokens"] = estimateTokens(doc.object());
    response.setHeader("Content-Type", "application/json");
    response.setStatus(200, "OK");
    response.write(QJsonDocument(resp).toJson(QJsonDocument::Compact), true);
}

void AnthropicHandler::handleModels(HttpRequest& request, HttpResponse& response)
{
    proxyToUpstream(request, response, "/v1/models", "GET");
}

void AnthropicHandler::handleModelById(HttpRequest& request, HttpResponse& response,
                                        const QString& modelId)
{
    proxyToUpstream(request, response, "/v1/models/" + modelId, "GET");
}

void AnthropicHandler::handleBatchNotSupported(HttpResponse& response)
{
    writeAnthropicError(response, 501, "not_supported_error", "Message batches are not supported");
}

void AnthropicHandler::handleFilesProxy(HttpRequest& request, HttpResponse& response,
                                         const QString& subPath)
{
    proxyToUpstream(request, response, subPath, request.getMethod(), request.getBody());
}

void AnthropicHandler::handleLegacyComplete(HttpRequest& request, HttpResponse& response)
{
    QByteArray body = request.getBody();
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        writeAnthropicError(response, 400, "invalid_request_error", "Invalid JSON body");
        return;
    }
    QJsonObject reqObj = doc.object();
    if (!reqObj.contains("model"))
        reqObj["model"] = m_defaultModel;

    QUrl url(m_apiBase + "/v1/completions");
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (m_apiKey != "none" && !m_apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());

    QNetworkReply* reply = nam()->post(req, QJsonDocument(reqObj).toJson(QJsonDocument::Compact));
    QEventLoop loop; QTimer timeout;
    timeout.setSingleShot(true); timeout.setInterval(120000);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(); loop.exec();

    QByteArray respBody = reply->readAll();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray respCt = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
    reply->deleteLater();
    response.setHeader("Content-Type", respCt.isEmpty() ? QByteArray("application/json") : respCt);
    response.setStatus(httpStatus > 0 ? httpStatus : 502, httpStatus == 200 ? "OK" : "Error");
    response.write(respBody, true);
}

void AnthropicHandler::handleStreamingResponse(
    QNetworkReply* reply, HttpResponse& response,
    const QString& model, const QString& msgId)
{
    response.setHeader("Content-Type", "text/event-stream");
    response.setHeader("Cache-Control", "no-cache");
    response.setHeader("X-Accel-Buffering", "no");
    response.setStatus(200, "OK");

    QJsonObject startMsg;
    startMsg["type"] = "message"; startMsg["id"] = msgId; startMsg["model"] = model;
    startMsg["role"] = "assistant"; startMsg["content"] = QJsonArray();
    startMsg["stop_reason"] = QJsonValue(QJsonValue::Null);
    startMsg["stop_sequence"] = QJsonValue(QJsonValue::Null);
    QJsonObject u0; u0["input_tokens"] = 0; u0["output_tokens"] = 0;
    startMsg["usage"] = u0;
    response.write("event: message_start\ndata: " +
        QJsonDocument(startMsg).toJson(QJsonDocument::Compact) + "\n\n", false);

    QJsonObject cbStart; cbStart["type"] = "content_block_start"; cbStart["index"] = 0;
    QJsonObject cbText; cbText["type"] = "text"; cbText["text"] = "";
    cbStart["content_block"] = cbText;
    response.write("event: content_block_start\ndata: " +
        QJsonDocument(cbStart).toJson(QJsonDocument::Compact) + "\n\n", false);
    response.write("event: ping\ndata: {\"type\":\"ping\"}\n\n", false);

    QByteArray buffer;
    QString stopReason = "end_turn";
    int inputTokens = 0, outputTokens = 0;

    auto processBuffer = [&]() {
        while (true) {
            int nl = buffer.indexOf('\n');
            if (nl == -1) break;
            QByteArray line = buffer.left(nl).trimmed();
            buffer = buffer.mid(nl + 1);
            if (!line.startsWith("data:")) continue;
            QByteArray data = line.mid(5).trimmed();
            if (data == "[DONE]") break;
            QJsonDocument d = QJsonDocument::fromJson(data);
            if (!d.isObject()) continue;
            QJsonObject chunk = d.object();
            QJsonArray choices = chunk["choices"].toArray();
            if (!choices.isEmpty()) {
                QJsonObject choice = choices[0].toObject();
                QString text = choice["delta"].toObject()["content"].toString();
                QString fr   = choice["finish_reason"].toString();
                if (!fr.isEmpty() && fr != "null")
                    stopReason = (fr == "length") ? "max_tokens" : "end_turn";
                if (!text.isEmpty()) {
                    QJsonObject cbDelta;
                    cbDelta["type"] = "content_block_delta"; cbDelta["index"] = 0;
                    QJsonObject dObj; dObj["type"] = "text_delta"; dObj["text"] = text;
                    cbDelta["delta"] = dObj;
                    response.write("event: content_block_delta\ndata: " +
                        QJsonDocument(cbDelta).toJson(QJsonDocument::Compact) + "\n\n", false);
                }
            }
            if (chunk.contains("usage") && !chunk["usage"].isNull()) {
                QJsonObject u = chunk["usage"].toObject();
                if (u.contains("prompt_tokens"))     inputTokens  = u["prompt_tokens"].toInt();
                if (u.contains("completion_tokens")) outputTokens = u["completion_tokens"].toInt();
            }
        }
    };

    QEventLoop loop; QTimer timeout;
    timeout.setSingleShot(true); timeout.setInterval(120000);
    QObject::connect(reply, &QNetworkReply::readyRead, [&]() {
        buffer += reply->readAll(); processBuffer(); timeout.start();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(); loop.exec();
    buffer += reply->readAll(); processBuffer();
    reply->deleteLater();

    QJsonObject cbStop; cbStop["type"] = "content_block_stop"; cbStop["index"] = 0;
    response.write("event: content_block_stop\ndata: " +
        QJsonDocument(cbStop).toJson(QJsonDocument::Compact) + "\n\n", false);

    QJsonObject msgDelta; msgDelta["type"] = "message_delta";
    QJsonObject dObj; dObj["stop_reason"] = stopReason; dObj["stop_sequence"] = QJsonValue(QJsonValue::Null);
    msgDelta["delta"] = dObj;
    QJsonObject uDelta; uDelta["output_tokens"] = outputTokens;
    msgDelta["usage"] = uDelta;
    response.write("event: message_delta\ndata: " +
        QJsonDocument(msgDelta).toJson(QJsonDocument::Compact) + "\n\n", false);
    response.write("event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n", false);
    response.write("", true);
}

QJsonObject AnthropicHandler::anthropicToOpenAi(const QJsonObject& body, QString& modelOut)
{
    modelOut = mapModel(body.value("model").toString());
    QJsonObject openAi;
    openAi["model"] = modelOut;
    if (body.value("stream").toBool(false)) openAi["stream"] = true;
    if (body.contains("max_tokens"))    openAi["max_tokens"]  = body["max_tokens"];
    if (body.contains("temperature"))   openAi["temperature"] = body["temperature"];
    if (body.contains("top_p"))         openAi["top_p"]       = body["top_p"];
    if (body.contains("stop_sequences")) openAi["stop"]       = body["stop_sequences"];

    QJsonArray messages;
    QJsonValue sysVal = body.value("system");
    if (sysVal.isString() && !sysVal.toString().isEmpty()) {
        QJsonObject sysMsg; sysMsg["role"] = "system"; sysMsg["content"] = sysVal.toString();
        messages.append(sysMsg);
    } else if (sysVal.isArray()) {
        QString sysText;
        for (const QJsonValue& sv : sysVal.toArray()) {
            QJsonObject sb = sv.toObject();
            if (sb["type"].toString() == "text") sysText += sb["text"].toString();
        }
        if (!sysText.isEmpty()) {
            QJsonObject sysMsg; sysMsg["role"] = "system"; sysMsg["content"] = sysText;
            messages.append(sysMsg);
        }
    }

    for (const QJsonValue& v : body.value("messages").toArray()) {
        QJsonObject msg = v.toObject();
        QJsonObject out;
        out["role"] = msg["role"].toString();
        QJsonValue contentVal = msg["content"];
        if (contentVal.isString()) {
            out["content"] = contentVal.toString();
        } else if (contentVal.isArray()) {
            QJsonArray parts;
            for (const QJsonValue& bv : contentVal.toArray()) {
                QJsonObject block = bv.toObject();
                QString btype = block["type"].toString();
                if (btype == "text") {
                    QJsonObject p; p["type"] = "text"; p["text"] = block["text"].toString();
                    parts.append(p);
                } else if (btype == "image") {
                    QJsonObject src = block["source"].toObject();
                    if (src["type"].toString() == "base64") {
                        QJsonObject imgUrl;
                        imgUrl["url"] = "data:" + src["media_type"].toString() +
                                        ";base64," + src["data"].toString();
                        QJsonObject p; p["type"] = "image_url"; p["image_url"] = imgUrl;
                        parts.append(p);
                    }
                } else if (btype == "tool_result") {
                    QJsonValue rv = block["content"];
                    QString rtext = rv.isString() ? rv.toString() :
                        QJsonDocument(rv.toArray()).toJson(QJsonDocument::Compact);
                    QJsonObject p; p["type"] = "text";
                    p["text"] = "[tool_result id=" + block["tool_use_id"].toString() + "] " + rtext;
                    parts.append(p);
                } else if (btype == "tool_use") {
                    QJsonObject p; p["type"] = "text";
                    p["text"] = "[tool_use id=" + block["id"].toString() +
                                " name=" + block["name"].toString() + "] " +
                                QJsonDocument(block["input"].toObject()).toJson(QJsonDocument::Compact);
                    parts.append(p);
                }
            }
            if (parts.size() == 1 && parts[0].toObject()["type"].toString() == "text")
                out["content"] = parts[0].toObject()["text"].toString();
            else
                out["content"] = parts;
        }
        messages.append(out);
    }
    openAi["messages"] = messages;
    return openAi;
}

QJsonObject AnthropicHandler::openAiToAnthropic(const QJsonObject& r, const QString& model)
{
    QJsonObject out;
    out["type"]  = "message";
    out["role"]  = "assistant";
    out["model"] = model;

    QJsonArray choices = r.value("choices").toArray();
    QString text;
    QString stopReason = "end_turn";
    if (!choices.isEmpty()) {
        QJsonObject choice = choices[0].toObject();
        text = choice["message"].toObject()["content"].toString();
        QString fr = choice["finish_reason"].toString();
        if (fr == "length") stopReason = "max_tokens";
        else if (fr == "tool_calls") stopReason = "tool_use";
    }
    QJsonObject textBlock; textBlock["type"] = "text"; textBlock["text"] = text;
    out["content"]       = QJsonArray{textBlock};
    out["stop_reason"]   = stopReason;
    out["stop_sequence"] = QJsonValue(QJsonValue::Null);

    QJsonObject usage = r.value("usage").toObject();
    QJsonObject u;
    u["input_tokens"]  = usage.value("prompt_tokens").toInt();
    u["output_tokens"] = usage.value("completion_tokens").toInt();
    out["usage"] = u;
    return out;
}

void AnthropicHandler::writeAnthropicError(HttpResponse& response, int statusCode,
                                            const QString& type, const QString& message)
{
    QJsonObject err; err["type"] = type; err["message"] = message;
    QJsonObject body; body["type"] = "error"; body["error"] = err;
    response.setHeader("Content-Type", "application/json");
    response.setStatus(statusCode, "Error");
    response.write(QJsonDocument(body).toJson(QJsonDocument::Compact), true);
}

QString AnthropicHandler::generateMsgId()
{
    return "msg_" + QUuid::createUuid().toString(QUuid::WithoutBraces).replace("-", "").left(24);
}

QString AnthropicHandler::mapModel(const QString& anthropicModel) const
{
    if (!anthropicModel.isEmpty()) return anthropicModel;
    return m_defaultModel;
}

int AnthropicHandler::estimateTokens(const QJsonObject& body) const
{
    int chars = 0;
    auto countStr = [&](const QString& s) { chars += s.length(); };
    QJsonValue sysVal = body.value("system");
    if (sysVal.isString()) countStr(sysVal.toString());
    else if (sysVal.isArray()) {
        for (const QJsonValue& sv : sysVal.toArray())
            if (sv.toObject()["type"].toString() == "text")
                countStr(sv.toObject()["text"].toString());
    }
    for (const QJsonValue& v : body.value("messages").toArray()) {
        QJsonValue c = v.toObject()["content"];
        if (c.isString()) { countStr(c.toString()); }
        else if (c.isArray()) {
            for (const QJsonValue& bv : c.toArray()) {
                QJsonObject block = bv.toObject();
                if (block["type"].toString() == "text") countStr(block["text"].toString());
            }
        }
    }
    return qMax(1, chars / 4);
}





