// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "maskdialog.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QWheelEvent>
#include <QtMath>

namespace wpe::gui {
namespace {
class Board final : public QWidget {
public:
    Board(MaskDraft &model,const Theme &colors) : draft(model), theme(colors)
    {
        setObjectName("maskBoard");
        setAccessibleName("遮罩画布");
        setMinimumSize(320,260);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        rebuild();
    }
    MaskBrush pen;
    std::function<void()> changed;
    std::function<void(QString)> error;
    double scale() const
    {
        if (zoom>0) return zoom;
        return qMin((width()-24.)/draft.size().width(),(height()-24.)/draft.size().height());
    }
    void view(double next)
    {
        if (painting) return;
        zoom=next;
        pan={};
        update();
        changed();
    }
    void mode(int index)
    {
        maskOnly=index==1;
        rebuild();
    }
    void step(bool redo)
    {
        if (painting || !(redo?draft.canRedo():draft.canUndo())) return;
        draft.step(redo);
        rebuild();
        changed();
    }
    void rebuild()
    {
        buffer=QImage(draft.size(),QImage::Format_RGBA8888);
        refresh(draft.image().rect());
    }
    bool painting=false;
private:
    MaskDraft &draft;
    Theme theme;
    bool maskOnly=false, panning=false;
    QImage buffer;
    double zoom=0;
    QPointF pan, previous, cursorAt;

    QRectF picture() const
    {
        QRectF area(QPointF(),QSizeF(draft.size())*scale());
        area.moveCenter(QRectF(rect()).center()+pan);
        return area;
    }
    QPointF mapPixel(QPointF pos) const
    {
        auto p=(pos-picture().topLeft())/scale()-QPointF(.5,.5);
        return {qBound(0.,p.x(),draft.size().width()-1.),qBound(0.,p.y(),draft.size().height()-1.)};
    }
    void refresh(QRect area)
    {
        if (buffer.isNull() || area.isEmpty()) return;
        if (!maskOnly) {
            QPainter painter(&buffer);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.drawImage(area.topLeft(),draft.overlay(area));
        } else {
            for (int y=area.top();y<=area.bottom();++y) {
                const auto *src=draft.image().constScanLine(y);
                auto *out=buffer.scanLine(y);
                for (int x=4*area.left();x<=4*area.right();x+=4) {
                    out[x]=src[x];
                    out[x+1]=draft.flow()?src[x+1]:src[x];
                    out[x+2]=draft.flow()?0:src[x];
                    out[x+3]=255;
                }
            }
        }
        update();
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),theme.backdrop);
        const auto area=picture();
        p.setClipRect(area);
        p.fillRect(area,theme.tileA);
        p.setRenderHint(QPainter::SmoothPixmapTransform,scale()<1);
        if (!maskOnly && !draft.background().isNull()) p.drawImage(area,draft.background());
        p.drawImage(area,buffer);
        if (!underMouse() || panning || !area.contains(cursorAt)) return;
        p.setRenderHint(QPainter::Antialiasing);
        const auto radius=pen.radius*scale();
        for (int width : {3,1}) {
            p.setPen(QPen(width==3 ? QColor(0,0,0,140) : QColor(Qt::white),width));
            p.drawEllipse(cursorAt,radius,radius);
            if (draft.flow() && !pen.erase) {
                const auto angle=qDegreesToRadians(pen.angle);
                p.drawLine(cursorAt,cursorAt+QPointF(std::cos(angle),std::sin(angle))*radius);
            }
        }
    }
    void resizeEvent(QResizeEvent *) override { if (changed) changed(); }
    void leaveEvent(QEvent *) override { update(); }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (painting || panning) return;
        cursorAt=e->position();
        if (e->button()==Qt::RightButton) {
            previous=cursorAt;
            panning=true;
            setCursor(Qt::ClosedHandCursor);
        } else if (e->button()==Qt::LeftButton && picture().contains(cursorAt)) {
            try {
                draft.begin(pen);
                previous=mapPixel(cursorAt);
                painting=true;
                refresh(draft.segment(previous,previous));
                changed();
            } catch (const pkg::Error &ex) {abortStroke(ex);}
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        cursorAt=e->position();
        if (panning) {
            pan+=cursorAt-previous;
            previous=cursorAt;
        } else if (painting) {
            const auto point=mapPixel(cursorAt);
            refresh(draft.segment(previous,point));
            previous=point;
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button()==Qt::RightButton && panning) {
            panning=false;
            setCursor(Qt::CrossCursor);
        } else if (e->button()==Qt::LeftButton && painting) {
            try {
                mouseMoveEvent(e);
                draft.finish();
                painting=false;
                changed();
            } catch (const pkg::Error &ex) {abortStroke(ex);}
        }
    }
    void abortStroke(const pkg::Error &ex)
    {
        draft.cancel();
        painting=false;
        rebuild();
        changed();
        error(QString::fromUtf8(ex.what()));
    }
    void wheelEvent(QWheelEvent *e) override
    {
        if (painting || panning) return;
        const auto steps=e->angleDelta().y()/120.;
        if (e->modifiers() & Qt::ControlModifier) {
            const auto old=scale();
            const auto distance=e->position()-picture().center();
            zoom=qBound(.01,old*std::pow(1.2,steps),32.);
            pan+=distance*(1-zoom/old);
        } else if (e->modifiers() & Qt::AltModifier) pan.rx()+=steps*48;
        else pan.ry()+=steps*48;
        cursorAt=e->position();
        update();
        changed();
    }
};
} // namespace

