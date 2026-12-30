// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "particles.h"
#include "assets.h"
#include <QDir>
#include <QRegularExpression>

namespace wpe::scene::particles {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using pkg::Error;
using Choices=QMap<QString,QString>;

const Choices names{
    {"system","粒子系统"},{"emitter","发射器"},{"initializer","初始化器"},
    {"operator","操作器"},{"renderer","渲染器"},{"children","子系统"},
    {"controlpoint","控制点"},{"instance","图层实例"},
    {"boxrandom","方盒发射"},{"sphererandom","球形发射"},{"layerimage","图层图像"},
    {"lifetimerandom","生命周期"},{"alpharandom","初始透明度"},{"sizerandom","初始大小"},
    {"velocityrandom","初始速度"},{"rotationrandom","初始旋转"},{"angularvelocityrandom","初始角速度"},
    {"colorrandom","初始颜色"},{"hsvcolorrandom","初始 HSV 颜色"},{"colorlist","颜色列表"},
    {"inheritcontrolpointvelocity","继承控制点速度"},{"inheritinitialvaluefromevent","继承事件初值"},
    {"inheritvaluefromevent","继承事件数值"},{"turbulentvelocityrandom","湍流初速度"},
    {"positionoffsetrandom","位置偏移"},{"mapsequencearoundcontrolpoint","环绕控制点"},
    {"mapsequencebetweencontrolpoints","控制点之间"},{"remapinitialvalue","初值映射"},
    {"alphafade","淡入淡出"},{"alphachange","透明度变化"},{"angularmovement","旋转运动"},
    {"movement","运动"},{"sizechange","大小变化"},{"colorchange","颜色变化"},
    {"capvelocity","速度限制"},{"controlpointattract","控制点引力"},
    {"oscillatealpha","透明度振荡"},{"oscillateposition","位置振荡"},{"oscillatesize","大小振荡"},
    {"turbulence","湍流"},{"vortex","涡旋"},{"vortex_v2","涡旋 2"},{"boids","集群"},
    {"maintaindistancetocontrolpoint","保持与控制点距离"},
    {"maintaindistancebetweencontrolpoints","保持控制点间距"},
    {"reducemovementnearcontrolpoint","靠近控制点减速"},{"remapvalue","数值映射"},
    {"collisionbounds","边界碰撞"},{"collisionmodel","模型碰撞"},{"collisionplane","平面碰撞"},
    {"collisionquad","矩形碰撞"},{"collisionsphere","球体碰撞"},
    {"sprite","精灵"},{"spritetrail","精灵拖尾"},{"rope","绳索"},{"ropetrail","绳索拖尾"}
};

const QMap<QString,QStringList> kinds{
    {"emitter",{"sphererandom","boxrandom"}},
    {"initializer",{"lifetimerandom","sizerandom","velocityrandom","rotationrandom","alpharandom",
        "angularvelocityrandom","colorrandom","hsvcolorrandom","positionoffsetrandom","turbulentvelocityrandom",
        "inheritcontrolpointvelocity","mapsequencebetweencontrolpoints","mapsequencearoundcontrolpoint"}},
    {"operator",{"movement","angularmovement","alphafade","alphachange","sizechange","colorchange",
        "oscillatealpha","oscillatesize","oscillateposition","turbulence","vortex","vortex_v2","boids",
        "capvelocity","controlpointattract","reducemovementnearcontrolpoint","maintaindistancetocontrolpoint",
        "maintaindistancebetweencontrolpoints","collisionplane","collisionquad","collisionsphere","collisionbounds"}},
    {"renderer",{"sprite","spritetrail","rope","ropetrail"}}
};

struct Table {
    Arr entries;
    void add(const char *key,const char *title,const char *kind="number",double min=-1.e6,double max=1.e6)
    {
        entries.append(Obj{{"key",key},{"label",QString::fromUtf8(title)},{"kind",kind},{"min",min},{"max",max}});
    }
    void scalar(const char *key,const char *title,double min=0,double max=1.e6) {add(key,title,"number",min,max);}
    void whole(const char *key,const char *title,int min=0,int max=25000) {add(key,title,"integer",min,max);}
    void vector(const char *key,const char *title) {add(key,title,"vec3");}
    void boolean(const char *key,const char *title) {add(key,title,"boolean",0,1);}
    void frequency() {
        scalar("frequencymin","最低频率");
        scalar("frequencymax","最高频率");
        add("scalemin","最小幅度");
        add("scalemax","最大幅度");
        add("phasemin","最小相位");
        add("phasemax","最大相位");
    }
};
} // namespace

