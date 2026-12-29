// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "window.h"
#include "canvas.h"
#include "welcome.h"
#include <QStackedWidget>
#include <QProgressBar>
#include <QTimer>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QShortcut>
#include <QSpinBox>
#include <QTabBar>
#include <QTreeWidget>

namespace wpe::gui {
// Both the model and its archive handle stay on the same worker thread.
class Worker : public QObject {
public:
    std::unique_ptr<scene::Document> doc;
    std::unique_ptr<Renderer> renderer;
};

struct Reply {
    QString path, error;
    QJsonArray nodes, textures;
    QJsonObject cache;
    Preview preview;
};

namespace {
class ElidedLabel final : public QLabel {
public:
    using QLabel::QLabel;
protected:
    void paintEvent(QPaintEvent *e) override
    {
        if (fontMetrics().horizontalAdvance(text()) <= contentsRect().width()) {
            QLabel::paintEvent(e);
            return;
        }
        QPainter p(this);
        p.setPen(palette().windowText().color());
        p.drawText(contentsRect(), alignment(), fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
    }
};

QLabel *label(const QString &text = {}, const char *name = "muted")
{
    auto *l = new ElidedLabel(text);
    l->setObjectName(name);
    l->setTextFormat(Qt::PlainText);
    return l;
}

QHBoxLayout *row(QWidget *w, int h, int v)
{
    auto *line = new QHBoxLayout(w);
    line->setContentsMargins(h, v, h, v);
    line->setSpacing(8);
    w->setAttribute(Qt::WA_StyledBackground);
    return line;
}

QString diagnostic(const QJsonObject &v)
{
    static const QHash<QString, QString> words{
        {"effects", "仅显示基础图像，未模拟特效"}, {"effect-carrier", "跳过承载特效的纯色层"},
        {"puppet", "未模拟骨骼变形"}, {"text", "文本尚未绘制"}, {"particle", "未模拟粒子"},
        {"engine-layer", "需要引擎内置图层"}, {"instanced", "仅预览单个实例"},
        {"3d-rotation", "仅使用平面旋转"}, {"sound", "静态预览不播放声音"},
        {"extra-passes", "仅使用第一张基础贴图"}, {"camera", "未模拟相机运动"},
        {"path", "未模拟路径"}, {"model", "未模拟三维模型"}, {"default-projection", "使用默认画布尺寸"},
        {"resource-error", "读取资源失败"}};
    const auto code = v.value("code").toString();
    const auto id = v.value("id").toInteger();
    auto result = id < 0 ? QString("场景") : QString("图层 %1").arg(id);
    result += "    " + words.value(code, code);
    if (v.contains("detail")) result += "    " + v.value("detail").toString();
    return result;
}
} // namespace

Window::Window(bool light) : theme(Theme::create(light)), worker(new Worker)
{
    setWindowTitle("WPE  ·  壁纸编辑器");
    setWindowIcon(theme.icon(Symbol::Brand));
    setAcceptDrops(true);
    auto f = font();
#ifdef Q_OS_WIN
    f.setFamilies({"Segoe UI Variable", "Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei"});
#endif
    f.setPointSizeF(qMax(12., f.pointSizeF()));
    setFont(f);
    auto palette = this->palette();
    palette.setColor(QPalette::WindowText, theme.primary);
    palette.setColor(QPalette::Text, theme.primary);
    palette.setColor(QPalette::ButtonText, theme.primary);
    palette.setColor(QPalette::Button, theme.control);
    palette.setColor(QPalette::Base, theme.surface);
    palette.setColor(QPalette::Highlight, theme.selection);
    palette.setColor(QPalette::HighlightedText, theme.accent);
    setPalette(palette);
    setStyleSheet(theme.sheet(f.pointSizeF()));
    resize(1280, 820);
    setMinimumSize(700, 520);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    pages = new QStackedWidget;
    outer->addWidget(pages);
    pages->addWidget(welcome());
    workspace = new QWidget;
    auto *layout = new QVBoxLayout(workspace);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header());
    auto *main = new QHBoxLayout;
    main->setSpacing(0);
    panel = sidebar();
    main->addWidget(panel);
    auto *viewer = new QVBoxLayout;
    viewer->setSpacing(0);
    canvas = new Canvas(theme);
    viewer->addWidget(toolbar());
    viewer->addWidget(canvas, 1);
    problems = new QListWidget;
    problems->setAccessibleName(tr("静态预览诊断"));
    problems->setFixedHeight(136);
    problems->hide();
    viewer->addWidget(problems);
    viewer->addWidget(footer());
    main->addLayout(viewer, 1);
    layout->addLayout(main, 1);
    pages->addWidget(workspace);
    busyBar = new QProgressBar;
    busyBar->setTextVisible(false);
    busyBar->setAccessibleName(tr("预览进度"));
    busyBar->hide();
    outer->addWidget(busyBar);
    timer = new QTimer(this);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, [this] {
        ++elapsed;
        const int percent = completed.load();
        if (percent) { busyBar->setRange(0, 100); busyBar->setValue(percent); }
        auto message = percent ? tr("正在合成   %1%").arg(percent) : tr("正在读取资源…");
        if (elapsed >= 10) {
            message += percent ? tr("    预计还需 %1 秒").arg(qMax(1, elapsed * (100 - percent) / percent))
                               : tr("    已用 %1 秒").arg(elapsed);
        }
        status->setText(message);
        notice->setText(message);
    });
    auto *open = new QShortcut(QKeySequence::Open, this);
    connect(open, &QShortcut::activated, this, &Window::choose);
    connect(toggle, &QPushButton::toggled, panel, &QWidget::setVisible);
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, [this] {
        if (issues->isChecked()) issues->setChecked(false);
        else if (cacheButton->isChecked()) cacheButton->setChecked(false);
        else if (!search->text().isEmpty()) search->clear();
    });
    setTabOrder(openButton, exportPng);
    setTabOrder(exportPng, all);
    setTabOrder(all, tabs);
    setTabOrder(tabs, search);
    setTabOrder(search, layers);
    setTabOrder(layers, entries);
    setTabOrder(entries, cacheButton);
    setTabOrder(cacheButton, limit);
    setTabOrder(limit, clear);
    setTabOrder(clear, toggle);
    setTabOrder(controls->findChild<QPushButton *>("fit"), canvas);
    setTabOrder(canvas, issues);
    setTabOrder(issues, problems);

    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    thread.start();
    exportPng->setEnabled(false);
    begin->setFocus();
}

