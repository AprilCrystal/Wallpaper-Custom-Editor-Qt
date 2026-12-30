// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "web.h"
#include "pkg/archive.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QSet>
#include <algorithm>

namespace wpe::project::web {
using pkg::Error;
namespace {
const QByteArray bom=QByteArray::fromHex("efbbbf");
const QString descriptor="project.json";

bool supported(const QString &path)
{
    // A Web project is the selected directory, not just the static link
    // graph. Preserve runtime assets without scooping up arbitrary neighbors.
    static const QSet<QString> suffixes{
        "html","htm","js","mjs","css","json","svg","xml","glsl","frag","vert","txt","webmanifest",
        "jpg","jpeg","png","webp","avif","gif","ico","bmp","apng","dds","tga","hdr","exr","ktx","ktx2",
        "ttf","otf","woff","woff2","eot","mp4","m4v","webm","ogv","ogg","wav","flac","mp3","aac","m4a",
        "opus","vtt","wasm","bin","glb","gltf","obj","mtl","fbx","atlas","csv","data","svgz"};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

void index(const QDir &here,const QString &prefix,Library &library,int depth,int &remaining,qint64 &bytes)
{
    if (depth>32) throw Error("Web project directories are too deep");
    pkg::checkInputDirectory(here.absolutePath());
    if (!here.isReadable()) throw Error("Unreadable Web resource directory");
    const auto children=here.entryInfoList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,
                                           QDir::Name|QDir::IgnoreCase);
    for (const auto &info : children) {
        if (--remaining<0) throw Error("Too many files or directories in Web project");
        const auto name=info.fileName();
        if (!depth && name.compare(descriptor,Qt::CaseInsensitive)==0) continue;
        if (info.isSymLink() || info.isJunction()) throw Error("Linked Web asset: "+name);
        if (name.startsWith('.') || info.isHidden() ||
            (info.isDir() && (name=="node_modules" || name=="__MACOSX"))) {
            ++library.omitted;
            continue;
        }
        const auto key=prefix+name;
        if (info.isDir()) {
            index(QDir(info.absoluteFilePath()),key+'/',library,depth+1,remaining,bytes);
            continue;
        }
        if (!info.isFile()) throw Error("Expected regular file in Web project: "+key);
        if (!supported(key)) {
            ++library.omitted;
            continue;
        }
        checkedPath(key);
        if (info.size()>MaxBytes-bytes || library.assets.size()>=MaxFiles)
            throw Error("Web project exceeds 256 MiB or 4096 assets");
        QByteArray data;
        try { data=importFile(info.absoluteFilePath()); }
        catch (const Error &e) {
            // Keep diagnostics relative to the selected project across CLI,
            // MCP read roots and locally staged native snapshots.
            throw Error(QString::fromUtf8(e.what()).replace(info.absoluteFilePath(),key));
        }
        bytes+=data.size();
        if (bytes>MaxBytes) throw Error("Web project changed during read");
        library.assets.insert(key,data);
    }
}

struct Source {
    QString original,lf,eol="\n",ending="LF";
    bool hasBom=false,mixed=false;
    explicit Source(const QByteArray &bytes)
    {
        if (bytes.size()>MaxText) throw Error("Source exceeds 16 MiB. Kept as a binary asset.");
        hasBom=bytes.startsWith(bom);
        const auto data=QByteArrayView(bytes).sliced(hasBom ? 3 : 0);
        if (!data.isValidUtf8() || data.contains('\0')) throw Error("Expected UTF-8 source without NUL");
        original=QString::fromUtf8(data);
        if (original.toUtf8()!=data) throw Error("Ambiguous UTF-8 signature");
        const auto crlf=original.count("\r\n"),cr=original.count('\r')-crlf,newline=original.count('\n')-crlf;
        if (crlf && crlf>=cr && crlf>=newline) { eol="\r\n"; ending="CRLF"; }
        else if (cr>newline) { eol="\r"; ending="CR"; }
        mixed=int(crlf>0)+int(cr>0)+int(newline>0)>1;
        lf=original;
        lf.replace("\r\n","\n").replace('\r','\n');
    }

    int physical(int logical) const
    {
        if (original.size()==lf.size()) return logical;
        int pos=0;
        while (logical-->0) {
            if (original.at(pos++)=='\r' && pos<original.size() && original.at(pos)=='\n') ++pos;
        }
        return pos;
    }

