// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "layerdialog.h"
#include "preview/layout.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>

namespace wpe::gui {
namespace {
QString hex(QJsonValue value, const QString &fallback)
{
    const auto fields=plain(value).toString().simplified().split(' ');
    if (fields.size()!=3) return fallback;
    auto c=[&](int i){return qBound(0.,fields[i].toDouble(),1.);};
    return QColor::fromRgbF(c(0),c(1),c(2)).name();
}

double part(QJsonValue value,int index,double fallback)
{
    const auto v=plain(value);
    if (v.isDouble()) return v.toDouble();
    bool ok=false;
    auto n=v.toString().simplified().section(' ',index,index).toDouble(&ok);
    return ok ? n : fallback;
}

QLabel *caption(const QString &title,QWidget *buddy)
{
    auto *label=new QLabel(title);
    label->setBuddy(buddy);
    return label;
}
} // namespace

std::optional<QJsonObject> layerDialog(QWidget *parent,const QString &kind,const QJsonObject &initial,
                                       const QJsonArray &fonts,QSize canvas,const SampleRequest &sample)
{
    const bool text=kind=="text",solid=kind=="solid",editing=!initial.isEmpty();
    const QString noun=text ? "文本" : solid ? "纯色" : "合成";
    QDialog dialog(parent);
    if (parent->testAttribute(Qt::WA_DontShowOnScreen)) dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.setWindowTitle((editing ? "编辑" : "新建")+noun+"图层");
    dialog.setObjectName("layerDialog");
    dialog.setProperty("authoring",true);
    auto *body=new QVBoxLayout(&dialog);
    body->setContentsMargins(16,14,16,12);
    body->setSpacing(10);
    auto *head=new QGridLayout;
    head->setHorizontalSpacing(12);
    head->setVerticalSpacing(8);
    body->addLayout(head);
    auto prop=[&](const QString &s){return plain(initial.value(s));};
    auto *name=new QLineEdit(prop("name").toString(noun+"图层"));
    name->setMaxLength(255);
    name->setObjectName("styleName");
    head->addWidget(caption("图层名称(&N)",name),0,0);
    head->addWidget(name,0,1);
    head->setColumnStretch(1,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *ok=buttons->button(QDialogButtonBox::Ok);
    ok->setText(editing ? "应用" : "创建");
    ok->setObjectName("createConfirm");
    ok->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    auto *state=new QLabel;
    state->setObjectName("styleStatus");
    state->setTextFormat(Qt::PlainText);
    state->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto *preview=new QLabel;
    preview->setObjectName("stylePreview");
    preview->setFixedHeight(100);
    preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet("QLabel#stylePreview { background: #34383d; color: #d5d9dc; }");
    preview->setAccessibleName("文本静态预览");
    auto *timer=new QTimer(&dialog);
    timer->setSingleShot(true);
    int generation=0;
    const auto update=[&] {
        ++generation;
        ok->setEnabled(false);
        timer->start(text ? 160 : 10);
    };
    QObject::connect(name,&QLineEdit::textChanged,&dialog,update);
    QList<std::function<void(QJsonObject &)>> read;
    auto input=[&](QString key,std::function<QJsonValue()> get) {
        const auto start=get();
        read.append([=](QJsonObject &args) {
            const auto now=get();
            if (!editing || now!=start) args.insert(key,now);
        });
    };
    input("name",[name]{return name->text();});
    QList<QLineEdit *> colors;
    auto color=[&](const QString &key,const QString &value) {
        auto *control=new QWidget;
        auto *row=new QHBoxLayout(control);
        row->setContentsMargins(0,0,0,0);
        row->setSpacing(5);
        auto *picker=new QPushButton;
        picker->setAccessibleName(key=="color" ? "选择颜色" : "选择背景色");
        picker->setStyleSheet("min-width: 28px;");
        picker->setFixedWidth(44);
        picker->setAutoDefault(false);
        auto *box=new QLineEdit(value);
        box->setMaxLength(7);
        box->setPlaceholderText("#RRGGBB");
        box->setMinimumWidth(88);
        box->setObjectName("style_"+key);
        control->setFocusProxy(box);
        colors.append(box);
        const auto icon=[=] {
            QPixmap swatch(21,15);
            const QColor c(box->text());
            swatch.fill(c.isValid() ? c : QColor(Qt::transparent));
            picker->setIcon(QIcon(swatch));
        };
        icon();
        QObject::connect(picker,&QPushButton::clicked,&dialog,[box,&dialog]{
            auto c=QColorDialog::getColor(QColor(box->text()),&dialog,"选择颜色");
            if (c.isValid()) box->setText(c.name());
        });
        QObject::connect(box,&QLineEdit::textChanged,&dialog,icon);
        QObject::connect(box,&QLineEdit::textChanged,&dialog,update);
        row->addWidget(box,1);
        row->addWidget(picker);
        input(key,[box]{return box->text();});
        return control;
    };
    auto number=[&](const QString &key,double value,double low,double high,int decimals,
                    const QString &suffix={},double divisor=1.) {
        auto *box=new QDoubleSpinBox;
        box->setObjectName("style_"+key);
        box->setDecimals(decimals);
        box->setRange(low,high);
        box->setSingleStep(suffix==" ×" ? .1 : 1.);
        box->setSuffix(suffix);
        box->setValue(value*divisor);
        box->setKeyboardTracking(true);
        box->setAlignment(Qt::AlignRight);
        QObject::connect(box,&QDoubleSpinBox::valueChanged,&dialog,update);
        input(key,[box,divisor]{return box->value()/divisor;});
        return box;
    };
    auto check=[&](const QString &key,const QString &label,const QString &property,bool fallback=false) {
        auto *box=new QCheckBox(label);
        box->setObjectName("style_"+key);
        box->setChecked(prop(property).toBool(fallback));
        QObject::connect(box,&QCheckBox::toggled,&dialog,update);
        input(key,[box]{return box->isChecked();});
        return box;
    };
    auto grid=[](QWidget *page) {
        auto *layout=new QGridLayout(page);
        layout->setContentsMargins(0,4,0,2);
        layout->setHorizontalSpacing(10);
        layout->setVerticalSpacing(7);
        layout->setColumnStretch(1,1);
        layout->setColumnStretch(3,1);
        return layout;
    };
    auto place=[](QGridLayout *layout,int row,int col,const QString &label,QWidget *w) {
        layout->addWidget(caption(label,w),row,col);
        layout->addWidget(w,row,col+1);
    };
    auto *stylePage=new QWidget;
    auto *style=grid(stylePage);
    auto *content=new QPlainTextEdit(&dialog);
    content->setObjectName("styleText");
    content->setTabChangesFocus(true);
    content->setFixedHeight(66);
    auto *tabs=new QTabBar;
    auto *pages=new QStackedWidget;
    pages->addWidget(stylePage);
    tabs->setObjectName("styleTabs");
    tabs->setExpanding(false);
    tabs->addTab(text ? "字体与颜色" : "图层设置");
    body->addWidget(tabs);
    body->addWidget(pages);
    if (text) {
        content->setPlainText(prop("text").toString("Text"));
        head->addWidget(caption("文字内容(&T)",content),1,0,Qt::AlignTop);
        head->addWidget(content,1,1);
        input("text",[content]{return content->toPlainText();});
        QObject::connect(content,&QPlainTextEdit::textChanged,&dialog,update);
        auto *face=new QComboBox;
        face->setObjectName("styleFont");
        face->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        face->setMinimumContentsLength(16);
        int current=-1;
        const auto selected=prop("font").toString("systemfont_arial");
        for (const auto &item : fonts) {
            const auto entry=item.toObject();
            const auto key=entry.value("font").toString();
            const auto origin=entry.value("source").toString();
            const QString where=origin=="package" ? "工程" : origin=="engine" ? "引擎" : "系统";
            face->addItem(entry.value("label").toString()+"    ·    "+where,key);
            face->setItemData(face->count()-1,key,Qt::ToolTipRole);
            if (key==selected) current=face->count()-1;
        }
        if (current<0) {
            current=face->count();
            face->addItem(selected+"    ·    未定位",selected);
        }
        face->setCurrentIndex(current);
        auto *choose=new QPushButton("导入字体…");
        choose->setAutoDefault(false);
        choose->setObjectName("styleFontFile");
        choose->setToolTip("将所选 TTF 或 OTF 嵌入工程，请先核对字体授权");
        style->addWidget(caption("字体(&F)",face),0,0);
        auto *fontRow=new QHBoxLayout;
        fontRow->addWidget(face,1);
        fontRow->addWidget(choose);
        style->addLayout(fontRow,0,1,1,3);
        auto fontHint=[face]{ face->setToolTip(face->currentData().toString().toHtmlEscaped()); };
        fontHint();
        QObject::connect(face,&QComboBox::currentIndexChanged,&dialog,fontHint);
        QObject::connect(face,&QComboBox::currentIndexChanged,&dialog,update);
        QObject::connect(choose,&QPushButton::clicked,&dialog,[face,&dialog] {
            const auto path=QFileDialog::getOpenFileName(&dialog,"导入可嵌入的字体",{},"字体 (*.ttf *.otf)");
            if (path.isEmpty()) return;
            face->addItem(QFileInfo(path).fileName()+"    ·    嵌入工程",path);
            face->setItemData(face->count()-1,true,Qt::UserRole+1);
            face->setCurrentIndex(face->count()-1);
        });
        read.append([=](QJsonObject &args){
            if (!editing || face->currentIndex()!=current)
                args.insert(face->currentData(Qt::UserRole+1).toBool()?"fontPath":"font",face->currentData().toString());
        });
        place(style,1,0,"字号",number("pointSize",prop("pointsize").toDouble(qBound(1.,canvas.height()/18.,32.)),1,768,2," pt"));
        place(style,1,2,"不透明度",number("opacity",prop("alpha").toDouble(1),0,100,1," %",100));
        place(style,2,0,"文字颜色",color("color",hex(initial.value("color"),"#ffffff")));
        place(style,2,2,"亮度",number("brightness",prop("brightness").toDouble(1),0,16,2," ×"));
        auto *opaque=check("opaqueBackground","背景色","opaquebackground");
        auto *bg=color("backgroundColor",hex(initial.value("backgroundcolor"),"#000000"));
        auto *gain=number("backgroundBrightness",prop("backgroundbrightness").toDouble(1),0,16,2," ×");
        style->addWidget(opaque,3,0);
        style->addWidget(bg,3,1);
        place(style,3,2,"背景亮度",gain);
        for (auto *widget : {bg,static_cast<QWidget *>(gain)}) {
            widget->setEnabled(opaque->isChecked());
            QObject::connect(opaque,&QCheckBox::toggled,widget,&QWidget::setEnabled);
        }
        auto *layoutPage=new QWidget;
        auto *layout=grid(layoutPage);
        pages->addWidget(layoutPage);
        tabs->addTab("对齐与排版");
        QObject::connect(tabs,&QTabBar::currentChanged,pages,&QStackedWidget::setCurrentIndex);
        auto align=[&](const QString &key,const QStringList &labels,const QStringList &values) {
            auto *box=new QComboBox;
            box->setObjectName("style_"+key);
            for (int i=0;i<labels.size();++i) box->addItem(labels[i],values[i]);
            box->setCurrentIndex(qMax(0,box->findData(prop(key+"align").toString("center"))));
            QObject::connect(box,&QComboBox::currentIndexChanged,&dialog,update);
            input(key,[box]{return box->currentData().toString();});
            return box;
        };
        place(layout,0,0,"水平对齐",align("horizontal",{"左对齐","居中","右对齐"},{"left","center","right"}));
        place(layout,0,2,"垂直对齐",align("vertical",{"顶部","居中","底部"},{"top","center","bottom"}));
        place(layout,1,0,"字距",number("letterSpacing",part(prop("spacing"),0,0),-1024,1024,1," px"));
        place(layout,1,2,"行距",number("lineSpacing",part(prop("spacing"),1,0),-1024,1024,1," px"));
        auto *px=number("paddingX",part(prop("padding"),0,8),0,2048,0," px");
        auto *py=number("paddingY",part(prop("padding"),1,8),0,2048,0," px");
        if (prop("padding").isDouble()) {
            QObject::connect(px,&QDoubleSpinBox::valueChanged,py,&QDoubleSpinBox::setValue);
            QObject::connect(py,&QDoubleSpinBox::valueChanged,px,&QDoubleSpinBox::setValue);
            px->setToolTip("此图层使用统一边距");
            py->setToolTip(px->toolTip());
        }
        place(layout,2,0,"左右边距",px);
        place(layout,2,2,"上下边距",py);
        auto *limitWidth=check("limitWidth","限制宽度","limitwidth");
        auto *limitRows=check("limitRows","限制行数","limitrows");
        auto *width=number("maxWidth",prop("maxwidth").toDouble(qMin(canvas.width(),500)),1,32768,0," px");
        auto *rows=number("maxRows",prop("maxrows").toDouble(1),1,2048,0," 行");
        auto *ellipsis=check("ellipsis","超出行数时显示省略号","limituseellipsis");
        layout->addWidget(limitWidth,3,0);
        layout->addWidget(width,3,1);
        layout->addWidget(limitRows,3,2);
        layout->addWidget(rows,3,3);
        layout->addWidget(ellipsis,4,2,1,2);
        width->setEnabled(limitWidth->isChecked());
        rows->setEnabled(limitRows->isChecked());
        ellipsis->setEnabled(limitRows->isChecked());
        QObject::connect(limitWidth,&QCheckBox::toggled,width,&QDoubleSpinBox::setEnabled);
        QObject::connect(limitRows,&QCheckBox::toggled,rows,&QDoubleSpinBox::setEnabled);
        QObject::connect(limitRows,&QCheckBox::toggled,ellipsis,&QCheckBox::setEnabled);
        body->addWidget(preview);
    } else {
        content->hide();
        tabs->hide();
        delete preview;
        preview=nullptr;
        place(style,0,0,"宽度",number("width",part(prop("size"),0,qMin(512,canvas.width())),1,8192,0," px"));
        place(style,0,2,"高度",number("height",part(prop("size"),1,qMin(512,canvas.height())),1,8192,0," px"));
        place(style,1,0,"颜色",color("color",hex(initial.value("color"),"#ffffff")));
        place(style,1,2,"亮度",number("brightness",prop("brightness").toDouble(1),0,16,2," ×"));
        place(style,2,0,"不透明度",number("opacity",prop("alpha").toDouble(1),0,100,1," %",100));
        style->addWidget(check("copyBackground","复制背景","copybackground",!solid),2,2,1,2);
    }
    body->addWidget(state);
    body->addWidget(buttons);
    auto values=[&] {
        QJsonObject args;
        for (const auto &get : std::as_const(read)) get(args);
        return args;
    };
    QObject::connect(timer,&QTimer::timeout,&dialog,[&] {
        for (auto *field : std::as_const(colors)) {
            auto s=field->text();
            if (!s.startsWith('#') || s.size()!=7 || !QColor(s).isValid()) {
                state->setText("请使用 #RRGGBB 格式的颜色");
                return;
            }
        }
        if (name->text().trimmed().isEmpty()) {state->setText("请输入图层名称");return;}
        auto args=values();
        sample(args,[=,life=QPointer<QDialog>(&dialog),&generation,serial=generation](scene::TextSample result,const QString &error) {
            if (!life || generation!=serial) return;
            if (!error.isEmpty()) {
                if (preview) preview->clear();
                state->setText("无法预览    "+error);
                state->setToolTip(error.toHtmlEscaped());
                return;
            }
            ok->setEnabled(!editing || !args.isEmpty());
            if (!preview) {
                state->setText(solid ? "分辨率决定图层的初始尺寸，可在画布上缩放。" : "在效果面板添加效果，按 F5 查看原生合成。");
                return;
            }
            const auto &meta=result.meta;
            const auto box=QSize(qMax(1,preview->width()-16),preview->height()-12)*preview->devicePixelRatioF();
            auto image=result.image;
            if (image.width()>box.width() || image.height()>box.height())
                image=image.scaled(box,Qt::KeepAspectRatio,Qt::SmoothTransformation);
            const auto opacity=meta.value("opacity").toDouble(1);
            if (opacity<1) {
                QPainter fade(&image);
                fade.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                fade.fillRect(image.rect(),QColor::fromRgbF(0,0,0,opacity));
            }
            image.setDevicePixelRatio(preview->devicePixelRatioF());
            preview->setPixmap(QPixmap::fromImage(image));
            auto label=QString("静态预览    %1 × %2 px    %3 行").arg(meta["width"].toInt())
                .arg(meta["height"].toInt()).arg(meta["rows"].toInt());
            if (meta["fontSource"]=="system") label+="    字体未定位，暂用系统字体";
            else if (meta["unresolvedGlyphCount"].toInt())
                label+=QString("    仍缺 %1 个字形").arg(meta["unresolvedGlyphCount"].toInt());
            else if (!meta["fallbackFamilies"].toArray().isEmpty()) label+="    使用后备字体";
            else if (meta["missingGlyphCount"].toInt()) label+="    主字体覆盖不全";
            if (meta["truncated"].toBool()) label+="    已截断";
            QStringList details;
            for (const auto &g : meta["missingGlyphs"].toArray()) details.append(g.toString());
            for (const auto &f : meta["fallbackFamilies"].toArray()) details.append(f.toString());
            state->setToolTip(details.join("、").toHtmlEscaped());
            state->setText(label);
        });
    });
    dialog.resize(text ? 570 : 500,dialog.sizeHint().height());
    if (text) { content->setFocus(); content->selectAll(); }
    else { name->setFocus(); name->selectAll(); }
    update();
    if (dialog.exec()!=QDialog::Accepted) return {};
    return values();
}
} // namespace wpe::gui