QWidget *Window::welcome()
{
    auto *w = new QWidget;
    auto *layout = new QVBoxLayout(w);
    layout->setContentsMargins(28, 18, 28, 18);
    auto *brand = new QHBoxLayout;
    auto *logo = label();
    logo->setPixmap(windowIcon().pixmap(32, 32));
    brand->addWidget(logo);
    brand->addSpacing(4);
    brand->addWidget(label("WPE", "brand"));
    brand->addSpacing(4);
    brand->addWidget(label(tr("壁纸编辑器")));
    brand->addStretch();
    layout->addLayout(brand);
    layout->addStretch(3);
    auto *art = label();
    art->setPixmap(welcomeArt(theme));
    layout->addWidget(art, 0, Qt::AlignHCenter);
    layout->addSpacing(12);
    layout->addWidget(label(tr("预览壁纸场景"), "headline"), 0, Qt::AlignHCenter);
    layout->addWidget(label(tr("将 scene.pkg 拖入窗口，查看合成画面、图层和贴图")), 0, Qt::AlignHCenter);
    layout->addSpacing(18);
    begin = button(tr("  打开场景包"), "begin", tr("打开场景包  Ctrl+O"));
    begin->setIcon(theme.icon(Symbol::Folder, theme.onAction));
    connect(begin, &QPushButton::clicked, this, &Window::choose);
    layout->addWidget(begin, 0, Qt::AlignHCenter);
    layout->addSpacing(5);
    notice = label("Ctrl + O");
    notice->setWordWrap(true);
    notice->setAlignment(Qt::AlignCenter);
    layout->addWidget(notice);
    layout->addStretch(4);
    layout->addWidget(label(tr("只读预览    ·    不执行场景脚本")), 0, Qt::AlignHCenter);
    return w;
}

