// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "propertydesign.h"
#include "scene/properties.h"
#include "pkg/archive.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace wpe::gui {
namespace {
void prepare(QDialog &d,const QString &name,const QString &title)
{
    d.setObjectName(name);
    d.setWindowTitle(title);
    d.setProperty("authoring",true);
    if (d.parentWidget()->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        d.setAttribute(Qt::WA_DontShowOnScreen);
}

QString kindName(const QString &type)
{
    static const QHash<QString,QString> names{{"bool","开关"},{"slider","滑块"},{"color","颜色"},
        {"combo","下拉选项"},{"textinput","输入框"},{"text","说明"},{"group","分组"},{"groupend","结束分组"}};
    return names.value(type,type);
}

QLabel *plainLabel()
{
    auto *label=new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return label;
}

QDialogButtonBox *buttons(QDialog *dialog,const QString &ok,const QString &name)
{
    auto *row=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *save=row->button(QDialogButtonBox::Ok);
    save->setText(ok);
    save->setObjectName(name);
    save->setDefault(true);
    row->button(QDialogButtonBox::Cancel)->setText("取消");
    QObject::connect(row,&QDialogButtonBox::rejected,dialog,&QDialog::reject);
    return row;
}

QString ruleLabel(const QJsonObject &display)
{
    const auto state=display.value("state").toString();
    if (state=="unbound") return "条件缺少属性，保持显示";
    if (state=="invalid") return QString("条件无法识别，保持显示（第 %1 列）").arg(display.value("column").toInt());
    if (state=="hidden") return "当前隐藏";
    return state=="always" ? "始终显示" : "当前显示";
}

// Keep the underlying precision without a distracting tail of eight zeroes.
class CompactNumber final : public QDoubleSpinBox {
    QString textFromValue(double number) const override
    {
        auto text=QDoubleSpinBox::textFromValue(number);
        if (text.contains('.')) {
            while (text.endsWith('0')) text.chop(1);
            if (text.endsWith('.')) text.chop(1);
        }
        return text;
    }
};

QString problem(const QString &note)
{
    if (note.startsWith("Invalid or reserved") || note.startsWith("Missing property key"))
        return "属性键须以英文字母或下划线开头，不能使用保留字";
    if (note.contains("already exists") || note.contains("differs only")) return "已存在同名属性键";
    if (note.contains("binding or script")) return "该项仍被图层或脚本引用，请先解除引用";
    if (note.startsWith("Display condition still")) return "其他属性的显示条件仍引用此项";
    if (note.startsWith("Invalid slider")) return "请检查上下限、步长及小数位";
    if (note.contains("combo",Qt::CaseInsensitive)) return "请检查选项的名称和值，选项值不应重复";
    if (note.startsWith("Invalid control")) return "默认值和属性类型、范围或选项不符";
    if (note.contains("property title")) return "请填写属性名称";
    if (note.startsWith("Unknown property")) return "显示条件引用了未定义的属性";
    if (note.startsWith("Expected") || note.startsWith("Unexpected") || note.startsWith("Condition"))
        return "请检查显示条件的表达式";
    return note;
}

QDoubleSpinBox *number(const QString &name,double value)
{
    auto *s=new CompactNumber;
    s->setObjectName(name);
    s->setLocale(QLocale::c());
    s->setRange(-1e9,1e9);
    s->setDecimals(8);
    s->setMinimumWidth(86);
    s->setValue(value);
    s->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    return s;
}

std::optional<QJsonObject> editDefinition(QWidget *parent,const QJsonObject &properties,
                                          const QString &selected,const QJsonObject &sceneRoot)
{
    const bool adding=selected.isEmpty();
    const auto original=properties.value(selected).toObject();
    const auto value=original.value("value");
    QDialog d(parent);
    prepare(d,"controlDefinition",adding ? "新建用户属性" : "编辑用户属性");
    d.setMinimumWidth(480);
    d.resize(520,400);
    auto *layout=new QVBoxLayout(&d);
    layout->setSpacing(9);
    auto *form=new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setVerticalSpacing(9);
    layout->addLayout(form);
    auto *type=new QComboBox;
    type->setObjectName("controlType");
    for (const auto &name : {"bool","slider","color","combo","textinput","text","group"})
        type->addItem(kindName(name),name);
    if (!adding) type->setCurrentIndex(type->findData(original.value("type").toString()));
    type->setEnabled(adding);
    form->addRow("类型",type);
    auto *title=new QLineEdit(original.value("text").toString());
    title->setObjectName("controlTitle");
    title->setPlaceholderText("属性面板中的名称");
    form->addRow("名称",title);
    auto *key=new QLineEdit(selected);
    key->setObjectName("controlKey");
    key->setPlaceholderText("英文字母或下划线开头，可含数字，创建后固定");
    key->setReadOnly(!adding);
    form->addRow("属性键",key);
    auto *enabled=new QCheckBox("开启");
    enabled->setChecked(value.toBool(true));
    form->addRow("默认值",enabled);
    auto *minimum=number("minimum",original.value("min").toDouble(0));
    auto *maximum=number("maximum",original.value("max").toDouble(1));
    auto *step=number("increment",original.value("step").toDouble(.01));
    step->setMinimum(.00000001);
    auto *amount=number("initialNumber",value.toDouble(.5));
    auto *precision=new QSpinBox;
    precision->setRange(0,8);
    precision->setValue(original.value("precision").toInt(2));
    precision->setSuffix(" 位");
    amount->setSingleStep(step->value());
    QObject::connect(step,&QDoubleSpinBox::valueChanged,amount,&QDoubleSpinBox::setSingleStep);
    const auto pair=[&](const QString &text,QWidget *a,const QString &second,QWidget *b) {
        auto *container=new QWidget;
        auto *row=new QHBoxLayout(container);
        row->setContentsMargins(0,0,0,0);
        row->addWidget(a,1);
        row->addWidget(new QLabel(second));
        row->addWidget(b,1);
        form->addRow(text,container);
        return container;
    };
    auto *range=pair("最小值",minimum,"最大值",maximum);
    auto *format=pair("步长",step,"小数位",precision);
    form->addRow("默认值",amount);
    const double oldMin=minimum->value(),oldMax=maximum->value(),oldStep=step->value(),oldValue=amount->value();
    const int oldDigits=precision->value();
    auto *pick=new QPushButton("选色…");
    auto *color=new QLineEdit(value.toString("1 1 1"));
    color->setObjectName("defaultRgb");
    auto *colorRow=new QWidget;
    auto *colorLine=new QHBoxLayout(colorRow);
    colorLine->setContentsMargins(0,0,0,0);
    colorLine->addWidget(color);
    colorLine->addWidget(pick);
    form->addRow("RGB 默认值",colorRow);
    QObject::connect(pick,&QPushButton::clicked,&d,[&] {
        const auto a=color->text().simplified().split(' ');
        QColor c=QColorDialog::getColor(QColor::fromRgbF(qBound(0.,a.value(0).toDouble(),1.),
                   qBound(0.,a.value(1).toDouble(),1.),qBound(0.,a.value(2).toDouble(),1.)),&d,"默认颜色");
        if (c.isValid()) color->setText(QString("%1 %2 %3").arg(c.redF(),0,'g',7).arg(c.greenF(),0,'g',7).arg(c.blueF(),0,'g',7));
    });
    auto *text=new QPlainTextEdit;
    text->setObjectName("defaultText");
    text->setMaximumHeight(88);
    text->setTabChangesFocus(true);
    text->setPlainText(value.toString());
    form->addRow("默认文本",text);
    auto *options=new QPlainTextEdit;
    options->setObjectName("controlOptions");
    options->setMaximumHeight(96);
    options->setTabChangesFocus(true);
    options->setPlaceholderText("每行一项，格式为 值 = 名称");
    QStringList lines;
    for (const auto &o : original.value("options").toArray()) {
        const auto obj=o.toObject();
        lines.append(obj.value("value").toVariant().toString()+" = "+obj.value("label").toString());
    }
    options->setPlainText(adding ? QString("day = 白天\nnight = 夜晚") : lines.join('\n'));
    const auto savedOptions=options->toPlainText();
    form->addRow("选项",options);
    auto *choice=new QLineEdit(adding ? "day" : value.toVariant().toString());
    choice->setObjectName("defaultOption");
    choice->setPlaceholderText("填写左边的值");
    form->addRow("默认选项值",choice);
    auto *condition=new QLineEdit(original.value("condition").toString());
    condition->setObjectName("controlCondition");
    condition->setPlaceholderText("例如 clock.value && mode.value == \"day\"");
    QStringList symbols;
    for (auto it=properties.constBegin();it!=properties.constEnd();++it)
        if (scene::editableControl(it.value().toObject())) symbols.append(it.key()+".value");
    condition->setCompleter(new QCompleter(symbols,condition));
    form->addRow("显示条件",condition);
    auto *state=plainLabel();
    form->addRow("",state);
    auto changed=[&] {
        const auto report=scene::displayCondition(properties,condition->text());
        state->setText(ruleLabel(report));
        state->setToolTip(report.value("error").toString().toHtmlEscaped());
    };
    QObject::connect(condition,&QLineEdit::textChanged,&d,changed);
    changed();
    auto update=[&] {
        const auto kind=type->currentData().toString();
        form->setRowVisible(enabled,kind=="bool");
        for (QWidget *w : {range,format,static_cast<QWidget *>(amount)}) form->setRowVisible(w,kind=="slider");
        form->setRowVisible(colorRow,kind=="color");
        form->setRowVisible(text,kind=="textinput");
        form->setRowVisible(options,kind=="combo");
        form->setRowVisible(choice,kind=="combo");
        d.adjustSize();
    };
    QObject::connect(type,&QComboBox::currentIndexChanged,&d,update);
    auto *error=plainLabel();
    layout->addWidget(error);
    auto *actions=buttons(&d,adding ? "添加" : "确定","commitDefinition");
    layout->addWidget(actions);
    QJsonObject action;
    QObject::connect(actions,&QDialogButtonBox::accepted,&d,[&] {
        const auto kind=type->currentData().toString();
        QJsonObject patch;
        const auto set=[&](const QString &field,const QJsonValue &item){
            if (adding || item!=original.value(field)) patch.insert(field,item);
        };
        if (adding) set("type",kind);
        if (adding || title->isModified() || title->text()!=original.value("text").toString().left(title->maxLength())) set("text",title->text());
        if (condition->text()!=original.value("condition").toString()) set("condition",condition->text());
        if (kind=="bool") set("value",enabled->isChecked());
        else if (kind=="color") set("value",color->text());
        else if (kind=="slider") {
            if (adding || oldMin!=minimum->value()) set("min",minimum->value());
            if (adding || oldMax!=maximum->value()) set("max",maximum->value());
            if (adding || oldStep!=step->value()) set("step",step->value());
            if (adding || oldDigits!=precision->value()) set("precision",precision->value());
            if (adding || patch.contains("precision")) set("fraction",precision->value()>0);
            if (adding || oldValue!=amount->value()) set("value",amount->value());
        } else if (kind=="combo") {
            QJsonArray rows;
            const auto originalKey=[&](const QString &key) -> QJsonValue {
                for (const auto &v : original.value("options").toArray()) {
                    const auto id=v.toObject().value("value");
                    if (id.toVariant().toString()==key) return id;
                }
                return key;
            };
            if (adding || options->toPlainText()!=savedOptions) {
                for (const auto &line : options->toPlainText().split('\n',Qt::SkipEmptyParts)) {
                    const auto i=line.indexOf('=');
                    if (i<1) { error->setText("每行请按「选项值 = 名称」填写"); return; }
                    rows.append(QJsonObject{{"value",originalKey(line.left(i).trimmed())},{"label",line.mid(i+1).trimmed()}});
                }
                set("options",rows);
            }
            if (adding || patch.contains("options") || choice->text()!=value.toVariant().toString()) set("value",originalKey(choice->text()));
        } else if (kind=="textinput" && (adding || text->document()->isModified())) set("value",text->toPlainText());
        if (patch.isEmpty()) { d.reject(); return; }
        action={{"op",adding ? "add" : "edit"},{"key",key->text()},{"definition",patch}};
        try { scene::authorControls(properties,{action},sceneRoot); }
        catch (const pkg::Error &e) {
            const QString note=QString::fromUtf8(e.what());
            error->setText("未应用    "+problem(note));
            error->setToolTip(note.toHtmlEscaped());
            return;
        }
        d.accept();
    });
    update();
    title->setFocus();
    if (d.exec()!=QDialog::Accepted) return {};
    return action;
}
} // namespace

std::optional<QJsonArray> designProperties(QWidget *owner,const QJsonObject &controls,const QJsonObject &sceneRoot)
{
    QDialog d(owner);
    prepare(d,"controlDesigner","设计用户属性");
    d.resize(820,490);
    d.setMinimumSize(652,390);
    auto *body=new QVBoxLayout(&d);
    body->setContentsMargins(12,12,12,12);
    body->setSpacing(9);
    auto *bar=new QHBoxLayout;
    auto *search=new QLineEdit;
    search->setClearButtonEnabled(true);
    search->setObjectName("designFilter");
    search->setPlaceholderText("查找属性名称或键");
    auto *visible=new QCheckBox("只看显示项");
    visible->setObjectName("visibleControls");
    auto *count=new QLabel;
    bar->addWidget(search,1);
    bar->addWidget(visible);
    bar->addSpacing(10);
    bar->addWidget(count);
    body->addLayout(bar);
    auto *table=new QTreeWidget;
    table->setObjectName("designList");
    table->setHeaderLabels({"用户属性","类型","属性键","显示状态"});
    table->header()->setStretchLastSection(false);
    table->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    table->setColumnWidth(1,92);
    table->setColumnWidth(2,170);
    table->setColumnWidth(3,132);
    table->setIndentation(17);
    table->setUniformRowHeights(true);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAllColumnsShowFocus(true);
    auto *main=new QHBoxLayout;
    main->setSpacing(10);
    main->addWidget(table,1);
    auto *tools=new QVBoxLayout;
    tools->setSpacing(5);
    auto button=[&](const QString &caption,const QString &name){
        auto *b=new QPushButton(caption);
        b->setAutoDefault(false);
        b->setObjectName(name);
        tools->addWidget(b);
        return b;
    };
    auto *add=button("新增…","newControl");
    auto *edit=button("编辑…","editControl");
    auto *remove=button("移除","removeControl");
    tools->addSpacing(12);
    auto *up=button("上移","controlUp");
    auto *down=button("下移","controlDown");
    tools->addStretch();
    auto *undo=button("撤销","undoControl");
    auto *redo=button("重做","redoControl");
    main->addLayout(tools);
    body->addLayout(main,1);
    auto *details=plainLabel();
    details->setObjectName("controlDetails");
    body->addWidget(details);
    auto *buttonsRow=new QHBoxLayout;
    auto *message=plainLabel();
    message->setObjectName("controlStatus");
    auto *actions=buttons(&d,"应用","applyDesign");
    buttonsRow->addWidget(message,1);
    buttonsRow->addWidget(actions);
    body->addLayout(buttonsRow);
    auto current=[&]{return table->currentItem() ? table->currentItem()->data(0,Qt::UserRole).toString() : QString();};
    QJsonObject draft=controls;
    QJsonArray steps,future;
    QStringList keys;
    QHash<QString,QTreeWidgetItem *> rows;
    auto status=[&](const QString &text){
        message->setText(text);
        message->setToolTip(text.toHtmlEscaped());
    };
    auto selection=[&] {
        const auto key=current();
        const int i=keys.indexOf(key);
        const auto spec=draft.value(key).toObject();
        const auto kind=spec.value("type").toString();
        const bool supported=scene::editableControl(spec) || kind=="group" || kind=="text";
        edit->setEnabled(i>=0 && supported);
        remove->setEnabled(i>=0 && key!="schemecolor" && supported);
        up->setEnabled(i>0);
        down->setEnabled(i>=0 && i+1<keys.size());
        undo->setEnabled(!steps.isEmpty());
        redo->setEnabled(!future.isEmpty());
        actions->button(QDialogButtonBox::Ok)->setEnabled(draft!=controls);
        auto condition=spec.value("condition").toString();
        auto value=spec.value("value").toVariant().toString();
        if (kind=="bool") value=spec.value("value").toBool() ? "开" : "关";
        const auto label=key.isEmpty() ? QString("用「新增」创建开关、滑块、颜色或分组") :
            (kind=="group" ? QString("分组内包含下方各项，直到下一分组") :
             kind=="text" ? QString("说明文字") : QString("默认值    %1").arg(value.simplified().left(90)))+
             (condition.isEmpty() ? QString() : "     显示条件    "+condition.simplified());
        details->setText(label);
        details->setToolTip(label.toHtmlEscaped());
    };
    auto filter=[&] {
        QTreeWidgetItem *first=nullptr;
        int n=0;
        for (const auto &key : keys) {
            auto *r=rows.value(key);
            const bool match=(r->text(0)+" "+key).contains(search->text().trimmed(),Qt::CaseInsensitive)
                && (!visible->isChecked() || r->data(0,Qt::UserRole+1).toBool());
            r->setHidden(!match);
            if (match) {
                if (!first) first=r;
                ++n;
                if (r->parent()) {
                    r->parent()->setHidden(false);
                    if (!search->text().isEmpty()) r->parent()->setExpanded(true);
                }
            }
        }
        count->setText(QString("%1 / %2").arg(n).arg(keys.size()));
        if (!table->currentItem() || table->currentItem()->isHidden()) table->setCurrentItem(first);
        selection();
    };
    auto rebuild=[&](const QString &focus) {
        QSignalBlocker block(table);
        const auto overview=scene::controlIndex(draft);
        QSet<QString> collapsed;
        for (auto it=rows.constBegin();it!=rows.constEnd();++it)
            if (it.value()->childCount()>0 && !it.value()->isExpanded()) collapsed.insert(it.key());
        table->clear();
        rows.clear();
        keys.clear();
        for (const auto &v : overview.value("properties").toArray()) {
            const auto info=v.toObject();
            const auto key=info.value("key").toString();
            const auto spec=info.value("definition").toObject();
            const auto type=spec.value("type").toString();
            const auto report=info.value("display").toObject();
            const auto state=report.contains("error") ? "条件待修复" :
                             !info.value("visible").toBool() ? "隐藏" :
                             report.value("state")=="always" ? "始终显示" : "显示";
            auto *cell=new QTreeWidgetItem(QStringList{info.value("label").toString(),kindName(type),key,state});
            if (auto *group=rows.value(info.value("group").toString())) group->addChild(cell);
            else table->addTopLevelItem(cell);
            cell->setData(0,Qt::UserRole,key);
            cell->setData(0,Qt::UserRole+1,info.value("visible").toBool());
            cell->setToolTip(0,cell->text(0).toHtmlEscaped());
            cell->setToolTip(2,key.toHtmlEscaped());
            cell->setToolTip(3,(ruleLabel(report)+"\n"+spec.value("condition").toString()+"\n"+
                                report.value("error").toString()).trimmed().toHtmlEscaped());
            if (type=="group") {
                auto bold=cell->font(0);
                bold.setBold(true);
                cell->setFont(0,bold);
            }
            rows.insert(key,cell);
            keys.append(key);
        }
        table->expandAll();
        for (const auto &key : std::as_const(collapsed)) if (rows.contains(key)) rows[key]->setExpanded(false);
        table->setCurrentItem(rows.value(focus));
        filter();
        if (auto *r=table->currentItem()) table->scrollToItem(r);
        const int warnings=overview.value("warnings").toInt();
        status(warnings ? QString("%1 个条件待修复，仍可查看这些属性").arg(warnings) :
               steps.isEmpty() ? QString("F8 修改默认值    Ctrl+Shift+B 绑定选中图层") :
               QString("待应用 %1 步    通过「导出项目」保存属性").arg(steps.size()));
    };
    auto submit=[&](const QJsonObject &step,bool fromRedo=false) {
        try {
            if (steps.size()>=256) throw pkg::Error("请先应用已编辑的内容");
            const auto name=step.value("key").toString();
            const auto position=keys.indexOf(name);
            auto next=steps;
            next.append(step);
            draft=scene::authorControls(controls,next,sceneRoot);
            steps=next;
            if (!fromRedo) future={};
            else future.removeLast();
            const auto sorted=scene::controlOrder(draft);
            rebuild(sorted.contains(name) ? name : sorted.value(qMin(position,sorted.size()-1)));
        } catch (const pkg::Error &e) { status("未应用    "+problem(QString::fromUtf8(e.what()))); }
    };
    auto open=[&](bool fresh){
        const auto op=editDefinition(&d,draft,fresh ? QString() : current(),sceneRoot);
        if (op) {
            if (fresh) { search->clear(); visible->setChecked(false); }
            submit(*op);
        }
    };
    QObject::connect(add,&QPushButton::clicked,&d,[&]{open(true);});
    QObject::connect(edit,&QPushButton::clicked,&d,[&]{open(false);});
    QObject::connect(table,&QTreeWidget::itemDoubleClicked,&d,[&]{if (edit->isEnabled()) open(false);});
    QObject::connect(remove,&QPushButton::clicked,&d,[&]{submit({{"op","remove"},{"key",current()}});});
    QObject::connect(up,&QPushButton::clicked,&d,[&]{submit({{"op","move"},{"key",current()},{"to",keys.indexOf(current())-1}});});
    QObject::connect(down,&QPushButton::clicked,&d,[&]{submit({{"op","move"},{"key",current()},{"to",keys.indexOf(current())+1}});});
    QObject::connect(undo,&QPushButton::clicked,&d,[&]{
        if (steps.isEmpty()) return;
        future.append(steps.takeAt(steps.size()-1));
        draft=steps.isEmpty() ? controls : scene::authorControls(controls,steps,sceneRoot);
        rebuild(future.last().toObject().value("key").toString());
    });
    QObject::connect(redo,&QPushButton::clicked,&d,[&]{if (!future.isEmpty()) submit(future.last().toObject(),true);});
    new QShortcut(QKeySequence::Undo,&d,[=]{if (!search->hasFocus()) undo->click();});
    new QShortcut(QKeySequence("Ctrl+Y"),&d,[=]{if (!search->hasFocus()) redo->click();});
    QObject::connect(search,&QLineEdit::textChanged,&d,filter);
    QObject::connect(visible,&QCheckBox::toggled,&d,filter);
    QObject::connect(table,&QTreeWidget::currentItemChanged,&d,selection);
    QObject::connect(actions,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    rebuild({});
    if (d.exec()!=QDialog::Accepted || draft==controls) return {};
    return steps;
}

std::optional<QJsonObject> bindProperty(QWidget *owner,const QJsonObject &controls,const QJsonObject &layer)
{
    const auto targets=scene::propertyTargets(layer);
    QDialog d(owner);
    prepare(d,"bindControl","绑定用户属性");
    d.setMinimumSize(560,368);
    d.resize(712,456);
    auto *body=new QVBoxLayout(&d);
    body->setContentsMargins(12,12,12,12);
    body->setSpacing(10);
    auto *heading=plainLabel();
    heading->setText(QString("图层 %1    %2").arg(layer.value("id").toInteger()).arg(layer.value("name").toString().simplified()));
    body->addWidget(heading);
    auto *list=new QTreeWidget;
    list->setObjectName("bindingTargets");
    list->setHeaderLabels({"图层属性","存档初值","当前绑定"});
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    list->setColumnWidth(1,140);
    list->setColumnWidth(2,172);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    body->addWidget(list,1);
    auto *pathLabel=plainLabel();
    body->addWidget(pathLabel);
    auto *form=new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto *controlsBox=new QComboBox;
    controlsBox->setObjectName("bindingKey");
    auto *option=new QComboBox;
    option->setObjectName("bindingOption");
    for (auto *box : {controlsBox,option}) {
        box->setMinimumContentsLength(16);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    }
    form->addRow("绑定到",controlsBox);
    form->addRow("满足此选项时开启",option);
    body->addLayout(form);
    auto *row=new QHBoxLayout;
    auto *info=plainLabel();
    row->addWidget(info,1);
    auto *actions=buttons(&d,"应用","applyBinding");
    row->addWidget(actions);
    body->addLayout(row);
    const auto index=scene::controlIndex(controls).value("properties").toArray();
    const QHash<QString,QString> labels{{"/alpha","不透明度"},{"/visible","可见"},{"/scale","缩放"},
        {"/color","颜色"},{"/text","文本"},{"/brightness","亮度"},{"/pointsize","字号"},
        {"/volume","音量"},{"/zoom","相机缩放"},{"/fov","视野角"},{"/backgroundcolor","背景色"},
        {"/backgroundbrightness","背景亮度"}};
    for (const auto &item : targets) {
        const auto target=item.toObject();
        const auto user=target.value("user");
        const auto link=user.isString() ? user.toString() : user.toObject().value("name").toString();
        const auto path=target.value("path").toString();
        auto title=labels.value(path);
        if (title.isEmpty() && path.startsWith("/effects/")) {
            const int i=path.section('/',2,2).toInt();
            const auto fx=layer.value("effects").toArray().at(i).toObject();
            auto name=fx.value("name").toString();
            if (name.isEmpty()) name=fx.value("file").toString().section('/',-2,-2);
            title=QString("%1  %2  ·  %3").arg(i+1).arg(name.simplified().left(28),
                        path.endsWith("/visible") ? "可见" : path.section('/',-1));
        }
        if (title.isEmpty() && path.contains("/scriptproperties/"))
            title=QString("脚本输入  ·  %1").arg(path.section('/',-1));
        if (title.isEmpty()) title=path.mid(1).replace('/',"  ·  ");
        const auto val=target.value("fallback");
        auto display=val.isBool() ? QString(val.toBool() ? "开" : "关") : val.toVariant().toString().simplified();
        if (target.value("implicit").toBool()) display+="  (默认)";
        auto *cell=new QTreeWidgetItem(list,{title,display.left(96),link.isEmpty() ? QString("—") : link});
        cell->setData(0,Qt::UserRole,target);
        cell->setToolTip(0,path.toHtmlEscaped());
        cell->setToolTip(1,display.toHtmlEscaped());
        cell->setToolTip(2,link.toHtmlEscaped());
    }
    auto current=[&]{return list->currentItem() ? list->currentItem()->data(0,Qt::UserRole).toJsonObject() : QJsonObject{};};
    auto chosen=[&]() -> QJsonValue {
        const auto key=controlsBox->currentData().toString();
        if (key.isEmpty()) return QJsonValue::Null;
        if (controls.value(key).toObject().value("type")=="combo")
            return QJsonObject{{"name",key},{"condition",option->currentData().toString()}};
        return key;
    };
    auto changed=[&] {
        const auto row=current();
        const auto link=chosen();
        const auto previous=row.value("user");
        actions->button(QDialogButtonBox::Ok)->setEnabled(!row.isEmpty() && !controlsBox->currentData().isNull() &&
            previous!=link && !(previous.isUndefined() && link.isNull()));
        const bool controlled=row.value("script").toBool() || row.value("animation").toBool();
        info->setText(controlled ? "已有脚本或动画，实际结果由原生播放器决定" :
            controlsBox->count()<2 ? "没有合适的属性。Ctrl+F8 创建"+kindName(row.value("type").toString()) :
            "绑定和解除绑定都会保留存档初值");
        info->setToolTip(info->text().toHtmlEscaped());
    };
    auto switchChoice=[&] {
        const auto spec=controls.value(controlsBox->currentData().toString()).toObject();
        const bool combo=spec.value("type")=="combo";
        form->setRowVisible(option,combo);
        option->clear();
        if (combo) {
            const auto condition=current().value("user").toObject().value("condition").toString();
            for (const auto &v : spec.value("options").toArray()) {
                const auto entry=v.toObject();
                const auto value=entry.value("value").toVariant().toString();
                option->addItem(entry.value("label").toString()+"    ("+value+")",value);
                if (condition==value) option->setCurrentIndex(option->count()-1);
            }
        }
        changed();
    };
    QObject::connect(list,&QTreeWidget::currentItemChanged,&d,[&] {
        const auto row=current();
        const auto user=row.value("user");
        const auto key=user.isString() ? user.toString() : user.toObject().value("name").toString();
        pathLabel->setText(row.value("path").toString());
        pathLabel->setToolTip(pathLabel->text().toHtmlEscaped());
        QSignalBlocker block(controlsBox);
        controlsBox->clear();
        controlsBox->addItem("不绑定",QStringLiteral(""));
        for (const auto &v : index) {
            const auto item=v.toObject();
            const auto type=item.value("definition").toObject().value("type").toString();
            if (!item.value("editable").toBool() || (type!=row.value("type").toString() &&
                !(type=="combo" && row.value("type")=="bool"))) continue;
            const auto name=item.value("key").toString();
            controlsBox->addItem(item.value("label").toString()+"    ("+name+")",name);
            if (name==key) controlsBox->setCurrentIndex(controlsBox->count()-1);
        }
        if (!key.isEmpty() && controlsBox->currentIndex()==0) {
            controlsBox->addItem("原绑定未解析    "+key);
            controlsBox->setCurrentIndex(controlsBox->count()-1);
        }
        switchChoice();
    });
    QObject::connect(controlsBox,&QComboBox::currentIndexChanged,&d,switchChoice);
    QObject::connect(option,&QComboBox::currentIndexChanged,&d,changed);
    QObject::connect(actions,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    list->setCurrentItem(list->topLevelItem(0));
    if (d.exec()!=QDialog::Accepted || current().isEmpty()) return {};
    return QJsonObject{{"path",current().value("path")},{"user",chosen()}};
}
} // namespace wpe::gui
