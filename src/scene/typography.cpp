// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "typography.h"
#include "assets.h"
#include <QDir>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QMutex>
#include <QPainter>
#include <QRawFont>
#include <QGlyphRun>
#include <algorithm>
#include <utility>
#include <QTextLayout>
#include <QtEndian>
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

namespace {
// The application font register is process-wide. A batch inspects one font
// at a time and releases it before the next path, including on failed rows.
class Typeface {
public:
    Typeface(const QString &requested,const QByteArray &bytes,const QString &source)
        : guard(&registry), name(requested)
    {
        const auto key=name.toLower();
        if (key.startsWith("systemfont_")) {
            const auto family=aliases.value(key,key.mid(11)).toLower().remove(' ');
            for (const auto &candidate : QFontDatabase::families()) {
                if (candidate.toLower().remove(' ')!=family) continue;
                base.setFamily(candidate);
                origin="installed";
                break;
            }
        } else if (!bytes.isEmpty()) {
            dataFont=QRawFont(bytes,16);
            if (dataFont.isValid()) handle=QFontDatabase::addApplicationFontFromData(bytes);
            const auto names=handle<0 ? QStringList{} : QFontDatabase::applicationFontFamilies(handle);
            if (!names.isEmpty()) {
                base.setFamilies(names);
                base.setStyleName(dataFont.styleName());
                origin=source;
            }
        }
        if (origin!="system") status="resolved";
        else if (name.isEmpty()) status="default";
        else if (key.startsWith("systemfont_")) status="alias-unavailable";
        else if (!bytes.isEmpty() || source=="package" || source=="engine") status="invalid";
        else if (!fontFile(name)) status="unsupported";
        else status="unlocated";
    }
    ~Typeface() { if (handle>=0) QFontDatabase::removeApplicationFont(handle); }
    Q_DISABLE_COPY_MOVE(Typeface)
    TextSample render(const QJsonObject &layer,bool paint) const;
    QString origin="system",status;
private:
    static QMutex registry;
    QMutexLocker<QMutex> guard;
    QString name;
    QFont base;
    QRawFont dataFont;
    int handle=-1;
};
QMutex Typeface::registry;

QString code(uint cp)
{
    return QString("U+%1").arg(cp,4,16,QChar('0')).toUpper();
}

bool visibleCharacter(uint cp)
{
    return !QChar::isSpace(cp) && QChar::category(cp)!=QChar::Other_Format &&
           QChar::category(cp)!=QChar::Other_Control &&
           !(cp>=0xfe00 && cp<=0xfe0f) && !(cp>=0xe0100 && cp<=0xe01ef);
}

struct VerticalMetrics {
    double ascent,descent,lineHeight;
};

// The WinAscent of a font can differ substantially from its hhea ascender.
// In the measured control scenes the native baseline, background and line
// advance all follow the latter. Read the face already selected for this
// layer. Unknown formats or unsuitable metrics retain Qt's layout values.
VerticalMetrics verticalMetrics(const QRawFont &font,double pixels,VerticalMetrics fallback)
{
    if (!font.isValid()) return fallback;
    const auto em=font.unitsPerEm();
    const auto header=font.fontTable("hhea");
    if (header.size()<36 || qFromBigEndian<quint32>(header.constData())!=0x00010000u ||
        em<16 || em>16384 || !std::isfinite(em)) return fallback;
    const auto read=[&](int offset){return qFromBigEndian<qint16>(header.constData()+offset);};
    const int asc=read(4),desc=read(6),gap=read(8);
    if (asc<=0 || desc>0 || gap<0 || asc-desc+gap>em*8) return fallback;
    return {asc*pixels/em,-desc*pixels/em,(asc-desc+gap)*pixels/em};
}

struct GlyphAudit {
    QStringList faces,substitutes;
    QSet<uint> unresolved;
    qsizetype zeroIndexes=0;
    void record(const QTextLayout &layout,const QString &row,const QStringList &principal)
    {
        const auto runs=layout.glyphRuns(0,-1,QTextLayout::RetrieveGlyphIndexes|QTextLayout::RetrieveStringIndexes);
        for (const auto &run : runs) {
            const auto face=run.rawFont().familyName();
            const auto glyphs=run.glyphIndexes();
            const auto indices=run.stringIndexes();
            if (glyphs.isEmpty()) continue;
            if (!face.isEmpty() && !faces.contains(face)) faces.append(face);
            for (qsizetype i=0;i<glyphs.size();++i) {
                const auto pos=indices.value(i,-1);
                if (pos<0 || pos>=row.size()) {
                    if (!glyphs[i]) ++zeroIndexes;
                    continue;
                }
                const auto ch=row.at(pos);
                const uint cp=ch.isHighSurrogate() && pos+1<row.size() && row.at(pos+1).isLowSurrogate()
                            ? QChar::surrogateToUcs4(ch,row.at(pos+1)) : ch.unicode();
                if (!visibleCharacter(cp)) continue;
                if (glyphs[i]) {
                    if (!face.isEmpty() && !principal.contains(face,Qt::CaseInsensitive) &&
                        !substitutes.contains(face)) substitutes.append(face);
                } else {
                    ++zeroIndexes;
                    unresolved.insert(cp);
                }
            }
        }
    }
    void describe(QJsonObject &result)
    {
        // QGlyphRun enumeration order varies across processes. Also sort
        // before applying the sample limit, so CLI and MCP agree.
        faces.sort();
        substitutes.sort();
        auto points=unresolved.values();
        std::sort(points.begin(),points.end());
        QJsonArray examples;
        for (auto cp : std::as_const(points)) {
            if (examples.size()>=12) break;
            examples.append(code(cp));
        }
        result.insert("drawFamilies",QJsonArray::fromStringList(faces));
        result.insert("fallbackFamilies",QJsonArray::fromStringList(substitutes));
        result.insert("unresolvedGlyphs",examples);
        result.insert("unresolvedGlyphCount",zeroIndexes);
    }
};

TextSample Typeface::render(const QJsonObject &layer,bool paint) const
{
    const auto get=[&](const QString &s){return property(layer,s);};
    auto text=get("text").toString().replace("\r\n","\n").replace('\r','\n');
    if (text.size()>65536) throw Error("Text exceeds static layout limit");
    auto font=base;
    auto primary=dataFont;
    const double points=qBound(1.,get("pointsize").toDouble(32),768.);
    // Native text uses scene units, independent of the editor monitor's DPI.
    // Reference charts fit 300 scene pixels per 72 points. Keep fractional
    // metrics when Qt selects the nearest integral raster size.
    const double pixels=points*300./72.;
    font.setPixelSize(qRound(pixels));
    const double metricScale=pixels/font.pixelSize();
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
            if (!visibleCharacter(cp) ||
                primary.supportsCharacter(cp) || absent.contains(cp)) continue;
            absent.insert(cp);
            if (examples.size()<12) examples.append(code(cp));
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
            row.setLineWidth(limit/metricScale);
            lines.append(para.mid(row.textStart(),row.textLength()));
        }
        layout.endLayout();
        if (truncated) break;
    }
    if (truncated && get("limituseellipsis").toBool()) {
        auto &line=lines.last();
        line=metrics.elidedText(line+QChar(0x2026),Qt::ElideRight,limit/metricScale);
    }
    double width=1;
    QList<double> widths;
    for (const auto &row : std::as_const(lines)) {
        // Align the last visible edge, preserving intentional trailing
        // whitespace. Do not change strings, kerning or Unicode shaping.
        const auto advance=metrics.horizontalAdvance(row)-(!row.isEmpty() ? letter : 0.);
        const auto right=metrics.tightBoundingRect(row).right();
        const auto w=qMax(1.,(row.isEmpty() || row.back().isSpace() || right<=0. ?
                            advance : right)*metricScale);
        widths.append(w);
        width=qMax(width,w);
    }
    const auto v=verticalMetrics(primary,pixels,{metrics.ascent()*metricScale,
                                                metrics.descent()*metricScale,
                                                metrics.lineSpacing()*metricScale});
    const auto ascent=std::ceil(v.ascent),descent=std::ceil(v.descent);
    const double lineHeight=qMax(1,qRound(v.lineHeight));
    const double step=qMax(1.,lineHeight+leading);
    const auto extra=(lines.size()-1)*step;
    // The surface includes the space after the final line. The bottom
    // anchor uses baseline + descent, excluding that last extra space.
    const double height=step+extra;
    if (width+px*2>32768 || height+py*2>32768 || width<=0 || height<=0)
        throw Error("Text layout exceeds dimension limit");
    const int w=qMax(1,qRound(width)+2*px),h=qMax(1,qRound(height)+2*py);
    if (qint64(w)*h>32*1024*1024) throw Error("Text layout exceeds pixel limit");
    const double x=ha=="left" ? -double(px) : ha=="right" ? px-w : -std::ceil(w*.5);
    const double y=va=="top" ? -double(py) : va=="bottom" ? -(ascent+descent+extra)-py :
                                     -std::ceil((ascent+extra)*.5)-py;
    TextSample result{{},{{"codec","text"},{"fontSource",origin},{"fontFamily",font.family()},
                          {"width",w},{"height",h},{"left",x},{"top",y},{"rows",lines.size()},
                          {"truncated",truncated},{"missingGlyphs",examples},{"missingGlyphCount",absent.size()}}};
    result.meta.insert("pixelSize",pixels);
    result.meta.insert("baseline",ascent+py);
    result.meta.insert("descent",descent);
    result.meta.insert("lineHeight",lineHeight);
    result.meta.insert("rowStep",step);
    result.meta.insert("requestedFont",name);
    result.meta.insert("fontStatus",status);
    result.meta.insert("primaryFamily",primary.familyName());
    if (paint) {
        result.image=QImage(w,h,QImage::Format_RGBA8888);
        if (result.image.isNull()) throw Error("Cannot allocate text layer");
        result.image.fill(get("opaquebackground").toBool()
            ? ink(get("backgroundcolor"),get("backgroundbrightness").toDouble(1),0) : QColor(Qt::transparent));
    }
    QPainter painter;
    if (paint) {
        if (!painter.begin(&result.image)) throw Error("Cannot start text rasterizer");
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setPen(ink(get("color"),get("brightness").toDouble(1),1));
    }
    GlyphAudit glyphs;
    for (int i=0;i<lines.size();++i) {
        if (lines[i].isEmpty()) continue;
        const auto left=ha=="left" ? double(px) : ha=="right" ? w-px-widths[i] : (w-widths[i])*.5;
        QTextLayout row(lines[i],font);
        QTextOption options;
        options.setWrapMode(QTextOption::NoWrap);
        row.setTextOption(options);
        row.beginLayout();
        auto line=row.createLine();
        if (line.isValid()) line.setLineWidth(qMax(1.,widths[i]/metricScale+qMax(0.,letter)));
        row.endLayout();
        if (!line.isValid()) continue;
        // Qt may report an OpenType family name for the file and the
        // preferred typographic family for runs from that very file.
        glyphs.record(row,lines[i],{primary.familyName(),font.family()});
        if (paint) {
            // Keep the fractional point size for long strings as well as
            // the reported bounds, avoiding clipping at a rounded-up size.
            painter.save();
            painter.translate(left,py+ascent+i*step);
            painter.scale(metricScale,metricScale);
            row.draw(&painter,QPointF(0,-line.ascent()));
            painter.restore();
        }
    }
    if (paint) painter.end();
    glyphs.describe(result.meta);
    return result;
}
} // namespace

