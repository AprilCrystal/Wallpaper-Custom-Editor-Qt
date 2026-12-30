// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "assetdialog.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QTabWidget>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>

namespace wpe::gui {
namespace {
QStringList strings(const QJsonArray &array)
{
    QStringList values;
    for (const auto &item : array) values.append(item.toString());
    return values;
}

QString title(const QString &key)
{
    static const QHash<QString, QString> names{
        {"package", "包内"}, {"engine", "指定目录"}, {"runtime", "运行时"},
        {"compiled", "包内有 TEX"}, {"unresolved", "未定位"}, {"library-unchecked", "待查资产库"},
        {"missing", "缺失"}, {"blocked", "已拦截"}, {"issue", "解析错误"},
        {"mouse", "鼠标交互"}, {"cursorPosition", "光标位置"}, {"cursorOrigin", "位置脚本读取光标"}, {"audio", "音频响应"},
        {"audioBars", "音频条"}, {"script", "脚本"}, {"effect", "特效"}, {"particle", "粒子"},
        {"image", "图像"}, {"model", "模型"}, {"sound", "声音"}, {"font", "字体"},
        {"path", "路径"}, {"texture", "贴图"}, {"material", "材质"}, {"passMaterial", "通道材质"},
        {"vertexShader", "顶点着色器"}, {"fragmentShader", "片元着色器"},
        {"puppet", "骨骼"}, {"childParticle", "子粒子"}, {"dependency", "依赖"}
    };
    return names.value(key, key);
}

struct Row {
    QStringList cells, kinds;
    QString source;
};

// Keep one record per reference, without allocating a widget or item per cell.
class ReportModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    QStringList headers;
    QList<Row> rows;
    QList<int> visible;
    QSet<int> scope;
    bool scoped = false;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : visible.size(); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : headers.size(); }
    QVariant headerData(int column, Qt::Orientation orientation, int role) const override
    {
        if (role == Qt::DisplayRole && orientation == Qt::Horizontal) return headers.value(column);
        return {};
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) return {};
        const auto &text = rows.at(visible.at(index.row())).cells.at(index.column());
        if (role == Qt::ToolTipRole) return "<qt>" + text.toHtmlEscaped() + "</qt>";
        return text;
    }

    void filter(const QString &query, const QString &kind, const QString &source)
    {
        beginResetModel();
        visible.clear();
        for (int i = 0; i < rows.size(); ++i) {
            const auto &r = rows.at(i);
            if ((scoped && !scope.contains(i)) || (!kind.isEmpty() && !r.kinds.contains(kind))
                || (!source.isEmpty() && source != r.source)) continue;
            auto matches = [&](const QString &s) { return s.contains(query, Qt::CaseInsensitive); };
            if (query.isEmpty() || matches(r.source)
                || std::any_of(r.cells.cbegin(), r.cells.cend(), matches)
                || std::any_of(r.kinds.cbegin(), r.kinds.cend(), matches))
                visible.append(i);
        }
        endResetModel();
    }

    // Only direct edges carry an ID. Follow package and library JSON references
    // by path, including dependencies shared between layers and cycles.
    void selectLayer(const QJsonArray &links, qint64 id)
    {
        scoped = id >= 0;
        scope.clear();
        if (!scoped) return;
        QMultiHash<QString, int> children;
        QList<int> queue;
        for (int i = 0; i < links.size(); ++i) {
            const auto link = links.at(i).toObject();
            if (!link.contains("id")) children.insert(link.value("from").toString(), i);
            else if (link.value("id").toInteger() == id) queue.append(i);
        }
        for (int i = 0; i < queue.size(); ++i) {
            const int edge = queue.at(i);
            scope.insert(edge);
            const auto path = links.at(edge).toObject().value("path").toString();
            queue.append(children.values(path));
            children.remove(path);
        }
    }
};

class Page final : public QWidget {
public:
    ReportModel *model = new ReportModel(this);
    QHBoxLayout *bar = new QHBoxLayout;
    QTreeView *view = new QTreeView;
    QLineEdit *search = new QLineEdit;
    QComboBox *type = new QComboBox, *source = new QComboBox;
    QLabel *count = new QLabel;
    QSet<QString> types, sources;

