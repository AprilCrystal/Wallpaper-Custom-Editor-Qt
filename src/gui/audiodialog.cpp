// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "audiodialog.h"
#include "effectpanel.h"
#include "scene/audio.h"
#include "scene/jsonedit.h"

#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <cmath>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;

QLabel *plain(const QString &text)
{
    auto *label=new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    return label;
}
QPushButton *action(const QString &name,const QString &text)
{
    auto *b=new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    return b;
}
QTreeWidget *list(const QString &name,const QStringList &labels)
{
    auto *view=new QTreeWidget;
    view->setObjectName(name);
    view->setRootIsDecorated(false);
    view->setUniformRowHeights(true);
    view->setAllColumnsShowFocus(true);
    view->setHeaderLabels(labels);
    view->header()->setStretchLastSection(false);
    view->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    view->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    view->setTextElideMode(Qt::ElideRight);
    return view;
}
QString property(const QString &path)
{
    if (path=="/alpha") return "不透明度";
    if (path=="/brightness") return "亮度";
    const auto parts=scene::json::splitPointer(path);
    if (parts.size()!=6) return path;
    return QString("%1   ·   效果 %2.%3").arg(effectParameterLabel(parts[5]))
           .arg(parts[1].toInt()+1).arg(parts[3].toInt()+1);
}
QString ownerName(const Obj &item)
{
    return QString("%1    %2").arg(item.value("id").toInteger()).arg(item.value("name").toString().left(120));
}

