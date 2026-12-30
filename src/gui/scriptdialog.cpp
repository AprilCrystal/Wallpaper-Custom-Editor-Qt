// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scriptdialog.h"
#include "scripttext.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTextBlock>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace wpe::gui {
namespace {
using pkg::Error;
namespace script=scene::script;

QLabel *note()
{
    auto *l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}

QPushButton *action(const QString &text,const QString &key,const QString &tip={})
{
    auto *button=new QPushButton(text);
    button->setObjectName(key);
    button->setAutoDefault(false);
    button->setToolTip(tip);
    return button;
}

void configure(QDialog &dialog,const QString &name,const QString &title)
{
    dialog.setObjectName(name);
    dialog.setWindowTitle(title);
    dialog.setProperty("authoring",true);
    const auto *owner=dialog.parentWidget();
    if (owner->window()->testAttribute(Qt::WA_DontShowOnScreen) ||
        qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        dialog.setAttribute(Qt::WA_DontShowOnScreen);
}

QString fieldName(const QString &path)
{
    static const QHash<QString,QString> names{
        {"/origin","位置"},{"/scale","缩放"},{"/angles","旋转"},{"/visible","可见"},
        {"/alpha","不透明度"},{"/color","颜色"},{"/brightness","亮度"},{"/text","文本"},{"/pointsize","字号"},
        {"/maxwidth","最大宽度"},{"/parallaxDepth","视差深度"},{"/zoom","相机缩放"},{"/fov","视野角"},
        {"/volume","音量"},{"/backgroundcolor","背景色"},{"/backgroundbrightness","背景亮度"}};
    if (names.contains(path)) return names.value(path);
    const auto keys=scene::json::splitPointer(path);
    if (keys.isEmpty()) return path;
    auto name=keys.last();
    if (keys.size()>=2 && keys.first()=="effects")
        return QString("效果 %1  ·  %2").arg(keys[1].toInt()+1).arg(name=="visible" ? QString("启用") : name);
    if (keys.first()=="instanceoverride") return "粒子  ·  "+name;
    if (keys.size()>=2 && keys.first()=="animationlayers") return QString("动画 %1  ·  %2").arg(keys[1].toInt()+1).arg(name);
    return name;
}

QString show(const QJsonValue &v)
{
    if (v.isBool()) return v.toBool() ? "true" : "false";
    if (v.isDouble()) return QString::number(v.toDouble(),'g',16);
    return v.toString();
}

class DraftDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool dirty=false;
    bool discard()
    {
        if (!dirty) return true;
        return QMessageBox::question(this,"放弃脚本修改","脚本或输入参数尚未应用。放弃本次修改？",
            QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard;
    }
    void reject() override { if (discard()) QDialog::reject(); }
};

std::optional<QJsonObject> editInputs(QWidget *parent,const QJsonObject &inputs,const QJsonObject &pending)
{
    QDialog d(parent);
    configure(d,"scriptInputs","脚本输入");
    d.resize(595,376);
    auto *body=new QVBoxLayout(&d);
    auto *table=new QTreeWidget;
    table->setObjectName("scriptInputList");
    table->setHeaderLabels({"输入参数","存档值","用户绑定"});
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->header()->setStretchLastSection(false);
    table->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    table->setColumnWidth(1,185);
    table->setColumnWidth(2,136);
    body->addWidget(table,1);
    const auto values=script::applyInputs(inputs,pending);
    for (auto i=values.constBegin();i!=values.constEnd();++i) {
        const auto key=i.key();
        const auto user=i.value().toObject().value("user");
        const auto v=plain(i.value());
        const auto bound=user.isString() ? user.toString() : user.toObject().value("name").toString();
        auto *row=new QTreeWidgetItem(table,{key,show(v),bound});
        row->setData(0,Qt::UserRole,key);
        row->setToolTip(0,key.toHtmlEscaped());
        row->setToolTip(2,bound.toHtmlEscaped());
        if (v.isBool()) {
            auto *choice=new QComboBox;
            choice->addItems({"关","开"});
            choice->setCurrentIndex(v.toBool());
            table->setItemWidget(row,1,choice);
        } else if (v.isDouble() || v.isString()) {
            auto *input=new QLineEdit(show(v));
            input->setObjectName("scriptValue_"+key);
            input->setReadOnly(input->text().size()>16384 || input->text().contains('\n'));
            input->setCursorPosition(0);
            table->setItemWidget(row,1,input);
        }
    }
    auto *status=note();
    status->setText("保留已有绑定。实际值由播放器、绑定和脚本共同决定。");
    body->addWidget(status);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    body->addWidget(buttons);
    buttons->button(QDialogButtonBox::Ok)->setText("确定");
    buttons->button(QDialogButtonBox::Ok)->setObjectName("applyInputs");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    QJsonObject changes;
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,[&] {
        changes={};
        for (int i=0;i<table->topLevelItemCount();++i) {
            auto *row=table->topLevelItem(i);
            const auto key=row->data(0,Qt::UserRole).toString();
            const auto old=plain(inputs.value(key));
            auto v=plain(values.value(key));
            auto *item=table->itemWidget(row,1);
            if (auto *choice=qobject_cast<QComboBox *>(item)) v=bool(choice->currentIndex());
            if (auto *field=qobject_cast<QLineEdit *>(item);field && !field->isReadOnly() && field->text()!=show(v)) {
                if (old.isDouble()) {
                    bool ok=false;
                    const double n=field->text().toDouble(&ok);
                    if (!ok || !std::isfinite(n)) {
                        status->setText("请为 "+key+" 输入有效数字");
                        field->setFocus();
                        return;
                    }
                    v=n;
                } else v=field->text();
            }
            if (old!=v) changes.insert(key,v);
        }
        try { script::applyInputs(inputs,changes); }
        catch (const Error &e) {
            status->setText("输入类型或向量长度不匹配，请核对原值");
            status->setToolTip(QString::fromUtf8(e.what()).toHtmlEscaped());
            return;
        }
        d.accept();
    });
    if (d.exec()!=QDialog::Accepted) return {};
    return changes;
}

class FindBar final : public QWidget {
public:
    explicit FindBar(ScriptText *text) : editor(text)
    {
        auto *body=new QVBoxLayout(this);
        body->setContentsMargins(0,0,0,0);
        body->setSpacing(5);
        auto *row=new QHBoxLayout;
        term=new QLineEdit;
        term->setObjectName("scriptQuery");
        term->setPlaceholderText("查找    Enter 下一处");
        exact=new QCheckBox("区分大小写");
        word=new QCheckBox("全字");
        hits=new QLabel;
        auto *previous=action("上一处","scriptPrevious","Shift+F3");
        auto *next=action("下一处","scriptNext","F3");
        auto *close=action("收起","scriptHideFind","Esc");
        row->addWidget(term,1);
        row->addWidget(exact);
        row->addWidget(word);
        row->addWidget(previous);
        row->addWidget(next);
        row->addWidget(close);
        body->addLayout(row);
        auto *replacements=new QHBoxLayout;
        swap=new QLineEdit;
        swap->setObjectName("scriptReplacement");
        swap->setPlaceholderText("替换为");
        replace=action("替换","scriptReplace");
        all=action("全部替换","scriptReplaceAll");
        replacements->addWidget(swap,1);
        replacements->addWidget(hits);
        replacements->addWidget(replace);
        replacements->addWidget(all);
        body->addLayout(replacements);
        connect(close,&QPushButton::clicked,this,[this]{hide(); editor->setFocus();});
        connect(previous,&QPushButton::clicked,this,[this]{step(true);});
        connect(next,&QPushButton::clicked,this,[this]{step(false);});
        connect(term,&QLineEdit::returnPressed,this,[this]{step(false);});
        connect(swap,&QLineEdit::returnPressed,this,[this]{replace->click();});
        connect(replace,&QPushButton::clicked,this,[this]{substitute(false);});
        connect(all,&QPushButton::clicked,this,[this]{substitute(true);});
        connect(term,&QLineEdit::textChanged,this,[this]{refresh();});
        connect(exact,&QCheckBox::toggled,this,[this]{refresh();});
        connect(word,&QCheckBox::toggled,this,[this]{refresh();});
        hide();
    }
    void reveal(bool changing)
    {
        const auto selected=editor->textCursor().selectedText();
        if (!selected.isEmpty() && selected.size()<1024 && !selected.contains(QChar::ParagraphSeparator))
            term->setText(selected);
        show();
        refresh();
        auto *field=changing && !term->text().isEmpty() ? swap : term;
        field->setFocus();
        field->selectAll();
    }
    void step(bool back)
    {
        if (term->text().isEmpty()) {reveal(false); return;}
        const auto locations=refresh();
        if (locations.isEmpty()) return;
        const auto cursor=editor->textCursor();
        int n=back ? locations.size()-1 : 0;
        for (int i=0;i<locations.size();++i) {
            const auto index=back ? locations.size()-1-i : i;
            const auto row=locations.at(index).toObject();
            const auto pos=row.value("start").toInt();
            if (back ? pos+term->text().size()<=cursor.selectionStart() : pos>=cursor.selectionEnd()) {n=index; break;}
        }
        const auto row=locations[n].toObject();
        editor->locate(row.value("start").toInt(),row.value("length").toInt());
        hits->setText(QString("%1 / %2").arg(n+1).arg(locations.size()));
    }
    QJsonArray refresh()
    {
        QJsonArray matches;
        if (term->text().isEmpty()) hits->clear();
        else try {
            matches=result().value("matches").toArray();
            hits->setText(QString("%1 处").arg(matches.size()));
        } catch (const Error &) { hits->setText("请缩小范围"); }
        all->setEnabled(!matches.isEmpty() && !editor->isReadOnly());
        replace->setEnabled(all->isEnabled());
        return matches;
    }
private:
    QJsonObject result(QJsonValue value=QJsonValue::Undefined) const
    {
        return script::find(editor->source(),term->text(),exact->isChecked() ? Qt::CaseSensitive :
                            Qt::CaseInsensitive,word->isChecked(),value);
    }
    void substitute(bool many)
    {
        if (editor->isReadOnly() || term->text().isEmpty()) return;
        auto c=editor->textCursor();
        if (many) {
            try {
                const auto text=result(swap->text());
                if (!text.value("count").toInt()) return;
                c.select(QTextCursor::Document);
                c.insertText(text.value("source").toString());
            } catch (const Error &) {hits->setText("替换超出限制");return;}
        } else {
            bool match=false;
            for (const auto &v : refresh())
                if (v.toObject().value("start").toInt()==c.selectionStart() &&
                    c.selectionEnd()-c.selectionStart()==term->text().size()) { match=true; break; }
            if (match) c.insertText(swap->text());
            step(false);
        }
        refresh();
    }
    ScriptText *editor;
    QLineEdit *term,*swap;
    QLabel *hits;
    QCheckBox *exact,*word;
    QPushButton *replace,*all;
};
} // namespace