    Page(const QString &name, const QStringList &headers, const QString &placeholder,
         const QList<int> &widths, bool showSources = false)
    {
        auto *layout = new QVBoxLayout(this);
        layout->addLayout(bar);
        search->setObjectName(name + "Search");
        search->setPlaceholderText(placeholder);
        search->setAccessibleName(placeholder);
        search->setClearButtonEnabled(true);
        bar->addWidget(search, 1);
        type->setObjectName(name + "Type");
        type->setAccessibleName("筛选类型");
        type->addItem("全部类型");
        bar->addWidget(type);
        source->setObjectName(name + "Source");
        source->setAccessibleName("筛选来源");
        source->addItem("全部来源");
        bar->addWidget(source);
        source->setVisible(showSources);
        count->setObjectName("muted");
        bar->addWidget(count);
        model->headers = headers;
        view->setObjectName(name);
        view->setModel(model);
        view->setRootIsDecorated(false);
        view->setUniformRowHeights(true);
        view->setTextElideMode(Qt::ElideMiddle);
        view->setSelectionMode(QAbstractItemView::SingleSelection);
        for (int i = 0; i < widths.size(); ++i) view->setColumnWidth(i, widths.at(i));
        view->header()->setStretchLastSection(true);
        layout->addWidget(view, 1);
        connect(search, &QLineEdit::textChanged, this, &Page::refresh);
        connect(type, &QComboBox::currentIndexChanged, this, &Page::refresh);
        connect(source, &QComboBox::currentIndexChanged, this, &Page::refresh);
    }

    void add(const QStringList &cells, const QStringList &kinds, const QString &origin = {})
    {
        model->rows.append(Row{cells, kinds, origin});
        for (const auto &key : kinds) {
            if (types.contains(key)) continue;
            types.insert(key);
            type->addItem(title(key), key);
        }
        if (!origin.isEmpty() && !sources.contains(origin)) {
            sources.insert(origin);
            source->addItem(title(origin), origin);
        }
    }

    void refresh()
    {
        model->filter(search->text().trimmed(), type->currentData().toString(), source->currentData().toString());
        count->setText(QString("%1 / %2").arg(model->rowCount()).arg(model->rows.size()));
    }
};
} // namespace