QString label(const QString &type) { return names.value(type,type); }

QJsonArray parameters(const QString &section,const QJsonObject &row)
{
    Table t;
    const auto name=row.value("name").toString();
    if (section=="system") {
        t.whole("maxcount","最大粒子数",1);
        t.scalar("starttime","预热时间 (秒)",0,60);
        t.scalar("sequencemultiplier","序列速度",0,1000);
    } else if (section=="instance") {
        t.scalar("count","数量倍率",0,10);
        t.scalar("rate","发射倍率",0,10);
        t.scalar("size","大小倍率",0,10);
        t.scalar("speed","速度倍率",0,10);
        t.scalar("lifetime","寿命倍率",0,10);
        t.scalar("alpha","透明度",0,1);
        t.add("colorn","颜色 (0–1)","vec3",0,1);
        for (int i=1;i<=7;++i) t.vector(qUtf8Printable("controlpoint"+QString::number(i)),qUtf8Printable(QString("控制点 %1").arg(i)));
    } else if (section=="children") {
        t.whole("maxcount","数量上限",1);
        t.scalar("probability","生成概率",0,1);
        t.vector("origin","相对位置");
        t.vector("angles","角度");
        t.vector("scale","缩放");
        t.whole("controlpointstartindex","起始控制点",0,7);
    } else if (section=="controlpoint") {
        if (row.value("id").toInt(-1)>0) {
            t.vector("offset","偏移");
            t.boolean("pointer","跟随指针");
            if (row.contains("parentcontrolpoint")) t.whole("parentcontrolpoint","父控制点",0,7);
        }
    } else if (section=="emitter" && kinds.value(section).contains(name)) {
        t.scalar("rate","每秒发射数",0,25000);
        t.vector("origin","发射原点");
        t.vector("directions","方向系数");
        if (name=="boxrandom") t.add("distancemax","方盒范围","vec3",0,1.e6);
        else {
            t.scalar("distancemin","最小半径");
            t.scalar("distancemax","最大半径");
            t.vector("sign","方向符号");
            t.scalar("cone","锥角",0,360);
        }
        t.whole("controlpoint","控制点",0,7);
        t.add("speedmin","最小速度");
        t.add("speedmax","最大速度");
        t.whole("instantaneous","瞬发数量");
        t.scalar("delay","延迟 (秒)",0,3600);
        t.scalar("duration","持续 (秒)",0,3600);
        t.scalar("minperiodicdelay","最短间隔 (秒)",0,3600);
        t.scalar("maxperiodicdelay","最长间隔 (秒)",0,3600);
        t.scalar("minperiodicduration","最短周期 (秒)",0,3600);
        t.scalar("maxperiodicduration","最长周期 (秒)",0,3600);
        t.whole("maxtoemitperperiod","每周期上限");
    } else if (section=="initializer") {
        if (name=="lifetimerandom" || name=="sizerandom" || name=="alpharandom" || name=="inheritcontrolpointvelocity") {
            const bool life=name=="lifetimerandom";
            const double max=life ? 3600. : name=="alpharandom" ? 1. : 1.e6;
            const double min=life ? .001 : name=="inheritcontrolpointvelocity" ? -1.e6 : 0.;
            t.scalar("min",life ? "最短寿命 (秒)" : "最小值",min,max);
            t.scalar("max",life ? "最长寿命 (秒)" : "最大值",min,max);
            if (name=="inheritcontrolpointvelocity") t.whole("controlpoint","控制点",0,7);
            else t.scalar("exponent","分布指数",.001,100);
        } else if (name=="velocityrandom" || name=="angularvelocityrandom" || name=="rotationrandom" || name=="colorrandom") {
            const bool rgb=name=="colorrandom";
            for (auto field : {"min","max"}) {
                const bool scalar=name=="rotationrandom" && (row.value("min").isDouble() || row.value("max").isDouble());
                t.add(field,QString(field)=="min" ? "起始值" : "结束值",scalar ? "number" : "vec3",
                      rgb ? 0. : -1.e6,rgb ? 255. : 1.e6);
            }
            t.scalar("exponent","分布指数",.001,100);
        } else if (name=="hsvcolorrandom") {
            t.scalar("huemin","色相下限",0,1);
            t.scalar("huemax","色相上限",0,1);
            t.scalar("saturationmin","饱和度下限",0,1);
            t.scalar("saturationmax","饱和度上限",0,1);
            t.scalar("valuemin","明度下限",0,1);
            t.scalar("valuemax","明度上限",0,1);
            t.whole("huesteps","色相分段",1,256);
        } else if (name=="positionoffsetrandom" || name=="turbulentvelocityrandom") {
            if (name=="positionoffsetrandom") t.add("distance","距离");
            else {
                t.add("speedmin","最小速度");
                t.add("speedmax","最大速度");
                t.add("offset","偏移");
                t.vector("up","向上方向");
                t.add("phasemax","最大相位");
            }
            t.add("scale","强度");
            t.add("timescale","时间倍率");
        } else if (name=="mapsequencebetweencontrolpoints") {
            t.whole("controlpointstart","起点",0,7);
            t.whole("controlpointend","终点",0,7);
            t.whole("count","数量",1);
            t.add("arcamount","弧度");
        } else if (name=="mapsequencearoundcontrolpoint") {
            t.whole("count","数量",1);
            t.vector("axis","轴");
            t.add("bounds","范围","vec2");
            t.vector("speedmin","最小速度");
            t.vector("speedmax","最大速度");
        }
    } else if (section=="operator" && kinds.value(section).contains(name)) {
        if (name=="movement" || name=="angularmovement") {
            if (name=="movement") t.vector("gravity","重力");
            else t.vector("force","力矩");
            t.scalar("drag","阻力");
        } else if (name=="alphafade") {
            t.scalar("fadeintime","淡入终点",0,1);
            t.scalar("fadeouttime","淡出起点",0,1);
        } else if (name=="sizechange" || name=="alphachange" || name=="colorchange") {
            t.scalar("starttime","开始时刻",0,1);
            t.scalar("endtime","结束时刻",0,1);
            for (auto key : {"startvalue","endvalue"})
                t.add(key,QString(key)=="startvalue" ? "初值" : "终值",name=="colorchange" ? "vec3" : "number",
                      0,name=="sizechange" ? 1.e6 : 1.);
        } else if (name=="controlpointattract") {
            t.whole("controlpoint","控制点",0,7);
            t.vector("origin","原点");
            t.add("scale","强度");
            t.scalar("threshold","作用范围");
        } else if (name.startsWith("oscillate")) {
            t.frequency();
            if (name=="oscillateposition") t.vector("mask","轴遮罩");
        } else if (name=="turbulence") {
            t.add("speedmin","最小速度"); t.add("speedmax","最大速度");
            t.add("scale","强度"); t.add("timescale","时间倍率");
            t.vector("mask","轴遮罩");
        } else if (name=="capvelocity") t.scalar("maxspeed","最大速度");
        else if (name=="vortex" || name=="vortex_v2" || name=="reducemovementnearcontrolpoint") {
            t.scalar("distanceinner","内径");
            t.scalar("distanceouter","外径");
            if (name=="vortex") {t.vector("axis","轴"); t.vector("offset","偏移");}
            else t.whole("controlpoint","控制点",0,7);
            if (name.startsWith("vortex")) {t.add("speedinner","内侧速度"); t.add("speedouter","外侧速度");}
            else {t.add("reductioninner","内侧减速");t.add("reductionouter","外侧减速");}
            if (name=="vortex_v2") {
                t.scalar("ringradius","圆环半径");
                t.scalar("ringwidth","圆环宽度");
                t.add("ringpulldistance","圆环吸引距离");
            }
        } else if (name=="boids") {
            t.add("alignmentfactor","方向系数"); t.add("cohesionfactor","聚合系数");
            t.add("separationfactor","分离系数"); t.scalar("neighborthreshold","邻居距离");
        } else if (name=="maintaindistancetocontrolpoint") t.add("variablestrength","可变强度");
        else if (name.startsWith("collision") && name!="collisionbounds") {
            if (name=="collisionplane") {t.add("distance","碰撞距离");t.scalar("bouncefactor","反弹系数");}
            else t.vector("origin","原点");
            if (name=="collisionquad") t.add("size","尺寸","vec2",0,1.e6);
        }
        if (row.contains("blendinstart") || row.contains("blendinend") || row.contains("blendoutstart")) {
            t.scalar("blendinstart","混入开始",0,1); t.scalar("blendinend","混入结束",0,1);
            t.scalar("blendoutstart","混出开始",0,1); t.scalar("blendoutend","混出结束",0,1);
        }
    } else if (section=="renderer") {
        if (name=="sprite") t.vector("axis","朝向轴");
        if (name=="spritetrail" || name=="ropetrail") t.scalar("length","拖尾长度");
        if (name=="spritetrail") {
            t.scalar("minlength","最小长度");
            t.scalar("maxlength","最大长度");
        } else if (name=="ropetrail") {
            t.whole("segments","分段",1,512);
            t.boolean("fadealpha","透明度渐变");
        } else if (name=="rope") {
            t.whole("subdivision","细分",0,128);
            t.scalar("uvscale","UV 倍率");
            t.boolean("uvscrolling","UV 滚动");
            t.boolean("uvsmoothing","UV 平滑");
        }
    }
    // These four element kinds carry the native audio fields in the
    // inspected library and packages. Do not add them to unrelated rows.
    if ((section=="emitter" && (name=="sphererandom" || name=="boxrandom")) ||
        (section=="initializer" && name=="turbulentvelocityrandom") ||
        (section=="operator" && name=="vortex")) {
        t.whole("audioprocessingmode","音频模式",0,3);
        auto channel=t.entries.last().toObject();
        channel.insert("choices",Arr{"关闭","左声道","右声道","中央（双声道）"});
        t.entries.replace(t.entries.size()-1,channel);
        t.whole("audioprocessingfrequencystart","起始频段",0,15);
        t.whole("audioprocessingfrequencyend","结束频段",0,15);
        t.add("audioprocessingbounds","音量上下限","vec2",0,1);
    }
    return t.entries;
}

