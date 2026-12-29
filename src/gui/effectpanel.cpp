// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "effectpanel.h"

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
        {"Bar Color","颜色 RGB"},{"Bar Count","条数"},{"Bar Spacing","间距"},{"Lower/Upper Bar Bounds","上下限"},
        {"ui_editor_properties_opacity","不透明度"},{"Anti-alias blurring","边缘模糊"},{"Circle Start/End Angles","起止角度"},
        {"SHAPE","排列"},{"RESOLUTION","频段"},{"TRANSPARENCY","透明方式"},{"ANTIALIAS","抗锯齿"},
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
    title->setFixedWidth(78);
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
        if (title.isEmpty()) title=label(file.section('/',-2,-2));
        auto *line=new QListWidgetItem(QString("%1    %2%3").arg(effects->count()+1,2,10,QChar('0'))
                                     .arg(title,e.value("visible").toBool() ? "" : "  (关)"),effects);
        line->setToolTip(file.toHtmlEscaped());
        if (same && !previous.isUndefined() && e.value("id")==previous) pos=effects->count()-1;
    }
    const bool particle=!data.value("particle").toObject().isEmpty();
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
    if (op=="effect_update" || op=="effect_mask") args.insert("pass",passes->currentIndex());
    submit(op,args);
}

void EffectPanel::selectEffect()
{
    const auto e=current();
    up->setEnabled(effects->currentRow()>0);
    down->setEnabled(!e.isEmpty() && effects->currentRow()+1<effects->count());
    remove->setEnabled(!e.isEmpty());
    insert->setEnabled(data.value("image").toBool());
    visible->setVisible(!e.isEmpty());
    visible->setChecked(e.value("visible").toBool());
    passes->clear();
    const int count=e.value("passes").toArray().size();
    for (int i=0;i<count;++i) passes->addItem(QString("通道 %1").arg(i+1));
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
        row(box,key,input);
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

void EffectPanel::showPass()
{
    if (auto *old=scroll->takeWidget()) old->deleteLater();
    auto *body=new QWidget;
    auto *box=new QVBoxLayout(body);
    box->setContentsMargins(0,2,2,2);
    box->setSpacing(6);
    const auto pass=current().value("passes").toArray().at(passes->currentIndex()).toObject();
    const auto particle=data.value("particle").toObject();
    if (!particle.isEmpty()) {
        box->addWidget(new QLabel("粒子实例"));
        fields(box,particle,true);
    }
    if (current().isEmpty() && particle.isEmpty()) {
        auto *hint=new QLabel(data.contains("id") ? "此图层尚无效果" : "请先选择图层");
        box->addWidget(hint);
    }
    fields(box,pass.value("parameters").toObject(),false);
    const auto choices=pass.value("options").toObject();
    for (auto it=choices.begin(); it!=choices.end(); ++it) {
        auto *combo=choice();
        const auto key=it.key();
        const auto options=it.value().toObject();
        for (auto opt=options.begin();opt!=options.end();++opt) combo->addItem(opt.key(),opt.value().toInt());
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
        auto *button=new QPushButton("导入遮罩…");
        connect(button,&QPushButton::clicked,this,[this,slot]{
            const auto path=QFileDialog::getOpenFileName(this,"导入遮罩",{},"图片 (*.png *.jpg *.jpeg *.bmp)");
            if (!path.isEmpty()) edit("effect_mask",{{"slot",slot},{"path",path}});
        });
        box->addWidget(button);
    }
    box->addStretch();
    scroll->setWidget(body);
}
} // namespace wpe::gui