TextSample typeset(const QJsonObject &layer,const QByteArray &fontBytes,const QString &source,bool paint)
{
    Typeface face(property(layer,"font").toString(),fontBytes,source);
    return face.render(layer,paint);
}

FontInput fontInput(Document &doc,const QString &root,const QString &path)
{
    FontInput result;
    if (path.isEmpty() || path.startsWith("systemfont_",Qt::CaseInsensitive)) return result;
    if (!fontFile(path)) {
        result.error="unsupported";
        return result;
    }
    try {
        pkg::checkRelativePaths({path});
        result.bytes=resolveFont(doc,root,path,result.origin);
        if (result.origin.isEmpty()) result.error=root.isEmpty() ? "library-unset" : "missing";
        else if (result.bytes.isEmpty()) result.error="invalid";
    } catch (const pkg::Error &) {
        result.error="unreadable";
    }
    return result;
}

QString fontIssue(const QJsonObject &meta)
{
    const auto status=meta.value("fontStatus").toString();
    if (status=="layout-error") return status;
    if (status=="missing" || status=="unreadable" || status=="invalid" || status=="unsupported")
        return "resource-error";
    if (status=="library-unset" || status=="unlocated") return "library-unset";
    if (status=="alias-unavailable") return status;
    if (meta.value("unresolvedGlyphCount").toInteger()>0) return "unresolved";
    if (!meta.value("fallbackFamilies").toArray().isEmpty()) return "fallback";
    if (meta.value("missingGlyphCount").toInteger()>0) return "coverage";
    return status=="default" ? "default" : "ok";
}

