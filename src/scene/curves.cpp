// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "timeline.h"
#include "pkg/archive.h"
#include <algorithm>
#include <cmath>

namespace wpe::scene::timeline {
using pkg::Error;

QString channel(int index)
{
    return "c"+QString::number(index);
}

QJsonObject option(const QJsonObject &animation)
{
    return animation.value("options").toObject();
}

QString interpolation(const QJsonObject &key)
{
    if (key.value("step").toBool()) return "step";
    const auto a=key.value("back").toObject(),b=key.value("front").toObject();
    if (!a.value("enabled").toBool() && !b.value("enabled").toBool()) return "linear";
    if (a.value("enabled").toBool() && b.value("enabled").toBool() &&
        a.value("magic").toBool() && b.value("magic").toBool()) return "smooth";
    return "custom";
}

QJsonArray components(const QJsonValue &base)
{
    if (base.isDouble() && std::isfinite(base.toDouble())) return {base};
    if (!base.isString()) return {};
    const auto parts=base.toString().simplified().split(' ');
    if (parts.size()<2 || parts.size()>4) return {};
    QJsonArray values;
    for (const auto &s : parts) {
        bool valid=false;
        auto v=s.toDouble(&valid);
        if (!valid || !std::isfinite(v)) return {};
        values.append(v);
    }
    return values;
}

QJsonArray effectiveKeys(const QJsonObject &animation,int axis)
{
    auto keys=animation.value(channel(axis)).toArray();
    const auto o=option(animation);
    if (keys.isEmpty() || !o.value("wraploop").toBool()) return keys;
    const auto length=o.value("length").toInt();
    const auto first=keys.at(0).toObject();
    while (!keys.isEmpty() && keys.last().toObject().value("frame").toInt()>=length) keys.removeLast();
    auto incoming=first.value("front").toObject();
    for (const auto field : {"x","y"}) incoming.insert(field,-incoming.value(field).toDouble());
    keys.append(QJsonObject{{"frame",length},{"value",first.value("value")},{"back",incoming},{"virtual",true}});
    return keys;
}

namespace {
double cubic(double a,double b,double c,double d,double u)
{
    const auto v=1-u;
    return v*v*(v*a+3*u*b)+u*u*(3*v*c+u*d);
}

double integralFrame(const QJsonArray &keys,int frame)
{
    int first=0,last=keys.size();
    while (first<last) {
        const int i=(first+last)/2;
        if (keys.at(i).toObject().value("frame").toInt()<=frame) first=i+1;
        else last=i;
    }
    if (!first) return keys.first().toObject().value("value").toDouble();
    const auto a=keys.at(first-1).toObject();
    const auto start=a.value("frame").toInt();
    const auto left=a.value("value").toDouble();
    if (first==keys.size() || start==frame) return left;
    const auto b=keys.at(first).toObject();
    if (b.value("step").toBool()) return left;
    const auto right=b.value("value").toDouble();
    const double x=double(frame-start)/(b.value("frame").toInt()-start);
    const auto front=a.value("front").toObject(),back=b.value("back").toObject();
    const bool out=front.value("enabled").toBool(),in=back.value("enabled").toBool();
    if (!out && !in) return left+(right-left)*x;
    // The time axis is normalized to the current segment. A disabled
    // handle coincides with that key. Vertical offsets use property units.
    const double p=out ? front.value("x").toDouble()/2 : 0;
    const double q=in ? 1+back.value("x").toDouble()/2 : 1;
    double lo=0,hi=1;
    for (int i=0;i<32;++i) {
        const double u=(lo+hi)/2;
        if (cubic(0,p,q,1,u)<x) lo=u;
        else hi=u;
    }
    return cubic(left,left+(out ? front.value("y").toDouble() : 0),
                 right+(in ? back.value("y").toDouble() : 0),right,(lo+hi)/2);
}
} // namespace

double evaluate(const QJsonArray &keys,double frame)
{
    if (keys.isEmpty() || !std::isfinite(frame) || frame<0 || frame>MaxLength)
        throw Error("Invalid channel or sample position");
    const int whole=int(std::floor(frame));
    const auto current=integralFrame(keys,whole);
    return frame==whole ? current : current+(integralFrame(keys,whole+1)-current)*(frame-whole);
}

QJsonObject sample(const QJsonObject &description,double frame)
{
    if (!description.value("editable").toBool()) throw Error("Unsupported timeline format");
    const auto animation=description.value("animation").toObject(),settings=option(animation);
    if (settings.isEmpty()) throw Error("No animation on this property");
    if (!std::isfinite(frame) || frame<0 || frame>MaxLength*1000.) throw Error("Invalid playback frame");
    const auto mode=settings.value("mode").toString();
    const int length=settings.value("length").toInt();
    double cursor=frame;
    if (cursor>length) {
        if (mode=="single") cursor=length;
        if (mode=="mirror") cursor=length-std::abs(length-std::fmod(frame,2.*length));
        if (mode=="loop") cursor=std::fmod(frame,length);
    }
    const auto base=description.value("base").toArray();
    QJsonArray raw,result;
    for (int axis=0;axis<base.size();++axis) {
        double value=evaluate(effectiveKeys(animation,axis),cursor);
        raw.append(value);
        if (animation.value("relative").toBool()) value+=base.at(axis).toDouble();
        result.append(value);
    }
    return {{"id",description.value("id")},{"path",description.value("path")},{"frame",cursor},
            {"seconds",cursor/settings.value("fps").toDouble()},{"channels",raw},{"values",result},
            {"source","curve"},{"script",description.value("script")},{"bound",description.value("bound")}};
}
} // namespace wpe::scene::timeline
