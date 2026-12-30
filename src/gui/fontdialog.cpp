// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "fontdialog.h"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace wpe::gui {
namespace {
QString origin(const QString &key)
{
    static const QMap<QString,QString> labels{{"engine","引擎资产"},{"package","工程内"},
                                             {"installed","本机字体"},{"system","系统替代"}};
    return labels.value(key,key);
}

QString reportState(const QJsonObject &row)
{
    const auto status=row.value("details").toObject().value("fontStatus").toString();
    static const QMap<QString,QString> problems{{"missing","未找到字体文件"},{"unreadable","字体文件不可读"},
        {"unsupported","不支持的字体引用"},{"invalid","无效字体"}};
    if (problems.contains(status)) return problems.value(status);
    static const QMap<QString,QString> labels{{"ok","可用"},{"default","默认字体"},
        {"coverage","主字体覆盖不全"},{"library-unset","未指定资产目录"},{"alias-unavailable","本机未安装"},
        {"fallback","使用后备字体"},{"unresolved","仍有缺字"},{"runtime","运行时决定"},
        {"layout-error","无法排版"}};
    return labels.value(row.value("state").toString(),"请核对");
}

QString names(QJsonValue values)
{
    QStringList list;
    for (const auto &v : values.toArray()) list.append(v.toString());
    return list.join("、");
}

QString description(const QJsonObject &row)
{
    const auto meta=row.value("details").toObject();
    QStringList lines;
    lines << QString("工程引用    %1").arg(row.value("font").toString().isEmpty() ?
                                              QString("未指定字体") : row.value("font").toString());
    const auto faces=names(meta.value("drawFamilies")),backup=names(meta.value("fallbackFamilies"));
    if (!faces.isEmpty()) lines << "静态排版    "+faces;
    if (!backup.isEmpty()) lines << "后备字体    "+backup;
    if (meta.value("missingGlyphCount").toInt())
        lines << QString("主字体缺少 %1 种字符    %2").arg(meta.value("missingGlyphCount").toInt())
                  .arg(names(meta.value("missingGlyphs")));
    if (meta.value("unresolvedGlyphCount").toInt())
        lines << QString("排版后仍缺 %1 个字形    %2").arg(meta.value("unresolvedGlyphCount").toInt())
                  .arg(names(meta.value("unresolvedGlyphs")));
    if (meta.value("missingGlyphCount").toInt()>12 || meta.value("unresolvedGlyphCount").toInt()>12)
        lines << "每项最多列出 12 个字符编码。";
    const auto state=row.value("state").toString();
    if (state=="library-unset") lines << "请从“资源”菜单指定 Wallpaper Engine 资产目录后复查。";
    if (state=="layout-error") lines << "文字过长或超出静态排版范围，请检查字号和尺寸。";
    if (state=="resource-error") lines << "请核对工程和引擎目录中的字体文件。静态画布可暂用其他字体。";
    if (state=="alias-unavailable") lines << "请检查本机是否安装工程指定的字体。";
    if (!row.value("bindings").toArray().isEmpty())
        lines << "运行时绑定    "+names(row.value("bindings"))+"    按 F5 查看原生效果";
    return lines.join('\n');
}
} // namespace

