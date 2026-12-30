// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "webpane.h"
#include "scripttext.h"
#include "project/wallpaper.h"
#include "project/web.h"
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTextDocument>
#include <QShortcut>
#include <QSplitter>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <utility>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
constexpr int PageSize=65536;
QString pathOf(const Obj &row) { return row.value("path").toString(); }

QPushButton *button(const QString &name,const QString &text)
{
    auto *b=new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    return b;
}

QLabel *label(const QString &name)
{
    auto *l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(name);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}

QString explanation(const QString &name)
{
    static const QHash<QString,QString> labels{
        {"local","本地"},{"case","大小写不同"},{"runtime","运行时"},{"base","基准位置"},
        {"missing","缺失"},{"external","外链"},{"fragment","页内"},{"invalid","路径无效"},
        {"outside","越界"},{"navigation","导航"},{"embedded","内嵌"},{"syntax","语法"},
        {"encoding","编码"},{"size-limit","超出分析长度"},{"analysis-limit","分析未完成"}};
    return labels.value(name,name);
}

QString amount(qint64 bytes)
{
    if (bytes<1024) return QString::number(bytes)+" B";
    if (bytes<1024*1024) return QString::number(bytes/1024.,'f',1)+" KiB";
    return QString::number(bytes/1048576.,'f',1)+" MiB";
}
} // namespace

WebPane::Page WebPane::read(const project::Wallpaper &doc,Index &cache,Location location,qint64 revision)
{
    if (cache.revision!=revision) cache={revision,doc.webFiles(),doc.webCheck()};
    Page page;
    page.index=cache;
    const auto entry=cache.files.value("entry").toString();
    for (const auto &v : cache.files.value("files").toArray()) {
        const auto row=v.toObject();
        if (pathOf(row)==location.path) { page.file=row; break; }
        if (pathOf(row)==entry) page.file=row;
    }
    if (!page.file.value("editable").toBool()) return page;
    if (pathOf(page.file)!=location.path) location={entry};
    const int n=page.file.value("units").toInt();
    const int start=location.start<n ? qMax(0,location.start) : qMax(0,n-PageSize);
    page.text=doc.webPage(pathOf(page.file),start,PageSize,true);
    page.position=qBound(0,location.position-page.text.value("start").toInt(),page.text.value("length").toInt());
    if (page.position>0 && page.position<page.text.value("length").toInt() &&
        page.text.value("text").toString().at(page.position).isLowSurrogate()) --page.position;
    return page;
}

