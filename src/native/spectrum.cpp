// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "spectrum.h"
#include "preview.h"
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace wpe {
namespace {
using pkg::Error;
constexpr int Header=24;
constexpr int bytesFor(int bands) { return Header+bands*3*4; }

int parameter(const QJsonObject &request,const QString &name,int fallback,int min,int max)
{
    const auto n=request.contains(name) ? request.value(name).toInt(-1) : fallback;
    if (n<min || n>max) throw Error("Invalid spectrum parameter: "+name);
    return n;
}

QString sampleScript(int bands,quint32 signature)
{
    // Keep all three channels from one update, including values above unity.
    // A new immutable packet is published only after all its bytes are ready.
    auto script=QStringLiteral(R"JS('use strict';
const buffers=engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_@bands);
let sequence=0;
export function update(value) {
    const bytes=new Uint8Array(@size);
    const view=new DataView(bytes.buffer);
    view.setUint32(0,@signature,true);
    view.setUint32(4,++sequence,true);
    view.setFloat64(8,engine.runtime,true);
    view.setUint32(16,@bands,true);
    for (let i=0;i<@bands;i++) {
        view.setFloat32(24+i*12,buffers.left[i],true);
        view.setFloat32(28+i*12,buffers.right[i],true);
        view.setFloat32(32+i*12,buffers.average[i],true);
    }
    let hash=2166136261;
    for (let i=0;i<bytes.length;i++) {
        if (i<20 || i>=24) hash=Math.imul(hash^bytes[i],16777619);
    }
    view.setUint32(20,hash>>>0,true);
    shared.wpeSpectrum=bytes;
    return value;
}
)JS");
    return script.replace("@bands",QString::number(bands)).replace("@size",QString::number(bytesFor(bands)))
                 .replace("@signature",QString::number(signature));
}

template<typename T,typename UInt>
T number(const char *bytes)
{
    const auto bits=qFromLittleEndian<UInt>(bytes);
    T value;
    static_assert(sizeof(value)==sizeof(bits));
    std::memcpy(&value,&bits,sizeof(value));
    return value;
}
} // namespace

SpectrumProbe::SpectrumProbe(const QJsonObject &request)
    : bands(parameter(request,"bands",32,16,64)),count(parameter(request,"samples",30,1,160)),
      interval(parameter(request,"intervalMs",50,0,500)),signature(QRandomGenerator::global()->generate()|1u),
      document("WPE AudioBuffers",size().width(),size().height(),"#000000")
{
    if (!request.value("listen").toBool()) throw Error("Explicit listen=true required to read the native spectrum");
    if (bands!=16 && bands!=32 && bands!=64) throw Error("Expected 16, 32 or 64 audio bands");
    if ((count-1)*interval>20000) throw Error("Spectrum duration exceeds 20 seconds");
    const auto add=[&](int id,const QString &origin,const QString &size,const QString &script){
        document.appendLayer({{"id",id},{"name","Spectrum "+QString::number(id)},{"solid",true},
            {"image","models/util/solidlayer.json"},{"size",size},{"origin",origin},
            {"color",QJsonObject{{"value","0 0 0"},{"script",script}}},
            {"copybackground",false},{"castshadow",false}},{});
    };
    add(1,"3 3 0","4 4",sampleScript(bands,signature));
    const int cells=bytesFor(bands)/3, rows=(cells+Columns-1)/Columns;
    for (int i=0;i<cells;++i) {
        const int x=int((i%Columns+.5)*size().width()/Columns);
        const int y=int((i/Columns+.5)*size().height()/rows);
        const auto read=QStringLiteral("export function update(value) {const a=shared.wpeSpectrum; return a ? "
            "new Vec3(a[%1]/255,a[%2]/255,a[%3]/255) : value;}").arg(3*i).arg(3*i+1).arg(3*i+2);
        add(i+2,QString("%1 %2 0").arg(x).arg(y),"24 12",read);
    }
}

