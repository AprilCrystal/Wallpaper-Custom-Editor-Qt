// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effectlibrary.h"
#include "effects.h"
#include "authoring.h"
#include "assets.h"
#include <QBuffer>
#include <QDir>
#include <QImageReader>
#include <QJsonDocument>
#include <QRegularExpression>

namespace wpe::scene {
using pkg::Error;
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;

void check(bool ok,const QString &why) { if (!ok) throw Error(why); }

QByteArray readLocal(const QString &root,const QString &name)
{
    QFile f(QDir(root).filePath(name));
    pkg::openAssetInput(f);
    const auto path=QFileInfo(f).canonicalFilePath();
    check(!path.isEmpty() && QDir(root).relativeFilePath(path)==name,
          "Outside template directory: "+name);
    check(f.size()>0 && f.size()<=1024*1024,"Effect dependency empty or larger than 1 MiB: "+name);
    const auto data=f.read(1024*1024+1);
    check(data.size()==f.size() && data.size()<=1024*1024,"Short effect read: "+name);
    if (!name.endsWith(".png"))
        check(data.isValidUtf8() && !data.contains('\0'),"Not a UTF-8 effect dependency: "+name);
    return data;
}

QByteArray texture(QByteArray png,const QByteArray &metadata)
{
    const auto spec=json::object(metadata,"tex-json");
    const auto format=spec.value("format").toString();
    check((format=="rg88n" || format=="rgba8888") && spec.value("nomip").toBool(),
          "Unsupported native template texture format");
    QBuffer b(&png);
    check(b.open(QIODevice::ReadOnly),"Could not open template image");
    QImageReader reader(&b,"png");
    reader.setAutoDetectImageFormat(false);
    const auto size=reader.size();
    check(!size.isEmpty() && size.width()<=2048 && size.height()<=2048,"Invalid template image size");
    const auto img=reader.read().convertToFormat(QImage::Format_RGBA8888);
    check(img.size()==size,"Invalid template image");
    return effectTexture(img,format=="rg88n");
}

void shaders(const QString &path,const QByteArray &src,QSet<QString> &used,const EffectBundle &bundle)
{
    static const QRegularExpression include(R"inc(^\s*#\s*include\s+"([a-zA-Z0-9_/]+\.h)"\s*(?://.*)?$)inc");
    static const QRegularExpression start(R"(^\s*#\s*include\b)");
    const QString text=QString::fromUtf8(src);
    check(text.contains("void main"),"Invalid shader: "+path);
    for (const auto &line : text.split('\n')) {
        if (!start.match(line).hasMatch()) continue;
        const auto header=include.match(line).captured(1);
        check(!header.isEmpty(),"Unsupported include in "+path);
        if (!header.contains('/') && (header=="common.h" || header.startsWith("common_"))) continue;
        const auto key="shaders/"+header;
        check(bundle.files.contains(key),"Unlisted effect header: "+key);
        used.insert(key);
    }
}
} // namespace

const QMap<QString,QString> &additionalEffects()
{
    static const QMap<QString,QString> names{
        {"blend","混合"},{"blendgradient","渐变混合"},{"blur","模糊"},{"blurprecise","精确模糊"},
        {"blurradial","径向模糊"},{"chromaticaberration","色差"},{"cloudmotion","云层移动"},{"clouds","云层"},
        {"cursorripple","鼠标涟漪"},{"depthparallax","深度视差"},{"depthshimmer","深度闪烁"},
        {"fire","火焰"},{"fluidsimulation","流体模拟"},{"foliagesway","枝叶摇曳"},{"glitter","闪光"},
        {"godrays","光束"},{"iris","光圈"},{"lightshafts","光柱"},{"localcontrast","局部对比度"},
        {"motionblur","运动模糊"},{"nitro","喷射"},{"reflection","反射"},{"refraction","折射"},
        {"shimmer","微光"},{"shine","光泽"},{"swing","摆动"},{"watercaustics","水面焦散"},
        {"waterflow","水流"},{"wateroverlay","水面叠加"},{"waterripple","水波纹"},{"waterwaves","波浪"},
        {"xray","透视遮罩"}
    };
    return names;
}

