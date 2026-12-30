// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigbuild.h"
#include "authoring.h"
#include "texture/texture.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJsonDocument>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>

namespace wpe::scene::rig {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;

void check(bool ok,const QString &why)
{
    if (!ok) throw pkg::Error(why);
}

void only(const Obj &row,const QStringList &keys)
{
    for (auto it=row.begin();it!=row.end();++it)
        check(keys.contains(it.key()),"未知的网格设置项 "+it.key());
}

int integer(const Obj &row,const QString &key,int low,int high,int fallback)
{
    const int result=row.contains(key) ? row.value(key).toInt(low-1) : fallback;
    check(result>=low && result<=high,QString("%1 需为 %2 至 %3 的整数").arg(key).arg(low).arg(high));
    return result;
}

QString title(const Obj &item,const QString &fallback)
{
    const auto name=item.contains("name") ? item.value("name").toString().trimmed() : fallback;
    check(!name.isEmpty() && name.isValidUtf16() && name.toUtf8().size()<=128 &&
          !name.contains(QChar::Null) && !name.contains('\n') && !name.contains('\r'),
          "请输入有效名称，最长为 128 个 UTF-8 字节。");
    return name;
}

struct Joint {
    QString name;
    int parent;
    QPointF position,local;
    // Axis-aligned local bounds for the vertices influenced by this bone.
    QPointF low,high;
    bool used=false;
    void cover(QPointF p)
    {
        p-=position;
        if (!used) low=high=p;
        else {
            low=QPointF(qMin(p.x(),low.x()),qMin(p.y(),low.y()));
            high=QPointF(qMax(p.x(),high.x()),qMax(p.y(),high.y()));
        }
        used=true;
    }
};

struct Motion {
    QString name,mode;
    float fps;
    int end;
};

struct Plan {
    int cols,rows;
    bool smooth,play;
    QList<Joint> bones;
    QList<Motion> actions;
};

Plan settings(const Obj &row)
{
    only(row,{"columns","rows","binding","bones","motions","play"});
    Plan plan;
    plan.cols=integer(row,"columns",1,128,12);
    plan.rows=integer(row,"rows",1,128,8);
    const auto method=row.contains("binding") ? row.value("binding").toString() : QString("smooth");
    check(method=="smooth" || method=="rigid","初始权重需要选择平滑或刚性。");
    plan.smooth=method=="smooth";
    check(!row.contains("play") || row.value("play").isBool(),"播放开关应为布尔值。");
    plan.play=row.value("play").toBool(true);
    const auto chain=row.value("bones").toArray();
    check(!chain.isEmpty() && chain.size()<=64,"请设置 1 至 64 根骨骼。");
    QSet<QString> names;
    for (const auto &v : chain) {
        const int index=plan.bones.size();
        auto item=v.toObject();
        only(item,{"name","parent","x","y"});
        const int parent=integer(item,"parent",index==0 ? -1 : 0,index-1,index-1);
        const auto name=title(item,"Bone "+QString::number(index+1));
        check(!names.contains(name),"骨骼名称重复，请分别命名。");
        names.insert(name);
        const double x=item.value("x").toDouble(1e9),y=item.value("y").toDouble(1e9);
        check(std::abs(x)<=100000 && std::abs(y)<=100000,"关节位置无效。");
        const QPointF p(x,y);
        const auto local=parent<0 ? p : p-plan.bones.at(parent).position;
        plan.bones.append(Joint{name,parent,p,local,{},{}});
    }
    names.clear();
    const auto actions=row.contains("motions") ? row.value("motions").toArray() : Arr{Obj{}};
    check(!actions.isEmpty() && actions.size()<=16,"请设置 1 至 16 个动作。");
    qint64 samples=0;
    for (const auto &v : actions) {
        check(v.isObject(),"动作设置无效。");
        auto item=v.toObject();
        only(item,{"name","mode","fps","lastFrame"});
        const auto name=title(item,"Motion "+QString::number(plan.actions.size()+1));
        check(!names.contains(name),"动作名称重复，请分别命名。");
        names.insert(name);
        const auto mode=item.contains("mode") ? item.value("mode").toString() : QString("loop");
        check(mode=="loop" || mode=="mirror" || mode=="single","动作播放方式无效。");
        const double fps=item.contains("fps") ? item.value("fps").toDouble() : 30;
        check(fps>=1 && fps<=240,"帧率应在 1 至 240 之间。");
        const int end=integer(item,"lastFrame",1,36000,60);
        samples+=(end+1)*plan.bones.size();
        check(samples<=1048576,"动作数据超过 1,048,576 个骨骼采样，请减少帧数或骨骼数。");
        plan.actions.append(Motion{name,mode,float(fps),end});
    }
    return plan;
}

struct Blend {
    std::array<quint32,4> ids{};
    std::array<float,4> weights{};
};

Blend nearest(QList<Joint> &bones,QPointF point,bool smooth)
{
    std::array<double,4> d;
    d.fill(std::numeric_limits<double>::max());
    Blend found;
    const int count=smooth ? qMin(4,int(bones.size())) : 1;
    // Stable nearest-neighbour ties, then inverse squared distance. A
    // coincident vertex belongs entirely to its joint.
    for (int i=0;i<bones.size();++i) {
        const auto delta=point-bones.at(i).position;
        const double value=QPointF::dotProduct(delta,delta);
        if (value>=d[count-1]) continue;
        int slot=count-1;
        while (slot && value<d[slot-1]) {
            d[slot]=d[slot-1];
            found.ids[slot]=found.ids[slot-1];
            --slot;
        }
        d[slot]=value;
        found.ids[slot]=quint32(i);
    }
    if (d[0]<1e-12 || count==1) {
        found.weights[0]=1;
        bones[found.ids[0]].cover(point);
        for (int k=1;k<4;++k) found.ids[k]=0;
    } else {
        double sum=0;
        for (int k=0;k<count;++k) sum+=1/d[k];
        for (int k=0;k<count;++k) {
            found.weights[k]=float(1/(d[k]*sum));
            bones[found.ids[k]].cover(point);
        }
    }
    return found;
}

// MDLV0019 is the smallest complete skinned layout seen in the corpus.
// No opaque tails are synthesized from other editors or copied from a sample.
QByteArray encode(Plan &plan,QSize size,const QString &material)
{
    QByteArray bytes;
    QDataStream out(&bytes,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    auto u=[&](quint32 n){out<<n;};
    auto str=[&](const QString &s) {
        auto field=s.toUtf8();
        field.append('\0');
        out.writeRawData(field.constData(),field.size());
    };
    auto block=[&](const QString &tag,auto body) {
        str(tag);
        const auto endField=out.device()->pos();
        u(0);
        body();
        qToLittleEndian<quint32>(quint32(out.device()->pos()),bytes.data()+endField);
    };
    auto matrix=[&](QPointF p,float z) {
        for (int i=0;i<16;++i)
            out<<(i%5==0 ? 1.f : i==12 ? float(p.x()) : i==13 ? float(p.y()) : i==14 ? z : 0.f);
    };
    auto emptyBounds=[&]{for (int i=0;i<6;++i) out<<0.f;};
    str("MDLV0019");
    u(0x01800009); u(1); u(1);
    str(material);
    u(0); emptyBounds();
    u(0x0180000f);
    u((plan.cols+1)*(plan.rows+1)*80);
    for (int j=0;j<=plan.rows;++j) {
        const double v=double(j)/plan.rows;
        for (int i=0;i<=plan.cols;++i) {
            const double s=double(i)/plan.cols;
            const QPointF p((s-.5)*size.width(),(v-.5)*size.height());
            const auto blend=nearest(plan.bones,p,plan.smooth);
            out<<float(p.x())<<float(p.y())<<0.f;
            out<<0.f<<0.f<<1.f<<1.f<<0.f<<0.f<<1.f;
            for (auto b : blend.ids) u(b);
            for (auto w : blend.weights) out<<w;
            out<<float(s)<<float(1-v);
        }
    }
    u(plan.cols*plan.rows*12);
    for (int j=0;j<plan.rows;++j)
        for (int i=0;i<plan.cols;++i) {
            const int a=j*(plan.cols+1)+i,b=a+plan.cols+1;
            out<<quint16(a)<<quint16(a+1)<<quint16(b+1);
            out<<quint16(a)<<quint16(b+1)<<quint16(b);
        }
    block("MDLS0002",[&] {
        out<<quint16(plan.bones.size())<<quint16(0);
        for (const auto &bone : std::as_const(plan.bones)) {
            str(bone.name);
            u(1); u(quint32(bone.parent)); u(64);
            matrix(bone.local,0.f);
            str({});
        }
        out<<quint16(0)<<quint8(0)<<quint32(0)<<quint16(0)<<quint16(0);
        out<<quint8(1);
        for (const auto &bone : std::as_const(plan.bones)) {
            const QPointF radii=(bone.high-bone.low)*.5;
            const float x=qMax(.5f,float(radii.x())),y=qMax(.5f,float(radii.y()));
            const float z=qMin(x,y);
            out<<x<<y<<z;
            matrix((bone.high+bone.low)*.5,z);
        }
        out<<quint8(1);
        for (int i=0;i<plan.bones.size();++i) u(i);
    });
    block("MDLA0005",[&] {
        u(plan.actions.size());
        int id=0;
        for (const auto &a : std::as_const(plan.actions)) {
            u(++id); u(0);
            str(a.name); str(a.mode);
            out<<a.fps;
            u(a.end); u(0); u(plan.bones.size());
            for (const auto &bone : std::as_const(plan.bones)) {
                u(0); u(36*(a.end+1));
                for (int f=0;f<=a.end;++f)
                    out<<float(bone.local.x())<<float(bone.local.y())<<0.f<<0.f<<0.f<<0.f<<1.f<<1.f<<1.f;
            }
            u(0);
            out<<quint8(0)<<quint8(0);
            emptyBounds(); u(0);
        }
    });
    out<<quint8(0);
    check(out.status()==QDataStream::Ok && out.device()->pos()==bytes.size() && bytes.size()<=Model::MaxBytes,
          "无法生成有效的骨骼模型。");
    return bytes;
}

QString plain(QJsonValue value)
{
    return value.isObject() ? value.toObject().value("value").toString() : value.toString();
}
} // namespace

Source Source::open(Document &doc,qint64 id)
{
    Source s;
    s.locked=doc.locked(id);
    s.id=id;
    s.nextId=availableObjectId(doc).value_or(-1);
    const auto layer=doc.get(id,"").toObject();
    s.image=plain(layer.value("image"));
    check(s.image.startsWith("models/") && !s.image.startsWith("models/util/") &&
          s.image.endsWith(".json",Qt::CaseInsensitive),"请选中普通图片图层。");
    s.descriptor=doc.assets().readEntry(s.image,2*1024*1024);
    const auto model=json::object(s.descriptor,s.image);
    check(!model.contains("puppet"),"图层已有骨骼或网格，按 Ctrl+F11 继续编辑。");
    const auto anim=layer.value("animationlayers");
    check(anim.isUndefined() || (anim.isArray() && anim.toArray().isEmpty()),
          "图层已有播放实例，无法安全地创建骨骼。");
    s.material=plain(model.value("material"));
    check(s.material.startsWith("materials/") && s.material.endsWith(".json",Qt::CaseInsensitive) &&
          s.material.toUtf8().size()<=4096,"图片材质路径无效。");
    const auto material=doc.assets().readEntry(s.material,2*1024*1024);
    const auto passes=json::object(material,s.material).value("passes").toArray();
    check(passes.size()==1,"请选中单通道的普通图片图层。");
    const auto pass=passes.first().toObject();
    s.shader=plain(pass.value("shader"));
    check(s.shader=="genericimage4" || s.shader=="genericimage3" || s.shader=="genericimage2",
          "请选用原生普通图片材质。");
    const auto tex=pass.value("textures").toArray();
    check(tex.size()==1 && !plain(tex.first()).isEmpty(),"图片必须具有单一的本地贴图。");
    s.texture="materials/"+plain(tex.first())+".tex";
    texture::Store store(doc.assets());
    const auto info=store.info(s.texture);
    check(info.codec!="MP4" && info.pages.size()==1 && info.frames.isEmpty() && !(info.flags&4),
          "视频和帧图集不能直接创建单图网格。");
    s.size=info.size();
    s.storage=info.storage;
    const auto w=s.size.width(),h=s.size.height();
    check(w>0 && h>0 && w<=8192 && h<=8192 && qint64(w)*h<=32*1024*1024,
          "图片过大，最多 8192 像素边长和 32 Mi 像素。");
    check(model.value("autosize").toBool() || (model.value("width").toInt()==w && model.value("height").toInt()==h),
          "非自动尺寸模型应与图片的有效尺寸相符。");
    s.pixels=store.image(s.texture);
    check(!s.pixels.isNull() && s.pixels.size()==s.size,"无法读取完整图片。");
    // Hash the actual visible image as well as the descriptor and material.
    // Unrelated layers can change without invalidating the draft unless the
    // next playback instance would be assigned a different ID.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QJsonDocument(Obj{{"layer",layer},{"next",s.nextId},{"width",w},{"height",h}}).toJson(QJsonDocument::Compact));
    hash.addData(s.descriptor);
    hash.addData(material);
    const auto rgba=s.pixels.convertToFormat(QImage::Format_RGBA8888);
    for (int i=0;i<h;++i)
        hash.addData(QByteArrayView(reinterpret_cast<const char *>(rgba.constScanLine(i)),4*w));
    s.signature=QString::fromLatin1(hash.result().toHex());
    return s;
}

Obj Source::info() const
{
    return {{"id",id},{"image",image},{"material",material},{"texture",texture},{"shader",shader},{"locked",locked},
            {"width",size.width()},{"height",size.height()},{"storageWidth",storage.width()},
            {"storageHeight",storage.height()},{"signature",signature}};
}

void Source::validateRecipe(const Obj &recipe)
{
    settings(recipe);
}

Draft Source::build(const Obj &recipe) const
{
    auto plan=settings(recipe);
    Draft draft;
    draft.id=id;
    draft.nextId=nextId;
    draft.image=image;
    draft.descriptor=descriptor;
    draft.expected=signature;
    draft.model=Model::read(encode(plan,size,material));
    if (plan.play) draft.apply({Obj{{"op","attach"},{"clip",1}}});
    draft.locked=locked;
    return draft;
}
} // namespace wpe::scene::rig
