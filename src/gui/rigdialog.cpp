// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigdialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScreen>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtMath>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using C=RigCanvas;
using scene::rig::Draft;

QLabel *label(const QString &text,bool muted=false)
{
    auto *l=new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (muted) l->setObjectName("muted");
    return l;
}

QPushButton *command(const char *key,const QString &text,const QString &tip={})
{
    auto *b=button(text,key,tip);
    b->setAutoDefault(false);
    return b;
}

QComboBox *choice(const QString &key)
{
    auto *c=new QComboBox;
    c->setObjectName(key);
    c->setMinimumContentsLength(4);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    return c;
}

QDoubleSpinBox *decimal(const QString &key,double low=-1000000,double high=1000000,
                        double step=1,int decimals=3)
{
    auto *s=new QDoubleSpinBox;
    s->setObjectName(key);
    s->setKeyboardTracking(false);
    s->setDecimals(decimals);
    s->setRange(low,high);
    s->setSingleStep(step);
    s->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    s->setMinimumWidth(86);
    return s;
}

QSpinBox *integer(const QString &key,int last)
{
    auto *s=new QSpinBox;
    s->setObjectName(key);
    s->setKeyboardTracking(false);
    s->setRange(0,last);
    return s;
}

void note(QFormLayout *form,const QString &text)
{
    auto *l=label(text,true);
    l->setWordWrap(true);
    form->addRow(l);
}

QString boneName(const Draft &d,int b)
{
    return QString("骨骼 %1").arg(b)+
        (d.model.bones.at(b).name.isEmpty() ? QString() : "  "+d.model.bones.at(b).name);
}

QJsonValue plain(const QJsonValue &v)
{
    return v.isObject() ? v.toObject().value("value") : v;
}

