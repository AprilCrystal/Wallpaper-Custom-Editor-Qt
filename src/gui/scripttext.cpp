// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scripttext.h"
#include <QAbstractItemView>
#include <QCompleter>
#include <QKeyEvent>
#include <QPainter>
#include <QSet>
#include <QStringListModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QToolTip>

namespace wpe::gui {
class SourceColors final : public QSyntaxHighlighter {
public:
    SourceColors(QTextDocument *doc,bool dark) : QSyntaxHighlighter(doc)
    {
        auto color=[&](const char *night,const char *day){return QColor(dark ? night : day);};
        formats={{"keyword",color("#d7a9ee","#7a238b")},{"function",color("#ead59a","#78520b")},
                 {"literal",color("#b1d5a4","#236634")},{"string",color("#e4b8a1","#923a0a")},
                 {"comment",color("#94b690","#3c713c")},{"native",color("#85d2c6","#006251")},
                 {"property",color("#a8ceef","#155b9a")}};
    }

    void apply(const QJsonArray &ranges)
    {
        blocks.clear();
        auto block=document()->firstBlock();
        for (const auto &v : ranges) {
            const auto span=v.toObject();
            const auto color=formats.value(span.value("kind").toString());
            const int start=span.value("start").toInt(),end=start+span.value("length").toInt();
            if (start>=end || !color.isValid()) continue;
            while (block.isValid() && block.position()+block.length()<=start) block=block.next();
            for (auto b=block;b.isValid() && b.position()<end;b=b.next()) {
                const int left=qMax(start-b.position(),0),right=qMin(end-b.position(),b.length()-1);
                if (right>left) blocks[b.blockNumber()].append({left,right-left,color});
            }
        }
        rehighlight();
    }
private:
    struct Span { int offset,length; QColor color; };
    QHash<QString,QColor> formats;
    QHash<int,QList<Span>> blocks;
    void highlightBlock(const QString &) override
    {
        const auto it=blocks.constFind(currentBlock().blockNumber());
        if (it!=blocks.constEnd())
            for (const auto &s : it.value()) setFormat(s.offset,s.length,s.color);
    }
};

ScriptText::ScriptText(bool dark,QWidget *owner) : QPlainTextEdit(owner)
{
    setObjectName("scriptText");
    setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont fixed("Consolas");
    fixed.setPointSizeF(10.5);
    fixed.setStyleHint(QFont::Monospace);
    setFont(fixed);
    setTabStopDistance(4*QFontMetricsF(fixed).horizontalAdvance(' '));
    setPlaceholderText("在此输入 SceneScript，或从上方选择模板");
    currentLine=QColor(dark ? "#73a9d8" : "#5f89b0");
    currentLine.setAlpha(23);
    muted=QColor(dark ? "#a2a9b2" : "#636970");
    problem=QColor(dark ? "#ff9d89" : "#a72d17");
    numbers=new QWidget(this);
    numbers->installEventFilter(this);
    colors=new SourceColors(document(),dark);
    connect(this,&QPlainTextEdit::blockCountChanged,this,[this]{margins();});
    connect(this,&QPlainTextEdit::cursorPositionChanged,this,[this]{selection();});
    connect(this,&QPlainTextEdit::updateRequest,this,[this](const QRect &,int){numbers->update();});
    margins();
    completion=new QCompleter(this);
    model=new QStringListModel(completion);
    completion->setModel(model);
    completion->setCaseSensitivity(Qt::CaseInsensitive);
    completion->setWidget(this);
    completion->setCompletionMode(QCompleter::PopupCompletion);
    completion->popup()->setFont(fixed);
    connect(completion,qOverload<const QString &>(&QCompleter::activated),this,[this](const QString &word){
        auto cursor=textCursor();
        const auto size=completion->completionPrefix().size();
        cursor.setPosition(qMax(0,int(cursor.position()-size)),QTextCursor::KeepAnchor);
        if (cursor.selectedText().compare(completion->completionPrefix(),Qt::CaseInsensitive)) return;
        cursor.insertText(word);
        setTextCursor(cursor);
    });
    connect(completion,qOverload<const QString &>(&QCompleter::highlighted),this,[this](const QString &item) {
        if (testAttribute(Qt::WA_DontShowOnScreen) || window()->testAttribute(Qt::WA_DontShowOnScreen)) return;
        const auto detail=details.value(item);
        if (!detail.isEmpty()) QToolTip::showText(viewport()->mapToGlobal(cursorRect().topLeft()-QPoint(0,38)),
                                                   detail.toHtmlEscaped(),this);
        else QToolTip::hideText();
    });
    selection();
}

QString ScriptText::source() const
{
    // QTextDocument::toPlainText normalizes non-breaking spaces inside literals.
    return document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
}

void ScriptText::analyze(const QJsonObject &result)
{
    declarations=result.value("symbols").toArray();
    issues=result.value("diagnostics").toArray();
    colors->apply(result.value("tokens").toArray());
    selection();
    numbers->update();
}

void ScriptText::locate(int offset,int length)
{
    QTextCursor c(document());
    const int end=document()->characterCount()-1;
    c.setPosition(qBound(0,offset,end));
    c.setPosition(qBound(0,offset+length,end),QTextCursor::KeepAnchor);
    setTextCursor(c);
    ensureCursorVisible();
    setFocus();
}

void ScriptText::setFirstLine(int line)
{
    firstLine=qMax(1,line);
    margins();
    numbers->update();
}

void ScriptText::margins()
{
    const int width=18+fontMetrics().horizontalAdvance('9')*qMax(3,int(QString::number(firstLine+blockCount()-1).size()));
    if (viewportMargins().left()!=width) setViewportMargins(width,0,0,0);
    const auto v=viewport()->geometry();
    numbers->setGeometry(v.left()-width,v.top(),width,v.height());
}

void ScriptText::selection()
{
    QList<QTextEdit::ExtraSelection> selections;
    QTextEdit::ExtraSelection line;
    line.cursor=textCursor();
    line.cursor.clearSelection();
    line.format.setProperty(QTextFormat::FullWidthSelection,true);
    line.format.setBackground(currentLine);
    selections.append(line);
    const int length=document()->characterCount()-1;
    for (const auto &item : std::as_const(issues)) {
        const auto issue=item.toObject();
        if (issue.value("severity")!="error" || !length) continue;
        const int start=qBound(0,issue.value("start").toInt(),length-1);
        QTextEdit::ExtraSelection mark;
        mark.cursor=QTextCursor(document());
        mark.cursor.setPosition(start);
        mark.cursor.setPosition(qMin(length,start+qBound(1,issue.value("length").toInt(),256)),QTextCursor::KeepAnchor);
        mark.format.setUnderlineColor(problem);
        mark.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        selections.append(mark);
    }
    setExtraSelections(selections);
    numbers->update();
}

void ScriptText::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    margins();
}

