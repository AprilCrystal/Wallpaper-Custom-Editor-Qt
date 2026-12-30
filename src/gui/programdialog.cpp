// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "programdialog.h"
#include "scene/effectprogram.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QPainter>
#include <QTextBlock>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QScreen>
#include <QSignalBlocker>
#include <QSet>
#include <utility>
#include <QStackedWidget>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
using Arr=QJsonArray;
namespace program=scene::program;

class ShaderInk final : public QSyntaxHighlighter {
public:
    ShaderInk(QTextDocument *doc,const Theme &colors) : QSyntaxHighlighter(doc) {
        const bool dark=colors.control.lightness()<128;
        keyword=dark ? QColor(147,189,235) : QColor(24,79,153);
        special=dark ? QColor(231,187,135) : QColor(139,78,27);
        note=dark ? QColor(142,173,144) : QColor(56,114,71);
    }
private:
    void highlightBlock(const QString &text) override {
        static const QRegularExpression tokens(
            R"((//.*|/\*)|\b(uniform|attribute|varying|float|bool|int|void|vec[234]|mat[234]|sampler2D|return|if|else|for|while|discard|const)\b|\b(g_\w+|gl_\w+|a_\w+|u_\w+|v_\w+|\d+(?:\.\d*)?)\b)");
        bool comment=previousBlockState()==1;
        int from=0;
        while (from<text.size()) {
            if (comment) {
                const auto end=text.indexOf("*/",from);
                if (end<0) { setFormat(from,text.size()-from,note);break; }
                setFormat(from,end+2-from,note);
                from=end+2;
                comment=false;
                continue;
            }
            const auto m=tokens.match(text,from);
            if (!m.hasMatch()) break;
            if (m.captured(1)=="/*") {
                setFormat(m.capturedStart(),2,note);
                comment=true;
            } else setFormat(m.capturedStart(),m.capturedLength(),
                             m.hasCaptured(1) ? note : m.hasCaptured(2) ? keyword : special);
            from=m.capturedEnd();
        }
        setCurrentBlockState(comment);
    }
    QColor keyword,special,note;
};

class ShaderEdit final : public QPlainTextEdit {
public:
    explicit ShaderEdit(const Theme &theme) : margin(new QWidget(this)),colors(theme)
    {
        QFont fixed("Consolas");
        fixed.setStyleHint(QFont::Monospace);
        fixed.setPointSizeF(10.5);
        setFont(fixed);
        setLineWrapMode(NoWrap);
        setTabStopDistance(QFontMetricsF(fixed).horizontalAdvance(' ')*4);
        margin->installEventFilter(this);
        margin->setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(this,&QPlainTextEdit::updateRequest,this,[this]{margin->update();});
        connect(this,&QPlainTextEdit::cursorPositionChanged,this,[this]{margin->update();});
        connect(this,&QPlainTextEdit::blockCountChanged,this,[this]{fit();});
        new ShaderInk(document(),theme);
    }
private:
    void fit()
    {
        const int w=fontMetrics().horizontalAdvance('0')*qMax(2,int(QString::number(blockCount()).size()))+14;
        if (viewportMargins().left()!=w) setViewportMargins(w,0,0,0);
        const auto rect=viewport()->geometry();
        margin->setGeometry(rect.left()-w,rect.top(),w,rect.height());
    }
    void resizeEvent(QResizeEvent *e) override { QPlainTextEdit::resizeEvent(e);fit(); }
    bool eventFilter(QObject *watched,QEvent *e) override
    {
        if (watched!=margin || e->type()!=QEvent::Paint) return QPlainTextEdit::eventFilter(watched,e);
        QPainter p(margin);
        p.fillRect(margin->rect(),colors.control);
        p.setFont(font());
        for (auto b=firstVisibleBlock();b.isValid();b=b.next()) {
            const int top=qRound(blockBoundingGeometry(b).translated(contentOffset()).top());
            if (top>margin->height()) break;
            p.setPen(b==textCursor().block() ? colors.primary : colors.secondary);
            p.drawText(0,top,margin->width()-7,fontMetrics().height(),Qt::AlignRight|Qt::AlignVCenter,
                       QString::number(b.blockNumber()+1));
        }
        return true;
    }
    QWidget *margin;
    Theme colors;
};

