// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "rigbuilder.h"
#include "rigcontrols.h"
#include "rigdialog.h"

#include <QCheckBox>
#include <QDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
using scene::rig::Source;
using scene::rig::Draft;
using namespace rigcontrols;

struct Setup {
    Obj data;
    int selected=0,action=0;

    Arr bones() const { return data.value("bones").toArray(); }
    Arr motions() const { return data.value("motions").toArray(); }
    Obj joint() const { return bones().at(selected).toObject(); }
    Obj motion() const { return motions().at(action).toObject(); }

    void setJoint(const Obj &v)
    {
        auto chain=bones();
        chain.replace(selected,v);
        data.insert("bones",chain);
    }
};

Obj actionRecord(const Arr &motions)
{
    int n=1;
    QSet<QString> titles;
    for (const auto &v : motions) titles.insert(v.toObject().value("name").toString());
    while (titles.contains("动作 "+QString::number(n))) ++n;
    return {{"name","动作 "+QString::number(n)},{"lastFrame",60},{"fps",30},{"mode","loop"}};
}

Setup initial(QSize size)
{
    const bool horizontal=size.width()>=size.height();
    const QPointF point(horizontal ? .25*size.width() : 0,horizontal ? 0 : .25*size.height());
    Arr bones{Obj{{"name","根"},{"parent",-1},{"x",-point.x()},{"y",-point.y()}},
              Obj{{"name","关节 1"},{"parent",0},{"x",point.x()},{"y",point.y()}}};
    int x=horizontal ? 12 : qBound(2,qRound(12.*size.width()/size.height()),12);
    int y=horizontal ? qBound(2,qRound(12.*size.height()/size.width()),12) : 12;
    return {Obj{{"columns",x},{"rows",y},{"bones",bones},{"binding","smooth"},
                {"motions",Arr{actionRecord({})}},{"play",true}},1,0};
}