WebPane::WebPane(bool dark)
{
    setObjectName("webPane");
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(0);
    auto *split=new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    auto *top=new QSplitter(Qt::Horizontal);
    top->setChildrenCollapsible(false);
    split->addWidget(top);
    layout->addWidget(split);

    auto *library=new QWidget;
    auto *left=new QVBoxLayout(library);
    left->setContentsMargins(0,0,4,0);
    left->setSpacing(6);
    auto *actions=new QHBoxLayout;
    add=button("webAdd","添加");
    auto *addMenu=new QMenu(add);
    addMenu->addAction("新建文本文件…",this,[this]{ chooseFile(false); });
    addMenu->addAction("导入本地文件…",this,[this]{ chooseFile(true); });
    add->setMenu(addMenu);
    more=button("webMore","文件");
    auto *moreMenu=new QMenu(more);
    entry=moreMenu->addAction("设为入口",this,[this]{
        const auto path=pathOf(current.file);
        move(requested(),[path](project::Wallpaper &doc){doc.setEntry(path);});
    });
    entry->setObjectName("webSetEntry");
    replace=moreMenu->addAction("替换文件…",this,[this] {
        replaceFile(QFileDialog::getOpenFileName(this,"选择替换文件"));
    });
    remove=moreMenu->addAction("移除文件…",this,[this] {
        QMessageBox prompt(QMessageBox::Question,"移除文件",
                           "从当前工程移除 "+pathOf(current.file)+"？\n原文件保留，引用可能需要手动修改。",
                           QMessageBox::Yes|QMessageBox::Cancel,this);
        prompt.setTextFormat(Qt::PlainText);
        prompt.setDefaultButton(QMessageBox::Cancel);
        if (prompt.exec()==QMessageBox::Yes) removeFile();
    });
    more->setMenu(moreMenu);
    actions->addWidget(add);
    actions->addWidget(more);
    left->addLayout(actions);
    files=new QTreeWidget;
    files->setObjectName("webFiles");
    files->setHeaderLabel("工程文件");
    files->setAccessibleName("工程文件");
    files->setMinimumWidth(148);
    files->setIndentation(14);
    files->setUniformRowHeights(true);
    files->setTextElideMode(Qt::ElideMiddle);
    files->setSelectionMode(QAbstractItemView::SingleSelection);
    left->addWidget(files,1);
    top->addWidget(library);

    auto *center=new QWidget;
    auto *middle=new QVBoxLayout(center);
    middle->setContentsMargins(4,0,0,0);
    middle->setSpacing(6);
    auto *head=new QHBoxLayout;
    fileName=label("webFile");
    head->addWidget(fileName,1);
    search=new QLineEdit;
    search->setObjectName("webFind");
    search->setAccessibleName("在本页查找");
    search->setPlaceholderText("本页查找   Ctrl+F");
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(166);
    head->addWidget(search);
    restore=button("webRestore","还原");
    apply=button("webApply","应用源码");
    apply->setToolTip("应用当前修改    Ctrl+Enter");
    head->addWidget(restore);
    head->addWidget(apply);
    middle->addLayout(head);
    code=new ScriptText(dark);
    code->setObjectName("webText");
    code->setPlaceholderText("输入源码");
    code->setAccessibleName("网页源码");
    code->sceneSuggestions=false;
    code->setMinimumSize(330,116);
    middle->addWidget(code,1);
    auto *foot=new QHBoxLayout;
    position=label("webPosition");
    diagnosis=label("webDiagnostics");
    diagnosis->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    foot->addWidget(position,3);
    foot->addWidget(diagnosis,2);
    previous=button("webPrevious","上页");
    go=button("webGo","跳转…");
    next=button("webNext","下页");
    for (auto *b : {previous,go,next}) { foot->addWidget(b); b->hide(); }
    middle->addLayout(foot);
    top->addWidget(center);
    top->setStretchFactor(1,1);
    top->setSizes({182,610});

    auto *report=new QWidget;
    auto *bottom=new QVBoxLayout(report);
    bottom->setSpacing(4);
    bottom->setContentsMargins(0,4,0,0);
    summary=label("webSummary");
    bottom->addWidget(summary);
    links=new QTreeWidget;
    links->setObjectName("webLinks");
    links->setAccessibleName("入口文件的引用与语法检查结果");
    links->setHeaderLabels({"状态","目标","来源","位置"});
    links->setRootIsDecorated(false);
    links->setUniformRowHeights(true);
    links->setMinimumHeight(74);
    links->header()->setStretchLastSection(false);
    links->header()->setSectionResizeMode(1,QHeaderView::Stretch);
    links->setColumnWidth(0,108);
    links->setColumnWidth(2,164);
    links->setColumnWidth(3,88);
    bottom->addWidget(links);
    split->addWidget(report);
    split->setStretchFactor(0,1);
    split->setSizes({380,146});

    delay=new QTimer(this);
    delay->setSingleShot(true);
    connect(delay,&QTimer::timeout,this,[this]{
        if (analyze && editable) analyze(generation,current.file.value("language").toString(),code->source());
    });
    connect(files,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem *item){
        if (sync || !item) return;
        const auto path=item->data(0,Qt::UserRole).toString();
        if (!path.isEmpty() && path!=pathOf(current.file)) openFile(path);
    });
    connect(links,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item) {
        const auto row=item->data(0,Qt::UserRole).toJsonObject();
        openFile(row.value("source").toString(),row.value("start").toInt());
    });
    connect(code,&QPlainTextEdit::textChanged,this,[this]{ if (!sync) updateEditor(); });
    connect(code,&QPlainTextEdit::cursorPositionChanged,this,[this]{ if (!sync) showLocation(); });
    connect(restore,&QPushButton::clicked,this,[this]{
        display(current);
        if (changed) changed();
    });
    connect(apply,&QPushButton::clicked,this,[this] {
        if (!pending()) return;
        const auto page=current.text;
        const auto text=code->source();
        move(requested(),[page,text](project::Wallpaper &doc) {
            doc.editWeb(pathOf(page),page.value("sha256").toString(),page.value("start").toInt(),
                        page.value("length").toInt(),text);
        });
    });
    connect(previous,&QPushButton::clicked,this,[this]{
        const int start=qMax(0,current.text.value("start").toInt()-PageSize);
        move({pathOf(current.file),start,start});
    });
    connect(next,&QPushButton::clicked,this,[this] {
        const int start=current.text.value("start").toInt()+current.text.value("length").toInt();
        move({pathOf(current.file),start,start});
    });
    connect(go,&QPushButton::clicked,this,[this] {
        bool ok=false;
        const int pos=QInputDialog::getInt(this,"跳转到字符","位置（从 1 开始，按 UTF-16 单位计）",
                                           requested().position+1,1,current.text.value("units").toInt(),1,&ok);
        if (ok) openFile(pathOf(current.file),pos-1);
    });
    connect(search,&QLineEdit::returnPressed,this,[this]{findText(false);});
    new QShortcut(QKeySequence::Find,this,[this]{search->setFocus();search->selectAll();});
    new QShortcut(QKeySequence(Qt::Key_F3),this,[this]{findText(false);});
    new QShortcut(QKeySequence("Shift+F3"),this,[this]{findText(true);});
    code->installEventFilter(this);
}

