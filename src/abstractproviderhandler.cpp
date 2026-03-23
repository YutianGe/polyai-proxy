#include "abstractproviderhandler.h"
#include <QNetworkRequest>
#include <QEventLoop>
#include <QTimer>

using namespace stefanfrings;

AbstractProviderHandler::AbstractProviderHandler(QSettings* settings, QObject* parent)
    : QObject(parent)
{
    m_apiKey       = settings->value("openai/api_key",       "none").toString();
    m_apiBase      = settings->value("openai/api_base",      "http://localhost:11434").toString();
    m_defaultModel = settings->value("openai/default_model", "qwen2.5-72b-instruct").toString();
}

QNetworkAccessManager* AbstractProviderHandler::nam()
{
    if (!m_namStorage.hasLocalData())
        m_namStorage.setLocalData(new QNetworkAccessManager());
    return m_namStorage.localData();
}

void AbstractProviderHandler::proxyToUpstream(
    HttpRequest& request, HttpResponse& response,
    const QString& upstreamPath, const QByteArray& method, const QByteArray& body)
{
    QUrl url(m_apiBase + upstreamPath);
    QNetworkRequest req(url);
    if (m_apiKey != "none" && !m_apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
    QByteArray ct = request.getHeader("content-type");
    if (!ct.isEmpty())
        req.setHeader(QNetworkRequest::ContentTypeHeader, ct);

    QNetworkReply* reply = nullptr;
    if (method == "GET")
        reply = nam()->get(req);
    else if (method == "DELETE")
        reply = nam()->deleteResource(req);
    else
        reply = nam()->post(req, body);

    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    timeout.setInterval(30000);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start();
    loop.exec();

    QByteArray respBody = reply->readAll();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray respCt = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
    reply->deleteLater();

    if (httpStatus <= 0) httpStatus = 502;
    response.setHeader("Content-Type", respCt.isEmpty() ? QByteArray("application/json") : respCt);
    response.setStatus(httpStatus, httpStatus == 200 ? "OK" : "Error");
    response.write(respBody, true);
}
