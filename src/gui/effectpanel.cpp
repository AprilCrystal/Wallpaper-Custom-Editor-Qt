// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effectpanel.h"
#include "routeview.h"
#include "scene/effectlibrary.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <cmath>

namespace wpe::gui {
namespace {
QString label(QString key)
{
    static const QMap<QString,QString> names{
        {"ui_browse_properties_scheme_color","颜色 RGB"},{"圆圈起点/终点角度","起止角度"},
        {"blend","混合"},{"blendangle","混合角度"},{"blendoffset","混合偏移"},{"blendscale","混合缩放"},
        {"NUMBLENDTEXTURES","混合数量"},{"TRANSFORMREPEAT","边界处理"},{"TRANSFORMUV","变换 UV"},
        {"WRITEALPHA","写入透明度"},{"ui_editor_properties_clip","裁切"},{"ui_editor_properties_repeat","平铺"},
        {"ui_editor_properties_clamp_uvs","限制 UV"},{"消除锯齿模糊","边缘模糊"},
        {"Bar Color","颜色 RGB"},{"Bar Count","条数"},{"Bar Spacing","间距"},{"Lower/Upper Bar Bounds","上下限"},
        {"ui_editor_properties_opacity","不透明度"},{"Anti-alias blurring","边缘模糊"},{"Circle Start/End Angles","起止角度"},
        {"AUDIOPROCESSING","音频响应"},{"Off","关"},{"Left","左"},{"Right","右"},{"Center","居中"},
        {"frequencymin","起始频段"},{"frequencymax","结束频段"},{"audioamount","响应强度"},
        {"audiobounds","音量上下限"},{"audioexponent","响应指数"},{"[Advanced] Render Target","渲染目标"},
        {"Default","默认"},{"Bottom","底部"},{"Top","顶部"},{"Circle - Inner","内圆"},{"Circle - Outer","外圆"},
        {"SHAPE","排列"},{"RESOLUTION","频段"},{"TRANSPARENCY","透明方式"},{"ANTIALIAS","抗锯齿"},
        {"Threshold of Hiding","隐藏阈值"},{"Dynamic Hiding Threshold","动态阈值"},
        {"Volume Factor","音量倍率"},{"Segment Spacing","分段间距"},{"Segment Count","分段数"},
        {"Segment Threshold","分段阈值"},{"Radius","半径"},{"Radius (Too small will become solid)","圆角半径"},
        {"Border Width","边框宽度"},{"Minimum Height (Will be multiplied by the bar width)","最小高度"},
        {"Curve Resolution","曲线精度"},{"SOURCE","频谱来源"},{"BAR_STYLE","形状"},{"HOLLOW","空心"},
        {"HID_BTM","隐藏底部"},{"V_REMAPPING","纵向映射"},{"SEGMENT","分段"},{"BLENDMODE","混合模式"},
        {"A_SMOOTH_CURVE","平滑曲线"},{"CLIP_LOW","裁去低值"},{"CLIP_HIGH","裁去高值"},
        {"alpha","不透明度"},{"size","大小"},{"speed","速度"},{"count","数量"},{"rate","发射率"},
        {"lifetime","寿命"},{"colorn","颜色 RGB"},{"strength","强度"},{"friction","阻尼"},{"color","颜色 RGB"},
        {"opacity","不透明度"},{"shake","摇动"},{"tint","着色"},{"spin","旋转"},{"Simple_Audio_Bars","音频条"},
        {"speedx","水平速度"},{"speedy","垂直速度"},{"repeat","平铺倍率"},{"amount","幅度"},{"phase","相位"}};
    // Keep keys which differ only by trailing spaces distinguishable in the form.
    const auto clean=key.trimmed();
    return names.value(clean,clean)+QString(key.size()-clean.size(),QChar(0x2423));
}

QComboBox *choice()
{
    auto *combo=new QComboBox;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    return combo;
}

void row(QVBoxLayout *box,const QString &key,QWidget *input)
{
    auto *line=new QHBoxLayout;
    auto *title=new QLabel;
    title->setFixedWidth(94);
    title->setTextFormat(Qt::PlainText);
    title->setText(title->fontMetrics().elidedText(label(key),Qt::ElideRight,title->width()));
    title->setToolTip(key.toHtmlEscaped());
    title->setBuddy(input);
    input->setAccessibleName(label(key));
    line->addWidget(title);
    line->addWidget(input,1);
    box->addLayout(line);
}
} // namespace

QString spectrumLabel(const QJsonObject &input)
{
    const auto reason=input.value("reason").toString();
    if (reason=="route") return "通道路由";
    if (reason=="runtime") return "渲染目标";
    if (!input.value("editable").toBool()) return "动态绑定";
    if (input.value("mode")=="internal") return "引擎频谱";
    if (input.value("binding")=="project") return "外部纹理";
    return input.value("binding")=="unresolved" ? "未定位" : "未绑定";
}

QString effectParameterLabel(const QString &key)
{
    return label(key);
}

QString chooseComponent(QWidget *parent, const QJsonArray &items)
{
    QDialog dialog(parent);
    dialog.setObjectName("componentDialog");
    dialog.setWindowTitle("添加原生组件");
    dialog.setProperty("authoring",true);
    dialog.resize(480,540);
    auto *box=new QVBoxLayout(&dialog);
    auto *search=new QLineEdit;
    search->setPlaceholderText("搜索名称或预设路径");
    box->addWidget(search);
    auto *list=new QListWidget;
    list->setObjectName("componentList");
    for (const auto &entry : items) {
        auto item=entry.toObject();
        const auto kind=item.value("kind");
        const auto group=kind=="cursor" ? "鼠标跟随" : kind=="audio" ? "音频" : "粒子";
        const auto name=item.value("name").toString();
        auto *line=new QListWidgetItem(QString("%1    %2    /    %3").arg(group,item.value("title").toString(),name),list);
        line->setData(Qt::UserRole,name);
    }
    box->addWidget(list,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *confirm=buttons->button(QDialogButtonBox::Ok);
    confirm->setText("添加");
    confirm->setObjectName("createConfirm");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    box->addWidget(buttons);
    QObject::connect(search,&QLineEdit::textChanged,&dialog,[=](const QString &text){
        int first=-1;
        for (int i=0;i<list->count();++i) {
            const bool show=list->item(i)->text().contains(text,Qt::CaseInsensitive);
            list->item(i)->setHidden(!show);
            if (show && first<0) first=i;
        }
        list->setCurrentRow(first);
        confirm->setEnabled(first>=0);
    });
    QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    list->setCurrentRow(0);
    if (dialog.exec()!=QDialog::Accepted || !list->currentItem()) return {};
    return list->currentItem()->data(Qt::UserRole).toString();
}

EffectPanel::EffectPanel(QWidget *parent) : QWidget(parent)
{
    auto *box=new QVBoxLayout(this);
    box->setContentsMargins(10,10,10,10);
    box->setSpacing(7);
    follow=new QCheckBox("位置跟随鼠标");
    follow->setToolTip("使用 Wallpaper Engine 的 cursorWorldPosition，仅限未绑定位置的根图层");
    connect(follow,&QCheckBox::clicked,this,[this](bool on){submit("component_follow",{{"enabled",on}});});
    box->addWidget(follow);
    particleButton=new QPushButton("粒子系统…    Ctrl+F10");
    particleButton->setObjectName("openParticleEditor");
    connect(particleButton,&QPushButton::clicked,this,[this]{if (particles) particles();});
    box->addWidget(particleButton);
    effects=new QListWidget;
    effects->setObjectName("effectStack");
    effects->setTextElideMode(Qt::ElideRight);
    effects->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    effects->setFixedHeight(112);
    box->addWidget(effects);
    auto *tools=new QHBoxLayout;
    tools->setSpacing(3);
    auto button=[&](QString text, QString hint, auto fn) {
        auto *b=new QPushButton(text);
        b->setToolTip(hint);
        b->setAccessibleName(hint);
        b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        connect(b,&QPushButton::clicked,this,fn);
        tools->addWidget(b,text.size()==1 ? 2 : 3);
        return b;
    };
    insert=button("添加","添加效果",[this]{add();});
    up=button("↑","上移效果",[this]{edit("effect_move",{{"to",effects->currentRow()-1}});});
    down=button("↓","下移效果",[this]{edit("effect_move",{{"to",effects->currentRow()+1}});});
    remove=button("移除","移除效果",[this]{edit("effect_remove");});
    box->addLayout(tools);
    sourceButton=new QPushButton("自定义效果…    F12");
    sourceButton->setObjectName("programButton");
    connect(sourceButton,&QPushButton::clicked,this,[this]{if (custom) custom();});
    box->addWidget(sourceButton);
    auto *bar=new QHBoxLayout;
    visible=new QCheckBox("启用");
    passes=choice();
    bar->addWidget(visible);
    bar->addWidget(passes,1);
    box->addLayout(bar);
    connect(visible,&QCheckBox::clicked,this,[this](bool on){edit("effect_update",{{"visible",on}});});
    connect(effects,&QListWidget::currentRowChanged,this,[this]{selectEffect();});
    connect(passes,&QComboBox::activated,this,[this]{showPass();});
    scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    box->addWidget(scroll,1);
    auto *note=new QLabel("回车应用参数   ·   Ctrl+Z 撤销");
    note->setWordWrap(true);
    box->addWidget(note);
    display({});
}

QJsonObject EffectPanel::current() const
{
    return data.value("effects").toArray().at(effects->currentRow()).toObject();
}

void EffectPanel::display(const QJsonObject &stack)
{
    const auto previous=current().value("id");
    const bool same=data.value("id")==stack.value("id");
    int pos=same ? effects->currentRow() : 0;
    const int pass=passes->currentIndex();
    const auto list=stack.value("effects").toArray();
    const bool added=same && list.size()>effects->count();
    data=stack;
    follow->setChecked(data.value("follow").toBool());
    follow->setEnabled(data.value("canFollow").toBool());
    QSignalBlocker block(effects);
    effects->clear();
    for (const auto &entry : list) {
        const auto e=entry.toObject();
        const auto file=e.value("file").toString();
        auto title=e.value("name").toString();
        const auto definition=e.value("definitionName").toString();
        if (title.isEmpty() && !definition.startsWith("ui_")) title=definition;
        if (title.isEmpty()) {
            const auto key=file.section('/',-2,-2);
            title=scene::additionalEffects().value(key,label(key));
        }
        auto *line=new QListWidgetItem(QString("%1    %2%3").arg(effects->count()+1,2,10,QChar('0'))
                                     .arg(title,e.value("visible").toBool() ? "" : "  (关)"),effects);
        line->setToolTip(file.toHtmlEscaped());
        if (same && !previous.isUndefined() && e.value("id")==previous) pos=effects->count()-1;
    }
    const bool particle=!data.value("particle").toObject().isEmpty();
    particleButton->setVisible(particle);
    effects->setVisible(!particle || !list.isEmpty());
    for (auto *b : {insert,up,down,remove}) b->setVisible(!particle || !list.isEmpty());
    effects->setCurrentRow(added ? effects->count()-1 : qMin(pos,effects->count()-1));
    selectEffect();
    if (same && previous==current().value("id") && pass>0 && pass<passes->count()) {
        passes->setCurrentIndex(pass);
        showPass();
    }
}

void EffectPanel::edit(const QString &op, QJsonObject args)
{
    args.insert("index",effects->currentRow());
    if (op=="effect_update" || op=="effect_mask" || op=="effect_audio_source" || op=="paint_mask") args.insert("pass",passes->currentIndex());
    submit(op,args);
}

void EffectPanel::selectEffect()
{
    const auto e=current();
    up->setEnabled(effects->currentRow()>0);
    down->setEnabled(!e.isEmpty() && effects->currentRow()+1<effects->count());
    remove->setEnabled(!e.isEmpty());
    const bool canApply=data.value("image").toBool() || data.value("text").toBool();
    insert->setEnabled(canApply);
    // The entire panel is disabled while the worker populates it.
    sourceButton->setVisible(canApply);
    sourceButton->setText(e.value("file").toString().startsWith("effects/wpe_") ?
                          "编辑自定义效果…    F12" : "新建自定义效果…    F12");
    visible->setVisible(!e.isEmpty());
    visible->setChecked(e.value("visible").toBool());
    passes->clear();
    const int count=e.value("passes").toArray().size();
    for (int i=0;i<count;++i) {
        const auto route=e.value("routes").toArray().at(i).toObject();
        const auto title=count>1 ? passTitle(route) : QString();
        passes->addItem(QString("通道 %1").arg(i+1)+(title.isEmpty() ? QString() : "   "+title));
        if (!route.isEmpty()) passes->setItemData(i,(route["material"].toString()+"\n"+
            passLinks(route,e.value("fbos").toArray())).toHtmlEscaped(),Qt::ToolTipRole);
    }
    passes->setVisible(count>0);
    showPass();
}

void EffectPanel::fields(QVBoxLayout *box, const QJsonObject &params, bool particle)
{
    const auto pass=current().value("passes").toArray().at(passes->currentIndex()).toObject();
    for (auto it=params.begin(); it!=params.end(); ++it) {
        const auto key=it.key();
        // The signal outlives this JSON iterator and its temporary parameters object.
        const QJsonValue before=it.value();
        auto *input=new QLineEdit(before.isString()?before.toString():QString::number(before.toDouble(),'g',9));
        input->setObjectName("field_"+key);
        input->setMinimumWidth(44);
        const auto range=pass.value("ranges").toObject().value(key).toArray();
        if (range.size()==2)
            input->setToolTip(QString("%1 – %2").arg(range.at(0).toDouble()).arg(range.at(1).toDouble()));
        const auto binding=pass.value("bindings").toObject().value(key).toString();
        auto caption=key;
        if (!particle && current().value("file")=="effects/blend/effect.json" && key.startsWith("multiply")) {
            const int slot=key=="multiply" ? 1 : key.mid(8).toInt();
            if (slot>0) caption=QString("权重 %1").arg(slot);
        }
        if (!particle && !binding.isEmpty()) {
            const auto kind=binding=="script" ? QString("脚本") : QString("属性");
            caption=label(caption)+" · "+kind;
            input->setToolTip(QString("%1 由%2控制。这里的值为绑定基础值，播放时可被覆盖。").arg(key,kind));
        }
        row(box,caption,input);
        if (caption!=key) input->setAccessibleName(caption+" ("+key+")");
        if (key!=key.trimmed()) input->setToolTip(input->toolTip()+"\n"+label(key)+"    键名包含空格，单独保存");
        connect(input,&QLineEdit::returnPressed,this,[=,this]{
            QJsonValue v=input->text().simplified();
            if (before.isDouble()) {
                bool ok=false;
                const auto n=input->text().toDouble(&ok);
                if (!ok || !std::isfinite(n)) { input->selectAll(); return; }
                v=n;
            }
            if (v==before) return;
            const QJsonObject args{{"parameters",QJsonObject{{key,v}}}};
            if (particle) submit("particle_update",args);
            else edit("effect_update",args);
        });
    }
}

void EffectPanel::spectrum(QVBoxLayout *box,const QJsonObject &input)
{
    const auto enabled=input.value("editable").toBool();
    const auto overridden=input.value("overridden").toBool();
    const auto engine=input.value("mode")=="internal";
    const auto current=input.value("entry").toString();
    auto *list=choice();
    list->setObjectName("spectrumSource");
    list->addItem("引擎频谱",QString());
    const auto summary=spectrumLabel(input);
    list->setPlaceholderText(summary);
    for (const auto &v : data.value("audioTextures").toArray()) {
        const auto entry=v.toString();
        auto stem=entry.section('/',-1).chopped(4);
        if (stem.size()>13) stem=stem.left(6)+"…"+stem.right(5);
        list->addItem(stem,entry);
        list->setItemData(list->count()-1,entry.toHtmlEscaped(),Qt::ToolTipRole);
    }
    list->setCurrentIndex(!enabled ? -1 : engine ? 0 : current.isEmpty() ? -1 : list->findData(current));
    list->setToolTip((engine || current.isEmpty() ? summary : current).toHtmlEscaped());
    list->setEnabled(enabled);
    connect(list,&QComboBox::activated,this,[this,list,engine,current](int i){
        if (i==0 && !engine) edit("effect_audio_source",{{"mode","internal"}});
        if (i>0 && (engine || list->currentData().toString()!=current))
            edit("effect_audio_source",{{"mode","external"},{"texture",list->currentData().toString()}});
    });
    row(box,"SOURCE",list);
    auto *buttons=new QHBoxLayout;
    buttons->setSpacing(3);
    auto *addData=new QPushButton("导入…");
    addData->setAccessibleName("导入频谱数据图");
    addData->setObjectName("importSpectrum");
    addData->setEnabled(enabled);
    addData->setToolTip("读取本地图片作为槽 1 的纹理，保留 RGBA 通道。建议使用无损 PNG。");
    connect(addData,&QPushButton::clicked,this,[this] {
        const auto path=QFileDialog::getOpenFileName(this,"选择频谱数据图",{},"图像 (*.png *.bmp *.jpg *.jpeg)");
        if (!path.isEmpty()) edit("effect_audio_source",{{"mode","external"},{"path",path}});
    });
    auto *view=new QPushButton("查看");
    view->setObjectName("viewSpectrum");
    view->setEnabled(!current.isEmpty());
    view->setToolTip("在 TEX 侧栏查看槽 1 的数据图");
    connect(view,&QPushButton::clicked,this,[this,current]{
        if (browseTexture) browseTexture(current);
    });
    auto *clear=new QPushButton("清除");
    clear->setAccessibleName("清除频谱绑定");
    clear->setObjectName("clearSpectrum");
    clear->setToolTip("移除本通道的纹理覆盖并切回引擎频谱。保留工程中的 TEX。");
    clear->setEnabled(enabled && (overridden || input.contains("explicitFlag")));
    connect(clear,&QPushButton::clicked,this,[this]{edit("effect_audio_source",{{"mode","clear"}});});
    buttons->addWidget(addData,1);
    buttons->addWidget(view,1);
    buttons->addWidget(clear,1);
    box->addLayout(buttons);
    auto *hint=new QLabel;
    hint->setWordWrap(true);
    hint->setTextFormat(Qt::PlainText);
    hint->setObjectName("spectrumHint");
    if (!enabled) hint->setText(summary+"控制槽 1，当前只读。");
    else if (engine) hint->setText(overridden ? "已保留槽 1 的纹理，可随时切回。" : "可选择工程 TEX 或导入频谱数据图。");
    else if (current.isEmpty()) hint->setText("外部输入"+summary+"，请选择工程 TEX、导入数据图或切回引擎频谱。");
    else hint->setText(overridden ? "槽 1 使用工程纹理，切回引擎频谱会保留绑定。" : "槽 1 使用材质默认纹理。");
    if (!current.isEmpty()) hint->setToolTip(current.toHtmlEscaped());
    box->addWidget(hint);
    box->addSpacing(4);
}

void EffectPanel::showPass()
{
    if (auto *old=scroll->takeWidget()) old->deleteLater();
    auto *body=new QWidget;
    auto *box=new QVBoxLayout(body);
    box->setContentsMargins(0,2,2,2);
    box->setSpacing(6);
    const auto pass=current().value("passes").toArray().at(passes->currentIndex()).toObject();
    const auto routes=current().value("routes").toArray();
    if (routes.size()>1) {
        const auto route=routes.at(passes->currentIndex()).toObject();
        auto *summary=new QLabel(passLinks(route,current().value("fbos").toArray()));
        summary->setTextFormat(Qt::PlainText);
        summary->setObjectName("muted");
        summary->setToolTip(route["material"].toString().toHtmlEscaped());
        summary->setWordWrap(true);
        box->addWidget(summary);
    }
    const auto particle=data.value("particle").toObject();
    if (!particle.isEmpty()) {
        box->addWidget(new QLabel("粒子实例"));
        fields(box,particle,true);
    }
    if (current().isEmpty() && particle.isEmpty()) {
        auto *hint=new QLabel(data.contains("id") ? "此图层尚无效果" : "请先选择图层");
        box->addWidget(hint);
    }
    const auto audio=pass.value("audioInput").toObject();
    auto *sources=choice();
    sources->setObjectName("inputTextures");
    sources->setAccessibleName("图层底图和当前通道输入");
    for (const auto &v : data.value("sources").toArray()) {
        const auto source=v.toObject();
        const int index=source.value("effect").toInt(), slot=source.value("slot").toInt();
        if (index>=0 && (index!=effects->currentRow() || source.value("pass").toInt()!=passes->currentIndex())) continue;
        if (!source.contains("codec")) continue;
        const auto entry=source.value("entry").toString();
        if (index>=0 && slot==1 && !audio.isEmpty() && audio.value("entry")==entry) continue;
        const auto kind=source.value("codec")=="MP4" ? "视频" : "贴图";
        const auto full=entry.section('/',-1).chopped(4);
        const auto name=full.size()>7 ? QString("…")+full.right(6) : full;
        sources->addItem(QString("%1%2  %3").arg(index<0 ? QString("底图") : QString("槽%1").arg(slot),kind,name),entry);
        sources->setItemData(sources->count()-1,entry,Qt::ToolTipRole);
    }
    if (sources->count()) {
        const auto updateHint=[sources] {sources->setToolTip(sources->currentData().toString().toHtmlEscaped());};
        connect(sources,&QComboBox::currentIndexChanged,sources,updateHint);
        updateHint();
        auto *inputs=new QHBoxLayout;
        inputs->addWidget(sources,1);
        auto *view=new QPushButton("查看");
        view->setObjectName("browseInput");
        view->setToolTip("在 TEX 侧栏查看所选输入，视频可按毫秒取帧");
        connect(view,&QPushButton::clicked,this,[this,sources] {
            if (browseTexture) browseTexture(sources->currentData().toString());
        });
        inputs->addWidget(view);
        box->addLayout(inputs);
    } else delete sources;
    if (!pass.value("bindings").toObject().isEmpty()) {
        auto *note=new QLabel("绑定参数显示基础值，播放时由脚本或用户属性控制。");
        note->setWordWrap(true);
        box->addWidget(note);
    }
    if (!audio.isEmpty()) spectrum(box,audio);
    fields(box,pass.value("parameters").toObject(),false);
    const auto choices=pass.value("options").toObject();
    for (auto it=choices.begin(); it!=choices.end(); ++it) {
        const auto key=it.key();
        if (key=="SOURCE" && !audio.isEmpty()) continue;
        auto *combo=choice();
        const auto options=it.value().toObject();
        combo->setObjectName("combo_"+key);
        if (key=="AUDIOPROCESSING") {
            combo->addItems({"关","左声道","右声道","双声道平均"});
            for (int i=0;i<4;++i) combo->setItemData(i,i);
        } else {
            for (auto opt=options.begin();opt!=options.end();++opt) combo->addItem(label(opt.key()),opt.value().toInt());
        }
        combo->setCurrentIndex(combo->findData(pass.value("combos").toObject().value(key).toInt()));
        combo->setToolTip(combo->currentText());
        connect(combo,&QComboBox::activated,this,[=,this]{
            edit("effect_update",{{"combos",QJsonObject{{key,combo->currentData().toInt()}}}});
        });
        row(box,key,combo);
    }
    for (const auto &v : pass.value("masks").toArray()) {
        const auto mask=v.toObject();
        const int slot=mask.value("slot").toInt();
        auto *title=new QLabel(QString("遮罩 %1    %2").arg(slot).arg(mask.value("mode")=="flowmask" ? "方向 RG" :
                               mask.value("combo")=="TIMEOFFSET" ? "时间偏移" : "强度 R"));
        box->addSpacing(4);
        box->addWidget(title);
        auto *selector=choice();
        selector->addItem("默认");
        for (const auto &tex : data.value("textures").toArray())
            selector->addItem(tex.toString().section('/',-1),tex.toString());
        const auto texture=mask.value("texture").toString();
        if (mask.value("active").toBool()) {
            if (selector->findData(texture)<0) selector->addItem(texture,texture);
            selector->setCurrentIndex(selector->findData(texture));
            selector->setToolTip(texture.toHtmlEscaped());
        }
        box->addWidget(selector);
        connect(selector,&QComboBox::activated,this,[=,this](int i){
            if (i==0) edit("effect_mask",{{"slot",slot},{"clear",true}});
            else edit("effect_mask",{{"slot",slot},{"texture",selector->currentData().toString()}});
        });
        auto *actions=new QHBoxLayout;
        if (mask.value("mode")=="flowmask" || mask.value("mode")=="opacitymask") {
            auto *paint=new QPushButton("绘制遮罩…");
            paint->setObjectName("paintMask_"+QString::number(slot));
            paint->setAccessibleName(title->text()+" 绘制遮罩");
            connect(paint,&QPushButton::clicked,this,[this,slot]{edit("paint_mask",{{"slot",slot}});});
            actions->addWidget(paint,1);
        }
        auto *button=new QPushButton("导入…");
        button->setToolTip("导入遮罩");
        connect(button,&QPushButton::clicked,this,[this,slot]{
            const auto path=QFileDialog::getOpenFileName(this,"导入遮罩",{},"图片 (*.png *.jpg *.jpeg *.bmp)");
            if (!path.isEmpty()) edit("effect_mask",{{"slot",slot},{"path",path}});
        });
        actions->addWidget(button);
        box->addLayout(actions);
    }
    box->addStretch();
    scroll->setWidget(body);
}
} // namespace wpe::gui