void Window::choose()
{
    if (!openButton->isEnabled()) return;
    const auto path = QFileDialog::getOpenFileName(this, tr("打开场景包"), m_path, tr("场景包 (*.pkg)"));
    if (!path.isEmpty()) open(path);
}

void Window::progress(bool active)
{
    m_busy = active;
    begin->setEnabled(!active);
    busyBar->setVisible(active);
    if (active) {
        completed = 0;
        elapsed = 0;
        busyBar->setRange(0, 0);
        notice->setText(tr("正在打开并合成场景…"));
        timer->start();
    } else {
        timer->stop();
    }
}

void Window::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const bool narrow = width() < panel->width() + 620;
    if (narrow != compact) {
        compact = narrow;
        toggle->setChecked(!compact);
    }
    responsive();
}

void Window::responsive()
{
    const int available = width() - (toggle->isChecked() ? panel->width() : 0);
    const int reserve = 365 + fontMetrics().horizontalAdvance("1920 × 1080    water.tex")
                        + (step->isHidden() ? 0 : step->sizeHint().width() + unit->sizeHint().width() + 12);
    const bool dense = available < reserve;
    one->setVisible(!dense);
    dimensions->setVisible(!dense);
    openButton->setText(width() < 800 ? QString() : tr("  打开场景"));
    if (!m_title.isEmpty()) title->setText(m_title);
}

Window::~Window()
{
    ++serial;
    thread.quit();
    thread.wait();
}

QWidget *Window::header()
{
    auto *w = new QWidget;
    w->setObjectName("top");
    auto *bar = row(w, 20, 12);
    auto *logo = label();
    logo->setPixmap(windowIcon().pixmap(32, 32));
    bar->addWidget(logo);
    bar->addWidget(label("WPE", "brand"));
    bar->addSpacing(12);
    bar->addWidget(label({}, "sep"));
    bar->addSpacing(10);
    auto *doc = label();
    doc->setPixmap(theme.icon(Symbol::Document).pixmap(18, 18));
    bar->addWidget(doc);
    project = label({}, "project");
    project->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(project, 1);
    openButton = button(tr("  打开场景"), "open", tr("打开场景包  Ctrl+O"));
    openButton->setIcon(theme.icon(Symbol::Folder));
    connect(openButton, &QPushButton::clicked, this, &Window::choose);
    exportPng = button(tr("  导出 PNG"), "export", tr("将当前预览导出为新的 PNG  Ctrl+Shift+S"));
    exportPng->setShortcut(QKeySequence("Ctrl+Shift+S"));
    exportPng->setIcon(theme.icon(Symbol::Export, theme.onAction));
    connect(exportPng, &QPushButton::clicked, this, &Window::save);
    bar->addWidget(openButton);
    bar->addWidget(exportPng);
    return w;
}

