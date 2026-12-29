// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "tools.h"

#include <QJsonDocument>
#include <iostream>

namespace wpe {
namespace {
using Object = QJsonObject;

Object error(const QJsonValue &id, int code, const QString &message)
{
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", Object{{"code", code}, {"message", message}}}};
}

Object callResult(const QString &content, bool failed)
{
    const Object text{{"type", "text"}, {"text", content}};
    return {{"content", QJsonArray{text}}, {"isError", failed}};
}

class Protocol {
public:
    explicit Protocol(Tools &tools) : tools(tools) {}

    Object process(const QByteArray &line)
    {
        QJsonParseError parse;
        const auto doc = QJsonDocument::fromJson(line, &parse);
        if (parse.error != QJsonParseError::NoError)
            return error(QJsonValue::Null, -32700, "Invalid JSON");
        const auto request = doc.object();
        const auto method = request.value("method").toString();
        auto id = request.value("id");
        if (request.value("jsonrpc") != "2.0" || method.isEmpty()
            || !(id.isUndefined() || id.isString() || id.isDouble()))
            return error(QJsonValue::Null, -32600, "Invalid request");

        if (id.isUndefined()) {
            if (method == "notifications/initialized" && phase == Initializing)
                phase = Ready;
            return {}; // JSON-RPC notifications never receive a reply.
        }
        const auto ok = [id](const Object &result) -> Object {
            return {{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
        };
        if (method == "ping")
            return ok({});
        if (request.contains("params") && !request.value("params").isObject())
            return error(id, -32602, "Expected object parameters");
        const Object params = request.value("params").toObject();
        if (method == "initialize") {
            if (phase != Starting)
                return error(id, -32600, "Already initialized");
            const auto requested = params.value("protocolVersion").toString();
            if (requested.isEmpty() || !params.value("clientInfo").isObject() || !params.value("capabilities").isObject())
                return error(id, -32602, "Invalid initialize parameters");
            const QStringList supported{"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
            version = supported.contains(requested) ? requested : supported.first();
            phase = Initializing;
            return ok({{"protocolVersion", version},
                       {"capabilities", Object{{"tools", Object{{"listChanged", false}}}}},
                       {"serverInfo", Object{{"name", "wpe-tools"}, {"version", WPE_VERSION}}}});
        }
        if (phase != Ready)
            return error(id, -32002, "Initialize the MCP session first");
        if (method == "tools/list")
            return ok({{"tools", Tools::list()}});
        if (method != "tools/call")
            return error(id, -32601, "Method not found");
        const auto name = params.value("name").toString();
        if (name.isEmpty() || (params.contains("arguments") && !params.value("arguments").isObject()))
            return error(id, -32602, "Expected a tool name and object arguments");
        try {
            Object result = tools.call(name, params.value("arguments").toObject());
            const auto png = result.take("pngBase64");
            auto body = callResult(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)), false);
            if (png.isString()) {
                auto content = body.value("content").toArray();
                content.append(Object{{"type", "image"}, {"mimeType", "image/png"}, {"data", png}});
                body.insert("content", content);
            }
            if (version >= "2025-06-18")
                body.insert("structuredContent", result);
            return ok(body);
        } catch (const pkg::Error &e) {
            return ok(callResult(QString::fromUtf8(e.what()), true));
        }
    }
private:
    Tools &tools;
    QString version;
    enum { Starting, Initializing, Ready } phase = Starting;
};
} // namespace

int serveMcp(Tools &tools)
{
    Protocol protocol(tools);
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto response = protocol.process(QByteArray::fromStdString(line));
        if (!response.isEmpty())
            std::cout << QJsonDocument(response).toJson(QJsonDocument::Compact).toStdString() << std::endl;
    }
    return 0;
}
} // namespace wpe