class SpectrumPlot final : public QWidget {
public:
    explicit SpectrumPlot(Theme palette) : theme(std::move(palette))
    {
        setObjectName("spectrumPlot");
        setMinimumSize(338,148);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setAccessibleName("Wallpaper Engine 频谱。拖动选择频段，也可以用起点和终点输入。");
    }
    int bands=32,first=0,last=3;
    QString channel="stereo";
    std::function<void(int,int)> rangeChanged;
    std::function<void(const QString &)> hover;
    void clear()
    {
        current={};
        peaks={};
        ceiling=1;
        anchor=-1;
        update();
        if (hover) hover({});
    }
    void push(const Obj &row)
    {
        current=row;
        for (const auto key : {"left","right","average","stereo"}) {
            const auto values=row.value(key).toArray();
            auto &high=peaks[key];
            if (high.size()!=bands) high=QList<double>(bands,0.);
            for (int i=0;i<bands;++i) high[i]=qMax(high[i],values.at(i).toDouble());
            for (const auto v : high) if (v>ceiling) ceiling=std::ceil(v*2)/2;
        }
        update();
        if (underMouse() && hoverIndex>=0) hint(hoverIndex);
    }
private:
    Theme theme;
    Obj current;
    QHash<QString,QList<double>> peaks;
    int anchor=-1,hoverIndex=-1;
    double ceiling=1;
    QRectF area() const {return QRectF(rect()).adjusted(44,16,-15,-30);}
    int index(double x) const
    {
        return qBound(0,int((x-area().left())*bands/area().width()),bands-1);
    }
    void hint(int i)
    {
        hoverIndex=i;
        if (!hover) return;
        if (i<0 || current.isEmpty()) {hover({});return;}
        const auto n=[&](const char *key) {return QString::number(current.value(key).toArray().at(i).toDouble(),'f',4);};
        hover(QString("频段 %1    左 %2    右 %3    均值 %4    引擎 %5").arg(i).arg(n("left"),n("right"),n("stereo"),n("average")));
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button()!=Qt::LeftButton || !area().contains(e->position())) return;
        anchor=index(e->position().x());
        if (rangeChanged) rangeChanged(anchor,anchor);
        hint(anchor);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        const int i=index(e->position().x());
        if (anchor>=0 && e->buttons().testFlag(Qt::LeftButton) && rangeChanged)
            rangeChanged(qMin(anchor,i),qMax(anchor,i));
        hint(area().contains(e->position()) ? i : -1);
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button()!=Qt::LeftButton || anchor<0) return;
        const int i=index(e->position().x());
        if (rangeChanged) rangeChanged(qMin(anchor,i),qMax(anchor,i));
        anchor=-1;
    }
    void leaveEvent(QEvent *) override {hint(-1);}
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),theme.control);
        const auto plot=area();
        const auto step=plot.width()/bands;
        QColor tint=theme.selection;
        tint.setAlpha(110);
        p.fillRect(QRectF(plot.left()+first*step,plot.top(),(last-first+1)*step,plot.height()),tint);
        const int ticks=plot.height()<130 ? 2 : 4;
        for (int i=0;i<=ticks;++i) {
            const auto y=plot.bottom()-i*plot.height()/ticks;
            p.setPen(theme.line);
            p.drawLine(QPointF(plot.left(),y),QPointF(plot.right(),y));
            p.setPen(theme.secondary);
            p.drawText(QRectF(0,y-10,36,20),Qt::AlignRight|Qt::AlignVCenter,QString::number(ceiling*i/ticks,'g',3));
        }
        const auto values=current.value(channel).toArray();
        const auto high=peaks.value(channel);
        for (int i=0;i<bands;++i) {
            const auto x=plot.left()+i*step;
            if ((i%(bands/8)==0 && (bands-1-i)*step>25) || i==bands-1) {
                p.setPen(theme.secondary);
                p.drawText(QRectF(x+step/2-15,plot.bottom()+3,30,22),Qt::AlignCenter,QString::number(i));
            }
            if (values.isEmpty()) continue;
            const auto height=plot.height()*values.at(i).toDouble()/ceiling;
            const qreal width=qMax(1.,step-2);
            if (height>0) p.fillRect(QRectF(x+1,plot.bottom()-height,width,height),theme.action);
            if (high.value(i)>0)
                p.fillRect(QRectF(x+1,plot.bottom()-plot.height()*high[i]/ceiling,width,1.2),theme.primary);
        }
        if (current.isEmpty()) {
            p.setPen(theme.secondary);
            const auto idle=QStringLiteral("尚未读取频谱");
            const auto rect=fontMetrics().boundingRect(idle).adjusted(-8,-4,8,4);
            p.fillRect(QRectF(plot.center()-QPointF(rect.width()/2.,rect.height()/2.),rect.size()),theme.control);
            p.drawText(plot,Qt::AlignCenter,idle);
        }
        p.setPen(theme.border);
        p.drawRect(rect().adjusted(0,0,-1,-1));
    }
};

class SoundDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool running=false,closing=false,stopping=false;
    std::function<void()> stop;
    void reject() override
    {
        if (!running) return QDialog::reject();
        closing=true;
        if (!stopping) stop();
    }
};
} // namespace