std::optional<QJsonObject> editScript(QWidget *owner,const Layout &layout,const QJsonObject &projectControls,
                                      scene::ObjectId selected,const QString &installation,bool playing,bool dark,
                                      const WatchHost &host)
{
    DraftDialog d(owner);
    configure(d,"scriptEditor","SceneScript 编辑器");
    d.resize(1030,605);
    d.setMinimumSize(820,480);
    d.setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    auto *body=new QVBoxLayout(&d);
    body->setContentsMargins(12,12,12,12);
    body->setSpacing(9);
    auto *splitter=new QSplitter;
    splitter->setChildrenCollapsible(false);
    auto pane=[&]() {
        auto *widget=new QWidget;
        splitter->addWidget(widget);
        auto *box=new QVBoxLayout(widget);
        box->setContentsMargins(0,0,0,0);
        box->setSpacing(7);
        return box;
    };
    auto *left=pane();
    auto *scope=new QComboBox;
    scope->setObjectName("scriptLayer");
    scope->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scope->setMinimumContentsLength(12);
    scope->setMaxVisibleItems(16);
    int count=0;
    QHash<qint64,QJsonArray> attached;
    for (const auto &layer : layout.layers) {
        const auto rows=script::targets(layer.object,true);
        attached.insert(layer.id,rows);
        count+=rows.size();
        const auto name=layer.object.value("name").toString().simplified();
        scope->addItem(QString("%1    %2").arg(layer.id).arg(name.isEmpty() ? QString("未命名") : name),layer.id);
    }
    scope->insertItem(0,QString("全部脚本    %1").arg(count),qlonglong(-1));
    int initial=selected ? scope->findData(*selected) : 0;
    if (initial<0 || (!initial && !count && scope->count()>1)) initial=1;
    scope->setCurrentIndex(initial);
    auto *filter=new QLineEdit;
    filter->setObjectName("scriptFilter");
    filter->setPlaceholderText("查找图层或属性");
    filter->setClearButtonEnabled(true);
    auto *fields=new QTreeWidget;
    fields->setObjectName("scriptFields");
    fields->setHeaderLabels({"属性","行数"});
    fields->header()->setStretchLastSection(false);
    fields->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    fields->setColumnWidth(1,54);
    fields->setRootIsDecorated(false);
    fields->setAllColumnsShowFocus(true);
    fields->setUniformRowHeights(true);
    fields->setMinimumWidth(170);
    auto *saved=note();
    auto *binding=note();
    left->addWidget(scope);
    left->addWidget(filter);
    left->addWidget(fields,1);
    left->addWidget(saved);
    left->addWidget(binding);
    auto *right=pane();
    auto *bar=new QHBoxLayout;
    bar->setSpacing(6);
    auto *functions=new QComboBox;
    functions->setObjectName("scriptOutline");
    functions->setMinimumContentsLength(10);
    functions->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto *templates=action("模板","scriptTemplates");
    auto *templateMenu=new QMenu(templates);
    templates->setMenu(templateMenu);
    auto *search=action("查找替换","scriptSearch","Ctrl+F 查找    Ctrl+H 替换");
    auto *inputs=action("输入参数","editScriptInputs");
    auto *watch=action("监视…","watchScript","Ctrl+F9    在临时原生工程中监视已应用的脚本");
    auto *detach=new QCheckBox("解除脚本");
    detach->setObjectName("detachScript");
    bar->addWidget(functions,1);
    bar->addWidget(templates);
    bar->addWidget(search);
    bar->addWidget(inputs);
    bar->addWidget(watch);
    bar->addSpacing(6);
    bar->addWidget(detach);
    right->addLayout(bar);
    auto *path=note();
    path->setObjectName("scriptPath");
    right->addWidget(path);
    auto *source=new ScriptText(dark);
    source->controls=projectControls;
    auto *find=new FindBar(source);
    right->addWidget(find);
    right->addWidget(source,1);
    auto *diagnostics=new QTreeWidget;
    diagnostics->setObjectName("scriptDiagnostics");
    diagnostics->setRootIsDecorated(false);
    diagnostics->setHeaderHidden(true);
    diagnostics->setMaximumHeight(94);
    diagnostics->setUniformRowHeights(true);
    diagnostics->setColumnCount(3);
    diagnostics->setColumnWidth(0,64);
    diagnostics->setColumnWidth(1,86);
    diagnostics->hide();
    right->addWidget(diagnostics);
    auto *bar2=new QHBoxLayout;
    auto *syntax=note();
    syntax->setObjectName("scriptStatus");
    auto *location=new QLabel;
    auto *line=new QSpinBox;
    line->setRange(1,1);
    line->setObjectName("scriptLine");
    line->setPrefix("行 ");
    line->setButtonSymbols(QSpinBox::NoButtons);
    line->setFixedWidth(92);
    line->setToolTip("跳转到行    Ctrl+G");
    bar2->addWidget(syntax,1);
    bar2->addWidget(location);
    bar2->addWidget(line);
    right->addLayout(bar2);
    splitter->setSizes({245,750});
    splitter->setStretchFactor(1,1);
    body->addWidget(splitter,1);
    auto *footer=new QHBoxLayout;
    auto *help=note();
    footer->addWidget(help,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *apply=buttons->button(QDialogButtonBox::Ok);
    apply->setText(playing ? "应用并重载预览" : "应用");
    apply->setObjectName("applyScript");
    apply->setAutoDefault(false);
    apply->setDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    footer->addWidget(buttons);
    body->addLayout(footer);
    QTimer idle;
    idle.setSingleShot(true);
    idle.setInterval(170);
    QJsonObject current,changes,result;
    QString loaded;
    bool busy=false;
    auto rawSource=[&] {
        const auto previous=current.value("script").toString();
        auto text=source->source();
        if (text==loaded) return previous;
        if (previous.contains("\r\n") && previous.count('\n')==previous.count("\r\n"))
            text.replace("\n","\r\n");
        return text;
    };
    auto refreshCursor=[&]{
        const auto cursor=source->textCursor();
        const auto row=cursor.blockNumber()+1;
        line->setMaximum(source->blockCount());
        if (!line->hasFocus()) line->setValue(row);
        location->setText(QString("列 %1    /    共 %2 行").arg(cursor.positionInBlock()+1).arg(source->blockCount()));
    };
    auto update=[&]{
        if (busy) return;
        busy=true;
        idle.stop();
        const auto sourceText=source->source();
        const bool changed=sourceText!=loaded;
        const bool locked=current.isEmpty() || current.value("locked").toBool() || !current.value("editable").toBool();
        const bool detached=detach->isChecked();
        const bool empty=sourceText.trimmed().isEmpty();
        const bool attached=current.value("attached").toBool();
        d.dirty=changed || detached || !changes.isEmpty();
        d.setWindowTitle(d.dirty ? "SceneScript 编辑器 *" : "SceneScript 编辑器");
        source->setReadOnly(locked || detached);
        detach->setEnabled(!locked && attached);
        templates->setEnabled(!locked && !detached);
        inputs->setEnabled(!locked && !detached && !source->inputs.isEmpty());
        inputs->setText(source->inputs.isEmpty() ? "输入参数" : QString("输入参数 %1").arg(source->inputs.size()));
        functions->clear();
        functions->addItem("跳转到函数…",-1);
        diagnostics->clear();
        bool valid=false;
        QString message;
        try {
            QJsonObject report;
            if (!empty && !detached) report=script::check(sourceText,true);
            source->analyze(report);
            for (const auto &v : report.value("symbols").toArray()) {
                const auto item=v.toObject();
                if (item.value("kind")=="function")
                    functions->addItem(QString("%1    %2").arg(item.value("line").toInt()).arg(item.value("name").toString()),
                                       item.value("start").toInt());
            }
            for (const auto &v : report.value("diagnostics").toArray()) {
                const auto issue=v.toObject();
                auto *row=new QTreeWidgetItem(diagnostics,{issue.value("severity")=="error" ? QString("错误") : QString("提示"),
                    QString("%1, %2").arg(issue.value("line").toInt()).arg(issue.value("column").toInt()),
                    issue.value("message").toString()});
                row->setData(0,Qt::UserRole,issue);
                row->setToolTip(2,row->text(2).toHtmlEscaped());
            }
            valid=report.value("ok").toBool();
            if (current.isEmpty()) message="选择图层后再选择要绑定的属性";
            else if (detached) message="应用后解除脚本，保留存档值和其他绑定";
            else if (empty) message=attached ? "要删除代码，请勾选「解除脚本」" : "尚未绑定脚本";
            else if (!valid) message=QString("%1 处错误    双击跳转").arg(report.value("errors").toInt());
            else message=QString("语法检查通过    %1 个事件").arg(report.value("events").toArray().size());
            if (locked && !current.isEmpty()) message="只读    "+message;
            if (report.value("truncated").toBool()) message+="    分析已截断";
        } catch (const Error &e) {
            source->analyze({});
            message=QString::fromUtf8(e.what());
        }
        const bool canWatch=attached && valid && !d.dirty && !playing && functions->count()>1;
        watch->setEnabled(canWatch);
        watch->setToolTip(playing ? "请先停止动态预览，采样将使用独立的原生窗口" :
            d.dirty ? "请先应用当前草稿，再重新打开监视" :
            canWatch ? "Ctrl+F9    在临时原生工程中监视已应用的脚本" : "请选择含有效导出函数的脚本");
        functions->setEnabled(functions->count()>1);
        diagnostics->setVisible(diagnostics->topLevelItemCount()>0);
        syntax->setText(message);
        syntax->setToolTip(message.toHtmlEscaped());
        if (find->isVisible()) find->refresh();
        apply->setEnabled(!locked && d.dirty && (detached || valid || (!changed && !changes.isEmpty() && attached)));
        refreshCursor();
        busy=false;
    };

    auto loadTarget=[&](QTreeWidgetItem *item) {
        busy=true;
        idle.stop();
        current={};
        changes={};
        detach->setChecked(false);
        if (item) {
            const auto id=item->data(0,Qt::UserRole).toLongLong();
            const auto &layer=layout.at(id);
            const auto key=item->data(0,Qt::UserRole+1).toString();
            current=script::describe(layer.object,key);
            current.insert("locked",layer.locked);
            const auto type=current.value("type").toString();
            const QString heading=QString("%1    %2    %3    %4").arg(id)
                    .arg(layer.object.value("name").toString().simplified().left(45),key,type);
            path->setText(heading);
            path->setToolTip(heading.toHtmlEscaped());
            const auto fallback=show(current.value("fallback"));
            saved->setText("存档值    "+fallback.simplified());
            saved->setToolTip(fallback.left(2048).toHtmlEscaped());
            QStringList flags;
            if (layer.locked) flags<<"图层已锁定";
            if (current.value("animation").toBool()) flags<<"含动画";
            if (current.value("bound").toBool()) flags<<"绑定用户属性";
            if (flags.isEmpty()) flags<<(current.value("implicit").toBool() ? "隐式默认值" : "图层属性");
            binding->setText(flags.join("    "));
            binding->setToolTip(binding->text().toHtmlEscaped());
        } else {
            path->setText("未选择属性");
            saved->clear();
            binding->clear();
        }
        source->inputs=current.value("scriptproperties").toObject();
        const auto code=current.value("script").toString();
        source->setPlainText(code.left(script::MaxUnits));
        loaded=source->source();
        source->document()->setModified(false);
        source->moveCursor(QTextCursor::Start);
        busy=false;
        update();
        if (code.size()>script::MaxUnits) syntax->setText("脚本超长，仅展示开头部分，原文保留");
    };
    auto filterFields=[&] {
        const auto term=filter->text().trimmed();
        for (int i=0;i<fields->topLevelItemCount();++i) {
            auto *row=fields->topLevelItem(i);
            row->setHidden(!row->data(0,Qt::UserRole+2).toString().contains(term,Qt::CaseInsensitive));
        }
    };
    int scopeIndex=scope->currentIndex();
    auto rebuild=[&] {
        const QSignalBlocker block(fields);
        fields->clear();
        scopeIndex=scope->currentIndex();
        const auto id=scope->currentData().toLongLong();
        for (const auto &layer : layout.layers) {
            if (id!=-1 && layer.id!=id) continue;
            const auto items=id==-1 ? attached.value(layer.id) : script::targets(layer.object);
            for (const auto &v : items) {
                const auto item=v.toObject();
                const auto pointer=item.value("path").toString();
                const auto name=fieldName(pointer);
                const auto value=item.value("lines").toInt();
                auto *row=new QTreeWidgetItem(fields,{id==-1 ? QString("%1   %2").arg(layer.id).arg(name) : name,
                                                      value ? QString::number(value) : QString("—")});
                const auto details=QString("%1  %2    %3    %4").arg(layer.id)
                          .arg(layer.object.value("name").toString(),name,pointer);
                row->setData(0,Qt::UserRole,layer.id);
                row->setData(0,Qt::UserRole+1,pointer);
                row->setData(0,Qt::UserRole+2,details);
                row->setToolTip(0,details.toHtmlEscaped());
                row->setTextAlignment(1,Qt::AlignCenter);
            }
        }
        filter->clear();
        fields->setCurrentItem(fields->topLevelItem(0));
        loadTarget(fields->currentItem());
    };
    QObject::connect(fields,&QTreeWidget::currentItemChanged,&d,[&](QTreeWidgetItem *item,QTreeWidgetItem *old){
        if (!d.discard()) {
            const QSignalBlocker block(fields);
            fields->setCurrentItem(old);
            return;
        }
        loadTarget(item);
    });
    QObject::connect(scope,&QComboBox::currentIndexChanged,&d,[&](int index) {
        if (index==scopeIndex) return;
        if (!d.discard()) {
            const QSignalBlocker block(scope);
            scope->setCurrentIndex(scopeIndex);
            return;
        }
        rebuild();
    });
    QObject::connect(filter,&QLineEdit::textChanged,&d,filterFields);
    QObject::connect(inputs,&QPushButton::clicked,&d,[&] {
        if (const auto result=editInputs(&d,source->inputs,changes)) {changes=*result; update();}
    });
    QObject::connect(detach,&QCheckBox::toggled,&d,[&] {
        if (!busy) update();
    });
    QObject::connect(source,&QPlainTextEdit::cursorPositionChanged,&d,refreshCursor);
    QObject::connect(source,&QPlainTextEdit::textChanged,&d,[&] {
        if (busy) return;
        d.dirty=source->source()!=loaded || detach->isChecked() || !changes.isEmpty();
        watch->setEnabled(false);
        syntax->setText("正在检查…");
        idle.start();
    });
    QObject::connect(&idle,&QTimer::timeout,&d,update);
    QObject::connect(functions,&QComboBox::activated,&d,[&](int i) {
        if (i>0) source->locate(functions->itemData(i).toInt());
    });
    QObject::connect(diagnostics,&QTreeWidget::itemActivated,&d,[&](QTreeWidgetItem *row) {
        const auto issue=row->data(0,Qt::UserRole).toJsonObject();
        source->locate(issue.value("start").toInt(),qMin(96,issue.value("length").toInt()));
    });
    QObject::connect(line,&QSpinBox::editingFinished,&d,[&] {
        if (!line->hasFocus()) { refreshCursor(); return; }
        const auto block=source->document()->findBlockByNumber(line->value()-1);
        if (block.isValid()) source->locate(block.position());
    });
    QObject::connect(watch,&QPushButton::clicked,&d,[&] {
        update();
        if (!watch->isEnabled()) return;
        try {
            const int row=watchScript(&d,current,projectControls,source->textCursor().blockNumber()+1,host);
            if (row<0) {syntax->setText("没有可监视的同步导出函数");return;}
            if (row>0) {
                const auto target=source->document()->findBlockByNumber(row-1);
                if (target.isValid()) source->locate(target.position());
            }
        } catch (const Error &e) {
            syntax->setText("无法监视此脚本");
            syntax->setToolTip(QString::fromUtf8(e.what()).toHtmlEscaped());
        }
    });
    new QShortcut(QKeySequence("Ctrl+F9"),&d,[&]{if (watch->isEnabled()) watch->click();});
    QObject::connect(search,&QPushButton::clicked,&d,[&]{find->reveal(false);});
    new QShortcut(QKeySequence::Find,&d,[&]{find->reveal(false);});
    new QShortcut(QKeySequence("Ctrl+H"),&d,[&]{find->reveal(true);});
    new QShortcut(QKeySequence("Ctrl+G"),&d,[&]{line->setFocus();line->selectAll();});
    new QShortcut(QKeySequence("F3"),&d,[&]{find->step(false);});
    new QShortcut(QKeySequence("Shift+F3"),&d,[&]{find->step(true);});
    auto *escape=new QShortcut(QKeySequence("Esc"),find,[&]{find->hide(); source->setFocus();});
    // A shortcut parented to a hidden find bar stays inactive. When visible,
    // Esc should collapse it even after F3 returns focus to the source.
    escape->setContext(Qt::WindowShortcut);
    new QShortcut(QKeySequence::Save,&d,[&]{update(); if (apply->isEnabled()) apply->click();});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&DraftDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,[&] {
        update();
        if (!apply->isEnabled()) return;
        result={{"id",current.value("id")},{"path",current.value("path")},
                {"expectedHash",script::fingerprint(current.value("script").toString())}};
        if (detach->isChecked()) result.insert("source",QJsonValue::Null);
        else {
            if (source->source()!=loaded) result.insert("source",rawSource());
            if (!changes.isEmpty()) result.insert("inputs",changes);
        }
        d.accept();
    });

    QJsonArray examples;
    QString apiNote;
    try {
        source->api=script::Symbols(installation);
        examples=script::templates(installation);
    } catch (const Error &e) {
        apiNote=QString::fromUtf8(e.what());
        examples=script::templates();
    }
    const auto apiCaption=source->api.installed() ? QString("本机 API") : QString("未加载本机 API");
    help->setText(playing ? "仅在可信工程中应用。重载预览会执行场景脚本。" :
                  apiCaption+"    Ctrl+Space 补全    Ctrl+G 跳转    Ctrl+S 应用");
    help->setToolTip(apiNote.isEmpty() ? help->text() : apiNote.toHtmlEscaped());
    bool firstNative=true;
    for (const auto &entry : examples) {
        const auto row=entry.toObject();
        const bool native=row.value("engine").toBool();
        const auto target=row.value("target").toString();
        if (native && firstNative) {templateMenu->addSeparator(); firstNative=false;}
        const auto suffix=target.isEmpty() ? QString() : "    "+(target=="number" ? QString("数值") : fieldName(target));
        auto *item=templateMenu->addAction(row.value("name").toString()+suffix);
        item->setObjectName("scriptTemplate_"+row.value("key").toString());
        QObject::connect(templateMenu,&QMenu::aboutToShow,&d,[&,item,target] {
            item->setEnabled(target.isEmpty() || current.value("path")==target ||
                (target=="number" && current.value("type")=="number"));
        });
        QObject::connect(item,&QAction::triggered,&d,[&,row] {
            if (source->isReadOnly()) return;
            auto cursor=source->textCursor();
            cursor.select(QTextCursor::Document);
            cursor.insertText(row.value("source").toString());
            source->moveCursor(QTextCursor::Start);
            source->setFocus();
            update();
        });
    }
    templates->setToolTip("用模板替换当前草稿。Ctrl+Z 恢复之前的代码。");
    rebuild();
    source->setFocus();
    if (d.exec()!=QDialog::Accepted || result.isEmpty()) return {};
    return result;
}
} // namespace wpe::gui