bool WebPane::eventFilter(QObject *object,QEvent *event)
{
    if (object==code && event->type()==QEvent::KeyPress) {
        auto *key=static_cast<QKeyEvent *>(event);
        if (key->modifiers()==Qt::ControlModifier &&
            (key->key()==Qt::Key_Return || key->key()==Qt::Key_Enter)) {
            if (!key->isAutoRepeat()) apply->click();
            return true;
        }
    }
    return QWidget::eventFilter(object,event);
}

void WebPane::fillTree()
{
    files->clear();
    const auto rows=current.index.files.value("files").toArray();
    files->setHeaderLabel("工程文件   "+QString::number(rows.size()));
    QMap<QString,QTreeWidgetItem *> directories;
    directories.insert("",files->invisibleRootItem());
    selected=nullptr;
    files->setRootIsDecorated(false);
    for (const auto &v : rows) {
        const auto row=v.toObject();
        const QString path=pathOf(row);
        QString directory;
        const auto parts=path.split('/');
        for (int i=0;i+1<parts.size();++i) {
            const auto parent=directories.value(directory);
            directory+=parts[i]+"/";
            if (directories.contains(directory)) continue;
            files->setRootIsDecorated(true);
            auto *folder=new QTreeWidgetItem(parent,QStringList{parts[i]});
            folder->setFlags(folder->flags() & ~Qt::ItemIsSelectable);
            folder->setExpanded(true);
            directories.insert(directory,folder);
        }
        const auto name=parts.last();
        auto *item=new QTreeWidgetItem(directories.value(directory),QStringList{name});
        item->setData(0,Qt::UserRole,path);
        const bool landing=path==current.index.files.value("entry").toString();
        if (landing) {
            auto font=item->font(0);
            font.setBold(true);
            item->setFont(0,font);
            item->setText(0,name+"   入口");
        }
        item->setToolTip(0,Qt::convertFromPlainText(path+"\n"+amount(row.value("bytes").toInteger())));
        if (path==pathOf(current.file)) selected=item;
    }
    if (selected) {
        files->setCurrentItem(selected);
        files->scrollToItem(selected);
    }
}

void WebPane::fillReport()
{
    links->clear();
    const auto &report=current.index.report;
    for (const auto &list : {"issues","links"}) {
        for (const auto &item : report.value(list).toArray()) {
            const auto row=item.toObject();
            const QString state=row.value("state").toString(row.value("code").toString());
            auto target=row.value("path").toString(row.value("host").toString(row.value("message").toString()));
            if (target.isEmpty()) target=row.value("kind").toString("保留原文件");
            const auto source=row.value("source").toString();
            QString at;
            if (row.contains("line")) at=QString("%1, %2").arg(row.value("line").toInt()).arg(row.value("column").toInt());
            auto *line=new QTreeWidgetItem(links,QStringList{explanation(state),target,source,at});
            line->setData(0,Qt::UserRole,row);
            for (int i=0;i<4;++i)
                line->setToolTip(i,Qt::convertFromPlainText(source+"    "+at+"\n"+target+"\n双击定位源码"));
        }
    }
    for (const auto &v : report.value("notStaticallyLinked").toArray()) {
        if (v==current.index.files.value("preview")) continue;
        auto *line=new QTreeWidgetItem(links,QStringList{"无静态引用",v.toString()});
        line->setData(0,Qt::UserRole,Obj{{"source",v}});
        line->setToolTip(0,"未从入口静态定位，仍可能由脚本使用。另存时将保留此文件。");
    }
}