struct Page {
    QString key;
    Arr inputs;
    int scale;
    QTabWidget *tabs;
    QPlainTextEdit *fragment,*vertex;
    QCheckBox *automatic;
    static QString source(QPlainTextEdit *edit) {
        // Qt normalizes CRLF and space characters in the editor buffer.
        // Keep exact bytes when the user edited only the other tab.
        return edit->document()->isModified() ? edit->toPlainText() : edit->property("originalText").toString();
    }
    Obj value() const {
        return {{"key",key},{"scale",scale},{"inputs",inputs},
                {"fragment",source(fragment)},{"vertex",automatic->isChecked() ? QString("auto") : source(vertex)}};
    }
};

QLabel *plain(const QString &s)
{
    auto *label=new QLabel(s);
    label->setTextFormat(Qt::PlainText);
    return label;
}
QPushButton *command(const char *name,const QString &text,const QString &hint={})
{
    auto *b=button(text,name,hint);
    b->setAutoDefault(false);
    return b;
}
QComboBox *choice(const QString &name)
{
    auto *c=new QComboBox;
    c->setObjectName(name);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setMinimumContentsLength(5);
    c->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    return c;
}
} // namespace

std::optional<Obj> editProgram(QWidget *parent,const Obj &state,const Theme &theme,bool live)
{
    const auto original=state.value("program").toObject();
    const auto textures=state.value("textures").toArray();
    const bool editing=state.contains("index");
    QDialog d(parent);
    d.setObjectName("programDialog");
    d.setWindowTitle(QString(editing ? "编辑自定义效果" : "新建自定义效果")+" — "+state.value("layer").toString());
    const auto available=parent->screen()->availableGeometry().size();
    d.resize(QSize(1018,606).boundedTo(available-QSize(32,60)));
    d.setSizeGripEnabled(true);
    if (parent->testAttribute(Qt::WA_DontShowOnScreen) || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        d.setAttribute(Qt::WA_DontShowOnScreen);
    auto *box=new QVBoxLayout(&d);
    box->setSpacing(9);
    auto *header=new QHBoxLayout;
    auto *name=new QLineEdit(editing ? original.value("name").toString() : QString("自定义效果"));
    name->setObjectName("programName");
    name->setMaxLength(96);
    header->addWidget(plain("效果名称"));
    header->addWidget(name,1);
    auto *hint=plain("在 F7 调整参数    F5 原生预览");
    hint->setObjectName("muted");
    header->addSpacing(16);
    header->addWidget(hint);
    box->addLayout(header);
    auto *split=new QSplitter;
    split->setChildrenCollapsible(false);
    auto *panel=new QWidget;
    auto *left=new QVBoxLayout(panel);
    left->setContentsMargins(0,0,6,0);
    left->setSpacing(7);
    auto *list=new QTreeWidget;
    list->setObjectName("programPasses");
    list->setRootIsDecorated(false);
    list->setHeaderLabels({"通道","输出"});
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setUniformRowHeights(true);
    list->setMinimumWidth(216);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    left->addWidget(list,1);
    auto *ops=new QHBoxLayout;
    auto *up=command("programUp","上移");
    auto *down=command("programDown","下移");
    auto *del=command("programRemove","移除");
    for (auto *b : {up,down,del}) ops->addWidget(b);
    left->addLayout(ops);
    auto *addRow=new QHBoxLayout;
    auto *preset=choice("programPreset");
    preset->addItem("增益","gain");
    preset->addItem("反相","negative");
    preset->addItem("双输入混合","mix");
    auto *add=command("programAdd","添加通道");
    addRow->addWidget(preset,1);
    addRow->addWidget(add);
    left->addLayout(addRow);
    auto *sizeRow=new QHBoxLayout;
    auto *scale=choice("programScale");
    for (int n : {1,2,4,8})
        scale->addItem(n==1 ? QString("原始尺寸") : QString("1 / %1").arg(n),n);
    sizeRow->addWidget(plain("输出尺寸"));
    sizeRow->addWidget(scale,1);
    left->addLayout(sizeRow);
    auto *slotsBar=new QHBoxLayout;
    slotsBar->addWidget(plain("纹理输入"));
    slotsBar->addStretch();
    auto *less=command("programLess","−","删除最后一个输入");
    auto *more=command("programMore","＋","追加纹理输入");
    for (auto *b : {less,more}) {
        b->setFixedWidth(34);
        slotsBar->addWidget(b);
    }
    left->addLayout(slotsBar);
    auto *grid=new QGridLayout;
    QList<QComboBox *> sources;
    for (int i=0;i<4;++i) {
        auto *combo=choice(QString("programInput%1").arg(i));
        sources.append(combo);
        const auto slot=QString("g_Texture%1").arg(i);
        combo->setAccessibleName(slot);
        grid->addWidget(plain(QString("槽 %1").arg(i)),i,0);
        grid->addWidget(combo,i,1);
    }
    grid->setColumnStretch(1,1);
    left->addLayout(grid);
    split->addWidget(panel);
    auto *pages=new QStackedWidget;
    pages->setObjectName("programSources");
    pages->setMinimumWidth(370);
    split->addWidget(pages);
    split->setStretchFactor(0,0);
    split->setStretchFactor(1,1);
    split->setSizes({260,644});
    box->addWidget(split,1);

    auto *diagnosis=plain({});
    diagnosis->setObjectName("programStatus");
    diagnosis->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    diagnosis->setWordWrap(true);
    diagnosis->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->addWidget(diagnosis);
    auto *footer=new QHBoxLayout;
    auto *trust=new QCheckBox("允许当前原生预览运行这些着色器");
    trust->setObjectName("programTrust");
    trust->setVisible(live);
    footer->addWidget(trust);
    if (!live) {
        auto *msg=plain("此处仅检查通道和接口，着色器由 Wallpaper Engine 编译。");
        msg->setObjectName("muted");
        footer->addWidget(msg);
    }
    footer->addStretch();
    auto *apply=command("programApply",editing ? "应用" : "添加效果");
    auto *cancel=command("programCancel","取消");
    for (auto *b : {apply,cancel}) {
        b->setMinimumWidth(90);
        footer->addWidget(b);
    }
    box->addLayout(footer);

    QList<Page> stages;
    QSet<QString> used;
    int row=-1;
    bool updating=false;
    QTimer delay;
    delay.setSingleShot(true);
    auto draft=[&] {
        Arr array;
        for (const auto &p : std::as_const(stages)) array.append(p.value());
        return Obj{{"name",name->text().trimmed()},{"passes",array}};
    };
    auto validate=[&] {
        delay.stop();
        apply->setEnabled(false);
        try {
            const auto graph=program::check(draft(),textures,state);
            const int targets=graph["fbos"].toArray().size();
            diagnosis->setText(QString("通道检查通过    %1 个通道    %2 张中间纹理    %3 张工程贴图")
                               .arg(stages.size()).arg(targets).arg(graph["textures"].toArray().size()));
            apply->setEnabled((!editing || draft()!=original) && (!live || trust->isChecked()));
        } catch (const pkg::Error &e) {
            const auto error=QString::fromUtf8(e.what());
            QString msg;
            if (error.contains("input must reference")) msg="输入只能连接到前面的通道";
            else if (error.contains("Render target never")) msg="有通道的输出未被使用，请检查后续通道的纹理输入";
            else if (error.contains("sampler2D") || error.contains("texture slot")) msg="纹理输入和片元着色器中的采样器需一一对应";
            else if (error.contains("varying")) msg="请核对顶点和片元间的变量名称与类型";
            else if (error.contains("effect name")) msg="请输入效果名称";
            else if (error.contains("final output")) msg="末通道需要原始尺寸";
            else if (error.contains("brackets")) msg="括号不配对";
            else msg="请检查通道";
            diagnosis->setText(msg+"    "+error);
        }
        diagnosis->setToolTip(diagnosis->text().toHtmlEscaped());
    };
    auto changed=[&] {
        if (updating) return;
        apply->setEnabled(false);
        if (live) trust->setChecked(false);
        delay.start(135);
    };
    QObject::connect(&delay,&QTimer::timeout,&d,validate);
    QObject::connect(name,&QLineEdit::textChanged,&d,changed);
    QObject::connect(trust,&QCheckBox::toggled,&d,validate);

    auto append=[&](const Obj &pass) {
        auto *tabs=new QTabWidget;
        auto code=[&](const QString &key,const QString &text) {
            auto *edit=new ShaderEdit(theme);
            edit->setObjectName(key);
            edit->setPlainText(text);
            edit->setProperty("originalText",text);
            QObject::connect(edit,&QPlainTextEdit::textChanged,&d,changed);
            return edit;
        };
        auto *fragment=code("fragmentSource",pass.value("fragment").toString());
        tabs->addTab(fragment,"片元着色器  .frag");
        auto *vp=new QWidget;
        auto *layout=new QVBoxLayout(vp);
        layout->setContentsMargins(0,6,0,0);
        auto *automatic=new QCheckBox("根据输出自动选择投影");
        automatic->setObjectName("programAutoVertex");
        automatic->setToolTip("中间通道直接写入纹理，最后一个通道使用图层的变换矩阵");
        const auto src=pass.value("vertex").toString();
        automatic->setChecked(src=="auto");
        auto *vertex=code("vertexSource",automatic->isChecked() ? QString() : src);
        vertex->setReadOnly(automatic->isChecked());
        layout->addWidget(automatic);
        layout->addWidget(vertex);
        tabs->addTab(vp,"顶点着色器  .vert");
        pages->addWidget(tabs);
        const auto key=pass.value("key").toString();
        stages.append({key,pass.value("inputs").toArray(),pass.value("scale").toInt(),tabs,fragment,vertex,automatic});
        used.insert(key);
        QObject::connect(automatic,&QCheckBox::toggled,&d,[&,vertex](bool useAuto) {
            if (updating || row<0) return;
            vertex->setReadOnly(useAuto);
            if (useAuto) {
                vertex->setProperty("savedText",Page::source(vertex));
                vertex->setPlainText(program::vertex(row==stages.size()-1));
            } else {
                if (vertex->property("savedText").isValid()) {
                    vertex->setPlainText(vertex->property("savedText").toString());
                    vertex->setProperty("originalText",vertex->property("savedText"));
                } else vertex->setProperty("originalText",vertex->toPlainText());
            }
            changed();
        });
    };
    for (const auto &pass : original.value("passes").toArray()) append(pass.toObject());
    auto describe=[](const QString &key){
        if (key=="gain" || key=="p1") return QString("增益");
        if (key=="negative") return QString("反相");
        if (key=="mix") return QString("双输入混合");
        return key;
    };
    auto show=[&](int next) {
        if (next<0 || next>=stages.size()) return;
        updating=true;
        row=next;
        auto &p=stages[row];
        pages->setCurrentWidget(p.tabs);
        up->setEnabled(row>0);
        down->setEnabled(row+1<stages.size());
        del->setEnabled(stages.size()>1);
        add->setEnabled(stages.size()<8);
        less->setEnabled(p.inputs.size()>1);
        more->setEnabled(p.inputs.size()<4);
        scale->setCurrentIndex(scale->findData(p.scale));
        scale->setEnabled(row+1<stages.size() || p.scale!=1);
        for (int k=0;k<sources.size();++k) {
            auto *combo=sources[k];
            combo->clear();
            combo->setEnabled(k<p.inputs.size());
            if (!combo->isEnabled()) { combo->addItem("未使用"); continue; }
            combo->addItem(row ? "上一通道" : "上一通道（原图）","last");
            combo->addItem("原图","source");
            for (int i=0;i<row;++i)
                combo->addItem(QString("%1    %2").arg(i+1,2,10,QChar('0')).arg(describe(stages[i].key)),stages[i].key);
            if (k>0) {
                for (const auto &v : textures) {
                    const auto path=v.toString();
                    combo->addItem("贴图    "+path.mid(10),"tex:"+path);
                    combo->setItemData(combo->count()-1,path.toHtmlEscaped(),Qt::ToolTipRole);
                }
            }
            const auto ref=p.inputs.at(k).toString();
            if (combo->findData(ref)<0) combo->addItem("无效输入    "+ref,ref);
            combo->setCurrentIndex(combo->findData(ref));
            combo->setToolTip(QString("g_Texture%1    ").arg(k)+ref.toHtmlEscaped());
        }
        updating=false;
    };

    auto reload=[&](int next) {
        updating=true;
        QSignalBlocker block(list);
        list->clear();
        for (int i=0;i<stages.size();++i) {
            const auto &p=stages[i];
            const bool final=i==stages.size()-1;
            if (p.automatic->isChecked() && p.vertex->toPlainText()!=program::vertex(final))
                p.vertex->setPlainText(program::vertex(final));
            auto *item=new QTreeWidgetItem(list);
            item->setText(0,QString("%1   %2").arg(i+1,2,10,QChar('0')).arg(describe(p.key)));
            item->setToolTip(0,p.key);
            item->setText(1,final ? "图层" : p.scale==1 ? "1/1" : QString("1/%1").arg(p.scale));
        }
        list->setCurrentItem(list->topLevelItem(next));
        show(next);
        changed();
        validate();
    };
    QObject::connect(list,&QTreeWidget::currentItemChanged,&d,[&](QTreeWidgetItem *item){
        show(list->indexOfTopLevelItem(item));
    });
    QObject::connect(add,&QPushButton::clicked,&d,[&]{
        const auto kind=preset->currentData().toString();
        QString key=kind;
        for (int i=2;used.contains(key);++i) key=kind+QString::number(i);
        append(program::stage(kind,key));
        reload(stages.size()-1);
    });
    QObject::connect(del,&QPushButton::clicked,&d,[&]{
        auto *old=stages.takeAt(row).tabs;
        pages->removeWidget(old);
        old->deleteLater();
        reload(qMin(int(stages.size())-1,row));
    });
    QObject::connect(up,&QPushButton::clicked,&d,[&]{stages.swapItemsAt(row,row-1); reload(row-1);});
    QObject::connect(down,&QPushButton::clicked,&d,[&]{stages.swapItemsAt(row,row+1); reload(row+1);});
    QObject::connect(scale,&QComboBox::currentIndexChanged,&d,[&]{
        if (!updating) { stages[row].scale=scale->currentData().toInt();reload(row); }
    });
    QObject::connect(more,&QPushButton::clicked,&d,[&]{stages[row].inputs.append("source");reload(row);});
    QObject::connect(less,&QPushButton::clicked,&d,[&]{stages[row].inputs.removeLast();reload(row);});
    for (int i=0;i<sources.size();++i) {
        QObject::connect(sources[i],&QComboBox::currentIndexChanged,&d,[&,i]{
            if (updating || row<0) return;
            const QString source=sources[i]->currentData().toString();
            stages[row].inputs.replace(i,source);
            sources[i]->setToolTip(QString("g_Texture%1    ").arg(i)+source.toHtmlEscaped());
            changed();
            validate();
        });
    }
    QObject::connect(cancel,&QPushButton::clicked,&d,&QDialog::reject);
    QObject::connect(apply,&QPushButton::clicked,&d,[&]{validate(); if (apply->isEnabled()) d.accept();});
    reload(0);
    name->selectAll();
    name->setFocus();
    if (d.exec()!=QDialog::Accepted) return {};
    return draft();
}
} // namespace wpe::gui
