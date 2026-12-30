// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "camerapathdialog.h"
#include "scene/camerapath.h"
#include "scene/timeline.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace wpe::gui {
namespace {
namespace cam=scene::camera;
using Obj=QJsonObject;
using Arr=QJsonArray;

QString display(double v)
{
    return QString::number(v,'g',10);
}

QString keyMode(const QString &kind)
{
    static const QMap<QString,QString> labels{{"linear","线性"},{"smooth","平滑"},{"step","阶跃"},
                                            {"custom","自定义"},{"mixed","分轴"}};
    return labels.value(kind,kind);
}

QString explanation(const QString &reason)
{
    static const QMap<QString,QString> messages{
        {"Layer is locked","请先解锁相机图层。"},
        {"Invalid camera path name","片段名称不能为空。"},
        {"Shortening this path would merge camera keys","缩短后有关键帧重合，请增加帧数。"},
        {"Camera key already exists at destination","目标帧已有同一轴的关键帧。"},
        {"Cannot remove the last key of a camera curve","每条曲线至少需要保留一个关键帧。"},
        {"Cannot retime a camera path with events","片段含事件，暂时无法调整长度。"},
        {"Only an orthographic default camera supports XY paths","当前支持正交投影下的默认相机。"},
        {"Separate camera target is read-only","此相机单独设置了目标曲线。"},
        {"Parented camera is read-only","此相机有父级变换。"},
        {"Bound camera path or queue is read-only","路径或播放队列由绑定控制。"},
        {"Legacy timestamp path is read-only","暂时无法编辑旧版时间戳路径。"},
        {"Specify the asset library to check this camera path","请先在资源菜单选择引擎资产目录。"},
        {"Apply this batch before editing additional keys","已达本次操作上限，请先应用修改。"}
    };
    return messages.value(reason,reason);
}

class PathDialog final : public QDialog {
public:
    PathDialog(QWidget *parent,const Obj &snapshot)
        : QDialog(parent),initial(snapshot),draft(snapshot),writable(snapshot.value("editable").toBool())
    {
        setObjectName("cameraPaths");
        setWindowTitle("相机路径");
        if (parent && parent->testAttribute(Qt::WA_DontShowOnScreen)) setAttribute(Qt::WA_DontShowOnScreen);
        resize(886,577);
        setMinimumSize(734,453);
        const auto layer=snapshot.value("layer").toObject();
        auto *body=new QVBoxLayout(this);
        auto *bar=new QHBoxLayout;
        auto *title=new QLabel;
        title->setTextFormat(Qt::PlainText);
        const auto full=layer.value("name").toString("Camera");
        const auto id=snapshot.value("id").toInteger();
        title->setText(snapshot.value("create").toBool() ? "应用时新建二维相机" :
                       QString("相机    %1    ·    ID %2").arg(title->fontMetrics().elidedText(full,Qt::ElideMiddle,250)).arg(id));
        title->setToolTip((full+"\n"+snapshot.value("path").toString()).toHtmlEscaped());
        bar->addWidget(title,1);
        undo=button("撤销","pathUndo");
        redo=button("重做","pathRedo");
        undo->setToolTip("撤销路径编辑    Ctrl+Z");
        redo->setToolTip("重做路径编辑    Ctrl+Y");
        bar->addWidget(undo);
        bar->addWidget(redo);
        body->addLayout(bar);
        auto *split=new QSplitter;
        split->setChildrenCollapsible(false);
        body->addWidget(split,1);
        auto *left=new QWidget;
        auto *sequence=new QVBoxLayout(left);
        sequence->setContentsMargins(0,0,5,0);
        split->addWidget(left);
        auto *order=new QHBoxLayout;
        queue=new QComboBox;
        queue->setObjectName("pathQueue");
        queue->setAccessibleName("队列播放次序");
        queue->addItem("依次播放","sequential");
        queue->addItem("随机播放","random");
        order->addWidget(new QLabel("播放队列"));
        order->addWidget(queue,1);
        sequence->addLayout(order);
        list=table({"片段","帧数"},"pathList");
        list->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
        list->setMinimumWidth(172);
        sequence->addWidget(list,1);
        auto *tools=new QHBoxLayout;
        tools->setSpacing(3);
        add=button("新建","pathAdd");
        auto *copy=button("复制","pathDuplicate");
        auto *remove=button("移除","pathRemove");
        auto *up=button("↑","pathUp"),*down=button("↓","pathDown");
        up->setAccessibleName("片段上移");
        down->setAccessibleName("片段下移");
        up->setFixedWidth(27);
        down->setFixedWidth(27);
        for (auto *b : {add,copy,up,down,remove}) tools->addWidget(b);
        sequence->addLayout(tools);

        auto *right=new QWidget;
        split->addWidget(right);
        split->setSizes({243,613});
        split->setStretchFactor(1,1);
        auto *side=new QVBoxLayout(right);
        side->setContentsMargins(5,0,0,0);
        auto *naming=new QHBoxLayout;
        naming->addWidget(new QLabel("名称"));
        name=new QLineEdit;
        name->setMaxLength(256);
        name->setObjectName("pathName");
        name->setAccessibleName("片段名称");
        naming->addWidget(name,1);
        visible=new QCheckBox("参与播放");
        visible->setObjectName("pathVisible");
        naming->addWidget(visible);
        side->addLayout(naming);

        auto *settings=new QHBoxLayout;
        length=spin("pathLength","片段长度",1,scene::timeline::MaxLength);
        length->setSuffix(" 帧");
        length->setToolTip("调整总帧数，按比例移动片段中的关键帧");
        fps=spin("pathFps","帧率",1,scene::timeline::MaxFps);
        fps->setSuffix(" fps");
        mode=new QComboBox;
        mode->addItem("单次","single");
        mode->addItem("循环","loop");
        mode->setObjectName("pathMode");
        mode->setAccessibleName("片段播放方式");
        settings->addWidget(new QLabel("长度"));
        settings->addWidget(length,2);
        settings->addWidget(new QLabel("帧率"));
        settings->addWidget(fps,1);
        settings->addWidget(new QLabel("播放"));
        settings->addWidget(mode,1);
        side->addLayout(settings);
        keys=table({"帧","位置 X","位置 Y","缩放","插值"},"pathKeys");
        keys->header()->setDefaultAlignment(Qt::AlignCenter);
        keys->setMinimumHeight(81);
        side->addWidget(keys,1);
        auto *time=new QHBoxLayout;
        time->addWidget(new QLabel("当前帧"));
        frame=spin("pathFrame","当前帧",0,scene::timeline::MaxLength);
        time->addWidget(frame);
        seek=new QSlider(Qt::Horizontal);
        seek->setObjectName("pathSlider");
        seek->setAccessibleName("沿相机路径取值");
        time->addWidget(seek,1);
        timeLabel=new QLabel;
        timeLabel->setMinimumWidth(66);
        timeLabel->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        time->addWidget(timeLabel);
        side->addLayout(time);
        auto *values=new QHBoxLayout;
        for (const auto &key : {QString("x"),QString("y"),QString("zoom")}) {
            auto *box=new QDoubleSpinBox;
            const bool z=key=="zoom";
            const auto label=z ? QString("缩放") : key.toUpper();
            box->setObjectName("pathValue_"+key);
            box->setAccessibleName("相机"+label);
            box->setDecimals(z ? 5 : 3);
            box->setRange(z ? .01 : -1.e7,z ? 100 : 1.e7);
            box->setSingleStep(z ? .05 : 1.);
            box->setKeyboardTracking(false);
            box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            box->setMinimumWidth(87);
            box->setToolTip("修改数值即在当前帧写入这一轴，其他轴保留原曲线");
            values->addWidget(new QLabel(label));
            values->addWidget(box,1);
            connect(box,&QDoubleSpinBox::valueChanged,this,[this,key](double value){
                if (!updating) apply({{"op","key"},{"index",index},{"frame",frame->value()},{key,value}});
            });
            axes.insert(key,box);
        }
        side->addLayout(values);
        auto *actions=new QHBoxLayout;
        actions->addWidget(new QLabel("插值"));
        shape=new QComboBox;
        shape->setObjectName("pathEasing");
        shape->setAccessibleName("当前帧插值");
        shape->addItem("保持","");
        for (const auto &k : {"linear","smooth","step"}) shape->addItem(keyMode(k),k);
        actions->addWidget(shape);
        insert=button("补齐关键帧","pathInsert");
        insert->setToolTip("按当前曲线给没有关键帧的轴补点，保留其他轴的精度和插值");
        actions->addWidget(insert);
        actions->addStretch();
        move=button("移至当前帧","pathMoveKey");
        move->setToolTip("移动表中选中行的全部关键帧到当前帧");
        erase=button("删除所选帧","pathRemoveKey");
        actions->addWidget(move);
        actions->addWidget(erase);
        side->addLayout(actions);
        status=new QLabel;
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        status->setObjectName("pathStatus");
        body->addWidget(status);
        auto *foot=new QDialogButtonBox;
        commit=foot->addButton("应用",QDialogButtonBox::AcceptRole);
        commit->setObjectName("pathApply");
        commit->setAutoDefault(false);
        foot->addButton("取消",QDialogButtonBox::RejectRole)->setAutoDefault(false);
        body->addWidget(foot);

        connect(foot,&QDialogButtonBox::accepted,this,&QDialog::accept);
        connect(foot,&QDialogButtonBox::rejected,this,&QDialog::reject);
        connect(undo,&QPushButton::clicked,this,[this]{history(-1);});
        connect(redo,&QPushButton::clicked,this,[this]{history(1);});
        auto *back=new QShortcut(QKeySequence::Undo,this);
        auto *forward=new QShortcut(QKeySequence::Redo,this);
        connect(back,&QShortcut::activated,undo,&QPushButton::click);
        connect(forward,&QShortcut::activated,redo,&QPushButton::click);
        connect(list,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item){
            if (updating || !item) return;
            index=list->indexOfTopLevelItem(item);
            refreshClip(0);
        });
        connect(keys,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item){
            if (updating || !item) return;
            readFrame(selectedFrame());
        });
        connect(keys,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item){
            if (!updating && item) readFrame(selectedFrame());
        });
        connect(frame,&QSpinBox::valueChanged,this,[this](int f){if (!updating) readFrame(f);});
        connect(seek,&QSlider::valueChanged,this,[this](int f){if (!updating) readFrame(f);});
        connect(add,&QPushButton::clicked,this,[this]{
            const int row=list->topLevelItemCount();
            apply({{"op","create"},{"name",QString("路径 %1").arg(row+1)}},row,0);
            if (index==row) {name->setFocus();name->selectAll();}
        });
        connect(copy,&QPushButton::clicked,this,[this]{apply({{"op","duplicate"},{"index",index}},index+1);});
        connect(remove,&QPushButton::clicked,this,[this]{apply({{"op","remove"},{"index",index}},index,0);});
        connect(up,&QPushButton::clicked,this,[this]{reorder(-1);});
        connect(down,&QPushButton::clicked,this,[this]{reorder(1);});
        connect(queue,&QComboBox::currentIndexChanged,this,[this]{
            if (!updating) apply({{"op","queue"},{"queue",queue->currentData().toString()}});
        });
        connect(name,&QLineEdit::editingFinished,this,[this]{
            if (name->isModified() && !updating) option("name",name->text());
        });
        connect(visible,&QCheckBox::toggled,this,[this](bool on){option("visible",on);});
        connect(mode,&QComboBox::currentIndexChanged,this,[this]{option("mode",mode->currentData().toString());});
        connect(fps,&QSpinBox::valueChanged,this,[this](int value){option("fps",value);});
        connect(length,&QSpinBox::valueChanged,this,[this](int value){
            if (updating) return;
            const auto old=clip().value("options").toObject().value("length").toDouble(1.);
            apply({{"op","options"},{"index",index},{"length",value}},index,qRound(double(frame->value())*value/old));
        });
        connect(insert,&QPushButton::clicked,this,[this]{
            const auto f=frame->value();
            const auto values=cam::sample(draft,index,f);
            const auto present=byFrame.value(f);
            Obj step{{"op","key"},{"index",index},{"frame",f}};
            for (auto i=axes.constBegin();i!=axes.constEnd();++i)
                if (!present.contains(i.key())) step[i.key()]=values.value(i.key());
            apply(step);
        });
        connect(shape,&QComboBox::activated,this,[this]{
            const auto f=frame->value();
            const auto kind=shape->currentData().toString();
            if (updating || kind.isEmpty()) return;
            const auto row=byFrame.value(f);
            Obj step{{"op","key"},{"index",index},{"frame",f},{"interpolation",kind}};
            for (auto i=axes.constBegin();i!=axes.constEnd();++i)
                if (row.contains(i.key())) step[i.key()]=row.value(i.key());
            apply(step);
        });
        connect(move,&QPushButton::clicked,this,[this]{
            apply({{"op","moveKey"},{"index",index},{"frame",selectedFrame()},{"to",frame->value()}});
        });
        connect(erase,&QPushButton::clicked,this,[this]{
            apply({{"op","removeKey"},{"index",index},{"frame",selectedFrame()}});
        });
        queue->setEnabled(writable);
        copyButton=copy;
        removeButton=remove;
        upButton=up;
        downButton=down;
        refresh(0,0);
    }

    Arr steps() const
    {
        Arr result;
        for (int i=0;i<cursor;++i) result.append(log.at(i).step);
        return result;
    }

