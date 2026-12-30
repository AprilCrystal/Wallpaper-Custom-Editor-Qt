// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "videopane.h"
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVBoxLayout>

namespace wpe::gui {
using project::Range;
namespace {
QString clockText(int ms)
{
    return QString("%1:%2:%3.%4").arg(ms/3600000,2,10,QChar('0')).arg(ms/60000%60,2,10,QChar('0'))
           .arg(ms/1000%60,2,10,QChar('0')).arg(ms%1000,3,10,QChar('0'));
}

// QTimeEdit wraps after midnight. Keep an absolute source offset instead.
class TimeCode final : public QSpinBox {
public:
    TimeCode(const QString &name,const QString &label)
    {
        setObjectName(name);
        setAccessibleName(label);
        setToolTip(label+"    时:分:秒.毫秒，也可以直接输入毫秒");
        setKeyboardTracking(false);
        setAlignment(Qt::AlignCenter);
        setRange(0,2147483647);
        setMinimumWidth(fontMetrics().horizontalAdvance("000:00:00.000")+35);
        setAccelerated(true);
    }
    QString textFromValue(int ms) const override { return clockText(ms); }
    int valueFromText(const QString &s) const override
    {
        static const QRegularExpression pattern(R"(^(\d{1,3}):([0-5]?\d):([0-5]?\d)(?:\.(\d{1,3}))?$)");
        const auto m=pattern.match(s.trimmed());
        if (m.hasMatch()) {
            const qint64 t=m.captured(1).toLongLong()*3600000+m.captured(2).toInt()*60000+
                            m.captured(3).toInt()*1000+m.captured(4).leftJustified(3,'0').toInt();
            return t>2147483647 ? -1 : int(t);
        }
        bool ok=false;
        int result=s.toInt(&ok);
        return ok ? result : -1;
    }
    QValidator::State validate(QString &input,int &) const override
    {
        const int v=valueFromText(input);
        if (v>=minimum() && v<=maximum()) return QValidator::Acceptable;
        static const QRegularExpression partial("^[0-9:.]{0,13}$");
        return partial.match(input).hasMatch() ? QValidator::Intermediate : QValidator::Invalid;
    }
};

class Ruler final : public QSlider {
public:
    Ruler(): QSlider(Qt::Horizontal)
    {
        setObjectName("movieTrack");
        setAccessibleName("视频播放位置");
        setMinimumHeight(32);
    }
    void selection(Range s)
    {
        range=s;
        update();
    }
    void paintEvent(QPaintEvent *event) override
    {
        QSlider::paintEvent(event);
        if (maximum()<=minimum()) return;
        QPainter p(this);
        // Keep the range distinguishable from both the position and the
        // background, including high-DPI Windows with a custom Qt stylesheet.
        const QColor accent("#5082a8");
        p.setPen(QColor("#7a838c"));
        const auto limits=bounds();
        for (int i=0;i<=20;++i) {
            const int x=limits.x()+qRound(limits.width()*i/20.);
            p.drawLine(x,0,x,i%5==0 ? 5 : 2);
        }
        auto at=[&](int t) {
            return limits.x()+qRound(limits.width()*(double(t)/(maximum()+1.)));
        };
        const int left=at(range.inMs),right=at(range.outMs);
        p.fillRect(left,height()-5,qMax(1,right-left),4,accent);
        p.setPen(accent);
        for (int x : {left,right}) p.drawLine(x,height()-9,x,height()-1);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button()!=Qt::LeftButton) return QSlider::mousePressEvent(e);
        setFocus(Qt::MouseFocusReason);
        setSliderDown(true);
        jump(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (isSliderDown()) jump(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button()!=Qt::LeftButton) return QSlider::mouseReleaseEvent(e);
        jump(e);
        setSliderDown(false);
    }
private:
    QRect bounds() const
    {
        QStyleOptionSlider opt;
        initStyleOption(&opt);
        const int w=style()->subControlRect(QStyle::CC_Slider,&opt,QStyle::SC_SliderHandle,this).width();
        return QRect(w/2,0,qMax(1,width()-w),height());
    }
    void jump(QMouseEvent *e)
    {
        const auto r=bounds();
        setValue(QStyle::sliderValueFromPosition(minimum(),maximum(),qRound(e->position().x())-r.left(),r.width()));
        e->accept();
    }
    Range range;
};
} // namespace

MovieScreen::MovieScreen()
{
    setMinimumSize(240,126);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    setAccessibleName("画面");
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void MovieScreen::showFrame(QImage pixels,const QString &notice)
{
    image=std::move(pixels);
    text=notice;
    setAccessibleDescription(notice);
    setProperty("hasFrame",!image.isNull());
    update();
}

void MovieScreen::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(),QColor(22,23,24));
    if (!image.isNull()) {
        QRect target(QPoint(),image.size().scaled(size(),Qt::KeepAspectRatio));
        target.moveCenter(rect().center());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(target,image);
    }
    if (!text.isEmpty()) {
        p.setPen(QColor(230,230,230));
        p.drawText(rect().adjusted(12,12,-12,-12),Qt::AlignCenter|Qt::TextWordWrap,text);
    }
}