    void boundary(int offset) const
    {
        if (offset<0 || offset>lf.size() || (offset<lf.size() && lf.at(offset).isLowSurrogate()))
            throw Error("Offset outside source or inside a surrogate pair");
    }
};

void checkReplacement(const QString &value)
{
    if (value.size()>MaxPage || !value.isValidUtf16() || value.contains(QChar::Null))
        throw Error("Expected at most 262144 UTF-16 units without NUL or split characters");
}
} // namespace

QString language(const QString &path)
{
    const auto ext=QFileInfo(path).suffix().toLower();
    if (ext=="js" || ext=="mjs") return "javascript";
    if (ext=="html" || ext=="htm") return "html";
    if (ext=="css" || ext=="json") return ext;
    if (ext=="svg" || ext=="xml" || ext=="glsl" || ext=="frag" || ext=="vert" ||
        ext=="txt" || ext=="csv" || ext=="webmanifest" || ext=="vtt" || ext=="gltf") return "text";
    return {};
}

QString digest(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

QString checkedPath(QString path)
{
    path.replace('\\','/');
    pkg::checkRelativePaths({descriptor,path});
    for (const auto &part : path.split('/'))
        if (part.startsWith('.') || part=="node_modules" || part=="__MACOSX")
            throw Error("Expected a visible Web asset path");
    if (!supported(path)) throw Error("Unsupported Web resource extension: "+QFileInfo(path).suffix());
    return path;
}

void validate(const Assets &assets)
{
    if (assets.size()>MaxFiles) throw Error("Too many Web assets");
    qint64 total=0;
    for (auto i=assets.cbegin();i!=assets.cend();++i) {
        checkedPath(i.key());
        if ((total+=i.value().size())>MaxBytes) throw Error("Web assets exceed 256 MiB");
    }
    pkg::checkRelativePaths(assets.keys()+QStringList{descriptor});
}

Library load(const QDir &root,const QString &entry)
{
    if (language(checkedPath(entry))!="html") throw Error("Select a Web project with an HTML entry");
    Library result;
    int remaining=MaxFiles*2;
    qint64 bytes=0;
    index(root,{},result,0,remaining,bytes);
    validate(result.assets);
    if (!result.assets.contains(entry)) throw Error("Missing HTML entry (check spelling and case): "+entry);
    return result;
}

QByteArray importFile(const QString &path)
{
    QFile file(path);
    pkg::openAssetInput(file);
    const auto length=file.size();
    if (length<0 || length>MaxBytes) throw Error("Web asset exceeds 256 MiB");
    const auto data=file.read(length+1);
    if (data.size()!=length || file.size()!=length) throw Error("Incomplete Web asset");
    return data;
}

QByteArray newText(const QString &path,const QString &source)
{
    if (language(path).isEmpty()) throw Error("Expected a text asset");
    checkReplacement(source);
    return source.toUtf8();
}

QJsonObject files(const Assets &assets)
{
    QJsonArray rows;
    qint64 total=0;
    for (auto i=assets.cbegin();i!=assets.cend();++i) {
        const auto &bytes=i.value();
        const auto lang=language(i.key());
        QJsonObject row{{"path",i.key()},{"bytes",bytes.size()},{"sha256",digest(bytes)},{"language",lang}};
        bool editable=false;
        if (!lang.isEmpty()) {
            try {
                const Source decoded(bytes);
                row.insert("units",decoded.lf.size());
                row.insert("bom",decoded.hasBom);
                row.insert("lineEnding",decoded.ending);
                row.insert("mixed",decoded.mixed);
                editable=true;
            } catch (const Error &e) { row.insert("reason",QString::fromUtf8(e.what())); }
        }
        row.insert("editable",editable);
        rows.append(row);
        total+=bytes.size();
    }
    return {{"files",rows},{"bytes",total}};
}

const QByteArray &asset(const Assets &assets,const QString &path,const QString &expectedHash)
{
    const auto found=assets.constFind(path);
    if (found==assets.cend()) throw Error("Unknown Web resource: "+path);
    if (digest(found.value())!=expectedHash) throw Error("Stale Web file. Read the latest hash before editing.");
    return found.value();
}

QJsonObject page(const Assets &assets,const QString &path,int start,int length,bool alignStart)
{
    const auto found=assets.constFind(path);
    if (found==assets.cend() || language(path).isEmpty()) throw Error("Expected an existing text resource");
    const Source source(found.value());
    // A GUI jump targets a character, even if the requested page edge
    // happens to split a UTF-16 pair. Explicit tool offsets stay strict.
    if (alignStart && start>0 && start<source.lf.size() && source.lf.at(start).isLowSurrogate()) --start;
    source.boundary(start);
    if (length<=0 || length>MaxPage) throw Error("Invalid Web source page size");
    int end=qMin(start+length,int(source.lf.size()));
    if (end<source.lf.size() && source.lf.at(end).isLowSurrogate()) {
        if (end-start==1) throw Error("Page too short for next code point");
        --end;
    }
    const auto prefix=QStringView(source.lf).first(start);
    return {{"path",path},{"sha256",digest(found.value())},{"language",language(path)},
            {"bom",source.hasBom},{"lineEnding",source.ending},{"mixed",source.mixed},
            {"start",start},{"length",end-start},{"units",source.lf.size()},
            {"line",prefix.count('\n')+1},{"column",start-prefix.lastIndexOf('\n')},
            {"text",source.lf.mid(start,end-start)}};
}

QByteArray edit(const QByteArray &input,int start,int length,const QString &text)
{
    const Source source(input);
    source.boundary(start);
    if (length<0 || length>source.lf.size()-start) throw Error("Invalid source edit length");
    source.boundary(start+length);
    checkReplacement(text);
    QString insert=text;
    insert.replace("\r\n","\n").replace('\r','\n');
    // Keep byte spelling and mixed line endings outside the actual edit
    // even when a client writes a complete page containing one changed word.
    const auto old=QStringView(source.lf).sliced(start,length);
    int left=0,right=0;
    while (left<old.size() && left<insert.size() && old[left]==insert[left]) ++left;
    if (left==length && left==insert.size()) return input;
    if (left>0 && old[left-1].isHighSurrogate()) --left;
    while (right<length-left && right<insert.size()-left && old[length-right-1]==insert[insert.size()-right-1])
        ++right;
    if (right>0 && old[length-right].isLowSurrogate()) --right;
    insert=insert.mid(left,insert.size()-left-right);
    insert.replace("\n",source.eol);
    const auto first=source.physical(start+left),last=source.physical(start+length-right);
    const auto result=(source.hasBom ? bom : QByteArray())+
                      (source.original.left(first)+insert+source.original.mid(last)).toUtf8();
    if (result.size()>MaxText) throw Error("Edited text exceeds 16 MiB");
    return result;
}
} // namespace wpe::project::web
