// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigformat.h"
#include "pkg/archive.h"

#include <QSet>
#include <QtEndian>
#include <QtMath>
#include <cmath>
#include <cstring>

namespace wpe::scene::rig {
namespace {

void check(bool ok,const QString &reason)
{
    if (!ok) throw pkg::Error("Puppet MDL: "+reason);
}

void check(bool ok,const char *reason)
{
    if (!ok) throw pkg::Error(QStringLiteral("Puppet MDL: ")+QString::fromLatin1(reason));
}

quint32 word(const QByteArray &src,int at)
{
    return qFromLittleEndian<quint32>(src.constData()+at);
}

float number(const QByteArray &src,int at)
{
    const auto bits=word(src,at);
    float value;
    static_assert(sizeof(value)==sizeof(bits));
    std::memcpy(&value,&bits,sizeof(value));
    check(std::isfinite(value),"non-finite sample");
    return value;
}

void put(QByteArray &dst,int at,float value)
{
    check(std::isfinite(value),"non-finite result");
    quint32 bits;
    std::memcpy(&bits,&value,sizeof(bits));
    qToLittleEndian(bits,dst.data()+at);
}

struct Reader {
    const QByteArray &src;
    int at, end;

    int take(quint32 bytes)
    {
        if (bytes>quint32(end-at))
            throw pkg::Error("Truncated puppet model at offset "+QString::number(at));
        int pos=at;
        at+=int(bytes);
        return pos;
    }
    quint8 byte() { return quint8(src.at(take(1))); }
    quint16 half() { return qFromLittleEndian<quint16>(src.constData()+take(2)); }
    quint32 u() { return word(src,take(4)); }
    float f() { return number(src,take(4)); }
    bool flag()
    {
        const int b=byte();
        check(b<=1,"unsupported presence flag");
        return b!=0;
    }
    int count(int max)
    {
        auto n=u();
        check(n<=quint32(max),"invalid count or index");
        return int(n);
    }
    QString string(int maxBytes=4096)
    {
        const auto *s=src.constData()+at;
        const auto *zero=static_cast<const char *>(std::memchr(s,0,qMin(end-at,maxBytes+1)));
        check(zero,"unterminated or oversized string");
        const int length=int(zero-s);
        at+=length+1;
        const auto value=QString::fromUtf8(s,length);
        check(value.toUtf8()==QByteArrayView(s,length),"invalid UTF-8 string");
        return value;
    }
    void floats(int n) { for (int i=0;i<n;++i) f(); }
    void done() const { check(at==end,"unrecognized data at offset "+QString::number(at)); }
};

void geometry(Reader &r,Model &out)
{
    const auto stamp=r.string(8);
    check(stamp=="MDLV0019" || stamp=="MDLV0021" || stamp=="MDLV0023","unsupported version "+stamp);
    out.version=stamp.right(2).toInt();
    const auto flags=r.u();
    check(r.u()==1 && r.u()==1,"expected one skin and one mesh");
    out.material=r.string();
    const auto hint=r.u();
    check(hint==0 || hint==4,"unsupported mesh layout");
    r.floats(6);
    const auto format=r.u();
    if (format==0x0180000f && flags==0x01800009) out.stride=80;
    else if (format==15 && flags==9) out.stride=48;
    else check(false,"unknown vertex format");
    const auto size=r.count(out.stride*65535);
    check(size && size%out.stride==0,"invalid vertex buffer");
    out.count=size/out.stride;
    out.vertexStart=r.take(size);
    const auto length=r.count(6*1024*1024);
    check(length>0 && length%6==0,"invalid triangle data");
    for (int i=0;i<length/2;++i) {
        const auto index=r.half();
        check(index<out.count,"triangle vertex out of range");
        out.indices.append(index);
    }

    if (out.version>=21) {
        if (r.flag() && r.flag()) {
            r.take(3);
            check(r.u()==quint32(out.count*12),"invalid secondary UV stream");
            r.take(out.count*12);
            out.secondUv=true;
        }
        if (r.flag()) {
            const int bytes=r.count(16*65536);
            check(bytes%16==0,"invalid part table");
            out.parts=bytes/16;
            for (int part=0;part<out.parts;++part) {
                r.take(8);
                const int start=r.count(length/2);
                const int count=r.count(length/2-start);
                check(start%3==0 && count%3==0,"partial triangle in part");
            }
        }
    }
    if (out.version==23) {
        const int n=r.count(4096);
        for (int mask=0;mask<n;++mask) {
            r.take(8);
            out.masks.append(r.string());
            r.u();
            for (int list=0;list<2;++list) r.take(4*r.count(65536));
        }
    }
}

void skeleton(Reader &r,Model &out,int version)
{
    const int count=r.half();
    check(r.half()==0 && count>0 && count<=1024,"invalid bone header");
    for (int i=0;i<count;++i) {
        Bone bone;
        bone.name=r.string();
        bone.type=r.u();
        const auto parent=r.u();
        check(parent==0xffffffffu || parent<quint32(i),"invalid or cyclic bone parent");
        if (parent!=0xffffffffu) bone.parent=int(parent);
        check(r.u()==64,"invalid bind transform");
        bone.matrix=r.at;
        r.floats(16);
        bone.simulation=!r.string(1024*1024).isEmpty();
        out.bones.append(bone);
    }
    // IK and reference pose records add streams to every clip. Never guess
    // these counts or treat a different layout as plain bone tracks.
    check(!r.half() && !r.flag() && !r.u() && !r.half() && !r.half(),
          "IK or alternate reference pose requires a newer editor");
    if (r.flag()) r.take(76*count);
    if (r.flag()) r.take(4*count);
    if (version>=3 && r.flag()) r.take(4*count);
}

void floatsBlock(Reader &r)
{
    r.u();
    const int length=r.count(Model::MaxBytes);
    check(length%4==0,"misaligned curve");
    r.floats(length/4);
}

void animations(Reader &r,Model &out,int version)
{
    QSet<int> ids;
    const int n=r.count(4096);
    for (int i=0;i<n;++i) {
        Clip a;
        a.id=r.count(0x7fffffff);
        check(a.id>0 && !ids.contains(a.id) && !r.u(),"invalid or duplicate motion id");
        ids.insert(a.id);
        a.name=r.string();
        a.modeOffset=r.at;
        a.mode=r.string(16);
        check(a.mode=="loop" || a.mode=="single" || a.mode=="mirror","unknown play mode");
        a.fpsOffset=r.at;
        const float fps=r.f();
        check(fps>0 && fps<=1000,"invalid motion frame rate");
        a.length=r.count(1000000);
        check(!r.u() && r.u()==quint32(out.bones.size()),"unsupported clip flags or track count");
        for (int b=0;b<out.bones.size();++b) {
            check(!r.u() && r.u()==quint32((a.length+1)*36),"incomplete bone track");
            a.tracks.append(r.at);
            r.floats((a.length+1)*9);
        }
        const int channels=r.count(4096);
        for (int j=0;j<channels;++j) floatsBlock(r);
        a.blendCurves=r.flag();
        if (a.blendCurves)
            for (int j=0;j<out.bones.size();++j) floatsBlock(r);
        check(!r.flag(),"vertex morph stream requires a newer editor");
        r.floats(6);
        a.scalarCurves=version>=6 && r.flag();
        if (a.scalarCurves)
            for (int j=0;j<out.bones.size();++j) floatsBlock(r);
        a.events=r.count(65536);
        for (int event=0;event<a.events;++event) {
            r.u();
            r.string(1024*1024);
        }
        out.clips.append(a);
    }
}

void validateVertices(const Model &m)
{
    check((m.stride==80)==!m.bones.isEmpty(),"mesh and skeleton disagree");
    for (int i=0;i<m.count;++i) {
        const auto v=m.vertex(i);
        if (m.stride==48) continue;
        double total=0;
        for (int k=0;k<4;++k) {
            check(v.bones[k]>=0 && v.bones[k]<m.bones.size() && v.weights[k]>=0,"invalid vertex influence");
            total+=v.weights[k];
        }
        check(std::abs(total-1.0)<0.001,"non-unit vertex weights");
    }
}

int trackOffset(const Clip &clip,int bone,int frame)
{
    check(bone>=0 && bone<clip.tracks.size() && frame>=0 && frame<=clip.length,"pose index out of range");
    return clip.tracks.at(bone)+36*frame;
}

QMatrix4x4 transform(const Values &v)
{
    QMatrix4x4 local;
    local.translate(v[0],v[1],v[2]);
    local.rotate(qRadiansToDegrees(v[5]),0,0,1);
    local.rotate(qRadiansToDegrees(v[4]),0,1,0);
    local.rotate(qRadiansToDegrees(v[3]),1,0,0);
    local.scale(v[6],v[7],v[8]);
    return local;
}

void finite(const QMatrix4x4 &m)
{
    for (int i=0;i<16;++i) check(std::isfinite(m.constData()[i]) && std::abs(m.constData()[i])<1.0e12f,
                                  "invalid cumulative bone transform");
}
} // namespace

Model Model::read(const QByteArray &data)
{
    check(data.size()<=MaxBytes,"file exceeds 64 MiB");
    Model m;
    m.bytes=data;
    Reader r{data,0,int(data.size())};
    geometry(r,m);
    QSet<QString> seen;
    for (;;) {
        auto name=r.string(8);
        if (name.isEmpty()) break;
        const auto kind=name.left(4);
        check(!seen.contains(kind),"duplicate section "+kind);
        seen.insert(kind);
        m.sections.append(name);
        m.endFields.append(r.at);
        const int end=r.count(r.end);
        check(end>=r.at,"invalid section end");
        Reader block{data,r.at,end};
        if (name=="MDLS0002" || name=="MDLS0003" || name=="MDLS0004") {
            skeleton(block,m,name.right(1).toInt());
        } else if (name=="MDAT0001") {
            m.attachments=block.half();
            for (int i=0;i<m.attachments;++i) {
                check(block.half()<m.bones.size(),"attachment bone out of range");
                block.string();
                block.floats(16);
            }
        } else if (name=="MDLA0005" || name=="MDLA0006") {
            check(!m.bones.isEmpty(),"motion without a skeleton");
            animations(block,m,name.right(1).toInt());
        } else if (name=="MDLE0002") {
            block.take(block.u()); // Keep this opaque block byte for byte.
        } else {
            check(false,"unsupported section "+name);
        }
        block.done();
        r.at=end;
    }
    r.done();
    validateVertices(m);
    m.pose();
    return m;
}

Vertex Model::vertex(int index) const
{
    check(index>=0 && index<count,"vertex out of range");
    const int start=vertexStart+index*stride;
    Vertex v;
    v.point={number(bytes,start),number(bytes,start+4),number(bytes,start+8)};
    v.uv={number(bytes,start+stride-8),number(bytes,start+stride-4)};
    if (stride==80)
        for (int k=0;k<4;++k) {
            v.bones[k]=int(word(bytes,start+40+4*k));
            v.weights[k]=number(bytes,start+56+4*k);
        }
    return v;
}

QMatrix4x4 Model::bind(int bone) const
{
    check(bone>=0 && bone<bones.size(),"bone out of range");
    const int start=bones.at(bone).matrix;
    QMatrix4x4 m;
    float *values=m.data();
    for (int k=0;k<16;++k) values[k]=number(bytes,start+4*k);
    check(m.isAffine(),"non-affine bind");
    return m;
}

const Clip &Model::clip(int id) const
{
    for (const auto &item : clips) if (item.id==id) return item;
    throw pkg::Error("Unknown puppet motion "+QString::number(id));
}

float Model::fps(const Clip &motion) const
{
    return number(bytes,motion.fpsOffset);
}

Values Model::sample(const Clip &motion,int bone,int frame) const
{
    const int offset=trackOffset(motion,bone,frame);
    Values values;
    for (int k=0;k<9;++k) values[k]=number(bytes,offset+4*k);
    return values;
}

Pose Model::pose(int clipId,int frame) const
{
    const Clip *motion=clipId<0 ? nullptr : &clip(clipId);
    check(motion || frame==0,"choose a motion to read a frame");
    Pose pose;
    QList<QMatrix4x4> reference;
    for (int i=0;i<bones.size();++i) {
        const int p=bones.at(i).parent;
        auto base=bind(i);
        auto joint=motion ? transform(sample(*motion,i,frame)) : base;
        if (p>=0) {
            base=reference.at(p)*base;
            joint=pose.joints.at(p)*joint;
        }
        bool ok=false;
        const auto inverse=base.inverted(&ok);
        check(ok,"singular bind matrix");
        finite(joint);
        finite(inverse);
        const auto skin=motion ? joint*inverse : QMatrix4x4();
        finite(skin);
        reference.append(base);
        pose.joints.append(joint);
        pose.skin.append(skin);
    }
    return pose;
}

QVector3D Pose::deform(const Vertex &v) const
{
    if (skin.isEmpty()) return v.point;
    QVector3D result;
    float total=0;
    for (int i=0;i<4;++i) {
        if (v.weights[i]==0) continue;
        result+=skin.at(v.bones[i]).map(v.point)*v.weights[i];
        total+=v.weights[i];
    }
    return result/total;
}

void Model::moveVertex(int index,float x,float y)
{
    check(index>=0 && index<count,"vertex out of range");
    const int start=vertexStart+stride*index;
    put(bytes,start,x);
    put(bytes,start+4,y);
}

void Model::assign(int index,const std::array<int,4> &indices,const std::array<float,4> &weights)
{
    check(stride==80 && index>=0 && index<count,"expected a weighted vertex");
    const int start=vertexStart+stride*index;
    for (int k=0;k<4;++k) {
        check(indices[k]>=0 && indices[k]<bones.size(),"unknown bone");
        qToLittleEndian<quint32>(indices[k],bytes.data()+start+40+4*k);
        put(bytes,start+56+4*k,weights[k]);
    }
}

void Model::moveBind(int bone,float x,float y,bool follow)
{
    const auto old=bind(bone);
    const int pos=bones.at(bone).matrix+48;
    put(bytes,pos,x);
    put(bytes,pos+4,y);
    if (!follow) return;
    for (const auto &a : std::as_const(clips)) {
        for (int f=0;f<=a.length;++f) {
            const int offset=trackOffset(a,bone,f);
            if (x!=old(0,3)) put(bytes,offset,number(bytes,offset)+(x-old(0,3)));
            if (y!=old(1,3)) put(bytes,offset+4,number(bytes,offset+4)+(y-old(1,3)));
        }
    }
}

void Model::setSample(const Clip &motion,int bone,int frame,const Values &values)
{
    const int offset=trackOffset(motion,bone,frame);
    for (int k=0;k<9;++k) put(bytes,offset+4*k,values[k]);
}

void Model::setMaterial(const QString &path)
{
    check(path.startsWith("materials/") && path.endsWith(".json") &&
          path.isValidUtf16() && !path.contains(QChar::Null) && path.toUtf8().size()<=4096,
          "invalid material name");
    const auto old=material.toUtf8(),name=path.toUtf8();
    if (old==name) return;
    // Version stamp, flags, one skin, one mesh. Preserve everything from
    // the original NUL through the end, except the absolute section ends.
    constexpr int offset=9+3*4;
    check(bytes.mid(offset,old.size())==old && bytes.at(offset+old.size())=='\0',"material offset");
    auto next=bytes;
    for (int field : std::as_const(endFields)) {
        const auto adjusted=qint64(word(bytes,field))+name.size()-old.size();
        check(adjusted>0 && adjusted<=MaxBytes,"material too long for model");
        qToLittleEndian<quint32>(adjusted,next.data()+field);
    }
    next.replace(offset,old.size(),name);
    *this=read(next);
}

void Model::setFps(const Clip &motion,float fps)
{
    put(bytes,motion.fpsOffset,fps);
}

void Model::setModes(const QMap<int,QString> &modes)
{
    if (modes.isEmpty()) return;
    // Update existing absolute ends before moving bytes. The edits below
    // run in descending offset order so all old offsets stay valid.
    QMap<int,QPair<int,QByteArray>> changes;
    for (auto it=modes.cbegin();it!=modes.cend();++it) {
        const auto &motion=clip(it.key());
        if (it.value()!=motion.mode)
            changes.insert(motion.modeOffset,{int(motion.mode.size()),it.value().toLatin1()});
    }
    if (changes.isEmpty()) return;
    auto next=bytes;
    for (int field : std::as_const(endFields)) {
        const int end=int(word(bytes,field));
        int adjusted=end;
        for (auto it=changes.cbegin();it!=changes.cend() && it.key()<end;++it)
            adjusted+=int(it.value().second.size())-it.value().first;
        qToLittleEndian<quint32>(adjusted,next.data()+field);
    }
    auto it=changes.cend();
    while (it!=changes.cbegin()) {
        --it;
        next.replace(it.key(),it.value().first,it.value().second);
    }
    *this=read(next);
}
} // namespace wpe::scene::rig
