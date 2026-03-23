#include "claudeproxyhandler.h"
#include "anthropichandler.h"
#include "geminihandler.h"
#include "bedrockhandler.h"
#include "azurehandler.h"
#include <QDebug>

using namespace stefanfrings;

ClaudeProxyHandler::ClaudeProxyHandler(QSettings* settings, QObject* parent)
    : HttpRequestHandler(parent)
{
    m_handlers << new AnthropicHandler(settings, this)
               << new GeminiHandler(settings, this)
               << new BedrockHandler(settings, this)
               << new AzureHandler(settings, this);

    QString apiBase  = settings->value("openai/api_base",  "http://localhost:11434").toString();
    QString defModel = settings->value("openai/default_model", "qwen2.5-72b-instruct").toString();
    qInfo() << "[proxy] OpenAI backend:" << apiBase;
    qInfo() << "[proxy] Default model :" << defModel;
}

void ClaudeProxyHandler::service(HttpRequest& request, HttpResponse& response)
{
    QByteArray path   = request.getPath();
    QByteArray method = request.getMethod();

    response.setHeader("Access-Control-Allow-Origin", "*");
    response.setHeader("Access-Control-Allow-Headers",
        "Content-Type, Authorization, x-api-key, anthropic-version, anthropic-beta, api-key");
    response.setHeader("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");

    if (method == "OPTIONS") {
        response.setStatus(204, "No Content");
        response.write("", true);
        return;
    }

    for (AbstractProviderHandler* h : m_handlers) {
        if (h->canHandle(method, path)) {
            h->handle(request, response);
            return;
        }
    }

    handleNotFound(response);
}

void ClaudeProxyHandler::handleNotFound(HttpResponse& response)
{
    response.setHeader("Content-Type", "application/json");
    response.setStatus(404, "Not Found");
    response.write("{\"error\":{\"message\":\"Unknown endpoint\"}}", true);
}
