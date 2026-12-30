// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scripts.h"
#include "pkg/archive.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>

namespace wpe::scene::script {
namespace {
using pkg::Error;

// Only fixed, local filenames relative to an explicitly selected installation.
// These are data files. Never load the Monaco host or a JS engine.
QString localFile(const QString &root,const QString &relative)
{
    if (root.isEmpty()) return {};
    if (root.contains(QChar::Null) || QDir::fromNativeSeparators(root).startsWith("//") ||
        !QFileInfo(root).isDir() || QDir(root).isRoot()) throw Error("Choose a local Wallpaper Engine installation");
    const auto file=QDir(root).absoluteFilePath("ui/dist/monaco/"+relative);
    if (!QFileInfo::exists(file)) return {};
    QFile f(file);
    pkg::openAssetInput(f);
    if (f.size()<=0 || f.size()>1024*1024) throw Error("Unexpected SceneScript support file size");
    const auto bytes=f.read(1024*1024+1);
    if (bytes.size()!=f.size() || bytes.contains('\0')) throw Error("Cannot read SceneScript support file");
    QStringDecoder decoder(QStringDecoder::Utf8,QStringConverter::Flag::Stateless);
    const QString text=decoder.decode(bytes);
    if (decoder.hasError()) throw Error("Invalid UTF-8 in SceneScript support file");
    return text;
}
} // namespace

Symbols::Symbols(const QString &installation)
{
    const auto declaration=localFile(installation,"autocomplete/lib.sceneScript.d.ts");
    if (declaration.isEmpty()) return;
    const QRegularExpression versionPattern(R"(VERSION\s+([0-9.]+))");
    version=versionPattern.match(declaration.left(512)).captured(1);
    // Parse simple declarations only. Ignore arbitrary prose, markup, imports,
    // and nested types. Nothing outside this file is resolved.
    const QRegularExpression header(R"(^(?:interface|class)\s+([A-Za-z_]\w*)(?:\s+extends\s+([\w,\s]+))?\s*\{)");
    const QRegularExpression global(R"(^declare\s+(?:let|const|var)\s+(\w+)\s*:\s*(\w+))");
    const QRegularExpression member(R"(^(?:(?:readonly|static|public)\s+)*([A-Za-z_]\w*)\s*[?(:])");
    QString scope;
    bool comment=false;
    int entries=0;
    const auto lines=declaration.split('\n');
    for (auto line : lines) {
        line=line.trimmed();
        if (line.startsWith("/*")) comment=true;
        if (comment) { if (line.contains("*/")) comment=false; continue; }
        if (line.isEmpty() || line.startsWith("//") || line.size()>1024) continue;
        if (line.startsWith('}')) { scope.clear(); continue; }
        if (const auto m=header.match(line);m.hasMatch()) {
            scope=m.captured(1);
            for (const auto &base : m.captured(2).split(',',Qt::SkipEmptyParts))
                bases[scope].append(base.trimmed());
            ++entries;
        } else if (const auto m=global.match(line);m.hasMatch()) {
            globals.insert(m.captured(1),m.captured(2));
            ++entries;
        } else if (!scope.isEmpty()) {
            const auto m=member.match(line);
            if (m.hasMatch()) {
                members[scope].insert(m.captured(1),line.section("//",0,0).simplified().left(220));
                ++entries;
            }
        }
        if (entries>4096) throw Error("SceneScript declaration limit exceeded");
    }
}

QJsonObject Symbols::complete(const QString &prefix,const QJsonObject &inputs,
                              const QJsonArray &declarations) const
{
    if (prefix.size()>256 || prefix.contains(QChar::Null)) throw Error("Invalid completion prefix");
    const auto dot=prefix.lastIndexOf('.');
    const auto owner=dot<0 ? QString() : prefix.left(dot);
    const auto part=prefix.mid(dot+1);
    QJsonArray suggestions;
    QMap<QString,QPair<QString,QString>> candidates;
    if (owner.isEmpty()) {
        for (auto i=globals.constBegin();i!=globals.constEnd();++i)
            candidates.insert(i.key(),{"engine",i.value()});
        for (const auto &s : members.keys())
            if (s.startsWith("Vec") || s.startsWith("Mat"))
                candidates.insert(s,{"engine",s});
        for (const auto &k : {"export","function","return","const","let","if","else","true","false","new","import","from",
                              "for","while","switch","case","break","continue","try","catch","throw","typeof","null","undefined"})
            candidates.insert(k,{"keyword",{}});
        for (const auto &v : declarations) {
            const auto row=v.toObject();
            candidates.insert(row.value("name").toString(),{"local",row.value("kind").toString()});
        }
        if (!inputs.isEmpty()) candidates.insert("scriptProperties",{"input",{}});
    } else if (owner=="scriptProperties" || owner=="engine.userProperties") {
        static const QRegularExpression simple(R"(^[A-Za-z_$][\w$]*$)");
        for (auto i=inputs.constBegin();i!=inputs.constEnd();++i)
            if (simple.match(i.key()).hasMatch()) candidates.insert(i.key(),{"input",{}});
    } else {
        QStringList queue{globals.value(owner,owner)};
        QSet<QString> seen;
        while (!queue.isEmpty()) {
            const auto type=queue.takeFirst();
            if (seen.contains(type)) continue;
            seen.insert(type);
            queue+=bases.value(type);
            const auto group=members.value(type);
            for (auto k=group.constBegin();k!=group.constEnd();++k)
                if (!candidates.contains(k.key())) candidates.insert(k.key(),{"engine",k.value()});
        }
    }
    for (auto i=candidates.constBegin();i!=candidates.constEnd();++i) {
        if (i.key().isEmpty() || !i.key().startsWith(part,Qt::CaseInsensitive)) continue;
        suggestions.append(QJsonObject{{"name",i.key()},{"kind",i.value().first},{"detail",i.value().second}});
    }
    return {{"engine",installed()},{"version",version},{"prefix",part},{"items",suggestions}};
}

QJsonArray templates(const QString &installation)
{
    QJsonArray items;
    const auto add=[&](const QString &key,const QString &title,const QString &target,const QString &source,bool native) {
        items.append(QJsonObject{{"key",key},{"name",title},{"target",target},{"source",source},{"engine",native}});
    };
    add("update","逐帧返回原值",{},"'use strict';\n\nexport function update(value) {\n    return value;\n}\n",false);
    add("init","初始化",{},"'use strict';\n\nexport function init(value) {\n    return value;\n}\n",false);
    struct Example { const char *key,*title,*path; };
    static const Example examples[]={
        {"angles_rotation","旋转","/angles"},{"angles_rotation_pivot","绕支点旋转","/angles"},
        {"factor_audio_response","音频响应","number"},{"flicker_value","数值闪烁","number"},
        {"layer_click_to_play","点击播放","/visible"},{"origin_drag_drop","拖放","/origin"},
        {"origin_reflect","反弹","/origin"},{"project_attachment","附着位置","/origin"},
        {"project_attachment_angle","附着角度","/angles"},{"vec3_color_rainbow","彩虹色","/color"}};
    for (const auto &item : examples) {
        const auto source=localFile(installation,"snippets/script_"+QString(item.key)+".js");
        if (!source.isEmpty() && source.size()<=MaxUnits) add(item.key,item.title,item.path,source,true);
    }
    return items;
}
} // namespace wpe::scene::script
