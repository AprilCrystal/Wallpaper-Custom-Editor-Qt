// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rig.h"
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace wpe::scene::rig {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using pkg::Error;

void require(bool ok,const QString &why)
{
    if (!ok) throw Error(why);
}

void fields(const Obj &step,const QStringList &allowed)
{
    for (auto it=step.begin();it!=step.end();++it)
        require(it.key()=="op" || allowed.contains(it.key()),"Unsupported puppet field: "+it.key());
}

int index(const Obj &step,const QString &name)
{
    int n=step.value(name).toInt(-1);
    require(n>=0,"Expected non-negative "+name);
    return n;
}

double real(const Obj &step,const QString &name,double low=-1000000,double high=1000000)
{
    auto v=step.value(name);
    require(v.isDouble() && v.toDouble()>=low && v.toDouble()<=high,"Invalid puppet "+name);
    return v.toDouble();
}

bool flag(const Obj &step,const QString &name,bool fallback=false)
{
    if (!step.contains(name)) return fallback;
    require(step.value(name).isBool(),"Expected boolean "+name);
    return step.value(name).toBool();
}

QString title(const Obj &s)
{
    const QString name=s.value("name").toString();
    require(!name.trimmed().isEmpty() && name.size()<=256 && !name.contains(QChar::Null) && name.isValidUtf16(),
            "Expected an animation layer name");
    return name;
}

class Batch {
public:
    explicit Batch(Draft &draft) : d(draft), m(d.model) {}

    void run(const Arr &steps)
    {
        require(!d.locked,"Layer is locked");
        require(!steps.isEmpty() && steps.size()<=4096,"Expected 1 to 4096 rig edits");
        for (const auto &value : steps) {
            auto step=value.toObject();
            const auto op=step.value("op").toString();
            if (op=="vertex") vertex(step);
            else if (op=="weights") weights(step);
            else if (op=="paint") paint(step);
            else if (op=="bind") bind(step);
            else if (op=="frame") frame(step);
            else if (op=="tween") tween(step);
            else if (op=="clip") clip(step);
            else if (op=="attach" || op=="detach" || op=="play") playback(op,step);
            else throw Error("Unknown puppet operation: "+op);
        }
        m.setModes(modes);
        m.pose();
    }

private:
    Draft &d;
    Model &m;
    QMap<int,QString> modes;
    qint64 work=32000000;

    void spend(qint64 amount)
    {
        work-=amount;
        require(work>=0,"Puppet batch is too large. Split the edits into smaller gestures");
    }

    int bone(const Obj &step) const
    {
        int b=index(step,"bone");
        require(b<m.bones.size(),"Unknown bone");
        return b;
    }

    void vertex(const Obj &s)
    {
        fields(s,{"index","x","y"});
        const int i=index(s,"index");
        const auto old=m.vertex(i).point;
        require(s.contains("x") || s.contains("y"),"Supply a vertex coordinate");
        m.moveVertex(i,s.contains("x") ? float(real(s,"x")) : old.x(),
                     s.contains("y") ? float(real(s,"y")) : old.y());
    }

    void weights(const Obj &s)
    {
        fields(s,{"index","influences"});
        const auto list=s.value("influences").toArray();
        require(list.size()>=1 && list.size()<=4,"Supply one to four bone weights");
        std::array<int,4> ids{};
        std::array<float,4> values{};
        QSet<int> seen;
        double total=0;
        for (int j=0;j<list.size();++j) {
            const auto item=list.at(j).toObject();
            require(item.size()==2,"Expected bone and weight");
            int b=bone(item);
            require(!seen.contains(b),"Duplicate bone");
            seen.insert(b);
            ids[j]=b;
            values[j]=float(real(item,"weight",0,1));
            total+=values[j];
        }
        require(total>1e-8,"At least one bone must have positive weight");
        for (auto &v : values) v=float(v/total);
        m.assign(index(s,"index"),ids,values);
    }

    // One falloff per vertex for an entire stroke, irrespective of the
    // number of pointer events. Only explicit painting can evict a slot.
    void paint(const Obj &s)
    {
        fields(s,{"bone","radius","strength","points"});
        const int b=bone(s);
        const float radius=float(real(s,"radius",0.001,1000000));
        const float strength=float(real(s,"strength",-1,1));
        const auto input=s.value("points").toArray();
        require(input.size()>=1 && input.size()<=4096,"Expected a stroke with 1 to 4096 points");
        spend(qint64(input.size())*m.count);
        QList<QVector2D> points;
        for (const auto &p : input) {
            const auto xy=p.toObject();
            require(xy.size()==2,"Expected stroke coordinates");
            points.append(QVector2D(float(real(xy,"x")),float(real(xy,"y"))));
        }
        if (!strength) return;
        for (int i=0;i<m.count;++i) {
            auto v=m.vertex(i);
            const auto point=v.point.toVector2D();
            float distance=(point-points.constFirst()).lengthSquared();
            for (int j=1;j<points.size();++j) {
                const auto &start=points.at(j-1);
                const auto delta=points.at(j)-start;
                const float length=delta.lengthSquared();
                if (length==0) continue;
                const float t=qBound(0.f,QVector2D::dotProduct(point-start,delta)/length,1.f);
                distance=qMin(distance,(point-start-t*delta).lengthSquared());
            }
            if (distance>=radius*radius) continue;
            const float amount=strength*(1-std::sqrt(distance)/radius);
            auto &ids=v.bones;
            auto &weights=v.weights;
            int slot=-1;
            for (int j=0;j<4;++j)
                if (ids[j]==b && weights[j]>0) { slot=j; break; }
            if (slot<0) {
                if (amount<=0) continue;
                slot=int(std::min_element(weights.begin(),weights.end())-weights.begin());
                ids[slot]=b;
                weights[slot]=0;
            }
            const float w=qBound(0.f,weights[slot]+amount,1.f);
            float others=0;
            for (int j=0;j<4;++j) if (j!=slot) others+=weights[j];
            if (others<=1.e-8f) continue; // Keep a sole owner bound.
            for (int j=0;j<4;++j) weights[j]=j==slot ? w : (1-w)*weights[j]/others;
            m.assign(i,ids,weights);
        }
    }

    void bind(const Obj &s)
    {
        fields(s,{"bone","x","y","follow"});
        const int b=bone(s);
        const auto old=m.bind(b);
        require(s.contains("x") || s.contains("y"),"Supply a bind coordinate");
        const bool follow=flag(s,"follow",true);
        if (follow) for (const auto &c : std::as_const(m.clips)) spend(c.length+1);
        m.moveBind(b,s.contains("x") ? float(real(s,"x")) : old(0,3),
                   s.contains("y") ? float(real(s,"y")) : old(1,3),follow);
    }

    void frame(const Obj &s)
    {
        fields(s,{"bone","clip","frame","x","y","angle","scaleX","scaleY"});
        const auto &c=m.clip(index(s,"clip"));
        const int b=bone(s), f=index(s,"frame");
        auto v=m.sample(c,b,f);
        require(s.size()>4,"Supply one or more local pose values");
        if (s.contains("x")) v[0]=float(real(s,"x"));
        if (s.contains("y")) v[1]=float(real(s,"y"));
        if (s.contains("angle")) v[5]=float(qDegreesToRadians(real(s,"angle",-360000,360000)));
        if (s.contains("scaleX")) v[6]=float(real(s,"scaleX",-256,256));
        if (s.contains("scaleY")) v[7]=float(real(s,"scaleY",-256,256));
        m.setSample(c,b,f,v);
        spend(m.bones.size());
        m.pose(c.id,f);
    }

    void tween(const Obj &s)
    {
        fields(s,{"bone","clip","frame","end","easing"});
        const auto &c=m.clip(index(s,"clip"));
        const int b=bone(s), first=index(s,"frame"), last=index(s,"end");
        require(last<=c.length && last-first>=2,"Choose two poses with at least one frame between them");
        const auto easing=s.value("easing").toString("linear");
        require((!s.contains("easing") || s.value("easing").isString()) &&
                (easing=="linear" || easing=="smooth"),"Expected linear or smooth");
        spend(qint64(last-first)*m.bones.size());
        const auto a=m.sample(c,b,first), z=m.sample(c,b,last);
        for (int f=first+1;f<last;++f) {
            double t=double(f-first)/(last-first);
            if (easing=="smooth") t=t*t*(3-2*t);
            auto v=m.sample(c,b,f);
            // Keep out-of-plane animation and full authored turns intact.
            for (int k : {0,1,5,6,7}) v[k]=float((1-t)*a[k]+t*z[k]);
            m.setSample(c,b,f,v);
            m.pose(c.id,f);
        }
    }

    void clip(const Obj &s)
    {
        fields(s,{"clip","fps","mode"});
        const auto &c=m.clip(index(s,"clip"));
        require(s.size()>2,"Supply motion playback settings");
        if (s.contains("fps")) m.setFps(c,float(real(s,"fps",1,240)));
        if (s.contains("mode")) {
            const auto mode=s.value("mode").toString();
            require(mode=="loop" || mode=="mirror" || mode=="single","Invalid motion mode");
            modes.insert(c.id,mode);
        }
    }

    void playback(const QString &op,const Obj &s)
    {
        if (op=="attach") {
            fields(s,{"clip","name"});
            const auto &c=m.clip(index(s,"clip"));
            require(d.instances.size()<4096 && d.nextId>0 && d.nextId<=2147483647,"Animation ID limit reached");
            d.instances.append(Obj{{"id",d.nextId++},{"name",s.contains("name") ? title(s) : c.name},
                {"animation",c.id},{"rate",1},{"blend",1},{"visible",true},{"additive",false},
                {"blendin",false},{"blendout",false},{"blendtime",0.5}});
            return;
        }
        const int instance=index(s,"instance");
        int row=0;
        while (row<d.instances.size() && d.instances.at(row).toObject().value("id").toInteger()!=instance) ++row;
        require(row<d.instances.size(),"Unknown animation layer");
        if (op=="detach") {
            fields(s,{"instance"});
            d.instances.removeAt(row);
            return;
        }
        fields(s,{"instance","name","clip","visible","rate","blend","additive","blendin","blendout","blendtime"});
        require(s.size()>2,"Supply playback values");
        auto layer=d.instances.at(row).toObject();
        for (auto it=s.constBegin();it!=s.constEnd();++it) {
            auto k=it.key();
            if (k=="op" || k=="instance") continue;
            QJsonValue value;
            if (k=="clip") {
                value=m.clip(index(s,"clip")).id;
                k="animation";
            } else if (k=="name") value=title(s);
            else if (k=="rate") value=real(s,k,-32,32);
            else if (k=="blend") value=real(s,k,0,1);
            else if (k=="blendtime") value=real(s,k,0,3600);
            else value=flag(s,k);
            auto current=layer.value(k);
            if (current.isObject()) {
                auto wrapped=current.toObject();
                require(wrapped.value("value").type()==value.type(),"Unexpected bound field: "+k);
                wrapped.insert("value",value);
                layer.insert(k,wrapped);
            } else {
                require(current.isUndefined() || current.type()==value.type(),"Unexpected playback type: "+k);
                layer.insert(k,value);
            }
        }
        d.instances.replace(row,layer);
    }
};
} // namespace

void Draft::apply(const QJsonArray &steps)
{
    auto next=*this;
    Batch(next).run(steps);
    *this=std::move(next);
}
} // namespace wpe::scene::rig
