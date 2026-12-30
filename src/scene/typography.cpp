// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "typography.h"
#include "assets.h"
#include <QDir>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QMutex>
#include <QPainter>
#include <QRawFont>
#include <QScopeGuard>
#include <QTextLayout>
#include <cmath>

namespace wpe::scene {
using pkg::Error;
namespace {
const QMap<QString,QString> aliases{{"systemfont_arial","Arial"},{"systemfont_comicsans","Comic Sans MS"},
                                    {"systemfont_consolas","Consolas"}};

QJsonValue property(const QJsonObject &layer, const QString &name)
{
    const auto value=layer.value(name);
    return value.isObject() ? value.toObject().value("value") : value;
}

double component(QJsonValue v,int i,double fallback)
{
    bool ok=false;
    double n=v.isDouble() ? v.toDouble() : v.toString().simplified().section(' ',i,i).toDouble(&ok);
    return (v.isDouble() || ok) && std::isfinite(n) ? n : fallback;
}

QColor ink(QJsonValue v,double gain,double fallback)
{
    auto c=[&](int index){return float(qBound(0.,component(v,index,fallback)*gain,1.));};
    return QColor::fromRgbF(c(0),c(1),c(2));
}

bool fontFile(const QString &name)
{
    return name.startsWith("fonts/") &&
        (name.endsWith(".ttf",Qt::CaseInsensitive) || name.endsWith(".otf",Qt::CaseInsensitive));
}
} // namespace

QByteArray resolveFont(Document &doc,const QString &root,const QString &name,QString &source)
{
    source.clear();
    if (!fontFile(name)) return {};
    // An unavailable external library must never prevent use of packed data.
    auto bytes=AssetCatalog(doc).fontData(name,source);
    if (source.isEmpty() && !root.isEmpty()) bytes=AssetCatalog(doc,root).fontData(name,source);
    return bytes;
}

QJsonObject fontList(Document &doc,const QString &root)
{
    QJsonArray items;
    QSet<QString> paths;
    auto add=[&](const QString &path,const QString &label,const QString &source) {
        if (paths.contains(path.toCaseFolded())) return;
        paths.insert(path.toCaseFolded());
        items.append(QJsonObject{{"font",path},{"label",label},{"source",source}});
    };
    for (const auto &entry : doc.assets().entries())
        if (fontFile(entry.path)) add(entry.path,QFileInfo(entry.path).completeBaseName(),"package");
    if (!root.isEmpty()) {
        const auto path=QDir(AssetCatalog::libraryDirectory(root)).filePath("fonts");
        if (QFileInfo(path).isDir()) {
            AssetCatalog::libraryDirectory(path); // reject linked font directories
            const auto list=QDir(path).entryInfoList({"*.ttf","*.otf"},QDir::Files|QDir::NoSymLinks,QDir::Name);
            for (const auto &f : list) {
                if (f.isJunction() || f.size()<1 || f.size()>32*1024*1024) continue;
                add("fonts/"+f.fileName(),f.completeBaseName(),"engine");
            }
        }
    }
    const auto installed=QFontDatabase::families();
    for (auto it=aliases.cbegin();it!=aliases.cend();++it)
        if (installed.contains(it.value(),Qt::CaseInsensitive)) add(it.key(),it.value(),"installed");
    return {{"fonts",items}};
}

TextSample typeset(const QJsonObject &layer,const QByteArray &fontBytes,const QString &source,bool paint)
{
    const auto get=[&](const QString &s){return property(layer,s);};
    auto text=get("text").toString().replace("\r\n","\n").replace('\r','\n');
    if (text.size()>65536) throw Error("Text exceeds static layout limit");
    // Application font IDs are process-wide. Never retain data or handles
    // across projects. The raster cache stores only finished images.
    static QMutex mutex;
    QMutexLocker guard(&mutex);
    int handle=-1;
    const auto remove=qScopeGuard([&]{ if (handle>=0) QFontDatabase::removeApplicationFont(handle); });
    QFont font;
    QString origin="system";
    const auto key=get("font").toString().toLower();
    QRawFont primary;
    if (key.startsWith("systemfont_")) {
        const auto family=aliases.value(key,key.mid(11)).toLower().remove(' ');
        const auto families=QFontDatabase::families();
        for (const auto &name : families) {
            if (name.toLower().remove(' ')==family) {
                font.setFamily(name);
                origin="installed";
                break;
            }
        }
    } else if (!fontBytes.isEmpty()) {
        primary=QRawFont(fontBytes,16);
        if (primary.isValid()) handle=QFontDatabase::addApplicationFontFromData(fontBytes);
        const auto names=handle<0 ? QStringList{} : QFontDatabase::applicationFontFamilies(handle);
        if (!names.isEmpty()) {
            font.setFamilies(names);
            font.setStyleName(primary.styleName());
            origin=source;
        }
    }
    const double points=qBound(1.,get("pointsize").toDouble(32),768.);
    font.setPixelSize(qRound(points*4));
    const auto spacing=get("spacing");
    const auto letter=qBound(-1024.,component(spacing,0,0),1024.);
    const auto leading=qBound(-1024.,component(spacing,1,0),1024.);
    font.setLetterSpacing(QFont::AbsoluteSpacing,letter);
    font.setHintingPreference(QFont::PreferNoHinting);
    if (!primary.isValid() || origin=="system") primary=QRawFont::fromFont(font);
    QSet<uint> absent;
    QJsonArray examples;
    if (primary.isValid()) {
        for (const auto cp : text.toUcs4()) {
            if (QChar::isSpace(cp) || QChar::category(cp)==QChar::Other_Format || cp==0xfe0f ||
                primary.supportsCharacter(cp) || absent.contains(cp)) continue;
            absent.insert(cp);
            if (examples.size()<12) examples.append(QString("U+%1").arg(cp,4,16,QChar('0')).toUpper());
        }
    }
    const QFontMetricsF metrics(font);
    const auto padding=get("padding");
    const int px=qBound(0.,component(padding,0,0),2048.);
    const int py=qBound(0.,component(padding,1,0),2048.);
    const bool wrap=get("limitwidth").toBool();
    const double limit=wrap ? qBound(1.,get("maxwidth").toDouble(500),32768.) : 32768.;
    const int maxRows=get("limitrows").toBool() ? qBound(1,get("maxrows").toInt(1),2048) : 2048;
    const auto ha=get("horizontalalign").toString(),va=get("verticalalign").toString();
    QStringList lines;
    bool truncated=false;
    // Use Qt's Unicode line breaks; never split a UTF-16 surrogate pair to
    // implement the limit. Preserve explicit blank lines and hard returns.
    for (const auto &para : text.split('\n')) {
        if (lines.size()>=maxRows) { truncated=true; break; }
        if (!wrap || para.isEmpty()) {
            lines.append(para);
            continue;
        }
        QTextLayout layout(para,font);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(option);
        layout.beginLayout();
        while (true) {
            auto row=layout.createLine();
            if (!row.isValid()) break;
            if (lines.size()>=maxRows) { truncated=true; break; }
            row.setLineWidth(limit);
            lines.append(para.mid(row.textStart(),row.textLength()));
        }
        layout.endLayout();
        if (truncated) break;
    }
    if (truncated && get("limituseellipsis").toBool()) {
        auto &line=lines.last();
        line=metrics.elidedText(line+QChar(0x2026),Qt::ElideRight,limit);
    }
    double width=1;
    QList<double> widths;
    for (const auto &row : std::as_const(lines)) {
        const auto w=qMax(1.,metrics.horizontalAdvance(row)-(!row.isEmpty() ? letter : 0.));
        widths.append(w);
        width=qMax(width,w);
    }
    const auto ascent=std::ceil(metrics.ascent()),descent=std::ceil(metrics.descent());
    const double step=qMax(1.,std::ceil(metrics.lineSpacing())+leading);
    const auto extra=(lines.size()-1)*step;
    const double height=ascent+descent+extra;
    if (width+px*2>32768 || height+py*2>32768 || width<=0 || height<=0)
        throw Error("Text layout exceeds dimension limit");
    const int w=qMax(1,qRound(width)+2*px),h=qMax(1,qRound(height)+2*py);
    if (qint64(w)*h>32*1024*1024) throw Error("Text layout exceeds pixel limit");
    const double x=ha=="left" ? -double(px) : ha=="right" ? px-w : -w*.5;
    const double y=va=="top" ? -double(py) : va=="bottom" ? py-h : -(ascent+extra)*.5-py;
    TextSample result{{},{{"codec","text"},{"fontSource",origin},{"fontFamily",font.family()},
                          {"width",w},{"height",h},{"left",x},{"top",y},{"rows",lines.size()},
                          {"truncated",truncated},{"missingGlyphs",examples},{"missingGlyphCount",absent.size()}}};
    if (!paint) return result;
    result.image=QImage(w,h,QImage::Format_RGBA8888);
    if (result.image.isNull()) throw Error("Cannot allocate text layer");
    result.image.fill(get("opaquebackground").toBool()
        ? ink(get("backgroundcolor"),get("backgroundbrightness").toDouble(1),0) : QColor(Qt::transparent));
    QPainter painter(&result.image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(ink(get("color"),get("brightness").toDouble(1),1));
    for (int i=0;i<lines.size();++i) {
        const auto left=ha=="left" ? double(px) : ha=="right" ? w-px-widths[i] : (w-widths[i])*.5;
        painter.drawText(QPointF(left,py+ascent+i*step),lines[i]);
    }
    painter.end();
    return result;
}
} // namespace wpe::scene