QWidget *Window::sidebar()
{
    auto *w = new QWidget;
    w->setObjectName("rail");
    w->setAttribute(Qt::WA_StyledBackground);
    w->setFixedWidth(qBound(286, fontMetrics().height() * 13, 340));
    auto *layout = new QVBoxLayout(w);
    layout->setContentsMargins(16, 16, 16, 10);
    layout->setSpacing(12);
    all = button("  整张场景", "all", "返回整张场景  Ctrl+1");
    all->setCheckable(true);
    all->setIcon(theme.icon(Symbol::Stack, theme.accent));
    all->setShortcut(QKeySequence("Ctrl+1"));
    connect(all, &QPushButton::clicked, this, [this] { select(nullptr); });
    layout->addWidget(all);
    tabs = new QTabBar;
    tabs->setObjectName("tabs");
    tabs->setDrawBase(false);
    tabs->setExpanding(true);
    tabs->addTab("图层");
    tabs->addTab("TEX");
    layout->addWidget(tabs);
    search = new QLineEdit;
    search->setObjectName("search");
    search->setAccessibleName("筛选图层或贴图");
    search->setClearButtonEnabled(true);
    search->setPlaceholderText("搜索图层   Ctrl+F");
    search->addAction(theme.icon(Symbol::Search), QLineEdit::LeadingPosition);
    auto *find = new QShortcut(QKeySequence::Find, workspace);
    connect(find, &QShortcut::activated, this, [this] {
        toggle->setChecked(true);
        search->setFocus();
        search->selectAll();
    });
    layout->addWidget(search);
    layers = new QTreeWidget;
    entries = new QTreeWidget;
    layers->setObjectName("layers");
    entries->setObjectName("textures");
    for (auto *list : {layers, entries}) {
        list->setAccessibleName(list == layers ? "图层" : "TEX 贴图");
        list->setIndentation(16);
        list->setHeaderHidden(true);
        list->setIconSize({17, 17});
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setUniformRowHeights(true);
        list->setRootIsDecorated(list == layers);
        layout->addWidget(list, 1);
        connect(list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
            if (item) select(item);
        });
    }
    entries->hide();
    connect(tabs, &QTabBar::currentChanged, this, [this](int index) {
        layers->setVisible(!index);
        entries->setVisible(index);
        search->setPlaceholderText(index ? "搜索 TEX   Ctrl+F" : "搜索图层   Ctrl+F");
        search->clear();
        filter();
    });
    connect(search, &QLineEdit::textChanged, this, &Window::filter);
    noMatch = label(tr("没有匹配项，试试其他名称"));
    noMatch->setAlignment(Qt::AlignCenter);
    noMatch->hide();
    layout->insertWidget(3, noMatch);
    auto *cacheRow = new QWidget;
    cacheRow->setObjectName("cacheRow");
    cacheRow->setAttribute(Qt::WA_StyledBackground);
    auto *cacheLayout = new QVBoxLayout(cacheRow);
    cacheLayout->setContentsMargins(2, 8, 2, 6);
    cacheLayout->setSpacing(5);
    cacheButton = button(tr("贴图缓存"), "cache", tr("显示或隐藏缓存设置"));
    cacheButton->setIcon(theme.icon(Symbol::Memory));
    cacheButton->setCheckable(true);
    cacheLayout->addWidget(cacheButton);
    meter = new QProgressBar;
    meter->setRange(0, 100);
    meter->setTextVisible(false);
    meter->setAccessibleName(tr("贴图缓存用量"));
    meter->setValue(0);
    cacheLayout->addWidget(meter);
    settings = new QWidget;
    auto *settingsBar = row(settings, 0, 4);
    limit = new QComboBox;
    limit->setObjectName("limit");
    limit->setAccessibleName(tr("贴图缓存上限"));
    for (int mib : {0, 32, 64, 128, 256, 512, 1024})
        limit->addItem(mib ? tr("%1 MiB").arg(mib) : tr("关闭"), mib);
    limit->setCurrentIndex(3);
    settingsBar->addWidget(limit, 1);
    clear = button(tr("清空缓存"), "quiet");
    clear->setEnabled(false);
    settingsBar->addWidget(clear);
    settings->hide();
    cacheLayout->addWidget(settings);
    layout->addWidget(cacheRow);
    connect(cacheButton, &QPushButton::toggled, settings, &QWidget::setVisible);
    connect(cacheButton, &QPushButton::toggled, this, [this](bool checked) {
        cacheButton->setText(cacheButton->text().chopped(1) + (checked ? "−" : "+"));
    });
    connect(limit, &QComboBox::currentIndexChanged, this, [this] { cache(limit->currentData().toInt()); });
    connect(clear, &QPushButton::clicked, this, [this] { cache(-1); });
    return w;
}