bool ScriptText::eventFilter(QObject *object,QEvent *event)
{
    if (object==numbers && event->type()==QEvent::Paint) { drawGutter(); return true; }
    return QPlainTextEdit::eventFilter(object,event);
}

void ScriptText::drawGutter()
{
    QPainter p(numbers);
    p.setFont(font());
    p.setPen(muted);
    QSet<int> bad;
    for (const auto &item : std::as_const(issues))
        if (item.toObject().value("severity")=="error") bad.insert(item.toObject().value("line").toInt());
    for (auto b=firstVisibleBlock();b.isValid();b=b.next()) {
        const int y=qRound(blockBoundingGeometry(b).translated(contentOffset()).top());
        if (y>numbers->height()) break;
        const int n=b.blockNumber()+1;
        if (bad.contains(n)) p.fillRect(2,y+1,3,fontMetrics().height()-2,problem);
        p.setPen(b==textCursor().block() ? palette().color(QPalette::Text) : muted);
        p.drawText(0,y,numbers->width()-8,fontMetrics().height(),Qt::AlignRight|Qt::AlignVCenter,QString::number(firstLine+n-1));
    }
}

void ScriptText::suggest()
{
    if (!sceneSuggestions) return;
    if (isReadOnly()) return;
    const auto c=textCursor();
    const auto text=c.block().text().left(c.positionInBlock());
    int pos=text.size();
    while (pos>0 && text.size()-pos<256) {
        const auto ch=text.at(pos-1);
        if (!(ch.isLetterOrNumber() || ch=='_' || ch=='$' || ch=='.')) break;
        --pos;
    }
    const auto prefix=text.mid(pos);
    const auto result=api.complete(prefix,prefix.startsWith("engine.userProperties.") ? controls : inputs,declarations);
    details.clear();
    for (const auto &v : result.value("items").toArray()) {
        const auto item=v.toObject();
        details.insert(item.value("name").toString(),item.value("detail").toString());
    }
    if (details.isEmpty()) { completion->popup()->hide(); return; }
    model->setStringList(details.keys());
    completion->setCompletionPrefix(result.value("prefix").toString());
    completion->popup()->setCurrentIndex(completion->completionModel()->index(0,0));
    auto area=cursorRect();
    area.setWidth(qBound(160,completion->popup()->sizeHintForColumn(0)+32,440));
    completion->complete(area);
}