class RigBuilder final : public QDialog {
public:
    RigBuilder(QWidget *parent,const Source &input,const QString &layer,const Theme &colors)
        : QDialog(parent),source(input),name(layer),theme(colors),state(initial(input.size)),
          sheet(display(state))
    {
        setObjectName("rigBuilder");
        setWindowTitle("创建骨骼网格 — "+name);
        setSizeGripEnabled(true);
        if (parent->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"))
            setAttribute(Qt::WA_DontShowOnScreen);
        resize(QSize(1040,612).boundedTo(parent->screen()->availableSize()-QSize(28,58)));
        auto *box=new QVBoxLayout(this);
        box->setSpacing(8);
        canvas=new RigCanvas(sheet,source.pixels,theme);
        canvas->setAccessibleName("关节位置，单击图片添加，拖动或按方向键移动");
        top(box);
        auto *split=new QSplitter;
        split->setChildrenCollapsible(false);
        hierarchy(split);
        split->addWidget(canvas);
        inspector(split);
        split->setStretchFactor(1,1);
        split->setSizes({178,562,266});
        box->addWidget(split,1);
        footer(box);
        canvas->chooseBone=[this](int index){ select(index); };
        canvas->place=[this](QPointF point){ appendJoint(point); };
        canvas->arrange=[this](const Obj &step){ return display(moved(step)); };
        canvas->change=[this](const Obj &step){ change(moved(step)); };
        canvas->report=[this](const QString &error){ warn(error); };
        sync();
        canvas->fit();
    }

    GridSetup result;

private:
    Draft display(const Setup &s) const
    {
        // A construction view only needs bind data. Do not allocate full
        // motion tracks for every intermediate point during a drag.
        auto data=s.data;
        data.insert("motions",Arr{Obj{{"lastFrame",1}}});
        data.insert("play",false);
        return source.build(data);
    }

    void top(QVBoxLayout *box)
    {
        auto *row=new QHBoxLayout;
        row->setSpacing(6);
        columns=integer("gridColumns",128);
        rows=integer("gridRows",128);
        for (auto *spin : {columns,rows}) {
            spin->setMinimum(1);
            spin->setMinimumWidth(66);
        }
        columns->setAccessibleName("网格列数");
        rows->setAccessibleName("网格行数");
        row->addWidget(label("列"));
        row->addWidget(columns);
        row->addWidget(label("行"));
        row->addWidget(rows);
        row->addSpacing(12);
        row->addWidget(label("初始绑定"));
        binding=choice("gridBinding");
        binding->setAccessibleName("初始绑定");
        binding->addItem("平滑","smooth");
        binding->addItem("刚性","rigid");
        binding->setMinimumWidth(92);
        row->addWidget(binding);
        row->addStretch();
        auto *wire=new QCheckBox("网格");
        wire->setChecked(true);
        wire->setObjectName("gridLines");
        row->addWidget(wire);
        auto *tint=new QCheckBox("权重");
        tint->setObjectName("gridHeat");
        row->addWidget(tint);
        auto *fit=command("gridFit","适应窗口");
        row->addWidget(fit);
        box->addLayout(row);
        connect(columns,&QSpinBox::valueChanged,this,[this](int n){ setting("columns",n); });
        connect(rows,&QSpinBox::valueChanged,this,[this](int n){ setting("rows",n); });
        connect(binding,&QComboBox::currentIndexChanged,this,[this]{ setting("binding",binding->currentData().toString()); });
        connect(fit,&QPushButton::clicked,canvas,&RigCanvas::fit);
        connect(wire,&QCheckBox::toggled,this,[this](bool on){canvas->lines=on;canvas->refresh();});
        connect(tint,&QCheckBox::toggled,this,[this](bool on){canvas->tint=on;canvas->refresh();});
    }

    void hierarchy(QSplitter *split)
    {
        auto *side=new QWidget;
        auto *box=new QVBoxLayout(side);
        box->setContentsMargins(0,0,3,0);
        box->setSpacing(5);
        side->setMinimumWidth(156);
        tree=new QTreeWidget;
        tree->setObjectName("gridSkeleton");
        tree->setAccessibleName("骨骼层级");
        tree->setHeaderLabels({"骨骼","编号"});
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(0,QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
        tree->setIndentation(14);
        tree->setRootIsDecorated(false);
        tree->setUniformRowHeights(true);
        tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        box->addWidget(tree,1);
        auto *tools=new QHBoxLayout;
        tools->setSpacing(2);
        add=command("gridAdd","添加子骨","按 Insert 在所选关节后添加，或直接单击图中位置");
        remove=command("gridRemove","删除","删除当前关节，子骨骼改接父级");
        tools->addWidget(add);
        tools->addWidget(remove);
        box->addLayout(tools);
        auto *summary=label(QString("图片  %1 × %2").arg(source.size.width()).arg(source.size.height()),true);
        summary->setToolTip(source.texture.toHtmlEscaped());
        box->addWidget(summary);
        count=label("",true);
        box->addWidget(count);
        split->addWidget(side);
        connect(tree,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *row){
            if (row && !busy) select(row->data(0,Qt::UserRole).toInt());
        });
        connect(add,&QPushButton::clicked,this,[this] {
            const auto p=state.joint();
            double x=p.value("x").toDouble(), y=p.value("y").toDouble();
            if (source.size.width()>=source.size.height()) x+=source.size.width()*.125;
            else y+=source.size.height()*.125;
            appendJoint({x,y});
        });
        connect(remove,&QPushButton::clicked,this,[this]{ removeJoint(); });
        for (auto *target : {static_cast<QWidget *>(canvas),static_cast<QWidget *>(tree)}) {
            auto *insert=new QShortcut(QKeySequence(Qt::Key_Insert),target);
            auto *del=new QShortcut(QKeySequence(Qt::Key_Delete),target);
            insert->setContext(Qt::WidgetShortcut);
            del->setContext(Qt::WidgetShortcut);
            connect(insert,&QShortcut::activated,add,&QPushButton::click);
            connect(del,&QShortcut::activated,remove,&QPushButton::click);
        }
    }

    void inspector(QSplitter *split)
    {
        auto *scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setMinimumWidth(238);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *fields=new QWidget;
        auto *form=new QFormLayout(fields);
        form->setContentsMargins(7,1,3,3);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setHorizontalSpacing(9);
        form->setVerticalSpacing(7);
        auto title=[&](const QString &caption){
            auto *heading=label(caption);
            heading->setObjectName("propertyTitle");
            form->addRow(heading);
        };
        title("关节位置");
        jointName=new QLineEdit;
        jointName->setObjectName("gridBoneName");
        jointName->setMaxLength(128);
        form->addRow("名称",jointName);
        parentBone=choice("gridParent");
        form->addRow("父骨骼",parentBone);
        x=decimal("gridX",-100000,100000,1,2);
        y=decimal("gridY",-100000,100000,1,2);
        for (auto *p : {x,y}) p->setSuffix(" px");
        form->addRow("位置 X",x);
        form->addRow("位置 Y",y);
        form->addRow(label("图片中心为原点，Y 向上",true));
        title("初始动作");
        auto *buttons=new QHBoxLayout;
        buttons->setSpacing(2);
        motion=choice("gridMotions");
        motion->setAccessibleName("选择动作");
        addMotion=command("gridAddMotion","＋","新建动作");
        removeMotion=command("gridRemoveMotion","−","删除所选动作，至少保留一个");
        addMotion->setFixedWidth(36);
        removeMotion->setFixedWidth(36);
        buttons->addWidget(motion,1);
        buttons->addWidget(addMotion);
        buttons->addWidget(removeMotion);
        form->addRow(buttons);
        motionName=new QLineEdit;
        motionName->setMaxLength(128);
        motionName->setObjectName("gridMotionName");
        form->addRow("名称",motionName);
        fps=decimal("gridFps",1,240,1,3);
        fps->setSuffix(" fps");
        end=integer("gridLast",36000);
        end->setMinimum(1);
        form->addRow("帧率",fps);
        form->addRow("末帧",end);
        mode=choice("gridMode");
        mode->addItem("循环","loop");
        mode->addItem("往返","mirror");
        mode->addItem("单次","single");
        form->addRow("播放",mode);
        play=new QCheckBox("在图层上播放首个动作");
        play->setObjectName("gridPlay");
        form->addRow(play);
        scroll->setWidget(fields);
        split->addWidget(scroll);
        connect(jointName,&QLineEdit::editingFinished,this,[this]{ joint("name",jointName->text().trimmed()); });
        connect(x,&QDoubleSpinBox::valueChanged,this,[this](double v){ joint("x",v); });
        connect(y,&QDoubleSpinBox::valueChanged,this,[this](double v){ joint("y",v); });
        connect(parentBone,&QComboBox::currentIndexChanged,this,[this]{ joint("parent",parentBone->currentData().toInt()); });
        connect(motion,&QComboBox::currentIndexChanged,this,[this](int i){
            if (busy || i<0 || i>=state.motions().size()) return;
            state.action=i;
            sync(false);
        });
        connect(addMotion,&QPushButton::clicked,this,[this]{
            auto next=state;
            auto list=next.motions();
            next.action=list.size();
            list.append(actionRecord(list));
            next.data.insert("motions",list);
            change(next);
        });
        connect(removeMotion,&QPushButton::clicked,this,[this]{
            auto next=state;
            auto list=next.motions();
            if (list.size()<2) return;
            list.removeAt(next.action);
            next.action=qMin(next.action,int(list.size())-1);
            next.data.insert("motions",list);
            change(next);
        });
        connect(motionName,&QLineEdit::editingFinished,this,[this]{ action("name",motionName->text().trimmed()); });
        connect(fps,&QDoubleSpinBox::valueChanged,this,[this](double rate){ action("fps",rate); });
        connect(end,&QSpinBox::valueChanged,this,[this](int n){ action("lastFrame",n); });
        connect(mode,&QComboBox::currentIndexChanged,this,[this]{ action("mode",mode->currentData().toString()); });
        connect(play,&QCheckBox::toggled,this,[this](bool enabled){ setting("play",enabled); });
    }

    void footer(QVBoxLayout *box)
    {
        auto *row=new QHBoxLayout;
        undo=command("gridUndo","撤销","撤销建模操作  Ctrl+Z");
        redo=command("gridRedo","重做","重做建模操作  Ctrl+Y");
        undo->setShortcut(QKeySequence::Undo);
        redo->setShortcut(QKeySequence("Ctrl+Y"));
        row->addWidget(undo);
        row->addWidget(redo);
        message=label("",true);
        message->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        row->addWidget(message,1);
        auto *adjust=command("gridAdjust","编辑姿态…","先编辑权重和姿态，应用时一次创建网格");
        auto *create=command("gridCreate","创建","创建网格和绑定，可按 Ctrl+F11 继续编辑");
        auto *cancel=command("gridCancel","取消");
        row->addWidget(adjust);
        row->addWidget(create);
        row->addWidget(cancel);
        box->addLayout(row);
        connect(undo,&QPushButton::clicked,this,[this]{ step(false); });
        connect(redo,&QPushButton::clicked,this,[this]{ step(true); });
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(create,&QPushButton::clicked,this,[this]{ commit(false); });
        connect(adjust,&QPushButton::clicked,this,[this]{ commit(true); });
    }

    void commit(bool adjust)
    {
        try {
            const auto draft=source.build(state.data);
            Arr steps;
            if (adjust) {
                auto pending=editRig(this,draft,name,source.pixels,theme);
                if (!pending) return;
                steps=*pending;
            }
            result={state.data,steps};
            accept();
        } catch (const pkg::Error &e) { warn(QString::fromUtf8(e.what())); }
    }

    void warn(const QString &s)
    {
        message->setText(message->fontMetrics().elidedText(s,Qt::ElideRight,qMax(240,message->width())));
        message->setToolTip(s.toHtmlEscaped());
    }

    void select(int bone)
    {
        if (busy || bone<0 || bone>=state.bones().size()) return;
        state.selected=bone;
        sync(false);
    }

    void setting(const QString &k,const QJsonValue &v)
    {
        if (busy) return;
        Setup next=state;
        next.data.insert(k,v);
        change(next);
    }

    void joint(const QString &k,const QJsonValue &v)
    {
        if (busy) return;
        Setup next=state;
        auto j=state.joint();
        j.insert(k,v);
        next.setJoint(j);
        change(next);
    }

    void action(const QString &k,const QJsonValue &v)
    {
        if (busy) return;
        Setup next=state;
        auto list=state.motions();
        auto m=state.motion();
        m.insert(k,v);
        list.replace(state.action,m);
        next.data.insert("motions",list);
        change(next);
    }

    Setup moved(const Obj &step) const
    {
        Setup next=state;
        auto row=state.joint();
        const auto parent=row.value("parent").toInt();
        const auto p=parent>=0 ? state.bones().at(parent).toObject() : Obj{};
        for (const auto key : {"x","y"})
            row.insert(key,step.value(key).toDouble()+p.value(key).toDouble());
        next.setJoint(row);
        return next;
    }

    void appendJoint(QPointF pos)
    {
        auto rows=state.bones();
        if (rows.size()>=64) { warn("最多可放置 64 根骨骼。"); return; }
        Setup next=state;
        next.selected=rows.size();
        QSet<QString> titles;
        for (const auto &v : std::as_const(rows)) titles.insert(v.toObject().value("name").toString());
        int n=1;
        while (titles.contains("关节 "+QString::number(n))) ++n;
        rows.append(Obj{{"name","关节 "+QString::number(n)},{"parent",state.selected},
                        {"x",pos.x()},{"y",pos.y()}});
        next.data.insert("bones",rows);
        change(next);
    }

    void removeJoint()
    {
        const int target=state.selected;
        if (!target) return;
        Setup next=state;
        next.selected=state.joint().value("parent").toInt();
        Arr remaining;
        const auto chain=state.bones();
        for (int i=0;i<chain.size();++i) {
            if (i==target) continue;
            auto joint=chain.at(i).toObject();
            const auto parent=joint.value("parent").toInt();
            if (parent==target) joint.insert("parent",next.selected);
            if (parent>target) joint.insert("parent",parent-1);
            remaining.append(joint);
        }
        next.data.insert("bones",remaining);
        change(next);
    }

    void change(const Setup &next)
    {
        if (busy || state.data==next.data) return;
        try {
            Source::validateRecipe(next.data);
            auto candidate=display(next);
            if (previous.size()==512) previous.removeFirst();
            previous.append(state);
            future.clear();
            state=next;
            sheet=std::move(candidate);
            sync();
        } catch (const pkg::Error &e) {
            sync();
            warn(QString::fromUtf8(e.what()));
        }
    }

    void step(bool forward)
    {
        auto &from=forward ? future : previous;
        auto &to=forward ? previous : future;
        if (from.isEmpty() || busy) return;
        to.append(state);
        state=from.takeLast();
        sheet=display(state);
        sync();
    }

    void sync(bool rebuild=true)
    {
        QScopedValueRollback<bool> guard(busy,true);
        const auto joints=state.bones(),motions=state.motions();
        const auto bone=state.joint(),action=state.motion();
        if (rebuild) {
            columns->setValue(state.data["columns"].toInt());
            rows->setValue(state.data["rows"].toInt());
            binding->setCurrentIndex(binding->findData(state.data["binding"].toString()));
            items.clear();
            tree->clear();
            for (int i=0;i<joints.size();++i) {
                const auto info=joints.at(i).toObject();
                const int parent=info.value("parent").toInt();
                auto *row=new QTreeWidgetItem;
                if (parent>=0) items.at(parent)->addChild(row);
                else tree->addTopLevelItem(row);
                row->setText(0,info.value("name").toString());
                row->setToolTip(0,row->text(0).toHtmlEscaped());
                row->setText(1,QString::number(i));
                row->setTextAlignment(1,Qt::AlignRight|Qt::AlignVCenter);
                row->setData(0,Qt::UserRole,i);
                items.append(row);
            }
            tree->expandAll();
            count->setText(QString("顶点 %1    面 %2").arg(sheet.model.count).arg(sheet.model.indices.size()/3));
            motion->clear();
            for (const auto &v : motions) motion->addItem(v.toObject().value("name").toString());
            play->setChecked(state.data.value("play").toBool());
        }
        const auto selected=state.selected;
        tree->setCurrentItem(items.at(selected));
        tree->scrollToItem(items.at(selected));
        add->setEnabled(joints.size()<64);
        remove->setEnabled(selected>0);
        jointName->setText(bone.value("name").toString());
        parentBone->clear();
        if (!selected) parentBone->addItem("无",-1);
        for (int i=0;i<selected;++i) parentBone->addItem(items.at(i)->text(0),i);
        parentBone->setEnabled(selected!=0);
        parentBone->setCurrentIndex(parentBone->findData(bone.value("parent").toInt()));
        x->setValue(bone.value("x").toDouble());
        y->setValue(bone.value("y").toDouble());
        motion->setCurrentIndex(state.action);
        motionName->setText(action.value("name").toString());
        addMotion->setEnabled(motions.size()<16);
        removeMotion->setEnabled(motions.size()>1);
        fps->setValue(action.value("fps").toDouble());
        end->setValue(action.value("lastFrame").toInt());
        mode->setCurrentIndex(mode->findData(action.value("mode").toString()));
        undo->setEnabled(!previous.isEmpty());
        redo->setEnabled(!future.isEmpty());
        canvas->bone=selected;
        warn("单击画布添加子骨骼    拖动关节    右键平移");
        canvas->refresh();
    }

    const Source &source;
    const QString name;
    const Theme theme;
    Setup state;
    QList<Setup> previous,future;
    Draft sheet;
    RigCanvas *canvas;
    QTreeWidget *tree;
    QList<QTreeWidgetItem *> items;
    QSpinBox *rows,*columns,*end;
    QDoubleSpinBox *x,*y,*fps;
    QLineEdit *jointName,*motionName;
    QComboBox *binding,*parentBone,*motion,*mode;
    QCheckBox *play;
    QLabel *count,*message;
    QPushButton *add,*remove,*addMotion,*removeMotion,*undo,*redo;
    bool busy=false;
};
} // namespace

std::optional<GridSetup> setupRig(QWidget *parent,const Source &source,const QString &layer,const Theme &theme)
{
    RigBuilder editor(parent,source,layer,theme);
    if (editor.exec()!=QDialog::Accepted) return {};
    return editor.result;
}
} // namespace wpe::gui
