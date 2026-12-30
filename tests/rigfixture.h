// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
#include <QDataStream>

namespace rigfixture {
// Independently constructed two-joint triangle. No workshop or engine files.
inline QByteArray model()
{
    QByteArray raw;
    QDataStream out(&raw,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    auto u=[&](quint32 n) { out<<n; };
    auto str=[&](QByteArray s) { out.writeRawData(s.constData(),s.size()+1); };
    auto block=[&](const char *name,auto write) {
        str(name);
        auto at=out.device()->pos();
        u(0);
        write();
        auto end=out.device()->pos();
        out.device()->seek(at);
        u(end);
        out.device()->seek(end);
    };
    str("MDLV0019");
    u(0x1800009); u(1); u(1);
    str("materials/body.json");
    u(0);
    for (int k=0;k<6;++k) out<<0.f;
    u(0x180000f);
    u(3*80);
    for (int i=0;i<3;++i) {
        out<<(i==0 ? -32.f : 32.f)<<(i==2 ? 32.f : -32.f)<<0.f;
        out<<0.f<<0.f<<1.f<<1.f<<0.f<<0.f<<1.f;
        u(i==0 ? 0 : 1); u(0); u(0); u(0);
        out<<1.f<<0.f<<0.f<<0.f<<(i==0 ? 0.f : 1.f)<<(i==2 ? 0.f : 1.f);
    }
    u(6);
    out<<quint16(0)<<quint16(1)<<quint16(2);
    block("MDLS0002",[&] {
        u(2);
        for (int i=0;i<2;++i) {
            str(i==0 ? "Base" : "Tip");
            u(1); u(i==0 ? 0xffffffffu : 0); u(64);
            for (int k=0;k<16;++k) out<<(k%5==0 ? 1.f : k==12 ? 10.f : 0.f);
            str("");
        }
        out<<quint16(0)<<quint8(0)<<quint32(0)<<quint16(0)<<quint16(0)<<quint8(0)<<quint8(0);
    });
    block("MDLA0005",[&] {
        u(2);
        for (int i=0;i<2;++i) {
            u(45+i); u(0); str("Travel"); str(i==0 ? "loop" : "single");
            out<<30.f;
            u(2); u(0); u(2);
            for (int b=0;b<2;++b) {
                u(0); u(36*3);
                for (int f=0;f<3;++f)
                    out<<(10.f+f*(b+1))<<0.f<<0.f<<0.f<<0.f<<0.f<<1.f<<1.f<<1.f;
            }
            u(0);
            out<<quint8(0)<<quint8(0);
            for (int k=0;k<6;++k) out<<0.f;
            u(1); u(2); str(R"({"type":"sentinel"})");
        }
    });
    block("MDLE0002",[&] { u(4); u(0x12345678); });
    out<<quint8(0);
    return raw;
}

inline void append(wpe::scene::Document &doc)
{
    const QJsonObject instance{{"id",90},{"animation",45},{"name","First"},{"future","keep"},
        {"visible",true},{"rate",QJsonObject{{"value",1},{"user","speed"},{"script","keep()"}}}};
    const QJsonObject layer{{"id",10},{"name","puppet"},{"origin","32 32 0"},{"size","64 64"},
                             {"image","models/body.json"},{"animationlayers",QJsonArray{instance}}};
    doc.appendLayer(layer,{{"models/body.mdl",model()},
        {"models/body.json",R"({ "material":"materials/body.json", "puppet":"models/body.mdl", "extra" : 3.2300 })"},
        {"materials/body.json",R"({"passes":[{"shader":"genericimage","textures":["body"]}]})"}});
    doc.appendLayer({{"id",11},{"image","models/body.json"}},{});
}
} // namespace rigfixture
