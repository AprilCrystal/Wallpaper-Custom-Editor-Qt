// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "watch.h"
#include "preview.h"
#include "scene/scripts.h"
#include "scene/watchpoints.h"
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace wpe {
namespace {
using pkg::Error;
using scene::script::Callback;

constexpr int Columns=12, RowBytes=3*Columns;
constexpr int Checksum=32;

void require(bool ok,const QString &message)
{
    if (!ok) throw Error(message);
}

quint32 checksum(QByteArrayView bytes)
{
    quint32 h=2166136261u;
    for (qsizetype i=0;i<bytes.size();++i)
        if (i<Checksum || i>=Checksum+4) h=(h^quint8(bytes[i]))*16777619u;
    return h;
}

bool accessible(const QString &path)
{
    static const QRegularExpression name(
        R"(^[\p{L}_$][\p{L}\p{M}\p{N}_$]{0,63}(?:\.[\p{L}_$][\p{L}\p{M}\p{N}_$]{0,63}){0,5}\z)");
    static const QSet<QString> denied{"prototype","constructor","__proto__","__defineGetter__",
        "__defineSetter__","__lookupGetter__","__lookupSetter__","eval","Function","this","arguments","super"};
    if (path.size()>192 || !name.match(path).hasMatch()) return false;
    for (const auto &part : path.split('.')) if (denied.contains(part)) return false;
    return true;
}

QString readValues(QStringList watches,const QString &result)
{
    QStringList reads;
    for (auto s : watches) {
        if (s=="$return" || s.startsWith("$return.")) s=result+s.mid(7);
        reads.append("()=>("+s+")");
    }
    return "["+reads.join(',')+"]";
}

// The observe-only packet has a fixed header and a bounded row per expression.
// All code below is internal. Only validated, dotted identifiers are inserted
// into its read closures, never a user's arbitrary JavaScript expression.
QString recorder(const QString &key,quint32 signature,int rows)
{
    auto code=QString::fromLatin1(R"JS(
function @record(row, reads, failure) {
    try {
        const bytes=new Uint8Array(@size);
        const view=new DataView(bytes.buffer);
        const prev=shared.@key;
        view.setUint32(0,@magic,true);
        view.setUint32(4,prev ? (new DataView(prev.buffer)).getUint32(4,true)+1 : 1,true);
        view.setFloat64(8,engine.runtime,true);
        view.setUint32(16,row,true);
        bytes[20]=reads ? 1 : 2;
        function text(offset,value,max) {
            let n=Math.min(value.length,max);
            if (n>0 && value.charCodeAt(n-1)>=55296 && value.charCodeAt(n-1)<=56319) n--;
            bytes[offset]=n;
            bytes[offset+1]=n<value.length ? 1 : 0;
            for (let i=0; i<n; i++) view.setUint16(offset+2+2*i,value.charCodeAt(i),true);
        }
        if (reads) {
            for (let i=0; i<reads.length; i++) {
                const off=36*(i+1);
                try {
                    const v=reads[i]();
                    if (v===undefined) bytes[off]=0;
                    else if (v===null) bytes[off]=1;
                    else if (typeof v==='boolean') bytes[off]=v ? 3 : 2;
                    else if (typeof v==='number') {
                        bytes[off]=4;
                        view.setFloat64(off+1,v,true);
                    } else if (typeof v==='string') {
                        bytes[off]=5;
                        text(off+1,v,16);
                    } else if (v instanceof Vec2 || v instanceof Vec3 || v instanceof Vec4) {
                        const d=v instanceof Vec4 ? 4 : v instanceof Vec3 ? 3 : 2;
                        bytes[off]=d+4;
                        view.setFloat64(off+1,v.x,true);
                        view.setFloat64(off+9,v.y,true);
                        if (d>2) view.setFloat64(off+17,v.z,true);
                        if (d>3) view.setFloat64(off+25,v.w,true);
                    } else bytes[off]=9;
                } catch (error) {
                    bytes[off]=10;
                    text(off+1,typeof error.name==='string' ? error.name : 'unavailable',16);
                }
            }
        } else {
            let message='Exception';
            try {
                message=typeof failure==='string' ? failure :
                    (typeof failure.name==='string' ? failure.name : 'Exception')+
                    (typeof failure.message==='string' ? ' '+failure.message : '');
            } catch (_) {}
            text(36,message,(bytes.length-38)/2);
        }
        let h=2166136261;
        for (let i=0; i<bytes.length; i++)
            if (i<32 || i>=36) h=Math.imul(h^bytes[i],16777619);
        view.setUint32(32,h>>>0,true);
        shared.@key=bytes;
    } catch (_) {}
}
)JS");
    return code.replace("@size",QString::number(RowBytes*rows))
               .replace("@magic",QString::number(signature))
               .replace("@record",key+"record").replace("@key",key);
}

QString attach(const QString &original,const Callback &cb,const QString &mode,int line,const QStringList &watches,
               const QString &key,quint32 signature)
{
    require(mode=="entry" || mode=="return" || mode=="before","Unknown observation mode");
    require(mode=="before" ? cb.statements.contains(line) : !line,"Choose an executable line for before mode only");
    require(cb.exits.size()<=256 && cb.statements.size()<=4096,"Function too large for a watch");
    for (const auto &path : watches) {
        require(accessible(path),"Watch only a variable or a dotted member path");
        if (path=="$return" || path.startsWith("$return."))
            require(mode=="return","$return is available at return sites only");
    }
    const auto record=key+"record",result=key+"result",where=key+"line",error=key+"error";
    const auto reads=readValues(watches,result);
    auto sample=[&](int row) {return record+"("+QString::number(row)+","+reads+");";};
    QString out=original.left(cb.bodyStart)+"\nlet "+where+"="+QString::number(cb.line)+";try{\n";
    if (mode=="entry") out+=sample(cb.line);
    QMap<int,Callback::Exit> returns;
    if (mode=="return")
        for (const auto &site : cb.exits) returns.insert(site.start,site);
    QMap<int,int> marks;
    for (auto i=cb.statements.constBegin();i!=cb.statements.constEnd();++i)
        marks.insert(i.value(),i.key());
    for (const auto &site : std::as_const(returns)) marks.insert(site.start,site.line);
    int pos=cb.bodyStart;
    for (auto it=marks.constBegin();it!=marks.constEnd();++it) {
        if (it.key()<pos) continue;
        out+=QStringView(original).mid(pos,it.key()-pos);
        pos=it.key();
        const auto here=where+"="+QString::number(it.value())+";";
        if (returns.contains(pos)) {
            const auto site=returns.value(pos);
            const auto expression=site.expressionStart<0 ? QString("void 0") :
                original.mid(site.expressionStart,site.expressionEnd-site.expressionStart);
            // Preserve single-statement if/else and evaluate each return exactly once.
            out+="{"+here+"const "+result+"=("+expression+"\n);"+sample(site.line)+"return "+result+";}";
            pos=site.end;
        } else {
            out+=";"+here;
            if (mode=="before" && it.value()==line) out+=sample(line);
        }
        require(out.size()<=scene::script::MaxUnits,"Instrumented script too large");
    }
    out+=original.mid(pos,cb.bodyEnd-pos)+"\n;";
    if (mode=="return") out+="{const "+result+"=void 0;"+sample(cb.endLine)+"}";
    out+="}catch("+error+"){"+record+"("+where+",null,"+error+");throw "+error+";}\n";
    out+=original.mid(cb.bodyEnd)+"\n"+recorder(key,signature,watches.size()+1);
    require(scene::script::check(out).value("ok").toBool(),"Unable to instrument the selected callback safely");
    return out;
}

QString coords(double x,double y)
{
    return QString::number(x,'f',3)+" "+QString::number(y,'f',3);
}

double numeric(const char *p)
{
    quint64 bits=qFromLittleEndian<quint64>(p);
    double v;
    static_assert(sizeof(bits)==sizeof(v));
    std::memcpy(&v,&bits,sizeof(v));
    return v;
}

QString stringValue(QByteArrayView bytes)
{
    if (bytes.size()<2 || quint8(bytes[0])*2+2>bytes.size()) return {};
    QString s;
    for (int i=0;i<quint8(bytes[0]);++i)
        s.append(QChar(qFromLittleEndian<quint16>(bytes.data()+2+i*2)));
    if (!s.isValidUtf16()) return QString::fromUtf8(s.toUtf8());
    return s;
}

QJsonValue finiteValue(double d)
{
    if (std::isfinite(d)) return d;
    return std::isnan(d) ? "NaN" : d>0 ? "+Infinity" : "-Infinity";
}

QJsonObject observation(QByteArrayView bytes,const QString &name)
{
    const int tag=quint8(bytes[0]);
    QJsonObject item{{"name",name}};
    QString type;
    QJsonValue value;
    if (tag==0) type="undefined";
    else if (tag==1) type="null";
    else if (tag==2 || tag==3) {type="boolean";value=tag==3;}
    else if (tag==4) {type="number";value=finiteValue(numeric(bytes.data()+1));}
    else if (tag==5 || tag==10) {
        type=tag==5 ? "string" : "unavailable";
        const auto text=stringValue(bytes.sliced(1));
        if (tag==5) value=text;
        else item.insert("reason",text);
        item.insert("truncated",bool(bytes[2]));
    } else if (tag>=6 && tag<=8) {
        type="Vec"+QString::number(tag-4);
        QJsonArray numbers;
        for (int i=0;i<tag-4;++i) numbers.append(finiteValue(numeric(bytes.data()+1+8*i)));
        value=numbers;
    } else type="unsupported";
    item.insert("type",type);
    if (tag>=1 && tag<=8) item.insert("value",value);
    return item;
}
} // namespace

ScriptProbe::ScriptProbe(const scene::Document &doc,const QJsonObject &request)
{
    require(request.value("trusted").toBool(),"Only sample an explicitly trusted scene with trusted=true");
    id=request.value("id").toInteger(-1);
    path=request.value("path").toString();
    samples=request.value("samples").toInt(8);
    interval=request.value("intervalMs").toInt(80);
    require(samples>=1 && samples<=60 && interval>=0 && interval<=1000 && (samples-1)*interval<=12000,
            "Choose 1 to 60 samples with an interval of 0 to 1000 ms, up to 12 seconds total");
    const auto layer=doc.get(id,"").toObject();
    const auto info=scene::script::describe(layer,path);
    require(info.value("attached").toBool(),"Choose an attached script");
    const auto original=info.value("script").toString();
    if (request.contains("expectedHash"))
        require(info.value("sha256")==request.value("expectedHash"),"Script changed since the watch was configured");
    const auto event=request.value("event").toString("update");
    const auto mode=request.value("mode").toString("return");
    const int line=request.value("line").toInt(0);
    const auto expressions=request.value("expressions").toArray();
    require(!expressions.isEmpty() && expressions.size()<=4,"Choose one to four watches");
    for (const auto &v : expressions) {
        const auto name=v.toString();
        require(accessible(name) && !watches.contains(name),"Expected unique variable names or dotted members");
        watches.append(name);
    }
    const auto sceneRoot=doc.get({},"").toObject();
    const auto projection=sceneRoot.value("general").toObject().value("orthogonalprojection").toObject();
    width=projection.value("width").toInt();
    height=projection.value("height").toInt();
    require(width>=64 && height>=64 && width<=65536 && height<=65536,
            "Native observations need a known orthographic canvas");
    const auto aspect=double(width)/height;
    require(aspect>=.3 && aspect<=6.,"Unsupported aspect ratio for native observations");
    const auto key="__wpe"+QUuid::createUuid().toString(QUuid::Id128);
    signature=QRandomGenerator::global()->generate() | 0x81000000u;
    for (const auto &cb : scene::script::callbacks(original)) {
        if (cb.name!=event) continue;
        source=attach(original,cb,mode,line,watches,key,signature);
        break;
    }
    require(!source.isEmpty(),"Choose an exported synchronous function");
    const auto controls=doc.controls();
    QJsonObject defaults;
    for (const auto &expression : std::as_const(watches)) {
        const auto values=scene::script::watchBaseline(info,controls,expression);
        if (!values.isEmpty()) defaults.insert(expression,values);
    }
    summary={{"id",id},{"path",path},{"event",event},{"mode",mode},{"sha256",info.value("sha256")},
             {"baselines",defaults},{"expressions",expressions},{"source","Wallpaper Engine"},
             {"instrumentedCopy",true},{"requested",samples},{"intervalMs",interval}};
    if (line) summary.insert("line",line);
    const auto property=scene::script::watchBaseline(info,controls,"$return");
    for (auto i=property.constBegin();i!=property.constEnd();++i) summary.insert(i.key(),i.value());
    // Present a fresh session identifier and a checksum along with the data.
    // Never guess values from altered or misaligned image regions.
    QSet<qint64> used;
    for (const auto &layer : sceneRoot.value("objects").toArray()) used.insert(layer.toObject().value("id").toInteger());
    const int rows=watches.size()+1;
    waiting=QByteArray(RowBytes*rows,0);
    qToLittleEndian<quint32>(signature,waiting.data());
    qToLittleEndian<quint32>(checksum(waiting),waiting.data()+Checksum);
    int next=1;
    const int dx=qMax(3,qRound(width*.056)),dy=qMax(3,qRound(height*.09));
    for (int i=0;i<rows*Columns;++i) {
        while (used.contains(next)) ++next;
        const int slot=i*3;
        const double x=(i%Columns+.5)*width/Columns;
        const double y=(i/Columns+.5)*height/rows;
        const auto read=QString("export function update(v) {const a=shared.%1; return a ? "
            "new Vec3(a[%2]/255,a[%3]/255,a[%4]/255) : new Vec3(%5/255,%6/255,%7/255);}")
            .arg(key).arg(slot).arg(slot+1).arg(slot+2)
            .arg(int(quint8(waiting[slot]))).arg(int(quint8(waiting[slot+1]))).arg(int(quint8(waiting[slot+2])));
        const QJsonObject color{{"value","0 0 0"},{"script",read}};
        markers.append(QJsonObject{{"name",key+QString::number(i)},{"id",next++},{"origin",coords(x,y)+" 0"},
            {"size",QString("%1 %2").arg(dx).arg(dy)},{"image","models/util/solidlayer.json"},{"solid",true},
            {"color",color},{"copybackground",false},{"castshadow",false}});
    }
}

QSize ScriptProbe::size() const
{
    const auto scale=qBound(qMax(320./width,180./height),qMin(768./width,640./height),
                            qMin(1920./width,1080./height));
    return QSize(qRound(width*scale),qRound(height*scale));
}

void ScriptProbe::publish(scene::Document &doc,const QTemporaryDir &scratch) const
{
    if (scene::script::fingerprint(doc.get(id,path+"/script").toString())!=summary.value("sha256"))
        throw Error("Script changed before capture");
    doc.exportObservation(scratch,id,path,source,markers);
}

QJsonObject ScriptProbe::decode(const QImage &frame) const
{
    if (frame.width()<160 || frame.height()<90) return {};
    QByteArray bytes;
    const int rows=watches.size()+1;
    bytes.reserve(rows*RowBytes);
    for (int i=0;i<rows*Columns;++i) {
        const int x=int((i%Columns+.5)*frame.width()/Columns);
        const int y=frame.height()-1-int((i/Columns+.5)*frame.height()/rows);
        const auto color=frame.pixel(x,y);
        for (int yy=y-1;yy<=y+1;++yy)
            for (int xx=x-1;xx<=x+1;++xx)
                if ((frame.pixel(xx,yy)&0xffffff)!=(color&0xffffff)) return {};
        bytes.append(char(qRed(color))).append(char(qGreen(color))).append(char(qBlue(color)));
    }
    const char *p=bytes.constData();
    if (qFromLittleEndian<quint32>(p)!=signature || qFromLittleEndian<quint32>(p+Checksum)!=checksum(bytes)) return {};
    if (bytes==waiting) return {{"state","not-reached"}};
    const auto seq=qFromLittleEndian<quint32>(p+4);
    const auto runtime=numeric(p+8);
    const auto line=qFromLittleEndian<quint32>(p+16);
    if ((p[20]!=1 && p[20]!=2) || !seq || !std::isfinite(runtime) || runtime<0 || !line) return {};
    const bool error=p[20]==2;
    QJsonObject sample{{"state",error ? "exception" : "observed"},{"sequence",qint64(seq)},
                       {"seconds",runtime},{"line",qint64(line)}};
    if (error) {
        sample.insert("message",stringValue(QByteArrayView(bytes).sliced(RowBytes)));
        sample.insert("truncated",bool(p[RowBytes+1]));
    } else {
        QJsonArray values;
        for (int i=0;i<watches.size();++i)
            values.append(observation(QByteArrayView(bytes).sliced((i+1)*RowBytes,RowBytes),watches[i]));
        sample.insert("values",values);
    }
    return sample;
}

QJsonObject NativePreview::watch(scene::Document &doc,const QString &player,const QJsonObject &request,
                                 const QString &scratchRoot,const std::function<void(const QJsonObject &)> &onSample)
{
    require(!status().value("active").toBool(),"Stop the current native preview before debugging");
    ScriptProbe probe(doc,request);
    QJsonArray samples;
    int frames=0,discarded=0,ready=0;
    qint64 last=-1,sequence=0;
    startSession(&doc,player,probe.size(),scratchRoot,false,[&](const QTemporaryDir &dir){
        probe.publish(doc,dir);
    });
    try {
        QElapsedTimer timer;
        timer.start();
        const int limit=qMin(20000,3500+(probe.samples-1)*qMax(100,probe.interval));
        while (!cancelled && timer.elapsed()<limit) {
            const auto raw=frame(frames ? 2200 : 8000);
            const auto sample=probe.decode(raw.pixels);
            ++frames;
            if (sample.isEmpty()) {++discarded; continue;}
            if (sample.value("state")=="not-reached") {++ready; continue;}
            const auto count=sample.value("sequence").toInteger();
            const bool failed=sample.value("state")=="exception";
            if (count<=sequence || (!failed && last>=0 && timer.elapsed()-last<probe.interval)) continue;
            sequence=count;
            samples.append(sample);
            if (onSample) onSample(sample);
            if (failed || samples.size()>=probe.samples) break;
            last=timer.elapsed();
        }
        if (cancelled) throw Error("Script observation cancelled");
        stop();
    } catch (...) {
        stop();
        throw;
    }
    auto result=probe.summary;
    result.insert("state",samples.isEmpty() ? QJsonValue(ready ? "not-reached" : "unreadable") :
                                             samples.last().toObject().value("state"));
    result.insert("samples",samples);
    result.insert("capturedFrames",frames);
    result.insert("rejectedFrames",discarded);
    result.insert("waitingFrames",ready);
    result.insert("complete",samples.size()==probe.samples && result.value("state")=="observed");
    return result;
}
} // namespace wpe