void WebPane::updateSummary()
{
    const auto &report=current.index.report;
    const auto c=report.value("counts").toObject();
    QStringList items{"入口引用","本地 "+QString::number(c.value("local").toInt())+" 项"};
    for (auto state : {"missing","outside","invalid","case","external","runtime","embedded"}) {
        const auto n=c.value(state).toInt();
        if (n) items.append(QString::number(n)+" "+explanation(state));
    }
    if (report.value("syntaxErrors").toInt())
        items.append(QString::number(report.value("syntaxErrors").toInt())+" 处语法问题");
    if (report.value("skipped").toInt())
        items.append(QString::number(report.value("skipped").toInt())+" 份未完整分析");
    if (report.value("limited").toBool()) items.append("检查已达上限");
    if (pending()) items.append("应用后更新");
    else if (links->topLevelItemCount()) items.append("双击定位");
    const auto line=items.join("    ");
    summary->setText(line);
    summary->setToolTip(line);
}

void WebPane::display(const Page &page)
{
    sync=true;
    navigating=false;
    current=page;
    hasDraft=false;
    const auto &f=current.file;
    const auto &text=current.text;
    const auto path=pathOf(f);
    const auto name=path+"    "+amount(f.value("bytes").toInteger());
    fileName->setText(name);
    fileName->setToolTip(Qt::convertFromPlainText(name));
    fillTree();
    fillReport();
    const auto source=text.value("text").toString();
    editable=!text.isEmpty();
    QString info;
    if (!editable) {
        info=f.value("reason").toString();
        if (info.contains("16 MiB")) info="文件超过 16 MiB，保留原始内容。";
        else if (!info.isEmpty()) info="文件编码无法作为 UTF-8 文本安全编辑，保留原始内容。";
        else info="二进制资源，另存时保留原始内容。";
    }
    code->setFirstLine(text.value("line").toInt(1));
    code->setPlainText(editable ? source : info);
    if (editable && code->source()!=source) {
        editable=false;
        code->setPlainText("文件包含编辑器无法保真的特殊换行符，保留原始内容。");
    }
    code->document()->clearUndoRedoStacks();
    code->analyze({});
    code->locate(page.position);
    sync=false;
    updateEditor();
}

void WebPane::updateEditor()
{
    const bool dirty=pending();
    hasDraft=editable && code->source()!=current.text.value("text").toString();
    delay->stop();
    ++generation;
    const bool paged=current.text.value("length").toInt()!=current.text.value("units").toInt();
    if (editable && !paged && code->document()->characterCount()<=project::web::MaxPage+1) {
        diagnosis->setText("正在检查…");
        delay->start(hasDraft ? 240 : 0);
    } else {
        diagnosis->setText(editable ? (paged ? "分段编辑" : "超出编辑上限") : "只读");
        diagnosis->setToolTip({});
    }
    showLocation();
    updateSummary();
    updateAccess(allowed);
    if (dirty!=hasDraft && changed) changed();
}

void WebPane::syntaxResult(quint64 id,const Obj &result)
{
    if (id!=generation) return;
    sync=true;
    code->analyze(result);
    sync=false;
    const auto issues=result.value("diagnostics").toArray();
    if (result.value("incomplete").toBool()) diagnosis->setText("分析未完成");
    else if (!issues.isEmpty()) diagnosis->setText(QString::number(issues.size())+" 处语法问题");
    else diagnosis->setText(current.text.value("language").toString().toUpper());
    QStringList messages;
    for (const auto &v : issues) {
        const auto o=v.toObject();
        messages.append(QString("第 %1 行，第 %2 列    %3").arg(o.value("line").toInt())
                        .arg(o.value("column").toInt()).arg(o.value("message").toString()));
    }
    diagnosis->setToolTip(messages.join("\n"));
}