VideoPane::VideoPane()
{
    setObjectName("videoPane");
    auto *body=new QVBoxLayout(this);
    body->setContentsMargins(0,0,0,0);
    body->setSpacing(6);
    auto *bar=new QHBoxLayout;
    view=new QComboBox;
    view->setObjectName("movieView");
    view->setAccessibleName("取帧来源");
    view->addItems({"原片","剪辑结果"});
    details=new QLabel;
    cursor=new TimeCode("moviePosition","当前位置");
    length=new QLabel;
    bar->addWidget(view);
    bar->addWidget(details,1);
    bar->addWidget(cursor);
    bar->addWidget(length);
    body->addLayout(bar);
    display=new MovieScreen;
    display->setObjectName("movieFrame");
    display->showFrame({},"正在读取影片…");
    body->addWidget(display,1);
    track=new Ruler;
    body->addWidget(track);
    controls=new QWidget;
    auto *grid=new QGridLayout(controls);
    grid->setContentsMargins(0,0,0,0);
    grid->setHorizontalSpacing(7);
    grid->setVerticalSpacing(7);
    auto button=[](const QString &text,const QString &name) {
        auto *b=new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        return b;
    };
    markIn=button("设入点","movieMarkIn");
    markOut=button("设出点","movieMarkOut");
    markIn->setToolTip("把当前位置设为入点    I");
    markOut->setToolTip("把当前位置设为出点，出点本身不保留    O");
    in=new TimeCode("movieIn","原片入点");
    out=new TimeCode("movieOut","原片出点（不含）");
    sound=new QComboBox;
    sound->setObjectName("movieAudio");
    sound->setAccessibleName("保留的音轨");
    sound->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    interval=new QLabel;
    interval->setObjectName("movieDuration");
    interval->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    interval->setToolTip("入点至出点的选区时长");
    grid->addWidget(markIn,0,0);
    grid->addWidget(in,0,1);
    grid->addWidget(markOut,0,2);
    grid->addWidget(out,0,3);
    grid->addWidget(interval,0,4);
    grid->setColumnStretch(4,1);
    auto *actions=new QHBoxLayout;
    actions->addWidget(new QLabel("音轨"));
    actions->addWidget(sound);
    actions->addStretch();
    full=button("选取全片","movieFull");
    revert=button("还原选区","movieRevert");
    execute=button("应用剪辑","movieTrim");
    execute->setToolTip("裁切时间段时重新编码 H.264，也可以保留所有轨道并选取全片以恢复原始文件");
    for (auto b : {full,revert,execute}) actions->addWidget(b);
    grid->addLayout(actions,1,0,1,5);
    body->addWidget(controls);
    debounce=new QTimer(this);
    debounce->setSingleShot(true);
    debounce->setInterval(110);
    connect(debounce,&QTimer::timeout,this,&VideoPane::refresh);
    connect(view,&QComboBox::currentIndexChanged,this,&VideoPane::selectView);
    connect(cursor,&QSpinBox::valueChanged,this,&VideoPane::seek);
    connect(track,&QSlider::valueChanged,this,&VideoPane::seek);
    connect(track,&QSlider::sliderReleased,this,&VideoPane::refresh);
    connect(in,&QSpinBox::valueChanged,this,&VideoPane::rangeChanged);
    connect(out,&QSpinBox::valueChanged,this,&VideoPane::rangeChanged);
    connect(sound,&QComboBox::currentIndexChanged,this,&VideoPane::rangeChanged);
    connect(revert,&QPushButton::clicked,this,&VideoPane::reset);
    connect(execute,&QPushButton::clicked,this,[this]{ if (apply) apply(selected()); });
    connect(markIn,&QPushButton::clicked,this,[this]{in->setValue(position());});
    connect(markOut,&QPushButton::clicked,this,[this]{out->setValue(position());});
    for (auto *target : findChildren<QWidget *>()) target->installEventFilter(this);
    connect(full,&QPushButton::clicked,this,[this] {
        in->setValue(0);
        out->setValue(out->maximum());
        sound->setCurrentIndex(0);
    });
}

