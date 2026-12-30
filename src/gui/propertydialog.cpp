// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "propertydialog.h"
#include "scene/properties.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QTreeWidget>

namespace wpe::gui {
namespace {
QString typeName(const QString &type)
{
    static const QHash<QString,QString> names{{"bool","开关"},{"slider","滑块"},{"combo","下拉选项"},
        {"color","颜色"},{"textinput","输入框"},{"group","分组"},{"text","说明"},{"scenetexture","场景贴图"}};
    return names.value(type,type);
}

QColor rgb(const QJsonValue &value)
{
    const auto parts=value.toString().simplified().split(' ');
    if (parts.size()!=3) return {};
    return QColor::fromRgbF(qBound(0.,parts.at(0).toDouble(),1.),qBound(0.,parts.at(1).toDouble(),1.),
                            qBound(0.,parts.at(2).toDouble(),1.));
}

QString display(const QJsonObject &spec,const QJsonValue &value)
{
    if (value.isBool()) return value.toBool() ? "开" : "关";
    if (spec.value("type")=="color") return rgb(value).name().toUpper();
    if (spec.value("type")=="combo") {
        for (const auto &v : spec.value("options").toArray()) {
            const auto option=v.toObject();
            if (option.value("value")==value) return option.value("label").toString();
        }
    }
    return value.toVariant().toString().simplified();
}

QLabel *line()
{
    auto *label=new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}
}

std::optional<QJsonObject> propertyDialog(QWidget *owner,const QJsonObject &controls,bool playing)
{
    QDialog d(owner);
    if (owner->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        d.setAttribute(Qt::WA_DontShowOnScreen);
    d.setObjectName("propertyDialog");
    d.setWindowTitle("用户属性 · 工程默认值");
    d.setProperty("authoring",true);
    d.resize(788,468);
    d.setMinimumSize(610,360);
    auto *body=new QVBoxLayout(&d);
    body->setContentsMargins(12,12,12,12);
    body->setSpacing(10);
    auto *search=new QLineEdit;
    search->setObjectName("propertyFilter");
    search->setClearButtonEnabled(true);
    search->setPlaceholderText("查找属性名称或键");
    auto *only=new QCheckBox("只看可编辑项");
    auto *total=new QLabel;
    auto *filter=new QHBoxLayout;
    filter->addWidget(search,1);
    filter->addWidget(only);
    filter->addSpacing(8);
    filter->addWidget(total);
    body->addLayout(filter);
    auto *list=new QTreeWidget;
    list->setObjectName("controlList");
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setHeaderLabels({"属性名称","默认值"});
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1,QHeaderView::Fixed);
    list->setColumnWidth(1,106);
    list->setMinimumWidth(220);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    auto *content=new QHBoxLayout;
    body->addLayout(content,1);
    content->addWidget(list,5);
    content->setSpacing(16);
    auto *details=new QVBoxLayout;
    details->setSpacing(10);
    content->addLayout(details,4);
    auto *title=line(),*meta=line(),*rule=line(),*hint=line();
    auto font=title->font();
    font.setBold(true);
    title->setFont(font);
    details->addWidget(title);
    details->addWidget(meta);
    auto *key=new QLineEdit;
    key->setReadOnly(true);
    key->setObjectName("propertyKey");
    details->addWidget(key);
    details->addSpacing(6);
    auto *valueHeading=new QLabel("工程默认值");
    details->addWidget(valueHeading);
    auto *pages=new QStackedWidget;
    pages->setMinimumHeight(84);
    pages->setMaximumHeight(110);
    details->addWidget(pages);
    auto *on=new QCheckBox("开启");
    auto *slider=new QSlider(Qt::Horizontal);
    slider->setRange(0,1000);
    auto *spin=new QDoubleSpinBox;
    spin->setObjectName("propertyNumber");
    spin->setKeyboardTracking(false);
    spin->setLocale(QLocale::c());
    auto *combo=new QComboBox;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto *pickColor=new QPushButton("选择颜色…");
    auto *hex=new QLineEdit;
    hex->setReadOnly(true);
    auto *edit=new QPlainTextEdit;
    edit->setTabChangesFocus(true);
    auto *unsupported=line();
    unsupported->setWordWrap(true);
    auto page=[&](QWidget *editor,QWidget *secondary=nullptr) {
        auto *widget=new QWidget;
        auto *layout=new QVBoxLayout(widget);
        layout->setContentsMargins(0,0,0,0);
        layout->addWidget(editor);
        if (secondary) layout->addWidget(secondary);
        if (editor!=edit) layout->addStretch();
        pages->addWidget(widget);
        return widget;
    };
    auto *boolean=page(on),*number=page(spin,slider),*select=page(combo),*color=page(hex,pickColor);
    auto *input=page(edit),*readOnly=page(unsupported);
    details->addWidget(rule);
    details->addWidget(hint);
    details->addStretch();
    auto *reset=new QPushButton("还原此项");
    reset->setObjectName("revertProperty");
    details->addWidget(reset,0,Qt::AlignLeft);
    auto *actions=new QHBoxLayout;
    auto *note=line();
    actions->addWidget(note,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *ok=buttons->button(QDialogButtonBox::Ok);
    ok->setText("应用");
    ok->setObjectName("applyProperties");
    ok->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    actions->addWidget(buttons);
    body->addLayout(actions);
    QJsonObject changes;
    bool loading=false;
    auto id=[&]{return list->currentItem() ? list->currentItem()->data(0,Qt::UserRole).toString() : QString();};
    auto initial=[&]{return controls.value(id()).toObject();};
    auto value=[&]{return changes.value(id()).isUndefined() ? initial().value("value") : changes.value(id());};
    auto displayState=[&] {
        const auto spec=initial();
        const auto expression=spec.value("condition").toString();
        auto working=controls;
        for (auto i=changes.constBegin();i!=changes.constEnd();++i) {
            auto o=working.value(i.key()).toObject();
            o.insert("value",i.value());
            working.insert(i.key(),o);
        }
        const auto report=scene::displayCondition(working,expression);
        const auto parent=list->currentItem() ? list->currentItem()->data(0,Qt::UserRole+2).toString() : QString();
        const auto groupRule=working.value(parent).toObject().value("condition").toString();
        const auto group=scene::displayCondition(working,groupRule);
        const auto note=!group.value("visible").toBool() ? QString("所属分组隐藏") :
                     report.contains("error") || group.contains("error") ? QString("条件待修复，保留显示") :
                     !report.value("visible").toBool() ? QString("条件隐藏") :
                     expression.isEmpty() && groupRule.isEmpty() ? QString() : QString("条件显示");
        rule->setText((note+(expression.isEmpty() ? "" : "    "+expression)).left(512));
        rule->setToolTip(QStringList{groupRule,expression,report.value("error").toString(),
                                    group.value("error").toString()}.join('\n').trimmed().toHtmlEscaped());
    };
    auto update=[&] {
        displayState();
        ok->setEnabled(!changes.isEmpty());
        reset->setEnabled(changes.contains(id()));
        const auto prefix=changes.isEmpty() ? QString() : QString("已改 %1 项    ").arg(changes.size());
        note->setText(prefix+"通过「导出项目」保存到 project.json");
        if (auto *item=list->currentItem()) {
            const auto spec=initial();
            item->setText(1,display(spec,value()).left(180));
            auto weight=item->font(0);
            weight.setBold(changes.contains(id()));
            item->setFont(0,weight);
            if (spec.value("type")=="color") {
                auto c=rgb(value());
                hex->setText(c.name().toUpper());
                QPixmap swatch(32,16); swatch.fill(c);
                pickColor->setIcon(QIcon(swatch));
            }
        }
    };
    auto save=[&](const QJsonValue &v) {
        if (loading || !list->currentItem()) return;
        if (initial().value("value")==v) changes.remove(id());
        else changes.insert(id(),v);
        update();
    };
    auto show=[&] {
        loading=true;
        const auto spec=initial();
        const auto type=spec.value("type").toString();
        const auto v=value();
        const bool writable=scene::editableControl(spec);
        const bool live=scene::liveControl(id(),spec);
        title->setText(list->currentItem() ? scene::controlLabel(id(),spec) : "没有匹配的属性");
        title->setToolTip(title->text().toHtmlEscaped());
        meta->setText(list->currentItem() ? typeName(type)+"    ·    属性键" : QString());
        key->setText(id());
        key->setCursorPosition(0);
        key->setVisible(list->currentItem());
        valueHeading->setVisible(writable);
        hint->setText(!writable ? QString() : live ?
            (playing ? "应用后发送给当前原生窗口" : "动态预览支持直接更新") :
            (playing ? "应用后重新加载预览" : "动态预览需重新加载"));
        if (!writable) {
            unsupported->setText(list->currentItem() ? "保留原始定义，此项只读。" : QString());
            pages->setCurrentWidget(readOnly);
        } else if (type=="bool") {
            pages->setCurrentWidget(boolean);
            on->setChecked(v.toBool());
        } else if (type=="slider") {
            pages->setCurrentWidget(number);
            spin->setDecimals(qBound(0,spec.value("precision").toInt(spec.value("fraction").toBool() ? 3 : 2),8));
            spin->setRange(spec.value("min").toDouble(),spec.value("max").toDouble());
            spin->setSingleStep(qMax(1e-8,spec.value("step").toDouble(1)));
            spin->setValue(v.toDouble());
            const auto range=spin->maximum()-spin->minimum();
            slider->setValue(range>0 ? qRound((spin->value()-spin->minimum())*1000/range) : 0);
        } else if (type=="color") pages->setCurrentWidget(color);
        else if (type=="combo") {
            pages->setCurrentWidget(select);
            combo->clear();
            for (const auto &entry : spec.value("options").toArray()) {
                auto o=entry.toObject();
                combo->addItem(o.value("label").toString(),QVariant::fromValue(o.value("value")));
                if (v==o.value("value")) combo->setCurrentIndex(combo->count()-1);
            }
        } else {
            pages->setCurrentWidget(input);
            edit->setPlainText(v.toString());
        }
        loading=false;
        update();
    };
    QObject::connect(spin,&QDoubleSpinBox::valueChanged,&d,[&](double v) {
        if (loading) return;
        const QSignalBlocker block(slider);
        const auto range=spin->maximum()-spin->minimum();
        if (range>0) slider->setValue(qRound((v-spin->minimum())*1000/range));
        save(v);
    });
    QObject::connect(slider,&QSlider::valueChanged,&d,[&](int v) {
        if (!loading) spin->setValue(spin->minimum()+(spin->maximum()-spin->minimum())*v/1000.);
    });
    QObject::connect(combo,&QComboBox::currentIndexChanged,&d,[&] {if (!loading) save(combo->currentData().value<QJsonValue>());});
    QObject::connect(on,&QCheckBox::toggled,&d,[&](bool v){save(v);});
    QObject::connect(edit,&QPlainTextEdit::textChanged,&d,[&]{if (!loading) save(edit->toPlainText());});
    QObject::connect(pickColor,&QPushButton::clicked,&d,[&] {
        const auto c=QColorDialog::getColor(rgb(value()),&d,"选择默认颜色");
        if (c.isValid()) save(QString("%1 %2 %3").arg(c.redF(),0,'g',7).arg(c.greenF(),0,'g',7).arg(c.blueF(),0,'g',7));
    });
    QObject::connect(reset,&QPushButton::clicked,&d,[&]{changes.remove(id());show();});
    QObject::connect(list,&QTreeWidget::currentItemChanged,&d,[&]{show();});
    const auto rows=scene::controlIndex(controls).value("properties").toArray();
    for (const auto &item : rows) {
        const auto row=item.toObject(),spec=row.value("definition").toObject();
        auto *cell=new QTreeWidgetItem(list,{row.value("label").toString(),display(spec,spec.value("value")).left(180)});
        const auto name=row.value("key").toString();
        cell->setData(0,Qt::UserRole,name);
        cell->setData(0,Qt::UserRole+1,row.value("editable").toBool());
        cell->setData(0,Qt::UserRole+2,row.value("group").toString());
        cell->setToolTip(0,(cell->text(0)+"\n"+name).toHtmlEscaped());
    }
    auto filterNow=[&] {
        QTreeWidgetItem *first=nullptr;
        int count=0;
        for (int i=0;i<list->topLevelItemCount();++i) {
            auto *cell=list->topLevelItem(i);
            auto name=cell->data(0,Qt::UserRole).toString();
            bool found=(!only->isChecked() || cell->data(0,Qt::UserRole+1).toBool()) &&
                       (cell->text(0)+" "+name).contains(search->text().trimmed(),Qt::CaseInsensitive);
            cell->setHidden(!found);
            if (found) { ++count; if (!first) first=cell; }
        }
        total->setText(QString("%1 / %2").arg(count).arg(list->topLevelItemCount()));
        if (!list->currentItem() || list->currentItem()->isHidden()) list->setCurrentItem(first);
        show();
    };
    QObject::connect(search,&QLineEdit::textChanged,&d,filterNow);
    QObject::connect(only,&QCheckBox::toggled,&d,filterNow);
    filterNow();
    if (d.exec()!=QDialog::Accepted || changes.isEmpty()) return {};
    return changes;
}
} // namespace wpe::gui
