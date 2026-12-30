// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/authoring.h"
#include <QJsonDocument>

namespace audiofixture {
// Declaration parser fixture only. No third-party code or native playback.
inline void add(wpe::scene::Document &doc,QJsonObject pass={},QJsonObject defaults={},
                bool routed=false,bool declared=true)
{
    using Obj=QJsonObject;
    using Arr=QJsonArray;
    const QString file="effects/meters/effect.json",mat="materials/meters.json";
    auto bytes=[](const Obj &obj){ return QJsonDocument(obj).toJson(QJsonDocument::Compact); };
    Obj route{{"material",mat}};
    if (routed) route.insert("bind",Arr{Obj{{"index",1},{"name","previous"}}});
    const Obj spec{{"name","频谱读数"},{"passes",Arr{route}}};
    defaults.insert("shader","meters");
    QByteArray code=R"(// [COMBO] {"combo":"SOURCE","type":"options","default":1,"options":{"Engine":1,"Data":0}}
// [COMBO] {"combo":"SHAPE","type":"options","default":0,"options":{"Bottom":0,"Ring":4}}
uniform float bars; // {"material":"Bar Count","default":16,"range":[1,128]}
void main() {float value=g_AudioSpectrum16Left[0];}
)";
    if (declared) code+=R"(uniform sampler2D g_Texture1; // {"material":"externalAudioBuffer","combo":"HasExternalAudioBuffer","require":{"SOURCE":0}})";
    QImage data(16,4,QImage::Format_RGBA8888);
    data.fill(QColor(60,40,20,80));
    const Obj effect{{"id",3},{"file",file},{"passes",Arr{pass}}};
    doc.appendLayer({{"id",1},{"name","频谱读数"},{"image","models/util/solidlayer.json"},
                     {"solid",true},{"color","0.18 0.32 0.54"},{"size","540 200"},{"origin","320 180 0"},
                     {"effects",Arr{effect}}},
                    {{file,bytes(spec)},{mat,bytes({{"passes",Arr{defaults}}})},
                     {"shaders/meters.frag",code},{"materials/meters.tex",wpe::scene::maskTexture(data)}});
}
} // namespace audiofixture
