// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "shaderdiagnostics.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace wpe {
namespace {
bool usable(const QFileInfo &info)
{
    return info.isFile() && !info.isSymLink() && !info.isJunction() &&
           info.absoluteFilePath().compare(info.canonicalFilePath(),Qt::CaseInsensitive)==0;
}
} // namespace

void ShaderDiagnostics::arm(const QJsonValue &scene,const QString &log)
{
    *this=ShaderDiagnostics{};
    static const QRegularExpression family(R"(\Aeffects/(wpe_[a-f0-9]{24})/effect\.json\z)");
    for (const auto &obj : scene.toObject().value("objects").toArray()) {
        for (const auto &fx : obj.toObject().value("effects").toArray()) {
            const auto m=family.match(fx.toObject().value("file").toString());
            if (m.hasMatch()) shaders.insert(m.captured(1));
        }
    }
    if (shaders.isEmpty()) return;
    const QFileInfo file(log);
    if (!usable(file)) return;
    offset=file.size();
    path=file.absoluteFilePath();
    age.start();
}

QString ShaderDiagnostics::error()
{
    constexpr qint64 limit=256*1024;
    if (!issue.isEmpty() || path.isEmpty() || read>=limit || age.elapsed()>20000) return issue;
    if (checked>=0 && age.elapsed()-checked<150) return {};
    checked=age.elapsed();
    const QFileInfo info(path);
    if (!usable(info) || info.size()<offset) { path.clear(); return {}; }
    if (info.size()==offset) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(offset)) return {};
    const auto data=file.read(limit-read);
    offset+=data.size();
    read+=data.size();
    pending+=data;
    const auto last=pending.lastIndexOf('\n');
    if (last<0) return {};
    const auto lines=QString::fromUtf8(pending.first(last+1));
    pending.remove(0,last+1);
    static const QRegularExpression actual(
        R"(shaders[/\\]effects[/\\](wpe_[a-f0-9]{24})_([a-z][a-z0-9_]{0,23})\.(frag|vert)\((\d{1,6}),[\d-]+\):\s*error\s+([A-Za-z]\d{3,6})\b)",
        QRegularExpression::CaseInsensitiveOption);
    auto results=actual.globalMatch(lines);
    while (results.hasNext()) {
        const auto match=results.next();
        if (!shaders.contains(match.captured(1).toLower())) continue;
        issue=QString("Wallpaper Engine shader error %1, pass %2.%3, generated line %4")
              .arg(match.captured(5),match.captured(2),match.captured(3),match.captured(4));
        return issue;
    }
    return {};
}
} // namespace wpe