private:
    static QPushButton *button(const QString &text,const QString &id)
    {
        auto *b=new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        b->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
        return b;
    }
    static QTreeWidget *table(const QStringList &labels,const QString &id)
    {
        auto *t=new QTreeWidget;
        t->setObjectName(id);
        t->setColumnCount(labels.size());
        t->setHeaderLabels(labels);
        t->setRootIsDecorated(false);
        t->setUniformRowHeights(true);
        t->setSelectionMode(QAbstractItemView::SingleSelection);
        t->setMinimumWidth(138);
        t->header()->setStretchLastSection(false);
        t->header()->setSectionResizeMode(QHeaderView::Stretch);
        return t;
    }
    static QSpinBox *spin(const QString &id,const QString &label,int lo,int hi)
    {
        auto *s=new QSpinBox;
        s->setObjectName(id);
        s->setAccessibleName(label);
        s->setRange(lo,hi);
        s->setKeyboardTracking(false);
        return s;
    }
    int selectedFrame() const
    {
        const auto *row=keys->currentItem();
        return row ? row->data(0,Qt::UserRole).toInt() : -1;
    }
    Arr clips() const {return draft.value("document").toObject().value("paths").toArray();}
    Obj clip() const {return index<0 ? Obj{} : clips().at(index).toObject();}
    void reorder(int delta)
    {
        apply({{"op","move"},{"index",index},{"to",index+delta}},index+delta);
    }
    void option(const QString &field,const QJsonValue &val)
    {
        if (!updating) apply({{"op","options"},{"index",index},{field,val}});
    }
    void apply(const Obj &step,int select=-1,int pos=-1)
    {
        if (updating || !writable) return;
        try {
            if (cursor>=cam::MaxEdits) throw pkg::Error("Apply this batch before editing additional keys");
            const auto next=cam::apply(draft,{step});
            if (next==draft) return;
            log.resize(cursor);
            const int row=select<0 ? index : select;
            const int f=pos<0 ? frame->value() : pos;
            log.append(Change{step,index,frame->value(),row,f});
            ++cursor;
            draft=next;
            refresh(row,f);
        } catch (const pkg::Error &e) {
            refresh(index,frame->value());
            status->setText("未应用这次修改    "+explanation(QString::fromUtf8(e.what())));
        }
    }
    void history(int delta)
    {
        const int target=cursor+delta;
        if (target<0 || target>log.size()) return;
        const auto &edit=log.at(delta<0 ? target : cursor);
        cursor=target;
        draft=cursor ? cam::apply(initial,steps()) : initial;
        refresh(delta<0 ? edit.prev : edit.row,delta<0 ? edit.before : edit.after);
    }

    void refresh(int row,int f)
    {
        QScopedValueRollback<bool> lock(updating,true);
        undo->setEnabled(cursor>0);
        redo->setEnabled(cursor<log.size());
        queue->setCurrentIndex(queue->findData(draft.value("queue").toString()));
        list->clear();
        if (draft.value("supported").toBool()) {
            for (auto v : clips()) {
                const auto data=v.toObject();
                const auto n=data.value("name").toString();
                const bool on=data.value("visible").toBool(true);
                const auto label=(n.isEmpty() ? QString("未命名") : n)+(on ? "" : "  (停用)");
                const int count=data.value("options").toObject().value("length").toInt();
                auto *item=new QTreeWidgetItem(list,{label,QString::number(count)});
                item->setToolTip(0,label.toHtmlEscaped());
                item->setTextAlignment(1,Qt::AlignCenter);
            }
        }
        const int count=list->topLevelItemCount();
        index=count ? std::clamp(row,0,count-1) : -1;
        if (index>=0) list->setCurrentItem(list->topLevelItem(index));
        const bool changed=initial.value("document")!=draft.value("document") ||
                           initial.value("queue")!=draft.value("queue");
        commit->setEnabled(writable && changed && (count || !initial.value("create").toBool()));
        refreshClip(f);
    }
    void refreshClip(int pos)
    {
        QScopedValueRollback<bool> lock(updating,true);
        const bool valid=index>=0;
        const auto data=clip();
        const auto options=data.value("options").toObject();
        add->setEnabled(writable && list->topLevelItemCount()<cam::MaxPaths);
        copyButton->setEnabled(valid && add->isEnabled());
        removeButton->setEnabled(writable && valid);
        upButton->setEnabled(writable && index>0);
        downButton->setEnabled(writable && valid && index+1<list->topLevelItemCount());
        for (auto *w : QList<QWidget *>{name,visible,length,fps,mode}) w->setEnabled(writable && valid);
        for (auto *w : QList<QWidget *>{keys,frame,seek}) w->setEnabled(valid);
        for (auto *w : axes) w->setEnabled(writable && valid);
        name->setText(data.value("name").toString());
        visible->setChecked(valid && data.value("visible").toBool(true));
        mode->setCurrentIndex(mode->findData(options.value("mode").toString()));
        length->setValue(options.value("length").toInt(60));
        fps->setValue(options.value("fps").toInt(30));
        seek->setRange(0,valid ? length->value() : 0);
        frame->setRange(0,seek->maximum());
        keys->clear();
        byFrame.clear();
        const int f=std::clamp(pos,0,seek->maximum());
        QTreeWidgetItem *closest=nullptr;
        if (valid) {
            for (const auto &key : cam::keys(data)) {
                const auto row=key.toObject();
                const auto t=row.value("frame").toInt();
                byFrame.insert(t,row);
                QStringList cells{QString::number(t)};
                for (const auto field : {"x","y","zoom"})
                    cells<< (row.contains(field) ? display(row.value(field).toDouble()) : QString("—"));
                cells<<keyMode(row.value("interpolation").toString());
                auto *item=new QTreeWidgetItem(keys,cells);
                item->setData(0,Qt::UserRole,t);
                for (int i=0;i<cells.size();++i) {
                    item->setTextAlignment(i,Qt::AlignCenter);
                    item->setToolTip(i,cells.at(i));
                }
                if (!closest || t<=f) closest=item;
            }
        }
        if (closest) keys->setCurrentItem(closest);
        readFrame(f);
        if (!writable) status->setText("只读    "+explanation(draft.value("reason").toString()));
        else if (!valid) status->setText("点击“新建”添加路径片段。应用时写入工程，取消会丢弃本次修改。");
        else if (initial.value("layer").toObject().value("origin").isObject() ||
                 initial.value("layer").toObject().value("zoom").isObject())
            status->setText("此处只取路径曲线值。原有属性或脚本会保留，实际画面请用 F5 核对。");
        else status->setText("修改数值会写入对应轴。拖动滑块可查看曲线值，应用后按 F5 查看原生播放。");
    }
    void readFrame(int f)
    {
        QScopedValueRollback<bool> lock(updating,true);
        seek->setValue(f);
        frame->setValue(f);
        const bool valid=index>=0;
        const auto row=byFrame.value(f);
        const auto sample=valid ? cam::sample(draft,index,f) : Obj{};
        for (auto i=axes.constBegin();i!=axes.constEnd();++i)
            i.value()->setValue(sample.value(i.key()).toDouble(i.key()=="zoom" ? 1. : 0.));
        timeLabel->setText(valid ? QString::number(sample.value("seconds").toDouble(),'f',2)+" s" : "—");
        insert->setEnabled(writable && valid && (!row.contains("x") || !row.contains("y") || !row.contains("zoom")));
        shape->setEnabled(writable && !row.isEmpty());
        shape->setCurrentIndex(std::max(0,shape->findData(row.value("interpolation").toString())));
        move->setEnabled(writable && selectedFrame()>=0 && selectedFrame()!=f);
        erase->setEnabled(writable && selectedFrame()>=0);
    }
    struct Change { Obj step; int prev,before,row,after; };
    const Obj initial;
    Obj draft;
    const bool writable;
    bool updating=false;
    int cursor=0,index=-1;
    QList<Change> log;
    QMap<int,Obj> byFrame;
    QTreeWidget *list,*keys;
    QLineEdit *name;
    QCheckBox *visible;
    QSpinBox *length,*fps,*frame;
    QComboBox *queue,*mode,*shape;
    QSlider *seek;
    QMap<QString,QDoubleSpinBox *> axes;
    QPushButton *add,*undo,*redo,*copyButton,*removeButton,*upButton,*downButton;
    QPushButton *commit,*insert,*move,*erase;
    QLabel *timeLabel,*status;
};
} // namespace

QJsonArray editCameraPaths(QWidget *parent,const QJsonObject &snapshot)
{
    PathDialog dialog(parent,snapshot);
    return dialog.exec()==QDialog::Accepted ? dialog.steps() : QJsonArray{};
}
} // namespace wpe::gui