std::optional<QJsonObject> editAudio(QWidget *parent,const Obj &state,scene::ObjectId selected,
                                     const Theme &theme,const SpectrumHost &host)
{
    SoundDialog d(parent);
    d.setWindowTitle("音频响应");
    d.setObjectName("audioDialog");
    d.setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    d.setProperty("authoring",true);
    if (parent->window()->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        d.setAttribute(Qt::WA_DontShowOnScreen);
    d.resize(926,583);
    auto *layout=new QVBoxLayout(&d);
    layout->setContentsMargins(12,10,12,10);
    layout->setSpacing(8);
    auto *split=new QSplitter;
    split->setChildrenCollapsible(false);
    layout->addWidget(split,1);
    auto *left=new QWidget;
    auto *stack=new QVBoxLayout(left);
    stack->setContentsMargins(0,0,8,0);
    auto *filter=new QLineEdit;
    filter->setObjectName("audioFilter");
    filter->setClearButtonEnabled(true);
    filter->setPlaceholderText("搜索图层、属性或编号");
    stack->addWidget(filter);
    auto *targets=list("audioTargets",{"响应目标","状态"});
    auto *sources=list("audioSources",{"场景中的音频输入","状态"});
    stack->addWidget(targets,3);
    stack->addWidget(sources,2);
    auto *jump=action("locateAudio","定位到图层");
    auto *count=plain({});
    auto *locate=new QHBoxLayout;
    locate->addWidget(count,1);
    locate->addWidget(jump);
    stack->addLayout(locate);
    split->addWidget(left);
    auto *right=new QWidget;
    auto *form=new QVBoxLayout(right);
    form->setContentsMargins(8,0,0,0);
    form->setSpacing(8);
    auto *tool=new QHBoxLayout;
    auto *resolution=new QComboBox;
    resolution->setObjectName("audioResolution");
    for (int n : {16,32,64}) resolution->addItem(QString("%1 段").arg(n),n);
    resolution->setCurrentIndex(1);
    auto *channel=new QComboBox;
    channel->setObjectName("audioChannel");
    channel->addItem("左右均值","stereo");
    channel->addItem("引擎平均","average");
    channel->setToolTip("左右均值与原生音频条相同。引擎平均直接读取 AudioBuffers.average，低分辨率时可能不同。");
    channel->addItem("左声道","left");
    channel->addItem("右声道","right");
    auto *read=action("audioRead","读取频谱");
    read->setToolTip("读取播放器当前频谱，最多 100 组。不会录音或改变音量。");
    tool->addWidget(plain("原生频谱"));
    tool->addWidget(resolution);
    tool->addWidget(channel);
    tool->addStretch();
    tool->addWidget(read);
    form->addLayout(tool);
    auto *plot=new SpectrumPlot(theme);
    form->addWidget(plot,1);
    auto *measurement=plain({});
    measurement->setObjectName("audioMeasurement");
    measurement->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    form->addWidget(measurement);
    auto *grid=new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    auto *first=new QSpinBox;
    auto *last=new QSpinBox;
    first->setObjectName("audioFirst");
    last->setObjectName("audioLast");
    first->setRange(0,31);
    last->setRange(0,31);
    last->setValue(3);
    auto *method=new QComboBox;
    method->setObjectName("audioMethod");
    method->addItem("峰值","peak");
    method->addItem("均值","mean");
    auto decimal=[](const char *id) {
        auto *value=new QDoubleSpinBox;
        value->setObjectName(id);
        value->setRange(0,1);
        value->setDecimals(4);
        value->setSingleStep(.05);
        return value;
    };
    auto *low=decimal("audioLow"),*high=decimal("audioHigh"),*gain=decimal("audioGain");
    gain->setRange(0,100);
    gain->setValue(1);
    high->setValue(1);
    const QStringList names{"起始频段","结束频段","频段合并","增益","静音值","满幅值"};
    QList<QWidget *> widgets{first,last,method,gain,low,high};
    for (int i=0;i<widgets.size();++i) {
        auto *label=plain(names[i]);
        label->setBuddy(widgets[i]);
        widgets[i]->setAccessibleName(names[i]);
        widgets[i]->setMinimumWidth(90);
        grid->addWidget(label,i/2,(i%2)*2);
        grid->addWidget(widgets[i],i/2,(i%2)*2+1);
    }
    grid->setColumnStretch(1,1);
    grid->setColumnStretch(3,1);
    form->addLayout(grid);
    auto *detail=plain({});
    detail->setObjectName("audioDetail");
    detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    form->addWidget(detail);
    auto *hint=plain({});
    hint->setObjectName("audioHint");
    hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    form->addWidget(hint);
    split->addWidget(right);
    split->setStretchFactor(1,1);
    split->setSizes({338,554});

    auto *buttons=new QHBoxLayout;
    auto *message=plain({});
    message->setObjectName("audioStatus");
    message->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    buttons->addWidget(message,1);
    auto *detach=action("audioDetach","解除绑定");
    auto *save=action("audioApply","应用绑定");
    auto *cancel=action("audioCancel","关闭");
    save->setProperty("primary",true);
    buttons->addWidget(detach);
    buttons->addWidget(save);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const QMap<QString,QString> reasons{{"locked","已锁定"},{"animation","关键帧"},{"user","用户属性"},
        {"script","脚本"},{"inputs","脚本参数"},{"unsupported","只读"}};
    const QMap<QString,QString> category{{"effect","效果"},{"script","脚本"},{"particle","粒子"}};
    const QMap<QString,QString> states{{"off","已关闭"},{"declared","已声明"},{"configured","已配置"},
                                       {"external-requested","外部输入"},{"external-bound","外部纹理"}};
    QTreeWidgetItem *initial=nullptr;
    int rank=-1;
    const auto choices=state.value("targets").toArray();
    for (const auto &v : choices) {
        const auto item=v.toObject();
        const auto reason=item.value("reason").toString();
        const auto path=item.value("path").toString();
        const auto title=QString("%1    %2   ·   %3").arg(item.value("id").toInteger()).arg(property(path),item.value("name").toString().left(128));
        const auto info=reasons.value(reason,item.contains("response") ? "已绑定" : "可绑定");
        auto *entry=new QTreeWidgetItem(targets,{title,info});
        const auto tip=(title+"\n"+path).toHtmlEscaped();
        entry->setData(0,Qt::UserRole,item);
        entry->setToolTip(0,tip);
        entry->setToolTip(1,tip);
        const int priority=(selected==item.value("id").toInteger() ? 8 : 0)+(reason.isEmpty() ? 4 : 0)+
                           (item.contains("response") ? 2 : 0)+(path=="/alpha");
        if (priority>rank) {initial=entry;rank=priority;}
    }
    int configured=0;
    for (const auto &v : state.value("consumers").toArray()) {
        const auto item=v.toObject();
        const auto type=item.value("kind").toString();
        const auto status=item.value("state").toString();
        const auto text=QString("%1    %2").arg(item.value("id").toInteger()).arg(category.value(type));
        QString extra;
        if (type=="script") extra=property(item.value("path").toString());
        if (type=="effect") extra=effectParameterLabel(item.value("shader").toString().section('/',-1));
        if (type=="particle") extra=item.value("element").toString();
        const auto name=text+"   "+extra+"   ·   "+item.value("name").toString().left(128);
        const auto input=item.value("audioInput").toObject();
        const auto signal=input.isEmpty() || status=="off" ? states.value(status) : spectrumLabel(input);
        const auto mode=item.value("visible")==false ? QString("已隐藏") : signal;
        auto *entry=new QTreeWidgetItem(sources,{name,mode});
        entry->setData(0,Qt::UserRole,item);
        const auto path=input.value("entry").toString(input.value("texture").toString());
        const auto tip=(name+"\n"+signal+"    "+item.value("file").toString()+
            (path.isEmpty() ? QString() : "\n"+path)).toHtmlEscaped();
        entry->setToolTip(0,tip);
        entry->setToolTip(1,tip);
        if (status=="configured" || status=="external-bound") ++configured;
    }
    for (const auto &v : state.value("issues").toArray()) {
        const auto issue=v.toObject();
        auto *entry=new QTreeWidgetItem(sources,{QString("图层 %1   ·   依赖待检查").arg(issue.value("id").toInteger()),"未读取"});
        entry->setToolTip(0,issue.value("reason").toString().toHtmlEscaped());
        entry->setData(0,Qt::UserRole,issue);
    }
    count->setText(QString("共 %1 项    已配置 %2").arg(sources->topLevelItemCount()).arg(configured));
    count->setToolTip("已配置包含响应模式、外部纹理和编辑器绑定。脚本与着色器的实际行为以原生播放为准。");
    QObject::connect(filter,&QLineEdit::textChanged,&d,[=](const QString &text){
        for (auto *tree : {targets,sources}) {
            QTreeWidgetItem *firstMatch=nullptr;
            for (int i=0;i<tree->topLevelItemCount();++i) {
                auto *e=tree->topLevelItem(i);
                const bool show=e->text(0).contains(text,Qt::CaseInsensitive) || e->text(1).contains(text);
                e->setHidden(!show);
                if (show && !firstMatch) firstMatch=e;
            }
            if (!tree->currentItem() || tree->currentItem()->isHidden()) tree->setCurrentItem(firstMatch);
        }
    });

    std::optional<Obj> result;
    Obj target;
    int samples=0;
    QString info;
    auto setMessage=[&](const QString &text) {
        message->setText(text);
        message->setToolTip(text.toHtmlEscaped());
    };
    auto showHover=[&](const QString &v){
        measurement->setText(v.isEmpty() ? info : v);
    };
    plot->hover=showHover;
    auto activated=[&](bool running) {
        d.running=running;
        for (auto *w : QList<QWidget *>{left,resolution}) w->setEnabled(!running);
        read->setText(running ? "停止读取" : "读取频谱");
        read->setEnabled(host.unavailable.isEmpty() && !d.stopping);
        const auto reason=target.value("reason").toString();
        const bool allowed=!target.isEmpty() && reason.isEmpty();
        save->setEnabled(!running && allowed);
        detach->setEnabled(!running && allowed && target.contains("response"));
        low->setEnabled(allowed);
        high->setEnabled(allowed);
        gain->setEnabled(allowed);
        method->setEnabled(allowed);
        cancel->setText(running ? "停止并关闭" : "关闭");
    };
    auto syncRange=[&](int a,int b){
        const QSignalBlocker blockFirst(first),blockLast(last);
        first->setValue(a);
        last->setValue(b);
        plot->first=first->value();
        plot->last=last->value();
        plot->update();
    };
    plot->rangeChanged=syncRange;
    QObject::connect(first,&QSpinBox::valueChanged,&d,[&](int n){syncRange(n,qMax(n,last->value()));});
    QObject::connect(last,&QSpinBox::valueChanged,&d,[&](int n){syncRange(qMin(n,first->value()),n);});
    QObject::connect(channel,&QComboBox::currentIndexChanged,&d,[&] {
        plot->channel=channel->currentData().toString();
        plot->update();
    });
    const auto noData=[&]() {
        samples=0;
        info="在图中拖动选择频段，编号从 0 开始";
        plot->clear();
        setMessage(host.unavailable.isEmpty() ? "按需读取播放器的频谱，不录音" : host.unavailable);
    };
    QObject::connect(resolution,&QComboBox::currentIndexChanged,&d,[&]{
        const auto n=resolution->currentData().toInt();
        first->setMaximum(n-1);
        last->setMaximum(n-1);
        plot->bands=n;
        syncRange(first->value(),last->value());
        noData();
    });
    auto display=[&](){
        auto *e=targets->currentItem();
        target=e ? e->data(0,Qt::UserRole).toJsonObject() : Obj{};
        const auto config=target.value("response").toObject();
        const auto range=target.value("range").toArray();
        const auto min=range.at(0).toDouble(),max=range.at(1).toDouble(1);
        const auto why=reasons.value(target.value("reason").toString());
        for (auto *w : {low,high}) w->setRange(min,max);
        low->setValue(config.value("low").toDouble(min>0 ? min : 0));
        high->setValue(config.value("high").toDouble(target.value("fallback").toDouble(1)));
        gain->setValue(config.value("gain").toDouble(1));
        method->setCurrentIndex(config.value("aggregate")=="mean" ? 1 : 0);
        if (!config.isEmpty()) {
            resolution->setCurrentIndex(resolution->findData(config.value("bands").toInt()));
            channel->setCurrentIndex(channel->findData(config.value("channel").toString()));
            syncRange(config.value("first").toInt(),config.value("last").toInt());
        }
        const auto title=e ? property(target.value("path").toString())+"    ·    "+ownerName(target) : "未选择响应目标";
        detail->setText(title);
        detail->setToolTip(title.toHtmlEscaped());
        hint->setText(!e ? "可单独读取频谱，或选择一个数值属性。" :
                      !why.isEmpty() ? "只读    "+why+"。保留当前控制方式。" :
                      "应用后由原生 SceneScript 控制。F5 播放，Ctrl+Z 撤销。");
        activated(false);
    };
    QObject::connect(targets,&QTreeWidget::currentItemChanged,&d,display);
    auto jumpTo=[&]{
        if (d.running || !sources->currentItem()) return;
        result=Obj{{"locate",sources->currentItem()->data(0,Qt::UserRole).toJsonObject()}};
        d.accept();
    };
    QObject::connect(jump,&QPushButton::clicked,&d,jumpTo);
    QObject::connect(sources,&QTreeWidget::itemDoubleClicked,&d,jumpTo);
    QObject::connect(sources,&QTreeWidget::currentItemChanged,&d,[=]{jump->setEnabled(sources->currentItem()!=nullptr);});
    if (sources->topLevelItemCount()>0) sources->setCurrentItem(sources->topLevelItem(0));
    jump->setEnabled(sources->currentItem()!=nullptr);
    targets->setCurrentItem(initial);
    display();
    noData();

    const QPointer<SoundDialog> safe(&d);
    auto receive=[&,safe](const Obj &row) {
        if (!safe || !safe->running || safe->stopping) return;
        ++samples;
        info=QString("第 %1 组    原生时间 %2 秒    横线表示本轮峰值").arg(samples)
             .arg(row.value("seconds").toDouble(),0,'f',2);
        showHover({});
        plot->push(row);
        plot->setProperty("samples",samples);
    };
    auto completed=[&,safe](const Obj &reply){
        if (!safe) return;
        const bool stopped=d.stopping;
        d.stopping=false;
        activated(false);
        const auto error=reply.value("error").toString();
        if (stopped && (error.isEmpty() || error.contains("cancel",Qt::CaseInsensitive)))
            setMessage(QString("已停止    收到 %1 组").arg(samples));
        else if (!error.isEmpty()) setMessage("频谱读取失败    "+error);
        else if (!samples) setMessage("未收到可校验的原生频谱");
        else setMessage(QString("%1    已读取 %2 组原生频谱")
                        .arg(reply.value("complete").toBool() ? "完成" : "部分完成").arg(samples));
        if (d.closing) d.reject();
    };
    d.stop=[&] {
        if (!d.running || d.stopping) return;
        d.stopping=true;
        read->setEnabled(false);
        setMessage("正在关闭本次采样窗口…");
        host.cancel();
    };
    QObject::connect(read,&QPushButton::clicked,&d,[&]{
        if (d.running) {d.stop();return;}
        if (!host.unavailable.isEmpty() || !host.start) return;
        noData();
        plot->setProperty("samples",0);
        activated(true);
        setMessage("正在读取原生频谱，最多 100 组…");
        host.start({{"bands",plot->bands},{"samples",100},{"intervalMs",60},{"listen",true}},receive,completed);
    });
    auto apply=[&](bool remove) {
        if (d.running || target.isEmpty() || !target.value("reason").toString().isEmpty()) return;
        const Obj params{{"bands",plot->bands},{"channel",plot->channel},{"aggregate",method->currentData().toString()},
                         {"first",first->value()},{"last",last->value()},{"gain",gain->value()},
                         {"low",low->value()},{"high",high->value()}};
        result=Obj{{"id",target.value("id")},{"path",target.value("path")},{"expectedHash",target.value("sha256")},
                   {"response",remove ? QJsonValue(QJsonValue::Null) : QJsonValue(params)}};
        d.accept();
    };
    QObject::connect(save,&QPushButton::clicked,&d,[&]{apply(false);});
    QObject::connect(detach,&QPushButton::clicked,&d,[&]{apply(true);});
    QObject::connect(cancel,&QPushButton::clicked,&d,&QDialog::reject);
    if (d.exec()!=QDialog::Accepted) return std::nullopt;
    return result;
}
} // namespace wpe::gui