void ScriptText::indent(bool back)
{
    auto c=textCursor();
    if (!back && !c.hasSelection()) { c.insertText("    "); return; }
    const auto first=document()->findBlock(c.selectionStart()).blockNumber();
    const auto last=document()->findBlock(qMax(c.selectionStart(),c.selectionEnd()-1)).blockNumber();
    c.beginEditBlock();
    for (int block=last;block>=first;--block) {
        const auto b=document()->findBlockByNumber(block);
        if (!b.isValid()) continue;
        auto tmp=QTextCursor(b);
        if (!back) tmp.insertText("    ");
        else {
            const auto s=b.text();
            if (s.startsWith('\t')) tmp.deleteChar();
            else for (int i=0;i<4 && i<s.size() && s[i]==' ';++i) tmp.deleteChar();
        }
    }
    c.endEditBlock();
    if (first!=last) {
        c.setPosition(document()->findBlockByNumber(first).position());
        c.setPosition(document()->findBlockByNumber(last).position(),QTextCursor::KeepAnchor);
        c.movePosition(QTextCursor::EndOfBlock,QTextCursor::KeepAnchor);
    }
    setTextCursor(c);
}

void ScriptText::keyPressEvent(QKeyEvent *e)
{
    const auto key=e->key();
    const bool popup=completion->popup()->isVisible();
    if (popup && (key==Qt::Key_Return || key==Qt::Key_Enter || key==Qt::Key_Tab || key==Qt::Key_Escape)) {
        e->ignore();
        return;
    }
    if (!isReadOnly()) {
        if ((e->modifiers()==Qt::ControlModifier && key==Qt::Key_Space) ||
            (e->modifiers()==Qt::AltModifier && key==Qt::Key_Slash)) { suggest(); return; }
        if ((key==Qt::Key_Tab && !e->modifiers()) || key==Qt::Key_Backtab) { indent(key==Qt::Key_Backtab); return; }
        if ((key==Qt::Key_Return || key==Qt::Key_Enter) && !e->modifiers()) {
            auto c=textCursor();
            const auto before=c.block().text().left(c.positionInBlock());
            int length=0;
            while (length<before.size() && before.at(length).isSpace()) ++length;
            c.beginEditBlock();
            c.insertText("\n"+before.left(length)+(before.trimmed().endsWith('{') ? QString("    ") : QString()));
            c.endEditBlock();
            setTextCursor(c);
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(e);
    if (e->text()=="." || (popup && (!e->text().isEmpty() || key==Qt::Key_Backspace))) suggest();
}
} // namespace wpe::gui
