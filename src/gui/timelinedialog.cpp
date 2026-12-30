// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "timelinedialog.h"
#include "timelineview.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QScrollArea>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace wpe::gui {
namespace {
namespace tl=scene::timeline;
using Obj=QJsonObject;
using Array=QJsonArray;
using pkg::Error;

QString fieldTitle(const QString &path)
{
    static const QHash<QString,QString> map{{"/origin","位置"},{"/scale","缩放"},{"/angles","旋转"},
        {"/alpha","不透明度"},{"/color","颜色"},{"/brightness","亮度"},{"/volume","音量"},
        {"/pointsize","字号"},{"/maxwidth","最大宽度"},{"/parallaxDepth","视差深度"},
        {"/zoom","相机缩放"},{"/fov","视野角"},{"/backgroundcolor","背景色"},{"/backgroundbrightness","背景亮度"}};
    if (map.contains(path)) return map.value(path);
    const auto keys=scene::json::splitPointer(path);
    if (keys.size()>4 && keys.first()=="effects")
        return QString("效果 %1.%2 · %3").arg(keys[1].toInt()+1).arg(keys[3].toInt()+1).arg(keys.last());
    if (keys.first()=="instanceoverride") return "粒子 · "+keys.last();
    if (keys.first()=="animationlayers") return QString("动画 %1 · %2").arg(keys[1].toInt()+1).arg(keys.last());
    return keys.last();
}

QString caption(const TimelineRow &row,int components)
{
    const QString suffix=row.path.contains("color",Qt::CaseInsensitive) ? "RGBA" : "XYZW";
    return (row.linked ? QString("↳ ") : QString())+fieldTitle(row.path)+
           (components>1 ? "  "+QString(suffix.at(row.axis)) : "");
}

template<typename T>
T *named(const char *key)
{
    auto *item=new T;
    item->setObjectName(key);
    return item;
}

QLabel *line(const QString &text={},bool wrap=false)
{
    auto *l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(wrap);
    l->setText(text);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}

QPushButton *action(const QString &label,const char *key,const QString &hint={})
{
    auto *b=button(label,key,hint);
    b->setAutoDefault(false);
    return b;
}

QComboBox *choice(const char *key)
{
    auto *c=named<QComboBox>(key);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setMinimumContentsLength(3);
    c->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    return c;
}

QDoubleSpinBox *decimal(const char *key,double minimum,double maximum,int digits)
{
    auto *input=named<QDoubleSpinBox>(key);
    input->setDecimals(digits);
    input->setRange(minimum,maximum);
    input->setKeyboardTracking(false);
    input->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    input->setAccelerated(true);
    return input;
}

QWidget *page(QTabWidget *tabs,const QString &name)
{
    auto *body=new QWidget;
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(body);
    tabs->addTab(scroll,name);
    return body;
}

QHBoxLayout *row(QVBoxLayout *owner)
{
    auto *bar=new QHBoxLayout;
    bar->setSpacing(6);
    owner->addLayout(bar);
    return bar;
}

QFormLayout *form(QVBoxLayout *owner)
{
    auto *fields=new QFormLayout;
    fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    fields->setVerticalSpacing(7);
    owner->addLayout(fields);
    return fields;
}

struct Entry {
    tl::Draft draft;
    Array ops;
    qint64 layer;
    QString path;
    int axis;
    double time;
    QSet<TimelineView::Key> selection;
};

class TimelineDialog final : public QDialog {
public:
    TimelineDialog(QWidget *owner,const Obj &scene,const Layout &layout,scene::ObjectId initial,
                   const Theme &theme,const TimelineHost &host);
    Array steps() const;
    void reject() override;
private:
    const Layout &layout;
    TimelineHost host;
    QList<Entry> history;
    int position=0;
    qint64 layerId=-1;
    int axis=0;
    QString field;
    bool locked=false,busy=false,syncing=false,session=false;
    int closeWhenReady=-1;
    const tl::Draft &draft() const { return history.at(position).draft; }
    QComboBox *layers,*available,*curve,*mode,*parentTrack;
    QPushButton *add,*drop,*undo,*redo,*copy,*paste,*erase,*apply,*write,*previous,*next,*replace,*setOptions;
    QDoubleSpinBox *frame,*number,*backX,*backY,*frontX,*frontY;
    QSpinBox *length,*fps;
    QCheckBox *wrap,*paused,*relative,*rescale,*lockAngle,*lockLength,*incoming,*outgoing;
    QLabel *notice,*timeLabel,*keyInfo,*units,*binding,*selection,*valueHint;
    QLineEdit *name;
    QWidget *tangents;
    QTabWidget *tabs;
    TimelineView *view;
    Array targets;
    Obj desc;
    QCheckBox *trust,*follow,*stabilize;
    QLabel *picture,*nativeInfo;
    QPushButton *seek,*stop,*openFrame;
    QTimer delay;
    Preview shown;
    Obj shownRequest;
    bool stopping=false;
    QTimer timer;
    QElapsedTimer clock;
    double initialTime=0;
    QPushButton *play;

    void buildKeys();
    void buildSettings();
    void buildPlayer();
    void rebuild(const QString &preferred,int component,double f,bool reset=false);
    void updateControls(bool reset);
    void report(const QString &text);
    void jump(int at);
    void setHistory(int to);
    void finish(int response);
    bool execute(const Array &steps,QString preferred={},std::optional<double> after={},
                 QSet<TimelineView::Key> selection={});
    Obj command(const QString &op,const QString &path={}) const;
    Obj interpolation() const;
    void insert();
    void interpolateSelection();
    void options();
    void showTangents();
    void playCurve();
    void endPlayback();

