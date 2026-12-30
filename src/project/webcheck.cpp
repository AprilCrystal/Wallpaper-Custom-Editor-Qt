// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "web.h"
#include "websyntax.h"
#include "pkg/archive.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

namespace wpe::project::web {
namespace {
constexpr int MaxRows=8192;
struct Target {
    QString state,path;
};

QString key(const QString &path)
{
    return path.normalized(QString::NormalizationForm_C).toCaseFolded();
}

QString withoutQuery(const QString &raw)
{
    return raw.section('#',0,0).section('?',0,0);
}

// Resolve into the project's in-memory index. Never probe the host file
// system, start a browser, dereference a URL or fetch an unknown scheme.
Target resolve(const Target &context,const Reference &ref,bool base=false)
{
    if (ref.runtime) return {"runtime",{}};
    const auto raw=ref.value;
    if (raw.startsWith('#') || raw.startsWith('?')) return {"fragment",{}};
    if (raw.startsWith("data:",Qt::CaseInsensitive)) return {"embedded",{}};
    if (raw.startsWith("blob:",Qt::CaseInsensitive) || raw.startsWith("javascript:",Qt::CaseInsensitive))
        return {"runtime",{}};
    static const QRegularExpression remote(R"(^(?:https?:|wss?:|ftp:|//))",QRegularExpression::CaseInsensitiveOption);
    if (remote.match(raw).hasMatch()) return {"external",{}};
    static const QRegularExpression scheme(R"(^[A-Za-z][A-Za-z0-9+.-]*:)");
    if (scheme.match(raw).hasMatch()) return {"outside",{}};
    if (context.state!="local") return {context.state,{}};
    if ((ref.kind=="js.module" || ref.kind=="js.import") && !raw.startsWith('.') && !raw.startsWith('/'))
        return {"runtime",{}}; // bare module IDs can be resolved by a page import map
    auto relative=withoutQuery(raw);
    if (relative.contains('%')) {
        static const QRegularExpression invalid(R"(%(?![a-fA-F0-9]{2}))");
        if (invalid.match(relative).hasMatch()) return {"invalid",{}};
        const auto decoded=QByteArray::fromPercentEncoding(relative.toUtf8());
        if (!decoded.isValidUtf8()) return {"invalid",{}};
        relative=QString::fromUtf8(decoded);
    }
    relative.replace('\\','/');
    if (relative.isEmpty() || relative.startsWith('/') || relative.contains(':') ||
        relative.contains(QChar::Null)) return {"outside",{}};
    auto parts=context.path.split('/');
    parts.removeLast(); // containing file or trailing slash of a <base> directory
    for (const auto &part : relative.split('/')) {
        if (part.isEmpty() || part==".") continue;
        if (part=="..") {
            if (parts.isEmpty()) return {"outside",{}};
            parts.removeLast();
        } else parts.append(part);
    }
    auto path=parts.join('/');
    if (!path.isEmpty()) {
        try { pkg::checkRelativePaths({path}); }
        catch (const pkg::Error &) { return {"invalid",{}}; }
    }
    if (base && !path.isEmpty() && (relative.endsWith('/') || relative.endsWith("/.") ||
            relative.endsWith("/..") || relative=="." || relative==".."))
        path+='/';
    return {"local",path};
}

struct Check {
    const Assets &assets;
    QHash<QString,QString> index;
    QSet<QString> queued;
    QList<QPair<QString,Target>> work;
    QJsonArray links,problems;
    QMap<QString,int> totals;
    int incomplete=0,syntax=0,inspected=0;
    qint64 bytes=0;
    QElapsedTimer timer;
    bool limited=false;

    explicit Check(const Assets &source) : assets(source)
    {
        for (auto it=assets.cbegin();it!=assets.cend();++it) index.insert(key(it.key()),it.key());
    }

    void enqueue(const QString &path,const Target &page)
    {
        if (queued.contains(path)) return;
        queued.insert(path);
        work.emplaceBack(path,page);
    }

