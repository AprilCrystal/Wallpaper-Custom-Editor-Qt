// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "pkg/archive.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

using namespace wpe::pkg;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    QTextStream out(stdout), err(stderr);
    const auto command = args.value(1);
    try {
        if (command == "list" && args.size() == 3) {
            const Archive archive(args[2]);
            QJsonArray entries;
            for (const auto &entry : archive.entries())
                entries.append(QJsonObject{{"path", entry.path}, {"offset", qint64(entry.offset)},
                                           {"size", qint64(entry.size)}});
            const QJsonObject index{{"version", archive.version()}, {"dataStart", archive.dataStart()},
                                    {"entries", entries}};
            out << QString::fromUtf8(QJsonDocument(index).toJson());
        } else if (command == "extract" && args.size() == 5) {
            Archive(args[2]).extract(args[3], args[4]);
        } else if (command == "unpack" && args.size() == 4) {
            Archive archive(args[2]);
            archive.unpack(args[3]);
            out << "Unpacked " << archive.entries().size() << " entries to " << args[3] << '\n';
        } else if (command == "pack" && args.size() == 4) {
            pack(args[2], args[3]);
            out << "Packed " << args[3] << '\n';
        } else {
            out << "wpe-pkg list <input.pkg>\n"
                   "wpe-pkg extract <input.pkg> <entry> <new-file>\n"
                   "wpe-pkg unpack <input.pkg> <new-workspace>\n"
                   "wpe-pkg pack <workspace> <new.pkg>\n";
            return command == "--help" || command == "-h" ? 0 : 2;
        }
        return 0;
    } catch (const Error &e) {
        err << "wpe-pkg: " << QString::fromUtf8(e.what()) << '\n';
        return 1;
    }
}