class RigDialog final : public QDialog {
public:
    RigDialog(QWidget *parent,const Draft &source,const QString &name,const QImage &texture,const Theme &colors)
        : QDialog(parent),original(source),draft(source),noTexture(texture.isNull())
    {
        setObjectName("rigDialog");
        setWindowTitle("骨骼与网格 — "+name);
        setSizeGripEnabled(true);
        resize(QSize(1070,618).boundedTo(parent->screen()->availableSize()-QSize(28,58)));
        if (parent->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"))
            setAttribute(Qt::WA_DontShowOnScreen);
        auto *box=new QVBoxLayout(this);
        box->setSpacing(8);
        canvas=new C(draft,texture,colors);
        buildTools(box);
        auto *split=new QSplitter;
        split->setChildrenCollapsible(false);
        buildLists(split);
        auto *center=new QWidget;
        auto *work=new QVBoxLayout(center);
        work->setContentsMargins(2,0,2,0);
        work->setSpacing(5);
        work->addWidget(canvas,1);
        buildScrub(work);
        split->addWidget(center);
        auto *scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setMinimumWidth(220);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        pages=new QStackedWidget;
        scroll->setWidget(pages);
        split->addWidget(scroll);
        buildBind();
        buildMesh();
        buildPaint();
        buildPose();
        buildPlayback();
        split->setStretchFactor(0,0);
        split->setStretchFactor(1,1);
        split->setStretchFactor(2,0);
        split->setSizes({184,565,258});
        box->addWidget(split,1);
        buildFooter(box);
        canvas->chooseVertex=[this](int v){canvas->vertex=v;sync();};
        canvas->chooseBone=[this](int b){canvas->bone=b;sync();};
        canvas->change=[this](const Obj &op){apply(op);};
        canvas->report=[this](const QString &s){warn(s);};
        if (!draft.instances.isEmpty()) {
            instance=draft.instances.at(0).toObject().value("id").toInt();
            canvas->clip=draft.instances.first().toObject().value("animation").toInt();
        }
        sync();
        canvas->fit();
    }

    Arr steps;

private:
    QFormLayout *page(const QString &title)
    {
        auto *w=new QWidget;
        auto *form=new QFormLayout(w);
        form->setContentsMargins(8,1,2,4);
        form->setHorizontalSpacing(9);
        form->setVerticalSpacing(8);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto *heading=label(title);
        heading->setObjectName("propertyTitle");
        form->addRow(heading);
        pages->addWidget(w);
        return form;
    }

    void buildTools(QVBoxLayout *box)
    {
        auto *tools=new QHBoxLayout;
        tools->setSpacing(4);
        group=new QButtonGroup(this);
        auto mode=[&](int kind,const char *key,const QString &name,const QString &hint,bool enabled) {
            auto *b=command(key,name,hint);
            b->setCheckable(true);
            b->setEnabled(enabled);
            group->addButton(b,kind);
            tools->addWidget(b);
        };
        bool rigged=!draft.model.bones.isEmpty(), animated=!draft.model.clips.isEmpty();
        mode(C::Bind,"rigBind","绑定","拖动关节，修改绑定位置",rigged);
        mode(C::Mesh,"rigMesh","顶点","拖动顶点，修改静止网格",true);
        mode(C::Paint,"rigPaint","权重","按所选骨骼绘制顶点权重",rigged);
        mode(C::Frame,"rigFrame","姿态","在所选动作的指定帧调整骨骼",animated);
        mode(C::Play,"rigPlay","播放设置","管理图层使用的动作与混合",animated);
        tools->addStretch();
        auto toggle=[&](const char *key,const QString &name,bool &value,bool enabled) {
            auto *b=new QCheckBox(name);
            b->setObjectName(key);
            b->setChecked(enabled);
            b->setEnabled(enabled);
            value=enabled;
            tools->addWidget(b);
            connect(b,&QCheckBox::toggled,this,[this,&value](bool checked){value=checked;canvas->refresh();});
        };
        toggle("rigTexture","贴图",canvas->surface,!noTexture);
        toggle("rigWire","网格",canvas->lines,true);
        toggle("rigJoints","关节",canvas->joints,rigged);
        auto *fit=command("rigFit","适应窗口","按绑定姿态居中整个网格");
        tools->addWidget(fit);
        connect(fit,&QPushButton::clicked,canvas,&C::fit);
        box->addLayout(tools);
        connect(group,&QButtonGroup::idClicked,this,[this](int i){
            canvas->mode=C::Mode(i);
            sync();
        });
    }

    void buildLists(QSplitter *split)
    {
        auto *side=new QWidget;
        auto *col=new QVBoxLayout(side);
        col->setContentsMargins(0,0,3,0);
        col->setSpacing(5);
        side->setMinimumWidth(130);
        auto list=[](const char *key,const QStringList &headers) {
            auto *l=new QTreeWidget;
            l->setObjectName(key);
            l->setHeaderLabels(headers);
            l->header()->setStretchLastSection(false);
            l->header()->setSectionResizeMode(0,QHeaderView::Stretch);
            l->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
            l->setIndentation(13);
            l->setUniformRowHeights(true);
            l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            return l;
        };
        tree=list("rigBones",{"骨架","影响点"});
        tree->setRootIsDecorated(false);
        for (int i=0;i<draft.model.bones.size();++i) {
            const int p=draft.model.bones.at(i).parent;
            auto *row=new QTreeWidgetItem;
            if (p>=0) rows.at(p)->addChild(row);
            else tree->addTopLevelItem(row);
            row->setText(0,boneName(draft,i));
            row->setToolTip(0,row->text(0).toHtmlEscaped());
            row->setData(0,Qt::UserRole,i);
            row->setTextAlignment(1,Qt::AlignRight|Qt::AlignVCenter);
            rows.append(row);
        }
        tree->expandAll();
        col->addWidget(tree,2);
        connect(tree,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item) {
            if (!busy && item) { canvas->bone=item->data(0,Qt::UserRole).toInt();sync(); }
        });
        plays=list("rigInstances",{"播放实例","ID"});
        plays->setRootIsDecorated(false);
        col->addWidget(plays,1);
        connect(plays,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item) {
            if (busy || !item) return;
            instance=item->data(0,Qt::UserRole).toInt();
            canvas->clip=active().value("animation").toInt();
            canvas->mode=C::Play;
            sync();
        });
        auto *row=new QHBoxLayout;
        attach=command("rigAttach","添加","将当前动作添加到此图层的播放实例");
        detach=command("rigDetach","移除","仅移除所选播放实例，保留动作采样");
        row->addWidget(attach);
        row->addWidget(detach);
        col->addLayout(row);
        col->addWidget(label(QString("顶点 %1    面 %2").arg(draft.model.count).arg(draft.model.indices.size()/3),true));
        connect(attach,&QPushButton::clicked,this,[this]{
            const int cid=canvas->clip;
            if (cid<0) return;
            if (apply({{"op","attach"},{"clip",cid}})) {
                instance=draft.instances.last().toObject().value("id").toInt();
                canvas->mode=C::Play;
                sync();
            }
        });
        connect(detach,&QPushButton::clicked,this,[this]{
            if (instance>=0) apply({{"op","detach"},{"instance",instance}});
        });
        if (rows.isEmpty()) {
            tree->hide();
            plays->hide();
            attach->hide();
            detach->hide();
            auto *msg=label("纯网格\n\n此图层没有骨骼，可以直接选择顶点调整形状。",true);
            msg->setWordWrap(true);
            col->insertWidget(0,msg);
            col->addStretch();
        }
        split->addWidget(side);
    }

    void buildScrub(QVBoxLayout *box)
    {
        auto *row=new QHBoxLayout;
        motion=choice("rigMotion");
        motion->setAccessibleName("动作");
        for (const auto &m : std::as_const(draft.model.clips))
            motion->addItem(QString("%1  ·  %2").arg(m.name).arg(m.id),m.id);
        bar=new QSlider(Qt::Horizontal);
        bar->setObjectName("rigScrub");
        bar->setAccessibleName("动作采样帧");
        frame=integer("rigFrameNo",0);
        frame->setMinimumWidth(68);
        frame->setAccessibleName("当前帧");
        length=label("",true);
        row->addWidget(motion,3);
        row->addWidget(bar,5);
        row->addWidget(frame);
        row->addWidget(length);
        box->addLayout(row);
        connect(motion,&QComboBox::currentIndexChanged,this,[this]{
            if (busy) return;
            canvas->clip=motion->currentData().toInt();
            canvas->frame=0;
            canvas->mode=C::Frame;
            sync();
        });
        auto go=[this](int n){
            if (busy) return;
            canvas->frame=n;
            canvas->mode=C::Frame;
            sync(false);
        };
        connect(frame,&QSpinBox::valueChanged,this,go);
        connect(bar,&QSlider::valueChanged,this,go);
    }

    template<class MakeStep>
    void numeric(QDoubleSpinBox *spin,MakeStep command)
    {
        connect(spin,&QDoubleSpinBox::valueChanged,this,[this,command](double value) {
            if (!busy) apply(command(value));
        });
    }

    void buildBind()
    {
        auto *form=page("局部绑定位置");
        bindName=label("",true);
        form->addRow(bindName);
        bindX=decimal("rigBindX");
        bindY=decimal("rigBindY");
        form->addRow("位置 X",bindX);
        form->addRow("位置 Y",bindY);
        follow=new QCheckBox("同步移动该骨骼的动作轨道");
        follow->setChecked(true);
        follow->setObjectName("rigFollow");
        form->addRow(follow);
        connect(follow,&QCheckBox::toggled,this,[this](bool v){canvas->follow=v;});
        auto bind=[this](QString key){
            return [this,key](double v){
                return Obj{{"op","bind"},{"bone",canvas->bone},{key,v},{"follow",canvas->follow}};
            };
        };
        numeric(bindX,bind("x"));
        numeric(bindY,bind("y"));
        note(form,"在网格上拖动关节，或用方向键微调。子骨骼位置相对于父骨骼。");
        note(form,"取消同步后，已有动作的坐标保持原值。移动绑定点会改变该动作的变形结果。");
    }

    void buildMesh()
    {
        auto *form=page("顶点位置");
        point=integer("rigPoint",draft.model.count-1);
        vx=decimal("rigVertexX");
        vy=decimal("rigVertexY");
        form->addRow("顶点",point);
        form->addRow("位置 X",vx);
        form->addRow("位置 Y",vy);
        uv=label("",true);
        form->addRow(uv);
        connect(point,&QSpinBox::valueChanged,this,[this](int i){
            if (!busy) { canvas->vertex=i;sync(false); }
        });
        numeric(vx,[this](double v){return Obj{{"op","vertex"},{"index",canvas->vertex},{"x",v}};});
        numeric(vy,[this](double v){return Obj{{"op","vertex"},{"index",canvas->vertex},{"y",v}};});
        if (draft.model.bones.isEmpty()) {
            note(form,"拖动顶点调整静止形状，保留纹理坐标和原有三角形。");
            return;
        }
        auto *table=new QGridLayout;
        table->addWidget(label("影响骨骼"),0,0);
        table->addWidget(label("权重"),0,1);
        for (int i=0;i<4;++i) {
            auto *c=choice(QString("rigOwner%1").arg(i));
            c->addItem("无",-1);
            for (int b=0;b<draft.model.bones.size();++b) c->addItem(boneName(draft,b),b);
            auto *w=decimal(QString("rigWeight%1").arg(i),0,1,.05,5);
            owners[i]=c;
            amounts[i]=w;
            table->addWidget(c,i+1,0);
            table->addWidget(w,i+1,1);
            connect(c,&QComboBox::currentIndexChanged,this,[this,i] {
                if (!busy) {
                    if (owners[i]->currentData().toInt()<0) amounts[i]->setValue(0);
                    amounts[i]->setEnabled(owners[i]->currentData().toInt()>=0);
                    pending(true);
                }
            });
            connect(w,&QDoubleSpinBox::valueChanged,this,[this]{if (!busy) pending(true);});
        }
        table->setColumnStretch(0,5);
        table->setColumnStretch(1,4);
        form->addRow(table);
        normalize=command("rigNormalize","归一化并写入");
        revert=command("rigRevertWeights","还原");
        auto *actions=new QHBoxLayout;
        actions->addWidget(normalize);
        actions->addWidget(revert);
        form->addRow(actions);
        connect(revert,&QPushButton::clicked,this,[this]{pending(false);sync();});
        connect(normalize,&QPushButton::clicked,this,[this]{
            Arr values;
            QSet<int> used;
            double total=0;
            for (int j=0;j<4;++j) {
                const int b=owners[j]->currentData().toInt();
                if (b<0) continue;
                if (used.contains(b)) { warn("同一骨骼只能出现一次。");return; }
                used.insert(b);
                total+=amounts[j]->value();
                values.append(Obj{{"bone",b},{"weight",amounts[j]->value()}});
            }
            if (total<=1e-8) { warn("至少有一项权重必须大于零。");return; }
            pending(false);
            apply({{"op","weights"},{"index",canvas->vertex},{"influences",values}});
        });
    }

    void pending(bool enabled)
    {
        pendingWeights=enabled;
        normalize->setEnabled(enabled);
        revert->setEnabled(enabled);
        for (auto *control : QList<QWidget *>{tree,plays,canvas,point,vx,vy,bar,frame,motion,attach,detach})
            control->setEnabled(!enabled);
        for (auto *b : group->buttons()) b->setEnabled(!enabled);
        if (enabled) {
            undo->setEnabled(false);
            redo->setEnabled(false);
            confirm->setEnabled(false);
            warn("先写入或还原这个顶点的权重。");
        }
    }

    void buildPaint()
    {
        auto *form=page("权重画笔");
        paintBone=label("",true);
        form->addRow(paintBone);
        radius=decimal("rigRadius",.001,1000000,2);
        force=decimal("rigStrength",.001,1,.05);
        radius->setValue(canvas->radius);
        force->setValue(canvas->strength);
        subtract=new QCheckBox("减弱权重");
        subtract->setObjectName("rigSubtract");
        form->addRow("半径",radius);
        form->addRow("强度",force);
        form->addRow(subtract);
        auto settings=[this]{
            canvas->radius=radius->value();
            canvas->strength=force->value()*(subtract->isChecked() ? -1 : 1);
            canvas->update();
        };
        connect(radius,&QDoubleSpinBox::valueChanged,this,settings);
        connect(force,&QDoubleSpinBox::valueChanged,this,settings);
        connect(subtract,&QCheckBox::toggled,this,settings);
        auto *ramp=label("");
        ramp->setObjectName("rigRamp");
        ramp->setFixedHeight(11);
        form->addRow(ramp);
        auto *ticks=new QHBoxLayout;
        ticks->addWidget(label("0",true));
        ticks->addStretch();
        ticks->addWidget(label("0.5",true));
        ticks->addStretch();
        ticks->addWidget(label("1",true));
        form->addRow(ticks);
        note(form,"在左侧选择骨骼，按住左键绘制。暖色表示所选骨骼对顶点的影响较强。");
        note(form,"每点最多四个骨骼。满额时添加新骨骼会替换最弱的一项。精确值可在顶点页调整。");
    }

    void buildPose()
    {
        auto *form=page("当前帧的局部姿态");
        poseBone=label("",true);
        form->addRow(poseBone);
        QStringList names{"位置 X","位置 Y","旋转","缩放 X","缩放 Y"};
        QStringList keys{"x","y","angle","scaleX","scaleY"};
        for (int i=0;i<5;++i) {
            const double limit=i<2 ? 1000000 : i==2 ? 360000 : 256;
            auto *f=decimal("rigPose_"+keys[i],-limit,limit,i<3 ? 1 : .01,i<3 ? 3 : 5);
            if (i==2) f->setSuffix("°");
            poseFields[i]=f;
            form->addRow(names[i],f);
            numeric(f,[this,k=keys[i]](double v) {
                return Obj{{"op","frame"},{"clip",canvas->clip},{"bone",canvas->bone},
                           {"frame",canvas->frame},{k,v}};
            });
        }
        end=integer("rigEnd",0);
        easing=choice("rigEasing");
        easing->addItem("线性","linear");
        easing->addItem("平滑","smooth");
        form->addRow("结束帧",end);
        form->addRow("插值",easing);
        tween=command("rigTween","从当前帧补间至结束帧");
        form->addRow(tween);
        note(form,"仅重写中间帧的上述五项，保留两端姿态。");
        connect(end,&QSpinBox::valueChanged,this,[this]{tween->setEnabled(end->value()>canvas->frame+1);});
        connect(tween,&QPushButton::clicked,this,[this]{
            apply({{"op","tween"},{"clip",canvas->clip},{"bone",canvas->bone},{"frame",canvas->frame},
                   {"end",end->value()},{"easing",easing->currentData().toString()}});
        });
    }

    void buildPlayback()
    {
        auto *form=page("动作");
        fps=decimal("rigFps",1,240,1,3);
        loop=choice("rigLoop");
        loop->addItem("循环","loop");
        loop->addItem("往返","mirror");
        loop->addItem("单次","single");
        form->addRow("帧率",fps);
        form->addRow("模式",loop);
        numeric(fps,[this](double v){return Obj{{"op","clip"},{"clip",canvas->clip},{"fps",v}};});
        connect(loop,&QComboBox::currentIndexChanged,this,[this]{
            if (!busy) apply({{"op","clip"},{"clip",canvas->clip},{"mode",loop->currentData().toString()}});
        });
        playbackBox=new QWidget;
        auto *group=new QFormLayout(playbackBox);
        group->setContentsMargins(0,0,0,0);
        group->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        group->setVerticalSpacing(6);
        group->setHorizontalSpacing(9);
        instanceTitle=label("播放实例");
        instanceTitle->setObjectName("propertyTitle");
        group->addRow(instanceTitle);
        name=new QLineEdit;
        name->setObjectName("rigInstanceName");
        name->setMaxLength(256);
        group->addRow("名称",name);
        instanceMotion=choice("rigInstanceClip");
        for (const auto &c : draft.model.clips)
            instanceMotion->addItem(QString("%1  ·  %2").arg(c.name).arg(c.id),c.id);
        group->addRow("引用动作",instanceMotion);
        auto play=[this](const QString &k,const QJsonValue &v){
            if (!busy && instance>=0) apply({{"op","play"},{"instance",instance},{k,v}});
        };
        connect(name,&QLineEdit::editingFinished,this,[this,play]{
            if (name->isModified()) {name->setModified(false);play("name",name->text());}
        });
        connect(instanceMotion,&QComboBox::currentIndexChanged,this,[this,play]{
            if (!busy) {
                canvas->clip=instanceMotion->currentData().toInt();
                play("clip",canvas->clip);
            }
        });
        auto spin=[&](const QString &key,const QString &title,double a,double b,double delta) {
            auto *s=decimal("rig_"+key,a,b,delta,4);
            group->addRow(title,s);
            playbackNumbers.insert(key,s);
            connect(s,&QDoubleSpinBox::valueChanged,this,[play,key](double value){play(key,value);});
        };
        spin("rate","播放速率",-32,32,.1);
        spin("blend","混合权重",0,1,.05);
        spin("blendtime","过渡秒数",0,3600,.1);
        auto toggles=new QGridLayout;
        auto check=[&](const QString &key,const QString &text,int r,int c) {
            auto *b=new QCheckBox(text);
            b->setObjectName("rig_"+key);
            checks.insert(key,b);
            toggles->addWidget(b,r,c);
            connect(b,&QCheckBox::toggled,this,[play,key](bool v){play(key,v);});
        };
        check("visible","启用",0,0);
        check("additive","叠加",0,1);
        check("blendin","淡入",1,0);
        check("blendout","淡出",1,1);
        group->addRow(toggles);
        form->addRow(playbackBox);
        playbackNote=label("",true);
        playbackNote->setWordWrap(true);
        form->addRow(playbackNote);
    }

    void buildFooter(QVBoxLayout *box)
    {
        auto *footer=new QHBoxLayout;
        undo=command("rigUndo","撤销","撤销草稿中的一步  Ctrl+Z");
        redo=command("rigRedo","重做","重做草稿中的一步  Ctrl+Y");
        undo->setShortcut(QKeySequence("Ctrl+Z"));
        redo->setShortcut(QKeySequence("Ctrl+Y"));
        connect(undo,&QPushButton::clicked,this,[this]{walk(false);});
        connect(redo,&QPushButton::clicked,this,[this]{walk(true);});
        message=label("",true);
        message->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        confirm=command("rigApply","应用","提交为一次场景编辑");
        auto *cancel=command("rigCancel","取消");
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(confirm,&QPushButton::clicked,this,[this] {
            try {
                // Recheck the entire gesture list against the same work limit
                // and the same data used by the document command.
                auto check=original;
                check.apply(steps);
                if (check.model.bytes!=draft.model.bytes || check.instances!=draft.instances)
                    throw pkg::Error("草稿重放结果不一致，未写入。");
                accept();
            } catch (const pkg::Error &e) { warn(QString::fromUtf8(e.what())); }
        });
        footer->addWidget(undo);
        footer->addWidget(redo);
        footer->addSpacing(10);
        footer->addWidget(message,1);
        footer->addWidget(confirm);
        footer->addWidget(cancel);
        box->addLayout(footer);
    }

    void warn(const QString &s)
    {
        message->setText(message->fontMetrics().elidedText(s,Qt::ElideRight,qMax(300,message->width())));
        message->setToolTip(s.toHtmlEscaped());
    }

    Obj active() const
    {
        for (const auto &v : draft.instances) {
            if (v.toObject().value("id").toInt()==instance) return v.toObject();
        }
        return {};
    }

    void syncInstances()
    {
        if (listed!=draft.instances) {
            listed=draft.instances;
            plays->clear();
            for (const auto &v : std::as_const(listed)) {
                const auto a=v.toObject();
                auto *item=new QTreeWidgetItem(plays);
                const auto text=plain(a.value("name")).toString();
                item->setText(0,text);
                item->setToolTip(0,text.toHtmlEscaped());
                item->setText(1,QString::number(a.value("id").toInteger()));
                item->setData(0,Qt::UserRole,a.value("id").toInt());
            }
        }
        auto a=active();
        if (a.isEmpty()) {
            instance=draft.instances.isEmpty() ? -1 : draft.instances.first().toObject().value("id").toInt();
            a=active();
        }
        for (int i=0;i<plays->topLevelItemCount();++i) {
            auto *item=plays->topLevelItem(i);
            if (item->data(0,Qt::UserRole).toInt()==instance) plays->setCurrentItem(item);
        }
        detach->setEnabled(instance>=0);
        playbackBox->setVisible(instance>=0);
        if (a.isEmpty()) {
            playbackNote->setText("尚无播放实例。点击左侧「添加」，让此图层播放所选动作。");
            return;
        }
        instanceTitle->setText(QString("播放实例  %1").arg(instance));
        name->setText(plain(a.value("name")).toString());
        instanceMotion->setCurrentIndex(instanceMotion->findData(a.value("animation").toInt()));
        QStringList bound;
        for (auto it=playbackNumbers.cbegin();it!=playbackNumbers.cend();++it) {
            auto value=a.value(it.key());
            if (value.isObject()) bound.append(it.key());
            it.value()->setValue(plain(value).toDouble(it.key()=="blendtime" ? .5 : 1.));
        }
        for (auto it=checks.cbegin();it!=checks.cend();++it) {
            auto value=a.value(it.key());
            if (value.isObject()) bound.append(it.key());
            it.value()->setChecked(plain(value).toBool(it.key()=="visible"));
        }
        playbackNote->setText(bound.isEmpty() ? QString("实例混合请在 F5 原生预览中查看。") :
            "已绑定 "+bound.join("、")+"，此处只改默认值。");
    }

    void sync(bool rebuild=true)
    {
        QScopedValueRollback<bool> guard(busy,true);
        if (pendingWeights) pending(false);
        const auto &m=draft.model;
        const bool animated=!m.clips.isEmpty();
        group->button(C::Bind)->setEnabled(!rows.isEmpty());
        group->button(C::Frame)->setEnabled(animated);
        group->button(C::Play)->setEnabled(animated);
        group->button(canvas->mode)->setChecked(true);
        pages->setCurrentIndex(canvas->mode);
        undo->setEnabled(!steps.isEmpty());
        redo->setEnabled(!future.isEmpty());
        confirm->setEnabled(draft.instances!=original.instances || m.bytes!=original.model.bytes);
        attach->setEnabled(animated);
        motion->setEnabled(animated);
        bar->setEnabled(animated);
        frame->setEnabled(animated);
        const int b=canvas->bone;
        if (b>=0) {
            if (rebuild) {
                QList<int> counts(rows.size(),0);
                for (int i=0;i<m.count;++i) {
                    const auto v=m.vertex(i);
                    for (int j=0;j<4;++j) if (v.weights[j]>0) ++counts[v.bones[j]];
                }
                for (int j=0;j<rows.size();++j) rows[j]->setText(1,QString::number(counts.at(j)));
            }
            tree->setCurrentItem(rows.at(b));
            auto title=boneName(draft,b);
            const int p=m.bones.at(b).parent;
            bindName->setText(p<0 ? title+"    根" : QString("%1    父级 %2").arg(title).arg(p));
            paintBone->setText(title);
            poseBone->setText(title+QString("    第 %1 帧").arg(canvas->frame));
            for (auto *text : {bindName,paintBone,poseBone}) {
                text->setWordWrap(true);
                text->setToolTip(text->text().toHtmlEscaped());
            }
            const auto base=m.bind(b);
            bindX->setValue(base(0,3));
            bindY->setValue(base(1,3));
        }
        const auto v=m.vertex(canvas->vertex);
        point->setValue(canvas->vertex);
        vx->setValue(v.point.x());
        vy->setValue(v.point.y());
        uv->setText(QString("UV   %1,  %2").arg(v.uv.x(),0,'f',4).arg(v.uv.y(),0,'f',4));
        if (b>=0) {
            normalize->setEnabled(false);
            revert->setEnabled(false);
            for (int i=0;i<4;++i) {
                owners[i]->setCurrentIndex(v.weights[i]>0 ? v.bones[i]+1 : 0);
                amounts[i]->setValue(v.weights[i]);
                amounts[i]->setEnabled(v.weights[i]>0);
            }
        }
        syncInstances();
        if (animated) {
            const auto &c=m.clip(canvas->clip);
            motion->setCurrentIndex(motion->findData(c.id));
            canvas->frame=qBound(0,canvas->frame,c.length);
            bar->setRange(0,c.length);
            frame->setMaximum(c.length);
            bar->setValue(canvas->frame);
            frame->setValue(canvas->frame);
            length->setText(QString("/ %1").arg(c.length));
            const auto values=m.sample(c,b,canvas->frame);
            double input[]{values[0],values[1],qRadiansToDegrees(values[5]),values[6],values[7]};
            for (int i=0;i<5;++i) poseFields[i]->setValue(input[i]);
            fps->setValue(m.fps(c));
            loop->setCurrentIndex(loop->findData(c.mode));
            end->setMaximum(c.length);
            if (lastClip!=c.id) end->setValue(c.length);
            lastClip=c.id;
            tween->setEnabled(end->value()>canvas->frame+1);
        } else length->setText("无动作");
        const QString hint=noTexture ? "未读取到底图，显示网格。  " : "";
        const QString status=canvas->mode==C::Frame || canvas->mode==C::Play
            ? "单动作静态参考    F5 查看原生混合"
            : "静态网格    右键平移    Ctrl+滚轮缩放";
        message->setText(hint+status);
        message->setToolTip((hint+status).toHtmlEscaped());
        canvas->refresh();
    }

    bool apply(const Obj &step)
    {
        if (busy || pendingWeights) return false;
        try {
            if (steps.size()>=4096) throw pkg::Error("已达到本批次操作上限，请先应用。");
            auto previous=draft;
            draft.apply({step});
            const bool changed=draft.model.bytes!=previous.model.bytes || draft.instances!=previous.instances;
            if (changed) {
                steps.append(step);
                future={};
            }
            sync();
            return changed;
        } catch (const pkg::Error &e) {
            sync();
            warn(QString::fromUtf8(e.what()));
            return false;
        }
    }

    void walk(bool forward)
    {
        auto history=steps;
        auto later=future;
        if (forward) {
            if (later.isEmpty()) return;
            history.append(later.takeAt(later.size()-1));
        } else {
            if (history.isEmpty()) return;
            later.append(history.takeAt(history.size()-1));
        }
        try {
            auto next=original;
            if (!history.isEmpty()) next.apply(history);
            draft=std::move(next);
            steps=history;
            future=later;
            sync();
        } catch (const pkg::Error &e) { warn(QString::fromUtf8(e.what())); }
    }

    const Draft &original;
    Draft draft;
    bool busy=false,pendingWeights=false,noTexture;
    Arr future,listed;
    int instance=-1,lastClip=-1;
    C *canvas;
    QButtonGroup *group;
    QStackedWidget *pages;
    QTreeWidget *tree,*plays;
    QList<QTreeWidgetItem *> rows;
    QComboBox *motion,*easing,*loop,*instanceMotion;
    QSpinBox *frame,*end,*point;
    QSlider *bar;
    QPushButton *attach,*detach,*tween,*confirm,*undo,*redo,*normalize=nullptr,*revert=nullptr;
    QLineEdit *name;
    QLabel *message,*length,*uv,*bindName,*paintBone,*poseBone,*instanceTitle,*playbackNote;
    QWidget *playbackBox;
    QDoubleSpinBox *bindX,*bindY,*vx,*vy,*radius,*force,*fps;
    QCheckBox *follow,*subtract;
    std::array<QDoubleSpinBox *,5> poseFields;
    std::array<QComboBox *,4> owners{};
    std::array<QDoubleSpinBox *,4> amounts{};
    QMap<QString,QDoubleSpinBox *> playbackNumbers;
    QMap<QString,QCheckBox *> checks;
};
} // namespace

std::optional<Arr> editRig(QWidget *parent,const Draft &draft,const QString &layer,
                            const QImage &texture,const Theme &colors)
{
    RigDialog dialog(parent,draft,layer,texture,colors);
    if (dialog.exec()!=QDialog::Accepted) return std::nullopt;
    return dialog.steps;
}
} // namespace wpe::gui
