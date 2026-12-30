// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "particledialog.h"
#include "theme.h"
#include "scene/particles.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStyle>
#include <algorithm>
#include <utility>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace wpe::gui {
namespace {
namespace particles=scene::particles;
using Obj=QJsonObject;
using Arr=QJsonArray;
using Item=QTreeWidgetItem;

QLabel *plain(const QString &s={},const char *style="")
{
    auto *label=new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setText(s);
    label->setObjectName(style);
    return label;
}

QPushButton *action(const QString &s,const char *key,const QString &hint={})
{
    auto *b=button(s,key,hint);
    b->setAutoDefault(false);
    return b;
}

QString valueString(const QJsonValue &v)
{
    if (v.isDouble()) return QString::number(v.toDouble(),'g',15);
    if (v.isString()) return v.toString();
    if (v.isBool()) return v.toBool() ? "开启" : "关闭";
    return {};
}

struct Location {
    QString path,section;
    int index=-1;
    bool matches(const Location &other) const {
        return path==other.path && section==other.section && index==other.index;
    }
    Obj step(const QString &op) const {
        Obj cmd{{"op",op},{"section",section},{"node",path}};
        if (index>=0) cmd.insert("index",index);
        return cmd;
    }
};

struct Input {
    Obj spec;
    QLineEdit *text=nullptr;
    QCheckBox *check=nullptr;
    QComboBox *choice=nullptr;
    bool changed() const {
        if (!spec["writable"].toBool()) return false;
        const auto v=spec.value("value");
        if (choice) return choice->currentData().isValid() &&
                           choice->currentData().toInt()!=v.toInt(-1);
        if (check) return check->checkState()!=Qt::PartiallyChecked &&
            (!v.isBool() || v.toBool()!=check->isChecked());
        return text && text->text()!=valueString(v);
    }
};

const QStringList sections{"emitter","initializer","operator","renderer"};
const QStringList parts=sections+QStringList{"controlpoint","children"};

class Editor final : public QDialog {
public:
    Editor(QWidget *owner,const QString &name,const Obj &data);
    Arr resultSteps() const {return steps;}
private:
    const Obj initial;
    Obj current;
    Arr steps;
    QList<Obj> redoSteps;
    Location location;
    QList<Input> inputs;
    QTreeWidget *tree;
    QScrollArea *scroll;
    QWidget *elements;
    QComboBox *choices;
    QLabel *heading,*path,*hint,*note;
    QPushButton *add,*replace,*up,*down,*duplicate,*remove,*undo,*redo,*apply,*reset;
    QHash<QString,Obj> systems;
    bool populating=false;
    Obj definition() const {return systems.value(location.path).value("definition").toObject();}
    void rebuild(Location wanted);
    void showForm();
    void refresh();
    void history(bool forward);
    void perform(const QString &op,int delta=0);
    void error(const QString &reason);
    bool pending() const;
    bool flush();
    bool append(const Obj &cmd);
};

Editor::Editor(QWidget *owner,const QString &name,const Obj &data)
    : QDialog(owner),initial(data),current(data)
{
    setWindowTitle("粒子系统");
    setObjectName("particleDialog");
    setProperty("authoring",true);
    setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    if (owner->window()->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        setAttribute(Qt::WA_DontShowOnScreen);
    resize(912,592);
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(12,10,12,10);
    layout->setSpacing(8);
    auto *top=new QHBoxLayout;
    auto *layer=plain("图层 "+QString::number(initial.value("id").toInteger())+"    "+name);
    layer->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layer->setToolTip(name.toHtmlEscaped());
    top->addWidget(layer,1);
    undo=action("撤销","particleUndo","撤销草稿修改    Ctrl+Z");
    redo=action("重做","particleRedo","重做草稿修改    Ctrl+Y");
    top->addWidget(undo);
    top->addWidget(redo);
    layout->addLayout(top);
    auto *split=new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(8);
    tree=new QTreeWidget;
    tree->setObjectName("particleTree");
    tree->setHeaderLabels({"系统与组件"});
    tree->setUniformRowHeights(true);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setTextElideMode(Qt::ElideMiddle);
    tree->setIndentation(15);
    tree->setMinimumWidth(218);
    split->addWidget(tree);
    auto *right=new QWidget;
    auto *details=new QVBoxLayout(right);
    details->setContentsMargins(7,1,2,0);
    details->setSpacing(7);
    heading=plain();
    heading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    path=plain({},"muted");
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(heading);
    details->addWidget(path);
    elements=new QWidget;
    auto *tools=new QHBoxLayout(elements);
    tools->setContentsMargins(0,0,0,0);
    tools->setSpacing(4);
    choices=new QComboBox;
    choices->setObjectName("particlePresets");
    choices->setAccessibleName("所选类别中的原生组件");
    choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choices->setMinimumContentsLength(6);
    tools->addWidget(choices,1);
    add=action("添加","particleAdd","在本类末尾添加所选组件");
    replace=action("替换","particleReplace","用所选模板替换当前项，保留组件编号");
    duplicate=action("复制","particleDuplicate","在当前项后复制并分配新编号");
    up=action("↑","particleUp","上移组件");
    down=action("↓","particleDown","下移组件");
    remove=action("移除","particleRemove","移除当前组件");
    for (auto *b : {add,replace,duplicate,up,down,remove}) tools->addWidget(b);
    details->addWidget(elements);
    scroll=new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(362);
    details->addWidget(scroll,1);
    auto *feedback=new QHBoxLayout;
    hint=plain({},"muted");
    hint->setWordWrap(true);
    hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    feedback->addWidget(hint,1);
    reset=action("还原本页","particleReset","清除当前页尚未确认的输入");
    feedback->addWidget(reset);
    details->addLayout(feedback);
    split->addWidget(right);
    split->setSizes({250,632});
    split->setStretchFactor(0,0);
    split->setStretchFactor(1,1);
    layout->addWidget(split,1);
    auto *bottom=new QHBoxLayout;
    note=plain({},"muted");
    note->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    note->setWordWrap(true);
    bottom->addWidget(note,1);
    apply=action("应用","particleApply","将全部修改作为一次操作写入当前图层    Ctrl+Enter");
    auto *cancel=action("取消","particleCancel");
    bottom->addWidget(apply);
    bottom->addWidget(cancel);
    layout->addLayout(bottom);
    connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
    connect(apply,&QPushButton::clicked,this,[this] {
        if (flush() && current.value("changed").toBool()) accept();
    });
    connect(undo,&QPushButton::clicked,this,[this]{history(false);});
    connect(redo,&QPushButton::clicked,this,[this]{history(true);});
    connect(reset,&QPushButton::clicked,this,[this]{showForm();});
    new QShortcut(QKeySequence::Undo,this,[this]{history(false);});
    new QShortcut(QKeySequence("Ctrl+Y"),this,[this]{history(true);});
    new QShortcut(QKeySequence("Ctrl+Return"),this,[this]{apply->click();});
    connect(add,&QPushButton::clicked,this,[this]{perform("add");});
    connect(replace,&QPushButton::clicked,this,[this]{perform("replace");});
    connect(duplicate,&QPushButton::clicked,this,[this]{perform("duplicate");});
    connect(up,&QPushButton::clicked,this,[this]{perform("move",-1);});
    connect(down,&QPushButton::clicked,this,[this]{perform("move",1);});
    connect(remove,&QPushButton::clicked,this,[this]{perform("remove");});
    connect(tree,&QTreeWidget::currentItemChanged,this,[this](Item *item,Item *old){
        if (populating || !item) return;
        if (!flush()) {
            const QSignalBlocker block(tree);
            tree->setCurrentItem(old);
            return;
        }
        location={item->data(0,Qt::UserRole).toString(),item->data(0,Qt::UserRole+1).toString(),
                  item->data(0,Qt::UserRole+2).toInt()};
        showForm();
    });
    rebuild({{},"emitter",0});
}

void Editor::rebuild(Location wanted)
{
    populating=true;
    QHash<QString,bool> expanded;
    for (QTreeWidgetItemIterator it(tree);*it;++it)
        expanded.insert((*it)->data(0,Qt::UserRole+3).toString(),(*it)->isExpanded());
    const int y=tree->verticalScrollBar()->value();
    tree->clear();
    systems.clear();
    Item *target=nullptr,*fallback=nullptr;
    auto make=[&](Item *parent,const QString &title,Location loc,bool expand=false) {
        auto *item=parent ? new Item(parent) : new Item(tree);
        item->setText(0,title);
        item->setToolTip(0,title.toHtmlEscaped());
        const QString token=loc.path+"|"+loc.section+"|"+QString::number(loc.index);
        item->setData(0,Qt::UserRole,loc.path);
        item->setData(0,Qt::UserRole+1,loc.section);
        item->setData(0,Qt::UserRole+2,loc.index);
        item->setData(0,Qt::UserRole+3,token);
        item->setExpanded(expanded.value(token,expand));
        if (loc.matches(wanted)) target=item;
        if (loc.path==wanted.path && loc.section==wanted.section && loc.index<0) fallback=item;
        return item;
    };
    make(nullptr,"图层实例",{{},"instance"});
    QHash<QString,Item *> links;
    auto *top=make(nullptr,"粒子系统",{{},"system"},true);
    for (const auto &v : current.value("nodes").toArray()) {
        const auto item=v.toObject();
        const auto key=item.value("node").toString();
        systems.insert(key,item);
        const auto p=item.value("definition").toObject();
        auto *system=key.isEmpty() ? top : make(links.value(key),"系统参数",{key,"system"});
        for (const auto &section : parts) {
            const auto rows=p.value(section).toArray();
            const int count=section=="controlpoint" ? 8 : int(rows.size());
            if (!count && section=="children") continue;
            const auto title=particles::label(section)+"    "+QString::number(count);
            auto *group=make(system,title,{key,section},sections.contains(section) && key.isEmpty());
            for (int i=0;i<count;++i) {
                const auto row=rows.at(i).toObject();
                const auto kind=row.value("name").toString();
                QString text=QString::number(i+1)+"   "+particles::label(kind);
                if (section=="children") text=QString::number(i+1)+"   "+QFileInfo(kind).completeBaseName();
                if (section=="controlpoint") text=i==0 ? "0   原点" : QString("控制点 %1").arg(i);
                auto *child=make(group,text,{key,section,i});
                if (!kind.isEmpty()) child->setToolTip(0,kind.toHtmlEscaped());
                if (section=="children") links.insert((key.isEmpty() ? QString() : key+"/")+QString::number(i),child);
            }
        }
    }
    if (!target) target=fallback ? fallback : top;
    for (auto *parent=target->parent();parent;parent=parent->parent()) parent->setExpanded(true);
    tree->setCurrentItem(target);
    location={target->data(0,Qt::UserRole).toString(),target->data(0,Qt::UserRole+1).toString(),
              target->data(0,Qt::UserRole+2).toInt()};
    tree->verticalScrollBar()->setValue(y);
    tree->scrollToItem(target);
    populating=false;
    showForm();
}

void Editor::showForm()
{
    inputs.clear();
    auto *old=scroll->takeWidget();
    if (old) {
        old->hide();
        old->setParent(nullptr);
        old->deleteLater();
    }
    auto *page=new QWidget;
    auto *form=new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(0,5,4,8);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(6);
    const auto section=location.section;
    const auto def=definition();
    const auto list=def.value(section).toArray();
    const bool element=sections.contains(section), indexed=location.index>=0;
    const bool group=!indexed && (element || section=="children" || section=="controlpoint");
    const auto row=list.at(location.index).toObject();
    const auto name=row.value("name").toString();
    auto title=particles::label(section);
    if (indexed) title+="  "+QString::number(location.index+(section=="controlpoint" ? 0 : 1));
    if (element && indexed) title+="    "+particles::label(name)+"   "+name;
    heading->setText(title);
    auto source=systems.value(location.path);
    auto file=source.value("file").toString();
    if (section=="children" && indexed) file=name;
    auto display=section=="instance" ? QString("仅作用于图层 %1，保留属性和脚本绑定").arg(current["id"].toInteger())
                : (source.value("source")=="engine" ? "资产库    " : "工程    ")+file;
    path->setText(path->fontMetrics().elidedText(display,Qt::ElideMiddle,qMax(345,scroll->width()-5)));
    path->setToolTip(display.toHtmlEscaped());
    elements->setVisible(element);
    choices->clear();
    for (const auto &v : current.value("templates").toArray()) {
        auto item=v.toObject();
        if (item.value("section")!=section) continue;
        const auto type=item["name"].toString();
        choices->addItem(item["title"].toString(),type);
        choices->setItemData(choices->count()-1,(type+"\n"+item["source"].toString()).toHtmlEscaped(),Qt::ToolTipRole);
    }
    choices->setEnabled(choices->count());
    if (!choices->count()) choices->addItem("未找到模板");
    if (choices->findData(name)>=0) choices->setCurrentIndex(choices->findData(name));
    add->setEnabled(choices->isEnabled() && (section!="renderer" || list.isEmpty()));
    replace->setEnabled(choices->isEnabled() && indexed);
    duplicate->setEnabled(indexed && section!="renderer");
    up->setEnabled(location.index>0);
    down->setEnabled(indexed && location.index+1<list.size());
    remove->setEnabled(indexed && !(section=="emitter" && list.size()==1));
    const auto schema=group ? Obj() : particles::fields(current,location.path,section,location.index);
    bool controlled=false;
    for (const auto &entry : schema.value("parameters").toArray()) {
        const auto spec=entry.toObject();
        const auto key=spec.value("key").toString();
        const auto val=spec.value("value");
        const auto kind=spec.value("kind").toString();
        const bool bound=spec.contains("binding");
        controlled|=bound;
        const auto title=spec.value("label").toString()+(bound ? "  ↗" : "");
        auto *label=plain(title);
        const QString tip=key+(kind=="boolean" ? "" : QString("    %1 至 %2").arg(spec["min"].toDouble()).arg(spec["max"].toDouble()));
        label->setToolTip(tip);
        auto *groupBox=new QWidget;
        auto *box=new QHBoxLayout(groupBox);
        box->setContentsMargins(0,0,0,0);
        box->setSpacing(8);
        Input input{spec};
        QWidget *widget;
        if (const auto items=spec["choices"].toArray(); !items.isEmpty()) {
            auto *combo=new QComboBox;
            for (int i=0;i<items.size();++i) combo->addItem(items[i].toString(),i);
            const auto option=val.toInt(-1);
            if (option<0 || option>=items.size()) {
                combo->insertItem(0,val.isUndefined() ? "默认" : "保留原值    "+valueString(val));
                combo->setCurrentIndex(0);
            } else combo->setCurrentIndex(option);
            connect(combo,&QComboBox::currentIndexChanged,this,[this]{refresh();});
            input.choice=combo;
            widget=combo;
        } else if (kind=="boolean") {
            auto *check=new QCheckBox;
            check->setCheckState(val.isUndefined() ? Qt::PartiallyChecked : val.toBool() ? Qt::Checked : Qt::Unchecked);
            connect(check,&QCheckBox::clicked,this,[this,check]{check->setTristate(false);refresh();});
            input.check=check;
            widget=check;
        } else {
            auto *line=new QLineEdit(valueString(val));
            line->setPlaceholderText(kind=="vec3" ? "X   Y   Z" : kind=="vec2" ? "X   Y" : "默认");
            line->setAlignment(kind.startsWith("vec") ? Qt::AlignLeft : Qt::AlignRight);
            line->setMaxLength(qMax<qsizetype>(160,line->text().size()));
            connect(line,&QLineEdit::textChanged,this,[this]{refresh();});
            connect(line,&QLineEdit::returnPressed,this,[this]{
                if (flush()) refresh();
            });
            input.text=line;
            widget=line;
        }
        inputs.append(input);
        widget->setEnabled(spec["writable"].toBool());
        widget->setObjectName("particleValue_"+key);
        widget->setAccessibleName(title);
        widget->setToolTip(tip);
        label->setBuddy(widget);
        box->addWidget(widget,1);
        auto *code=plain(key,"muted");
        code->setToolTip(key);
        code->setFixedWidth(126);
        code->setText(code->fontMetrics().elidedText(key,Qt::ElideRight,124));
        box->addWidget(code);
        form->addRow(label,groupBox);
    }
    if (group) {
        auto *tips=plain(element && list.isEmpty() ? "此处没有显式组件。可从上方选择资产库模板来添加。" :
                         "在左侧选择具体条目以编辑。");
        tips->setWordWrap(true);
        form->addRow(tips);
    } else if (inputs.isEmpty()) {
        auto *tips=plain(section=="controlpoint" ? "0 号点是系统原点，保留工程内的原始标志。可编辑 1 至 7 号点。" :
                         "此组件暂时没有可编辑参数，原始内容会保留。");
        tips->setWordWrap(true);
        form->addRow(tips);
    }
    if (section=="system") {
        auto *material=plain(def.value("material").toString(),"muted");
        material->setTextInteractionFlags(Qt::TextSelectableByMouse);
        material->setWordWrap(true);
        form->addRow("材质",material);
    }
    scroll->setWidget(page);
    scroll->verticalScrollBar()->setValue(0);
    QString helpText="回车确认本页，切换条目时自动保留修改。";
    if (element && !choices->isEnabled()) helpText="在资源菜单指定资产目录后可添加模板。";
    if (section=="controlpoint") helpText="偏移按 X、Y、Z 输入，分量用空格分隔。";
    if (controlled) helpText="↗ 表示受绑定控制，仅修改存档值。";
    if (section=="instance" && !schema.value("writable").toBool()) helpText="无法安全修改此实例的覆盖数据。";
    hint->setText(helpText);
    refresh();
}

bool Editor::pending() const
{
    return std::any_of(inputs.cbegin(),inputs.cend(),[](const Input &f){return f.changed();});
}

void Editor::refresh()
{
    const bool dirty=pending();
    reset->setEnabled(dirty);
    undo->setEnabled(dirty || !steps.isEmpty());
    redo->setEnabled(!dirty && !redoSteps.isEmpty());
    apply->setEnabled((dirty || current["changed"].toBool()) && !current["locked"].toBool());
    const auto check=initial.value("particleCheck").toObject();
    if (!check["ready"].toBool()) {
        error("预览受限    "+check["reason"].toString()+"    "+check["path"].toString());
        return;
    }
    note->setObjectName("muted");
    note->setText((steps.isEmpty() ? QString() : QString("草稿 %1 步    ").arg(steps.size()))+
                  "只修改当前图层，整次应用可撤销。");
    note->setToolTip({});
    note->style()->polish(note);
}

void Editor::error(const QString &reason)
{
    note->setObjectName("particleError");
    note->setToolTip(reason.toHtmlEscaped());
    note->setText(reason.left(150));
    note->style()->polish(note);
}

bool Editor::append(const Obj &cmd)
{
    try {
        auto next=steps;
        next.append(cmd);
        const auto updated=particles::preview(initial,next);
        if (current["nodes"]==updated["nodes"] && current["instance"]==updated["instance"]) return true;
        current=updated;
        steps=next;
        redoSteps.clear();
        for (const auto &item : current.value("nodes").toArray()) {
            const auto obj=item.toObject();
            systems.insert(obj.value("node").toString(),obj);
        }
        return true;
    } catch (const pkg::Error &e) {
        const auto reason=QString::fromUtf8(e.what());
        if (reason.contains("cannot exceed")) error("下限不能超过上限    "+reason);
        else if (reason.contains("Audio bounds")) error("音量上限必须高于下限，范围为 0 到 1。");
        else if (reason.contains("lifetime initializer")) error("请至少保留一个生命周期初始化器。");
        else if (reason.contains("control point flags")) error("该控制点使用了其他模式，不能同时启用指针跟随。");
        else error("未应用    "+reason);
        return false;
    }
}

bool Editor::flush()
{
    Obj changed;
    for (const auto &field : std::as_const(inputs)) {
        if (!field.changed()) continue;
        const auto spec=field.spec;
        const auto key=spec.value("key").toString();
        if (field.choice) {
            changed.insert(key,field.choice->currentData().toInt());
            continue;
        }
        if (field.check) {
            changed.insert(key,field.check->isChecked());
            continue;
        }
        auto *line=field.text;
        const auto value=line->text().simplified();
        const auto kind=spec.value("kind").toString();
        const int n=kind=="vec3" ? 3 : kind=="vec2" ? 2 : 1;
        const auto parts=value.split(' ');
        double scalar=0;
        bool ok=parts.size()==n;
        for (const auto &part : parts) {
            if (!ok) break;
            scalar=part.toDouble(&ok);
            ok=ok && std::isfinite(scalar) && scalar>=spec["min"].toDouble() && scalar<=spec["max"].toDouble() &&
                (kind!="integer" || scalar==std::trunc(scalar));
        }
        if (!ok) {
            error(spec["label"].toString()+QString("    请输入 %1 个 %2 到 %3 之间的%4").arg(n)
                  .arg(spec["min"].toDouble()).arg(spec["max"].toDouble()).arg(kind=="integer" ? "整数" : "数值"));
            line->setFocus();
            line->selectAll();
            return false;
        }
        changed.insert(key,n>1 ? QJsonValue(value) : QJsonValue(scalar));
    }
    if (changed.isEmpty()) return true;
    auto cmd=location.step("set");
    cmd.insert("values",changed);
    if (!append(cmd)) return false;
    for (auto &field : inputs) {
        const auto key=field.spec["key"].toString();
        if (!changed.contains(key)) continue;
        field.spec.insert("value",changed.value(key));
        if (field.text) {
            const QSignalBlocker block(field.text);
            field.text->setText(valueString(changed.value(key)));
        }
    }
    refresh();
    return true;
}

void Editor::history(bool forward)
{
    if (pending()) {
        if (!forward) showForm();
        return;
    }
    if (forward ? redoSteps.isEmpty() : steps.isEmpty()) return;
    if (forward) steps.append(redoSteps.takeLast());
    else redoSteps.append(steps.takeAt(steps.size()-1).toObject());
    current=steps.isEmpty() ? initial : particles::preview(initial,steps);
    rebuild(location);
}

void Editor::perform(const QString &op,int delta)
{
    if (!flush()) return;
    auto loc=location;
    auto cmd=loc.step(op);
    const int size=definition().value(loc.section).toArray().size();
    if (op=="replace" || op=="add") cmd.insert("name",choices->currentData().toString());
    if (op=="add") {
        cmd.remove("index");
        loc.index=size;
    } else if (op=="move") {
        loc.index+=delta;
        cmd.insert("to",loc.index);
    } else if (op=="duplicate") ++loc.index;
    else if (op=="remove") loc.index=qMin(loc.index,size-2);
    if (append(cmd)) rebuild(loc);
}
} // namespace

std::optional<QJsonArray> editParticles(QWidget *parent,const QString &name,const QJsonObject &snapshot)
{
    Editor dialog(parent,name,snapshot);
    if (dialog.exec()!=QDialog::Accepted) return std::nullopt;
    return dialog.resultSteps();
}
} // namespace wpe::gui