QString showAssets(QWidget *parent, const QJsonObject &report, const QString &root)
{
    const auto selected = report.value("selectedId").toInteger(-1);
    const auto links = report.value("links").toArray();
    const auto counts = report.value("counts").toObject();
    QDialog dialog(parent);
    dialog.setObjectName("assetDialog");
    dialog.setWindowTitle(selected >= 0 ? QString("图层 %1 的资产").arg(selected) : "场景资产");
    dialog.resize(940, 600);
    auto *layout = new QVBoxLayout(&dialog);
    auto *location = new QHBoxLayout;
    location->addWidget(new QLabel("资产目录"));
    auto *path = new QLineEdit(root);
    path->setObjectName("assetRoot");
    path->setReadOnly(true);
    path->setPlaceholderText("未指定，仅查找包内文件");
    location->addWidget(path, 1);
    layout->addLayout(location);
    auto note = [&](const QString &text) {
        auto *label = new QLabel;
        label->setObjectName("muted");
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setText(text);
        layout->addWidget(label);
    };
    QStringList totals;
    for (auto key : {"package", "engine", "runtime", "missing", "blocked"})
        totals.append(title(key) + " " + QString::number(counts.value(key).toInteger()));
    note("引用统计    " + totals.join("     "));
    totals.clear();
    for (auto key : {"mouse", "cursorPosition", "cursorOrigin", "audio", "audioBars", "particle", "effect"})
        totals.append(title(key) + " " + QString::number(counts.value(key).toInteger()));
    note("图层特征    " + totals.join("     ") + QString("     脚本 %1 条").arg(counts.value("scripts").toInteger()));

    auto *tabs = new QTabWidget;
    tabs->setObjectName("assetTabs");
    layout->addWidget(tabs, 1);
    auto *layers = new Page("assetLayers", {"图层 ID", "静态特征", "特效数", "脚本数", "脚本位置"},
                            "筛选图层 ID、特征或脚本位置", {95, 285, 78, 78});
    auto *refs = new Page("assetLinks", {"图层 ID", "类型", "来源", "引用路径", "引用自"},
                          "筛选路径或类型", {90, 110, 100, 300}, true);
    auto *issues = new Page("assetIssues", {"类型", "路径", "详情"}, "筛选路径或诊断", {110, 330});
    auto *scope = new QComboBox;
    scope->setObjectName("assetLayerFilter");
    scope->addItem("全部图层", qint64(-1));
    refs->bar->insertWidget(0, scope);
    scope->setVisible(selected < 0);
    for (const auto &entry : report.value("layers").toArray()) {
        const auto obj = entry.toObject();
        const auto id = obj.value("id").toInteger();
        const auto kinds = strings(obj.value("kinds").toArray());
        QStringList labels;
        for (const auto &key : kinds) labels.append(title(key));
        layers->add({QString::number(id), labels.join("、"), QString::number(obj.value("effects").toInt()),
                     QString::number(obj.value("scripts").toInt()), strings(obj.value("scriptPointers").toArray()).join("  ")},
                    kinds);
        scope->addItem(QString("图层 %1").arg(id), id);
    }
    for (const auto &entry : links) {
        const auto obj = entry.toObject();
        const auto kind = obj.value("kind").toString(), origin = obj.value("resolution").toString(obj.value("source").toString());
        const auto file = obj.value("path").toString(), from = obj.value("from").toString();
        const auto owner = obj.contains("id") ? QString::number(obj.value("id").toInteger()) : QString("间接");
        refs->add({owner, title(kind), title(origin), file, from}, {kind}, origin);
        if (origin == "unresolved" || origin == "blocked" || origin=="library-unchecked" || origin=="compiled") {
            const auto tex = obj.value("compiledTexture").toString();
            issues->add({title(origin), file, origin=="library-unchecked" ? "尚未指定资产库，引用自 " + from :
                         tex.isEmpty() ? "引用自 " + from : "编辑源未随包提供，已找到 " + tex}, {origin});
        }
    }
    for (const auto &entry : report.value("issues").toArray()) {
        const auto obj = entry.toObject();
        issues->add({title("issue"), obj.value("path").toString(), obj.value("message").toString()}, {"issue"});
    }
    for (auto *page : {layers, refs, issues}) page->refresh();
    tabs->addTab(layers, QString("图层 (%1)").arg(layers->model->rowCount()));
    tabs->addTab(refs, QString("引用 (%1)").arg(refs->model->rowCount()));
    tabs->addTab(issues, QString("检查与说明 (%1)").arg(issues->model->rowCount()));
    if (selected >= 0 && !links.isEmpty()) tabs->setCurrentWidget(refs);
    QObject::connect(scope, &QComboBox::currentIndexChanged, refs, [=] {
        refs->model->selectLayer(links, scope->currentData().toLongLong());
        refs->refresh();
    });
    QObject::connect(layers->view, &QTreeView::activated, tabs, [=](const QModelIndex &index) {
        scope->setCurrentIndex(layers->model->visible.at(index.row()) + 1);
        tabs->setCurrentWidget(refs);
    });
    note("双击图层可查看直接与间接引用。鼠标和音频特征来自静态分析，绑定脚本不会执行。"
         "运行时引用 (runtime) 表示渲染目标或系统字体别名，没有对应的可提取文件。");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText("关闭");
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    QString output;
    if (selected >= 0) {
        auto *extract = buttons->addButton("提取到新目录…", QDialogButtonBox::ActionRole);
        extract->setObjectName("assetExtract");
        extract->setAutoDefault(false);
        QObject::connect(extract, &QPushButton::clicked, &dialog, [&] {
            output = QFileDialog::getSaveFileName(&dialog, "输入尚未创建的目录名", {}, {}, nullptr,
                                                  QFileDialog::DontConfirmOverwrite);
            if (output.isEmpty()) dialog.reject();
            else dialog.accept();
        });
    }
    return dialog.exec() == QDialog::Accepted ? output : QString();
}
} // namespace wpe::gui
