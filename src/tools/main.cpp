// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "tools.h"

#include <QApplication>
#include <QDir>
#include <QJsonDocument>
#include <iostream>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using namespace wpe;
using pkg::Error;

QByteArray jsonInput(const QString &path)
{
    QFile file(path);
    const bool opened = path == "-" ? file.open(stdin, QIODevice::ReadOnly) : file.open(QIODevice::ReadOnly);
    if (!opened)
        throw Error(file.errorString());
    return file.readAll();
}

void print(const QJsonObject &obj)
{
    std::cout << QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString() << std::endl;
}

QJsonObject invoke(Tools &tools, const QJsonObject &request)
{
    if (request.contains("arguments") && !request.value("arguments").isObject())
        throw Error("Expected object arguments");
    return tools.call(request.value("name").toString(), request.value("arguments").toObject());
}

int run(QStringList args)
{
    if (args.isEmpty() || args.first() == "--help" || args.first() == "-h") {
        std::cout << "wpe-tools tools\n"
                     "wpe-tools [--open <pkg-or-project-or-workspace>] <tool> [<json-arguments>|@file] ...\n"
                     "wpe-tools run <batch.json|->\n"
                     "wpe-tools session     (one JSON {name,arguments} per line)\n"
                     "wpe-tools mcp [--root <workspace>] [--read-root <directory>] ... [--player <absolute-exe-path>]\n"
                     "Native preview runs trusted scene scripts and can play audio. MCP native_start and script_watch are disabled\n"
                     "unless the operator supplies --player for wallpaper64.exe or wallpaper32.exe.\n";
        return args.isEmpty() ? 2 : 0;
    }
    if (args.first() == "mcp") {
        args.removeFirst();
        QString root = QDir::currentPath();
        QStringList readRoots;
        QString player;
        while (!args.isEmpty()) {
            const auto flag = args.takeFirst();
            if (args.isEmpty())
                throw Error("Missing value after " + flag);
            if (flag == "--root")
                root = args.takeFirst();
            else if (flag == "--read-root")
                readRoots.append(args.takeFirst());
            else if (flag == "--player") {
                if (!player.isEmpty() || args.first().isEmpty()) throw Error("Specify --player once with a full path");
                player = args.takeFirst();
            } else
                throw Error("Unsupported MCP option: " + flag);
        }
        Tools tools(root, readRoots, player);
        return serveMcp(tools);
    }

    Tools tools;
    if (args == QStringList{"tools"}) {
        print({{"tools", tools.list()}});
    } else if (args == QStringList{"session"}) {
        std::string line;
        while (tools.readLine(line)) {
            try {
                const auto request = scene::json::object(QByteArray::fromStdString(line), "request");
                print({{"result", invoke(tools, request)}});
            } catch (const Error &e) {
                print({{"error", QString::fromUtf8(e.what())}});
            }
        }
    } else if (args.first() == "run" && args.size() == 2) {
        const auto requests = QJsonDocument::fromJson(jsonInput(args[1]));
        if (!requests.isArray() || requests.array().isEmpty())
            throw Error("Expected a nonempty array of tool calls");
        for (const auto &entry : requests.array())
            print(invoke(tools, entry.toObject()));
    } else {
        if (args.first() == "--open") {
            if (args.size() < 3)
                throw Error("Expected --open <package> <tool>");
            tools.call("scene_open", {{"input", args[1]}});
            args.remove(0, 2);
        }
        while (!args.isEmpty()) {
            const auto name = args.takeFirst();
            QJsonObject input;
            if (!args.isEmpty() && (args.first().trimmed().startsWith('{') || args.first().startsWith('@'))) {
                const auto arg = args.takeFirst();
                input = scene::json::object(arg.startsWith('@') ? jsonInput(arg.mid(1)) : arg.toUtf8(), "arguments");
            }
            print(tools.call(name, input));
        }
    }
    return 0;
}
} // namespace

int main(int argc, char **argv)
{
#if defined(Q_OS_LINUX)
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
        && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    try {
        return run(app.arguments().mid(1));
    } catch (const wpe::pkg::Error &e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