scene::ObjectId fontDialog(QWidget *parent,const QJsonObject &report,scene::ObjectId current)
{
    QDialog dialog(parent);
    dialog.setWindowTitle("字体检查");
    dialog.setObjectName("fontReview");
    dialog.resize(834,536);
    dialog.setMinimumSize(620,405);
    auto *column=new QVBoxLayout(&dialog);
    auto *bar=new QHBoxLayout;
    auto *query=new QLineEdit;
    query->setObjectName("fontQuery");
    query->setPlaceholderText("查找图层、字体或字符编码    Ctrl+F");
    query->setClearButtonEnabled(true);
    query->setAccessibleName("查找字体或图层");
    auto *shortcut=new QShortcut(QKeySequence::Find,&dialog);
    QObject::connect(shortcut,&QShortcut::activated,query,[query]{query->setFocus();query->selectAll();});
    auto *only=new QCheckBox("只看需核对项");
    only->setObjectName("fontProblems");
    bar->addWidget(query,1);
    bar->addWidget(only);
    column->addLayout(bar);

    auto *tree=new QTreeWidget;
    tree->setObjectName("fontLayers");
    tree->setAccessibleName("工程文本图层");
    tree->setHeaderLabels({"图层","ID","主字体","来源","检查结果"});
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setTextElideMode(Qt::ElideMiddle);
    tree->setSelectionMode(QAbstractItemView::SingleSelection);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *head=tree->header();
    head->setStretchLastSection(false);
    head->setSectionResizeMode(0,QHeaderView::Stretch);
    head->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    head->setSectionResizeMode(3,QHeaderView::ResizeToContents);
    head->setSectionResizeMode(4,QHeaderView::ResizeToContents);
    head->setMinimumSectionSize(52);
    tree->setColumnWidth(2,210);
    column->addWidget(tree,1);

    auto *summary=new QLabel;
    summary->setObjectName("fontSummary");
    summary->setWordWrap(true);
    column->addWidget(summary);
    auto *details=new QPlainTextEdit(&dialog);
    details->setObjectName("fontDetails");
    details->setReadOnly(true);
    details->setAccessibleName("所选文本的字体与绑定");
    details->ensurePolished();
    details->setFixedHeight(details->fontMetrics().height()*5+18);
    details->setTabChangesFocus(true);
    column->addWidget(details);
    auto *footer=new QHBoxLayout;
    auto *note=new QLabel("检查存档文字，含隐藏图层。按 F5 查看实际播放。");
    note->setObjectName("muted");
    note->setWordWrap(true);
    footer->addWidget(note,1);
    auto *buttons=new QDialogButtonBox;
    auto *locate=buttons->addButton("定位图层",QDialogButtonBox::AcceptRole);
    locate->setObjectName("locateFontLayer");
    buttons->addButton("关闭",QDialogButtonBox::RejectRole);
    footer->addWidget(buttons);
    column->addLayout(footer);
    QTreeWidgetItem *preferred=nullptr,*problem=nullptr;
    int warnings=0;
    for (const auto &v : report.value("layers").toArray()) {
        const auto row=v.toObject(),meta=row.value("details").toObject();
        auto family=meta.value("primaryFamily").toString();
        if (family.isEmpty() || meta.value("fontSource")=="system") family=QFileInfo(row.value("font").toString()).fileName();
        const auto id=row.value("id").toInteger();
        const auto label=row.value("name").toString();
        auto *item=new QTreeWidgetItem(tree,{label.isEmpty() ? QString("文本") : label,QString::number(id),
            family,origin(meta.value("fontSource").toString()),reportState(row)});
        item->setData(0,Qt::UserRole,id);
        const bool needs=row.value("state")!="ok" && row.value("state")!="default";
        item->setData(1,Qt::UserRole,needs);
        item->setData(2,Qt::UserRole,description(row));
        for (int i=0;i<item->columnCount();++i) item->setToolTip(i,item->text(i).toHtmlEscaped());
        if (current && *current==id) preferred=item;
        if (needs) {
            if (!problem) problem=item;
            ++warnings;
        }
    }
    auto describe=[&]{
        const auto *item=tree->currentItem();
        const bool valid=item && !item->isHidden();
        details->setPlainText(valid ? item->data(2,Qt::UserRole).toString() : QString());
        locate->setEnabled(valid);
    };
    auto filter=[&]{
        auto *selected=tree->currentItem();
        const auto key=query->text().simplified();
        QTreeWidgetItem *first=nullptr;
        int matches=0;
        for (int i=0;i<tree->topLevelItemCount();++i) {
            auto *item=tree->topLevelItem(i);
            bool match=key.isEmpty() || item->data(2,Qt::UserRole).toString().contains(key,Qt::CaseInsensitive);
            for (int c=0;!match && c<item->columnCount();++c)
                match=item->text(c).contains(key,Qt::CaseInsensitive);
            if (only->isChecked() && !item->data(1,Qt::UserRole).toBool()) match=false;
            item->setHidden(!match);
            if (!match) continue;
            ++matches;
            if (!first) first=item;
        }
        if (!selected || selected->isHidden()) selected=first;
        tree->setCurrentItem(selected);
        if (selected) tree->scrollToItem(selected);
        summary->setText(!tree->topLevelItemCount() ? "当前工程没有文本图层" :
                         !matches ? "没有匹配的文本图层" :
                         QString("显示 %1 / %2 层    共 %3 种字体引用    %4 层需核对")
                         .arg(matches).arg(tree->topLevelItemCount()).arg(report.value("requestedFonts").toInt()).arg(warnings));
        describe();
    };
    tree->setCurrentItem(preferred ? preferred : problem);
    filter();
    QObject::connect(tree,&QTreeWidget::currentItemChanged,&dialog,describe);
    QObject::connect(query,&QLineEdit::textChanged,&dialog,filter);
    QObject::connect(only,&QCheckBox::toggled,&dialog,filter);
    QObject::connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&]{if (locate->isEnabled()) dialog.accept();});
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted || !locate->isEnabled() || !tree->currentItem()) return {};
    return tree->currentItem()->data(0,Qt::UserRole).toLongLong();
}
} // namespace wpe::gui