bool paintMask(QWidget *parent,MaskDraft &draft,const Theme &theme,const QString &title)
{
    QDialog d(parent);
    d.setObjectName("maskDialog");
    d.setProperty("authoring",true);
    d.setWindowTitle("绘制遮罩  —  "+title);
    d.resize(QSize(1050,660).boundedTo(parent->size()));
    auto *layout=new QVBoxLayout(&d);
    layout->setContentsMargins(14,12,14,12);
    layout->setSpacing(10);
    auto *tools=new QHBoxLayout;
    auto *heading=new QLabel(draft.flow() ? "方向遮罩  RG" : "强度遮罩  R");
    heading->setObjectName("propertyTitle");
    tools->addWidget(heading);
    auto *size=new QLabel(QString("%1 × %2").arg(draft.size().width()).arg(draft.size().height()));
    size->setObjectName("muted");
    tools->addWidget(size);
    tools->addStretch();
    auto *mode=new QComboBox;
    mode->setObjectName("maskView");
    mode->setAccessibleName("画布显示");
    mode->addItems({"叠加底图","仅看遮罩"});
    tools->addWidget(mode);
    auto *zoom=new QLabel;
    zoom->setMinimumWidth(55);
    zoom->setAlignment(Qt::AlignCenter);
    tools->addWidget(zoom);
    auto *fit=button("适应","maskFit","适应窗口");
    auto *one=button("1:1","maskOne","原始像素");
    tools->addWidget(fit);
    tools->addWidget(one);
    layout->addLayout(tools);

    auto *body=new QHBoxLayout;
    auto *board=new Board(draft,theme);
    body->addWidget(board,1);
    auto *panel=new QWidget;
    panel->setFixedWidth(220);
    auto *column=new QVBoxLayout(panel);
    column->setContentsMargins(10,2,0,0);
    column->setSpacing(9);
    auto *bar=new QHBoxLayout;
    auto *paint=button(draft.flow()?"方向笔":"画笔","maskBrush","画笔  B");
    auto *erase=button("橡皮擦","maskErase","橡皮擦  E");
    auto *group=new QButtonGroup(&d);
    for (auto *b : {paint,erase}) {
        b->setCheckable(true);
        group->addButton(b);
        bar->addWidget(b);
    }
    paint->setChecked(true);
    column->addLayout(bar);
    QObject::connect(erase,&QPushButton::toggled,&d,[=](bool on){board->pen.erase=on;board->update();});
    auto field=[&](QString label,QString name,int min,int max,int value,QString suffix,auto change){
        auto *line=new QHBoxLayout;
        auto *text=new QLabel(label);
        line->addWidget(text);
        line->addStretch();
        auto *box=new QSpinBox;
        box->setObjectName(name);
        box->setAccessibleName(label);
        text->setBuddy(box);
        box->setRange(min,max);
        box->setSuffix(suffix);
        box->setValue(value);
        box->setFixedWidth(105);
        auto *slider=new QSlider(Qt::Horizontal);
        slider->setAccessibleName(label);
        slider->setRange(min,max);
        slider->setValue(value);
        QObject::connect(slider,&QSlider::valueChanged,box,&QSpinBox::setValue);
        QObject::connect(box,&QSpinBox::valueChanged,slider,&QSlider::setValue);
        QObject::connect(box,&QSpinBox::valueChanged,&d,[=](int n){change(n);board->update();});
        change(value);
        line->addWidget(box);
        column->addLayout(line);
        column->addWidget(slider);
    };
    field("半径","maskRadius",1,1024,qBound(1,draft.size().width()/24,80)," px",[=](int n){board->pen.radius=n;});
    field("强度","maskStrength",0,100,100," %",[=](int n){board->pen.strength=n/100.;});
    field("羽化","maskFeather",0,100,35," %",[=](int n){board->pen.feather=n/100.;});
    if (draft.flow()) field("方向","maskAngle",0,359,0,"°",[=](int n){board->pen.angle=n;});
    auto *help=new QLabel(draft.flow() ? "0° 向右，90° 向下。擦除后恢复为无位移。" :
        "红色表示绘制区域。切换到「仅看遮罩」可查看实际灰度。");
    help->setWordWrap(true);
    help->setObjectName("muted");
    column->addWidget(help);
    column->addStretch();
    auto *history=new QHBoxLayout;
    auto *undo=button("撤销","maskUndo","撤销一笔  Ctrl+Z");
    auto *redo=button("重做","maskRedo","重做一笔  Ctrl+Y");
    history->addWidget(undo);
    history->addWidget(redo);
    column->addLayout(history);
    body->addWidget(panel);
    layout->addLayout(body,1);
    auto *bottom=new QHBoxLayout;
    auto *hint=new QLabel("左键绘制    右键平移    Ctrl+滚轮缩放");
    hint->setObjectName("muted");
    hint->setWordWrap(true);
    bottom->addWidget(hint,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *ok=buttons->button(QDialogButtonBox::Ok);
    ok->setText("应用遮罩");
    ok->setObjectName("createConfirm");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    bottom->addWidget(buttons);
    layout->addLayout(bottom);
    for (auto *b:d.findChildren<QPushButton *>()) b->setAutoDefault(false);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(fit,&QPushButton::clicked,&d,[=]{board->view(0);});
    QObject::connect(one,&QPushButton::clicked,&d,[=]{board->view(1./board->devicePixelRatioF());});
    QObject::connect(mode,&QComboBox::currentIndexChanged,board,&Board::mode);
    QObject::connect(undo,&QPushButton::clicked,&d,[=]{board->step(false);});
    QObject::connect(redo,&QPushButton::clicked,&d,[=]{board->step(true);});
    paint->setShortcut(QKeySequence("B"));
    erase->setShortcut(QKeySequence("E"));
    undo->setShortcut(QKeySequence::Undo);
    redo->setShortcut(QKeySequence("Ctrl+Y"));
    board->error=[=](QString text){hint->setText(text);};
    board->changed=[=,&draft]{
        zoom->setText(QString::number(qRound(100*board->scale()*board->devicePixelRatioF()))+"%");
        undo->setEnabled(!board->painting && draft.canUndo());
        redo->setEnabled(!board->painting && draft.canRedo());
        ok->setEnabled(!board->painting && draft.dirty());
    };
    if (draft.background().isNull()) {
        mode->setCurrentIndex(1);
        mode->setEnabled(false);
        hint->setText("此图层无本地底图，仅显示遮罩。");
    }
    board->changed();
    board->setFocus();
    return d.exec()==QDialog::Accepted && !board->painting && draft.dirty();
}
} // namespace wpe::gui