QWidget *Window::toolbar()
{
    auto *w = new QWidget;
    w->setObjectName("strip");
    auto *bar = row(w, 14, 9);
    toggle = button({}, "panel", tr("切换资源侧栏  Ctrl+B"));
    toggle->setIcon(theme.icon(Symbol::Panel));
    toggle->setCheckable(true);
    toggle->setChecked(true);
    toggle->setShortcut(QKeySequence("Ctrl+B"));
    connect(toggle, &QPushButton::toggled, this, [this] { responsive(); });
    bar->addWidget(toggle);
    bar->addWidget(label({}, "sep"));
    bar->addSpacing(5);
    title = label("静态合成", "title");
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    dimensions = label();
    bar->addWidget(title, 1);
    bar->addWidget(dimensions);
    bar->addSpacing(8);
    unit = label();
    step = new QSpinBox;
    step->setObjectName("step");
    step->setKeyboardTracking(false);
    step->setMinimumWidth(82);
    bar->addWidget(unit);
    bar->addWidget(step);
    unit->hide();
    step->hide();
    connect(step, &QSpinBox::valueChanged, this, [this] { load(); });
    controls = new QWidget;
    controls->setObjectName("zoom");
    auto *tools = row(controls, 0, 0);
    tools->setSpacing(5);
    auto *out = button({}, "minus", "缩小  Ctrl+-");
    auto *in = button({}, "plus", "放大  Ctrl++");
    out->setShortcut(QKeySequence::ZoomOut);
    in->setShortcut(QKeySequence::ZoomIn);
    out->setIcon(theme.icon(Symbol::Minus));
    in->setIcon(theme.icon(Symbol::Plus));
    scale = label("100%", "title");
    scale->setMinimumWidth(fontMetrics().horizontalAdvance("3200%") + 4);
    scale->setAlignment(Qt::AlignCenter);
    one = button("1:1", "actual", "原始大小  Ctrl+9");
    one->setShortcut(QKeySequence("Ctrl+9"));
    fit = button("适应", "fit", "适应窗口  Ctrl+0");
    fit->setCheckable(true);
    fit->setIcon(theme.icon(Symbol::Fit, theme.accent));
    fit->setShortcut(QKeySequence("Ctrl+0"));
    tools->addWidget(out);
    tools->addWidget(scale);
    tools->addWidget(in);
    tools->addSpacing(4);
    tools->addWidget(one);
    tools->addWidget(fit);
    bar->addWidget(controls);
    connect(out, &QPushButton::clicked, this, [this] { canvas->zoom(1 / 1.25); });
    connect(in, &QPushButton::clicked, this, [this] { canvas->zoom(1.25); });
    connect(one, &QPushButton::clicked, this, [this] { canvas->zoom(1, true); });
    connect(fit, &QPushButton::clicked, canvas, &Canvas::fit);
    canvas->zoomChanged = [this](int percent, bool active) {
        scale->setText(QString::number(percent) + "%");
        fit->setChecked(active);
    };
    return w;
}

QWidget *Window::footer()
{
    auto *w = new QWidget;
    w->setObjectName("bottom");
    auto *bar = row(w, 16, 4);
    status = label({}, "status");
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(status, 1);
    issues = button(tr("诊断  0"), "issues", tr("展开或折叠诊断"));
    issues->setIcon(theme.icon(Symbol::Info, theme.hint));
    issues->setCheckable(true);
    issues->setEnabled(false);
    connect(issues, &QPushButton::toggled, problems, &QWidget::setVisible);
    bar->addWidget(issues);
    return w;
}