QJsonArray templates(const QString &assets)
{
    Arr list;
    if (assets.isEmpty()) return list;
    const QDir root(AssetCatalog::libraryDirectory(assets));
    for (auto section=kinds.cbegin();section!=kinds.cend();++section) {
        for (const auto &name : section.value()) {
            // Only inspect the fixed, explicitly selected library. A demo is a
            // source of new rows, never a replacement for a missing dependency.
            const auto path="scenes/particleelementpreviews/"+name+"/particles/new_particle_system.json";
            QFile file(root.filePath(path));
            if (!file.exists()) continue;
            try {
                pkg::openAssetInput(file);
                if (root.relativeFilePath(QFileInfo(file).canonicalFilePath())!=path ||
                    file.size()<1 || file.size()>1024*1024) continue;
                const auto data=file.read(1024*1024+1);
                if (data.size()!=file.size()) continue;
                const auto rows=json::object(data,path).value(section.key()).toArray();
                for (const auto &v : rows) {
                    auto row=v.toObject();
                    if (row.value("name")!=name) continue;
                    row.remove("id");
                    // Only standalone data rows are offered. Skip templates that
                    // now need an extra file, a nested program or a scene binding.
                    bool standalone=true;
                    for (auto it=row.constBegin();it!=row.constEnd();++it) {
                        const auto item=it.value();
                        if (item.isDouble() || item.isBool()) continue;
                        static const QRegularExpression simple(R"(\A[-+.a-zA-Z0-9_ ]{1,128}\z)");
                        if (!item.isString() || !simple.match(item.toString()).hasMatch() ||
                            it.key()=="script" || it.key()=="material" || it.key()=="file")
                            standalone=false;
                    }
                    if (standalone)
                        list.append(Obj{{"section",section.key()},{"name",name},{"title",label(name)},
                                        {"source",path},{"data",row}});
                    break;
                }
            } catch (const Error &) { /* Missing or unsupported presets do not invalidate a project. */ }
        }
    }
    return list;
}
} // namespace wpe::scene::particles