void WebPane::showLocation()
{
    if (!editable) {position->clear();return;}
    const auto &page=current.text;
    const auto cursor=code->textCursor();
    int line=page.value("line").toInt()+cursor.blockNumber();
    int column=cursor.positionInBlock()+(cursor.blockNumber() ? 1 : page.value("column").toInt());
    auto text=QString("行 %1，列 %2").arg(line).arg(column);
    if (page.value("units")!=page.value("length"))
        text+=QString("    %1 / %2").arg(page.value("start").toInt()+cursor.position()).arg(page.value("units").toInt());
    else text+=QString("    UTF-8%1    %2").arg(page.value("bom").toBool() ? " BOM" : "")
            .arg(page.value("mixed").toBool() ? "混合换行" : page.value("lineEnding").toString());
    position->setText(text);
    position->setToolTip(text);
}

bool WebPane::pending() const {return hasDraft;}

void WebPane::updateAccess(bool enabled)
{
    allowed=enabled;
    const bool direct=allowed && !pending();
    const auto &text=current.text;
    const auto &filesInfo=current.index.files;
    const auto path=pathOf(current.file);
    const bool paged=editable && text.value("units")!=text.value("length");
    const bool isEntry=path==filesInfo.value("entry").toString();
    files->setEnabled(direct);
    links->setEnabled(direct);
    code->setReadOnly(!allowed || !editable);
    apply->setEnabled(allowed && pending() && code->document()->characterCount()<=project::web::MaxPage+1);
    restore->setEnabled(allowed && pending());
    add->setEnabled(direct);
    more->setEnabled(direct && !path.isEmpty());
    entry->setEnabled(!isEntry && project::web::language(path)=="html");
    replace->setEnabled(!path.isEmpty());
    remove->setEnabled(!isEntry && path!=filesInfo.value("preview").toString());
    for (auto *b : {previous,next,go}) b->setVisible(paged);
    previous->setEnabled(direct && text.value("start").toInt()>0);
    next->setEnabled(direct && text.value("start").toInt()+text.value("length").toInt()<text.value("units").toInt());
    go->setEnabled(direct);
    search->setEnabled(allowed && editable);
}

WebPane::Location WebPane::requested() const
{
    if (navigating) return target;
    const int start=current.text.value("start").toInt();
    return {pathOf(current.file),start,start+code->textCursor().position()};
}

void WebPane::move(Location destination,Command cmd)
{
    if (!run || !allowed) return;
    target=std::move(destination);
    navigating=true;
    run(std::move(cmd));
}

void WebPane::failed()
{
    navigating=false;
    sync=true;
    files->setCurrentItem(selected);
    sync=false;
}

void WebPane::openFile(const QString &path,int pos)
{
    if (pending() || path.isEmpty()) return;
    move({path,(pos/PageSize)*PageSize,pos});
}

void WebPane::chooseFile(bool fromDisk)
{
    const auto input=fromDisk ? QFileDialog::getOpenFileName(this,"导入本地文件") : QString();
    if (fromDisk && input.isEmpty()) return;
    const auto path=QInputDialog::getText(this,fromDisk ? "导入文件" : "新建文本文件",
        "工程内的相对路径",QLineEdit::Normal,fromDisk ? QFileInfo(input).fileName() : "script.js");
    if (!path.isEmpty()) addFile(path,input);
}

void WebPane::addFile(const QString &path,const QString &input)
{
    if (pending()) return;
    const auto dest=QDir::fromNativeSeparators(path);
    move({dest},[dest,input](project::Wallpaper &doc) {
        const auto bytes=input.isEmpty() ? project::web::newText(dest,{}) : project::web::importFile(input);
        doc.addWeb(dest,bytes);
    });
}

void WebPane::replaceFile(const QString &input)
{
    if (pending() || input.isEmpty()) return;
    const auto path=pathOf(current.file);
    const auto hash=current.file.value("sha256").toString();
    move({path},[path,input,hash](project::Wallpaper &doc) {
        doc.addWeb(path,project::web::importFile(input),hash);
    });
}

void WebPane::removeFile()
{
    if (pending()) return;
    const auto path=pathOf(current.file);
    const auto hash=current.file.value("sha256").toString();
    move({},[path,hash](project::Wallpaper &doc){doc.removeWeb(path,hash);});
}

void WebPane::findText(bool backwards)
{
    if (!editable || search->text().isEmpty()) return;
    const auto flags=backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags{};
    const auto before=code->textCursor();
    if (code->find(search->text(),flags)) return;
    code->moveCursor(backwards ? QTextCursor::End : QTextCursor::Start);
    if (code->find(search->text(),flags)) return;
    code->setTextCursor(before);
    diagnosis->setText("本页没有匹配项");
}
} // namespace wpe::gui