void Window::populate(const QJsonArray &nodes, const QJsonArray &textures)
{
    const QSignalBlocker a(layers), b(entries);
    layers->clear();
    entries->clear();
    tabs->setTabText(0, QString("图层   %1").arg(nodes.size()));
    tabs->setTabText(1, QString("TEX   %1").arg(textures.size()));
    tabs->setCurrentIndex(0);
    search->clear();
    QHash<qint64, QTreeWidgetItem *> items;
    for (const auto &v : nodes) {
        const auto node = v.toObject();
        const auto id = node.value("id").toInteger();
        const auto kind = node.value("kind").toString();
        auto *item = new QTreeWidgetItem;
        const auto name = node.value("name").toString();
        item->setText(0, name.isEmpty() ? QString("%1  #%2").arg(kind).arg(id) : name);
        item->setToolTip(0, QString("#%1    %2\n%3").arg(id).arg(kind, name));
        item->setIcon(0, theme.icon(kind == "image" ? Symbol::Image : kind == "text" ? Symbol::Text
                              : kind == "group" ? Symbol::Group : Symbol::Dot));
        item->setData(0, Qt::UserRole, id);
        items.insert(id, item);
    }
    for (const auto &v : nodes) {
        const auto node = v.toObject();
        auto *item = items.value(node.value("id").toInteger());
        if (auto *parent = items.value(node.value("parent").toInteger(-1))) parent->addChild(item);
        else layers->addTopLevelItem(item);
    }
    layers->expandToDepth(1);
    for (const auto &v : textures) {
        const auto entry = v.toObject().value("entry").toString();
        auto *item = new QTreeWidgetItem(entries);
        item->setText(0, QFileInfo(entry).fileName());
        item->setToolTip(0, entry);
        item->setIcon(0, theme.icon(Symbol::Image));
        item->setData(0, Qt::UserRole, entry);
    }
}

void Window::filter()
{
    auto *list = tabs->currentIndex() ? entries : layers;
    const auto term = search->text().trimmed();
    QSet<QTreeWidgetItem *> shown;
    for (QTreeWidgetItemIterator i(list); *i; ++i) {
        auto *item = *i;
        if (term.isEmpty() || item->toolTip(0).contains(term, Qt::CaseInsensitive)) {
            for (auto *p = item; p && !shown.contains(p); p = p->parent()) {
                shown.insert(p);
                if (p != item && !term.isEmpty()) p->setExpanded(true);
            }
        }
    }
    for (QTreeWidgetItemIterator i(list); *i; ++i)
        (*i)->setHidden(!shown.contains(*i));
    noMatch->setVisible(shown.isEmpty());
    search->setToolTip(shown.isEmpty() ? "无匹配项" : QString("显示 %1 项").arg(shown.size()));
}

void Window::select(QTreeWidgetItem *item)
{
    const QSignalBlocker a(layers), b(entries), c(step);
    m_id.reset();
    m_entry.clear();
    layers->setCurrentItem(item && item->treeWidget() == layers ? item : nullptr);
    entries->setCurrentItem(item && item->treeWidget() == entries ? item : nullptr);
    if (item && item->treeWidget() == layers) m_id = item->data(0, Qt::UserRole).toLongLong();
    if (item && item->treeWidget() == entries) m_entry = item->data(0, Qt::UserRole).toString();
    all->setChecked(!item);
    m_title = item ? item->text(0) : QString("静态合成");
    step->setValue(0);
    step->hide();
    unit->hide();
    load();
}

void Window::open(const QString &path)
{
    if (!path.isEmpty() && openButton->isEnabled()) load(path);
}