QJsonObject checkFonts(Document &doc,const QString &root,ObjectId id)
{
    const auto objects=id ? QJsonArray{doc.get(id,"")} : doc.get({},"/objects").toArray();
    QMap<QString,QList<int>> groups;
    for (int i=0;i<objects.size();++i) {
        const auto layer=objects.at(i).toObject();
        if (layer.contains("text")) groups[property(layer,"font").toString()].append(i);
    }
    if (id && groups.isEmpty()) throw Error("Select a text layer to check its font");
    QMap<int,QJsonObject> rows;
    QJsonObject counts,origins;
    for (auto it=groups.cbegin();it!=groups.cend();++it) {
        const auto resource=fontInput(doc,root,it.key());
        const Typeface face(it.key(),resource.bytes,resource.origin);
        for (int index : it.value()) {
            const auto layer=objects.at(index).toObject();
            QJsonObject meta;
            if (!property(layer,"text").isString()) {
                meta={{"fontStatus","runtime"},{"fontSource",face.origin}};
            } else {
                try { meta=face.render(layer,false).meta; }
                catch (const Error &e) {
                    meta={{"fontStatus","layout-error"},{"fontSource",face.origin},{"message",QString::fromUtf8(e.what())}};
                }
            }
            if (!resource.error.isEmpty()) meta.insert("fontStatus",resource.error);
            const auto state=meta.value("fontStatus")=="runtime" ? QString("runtime") : fontIssue(meta);
            QJsonArray bindings;
            for (const auto &key : {"text","font","pointsize","visible"}) {
                const auto wrapper=layer.value(key).toObject();
                for (const auto &type : {"script","user","animation"})
                    if (wrapper.contains(type)) bindings.append(QString(key)+"."+type);
            }
            const auto origin=meta.value("fontSource").toString();
            auto &row=rows[index];
            row={{"id",layer.value("id")},{"name",layer.value("name").toString()},{"font",it.key()},
                 {"bindings",bindings},{"state",state},{"details",meta}};
            counts.insert(state,counts.value(state).toInt()+1);
            origins.insert(origin,origins.value(origin).toInt()+1);
        }
    }
    QJsonArray layers;
    for (const auto &row : std::as_const(rows)) layers.append(row);
    return {{"layers",layers},{"counts",counts},{"sources",origins},{"requestedFonts",groups.size()},
            {"total",layers.size()},{"library",!root.isEmpty()},{"mode","stored-text"}};
}
} // namespace wpe::scene
