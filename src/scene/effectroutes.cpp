// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effects.h"

#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace wpe::scene {
using pkg::Error;

QJsonObject effectDefinition(const QByteArray &bytes,const QString &label)
{
    const auto parsed=QJsonDocument::fromJson(bytes);
    if (parsed.isObject() && bytes.isValidUtf8()) return parsed.object();
    // The stock fluid effect has a trailing comma. Parse a private copy and
    // keep original bytes for export, including comments embedded in strings.
    QByteArray copy=bytes;
    bool quoted=false;
    char prior=0;
    for (qsizetype i=0;i<copy.size();++i) {
        const auto ch=copy.at(i);
        if (quoted) {
            if (ch=='\\') ++i;
            else if (ch=='"') quoted=false;
            continue;
        }
        if (ch=='"') quoted=true;
        if (ch==' ' || ch=='\t' || ch=='\n' || ch=='\r') continue;
        if (ch==',' && prior && prior!='{' && prior!='[' && prior!=',') {
            auto j=i+1;
            while (j<copy.size() && QByteArrayLiteral(" \t\r\n").contains(copy[j])) ++j;
            if (j<copy.size() && (copy[j]==']' || copy[j]=='}')) copy[i]=' ';
        }
        prior=ch;
    }
    return json::object(copy,label);
}

QJsonArray effectRoutes(const QJsonObject &definition,bool history)
{
    const auto check=[](bool ok,const QString &why) { if (!ok) throw Error(why); };
    const auto fbo=definition.value("fbos"),raw=definition.value("passes");
    check(fbo.isUndefined() || fbo.isArray(),"Expected a render target list");
    const auto targets=fbo.toArray(),passes=raw.toArray();
    check(!passes.isEmpty() && passes.size()<=64 && targets.size()<=32,"Invalid number of effect passes or targets");
    QSet<QString> available,written,read;
    static const QRegularExpression name(R"(^_rt_[A-Za-z0-9_]{1,100}$)");
    for (const auto &v : targets) {
        const auto item=v.toObject();
        const auto key=item.value("name").toString();
        check(name.match(key).hasMatch() && !available.contains(key),"Invalid or duplicate render target: "+key);
        for (const auto &field : {"scale","fit"}) {
            auto size=item.value(field);
            if (!size.isUndefined()) check(size.isDouble() && size.toDouble()>0 && size.toDouble()<=8192,
                                           "Invalid render target resolution: "+key);
        }
        available.insert(key);
    }

    QJsonArray rows;
    int outputs=0;
    for (qsizetype i=0;i<passes.size();++i) {
        const auto pass=passes[i].toObject();
        const auto target=pass.value("target").toString();
        const auto command=pass.value("command").toString();
        const auto material=pass.value("material").toString();
        const auto bind=pass.value("bind");
        check(!pass.contains("target") || available.contains(target),"Unknown render target: "+target);
        check((!material.isEmpty() && !pass.contains("command")) ||
              (!pass.contains("material") && (command=="copy" || command=="swap") && !target.isEmpty()),
              "Expected a material, copy or swap pass");
        check(bind.isUndefined() || bind.isArray(),"Expected texture bindings");
        QSet<int> slotsUsed;
        QJsonArray inputs;
        auto add=[&](int index,const QString &source,const QJsonObject &data) {
            check(index>=0 && index<16 && !slotsUsed.contains(index),"Invalid or duplicate effect input slot");
            slotsUsed.insert(index);
            check(source=="previous" || available.contains(source),"Unresolved effect input: "+source);
            check(source!=target,"Effect cannot read and write the same render target: "+source);
            const bool prior=source!="previous" && !written.contains(source);
            check(!prior || history,"Effect input is read before its first write: "+source);
            if (source!="previous") read.insert(source);
            auto item=data;
            item.insert("index",index);
            item.insert("name",source);
            item.insert("history",prior);
            inputs.append(item);
        };
        if (!command.isEmpty()) {
            check(bind.isUndefined() && available.contains(pass.value("source").toString()),"Invalid command input");
            add(0,pass.value("source").toString(),{});
            if (command=="swap") written.insert(pass.value("source").toString());
        } else {
            for (const auto &v : bind.toArray()) {
                const auto input=v.toObject();
                add(input.value("index").toInt(-1),input.value("name").toString(),input);
            }
            if (!slotsUsed.contains(0)) add(0,"previous",{{"implicit",true}});
        }
        if (!target.isEmpty()) written.insert(target);
        else if (!pass.value("compose").toBool()) ++outputs;
        QJsonObject row=pass;
        row.insert("index",i);
        row.insert("inputs",inputs);
        rows.append(row);
    }
    check(outputs==1,"Effect must have one final output");
    for (const auto &key : available) {
        check(written.contains(key),"Unused or unwritten render target: "+key);
        check(read.contains(key) || history,"Render target never used: "+key);
    }
    return rows;
}
} // namespace wpe::scene