void Window::load(const QString &path)
{
    const quint64 ticket = ++serial;
    const auto id = m_id;
    const auto entry = m_entry;
    const int mib = limit->currentData().toInt();
    const int position = step->value();
    const bool movie = m_preview.meta.value("codec") == "MP4";
    progress(true);
    if (!path.isEmpty()) {
        panel->setEnabled(false);
        openButton->setEnabled(false);
        step->setEnabled(false);
        limit->setEnabled(false);
    }
    exportPng->setEnabled(false);
    status->setText(path.isEmpty() ? "正在解码…" : "正在打开并合成场景…");
    QMetaObject::invokeMethod(worker, [this, ticket, path, id, entry, mib, position, movie] {
        const auto report = [this, ticket](int percent) { if (ticket == serial) completed = percent; };
        if (ticket != serial) return;
        Reply reply;
        try {
            if (!path.isEmpty()) {
                auto doc = std::make_unique<scene::Document>(path);
                auto renderer = std::make_unique<Renderer>(*doc);
                renderer->textures.setLimit(mib);
                reply.nodes = doc->tree().value("nodes").toArray();
                reply.textures = renderer->textures.list();
                reply.preview = renderer->scene(0, report);
                worker->renderer = std::move(renderer);
                worker->doc = std::move(doc);
                reply.path = path;
            } else {
                auto &r = *worker->renderer;
                const int frame = movie ? 0 : position, time = movie ? position : 0;
                if (id) reply.preview = r.layer(*id, 0, frame, time);
                else if (!entry.isEmpty()) reply.preview = r.texture(entry, 0, frame, time);
                else reply.preview = r.scene(0, report);
            }
        } catch (const pkg::Error &e) {
            reply.error = QString::fromUtf8(e.what());
        }
        if (worker->renderer) reply.cache = worker->renderer->textures.status();
        QMetaObject::invokeMethod(this, [this, ticket, reply, path] {
            if (ticket != serial) return;
            progress(false);
            panel->setEnabled(!reply.path.isEmpty() || !m_path.isEmpty());
            openButton->setEnabled(true);
            step->setEnabled(true);
            limit->setEnabled(true);
            if (!path.isEmpty() && !reply.error.isEmpty()) {
                notice->setText(tr("无法打开场景。请选择有效的场景包。"));
                notice->setToolTip(reply.error);
                status->setText(tr("打开失败    ") + reply.error);
                status->setToolTip(reply.error);
                exportPng->setEnabled(!m_preview.pixels.isNull());
                if (m_path.isEmpty()) canvas->display({}, "无法打开场景\n\n" + reply.error);
                return;
            }
            apply(reply);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Window::apply(Reply reply)
{
    if (!reply.path.isEmpty()) {
        m_path = reply.path;
        pages->setCurrentWidget(workspace);
        const QFileInfo file(m_path);
        const QString filename = file.fileName() == "scene.pkg" ? file.dir().dirName() + "  /  scene.pkg" : file.fileName();
        project->setText(filename);
        all->setIcon(QIcon(QPixmap::fromImage(reply.preview.pixels.scaled(156, 90, Qt::KeepAspectRatio,
                                                                      Qt::SmoothTransformation))));
        all->setIconSize({68, 38});
        project->setToolTip(m_path);
        populate(reply.nodes, reply.textures);
        m_id.reset();
        m_entry.clear();
        m_title = "静态合成";
        noMatch->setVisible(reply.nodes.isEmpty());
        all->setChecked(true);
        all->setFocus();
    }
    const bool ok = reply.error.isEmpty();
    const bool composite = !m_id && m_entry.isEmpty();
    exportPng->setEnabled(ok);
    controls->setEnabled(ok);
    title->setText(m_title);
    title->setToolTip(m_title);
    status->setToolTip({});
    updateCache(reply.cache);
    problems->clear();
    auto meta = reply.preview.meta;
    const auto notes = meta.value("issues").toArray();
    for (const auto &v : notes) problems->addItem(diagnostic(v.toObject()));
    QString explanation = reply.error;
    if (!ok) {
        if (reply.error == "Layer has no base image") explanation = tr("此图层没有基础贴图。请选择图片图层或返回整张场景。");
        else if (reply.error.startsWith("Engine-only")) explanation = tr("此图层需要引擎支持，暂时无法单独预览。");
        else if (reply.error.startsWith("Cannot decode video")) explanation = tr("此时间点没有可用画面。请调小毫秒值重试。");
        problems->addItem(explanation);
    }
    issues->setEnabled(problems->count() != 0);
    issues->setText(tr("  诊断  %1").arg(problems->count()));
    issues->setAccessibleName(issues->text());
    if (ok && !composite) {
        auto *item = m_id ? layers->currentItem() : entries->currentItem();
        if (item) item->setIcon(0, QIcon(QPixmap::fromImage(reply.preview.pixels.scaled(
            56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
    }
    if (problems->count() == 0) issues->setChecked(false);
    if (!ok) {
        dimensions->clear();
        status->setText("无法预览所选内容");
        status->setToolTip(reply.error);
        canvas->display({}, tr("无法预览所选内容\n\n") + explanation);
        canvas->setAccessibleDescription(explanation);
        responsive();
        m_preview.pixels = {};
        return;
    }
    m_preview = std::move(reply.preview);
    const QString codec = meta.value("codec").toString();
    const bool video = codec == "MP4";
    const auto frames = meta.value("frames").toInt();
    const QSignalBlocker blocker(step);
    step->setVisible(video || frames > 1);
    unit->setVisible(video || frames > 1);
    unit->setText(video ? "毫秒" : "帧");
    step->setAccessibleName(video ? "视频时间（毫秒）" : "图集帧号（从 0 开始）");
    step->setRange(0, video ? 86400000 : qMax(0, frames - 1));
    step->setSingleStep(video ? 100 : 1);
    step->setValue(meta.value(video ? "timeMs" : "frame").toInt());
    auto dim = QString("%1 × %2").arg(m_preview.pixels.width()).arg(m_preview.pixels.height());
    dimensions->setText(composite ? dim : codec + "    " + dim);
    if (composite) {
        status->setText(QString("静态默认值    ·    已绘制 %1 层    ·    隐藏 %2 层")
                            .arg(meta.value("drawn").toInt()).arg(meta.value("hidden").toInt()));
        status->setToolTip("仅使用默认属性，未执行脚本、动画、粒子或着色器");
    } else {
        const auto path = meta.value("entry").toString("纯色图层");
        const auto info = frames ? QString("图集共 %1 帧    ·    ").arg(frames)
                         : m_id ? QString("图层原图    ·    ") : QString();
        status->setText(info + path);
        status->setToolTip(path);
    }
    canvas->setAccessibleDescription(m_title + "  " + dim);
    responsive();
    canvas->display(m_preview.pixels);
}

void Window::cache(int mib)
{
    QMetaObject::invokeMethod(worker, [this, mib] {
        if (!worker->renderer) return;
        auto &store = worker->renderer->textures;
        if (mib < 0) store.clear();
        else store.setLimit(mib);
        const auto state = store.status();
        QMetaObject::invokeMethod(this, [this, state] { updateCache(state); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Window::updateCache(const QJsonObject &state)
{
    const auto bytes = state.value("usedBytes").toInteger();
    const auto capacity = state.value("limitBytes").toInteger();
    meter->setValue(capacity ? int(100 * bytes / capacity) : 0);
    const auto text = capacity ? tr("  缓存   %1 / %2 MiB").arg(locale().toString(bytes / 1048576., 'f', 1))
                                .arg(capacity / 1048576) : tr("  贴图缓存已关闭");
    cacheButton->setText(text + (cacheButton->isChecked() ? "    −" : "    +"));
    cacheButton->setAccessibleName(text + tr("，切换缓存设置"));
    cacheButton->setToolTip(tr("%1 张贴图，命中 %2 次，未命中 %3 次，淘汰 %4 张")
                        .arg(state.value("images").toInt()).arg(state.value("hits").toInteger())
                        .arg(state.value("misses").toInteger()).arg(state.value("evictions").toInteger()));
    clear->setEnabled(state.value("headers").toInt() || state.value("images").toInt());
}

void Window::save()
{
    auto path = QFileDialog::getSaveFileName(this, "导出到新的 PNG 文件", "preview.png", "PNG (*.png)",
                                              nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    if (!path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
    const auto current = m_preview;
    status->setText("正在导出…");
    QMetaObject::invokeMethod(worker, [this, path, current] {
        QString message;
        try {
            pkg::writeNewFile(path, current.png());
            message = "已导出    " + path;
        } catch (const pkg::Error &e) {
            message = "导出失败    " + QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, message] {
            status->setText(message);
            status->setToolTip(message);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Window::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() && event->mimeData()->urls().first().isLocalFile())
        event->acceptProposedAction();
}

void Window::dropEvent(QDropEvent *event)
{
    const auto urls = event->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) {
        open(urls.first().toLocalFile());
        event->acceptProposedAction();
    }
}

} // namespace wpe::gui