    Obj playback() const;
    void refreshPlayer();
    void run(bool close=false);
};

TimelineDialog::TimelineDialog(QWidget *owner,const Obj &scene,const Layout &map,scene::ObjectId initial,
                               const Theme &theme,const TimelineHost &context)
    : QDialog(owner),layout(map),host(context)
{
    setObjectName("timelineDialog");
    setWindowTitle("时间轴");
    setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    setProperty("authoring",true);
    if (owner->window()->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        setAttribute(Qt::WA_DontShowOnScreen);
    resize(1088,636);
    auto *body=new QVBoxLayout(this);
    body->setContentsMargins(12,10,12,10);
    body->setSpacing(8);
    auto *top=row(body);
    top->addWidget(new QLabel("图层"));
    layers=choice("timelineLayer");
    layers->setAccessibleName("选择图层");
    available=choice("timelineTarget");
    available->setAccessibleName("可添加的动画属性");
    top->addWidget(layers,5);
    top->addSpacing(10);
    top->addWidget(new QLabel("可添加"));
    top->addWidget(available,4);
    add=action("添加轨道","timelineAdd");
    drop=action("移除轨道","timelineRemove");
    undo=action("撤销","timelineUndo","撤销时间轴修改    Ctrl+Z");
    redo=action("重做","timelineRedo","重做时间轴修改    Ctrl+Y");
    top->addWidget(add);
    top->addWidget(drop);
    top->addSpacing(10);
    top->addWidget(undo);
    top->addWidget(redo);

    auto *splitter=new QSplitter(Qt::Horizontal);
    splitter->setChildrenCollapsible(false);
    auto *work=new QWidget;
    auto *left=new QVBoxLayout(work);
    left->setContentsMargins(0,0,5,0);
    left->setSpacing(6);
    auto *transport=row(left);
    previous=action("上一键","timelinePrev","上一个关键帧    Shift+左");
    next=action("下一键","timelineNext","下一个关键帧    Shift+右");
    play=action("播放曲线","timelinePlay","播放时间游标与曲线读数。实际场景请使用原生定位或 F5");
    transport->addWidget(previous);
    transport->addWidget(play);
    transport->addWidget(next);
    frame=decimal("timelineFrame",0,tl::MaxLength,3);
    frame->setPrefix("帧  ");
    frame->setMinimumWidth(115);
    frame->setAccessibleName("当前帧");
    transport->addWidget(frame,2);
    timeLabel=line();
    timeLabel->setMinimumWidth(80);
    transport->addWidget(timeLabel,2);
    auto *fit=action("适应","timelineFit","显示完整时间范围");
    auto *curves=new QCheckBox("曲线");
    curves->setChecked(true);
    auto *snap=new QCheckBox("吸附");
    snap->setChecked(true);
    snap->setToolTip("拖动时与临近关键帧对齐。按住 Shift 暂停吸附");
    transport->addWidget(fit);
    transport->addWidget(curves);
    transport->addWidget(snap);

    view=new TimelineView(theme);
    left->addWidget(view,1);
    auto *actions=row(left);
    selection=line();
    actions->addWidget(selection,1);
    copy=action("复制","timelineCopy","复制所选关键帧    Ctrl+C");
    paste=action("粘贴","timelinePaste","将已复制的键从当前帧开始放置    Ctrl+V");
    erase=action("删除键","timelineDelete","删除所选关键帧    Delete");
    actions->addWidget(copy);
    actions->addWidget(paste);
    actions->addWidget(erase);
    tabs=named<QTabWidget>("timelineTabs");
    tabs->setMinimumWidth(267);
    buildKeys();
    buildSettings();
    buildPlayer();
    splitter->addWidget(work);
    splitter->addWidget(tabs);
    splitter->setStretchFactor(0,1);
    splitter->setStretchFactor(1,0);
    splitter->setSizes({748,310});
    body->addWidget(splitter,1);
    auto *buttons=row(body);
    notice=line();
    notice->setObjectName("timelineStatus");
    buttons->addWidget(notice,1);
    apply=action("应用","timelineApply");
    auto *cancel=action("取消","timelineCancel");
    buttons->addWidget(apply);
    buttons->addWidget(cancel);

    tl::Draft initialDraft(scene);
    history.append(Entry{initialDraft,{},-1,{},0,0,{}});
    int preferred=-1,firstAnimated=-1;
    QMap<qint64,int> counts;
    for (const auto &item : initialDraft.list().value("tracks").toArray()) ++counts[item.toObject().value("id").toInteger()];
    for (const auto &layer : layout.layers) {
        QString label=QString("%1   %2").arg(layer.id).arg(layer.object.value("name").toString().left(120));
        if (counts.value(layer.id)) {
            label+=QString("    (%1)").arg(counts.value(layer.id));
            if (firstAnimated<0) firstAnimated=layers->count();
        }
        if (initial==layer.id) preferred=layers->count();
        if (layer.locked) label+="    已锁定";
        layers->addItem(label,layer.id);
    }
    layers->setCurrentIndex(preferred>=0 ? preferred : qMax(0,firstAnimated));
    connect(layers,&QComboBox::currentIndexChanged,this,[this] {
        if (!syncing) { endPlayback(); rebuild({},0,0,true); }
    });
    connect(add,&QPushButton::clicked,this,[this] {
        auto path=available->currentData().toString();
        if (path.isEmpty()) return;
        auto create=command("create",path);
        if (view->currentRow()>=0) {
            auto o=tl::option(desc.value("animation").toObject());
            for (auto key : {"length","fps","mode","wraploop","startpaused"})
                if (o.contains(key) && !o.value(key).isNull()) create.insert(key,o.value(key));
        }
        if (execute({create},path)) { tabs->setCurrentIndex(0); view->seek(0); }
    });
    connect(drop,&QPushButton::clicked,this,[this]{execute({command("remove")});});
    connect(undo,&QPushButton::clicked,this,[this]{setHistory(position-1);});
    connect(redo,&QPushButton::clicked,this,[this]{setHistory(position+1);});
    auto shortcut=[this](QKeySequence key,QPushButton *control){
        auto *sc=new QShortcut(key,this);
        connect(sc,&QShortcut::activated,control,&QPushButton::click);
    };
    shortcut(QKeySequence::Undo,undo);
    shortcut(QKeySequence("Ctrl+Y"),redo);
    shortcut(QKeySequence("Ctrl+Shift+Z"),redo);
    connect(previous,&QPushButton::clicked,this,[this]{jump(-1);});
    connect(next,&QPushButton::clicked,this,[this]{jump(1);});
    connect(play,&QPushButton::clicked,this,&TimelineDialog::playCurve);
    connect(frame,&QDoubleSpinBox::valueChanged,this,[this](double f){
        if (!syncing) { endPlayback(); view->seek(f); }
    });
    connect(curves,&QCheckBox::toggled,view,&TimelineView::setCurveVisible);
    connect(snap,&QCheckBox::toggled,view,&TimelineView::setSnap);
    connect(fit,&QPushButton::clicked,view,&TimelineView::fit);
    connect(copy,&QPushButton::clicked,view,&TimelineView::copySelection);
    connect(paste,&QPushButton::clicked,view,&TimelineView::pasteSelection);
    connect(erase,&QPushButton::clicked,view,&TimelineView::removeSelection);
    connect(apply,&QPushButton::clicked,this,[this]{finish(Accepted);});
    connect(cancel,&QPushButton::clicked,this,&TimelineDialog::reject);
    view->message=[this](const QString &s){report(s);};
    view->changed=[this]{updateControls(false);};
    view->edit=[this](const Array &ops,double f,QSet<TimelineView::Key> keys){
        return execute(ops,{},f,std::move(keys));
    };
    rebuild({},0,0,true);
    view->setFocus();
}

void TimelineDialog::buildKeys()
{
    auto *body=new QVBoxLayout(page(tabs,"关键帧"));
    keyInfo=line();
    body->addWidget(keyInfo);
    auto *fields=form(body);
    number=decimal("timelineValue",-tl::MaxValue,tl::MaxValue,8);
    number->setSingleStep(.1);
    units=new QLabel("数值");
    fields->addRow(units,number);
    curve=choice("timelineCurve");
    curve->addItem("线性","linear");
    curve->addItem("平滑","smooth");
    curve->addItem("阶跃","step");
    curve->addItem("自定义贝塞尔","custom");
    fields->addRow("插值",curve);
    tangents=new QWidget;
    auto *points=new QGridLayout(tangents);
    points->setContentsMargins(0,0,0,0);
    points->addWidget(new QLabel("水平比例"),0,1);
    points->addWidget(new QLabel("数值偏移"),0,2);
    incoming=new QCheckBox("入");
    outgoing=new QCheckBox("出");
    backX=decimal("timelineInX",-1,0,5);
    backY=decimal("timelineInY",-tl::MaxValue,tl::MaxValue,5);
    frontX=decimal("timelineOutX",0,1,5);
    frontY=decimal("timelineOutY",-tl::MaxValue,tl::MaxValue,5);
    for (auto *input : {backX,frontX}) input->setSingleStep(.05);
    for (auto *input : {backY,frontY}) input->setSingleStep(.1);
    points->addWidget(incoming,1,0);
    points->addWidget(backX,1,1);
    points->addWidget(backY,1,2);
    points->addWidget(outgoing,2,0);
    points->addWidget(frontX,2,1);
    points->addWidget(frontY,2,2);
    points->setColumnStretch(1,1);
    points->setColumnStretch(2,1);
    body->addWidget(tangents);
    lockAngle=new QCheckBox("联动角度");
    lockLength=new QCheckBox("联动长度");
    auto *locks=row(body);
    locks->addWidget(lockAngle);
    locks->addWidget(lockLength);
    auto *buttons=row(body);
    write=action("写入关键帧","timelineWrite","在当前分量写入数值，时间必须为整数帧");
    replace=action("应用到选中键","timelineInterpolate","只更新选中键的插值和手柄设置");
    buttons->addWidget(write);
    buttons->addWidget(replace);
    binding=line({},true);
    valueHint=line({},true);
    body->addSpacing(6);
    body->addWidget(binding);
    body->addWidget(valueHint);
    body->addStretch();
    body->addWidget(line("双击轨道添加键。拖动曲线上的菱形可调节数值，圆点控制切线。",true));
    connect(write,&QPushButton::clicked,this,&TimelineDialog::insert);
    connect(replace,&QPushButton::clicked,this,&TimelineDialog::interpolateSelection);
    connect(curve,&QComboBox::currentIndexChanged,this,[this]{
        if (!syncing && curve->currentData()=="custom" && !incoming->isChecked() && !outgoing->isChecked()) {
            incoming->setChecked(true);
            outgoing->setChecked(true);
        }
        showTangents();
    });
    for (auto *b : {incoming,outgoing,lockAngle}) connect(b,&QCheckBox::toggled,this,&TimelineDialog::showTangents);
}

void TimelineDialog::buildSettings()
{
    auto *body=new QVBoxLayout(page(tabs,"轨道"));
    auto *fields=form(body);
    name=named<QLineEdit>("timelineName");
    name->setMaxLength(256);
    name->setPlaceholderText("可留空");
    fields->addRow("动画名",name);
    auto *timing=new QHBoxLayout;
    length=named<QSpinBox>("timelineLength");
    length->setRange(1,tl::MaxLength);
    length->setSuffix(" 帧");
    length->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    fps=named<QSpinBox>("timelineFps");
    fps->setRange(1,tl::MaxFps);
    fps->setSuffix(" fps");
    fps->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    timing->addWidget(length,3);
    timing->addWidget(fps,2);
    fields->addRow("时长",timing);
    mode=choice("timelineMode");
    mode->addItem("循环","loop");
    mode->addItem("单次","single");
    mode->addItem("往返","mirror");
    fields->addRow("播放",mode);
    wrap=new QCheckBox("平滑回环");
    wrap->setObjectName("timelineWrap");
    paused=new QCheckBox("初始暂停");
    paused->setObjectName("timelinePaused");
    relative=new QCheckBox("相对值");
    relative->setObjectName("timelineRelative");
    relative->setToolTip("切换时会换算每个键的值，保持相对存档基础值的位置");
    rescale=new QCheckBox("按时长缩放键");
    rescale->setObjectName("timelineRetime");
    auto *a=row(body);
    a->addWidget(wrap);
    a->addWidget(paused);
    auto *b=row(body);
    b->addWidget(relative);
    b->addWidget(rescale);
    auto *group=form(body);
    parentTrack=choice("timelineParent");
    group->addRow("跟随轨道",parentTrack);
    group->setContentsMargins(0,4,0,0);
    setOptions=action("更新轨道","timelineOptions");
    body->addWidget(setOptions);
    body->addWidget(line("同组轨道共用时长、帧率和播放设置。平滑回环会让末帧返回首键值。",true));
    body->addStretch();
    connect(mode,&QComboBox::currentIndexChanged,this,[this]{
        if (syncing) return;
        if (mode->currentData()!="loop") wrap->setChecked(false);
        wrap->setEnabled(!locked && mode->currentData()=="loop");
    });
    connect(setOptions,&QPushButton::clicked,this,&TimelineDialog::options);
}

void TimelineDialog::buildPlayer()
{
    auto *body=new QVBoxLayout(page(tabs,"原生定位"));
    picture=line("等待取帧");
    picture->setObjectName("timelinePicture");
    picture->setAlignment(Qt::AlignCenter);
    picture->setMinimumHeight(138);
    picture->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    picture->setFrameStyle(QFrame::StyledPanel|QFrame::Sunken);
    nativeInfo=line({},true);
    nativeInfo->setObjectName("timelineNativeInfo");
    body->addWidget(picture);
    body->addWidget(nativeInfo);
    auto *tools=row(body);
    seek=action("取帧","timelineSeek");
    stop=action("停止","timelineStop");
    openFrame=action("查看原图","timelineFull");
    tools->addWidget(seek);
    tools->addWidget(stop);
    tools->addWidget(openFrame);
    trust=new QCheckBox("信任此场景并运行脚本");
    trust->setObjectName("timelineTrust");
    follow=new QCheckBox("移动游标后自动取帧");
    follow->setObjectName("timelineFollow");
    body->addWidget(trust);
    body->addWidget(follow);
    stabilize=new QCheckBox("整数帧微调");
    stabilize->setObjectName("timelineStabilize");
    stabilize->setToolTip("若原生定位偏到下一帧，对中间整数帧加 0.0001。仅影响本次定位。");
    body->addWidget(stabilize);
    connect(stabilize,&QCheckBox::toggled,this,[this]{refreshPlayer();});
    body->addStretch();
    body->addWidget(line("由 Wallpaper Engine 在临时副本中定位当前动画组。其他动画继续运行，可能播放声音。",true));
    trust->setEnabled(host.unavailable.isEmpty());
    delay.setSingleShot(true);
    delay.setInterval(240);
    connect(seek,&QPushButton::clicked,this,[this]{endPlayback(); run();});
    connect(stop,&QPushButton::clicked,this,[this]{
        follow->setChecked(false);
        if (busy) {
            stopping=true;
            host.cancel();
            nativeInfo->setText("正在停止…");
        } else run(true);
    });
    connect(openFrame,&QPushButton::clicked,this,[this]{
        if (shown.pixels.isNull()) return;
        QDialog image(this);
        image.setWindowTitle("Wallpaper Engine · 原生画面");
        if (testAttribute(Qt::WA_DontShowOnScreen)) image.setAttribute(Qt::WA_DontShowOnScreen);
        auto *box=new QVBoxLayout(&image);
        auto *label=new QLabel;
        auto pix=QPixmap::fromImage(shown.pixels);
        pix.setDevicePixelRatio(devicePixelRatioF());
        label->setPixmap(pix);
        box->addWidget(label);
        image.exec();
    });
    connect(trust,&QCheckBox::toggled,this,[this](bool on){
        if (!on) {
            follow->setChecked(false);
            if (busy) { stopping=true; host.cancel(); }
            else if (session) run(true);
        }
        refreshPlayer();
    });
    connect(follow,&QCheckBox::toggled,this,[this]{refreshPlayer();});
    connect(tabs,&QTabWidget::currentChanged,this,[this]{
        if (!syncing) refreshPlayer();
    });
    connect(&delay,&QTimer::timeout,this,[this]{
        if (follow->isChecked() && tabs->currentIndex()==2 && !busy && !timer.isActive()) run();
    });
}

void TimelineDialog::report(const QString &text)
{
    notice->setText(text);
    notice->setToolTip(text.toHtmlEscaped());
}

Array TimelineDialog::steps() const
{
    Array actions;
    for (int i=1;i<=position;++i)
        for (const auto &item : history.at(i).ops) actions.append(item);
    return actions;
}

void TimelineDialog::rebuild(const QString &preferred,int component,double f,bool reset)
{
    syncing=true;
    layerId=layers->currentData().toLongLong();
    locked=layout.at(layerId).locked;
    view->setLocked(locked);
    const auto oldPath=available->currentData().toString();
    available->clear();
    targets=draft().targets(layerId);
    QList<TimelineRow> rows;
    QStringList unsupported;
    int focus=0,tracks=0;
    for (const auto &item : std::as_const(targets)) {
        const auto entry=item.toObject();
        const auto path=entry.value("path").toString();
        if (!entry.value("animated").toBool()) {
            available->addItem(fieldTitle(path),path);
            available->setItemData(available->count()-1,path.toHtmlEscaped(),Qt::ToolTipRole);
            continue;
        }
        ++tracks;
        const auto info=draft().describe({layerId,path});
        if (!info.value("editable").toBool()) { unsupported.append(path); continue; }
        const auto anim=info.value("animation").toObject(),o=tl::option(anim);
        const int count=info.value("channels").toInt();
        if (path==preferred) focus=rows.size()+qBound(0,component,count-1);
        for (int i=0;i<count;++i) {
            TimelineRow line{path,{},i,o.value("length").toInt(),o.contains("parent"),
                             anim.value("relative").toBool(),o.value("wraploop").toBool(),tl::effectiveKeys(anim,i)};
            line.title=caption(line,count);
            rows.append(line);
        }
    }
    auto title=QString("%1   %2").arg(layerId).arg(layout.at(layerId).object.value("name").toString().left(120));
    if (tracks) title+=QString("    (%1)").arg(tracks);
    if (locked) title+="    已锁定";
    layers->setItemText(layers->currentIndex(),title);
    if (int i=available->findData(oldPath);i>=0) available->setCurrentIndex(i);
    else if (reset && available->findData("/origin")>=0) available->setCurrentIndex(available->findData("/origin"));
    add->setEnabled(!locked && available->count());
    available->setEnabled(add->isEnabled());
    if (!available->count()) available->setPlaceholderText("没有可添加的属性");
    view->display(layerId,rows,focus,f,reset);
    view->setProperty("channels",rows.size());
    syncing=false;
    updateControls(true);
    if (!unsupported.isEmpty()) report("已保留暂不支持的动画    "+unsupported.join("、"));
    else if (locked) report("图层已锁定，仅可查看");
    else if (!rows.isEmpty()) report("拖动移键    Ctrl 多选    Ctrl+滚轮缩放    右键平移");
    else report("添加轨道后会在第 0 帧写入属性的存档值");
}

void TimelineDialog::updateControls(bool reset)
{
    if (syncing) return;
    syncing=true;
    const bool has=view->currentRow()>=0;
    const QString path=has ? view->current().path : QString();
    const int component=has ? view->current().axis : 0;
    const bool trackChanged=field!=path || reset;
    field=path;
    axis=component;
    if (trackChanged) desc=has ? draft().describe({layerId,field}) : Obj();
    const auto anim=desc.value("animation").toObject(),o=tl::option(anim);
    const double f=view->time();
    const auto k=view->currentKey();
    const bool virtualKey=k.value("virtual").toBool();
    const auto framerate=o.value("fps").toInt(30);
    const int duration=o.value("length").toInt();
    const bool keyHere=has && !k.isEmpty() && !virtualKey;
    const bool writable=has && !locked && !timer.isActive();
    const bool canKey=writable && !virtualKey && int(f)==f && f<=duration;
    for (auto *b : {next,previous,play}) b->setEnabled(has);
    frame->setEnabled(has);
    frame->setMaximum(qMax(double(duration),f));
    frame->setValue(f);
    timeLabel->setText(has ? QString("%1 秒").arg(f/framerate,0,'f',3) : QString());
    timeLabel->setToolTip(QString("%1 帧    %2 fps").arg(duration).arg(framerate));
    undo->setEnabled(position>0);
    redo->setEnabled(position+1<history.size());
    apply->setEnabled(!busy && !draft().changes().isEmpty());
    drop->setEnabled(writable && !o.contains("children") && !o.contains("parent"));
    drop->setToolTip(o.contains("children") || o.contains("parent") ? "请先在轨道选项中解除跟随" : "移除当前属性的全部动画键");
    const int count=view->selection().size();
    selection->setText(has ? QString("已选 %1 个键    %2 帧    %3 fps").arg(count).arg(duration).arg(framerate) : QString());
    erase->setEnabled(writable && count);
    copy->setEnabled(has && count);
    paste->setEnabled(writable && view->hasClipboard());
    tabs->setTabEnabled(0,has);
    tabs->setTabEnabled(1,has);
    if (tabs->widget(0)) tabs->widget(0)->setEnabled(has);
    if (tabs->widget(1)) tabs->widget(1)->setEnabled(has);
    if (trackChanged) {
        name->setText(o.value("name").toString());
        fps->setValue(framerate);
        length->setValue(qMax(1,duration));
        mode->setCurrentIndex(qMax(0,mode->findData(o.value("mode").toString())));
        wrap->setChecked(o.value("wraploop").toBool());
        relative->setChecked(anim.value("relative").toBool());
        paused->setChecked(o.value("startpaused").toBool());
        rescale->setChecked(false);
        parentTrack->clear();
        parentTrack->addItem("独立",QString());
        const auto parent=o.value("parent").toObject().value("key").toString();
        const bool linkable=has && field.count('/')==1 && !o.contains("children");
        for (const auto &item : std::as_const(targets)) {
            const auto ref=item.toObject();
            const auto other=ref.value("path").toString();
            if (!linkable || !ref.value("animated").toBool() || other.count('/')!=1 ||
                other==field || ref.value("options").toObject().contains("parent")) continue;
            parentTrack->addItem(fieldTitle(other),other);
        }
        if (!parent.isEmpty()) parentTrack->setCurrentIndex(parentTrack->findData("/"+scene::json::escape(parent)));
        if (o.contains("children")) parentTrack->setItemText(0,QString("主轨道 · %1 条跟随").arg(o.value("children").toArray().size()));
        parentTrack->setEnabled(linkable && !locked);
        wrap->setEnabled(!locked && mode->currentData()=="loop");
    }
    for (auto *input : QList<QWidget *>{name,fps,length,mode,relative,paused,rescale,setOptions}) input->setEnabled(writable);
    const auto saved=k.value("value").toDouble(view->value());
    number->setValue(saved);
    keyInfo->setText(has ? view->current().title+QString("    第 %1 帧").arg(f) : "未选择轨道");
    keyInfo->setToolTip(field.toHtmlEscaped());
    units->setText(anim.value("relative").toBool() ? "偏移量" : "数值");
    const auto kind=tl::interpolation(k);
    curve->setCurrentIndex(qMax(0,curve->findData(kind)));
    for (auto *input : QList<QWidget *>{number,curve,incoming,outgoing,lockAngle}) input->setEnabled(writable);
    lockAngle->setChecked(k.value("lockangle").toBool(true));
    lockLength->setChecked(k.value("locklength").toBool(true));
    const auto back=k.value("back").toObject(),front=k.value("front").toObject();
    incoming->setChecked(back.value("enabled").toBool());
    outgoing->setChecked(front.value("enabled").toBool());
    backX->setValue(back.value("x").toDouble(-1));
    backY->setValue(back.value("y").toDouble());
    frontX->setValue(front.value("x").toDouble(1));
    frontY->setValue(front.value("y").toDouble());
    write->setText(keyHere ? "更新关键帧" : "添加关键帧");
    write->setEnabled(canKey);
    replace->setEnabled(writable && count);
    QStringList controls;
    if (desc.value("script").toBool()) controls.append("脚本");
    if (desc.value("bound").toBool()) controls.append("用户属性");
    if (has && view->current().linked) controls.append("组合动画");
    binding->setText(controls.isEmpty() ? QString() : "还有"+controls.join("、")+"。曲线仅表示存档值。");
    binding->setVisible(!binding->text().isEmpty());
    QString help;
    if (virtualKey) help="空心菱形为自动回环终点，请调整首键。";
    else if (f>duration) help="游标超出当前轨道时长。";
    else if (f!=int(f)) help="可以定位到子帧。写入关键帧时请选择整数帧。";
    else if (has) {
        const auto base=desc.value("base").toArray().at(axis).toDouble();
        const auto result=anim.value("relative").toBool() ? saved+base : saved;
        help=QString("基础值  %1    曲线结果  %2").arg(base,0,'g',7).arg(result,0,'g',7);
        if (field=="/angles") help+="    弧度";
    }
    valueHint->setText(help);
    syncing=false;
    showTangents();
    refreshPlayer();
}

void TimelineDialog::jump(int at)
{
    endPlayback();
    view->previous(at);
}

void TimelineDialog::showTangents()
{
    const bool custom=curve->currentData()=="custom";
    tangents->setVisible(custom);
    backX->setEnabled(!locked && incoming->isChecked());
    backY->setEnabled(backX->isEnabled());
    frontX->setEnabled(!locked && outgoing->isChecked());
    frontY->setEnabled(frontX->isEnabled());
    lockLength->setEnabled(!locked && lockAngle->isChecked());
}

Obj TimelineDialog::command(const QString &op,const QString &path) const
{
    return {{"op",op},{"id",layerId},{"path",path.isEmpty() ? field : path}};
}

bool TimelineDialog::execute(const Array &batch,QString preferred,std::optional<double> after,
                             QSet<TimelineView::Key> keys)
{
    if (closeWhenReady>=0 || batch.isEmpty() || locked) return false;
    endPlayback();
    try {
        if (steps().size()+batch.size()>tl::MaxSteps)
            throw Error("请先应用此批次，再继续编辑");
        auto nextDraft=draft();
        nextDraft.apply(batch);
        if (nextDraft.changes()==draft().changes()) {
            report("当前设置没有变化");
            return true;
        }
        if (preferred.isEmpty()) preferred=field;
        auto &prior=history[position];
        prior.layer=layerId;
        prior.path=field;
        prior.axis=axis;
        prior.time=view->time();
        prior.selection=view->selection();
        while (history.size()>position+1) history.removeLast();
        const auto time=after.value_or(view->time());
        history.append(Entry{std::move(nextDraft),batch,layerId,preferred,preferred==field ? axis : 0,time,{}});
        ++position;
        rebuild(preferred,history.at(position).axis,time);
        if (after) view->restoreSelection(keys);
        history[position].selection=view->selection();
        return true;
    } catch (const Error &e) {
        report(QString::fromUtf8(e.what()));
        return false;
    }
}

void TimelineDialog::setHistory(int to)
{
    if (to<0 || to>=history.size() || closeWhenReady>=0) return;
    endPlayback();
    position=to;
    const auto &entry=history.at(to);
    syncing=true;
    layers->setCurrentIndex(layers->findData(entry.layer));
    syncing=false;
    rebuild(entry.path,entry.axis,entry.time);
    view->restoreSelection(entry.selection);
}

Obj TimelineDialog::interpolation() const
{
    const auto kind=curve->currentData().toString();
    Obj s{{"interpolation",kind},{"lockangle",lockAngle->isChecked()},{"locklength",lockLength->isChecked()}};
    if (kind=="custom") {
        s.insert("back",Obj{{"x",backX->value()},{"y",backY->value()},{"enabled",incoming->isChecked()}});
        s.insert("front",Obj{{"x",frontX->value()},{"y",frontY->value()},{"enabled",outgoing->isChecked()}});
    }
    return s;
}

void TimelineDialog::insert()
{
    if (field.isEmpty()) return;
    auto step=command("key");
    step.insert("channel",axis);
    step.insert("frame",view->time());
    step.insert("value",number->value());
    const auto key=view->currentKey(),settings=interpolation();
    const bool kindChanged=key.isEmpty() || settings.value("interpolation")!=tl::interpolation(key);
    // Preserve imported automatic tangents and full precision when only a
    // value changes. In particular, smooth does not mean flat at all keys.
    if (!key.isEmpty() && key.value("value").isDouble() &&
        QString::number(key.value("value").toDouble(),'f',number->decimals()).toDouble()==number->value())
        step.remove("value");
    for (auto it=settings.constBegin();it!=settings.constEnd();++it) {
        if (!kindChanged && it.key()=="interpolation") continue;
        if (!kindChanged && it.value().isObject()) {
            const auto old=key.value(it.key()).toObject(),v=it.value().toObject();
            if (v.value("enabled").toBool()==old.value("enabled").toBool() &&
                qAbs(v.value("x").toDouble()-old.value("x").toDouble())<.0000051 &&
                qAbs(v.value("y").toDouble()-old.value("y").toDouble())<.0000051) continue;
        }
        if (!kindChanged && it.value().isBool() && key.value(it.key()).toBool(true)==it.value().toBool()) continue;
        step.insert(it.key(),it.value());
    }
    if (execute({step})) view->setFocus();
}

void TimelineDialog::interpolateSelection()
{
    Array edits;
    for (const auto &[r,f] : view->selection()) {
        const auto &row=view->row(r);
        auto op=interpolation();
        op.insert("op","key");
        op.insert("id",layerId);
        op.insert("path",row.path);
        op.insert("channel",row.axis);
        op.insert("frame",f);
        edits.append(op);
    }
    if (execute(edits)) view->setFocus();
}

void TimelineDialog::options()
{
    const auto anim=desc.value("animation").toObject(),o=tl::option(anim);
    auto settings=command("options");
    if (o.value("name").toString()!=name->text()) settings.insert("name",name->text());
    if (o.value("mode")!=mode->currentData().toString()) settings.insert("mode",mode->currentData().toString());
    if (o.value("fps").toInt()!=fps->value()) settings.insert("fps",fps->value());
    if (o.value("length").toInt()!=length->value()) {
        settings.insert("length",length->value());
        if (rescale->isChecked()) settings.insert("scaleKeys",true);
    }
    if (o.value("startpaused").toBool()!=paused->isChecked()) settings.insert("startpaused",paused->isChecked());
    if (o.value("wraploop").toBool()!=wrap->isChecked()) settings.insert("wraploop",wrap->isChecked());
    if (anim.value("relative").toBool()!=relative->isChecked()) settings.insert("relative",relative->isChecked());
    const auto old=o.value("parent").toObject().value("key").toString();
    const auto previous=old.isEmpty() ? QString() : "/"+scene::json::escape(old);
    const auto desired=parentTrack->currentData().toString();
    Array actions;
    if (parentTrack->currentIndex()<0) {report("此轨道使用未知的组合格式，已保留原设置"); return;}
    if (previous!=desired && !previous.isEmpty()) actions.append(command("unlink"));
    if (settings.size()>3) actions.append(settings);
    if (previous!=desired && !desired.isEmpty()) {
        auto link=command("link");
        link.insert("parent",desired);
        actions.append(link);
    }
    if (execute(actions)) report("已更新轨道设置，点击应用写入当前场景");
}

void TimelineDialog::endPlayback()
{
    if (!timer.isActive()) return;
    timer.stop();
    play->setText("播放曲线");
    view->setEnabled(true);
    updateControls(false);
}

void TimelineDialog::playCurve()
{
    if (timer.isActive()) return endPlayback();
    if (field.isEmpty() || busy) return;
    const auto o=tl::option(desc.value("animation").toObject());
    const auto fps=o.value("fps").toInt(),length=o.value("length").toInt();
    const auto mode=o.value("mode").toString();
    initialTime=view->time()>=length ? 0. : view->time();
    play->setText("暂停曲线");
    view->setEnabled(false);
    timer.disconnect(this);
    connect(&timer,&QTimer::timeout,this,[this,fps,length,mode] {
        double f=initialTime+clock.elapsed()*.001*fps;
        if (f>=length) {
            if (mode=="single") {view->seek(length); endPlayback(); return;}
            f=mode=="mirror" ? length-qAbs(length-std::fmod(f,2.*length)) : std::fmod(f,length);
        }
        view->seek(qRound(f*1000.)*.001);
    });
    clock.restart();
    timer.start(qMax(16,1000/fps));
    updateControls(false);
    report("正在播放曲线游标    实际画面使用原生定位或 F5");
}

Obj TimelineDialog::playback() const
{
    if (!trust->isChecked() || field.isEmpty() || !host.request || !host.unavailable.isEmpty() ||
        view->time()>view->current().length || timer.isActive()) return {};
    Obj args{{"id",layerId},{"path",field},{"frame",view->time()},{"trusted",true},{"keepOpen",true},
             {"stabilize",stabilize->isChecked()}};
    auto changes=steps();
    if (!changes.isEmpty()) args.insert("steps",changes);
    return args;
}

void TimelineDialog::refreshPlayer()
{
    delay.stop();
    const bool can=trust->isChecked() && host.unavailable.isEmpty() && host.request;
    const auto request=playback();
    follow->setEnabled(can);
    stabilize->setEnabled(can && !busy);
    seek->setEnabled(!busy && !request.isEmpty());
    stop->setEnabled(!stopping && (busy || session));
    openFrame->setEnabled(!shown.pixels.isNull() && !busy && request==shownRequest);
    if (busy) {
        if (request!=shownRequest) picture->setText("等待取帧");
        return;
    }
    if (request!=shownRequest || !can || request.isEmpty()) {
        picture->setText("等待取帧");
        if (!host.unavailable.isEmpty()) nativeInfo->setText(host.unavailable);
        else if (field.isEmpty()) nativeInfo->setText("请先添加或选中动画轨道");
        else if (!can) nativeInfo->setText("确认工程来源可信后可取帧");
        else if (timer.isActive()) nativeInfo->setText("请先暂停曲线播放");
        else if (request.isEmpty()) nativeInfo->setText("请选择当前轨道时长范围内的帧");
        else nativeInfo->setText("当前画面未采集");
        if (can && !request.isEmpty() && tabs->currentIndex()==2 && follow->isChecked()) delay.start();
    } else if (!shown.pixels.isNull()) {
        const auto ratio=devicePixelRatioF();
        const auto target=QSize(qMax(140,picture->width()-6),picture->minimumHeight()-6)*ratio;
        auto pix=QPixmap::fromImage(shown.pixels.scaled(target,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        pix.setDevicePixelRatio(ratio);
        picture->setPixmap(pix);
        const auto info=shown.meta.value("timeline").toObject();
        const auto sent=info.value("commandFrame").toDouble();
        nativeInfo->setText(QString("原生定位  %1 帧    %2 ms\n%3").arg(sent,0,'f',4)
            .arg(shown.meta.value("elapsedMs").toInteger())
            .arg(shown.meta.value("reusedWindow").toBool() ? "已复用预览窗口" : "已载入临时副本"));
    }
}

void TimelineDialog::run(bool close)
{
    if (busy || !host.request || !host.unavailable.isEmpty()) return;
    const auto request=close ? Obj{} : playback();
    if (!close && request.isEmpty()) return;
    delay.stop();
    busy=true;
    stopping=close;
    refreshPlayer();
    apply->setEnabled(false);
    stop->setEnabled(!close);
    nativeInfo->setText(close ? "正在关闭临时预览…" : "正在等待播放器确认…");
    QPointer<TimelineDialog> weak(this);
    host.request(request,[this,weak,request,close](const Preview &preview,const QString &error) {
        if (!weak) return;
        busy=false;
        // Cancellation may arrive after the worker has already captured a frame.
        const bool stopAfterRequest=stopping && !close;
        stopping=false;
        session=close ? !error.isEmpty() : error.isEmpty();
        if (closeWhenReady>=0) {
            auto result=closeWhenReady;
            closeWhenReady=-1;
            if (close && !error.isEmpty()) {
                report("关闭失败，请重试    "+error);
                refreshPlayer();
                return;
            }
            if (session) return finish(result);
            return done(result);
        }
        if (stopAfterRequest && session) return run(true);
        if (!error.isEmpty() || close) {
            follow->setChecked(false);
            shownRequest={};
            shown={};
            picture->setText("等待取帧");
        } else {
            shown=preview;
            shownRequest=request;
        }
        refreshPlayer();
        if (!error.isEmpty()) nativeInfo->setText(error);
        else if (close) nativeInfo->setText("临时预览已关闭");
        apply->setEnabled(!draft().changes().isEmpty());
    });
}

void TimelineDialog::finish(int response)
{
    endPlayback();
    delay.stop();
    if (busy) {
        closeWhenReady=response;
        if (host.cancel) host.cancel();
        return;
    }
    if (session) {
        closeWhenReady=response;
        run(true);
        return;
    }
    done(response);
}

void TimelineDialog::reject()
{
    if (closeWhenReady>=0) return;
    if (!draft().changes().isEmpty() &&
        QMessageBox::question(this,"放弃动画修改","本次时间轴修改未应用。确定放弃？",
                              QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard) return;
    finish(Rejected);
}
} // namespace

std::optional<QJsonArray> editTimeline(QWidget *parent,const Obj &scene,const Layout &layout,
                                      scene::ObjectId selected,const Theme &theme,const TimelineHost &host)
{
    if (layout.layers.isEmpty()) throw Error("场景中还没有图层");
    TimelineDialog dialog(parent,scene,layout,selected,theme,host);
    if (dialog.exec()==QDialog::Accepted) return dialog.steps();
    return {};
}
} // namespace wpe::gui