bool VideoPane::eventFilter(QObject *watched,QEvent *event)
{
    if (event->type()==QEvent::KeyPress && controls->isEnabled()) {
        auto *key=static_cast<QKeyEvent *>(event);
        if (!key->modifiers() && (key->key()==Qt::Key_I || key->key()==Qt::Key_O)) {
            cursor->interpretText();
            (key->key()==Qt::Key_I ? markIn : markOut)->click();
            return true;
        }
    }
    return QWidget::eventFilter(watched,event);
}

int VideoPane::position() const { return cursor->value(); }
bool VideoPane::showingSource() const { return view->currentIndex()==0; }
void VideoPane::setSource(bool source) { view->setCurrentIndex(source ? 0 : 1); }
Range VideoPane::selected() const { return {in->value(),out->value(),sound->currentData().toInt()}; }
bool VideoPane::pending() const { return !src.isEmpty() && !(committed==selected()); }

void VideoPane::seek(int ms)
{
    if (blocked) return;
    const QSignalBlocker a(cursor),b(track);
    track->setValue(ms);
    cursor->setValue(ms);
    debounce->start();
}

void VideoPane::selectView()
{
    if (src.isEmpty() || blocked) return;
    const auto &movie=showingSource() ? src : result;
    const int duration=movie.value("durationMs").toInt();
    const int limit=qMax(0,duration-1);
    const auto count=movie.value("samples").toInteger();
    const int step=count>0 ? qMax(1,qRound(double(duration)/count)) : 1;
    {
        const QSignalBlocker a(cursor),b(track);
        cursor->setRange(0,limit);
        cursor->setSingleStep(step);
        track->setRange(0,limit);
        track->setSingleStep(step);
        track->setPageStep(qMax(step,limit/10));
        cursor->setValue(0);
        track->setValue(0);
    }
    details->setText(QString("%1 × %2").arg(movie.value("width").toInt()).arg(movie.value("height").toInt()));
    details->setToolTip(QString("%1 帧    %2 条音轨").arg(count).arg(movie.value("audioTracks").toInt()));
    length->setText(duration>0 ? "/  "+clockText(duration) : "/  未知时长");
    if (draftChanged) draftChanged();
    refresh();
}

void VideoPane::refresh()
{
    debounce->stop();
    if (!src.isEmpty() && request) request(position(),showingSource());
}

void VideoPane::showFrame(QImage frame,const QString &error)
{
    display->showFrame(std::move(frame),error);
}

void VideoPane::load(const QJsonObject &state)
{
    const auto range=state.value("range").toObject();
    const bool replaced=src!=state.value("source").toObject();
    const bool changed=result!=state.value("video").toObject();
    src=state.value("source").toObject();
    result=state.value("video").toObject();
    committed={range.value("inMs").toInt(),range.value("outMs").toInt(),range.value("audioTrack").toInt()};
    blocked=true;
    const int duration=src.value("durationMs").toInt();
    in->setRange(0,qMax(0,duration-1));
    out->setRange(0,duration);
    sound->clear();
    const int count=src.value("audioTracks").toInt();
    sound->addItem(count>0 ? QString("全部 (%1)").arg(count) : "无音轨",Range::All);
    if (count>0) sound->addItem("静音",Range::Silent);
    for (int i=0;i<count && i<8;++i) sound->addItem(QString("音轨 %1").arg(i+1),i);
    if (replaced || changed) setSource(replaced || result==src);
    reset();
    if (replaced || changed) selectView();
}

void VideoPane::reset()
{
    blocked=true;
    in->setValue(committed.inMs);
    out->setValue(committed.outMs);
    sound->setCurrentIndex(sound->findData(committed.audioTrack));
    blocked=false;
    rangeChanged();
}

void VideoPane::rangeChanged()
{
    if (blocked) return;
    if (draftChanged) draftChanged();
}

void VideoPane::updateAccess(bool edit,bool scrub)
{
    const bool source=showingSource();
    const bool valid=in->value()<out->value();
    const bool dirty=pending();
    const int fullMs=src.value("durationMs").toInt();
    const bool editing=edit && source && fullMs>0;
    controls->setEnabled(editing);
    sound->setEnabled(sound->count()>1);
    view->setEnabled(scrub && !dirty);
    track->setEnabled(scrub && track->maximum()>0);
    cursor->setEnabled(track->isEnabled());
    execute->setEnabled(dirty && valid);
    revert->setEnabled(dirty);
    full->setEnabled(!(selected()==Range{0,fullMs,Range::All}));
    const auto selectedTime=out->value()-in->value();
    interval->setText(!fullMs ? "时长未知" : !valid ? "出点应在入点后" : clockText(selectedTime));
    static_cast<Ruler *>(track)->selection(source ? selected() : Range{0,track->maximum()+1});
}
} // namespace wpe::gui