    void skip(const QString &path,const QString &code)
    {
        ++incomplete;
        if (problems.size()<MaxRows)
            problems.append(QJsonObject{{"source",path},{"code",code},{"severity","note"}});
    }

    void follow(const QString &source,const Reference &ref,const Target &target,const Target &page)
    {
        const bool base=ref.kind=="base";
        auto state=target.state;
        QString path=target.path;
        if (state=="local") {
            if (base) state="base";
            else if (assets.contains(path)) enqueue(path,page);
            else if (index.contains(key(path))) {
                state="case";
                path=index.value(key(path));
                enqueue(path,page);
            } else state=ref.kind.startsWith("a.") ? "navigation" : "missing";
        }
        ++totals[state];
        QJsonObject row{{"source",source},{"line",ref.line},{"column",ref.column},{"start",ref.start},
                        {"kind",ref.kind},{"state",state}};
        if (!path.isEmpty()) row.insert("path",path);
        if (state=="external") {
            const auto url=QUrl::fromEncoded(ref.value.toUtf8());
            if (!url.host().isEmpty()) row.insert("host",url.host().left(256));
        }
        links.append(row);
    }

    void file(const QString &path,Target page)
    {
        const auto lang=language(path);
        if (lang!="html" && lang!="css" && lang!="javascript" && lang!="json") return;
        const auto &data=assets.constFind(path).value();
        if (data.size()>MaxSyntax*3 || (bytes+=data.size())>16*1024*1024) {
            skip(path,"size-limit");
            return;
        }
        if (data.contains('\0') || !data.isValidUtf8()) { skip(path,"encoding"); return; }
        auto text=QString::fromUtf8(data);
        text.replace("\r\n","\n").replace('\r','\n');
        if (text.size()>MaxSyntax) { skip(path,"size-limit"); return; }
        const auto report=inspect(lang,text,false);
        ++inspected;
        if (report.incomplete) skip(path,"analysis-limit");
        for (const auto &v : report.diagnostics) {
            auto issue=v.toObject();
            issue.insert("source",path);
            issue.insert("code","syntax");
            ++syntax;
            if (problems.size()<MaxRows) problems.append(issue);
        }
        Target base{"local",path};
        if (lang=="html") {
            for (const auto &ref : report.references) {
                if (ref.kind!="base") continue;
                auto target=resolve(base,ref,true);
                if (target.state!="fragment") base=target;
                break;
            }
            page=base;
        }
        for (const auto &ref : report.references) {
            if (links.size()>=MaxRows) { limited=true; return; }
            const auto target=ref.kind=="base" ? resolve({"local",path},ref,true) :
                resolve(ref.documentRelative ? page : base,ref);
            follow(path,ref,target,page);
        }
    }

    QJsonObject run(const QString &entry)
    {
        timer.start();
        enqueue(entry,{"local",entry});
        while (!work.isEmpty()) {
            if (timer.elapsed()>5000 || limited) { limited=true; break; }
            const auto [path,page]=work.takeFirst();
            file(path,page);
        }
        QJsonObject counts;
        for (const auto *code : {"local","missing","case","outside","invalid","external","runtime","embedded",
                                  "base","fragment","navigation"}) counts.insert(code,totals.value(code));
        QJsonArray notLinked;
        for (auto it=assets.cbegin();it!=assets.cend();++it)
            if (!queued.contains(it.key())) notLinked.append(it.key());
        const int blocked=totals.value("outside")+totals.value("invalid");
        return {{"entry",entry},{"links",links},{"counts",counts},{"inspected",inspected},
                {"blocked",blocked},{"syntaxErrors",syntax},{"skipped",incomplete},
                {"limited",limited},{"issues",problems},{"notStaticallyLinked",notLinked}};
    }
};
} // namespace

QJsonObject check(const Assets &assets,const QString &entry)
{
    return Check(assets).run(entry);
}
} // namespace wpe::project::web