QJsonObject SpectrumProbe::decode(const QImage &image) const
{
    if (image.size()!=size()) return {};
    const int cells=bytesFor(bands)/3, rows=(cells+Columns-1)/Columns;
    QByteArray bytes;
    bytes.reserve(bytesFor(bands));
    for (int i=0;i<cells;++i) {
        const int x=int((i%Columns+.5)*image.width()/Columns);
        const int y=image.height()-1-int((i/Columns+.5)*image.height()/rows);
        const auto color=image.pixel(x,y);
        for (int yy=y-1;yy<=y+1;++yy)
            for (int xx=x-1;xx<=x+1;++xx)
                if ((image.pixel(xx,yy)&0xffffff)!=(color&0xffffff)) return {};
        bytes.append(char(qRed(color))).append(char(qGreen(color))).append(char(qBlue(color)));
    }
    const char *p=bytes.constData();
    if (qFromLittleEndian<quint32>(p)!=signature || qFromLittleEndian<quint32>(p+16)!=quint32(bands)) return {};
    quint32 hash=2166136261u;
    for (int i=0;i<bytes.size();++i) if (i<20 || i>=Header) hash=(hash^quint8(p[i]))*16777619u;
    if (hash!=qFromLittleEndian<quint32>(p+20)) return {};
    const auto sequence=qFromLittleEndian<quint32>(p+4);
    const double seconds=number<double,quint64>(p+8);
    if (!sequence || !std::isfinite(seconds) || seconds<0) return {};
    QJsonArray channels[3];
    for (int i=0;i<3*bands;++i) {
        const auto value=number<float,quint32>(p+Header+i*4);
        if (!std::isfinite(value) || value<0) return {};
        channels[i%3].append(value);
    }
    QJsonArray stereo;
    for (int i=0;i<bands;++i)
        stereo.append((channels[0].at(i).toDouble()+channels[1].at(i).toDouble())*.5);
    return {{"sequence",qint64(sequence)},{"seconds",seconds},{"stereo",stereo},
            {"left",channels[0]},{"right",channels[1]},{"average",channels[2]}};
}

QJsonObject NativePreview::spectrum(const QString &player,const QJsonObject &request,
                                   const QString &scratchRoot,const std::function<void(const QJsonObject &)> &onSample)
{
    if (status().value("active").toBool()) throw Error("Stop the current preview before reading the spectrum");
    QElapsedTimer elapsed;
    elapsed.start();
    SpectrumProbe probe(request);
    QJsonArray samples;
    int frames=0,rejected=0;
    qint64 last=-1,sequence=0;
    startSession(&probe.document,player,probe.size(),scratchRoot,false,[&](const QTemporaryDir &dir){
        probe.document.exportProject(dir.filePath("project"),"packed","WPE AudioBuffers");
    });
    try {
        QElapsedTimer time;
        time.start();
        const int limit=5000+(probe.count-1)*qMax(100,probe.interval);
        while (!cancelled && time.elapsed()<limit && samples.size()<probe.count) {
            const auto raw=frame(frames ? 2500 : 8000);
            ++frames;
            if (last>=0 && time.elapsed()-last<probe.interval) continue;
            auto sample=probe.decode(raw.pixels);
            if (sample.isEmpty()) {++rejected; continue;}
            const auto seq=sample.value("sequence").toInteger();
            if (seq<=sequence) continue;
            sequence=seq;
            last=time.elapsed();
            sample.insert("elapsedMs",elapsed.elapsed());
            samples.append(sample);
            if (onSample) onSample(sample);
        }
        if (cancelled) throw Error("Spectrum sampling cancelled");
        stop();
    } catch (...) {
        stop();
        throw;
    }
    const bool complete=samples.size()==probe.count;
    return {{"source","Wallpaper Engine AudioBuffers"},{"bands",probe.bands},{"requested",probe.count},
            {"intervalMs",probe.interval},{"capturedFrames",frames},{"rejectedFrames",rejected},
            {"samples",samples},{"complete",complete},{"state",complete ? "observed" :
                samples.isEmpty() ? "unreadable" : "partial"}};
}
} // namespace wpe