EffectBundle loadAdditionalEffect(const QString &effects,const QString &name)
{
    check(additionalEffects().contains(name),"Unsupported native effect: "+name);
    const auto dir=AssetCatalog::libraryDirectory(QDir(effects).filePath(name));
    const auto file="effects/"+name+"/effect.json";
    const auto bytes=readLocal(dir,"effect.json");
    const auto definition=effectDefinition(bytes,file);
    const int version=definition.value("version").toInt();
    check((version==1 || version==2) && !definition.value("name").toString().isEmpty(),
          "Incompatible native effect: "+name);
    EffectBundle result;
    result.routes=effectRoutes(definition,name=="cursorripple" || name=="motionblur" || name=="fluidsimulation");
    result.buffers=definition.value("fbos").toArray();
    const auto dependencies=definition.value("dependencies").toArray();
    check(!dependencies.isEmpty() && dependencies.size()<=64,"Invalid effect dependency count");
    static const QRegularExpression allowed(
        R"(^(?:materials/effects/[a-z0-9_]+\.(?:json|png|tex-json)|shaders/effects/[a-z0-9_]+\.(?:frag|vert|h))$)");
    QSet<QString> declared,used;
    qsizetype size=0;
    for (const auto &v : dependencies) {
        const auto key=v.toString();
        check(allowed.match(key).hasMatch() && !declared.contains(key),"Invalid or repeated template dependency: "+key);
        declared.insert(key);
        const auto raw=readLocal(dir,key);
        size+=raw.size();
        check(size<=8*1024*1024,"Effect dependencies exceed 8 MiB");
        result.files.insert(key,raw);
    }
    auto load=[&](const QString &key) {
        check(declared.contains(key),"Dependency absent from effect manifest: "+key);
        used.insert(key);
        return result.files.value(key);
    };
    for (const auto &route : result.routes) {
        const auto node=route.toObject();
        const auto mat=node.value("material").toString();
        Obj state;
        if (!node.contains("command") && !node.value("compose").toBool()) {
            check(mat.startsWith("materials/effects/") && mat.endsWith(".json"),"Unsupported effect material: "+mat);
            const auto passes=json::object(load(mat),mat).value("passes").toArray();
            check(passes.size()==1 && passes[0].isObject(),"Expected one shader pass per material: "+mat);
            const auto stage=passes[0].toObject();
            const auto shader=stage.value("shader").toString();
            for (const auto suffix : {".vert",".frag"}) {
                const auto key="shaders/"+shader+suffix;
                const auto data=load(key);
                shaders(key,data,used,result);
            }
            const auto flags=stage.value("combos"),constants=stage.value("constantshadervalues");
            check((flags.isUndefined() || flags.isObject()) && (constants.isUndefined() || constants.isObject()),
                  "Invalid native pass overrides: "+mat);
            if (!flags.isUndefined()) state.insert("combos",flags);
            if (!constants.isUndefined()) state.insert("constantshadervalues",constants);
            const auto textures=stage.value("textures");
            check(textures.isUndefined() || (textures.isArray() && textures.toArray().size()<=16),"Invalid texture list");
            for (const auto &item : textures.toArray()) {
                if (item.isNull()) continue;
                const auto prefix="materials/"+item.toString();
                const auto png=load(prefix+".png");
                const auto config=load(prefix+".tex-json");
                if (!result.files.contains(prefix+".tex"))
                    result.files.insert(prefix+".tex",texture(png,config));
            }
            if (!textures.isUndefined()) state.insert("textures",textures);
        } else if (node.value("compose").toBool()) {
            check(name=="refraction" && mat=="materials/util/effectcomposebackground.json",
                  "Unknown engine composition material");
            const auto assets=QFileInfo(effects).absolutePath();
            json::object(readLocal(assets,mat),mat);
        }
        result.passes.append(state);
    }
    check(used==declared,"Unused native effect dependency");
    result.files.insert(file,bytes);
    return result;
}
} // namespace wpe::scene
