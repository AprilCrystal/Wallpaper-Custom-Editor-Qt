// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "window.h"
#include "canvas.h"
#include "pickmenu.h"
#include "inspector.h"
#include "assetdialog.h"
#include "fontdialog.h"
#include "projectiondialog.h"
#include "camerapathdialog.h"
#include "scene/camerapath.h"
#include "layerdialog.h"
#include "propertydialog.h"
#include "propertydesign.h"
#include "scriptdialog.h"
#include "timelinedialog.h"
#include "particledialog.h"
#include "audiodialog.h"
#include "programdialog.h"
#include "rigdialog.h"
#include "rigbuilder.h"
#include "recoverydialog.h"
#include "wallpaperdialog.h"
#include "scene/recovery.h"
#include "project/wallpaper.h"
#include <QStandardPaths>
#include <QRegularExpression>
#include <QMenu>
#include "scene/effectprogram.h"
#include "scene/audio.h"
#include "scene/particles.h"
#include "preview/projection.h"
#include "preview/media.h"
#include "exportdialog.h"
#include "createdialog.h"
#include "effectpanel.h"
#include "maskdialog.h"
#include "scene/components.h"
#include "scene/authoring.h"
#include "scene/effects.h"
#include "scene/assets.h"
#include "scene/typography.h"
#include "native/preview.h"
#include <QPainter>
#include <QMessageBox>
#include <QSettings>
#include <QCloseEvent>
#include <QMouseEvent>
#include <QInputDialog>
#include <QActionGroup>
#include <QDockWidget>
#include <QHeaderView>
#include <QMenuBar>
#include <QScreen>
#include <QStyleHints>
#include <QApplication>
#include <QSlider>
#include <QStatusBar>
#include <QToolBar>
#include <cmath>
#include <utility>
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
    scene::Recovery recovery;
    // Only inspect inactive standalone projects here. Their active documents
    // and backup writers belong to the modal editor's worker thread.
    scene::Recovery videos{{},scene::Recovery::Kind::Video},pages{{},scene::Recovery::Kind::Web};
    scene::Recovery &history(const QString &type)
    { return type=="web" ? pages : type=="video" ? videos : recovery; }
    QString localData;
    std::atomic_bool orderlyClose=false;
    ~Worker() override { recovery.finish(orderlyClose.load()); }
    NativePreview player;
    std::optional<QList<qint64>> newSelection;
};

struct Reply {
    QString path, error, editError;
    QString newTitle;
    bool videoImported=false, sameImage=false, restored=false;
    bool structural = false;
    std::optional<QList<qint64>> newSelection;
    QJsonObject history, projectControls, sceneRoot;
    Layout layout;
    QJsonArray nodes, textures;
    QHash<qint64, QImage> thumbnails;
    QJsonObject cache;
    Preview preview;
    void render(scene::Document &doc, Renderer &renderer, const std::function<void(int)> &progress = {})
    {
        nodes = doc.tree().value("nodes").toArray();
        textures = renderer.textures.list();
        preview = renderer.scene(0, progress, [&](qint64 id, const Preview &layer) {
            if (thumbnails.size() < 1024)
                thumbnails.insert(id, layer.pixels.scaled(96, 58, Qt::KeepAspectRatio, Qt::FastTransformation));
        }, &layout);
        history = doc.status();
        cache = renderer.textures.status();
    }
};

namespace {
QIcon thumbnail(const QImage &image,bool video=false)
{
    QPixmap pixmap(96, 58);
    QPainter painter(&pixmap);
    for (int y = 0; y < 58; y += 8)
        for (int x = 0; x < 96; x += 8) {
            const int shade = ((x + y) / 8) % 2 ? 177 : 210;
            painter.fillRect(x, y, 8, 8, QColor(shade, shade, shade));
        }
    const QSize target = image.size().scaled(pixmap.size(), Qt::KeepAspectRatio);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRect((96 - target.width()) / 2, (58 - target.height()) / 2,
                            target.width(), target.height()), image);
    if (video) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0,0,0,180));
        painter.drawRoundedRect(QRectF(3,28,31,27),3,3);
        painter.setBrush(Qt::white);
        painter.drawPolygon(QPolygonF{{13,32},{28,41.5},{13,51}});
    }
    painter.end();
    return QIcon(pixmap);
}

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
        {"effects", "静态画布仅显示底图，按 F5 查看原生效果"}, {"effect-carrier", "跳过承载特效的纯色层"},
        {"glyph-fallback", "主字体缺少部分字符"}, {"glyph-missing","静态排版仍有缺字"},
        {"font-file","字体文件缺失、不可用或受限，静态画布暂用系统字体"},
        {"system-font", "以系统字体近似绘制文本"}, {"puppet", "静态画布仅显示底图，Ctrl+F11 编辑网格，F5 查看原生变形"}, {"text", "文本尚未绘制"}, {"particle", "静态画布不播放粒子，按 F5 查看"},
        {"engine-layer", "引擎合成层没有独立底图，按 F5 查看"}, {"instanced", "仅预览单个实例"},
        {"3d-rotation", "仅使用平面旋转"}, {"sound", "静态预览不播放声音"},
        {"extra-passes", "仅使用第一张基础贴图"}, {"camera", "未模拟相机运动"},
        {"path", "未模拟路径"}, {"model", "未模拟三维模型"}, {"default-projection", "使用默认画布尺寸"},
        {"script-position","位置由脚本控制，静态显示基础坐标，按 F5 查看"},
        {"off-canvas","按静态坐标位于画布外，请检查父组位置和脚本"},
        {"blend-fallback","静态画布简化了混合模式，按 F5 查看"},
        {"resource-error", "读取资源失败"}};
    const auto code = v.value("code").toString();
    const auto id = v.value("id").toInteger();
    auto result = id < 0 ? QString("场景") : QString("图层 %1").arg(id);
    result += "    " + words.value(code, code);
    if (v.contains("detail") && code!="engine-layer") result += "    " + v.value("detail").toString();
    return result;
}
} // namespace

Window::Window(QString style, QString mode)
    : layoutName(std::move(style)), colorMode(std::move(mode)), theme(Theme::create(false)), worker(new Worker)
{
    setWindowTitle(tr("WPE — 壁纸编辑器"));
    setAcceptDrops(true);
    auto f = font();
#ifdef Q_OS_WIN
    f.setFamilies({"Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei"});
#endif
    f.setPointSizeF(qMax(12., f.pointSizeF()));
    setFont(f);
    setMinimumSize(700, 480);
    const auto available = screen()->availableGeometry().size() - QSize(32, 60);
    resize(QSize(1280, 820).boundedTo(available));

    workspace = new QWidget;
    setCentralWidget(workspace);
    canvas = new Canvas(theme);
    panel = new QDockWidget(tr("图层与贴图"), this);
    panel->setObjectName("assets");
    panel->setTitleBarWidget(new QWidget);
    panel->setFeatures(QDockWidget::NoDockWidgetFeatures);
    panel->setWidget(sidebar());
    panel->setMinimumWidth(212);
    addDockWidget(Qt::LeftDockWidgetArea, panel);
    resizeDocks({panel}, {qMax(268, fontMetrics().height() * 12)}, Qt::Horizontal);

    inspector = new QDockWidget(tr("预览属性"), this);
    inspector->setObjectName("propertyDock");
    inspector->setTitleBarWidget(new QWidget);
    inspector->setFeatures(QDockWidget::NoDockWidgetFeatures);
    auto *right=new QWidget;
    auto *column=new QVBoxLayout(right);
    column->setContentsMargins(0,0,0,0);
    column->setSpacing(0);
    inspectorTabs=new QTabBar;
    inspectorTabs->setObjectName("propertyTabs");
    inspectorTabs->addTab("属性");
    inspectorTabs->addTab("效果");
    column->addWidget(inspectorTabs);
    propertyPage=properties();
    column->addWidget(propertyPage,1);
    effectsPanel=new EffectPanel;
    effectsPanel->hide();
    column->addWidget(effectsPanel,1);
    inspector->setWidget(right);
    connect(inspectorTabs,&QTabBar::currentChanged,this,[this](int page) {
        propertyPage->setVisible(page==0);
        effectsPanel->setVisible(page==1);
        if (page==1) {
            resizeDocks({inspector},{278},Qt::Horizontal);
            refreshEffects();
        }
    });
    effectsPanel->browseTexture=[this](const QString &entry) {
        if (nativeMode) {
            status->setText(tr("请先按 F5 停止动态预览，再查看单张 TEX"));
            return;
        }
        for (int i=0;i<entries->topLevelItemCount();++i) {
            auto *item=entries->topLevelItem(i);
            if (item->data(0,Qt::UserRole).toString()!=entry) continue;
            toggle->setChecked(true);
            tabs->setCurrentIndex(1);
            entries->setCurrentItem(item);
            return;
        }
    };
    effectsPanel->particles=[this]{showParticleEditor();};
    effectsPanel->add=[this]{ chooseEffect(); };
    effectsPanel->custom=[this]{showProgram(false);};
    effectsPanel->submit=[this](const QString &op,const QJsonObject &args){
        if (!selected || selected!=requestedStack || !effectsPanel->isEnabled()) return;
        if (op=="effect_update" && nativeMode && liveSurface->editing() && !stopping && !m_busy) {
            adjustingLayers={*selected};
            effectChanges.append(args);
            scheduleAdjustment(200);
            if (effectChanges.size()>=256) flushAdjustment();
            return;
        }
        if (liveSurface->adjusting) { flushAdjustment(); return; }
        if (op=="paint_mask") {
            auto request=args;
            request.insert("id",*selected);
            openMask(request);
            return;
        }
        change([id=*selected,op,args](scene::Document &doc){
            if (op=="particle_update") scene::updateParticle(doc,id,args.value("parameters").toObject());
            else if (op=="component_follow") scene::followCursor(doc,id,args.value("enabled").toBool());
            else scene::editEffect(doc,id,op,args);
        });
    };
    inspector->setMinimumWidth(206);
    addDockWidget(Qt::RightDockWidgetArea, inspector);
    resizeDocks({inspector}, {238}, Qt::Horizontal);
    inspector->hide();
    auto *layout = new QVBoxLayout(workspace);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(toolbar());
    layout->addWidget(canvas, 1);
    liveSurface = new LiveSurface;
    liveSurface->changed = [this] { nativeStatus(); };
    adjustmentTimer.setSingleShot(true);
    connect(&adjustmentTimer,&QTimer::timeout,this,&Window::flushAdjustment);
    liveSurface->nudgeBy=[this](QPointF amount) {
        if (!nativeMode || !selected || m_busy || stopping || !liveSurface->editing() || !effectChanges.isEmpty()) return;
        adjustingLayers=canvas->group;
        shift+=amount;
        liveSurface->previewShift(shift);
        scheduleAdjustment(750); // Watchdog in case focus leaves before key release.
    };
    liveSurface->nudgeEnd=[this] { if (effectChanges.isEmpty()) adjustmentTimer.start(155); };
    canvas->listHits=liveSurface->listHits=[this](QPointF point,QPoint global) {
        if (m_busy || stopping || liveSurface->adjusting || (nativeMode && !liveSurface->editing())) return;
        const auto &layout=canvas->sceneLayout();
        const auto hits=nativeMode ? layout.hits(point,liveSurface->currentFrame(),&liveDefaults) : layout.hits(point);
        const quint64 ticket=serial;
        showPickMenu(this,global,layout,hits,selected,[this,ticket](LivePick hit) {
            if (ticket!=serial || m_busy || stopping || liveSurface->adjusting ||
                (nativeMode && !liveSurface->editing()) || !hit.id || !canvas->sceneLayout().index.contains(*hit.id)) return;
            canvas->group.clear();
            pickLayers(hit.id,false);
            if (nativeMode && hit.id==selected) liveSurface->setHitTransform(hit.correction);
            if (hit.boundsOnly) status->setText(tr("按图层边界选中    此处没有可确认的像素"));
            else if (hit.matched) status->setText(tr("按原生帧定位    选框为点击时位置"));
            else if (hit.projected) status->setText(tr("按工程投影选中    变换写入基础属性"));
        });
    };
    liveSurface->pick = [this](QPointF point,bool toggle) {
        auto hit=canvas->sceneLayout().hits(point,liveSurface->currentFrame(),&liveDefaults).primary;
        if (!toggle && !hit.matched && !hit.projected) hit.id=canvas->sceneLayout().selectedGroup(hit.id,selected);
        pickLayers(hit.id,toggle);
        if ((hit.matched || hit.projected) && hit.id==selected) {
            liveSurface->setHitTransform(hit.correction);
            status->setText(hit.matched ? tr("按原生帧定位    选框为点击时位置，变换写入基础属性") :
                                          tr("按工程投影定位    变换写入基础属性"));
        } else if (selected && canvas->selection() && canvas->selection()->moving) {
            status->setText(tr("按文档位置选中    此图层的位置由脚本控制"));
        }
    };
    liveSurface->transformLayer = [this](QJsonObject fields) {
        if (!selected || stopping || !liveSurface->editing()) return;
        change([id=*selected,fields](scene::Document &doc) { editLayer(doc,id,fields); });
    };
    liveSurface->moveBy = [this](QPointF motion) {
        if (!selected || stopping || !liveSurface->editing()) return;
        change([ids=canvas->group,motion](scene::Document &doc) { moveLayers(doc,ids,motion); });
    };
    layout->addWidget(liveSurface, 1);
    liveSurface->hide();
    problems = new QListWidget;
    problems->setObjectName("previewNotes");
    problems->setAccessibleName(tr("静态预览诊断"));
    problems->setFixedHeight(136);
    problems->hide();
    layout->addWidget(problems);
    busyBar = new QProgressBar;
    busyBar->setTextVisible(false);
    busyBar->setAccessibleName(tr("预览进度"));
    busyBar->hide();
    layout->addWidget(busyBar);

    auto *tools = addToolBar(tr("文件与视图"));
    tools->setObjectName("fileBar");
    tools->setMovable(false);
    auto *hero = label(tr("画布编辑"), "hero");
    hero->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    heading = tools->addWidget(hero);
    openButton = button(tr(" 打开…"), "open", tr("打开项目或场景包  Ctrl+O"));
    connect(openButton, &QPushButton::clicked, this, &Window::choose);
    exportPng = button(tr(" 导出 PNG…"), "export", tr("导出当前图像  Ctrl+Shift+S"));
    connect(exportPng, &QPushButton::clicked, this, &Window::save);
    tools->addWidget(openButton);
    tools->addWidget(exportPng);
    tools->addSeparator();
    toggle = button({}, "panel", tr("切换资源侧栏  Ctrl+B"));
    toggle->setCheckable(true);
    toggle->setChecked(true);
    connect(toggle, &QPushButton::toggled, panel, &QWidget::setVisible);
    connect(toggle, &QPushButton::toggled, this, [this] { responsive(); });
    tools->addWidget(toggle);
    one = button("1:1", "actual", tr("一个图像像素对应一个屏幕像素  Ctrl+9"));
    fit = button(tr(" 适应窗口"), "fit", tr("适应窗口  Ctrl+0"));
    fit->setCheckable(true);
    tools->addWidget(one);
    tools->addWidget(fit);
    connect(one, &QPushButton::clicked, this, [this] { canvas->zoom(1, true); });
    connect(fit, &QPushButton::clicked, this, [this] {
        if (nativeMode) liveSurface->resetZoom();
        else canvas->fit();
    });
    tools->addSeparator();
    unit = label();
    step = new QSpinBox;
    step->setObjectName("step");
    step->setKeyboardTracking(false);
    step->setMinimumWidth(94);
    auto *position = new QWidget;
    auto *selector = row(position, 0, 0);
    selector->addWidget(unit);
    selector->addWidget(step);
    tools->addWidget(position);
    unit->hide();
    step->hide();
    connect(step, &QSpinBox::valueChanged, this, [this] { load(); });

    statusBar()->setSizeGripEnabled(true);
    status = label(tr("就绪"), "status");
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addWidget(status, 1);
    statusBar()->addPermanentWidget(footer());
    menus();
    tools->insertAction(tools->actions().at(1), newAction);
    tools->addAction(importAction);
    tools->addAction(videoAction);
    tools->addAction(componentAction);
    tools->addAction(effectAction);
    tools->addAction(saveAction);
    tools->addAction(undoAction);
    tools->addAction(redoAction);
    canvas->picked = [this](scene::ObjectId id,bool toggle) { pickLayers(id,toggle); };
    editor->openStyle = [this] { styleAction->trigger(); };
    editor->assets = [this] { assetReport(selected); };
    editor->draftChanged = [this] { updateActions(); };
    canvas->finishedPicking = [this] { inspectorAction->setChecked(true); };
    canvas->live = [this](const Layer &layer) { editor->display(layer, true); };
    canvas->edited = editor->edited = [this](qint64 id, QJsonObject fields) {
        if (fields.contains("dx") && canvas->group.size()>1) {
            change([ids=canvas->group,fields](scene::Document &doc) {
                moveLayers(doc,ids,{fields.value("dx").toDouble(),fields.value("dy").toDouble()});
            });
        } else change([id, fields](scene::Document &doc) { editLayer(doc, id, fields); });
    };
    updateActions();
    setLook();
    timer = new QTimer(this);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, this, [this] {
        ++elapsed;
        if (nativeMode) {
            status->setText(tr("正在连接原生播放器    已用 %1 秒    Esc 取消").arg(elapsed));
            return;
        }
        const int percent = completed.load();
        if (percent) { busyBar->setRange(0, 100); busyBar->setValue(percent); }
        auto message = percent ? tr("正在合成   %1%").arg(percent) : tr("正在读取资源…");
        if (elapsed >= 10)
            message += percent ? tr("    预计还需 %1 秒").arg(qMax(1, elapsed * (100 - percent) / percent))
                               : tr("    已用 %1 秒").arg(elapsed);
        status->setText(message);
    });
    connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, [this] {
        if (liveSurface->adjusting) { cancelAdjustment(); return; }
        if (nativeMode && liveSurface->cancelGesture()) return;
        if (nativeMode) { stopNative(); return; }
        if (canvas->cancel()) return;
        if (issues->isChecked()) issues->setChecked(false);
        else if (cacheButton->isChecked()) cacheButton->setChecked(false);
        else if (!search->text().isEmpty()) search->clear();
        else if (selected && !m_busy) select(nullptr);
    });
    setTabOrder(openButton, exportPng);
    setTabOrder(exportPng, toggle);
    setTabOrder(toggle, one);
    setTabOrder(one, fit);
    setTabOrder(fit, step);
    setTabOrder(step, tabs);
    setTabOrder(tabs, search);
    setTabOrder(search, all);
    setTabOrder(all, layers);
    setTabOrder(layers, entries);
    setTabOrder(entries, cacheButton);
    setTabOrder(cacheButton, limit);
    setTabOrder(limit, clear);
    setTabOrder(clear, canvas);
    setTabOrder(canvas, issues);
    setTabOrder(issues, problems);
    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    thread.start();
    panel->widget()->setEnabled(false);
    for (auto *b : {exportPng, fit, one}) b->setEnabled(false);
    controls->setEnabled(false);
    canvas->display({}, tr("Ctrl+N 新建场景    ·    Ctrl+O 打开项目\n\n也可拖入 MP4、project.json 或 scene.pkg"));
    openButton->setFocus();
}

void Window::setLook()
{
    const bool studio = layoutName == "studio";
    const bool light = colorMode == "light" || (colorMode == "system" &&
        QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light);
    theme = Theme::create(light, studio);
    heading->setVisible(studio && width() >= 920);
    const int margin = studio ? 14 : 0;
    workspace->layout()->setContentsMargins(0, 0, 0, margin);
    panel->setContentsMargins(margin, 0, 0, margin);
    inspector->setContentsMargins(0, 0, margin, margin);
    for (auto *list : {layers, entries}) {
        list->setHeaderHidden(studio);
        list->setIconSize(studio ? QSize(46, 28) : QSize(38, 23));
    }
    auto p = palette();
    p.setColor(QPalette::WindowText, theme.primary);
    p.setColor(QPalette::Window, theme.surface);
    p.setColor(QPalette::Text, theme.primary);
    p.setColor(QPalette::ButtonText, theme.primary);
    p.setColor(QPalette::Button, theme.control);
    p.setColor(QPalette::Base, theme.control);
    p.setColor(QPalette::Highlight, theme.selection);
    p.setColor(QPalette::HighlightedText, theme.accent);
    setPalette(p);
    setStyleSheet(theme.sheet(font().pointSizeF(), studio));
    setWindowIcon(theme.icon(Symbol::Brand));
    openButton->setIcon(theme.icon(Symbol::Folder));
    exportPng->setIcon(theme.icon(Symbol::Export));
    fit->setIcon(theme.icon(Symbol::Fit));
    toggle->setIcon(theme.icon(Symbol::Panel, theme.accent));
    cacheButton->setIcon(theme.icon(Symbol::Memory));
    issues->setIcon(theme.icon(Symbol::Info, theme.hint));
    controls->findChild<QPushButton *>("plus")->setIcon(theme.icon(Symbol::Plus));
    controls->findChild<QPushButton *>("minus")->setIcon(theme.icon(Symbol::Minus));
    if (m_path.isEmpty()) all->setIcon(theme.icon(Symbol::Stack));
    for (auto *action : search->actions()) action->setIcon(theme.icon(Symbol::Search));
    for (auto *list : {layers, entries}) {
        for (QTreeWidgetItemIterator i(list); *i; ++i) {
            auto *item = *i;
            const auto symbol = item->data(0, Qt::UserRole + 1);
            if (!symbol.isNull()) item->setIcon(0, theme.icon(Symbol(symbol.toInt())));
        }
    }
    liveSurface->backdrop = theme.backdrop;
    canvas->setLook(theme);
    refreshInspector();
}

void Window::menus()
{
    auto *file = menuBar()->addMenu(tr("文件(&F)"));
    auto *edit = menuBar()->addMenu(tr("编辑(&E)"));
    auto *layerMenu = menuBar()->addMenu(tr("图层(&L)"));
    auto *view = menuBar()->addMenu(tr("视图(&V)"));
    auto *play = menuBar()->addMenu(tr("播放(&P)"));
    auto *assets = menuBar()->addMenu(tr("资源(&R)"));
    auto *themeMenu = menuBar()->addMenu(tr("外观(&A)"));
    auto link = [](QMenu *menu, const QString &text, QPushButton *target, QKeySequence key = {}) {
        auto *action = menu->addAction(text);
        action->setShortcut(key);
        QObject::connect(action, &QAction::triggered, target, &QPushButton::click);
        QObject::connect(menu, &QMenu::aboutToShow, action, [=] {
            action->setEnabled(target->isEnabled());
            action->setCheckable(target->isCheckable());
            action->setChecked(target->isChecked());
        });
        QObject::connect(menu, &QMenu::aboutToHide, action, [action] { action->setEnabled(true); });
    };
    newAction = file->addAction(tr("新建场景…"), QKeySequence::New, this, &Window::createScene);
    newAction->setObjectName("newScene");
    newAction->setIconText(tr("新建…"));
    importAction = layerMenu->addAction(tr("导入图片…"), QKeySequence("Ctrl+I"), this, [this] {
        const auto file = QFileDialog::getOpenFileName(this, tr("导入图片"), {},
            tr("图片 (*.png *.jpg *.jpeg *.bmp)"));
        if (!file.isEmpty()) importPicture(file);
    });
    importAction->setObjectName("importImage");
    videoAction=layerMenu->addAction(tr("导入视频…"),QKeySequence("Ctrl+Alt+V"),this,[this] {
        const auto path=QFileDialog::getOpenFileName(this,tr("导入视频图层"),{},
            tr("视频与视频工程 (*.mp4 project.json);;视频 (*.mp4);;视频工程 (project.json)"));
        if (!path.isEmpty()) importVideo(path);
    });
    videoAction->setObjectName("importVideo");
    videoAction->setToolTip(tr("导入 MP4 或视频壁纸。没有打开场景时按视频尺寸新建。"));
    videoAction->setIconText(tr("导入视频"));
    componentAction=layerMenu->addAction(tr("添加原生组件…"),QKeySequence("Ctrl+Shift+I"),this,&Window::addComponent);
    componentAction->setIconText("组件…");
    componentAction->setObjectName("addComponent");
    componentAction->setToolTip("添加原生粒子、音频条或鼠标跟随组件");
    auto *createMenu=new QMenu(createLayerButton);
    createLayerButton->setMenu(createMenu);
    auto addDesign=[&](const QString &key,const QString &title,const QKeySequence &shortcut) {
        auto *action=layerMenu->addAction(title,shortcut,this,[this,key]{ designLayer(key); });
        action->setObjectName("create_"+key);
        createMenu->addAction(action);
        createLayerActions.append(action);
    };
    addDesign("text",tr("新建文本图层…"),QKeySequence("Ctrl+T"));
    addDesign("solid",tr("新建纯色图层…"),{});
    addDesign("compose",tr("新建合成图层…"),{});
    styleAction=layerMenu->addAction(tr("编辑图层样式…"),QKeySequence("Ctrl+Alt+T"),this,[this] {
        const auto *layer=canvas->selection();
        if (!layer || !selected) return;
        const auto path=plain(layer->object.value("image")).toString();
        designLayer(plain(layer->object.value("text")).isString() ? "text" :
                    path=="models/util/solidlayer.json" ? "solid" : "compose",selected);
    });
    styleAction->setObjectName("styleLayer");
    layers->addAction(styleAction);
    createMenu->addSeparator();
    for (auto *action : {importAction,videoAction,componentAction}) createMenu->addAction(action);
    layerMenu->addSeparator();
    stackAction=layerMenu->addAction(tr("编辑效果与遮罩"),QKeySequence("F7"),this,&Window::showEffects);
    stackAction->setObjectName("editEffects");
    layers->addAction(stackAction);
    particleAction=layerMenu->addAction(tr("粒子系统…"),QKeySequence("Ctrl+F10"),this,&Window::showParticleEditor);
    particleAction->setObjectName("editParticles");
    particleAction->setToolTip(tr("编辑所选图层的粒子系统和实例参数"));
    layers->addAction(particleAction);
    rigAction=layerMenu->addAction(tr("骨骼与网格…"),QKeySequence("Ctrl+F11"),this,&Window::showRig);
    rigAction->setObjectName("editRig");
    rigAction->setToolTip(tr("编辑所选骨骼图层，或从场景中选择可用模型"));
    layers->addAction(rigAction);
    newRigAction=layerMenu->addAction(tr("创建骨骼网格…"),QKeySequence("Ctrl+Shift+F11"),this,&Window::newRig);
    newRigAction->setObjectName("newRig");
    newRigAction->setToolTip(tr("在当前图片上放置骨骼、分配权重并创建动作"));
    layers->addAction(newRigAction);
    effectAction = layerMenu->addAction(tr("添加效果…"), QKeySequence("Ctrl+Shift+F"), this, &Window::chooseEffect);
    effectAction->setObjectName("addEffect");
    effectAction->setToolTip(tr("选中图片或文本图层后添加 Wallpaper Engine 效果"));
    programAction=layerMenu->addAction(tr("自定义效果…"),QKeySequence("F12"),this,[this]{showProgram(false);});
    programAction->setObjectName("editProgram");
    programAction->setToolTip(tr("编辑选中的自定义效果，未选中时新建"));
    newProgramAction=layerMenu->addAction(tr("新建自定义效果…"),QKeySequence("Shift+F12"),this,[this]{showProgram(true);});
    newProgramAction->setObjectName("newProgram");
    layers->addAction(programAction);
    layers->setContextMenuPolicy(Qt::ActionsContextMenu);
    auto operation=[&](QString key,QString text,QString shortcut) {
        auto *action=layerMenu->addAction(text,QKeySequence(shortcut),this,[this,key]{ arrangeLayers(key); });
        action->setObjectName("layer_"+key);
        layers->addAction(action);
        layerActions.insert(key,action);
    };
    layerMenu->addSeparator();
    operation("duplicate",tr("复制图层"),"Ctrl+J");
    operation("delete",tr("删除图层"),"Delete");
    operation("group",tr("编组"),"Ctrl+Alt+G");
    operation("lock",tr("锁定图层"),"Ctrl+Shift+L");
    layerMenu->addSeparator();
    operation("front",tr("置于顶层"),"Ctrl+Shift+]");
    operation("up",tr("上移一层"),"Ctrl+]");
    operation("down",tr("下移一层"),"Ctrl+[");
    operation("back",tr("置于底层"),"Ctrl+Shift+[");
    link(file, tr("打开项目或场景包…"), openButton, QKeySequence::Open);
    wallpaperAction=file->addAction(tr("编辑视频工程…"),QKeySequence("Ctrl+Shift+V"),this,[this] {
        openWallpaper(QFileDialog::getOpenFileName(this,tr("编辑视频工程"),{},
            tr("视频工程 (project.json *.mp4)")));
    });
    wallpaperAction->setObjectName("editVideoWallpaper");
    wallpaperAction->setToolTip(tr("独立编辑视频壁纸。如需叠加图层，请用导入视频。"));
    newWebAction=file->addAction(tr("新建网页工程…"),QKeySequence("Ctrl+Alt+W"),this,[this] {
        const auto title=QInputDialog::getText(this,tr("新建网页工程"),tr("壁纸标题"),QLineEdit::Normal,tr("未命名网页"));
        if (!title.trimmed().isEmpty()) openWallpaper({},true,title.trimmed());
    });
    newWebAction->setObjectName("newWebWallpaper");
    webAction=file->addAction(tr("编辑网页工程…"),QKeySequence("Ctrl+Shift+W"),this,[this] {
        openWallpaper(QFileDialog::getOpenFileName(this,tr("编辑网页工程 · 读取工程目录中的网页资源"),{},
            tr("网页工程 (project.json)")),true);
    });
    webAction->setObjectName("editWebWallpaper");
    webAction->setToolTip(tr("编辑独立 Web 工程。打开时仅读取本地文件，不运行脚本。"));
    recoveryAction=file->addAction(tr("最近项目与恢复…"),QKeySequence("Ctrl+Shift+O"),this,&Window::manageRecovery);
    recoveryAction->setObjectName("projectHistory");
    recoveryAction->setEnabled(false);
    file->addSeparator();
    saveAction = file->addAction(tr("另存场景包…"), QKeySequence::Save, this, [this] {
        if (history.value("requiresProject").toBool()) { exportProject(true); return; }
        auto path = QFileDialog::getSaveFileName(this, tr("另存为新场景包"), "edited.pkg",
                                                 tr("场景包 (*.pkg)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (!path.isEmpty()) savePackage(path.endsWith(".pkg", Qt::CaseInsensitive) ? path : path + ".pkg");
    });
    saveAction->setObjectName("savePackage");
    checkpointAction=file->addAction(tr("创建恢复点"),QKeySequence("Ctrl+Alt+S"),this,[this] {
        status->setText(tr("正在写入恢复点…"));
        runJob([owner=worker](scene::Document &){return owner->recovery.save();},
               [this](const QJsonObject &){status->setText(tr("已创建恢复点    Ctrl+Shift+O 查看"));});
    });
    checkpointAction->setObjectName("saveCheckpoint");
    checkpointAction->setEnabled(false);
    exportAction = file->addAction(tr("导出项目…"), QKeySequence("Ctrl+Shift+E"), this, [this]{ exportProject(); });
    exportAction->setObjectName("exportProject");
    undoAction = edit->addAction(tr("撤销"), QKeySequence::Undo, this, [this] {
        if (liveSurface->adjusting) { cancelAdjustment(); return; }
        auto undo=[](scene::Document &doc){doc.undo();};
        if (history.value("undoProperties").toBool()) changeControls(undo);
        else change(undo);
    });
    undoAction->setObjectName("undo");
    redoAction = edit->addAction(tr("重做"), QKeySequence("Ctrl+Y"), this, [this] {
        auto redo=[](scene::Document &doc){doc.redo();};
        if (history.value("redoProperties").toBool()) changeControls(redo);
        else change(redo);
    });
    redoAction->setObjectName("redo");
    redoAction->setShortcuts({QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z")});
    auto guideAction = [&](QString label, QString key, const char *name, bool GuideOptions::*field) {
        auto *action = view->addAction(label);
        action->setObjectName(name);
        action->setCheckable(true);
        action->setShortcut(QKeySequence(key));
        action->setChecked(canvas->guides.options.*field);
        connect(action,&QAction::toggled,this,[this,field](bool enabled) {
            canvas->guides.options.*field = enabled;
            liveSurface->guides.options = canvas->guides.options;
            canvas->viewport()->update();
            liveSurface->update();
        });
    };
    guideAction(tr("辅助网格"),"Ctrl+G","guideGrid",&GuideOptions::grid);
    view->addAction(tr("网格间距…"),this,[this] {
        bool ok = false;
        const int spacing = QInputDialog::getInt(this,tr("网格间距"),tr("场景像素"),
            canvas->guides.options.spacing,4,1024,1,&ok);
        if (!ok) return;
        canvas->guides.options.spacing = liveSurface->guides.options.spacing = spacing;
        findChild<QAction *>("guideGrid")->setChecked(true);
        canvas->viewport()->update();
        liveSurface->update();
    });
    guideAction(tr("三等分线"),"Ctrl+Shift+G","guideThirds",&GuideOptions::thirds);
    guideAction(tr("智能对齐线"),"Ctrl+;","guideSmart",&GuideOptions::smart);
    guideAction(tr("吸附到对齐线"),"Ctrl+Shift+;","guideSnap",&GuideOptions::snap);
    view->addSeparator();
    soloAction = view->addAction(tr("单层预览"), QKeySequence("Ctrl+L"), this, [this] {
        if (!selected) return;
        if (m_id) {
            select(layers->currentItem());
        } else {
            if (const auto *layer=canvas->selection()) {
                const auto image=plain(layer->object.value("image")).toString();
                if ((image.isEmpty() && !plain(layer->object.value("text")).isString()) ||
                    (image.startsWith("models/util/") && image!="models/util/solidlayer.json")) {
                    showEffects();
                    status->setText(tr("此层没有独立底图，已保留整张场景。按 F5 预览，F6 编辑"));
                    return;
                }
            }
            m_id = selected;
            load();
        }
    });
    soloAction->setObjectName("layerPreview");
    playerPath = QSettings().value("nativePlayer").toString();
    nativeAction = play->addAction(tr("动态预览"), QKeySequence("F5"), this, &Window::toggleNative);
    nativeAction->setObjectName("nativeToggleAction");
    nativeFocus = play->addAction(tr("在原生窗口交互"), QKeySequence("Shift+F5"), this, [this] {
        QMetaObject::invokeMethod(worker, [this] {
            try {
                const auto info = worker->player.focus();
                if (!info.value("foreground").toBool())
                    QMetaObject::invokeMethod(this, [this] {
                        if (nativeMode) status->setText(tr("请在任务栏选择 WPE-Preview 窗口进行交互"));
                    });
            }
            catch (const pkg::Error &e) {
                QMetaObject::invokeMethod(this, [this, message = QString::fromUtf8(e.what())] {
                    if (nativeMode) status->setText(message);
                });
            }
        });
    });
    nativeFocus->setObjectName("nativeFocus");
    play->addAction(tr("切换交互与编辑"), QKeySequence("F6"), this, [this] {
        if (nativeMode && modeSwitch->isEnabled()) modeSwitch->setCurrentIndex(1 - modeSwitch->currentIndex());
    })->setObjectName("switchNativeMode");
    propertiesAction=play->addAction(tr("用户属性…"),QKeySequence("F8"),this,[this] {
        const auto changes=propertyDialog(this,projectControls,nativeMode);
        if (changes) changeControls([v=*changes](scene::Document &doc){doc.setControlValues(v);});
    });
    propertiesAction->setObjectName("projectProperties");
    designAction=edit->addAction(tr("设计用户属性…"),QKeySequence("Ctrl+F8"),this,[this] {
        const quint64 ticket=serial;
        const auto steps=designProperties(this,projectControls,sceneRoot);
        if (steps && ticket==serial)
            changeControls([steps=*steps](scene::Document &doc){ doc.editControls(steps); });
    });
    designAction->setObjectName("designProperties");
    bindingAction=layerMenu->addAction(tr("绑定用户属性…"),QKeySequence("Ctrl+Shift+B"),this,[this] {
        const auto *layer=canvas->selection();
        if (!layer || !selected || layer->id!=*selected) return;
        const auto id=*selected;
        const quint64 ticket=serial;
        const auto link=bindProperty(this,projectControls,layer->object);
        if (link && ticket==serial && selected && *selected==id)
            change([id,link=*link](scene::Document &doc){
                doc.bindProperty(id,link.value("path").toString(),link.value("user"));
            });
    });
    bindingAction->setObjectName("bindProperty");
    layers->addAction(bindingAction);
    scriptAction=edit->addAction(tr("SceneScript 编辑器…"),QKeySequence("F9"),this,[this] {
        const quint64 ticket=serial;
        QString installation;
        if (!playerPath.isEmpty()) installation=QFileInfo(playerPath).absolutePath();
        else if (!assetRoot.isEmpty() && QFileInfo(assetRoot).fileName().compare("assets",Qt::CaseInsensitive)==0) {
            const auto parent=QFileInfo(assetRoot).absolutePath();
            if (QFileInfo(parent).fileName().compare("wallpaper_engine",Qt::CaseInsensitive)==0) installation=parent;
        }
        try {
            WatchHost host;
            host.player=playerPath;
            host.cancel=[this] {worker->player.cancel();};
            host.start=[this,ticket,player=playerPath](const QJsonObject &options,WatchHost::Reply sample,WatchHost::Reply done) {
                if (ticket!=serial || m_busy || nativeMode || m_path.isEmpty() || player.isEmpty()) {
                    done({{"error","场景已更改，或播放器正忙"}});
                    return;
                }
                runJob([this,player,options,sample](scene::Document &doc) {
                    try {
                        return worker->player.watch(doc,player,options,{},[this,sample](const QJsonObject &row){
                            QMetaObject::invokeMethod(this,[sample,row]{sample(row);},Qt::QueuedConnection);
                        });
                    } catch (const pkg::Error &e) {
                        return QJsonObject{{"error",QString::fromUtf8(e.what())}};
                    }
                },done);
            };
            const auto result=editScript(this,canvas->sceneLayout(),projectControls,selected,installation,nativeMode,
                                         theme.surface.lightness()<=128,host);
            if (!result || ticket!=serial) return;
            change([options=*result](scene::Document &doc) {
                doc.editScript(options.value("id").toInteger(),options.value("path").toString(),
                               options.value("source"),options.value("inputs").toObject(),
                               options.value("expectedHash").toString());
            });
        } catch (const pkg::Error &e) {
            status->setText(tr("无法编辑脚本    ")+QString::fromUtf8(e.what()));
        }
    });
    scriptAction->setObjectName("editScript");
    layers->addAction(scriptAction);
    timelineAction=edit->addAction(tr("时间轴与曲线…"),QKeySequence("F10"),this,[this] {
        const quint64 ticket=serial;
        TimelineHost host;
        if (nativeMode) host.unavailable=tr("请先停止 F5 播放，再从时间轴取帧");
        else if (playerPath.isEmpty()) host.unavailable=tr("请在主窗口的播放菜单选择 Wallpaper Engine 播放器");
        host.cancel=[this] {worker->player.cancel();};
        host.request=[this,ticket,player=playerPath](const QJsonObject &args,TimelineHost::Done done) {
            if (ticket!=serial || m_busy || nativeMode || m_path.isEmpty() || player.isEmpty()) {
                done({},tr("场景已更改，或播放器正忙"));
                return;
            }
            auto capture=std::make_shared<Preview>();
            runJob([this,player,args,capture](scene::Document &doc) {
                try {
                    if (!args.isEmpty()) *capture=worker->player.seek(doc,player,args);
                    else if (worker->player.status().value("timelineSeek").toBool()) worker->player.stop();
                    return QJsonObject{};
                } catch (const pkg::Error &e) {
                    return QJsonObject{{"error",QString::fromUtf8(e.what())}};
                }
            },[capture,done](const QJsonObject &reply){done(*capture,reply.value("error").toString());});
        };
        try {
            const auto result=editTimeline(this,sceneRoot,canvas->sceneLayout(),selected,theme,host);
            if (result && !result->isEmpty() && ticket==serial)
                change([steps=*result](scene::Document &doc){doc.editTimeline(steps);});
        } catch (const pkg::Error &e) {
            status->setText(tr("无法编辑时间轴    ")+QString::fromUtf8(e.what()));
        }
    });
    timelineAction->setObjectName("editTimeline");
    layers->addAction(timelineAction);
    audioAction=play->addAction(tr("音频响应…"),QKeySequence("F11"),this,&Window::showAudio);
    audioAction->setObjectName("editAudio");
    layers->addAction(audioAction);
    play->addSeparator();
    playerAction = play->addAction(tr("选择 Wallpaper Engine 播放器…"), this, &Window::choosePlayer);
    clearPlayer = play->addAction(tr("清除播放器路径"), this, [this] {
        playerPath.clear();
        QSettings().remove("nativePlayer");
        status->setText(tr("已清除原生播放器路径"));
        updateActions();
    });
    connect(layers, &QTreeWidget::itemDoubleClicked, this, [this] { soloAction->trigger(); });
    layers->setExpandsOnDoubleClick(false);
    link(file, tr("导出当前图像…"), exportPng, QKeySequence("Ctrl+Shift+S"));
    file->addSeparator();
    file->addAction(tr("退出"), QKeySequence("Ctrl+Q"), this, &Window::close);
    link(view, tr("整张场景"), all, QKeySequence("Ctrl+1"));
    link(view, tr("适应窗口"), fit, QKeySequence("Ctrl+0"));
    link(view, tr("实际像素"), one, QKeySequence("Ctrl+9"));
    link(view, tr("放大"), controls->findChild<QPushButton *>("plus"), QKeySequence::ZoomIn);
    link(view, tr("缩小"), controls->findChild<QPushButton *>("minus"), QKeySequence::ZoomOut);
    view->addSeparator();
    link(view, tr("资源侧栏"), toggle, QKeySequence("Ctrl+B"));
    inspectorAction = view->addAction(tr("属性面板"));
    inspectorAction->setShortcut(QKeySequence("Ctrl+Alt+I"));
    inspectorAction->setCheckable(true);
    connect(inspectorAction, &QAction::toggled, inspector, &QDockWidget::setVisible);
    link(view, tr("预览诊断"), issues, QKeySequence("Ctrl+D"));
    for (int i = 0; i < 2; ++i)
        assets->addAction(i ? tr("浏览 TEX") : tr("浏览图层"), QKeySequence(i ? "Ctrl+3" : "Ctrl+2"),
                          this, [this, i] {
            toggle->setChecked(true);
            tabs->setCurrentIndex(i);
            (i ? entries : layers)->setFocus();
        });
    assets->addAction(tr("查找…"), QKeySequence::Find, this, [this] {
        toggle->setChecked(true);
        search->setFocus();
        search->selectAll();
    });
    assets->addSeparator();
    assetRoot = QSettings().value("assetRoot").toString();
    assets->addAction(tr("添加 Wallpaper 资产目录…"), this, [this] {
        const auto folder = QFileDialog::getExistingDirectory(this, tr("选择 wallpaper_engine 或 assets 目录"), assetRoot);
        if (folder.isEmpty()) return;
        try { assetRoot = scene::AssetCatalog::libraryDirectory(folder); }
        catch (const pkg::Error &) {
            status->setText(tr("目录无效，请选择本地 assets 目录，避免链接或驱动器根目录"));
            return;
        }
        QSettings().setValue("assetRoot", assetRoot);
        if (!nativeMode && !m_busy && !m_path.isEmpty()) load();
        status->setText(tr("资产目录    ") + QDir::toNativeSeparators(assetRoot));
        updateActions();
    })->setObjectName("addAssetRoot");
    clearRoot = assets->addAction(tr("清除 Wallpaper 目录"), this, [this] {
        assetRoot.clear();
        QSettings().remove("assetRoot");
        if (!nativeMode && !m_busy && !m_path.isEmpty()) load();
        status->setText(tr("已清除目录，仅使用包内资产"));
        updateActions();
    });
    clearRoot->setObjectName("clearAssetRoot");
    projectionAction=view->addAction(tr("工程投影与相机…"),this,[this] {
        auto shot=std::make_shared<Preview>();
        const auto root=assetRoot;
        status->setText(tr("正在读取工程默认值…"));
        runJob([shot,root,owner=worker](scene::Document &) {
            owner->renderer->assetRoot=root;
            *shot=owner->renderer->scene(1440,{},{},nullptr,true);
            return QJsonObject{};
        },[this,shot](const QJsonObject &) {
            status->setText(tr("工程投影仅供对照，主画布使用保存坐标"));
            const auto args=showProjection(this,*shot);
            if (args) change([request=*args](scene::Document &doc){ editCamera(doc,request); });
        });
    });
    projectionAction->setObjectName("sceneProjection");
    cameraPathsAction=view->addAction(tr("相机路径…"),QKeySequence("Ctrl+Shift+F10"),this,[this] {
        scene::ObjectId camera,last;
        for (const auto &layer : canvas->sceneLayout().layers) {
            if (!layer.object.contains("camera")) continue;
            last=layer.id;
            if (layer.visible) camera=layer.id;
            if (selected==layer.id) {camera=selected;break;}
        }
        if (!camera) camera=last;
        const auto root=assetRoot;
        const quint64 ticket=serial;
        status->setText(tr("正在读取相机路径…"));
        runJob([camera,root](scene::Document &doc){return scene::camera::open(doc,camera,root);},
               [this,camera,root,ticket](const QJsonObject &draft){
            if (ticket!=serial) return;
            status->setText(tr("已读取相机路径"));
            const auto steps=editCameraPaths(this,draft);
            if (steps.isEmpty() || ticket!=serial) return;
            change([camera,root,steps,stamp=draft.value("expected").toString()](scene::Document &doc){
                scene::camera::edit(doc,camera,root,steps,stamp);
            });
        });
    });
    cameraPathsAction->setObjectName("cameraPathsAction");
    cameraPathsAction->setToolTip(tr("编辑所选相机的路径，未选择时使用最后一个可见相机"));
    replaceAction=assets->addAction(tr("替换选中图层的素材…"),QKeySequence("Ctrl+Shift+R"),this,[this] {
        const auto file=QFileDialog::getOpenFileName(this,tr("替换素材，保留图层变换和效果"),{},
            tr("图片与视频 (*.png *.jpg *.jpeg *.bmp *.mp4 project.json);;图片 (*.png *.jpg *.jpeg *.bmp);;视频 (*.mp4 project.json)"));
        if (!file.isEmpty()) replaceMediaFile(file);
    });
    replaceAction->setObjectName("replaceMedia");
    replaceAction->setToolTip(tr("仅替换当前图层。保留变换和效果，骨骼网格换图保留权重与动作。"));
    layers->addAction(replaceAction);
    assetAction = assets->addAction(tr("查看场景资产…"), this, [this] { assetReport({}); });
    assetAction->setObjectName("sceneAssets");
    fontAction=assets->addAction(tr("字体检查…"),this,&Window::fontReport);
    fontAction->setObjectName("fontReviewAction");
    fontAction->setToolTip(tr("查看所有文本层的字体来源、实际后备字体和缺少的字符"));
    assets->addSeparator();
    assets->addAction(tr("缓存设置"), this, [this] {
        toggle->setChecked(true);
        cacheButton->setChecked(true);
        limit->setFocus();
    });
    link(assets, tr("清空缓存"), clear);
    auto group = [this, themeMenu](const QString &section, const QString &selected,
                                     const QList<QPair<QString, QString>> &options, bool layout) {
        themeMenu->addSection(section);
        auto *choices = new QActionGroup(this);
        for (const auto &[key, label] : options) {
            auto *act = themeMenu->addAction(label);
            act->setObjectName(key);
            act->setCheckable(true);
            choices->addAction(act);
            act->setChecked(selected == key);
            connect(act, &QAction::triggered, this, [this, layout, value = key] {
                if (layout) {
                    layoutName = value;
                    inspectorAction->setChecked((this->selected && !m_id) || (layoutName == "studio" && width() >= 1140 && !m_path.isEmpty()));
                } else {
                    colorMode = value;
                }
                setLook();
                if (preferenceChanged) preferenceChanged(layoutName, colorMode);
            });
        }
    };
    group(tr("界面布局"), layoutName, {{"studio", tr("工作室")}, {"classic", tr("经典")}}, true);
    group(tr("主题"), colorMode, {{"dark", tr("深色")}, {"light", tr("浅色")}, {"system", tr("跟随系统")}}, false);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (colorMode == "system") setLook();
    });
}

bool Window::choosePlayer()
{
    const auto path = QFileDialog::getOpenFileName(this, tr("选择已启动的 Wallpaper Engine 播放器"),
        playerPath, tr("Wallpaper Engine (wallpaper64.exe wallpaper32.exe)"));
    if (path.isEmpty()) return false;
    const auto name = QFileInfo(path).fileName().toLower();
    if (name != "wallpaper64.exe" && name != "wallpaper32.exe") {
        status->setText(tr("请选择 wallpaper64.exe 或 wallpaper32.exe"));
        return false;
    }
    playerPath = path;
    QSettings().setValue("nativePlayer", path);
    status->setText(tr("原生播放器    ") + QDir::toNativeSeparators(path));
    updateActions();
    return true;
}

void Window::toggleNative()
{
    if (nativeMode) { stopNative(); return; }
    if (!QFileInfo::exists(playerPath) && !choosePlayer()) return;
    try {
        const auto check=NativePreview::checkPlayer(playerPath);
        if (!check.value("running").toBool()) {
            const auto other=check.value("alternative").toString();
            const auto selectedName=check.value("selected").toString();
            if (other.isEmpty()) {
                QMessageBox::information(this,tr("播放器未运行"),
                    tr("请先启动所选的 %1，再按 F5。\n\n%2\n\n若正在使用另一份安装，请从「播放」菜单重新选择播放器。")
                    .arg(selectedName,QDir::toNativeSeparators(playerPath)));
                return;
            }
            const auto path=QFileInfo(playerPath).dir().filePath(other);
            if (QMessageBox::question(this,tr("切换到正在运行的播放器？"),
                    tr("当前选中的 %1 未运行。同目录的 %2 正在运行。\n\n切换并记住这个路径？\n%3")
                    .arg(selectedName,other,QDir::toNativeSeparators(path)),
                    QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes) return;
            playerPath=path;
            QSettings().setValue("nativePlayer",playerPath);
            updateActions();
        }
    } catch (const pkg::Error &e) {
        status->setText(tr("检查播放器失败    ")+QString::fromUtf8(e.what()));
        return;
    }
    const auto text = tr("Wallpaper Engine 将运行此场景的脚本和特效，可能播放声音。"
                         "请仅预览可信的项目。\n\n播放器需已启动。播放时可在交互与编辑之间切换。");
    if (QMessageBox::question(this, tr("播放当前场景？"), text,
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
        startNative(playerPath);
}

void Window::startNative(const QString &player)
{
    if (m_busy || m_path.isEmpty() || nativeMode || editor->hasDraft()) return;
    const quint64 ticket = ++serial;
    nativeMode = true;
    activePlayer = player;
    savedScale = qRound(canvas->transform().m11() * canvas->devicePixelRatioF() * 100);
    savedFit = fit->isChecked();
    {
        QSignalBlocker block(modeSwitch);
        modeSwitch->setCurrentIndex(resumeView ? 1 : 0);
    }
    modeSwitch->show();
    savedStatus = status->text();
    savedTip = status->toolTip();
    savedDimensions = dimensions->text();
    canvas->cancel();
    issues->setChecked(false);
    issues->setEnabled(false);
    panel->widget()->setEnabled(false);
    openButton->setEnabled(false);
    exportPng->setEnabled(false);
    controls->show();
    controls->setEnabled(false);
    fit->setEnabled(false);
    one->setEnabled(false);
    step->setEnabled(false);
    updateActions();
    refreshInspector();
    title->setText(tr("原生预览"));
    title->setToolTip(tr("Wallpaper Engine · 当前完整场景"));
    dimensions->clear();
    status->setText(tr("正在准备当前场景…    Esc 取消"));
    status->setToolTip({});
    busyBar->setRange(0, 0);
    busyBar->show();
    elapsed = 0;
    timer->start();
    canvas->hide();
    liveSurface->show();
    workspace->layout()->activate();
    liveSurface->winId();
    // Use the canvas aspect ratio, including when starting from a solo view.
    const auto pixels = liveSurface->size() * liveSurface->devicePixelRatioF();
    auto size = sceneExtent.isEmpty() ? QSize(1280, 720) : sceneExtent;
    size.scale(pixels.boundedTo({1920,1080}), Qt::KeepAspectRatio);
    if (size.width() < 320 || size.height() < 180)
        size = size.scaled({320,180}, Qt::KeepAspectRatioByExpanding).boundedTo({1920,1080});
    size = QSize(size.width() & ~1, size.height() & ~1);
    QMetaObject::invokeMethod(worker, [this, ticket, player, size] {
        if (ticket != serial) return;
        QString error;
        try { worker->player.start(*worker->doc, player, size, {}, true); }
        catch (const pkg::Error &e) { error = QString::fromUtf8(e.what()); }
        const auto target = worker->player.target();
        Layout defaults;
        if (error.isEmpty()) {
            try { defaults=projectDefaults(*worker->doc,worker->renderer->assetRoot).layout; }
            catch (const pkg::Error &) {} // A failed optional projection must not stop playback.
        }
        QMetaObject::invokeMethod(this, [this, ticket, error, target, defaults] {
            if (ticket != serial) return;
            liveDefaults=defaults;
            if (!error.isEmpty()) { resumeView.reset(); stopNative(error); return; }
            try {
                // Restore into the final content area, not the temporary loading layout.
                busyBar->hide();
                workspace->layout()->activate();
                liveSurface->attach(target, sceneExtent, modeSwitch->currentIndex() == 1);
                if (resumeView) {
                    liveSurface->restore(*resumeView);
                    resumeView.reset();
                    nativeSelect(selected);
                }
            } catch (const pkg::Error &e) {
                resumeView.reset();
                stopNative(QString::fromUtf8(e.what()));
                return;
            }
            nextNativeFrame(ticket);
        });
    });
}

void Window::showGroup()
{
    QSignalBlocker block(layers);
    layers->clearSelection();
    for (auto id : canvas->group) if (auto *item=layerItems.value(id)) item->setSelected(true);
    if (canvas->group.size()>1) title->setText(tr("已选 %1 个图层").arg(canvas->group.size()));
    canvas->viewport()->update();
}

void Window::pickLayers(scene::ObjectId hit, bool toggle)
{
    if (m_busy || stopping || liveSurface->adjusting || (nativeMode && !liveSurface->editing())) return;
    auto ids=canvas->group;
    if (toggle && !hit) return;
    if (toggle && ids.contains(*hit)) {
        ids.removeAll(*hit);
        hit = ids.isEmpty() ? scene::ObjectId{} : scene::ObjectId(ids.last());
    } else if (hit) {
        if (!toggle && !ids.contains(*hit)) ids.clear();
        ids.removeAll(*hit);
        ids.append(*hit);
    } else ids.clear();
    if (nativeMode) {
        canvas->group=ids;
        nativeSelect(hit);
    } else {
        auto *item=hit ? layerItems.value(*hit) : nullptr;
        if (item && tabs->currentIndex()!=0) tabs->setCurrentIndex(0);
        if (item && item->isHidden()) search->clear();
        select(item,false);
        if (selected!=hit) return;
        if (item) layers->scrollToItem(item);
        canvas->group=ids;
    }
    showGroup();
    updateActions();
}

bool Window::eventFilter(QObject *watched,QEvent *event)
{
    if (event->type()==QEvent::MouseButtonPress && watched==layers->viewport()) {
        auto *mouse=static_cast<QMouseEvent *>(event);
        if (mouse->button()==Qt::LeftButton && mouse->modifiers().testFlag(Qt::ControlModifier)) {
            if (auto *item=layers->itemAt(mouse->position().toPoint())) {
                pickLayers(item->data(0,Qt::UserRole).toLongLong(),true);
                if (nativeMode) liveSurface->setFocus();
                else canvas->setFocus();
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched,event);
}

void Window::nativeSelect(scene::ObjectId id)
{
    if (!nativeMode || !liveSurface->editing() || stopping || liveSurface->adjusting) return;
    selected = id;
    canvas->select(id);
    QSignalBlocker block(layers);
    auto *item = id ? layerItems.value(*id) : nullptr;
    layers->setCurrentItem(item);
    if (item) layers->scrollToItem(item);
    all->setChecked(!item);
    m_title = item ? item->text(0) : tr("静态合成");
    const auto *layer = canvas->selection();
    if (!id) canvas->group.clear();
    else if (!canvas->group.contains(*id)) canvas->group={*id};
    liveSurface->guides.prepare(canvas->sceneLayout(),id,canvas->group);
    liveSurface->extra.clear();
    for (auto other : canvas->group) if (other!=id && canvas->sceneLayout().index.contains(other)) {
        const auto &peer=canvas->sceneLayout().at(other);
        liveSurface->extra.append(peer.imageMatrix().map(QPolygonF(peer.rect)));
    }
    liveSurface->setSelection(layer);
    title->setText(item ? m_title : tr("选择图层"));
    showGroup();
    refreshInspector();
    updateActions();
}

void Window::nativeStatus()
{
    if (!nativeMode || stopping || liveFrame.pixels.isNull() || liveSurface->adjusting) return;
    const bool editing = liveSurface->editing();
    const bool aligned = liveSurface->property("nativeAligned").toBool();
    liveFrame.meta.insert("aligned", aligned);
    if (!editing) title->setText(liveSurface->direct() ? tr("原生交互") : tr("原生镜像"));
    QString text;
    if (!aligned) text = tr("正在对齐原生画面…");
    else if (editing) text = canvas->selection() && canvas->selection()->locked
                ? tr("图层已锁定    图层菜单或 Ctrl+Shift+L 解锁")
                : tr("方柄缩放    圆柄旋转    Ctrl+点击多选    Shift+点击选层    右键平移");
    else if (liveSurface->direct())
        text = liveSurface->state().value("wheel").toBool()
             ? tr("拖动壁纸    Ctrl+滚轮缩放    右键平移    F6 编辑")
             : tr("直接点击或拖动壁纸    用底栏缩放");
    else text = tr("只读镜像    返回窗口并移开遮挡后恢复交互");
    status->setText(text);
    canvas->zoomChanged(qRound(liveSurface->zoom() * 100), liveSurface->zoom() == 1);
    refreshInspector();
}

void Window::nextNativeFrame(quint64 ticket)
{
    // At most one outstanding frame request and one queued delivery. Never
    // build a second timeline, or send document edits to the playback view.
    QMetaObject::invokeMethod(worker, [this, ticket] {
        if (ticket != serial) return;
        Preview frame;
        QString error;
        try { frame = worker->player.frame(10000); }
        catch (const pkg::Error &e) { error = QString::fromUtf8(e.what()); }
        QMetaObject::invokeMethod(this, [this, ticket, frame = std::move(frame), error]() mutable {
            if (ticket != serial) return;
            if (!error.isEmpty()) { stopNative(error); return; }
            const bool first = liveFrame.pixels.isNull();
            const bool resized = liveFrame.pixels.size() != frame.pixels.size();
            liveFrame = std::move(frame);
            liveSurface->present(liveFrame);
            if (first) {
                timer->stop();
                busyBar->hide();
                exportPng->setEnabled(true);
                controls->setEnabled(true);
                fit->setEnabled(true);
                status->setToolTip(tr("F6 切换编辑与交互。播放器获得焦点后，点击工具栏可回到编辑器。"));
                updateActions();
                nativeStatus();
            }
            if (resized)
                dimensions->setText(QString("%1 × %2").arg(liveFrame.pixels.width()).arg(liveFrame.pixels.height()));
            if (resized) refreshInspector();
            else if (inspector->isVisible() && liveFrame.meta.value("frame").toInteger() % 4 == 0) {
                auto thumb = QPixmap::fromImage(liveFrame.pixels.scaled(380, 208, Qt::KeepAspectRatio,
                                                                        Qt::SmoothTransformation));
                thumb.setDevicePixelRatio(2);
                propertyImage->setPixmap(thumb);
            }
            liveSurface->update();
            nextNativeFrame(ticket);
        });
    });
}

void Window::stopNative(const QString &reason)
{
    if (!nativeMode || stopping) return;
    if (liveSurface->adjusting) pendingEdit=takeAdjustment();
    stopping = true;
    liveSurface->detach();
    ++serial;
    worker->player.cancel();
    timer->stop();
    status->setText(tr("正在关闭原生预览…"));
    exportPng->setEnabled(false);
    updateActions();
    QMetaObject::invokeMethod(worker, [this, reason] {
        try { worker->player.stop(); }
        catch (const pkg::Error &e) {
            QMetaObject::invokeMethod(this, [this, error = QString::fromUtf8(e.what())] {
                stopping = closeAfterStop = false;
                busyBar->hide();
                title->setText(tr("预览清理未完成"));
                status->setText(tr("关闭失败，请按 Esc 重试"));
                status->setToolTip(error.toHtmlEscaped());
                updateActions();
            });
            return;
        }
        QMetaObject::invokeMethod(this, [this, error = reason] {
            liveSurface->hide();
            modeSwitch->hide();
            canvas->zoomChanged(savedScale, savedFit);
            liveSurface->setProperty("nativeAligned", false);
            canvas->show();
            liveFrame = {};
            liveDefaults={};
            stopping = nativeMode = false;
            busyBar->hide();
            panel->widget()->setEnabled(true);
            controls->show();
            const bool valid = !m_preview.pixels.isNull();
            controls->setEnabled(valid);
            exportPng->setEnabled(valid);
            one->setEnabled(valid);
            fit->setEnabled(valid);
            openButton->setEnabled(true);
            step->setEnabled(true);
            issues->setEnabled(problems->count() != 0);
            title->setText(m_title);
            title->setToolTip(m_title);
            dimensions->setText(savedDimensions);
            status->setText(error.isEmpty() ? savedStatus : tr("原生预览已停止    ") + error);
            status->setToolTip(error.isEmpty() ? savedTip : error.toHtmlEscaped());
            refreshInspector();
            updateActions();
            canvas->setFocus();
            if (closeAfterStop) { pendingEdit = {}; resumeView.reset(); close(); }
            else if (pendingEdit) change(std::exchange(pendingEdit, {}));
        });
    });
}

void Window::choose()
{
    if (!openButton->isEnabled()) return;
    const auto path = QFileDialog::getOpenFileName(this, tr("打开项目、场景包或视频"), m_path,
        tr("项目、场景包或视频 (project.json *.pkg *.mp4);;项目 (project.json);;场景包 (*.pkg);;视频 (*.mp4)"));
    if (!path.isEmpty()) open(path);
}

void Window::progress(bool active)
{
    m_busy = active;
    updateActions();

    busyBar->setVisible(active);
    if (active) {
        completed = 0;
        elapsed = 0;
        busyBar->setRange(0, 0);

        timer->start();
    } else {
        timer->stop();
    }
}

void Window::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (event->oldSize().width() < 1140 && width() >= 1140 && !m_path.isEmpty() && layoutName == "studio")
        inspectorAction->setChecked(true);
    if (event->oldSize().width() >= 1140 && width() < 1140 && !selected)
        inspectorAction->setChecked(false);
    heading->setVisible(layoutName == "studio" && width() >= 920);
    const bool narrow = width() < 810;
    if (narrow != compact) {
        compact = narrow;
        toggle->setChecked(!compact);
    }
    responsive();
}

void Window::responsive()
{
    slider->setVisible(width() >= 760);
    dimensions->setVisible(width() >= 800 || !toggle->isChecked());
}

Window::~Window()
{
    liveSurface->detach();
    ++serial;
    worker->player.cancel();
    thread.quit();
    thread.wait();
}

QWidget *Window::properties()
{
    auto *body = new QWidget;
    body->setObjectName("inspector");
    body->setAttribute(Qt::WA_StyledBackground);
    auto *column = new QVBoxLayout(body);
    column->setContentsMargins(12, 12, 12, 12);
    column->setSpacing(10);
    propertyTitle = label(tr("预览属性"), "propertyTitle");
    column->addWidget(propertyTitle);
    propertyImage = label({}, "sample");
    propertyImage->setAlignment(Qt::AlignCenter);
    propertyImage->setMinimumHeight(112);
    propertyImage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    column->addWidget(propertyImage);
    propertiesList = new QTreeWidget;
    propertiesList->setObjectName("properties");
    propertiesList->setAccessibleName(tr("预览属性"));
    propertiesList->setColumnCount(2);
    propertiesList->setHeaderHidden(true);
    propertiesList->setRootIsDecorated(false);
    propertiesList->setWordWrap(true);
    propertiesList->setTextElideMode(Qt::ElideMiddle);
    propertiesList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    propertiesList->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    propertiesList->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    column->addWidget(propertiesList, 1);
    editor = new Inspector;
    editor->hide();
    column->addWidget(editor, 1);
    return body;
}

void Window::refreshInspector()
{
    refreshEffects();
    const auto *layer = nativeMode ? nullptr : canvas->selection();
    editor->setVisible(layer != nullptr);
    propertyTitle->setVisible(!layer);
    propertyImage->setVisible(!layer);
    propertiesList->setVisible(!layer);
    if (layer) {
        editor->display(*layer);
        return;
    }
    propertiesList->clear();
    propertyImage->clear();
    auto add = [&](const QString &field, const QString &value) {
        if (value.isEmpty()) return;
        auto *item = new QTreeWidgetItem(propertiesList, {field, value});
        item->setForeground(0, theme.secondary);
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setToolTip(1, value.toHtmlEscaped());
        item->setData(1, Qt::AccessibleTextRole, value);
    };
    const auto &pixels = image();
    if (pixels.isNull()) {
        if (nativeMode) {
            propertyTitle->setText(tr("原生播放"));
            propertyImage->setText(tr("等待播放器…"));
            return;
        }
        propertyTitle->setText(tr("预览属性"));
        propertyImage->setText(m_path.isEmpty() ? tr("尚未打开场景") : tr("无预览图像"));
        return;
    }
    const auto &meta = m_preview.meta;
    const auto dim = [](int x, int y) { return QString("%1 × %2").arg(x).arg(y); };
    propertyImage->setPixmap(QPixmap::fromImage(pixels.scaled(380, 208, Qt::KeepAspectRatio,
                                                                Qt::SmoothTransformation)));
    auto thumb = propertyImage->pixmap();
    thumb.setDevicePixelRatio(2);
    propertyImage->setPixmap(thumb);
    if (nativeMode) {
        propertyTitle->setText(tr("原生播放"));
        propertyImage->setAccessibleName(tr("当前原生画面"));
        add(tr("画面"), dim(pixels.width(), pixels.height()));
        add(tr("显示"), liveFrame.meta.value("aligned").toBool() ? tr("原生 1:1") : tr("窗口镜像"));
        add(tr("对象"), QString::number(objectCount));
        add(tr("贴图"), QString::number(textureCount));
        add(tr("输入"), liveSurface->editing() ? tr("编辑图层") :
            liveSurface->direct() ? tr("原生交互") : tr("只读镜像"));
        add(tr("切换模式"), "F6");
        add(tr("返回编辑"), "Esc");
        return;
    }
    propertyImage->setAccessibleName(m_title);
    propertyTitle->setText(m_id ? tr("图层属性") : m_entry.isEmpty() ? tr("场景属性") : tr("贴图属性"));
    add(tr("尺寸"), dim(pixels.width(), pixels.height()));
    if (!m_id && m_entry.isEmpty()) {
        add(tr("预览"), tr("静态合成"));
        add(tr("对象"), QString::number(objectCount));
        add(tr("贴图"), QString::number(textureCount));
        add(tr("已绘制"), QString::number(meta.value("drawn").toInt()));
        add(tr("已隐藏"), QString::number(meta.value("hidden").toInt()));
        add(tr("资源错误"), QString::number(meta.value("failed").toInt()));
    } else {
        if (m_id) add(tr("图层 ID"), QString::number(*m_id));
        add(tr("格式"), meta.value("codec").toString());
        add(tr("布局"), meta.value("layout").toString());
        if (meta.contains("storageWidth")) {
            add(tr("存储"), dim(meta.value("storageWidth").toInt(), meta.value("storageHeight").toInt()));
            const auto pages = meta.value("pages").toArray();
            add(tr("页数"), QString::number(pages.size()));
            const auto page = pages.at(meta.value("page").toInt()).toObject();
            add(tr("层级"), QString::number(page.value("levels").toInt()));
            add(tr("压缩"), page.value("lz4").toBool() ? "LZ4" : tr("无"));
            if (meta.value("frames").toInt())
                add(tr("帧数"), QString::number(meta.value("frames").toInt()));
            add(tr("贴图"), meta.value("entry").toString());
        }
        add(tr("模型"), meta.value("model").toString());
        add(tr("材质"), meta.value("material").toString());
    }
    add(tr("像素占用"), locale().formattedDataSize(pixels.sizeInBytes(), 1));
    const auto summary=meta.value("issueSummary").toObject();
    if (!summary.isEmpty()) add(tr("读取失败"),QString::number(summary.value("errors").toInt()));
}

QWidget *Window::sidebar()
{
    auto *w = new QWidget;
    w->setObjectName("rail");
    w->setAttribute(Qt::WA_StyledBackground);

    auto *layout = new QVBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    all = button("  整张场景", "all", "返回整张场景  Ctrl+1");
    all->setCheckable(true);
    all->setIcon(theme.icon(Symbol::Stack, theme.accent));

    connect(all, &QPushButton::clicked, this, [this] { select(nullptr); });

    tabs = new QTabBar;
    tabs->setObjectName("tabs");
    tabs->setDrawBase(false);
    tabs->setFocusPolicy(Qt::StrongFocus);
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
    auto *searchRow = new QWidget;
    auto *searchLayout=row(searchRow,6,5);
    searchLayout->addWidget(search,1);
    createLayerButton=button("＋","createLayer","添加图层");
    createLayerButton->setAccessibleName("添加图层");
    createLayerButton->setFixedWidth(46);
    searchLayout->addWidget(createLayerButton);
    layout->addWidget(searchRow);
    layout->addWidget(all);
    layers = new QTreeWidget;
    entries = new QTreeWidget;
    layers->setObjectName("layers");
    layers->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layers->viewport()->installEventFilter(this);
    connect(layers,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item) {
        if (QApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) return;
        if (canvas->group.size()>1) {
            canvas->group.clear();
            if (nativeMode) nativeSelect(item->data(0,Qt::UserRole).toLongLong());
            else select(item);
        }
        if (nativeMode && liveSurface->editing()) liveSurface->setFocus();
        else if (!nativeMode) canvas->setFocus();
    });
    entries->setObjectName("textures");
    for (auto *list : {layers, entries}) {
        list->setAccessibleName(list == layers ? "图层" : "TEX 贴图");
        list->setIndentation(16);
        list->setColumnCount(2);
        list->setHeaderLabels({list == layers ? tr("名称") : tr("文件"), list == layers ? tr("ID") : tr("大小")});
        list->header()->setStretchLastSection(false);
        list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        list->header()->setMinimumSectionSize(38);
        list->headerItem()->setTextAlignment(1, Qt::AlignCenter);
        list->setTextElideMode(Qt::ElideMiddle);
        list->setIconSize({38, 23});
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setUniformRowHeights(true);
        list->setRootIsDecorated(list == layers);
        layout->addWidget(list, 1);
        connect(list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
            if (item && nativeMode && liveSurface->editing() && item->treeWidget()==layers) {
                const auto id=item->data(0,Qt::UserRole).toLongLong();
                canvas->group={id};
                nativeSelect(id);
            } else if (item) select(item);
        });
    }
    entries->hide();
    connect(tabs, &QTabBar::currentChanged, this, [this](int index) {
        createLayerButton->setVisible(!index);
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
    cacheLayout->setContentsMargins(6, 2, 6, 5);
    cacheLayout->setSpacing(1);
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
    auto *bar = row(w, 12, 4);
    project = label(tr("未打开场景"), "project");
    project->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    title = label({}, "title");
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    dimensions = label();
    bar->addWidget(project, 2);
    bar->addWidget(label({}, "sep"));
    bar->addWidget(title, 3);
    bar->addWidget(dimensions);
    modeSwitch = new QComboBox;
    modeSwitch->setObjectName("nativeModeSwitch");
    modeSwitch->setAccessibleName(tr("画布操作模式"));
    modeSwitch->addItems({tr("交互"), tr("编辑")});
    modeSwitch->setToolTip(tr("交互操作壁纸，编辑移动图层  F6"));
    modeSwitch->hide();
    bar->addWidget(modeSwitch);
    connect(modeSwitch, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!nativeMode || stopping) return;
        liveSurface->setEditing(index == 1);
        if (index) nativeSelect(selected);
        updateActions();
    });
    nativeToggle = button(tr("动态预览"), "nativeToggle", tr("使用 Wallpaper Engine 播放当前场景  F5"));
    connect(nativeToggle, &QPushButton::clicked, this, &Window::toggleNative);
    bar->addWidget(nativeToggle);
    return w;
}

QWidget *Window::footer()
{
    auto *w = new QWidget;
    auto *bar = row(w, 0, 0);
    recoveryNotice=button({},"backupNotice",tr("最近项目与恢复  Ctrl+Shift+O"));
    recoveryNotice->hide();
    connect(recoveryNotice,&QPushButton::clicked,this,&Window::manageRecovery);
    bar->addWidget(recoveryNotice);
    issues = button(tr(" 诊断"), "issues", tr("展开或折叠诊断  Ctrl+D"));
    issues->setCheckable(true);
    issues->setEnabled(false);
    connect(issues, &QPushButton::toggled, problems, &QWidget::setVisible);
    bar->addWidget(issues);
    bar->addWidget(label({}, "sep"));
    controls = new QWidget;
    controls->setObjectName("zoom");
    auto *tools = row(controls, 0, 0);
    tools->setSpacing(2);
    auto *out = button({}, "minus", tr("缩小  Ctrl+-"));
    auto *in = button({}, "plus", tr("放大  Ctrl++"));
    out->setIconSize({16, 16});
    in->setIconSize({16, 16});
    scale = label("100%");
    scale->setMinimumWidth(scale->fontMetrics().horizontalAdvance("3200%"));
    scale->setAlignment(Qt::AlignCenter);
    slider = new QSlider(Qt::Horizontal);
    slider->setAccessibleName(tr("缩放比例"));
    slider->setRange(-150, 100);
    slider->setFixedWidth(132);
    tools->addWidget(scale);
    tools->addWidget(out);
    tools->addWidget(slider);
    tools->addWidget(in);
    bar->addWidget(controls);
    connect(out, &QPushButton::clicked, this, [this] { if (nativeMode) liveSurface->zoomTo(liveSurface->zoom()/1.2); else canvas->zoom(1 / 1.25); });
    connect(in, &QPushButton::clicked, this, [this] { if (nativeMode) liveSurface->zoomTo(liveSurface->zoom()*1.2); else canvas->zoom(1.25); });
    connect(slider, &QSlider::valueChanged, this, [this](int pos) {
        if (nativeMode) liveSurface->zoomTo(std::exp2(pos / 20.));
        else canvas->zoom(std::exp2(pos / 20.), true);
    });
    canvas->zoomChanged = [this](int percent, bool active) {
        const QSignalBlocker blocker(slider);
        scale->setText(tr("%1%").arg(percent));
        slider->setValue(qRound(std::log2(qMax(1, percent) / 100.) * 20));
        slider->setAccessibleDescription(scale->text());
        fit->setChecked(active);
    };
    return w;
}

void Window::populate(const QJsonArray &nodes, const QJsonArray &textures)
{
    objectCount = nodes.size();
    textureCount = textures.size();
    const QSignalBlocker a(layers), b(entries);
    layers->clear();
    entries->clear();
    tabs->setTabText(0, QString("图层   %1").arg(nodes.size()));
    tabs->setTabText(1, QString("TEX   %1").arg(textures.size()));
    tabs->setCurrentIndex(0);
    search->clear();
    auto &items = layerItems;
    items.clear();
    for (const auto &v : nodes) {
        const auto node = v.toObject();
        const auto id = node.value("id").toInteger();
        const auto kind = node.value("kind").toString();
        auto *item = new QTreeWidgetItem;
        const auto name = node.value("name").toString();
        item->setText(0, name.isEmpty() ? QString("%1  #%2").arg(kind).arg(id) : name);
        item->setToolTip(0, QString("#%1    %2\n%3").arg(id).arg(kind, name));
        const auto symbol = kind == "image" ? Symbol::Image : kind == "text" ? Symbol::Text
                           : kind == "group" ? Symbol::Group : Symbol::Dot;
        item->setData(0, Qt::UserRole + 1, int(symbol));
        item->setIcon(0, theme.icon(symbol));
        item->setData(0, Qt::UserRole, id);
        const bool locked=node.value("locked").toBool();
        item->setText(1, locked ? tr("锁  %1").arg(id) : QString::number(id));
        if (locked) item->setToolTip(1,tr("已锁定，先解锁图层或其父层"));
        item->setTextAlignment(1, Qt::AlignCenter);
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
        item->setData(0, Qt::UserRole + 1, int(Symbol::Image));
        item->setData(0, Qt::UserRole, entry);
        item->setText(1, locale().formattedDataSize(v.toObject().value("bytes").toInteger(), 1));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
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
    noMatch->setText(!list->topLevelItemCount() && term.isEmpty() ? tr("按 Ctrl+I 导入图片") : tr("没有匹配项，试试其他名称"));
    search->setToolTip(shown.isEmpty() ? "无匹配项" : QString("显示 %1 项").arg(shown.size()));
}

void Window::select(QTreeWidgetItem *item, bool revealInspector)
{
    if (nativeMode) return;
    if (exclusive) return;
    const bool wasFull = !m_id && m_entry.isEmpty();
    const QSignalBlocker a(layers), b(entries), c(step);
    if (selected && item != layerItems.value(*selected) && editor->hasDraft()) {
        if (QMessageBox::warning(this, tr("未应用的文本"), tr("要放弃尚未应用的文本并切换图层吗？"),
                                 QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard) {
            layers->setCurrentItem(layerItems.value(*selected));
            entries->setCurrentItem(nullptr);
            all->setChecked(false);
            return;
        }
        editor->reset();
    }
    m_id.reset();
    selected.reset();
    m_entry.clear();
    layers->setCurrentItem(item && item->treeWidget() == layers ? item : nullptr);
    entries->setCurrentItem(item && item->treeWidget() == entries ? item : nullptr);
    if (item && item->treeWidget() == layers) selected = item->data(0, Qt::UserRole).toLongLong();
    if (item && item->treeWidget() == entries) m_entry = item->data(0, Qt::UserRole).toString();
    all->setChecked(!item);
    m_title = item ? item->text(0) : QString("静态合成");
    title->setText(m_title);
    title->setToolTip(m_title);
    step->setValue(0);
    step->hide();
    unit->hide();
    canvas->group.clear();
    if (selected) canvas->group.append(*selected);
    if (selected && revealInspector) inspectorAction->setChecked(true);
    if (wasFull && m_entry.isEmpty() && !m_busy && !m_preview.pixels.isNull()) {
        canvas->select(selected);
        refreshInspector();
        updateActions();
        status->setText(selected ? tr("已选中图层 %1").arg(*selected) : tr("整张场景"));
    } else load();
}

bool Window::discardChanges()
{
    // While closing the player the queued edit has left the viewport but has
    // not entered the document yet. Do not discard it via a nested close event.
    if (exclusive || (stopping && pendingEdit)) return false;
    return (!history.value("dirty").toBool() && !editor->hasDraft() && !liveSurface->adjusting && !pendingEdit) ||
        QMessageBox::warning(this, tr("尚未保存"), tr("要放弃未保存的场景修改吗？"),
                             QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Discard;
}

void Window::closeEvent(QCloseEvent *event)
{
    if (!closeAfterStop && !discardChanges()) { event->ignore(); return; }
    if (nativeMode) {
        event->ignore();
        closeAfterStop = true;
        stopNative();
        return;
    }
    closeAfterStop = false;
    QMainWindow::closeEvent(event);
    if (event->isAccepted()) worker->orderlyClose=true;
}

void Window::arrangeLayers(QString operation)
{
    if (!selected || canvas->group.isEmpty()) return;
    if (operation=="lock" && canvas->selection() && canvas->selection()->locked) operation="unlock";
    change([backend=worker,ids=canvas->group,operation](scene::Document &doc) {
        backend->newSelection=doc.arrange(ids,operation);
    });
}

void Window::scheduleAdjustment(int delayMs)
{
    if (!liveSurface->adjusting) {
        liveSurface->adjusting=true;
        updateActions();
    }
    adjustmentTimer.start(delayMs);
    status->setText(effectChanges.isEmpty()
        ? tr("微调    ΔX %1    ΔY %2    松键后刷新    Esc 取消").arg(shift.x()).arg(shift.y())
        : tr("已调整 %1 项参数    稍后刷新    Esc 取消").arg(effectChanges.size()));
}

Window::Command Window::takeAdjustment()
{
    adjustmentTimer.stop();
    liveSurface->adjusting=false;
    liveSurface->previewShift({});
    auto ids=std::exchange(adjustingLayers,{});
    auto steps=std::exchange(effectChanges,{});
    const auto motion=std::exchange(shift,{});
    if (ids.isEmpty()) return {};
    if (!steps.isEmpty()) return [id=ids.first(),steps](scene::Document &doc){scene::editEffects(doc,id,steps);};
    if (motion.isNull()) return {};
    return [ids,motion](scene::Document &doc){moveLayers(doc,ids,motion);};
}

void Window::cancelAdjustment()
{
    const bool effect=!effectChanges.isEmpty();
    takeAdjustment();
    if (effect) { requestedStack.reset(); refreshEffects(); }
    updateActions();
    nativeStatus();
}

void Window::flushAdjustment()
{
    if (!liveSurface->adjusting) return;
    auto command=takeAdjustment();
    if (command) change(std::move(command));
    else {updateActions(); nativeStatus();}
}

void Window::changeControls(Command command)
{
    if (m_busy || m_path.isEmpty() || stopping || (nativeMode && !liveSurface->editing())) return;
    const bool playing=nativeMode;
    const quint64 ticket=serial;
    // General.properties is not in the PKG. Keep the layer tree, TEX cache
    // and WGC capture alive while only the editable defaults change.
    exclusive=m_busy=true;
    updateActions();
    openButton->setEnabled(false);
    status->setText(tr("正在应用工程默认值…"));
    QMetaObject::invokeMethod(worker,[this,playing,ticket,command] {
        QString error;
        bool sent=false;
        try {
            command(*worker->doc);
            if (playing && ticket==serial) {
                try { sent=worker->player.syncValues(*worker->doc); }
                catch (const pkg::Error &) {} // Fall back to a full snapshot.
            }
        } catch (const pkg::Error &e) { error=QString::fromUtf8(e.what()); }
        const auto controls=worker->doc->controls(),info=worker->doc->status();
        Layout defaults;
        if (sent) {
            try { defaults=projectDefaults(*worker->doc,worker->renderer->assetRoot).layout; }
            catch (const pkg::Error &) {}
        }
        QMetaObject::invokeMethod(this,[this,playing,ticket,error,sent,controls,info,defaults] {
            projectControls=controls;
            history=info;
            exclusive=m_busy=false;
            openButton->setEnabled(!nativeMode);
            updateActions();
            if (ticket!=serial) return;
            if (!error.isEmpty()) { status->setText(tr("属性未应用    ")+error); return; }
            if (sent) liveDefaults=defaults;
            if (playing && !sent) {
                resumeView=liveSurface->viewport();
                pendingEdit=[](scene::Document &){};
                stopNative();
                return;
            }
            status->setText(playing ? tr("已发送到当前原生窗口    F8 用户属性") :
                                        tr("已更新工程默认值    按 F5 查看原生效果"));
        });
    });
}

void Window::change(Command command)
{
    if (m_busy) return;
    if (nativeMode && !stopping && liveSurface->editing() && !liveFrame.pixels.isNull()) {
        resumeView = liveSurface->viewport();
        pendingEdit = std::move(command);
        stopNative();
        return;
    }
    if (m_busy || nativeMode || m_path.isEmpty()) return;
    canvas->cancel();
    if (!m_entry.isEmpty()) {
        entries->setCurrentItem(nullptr);
        all->setChecked(true);
        m_title = tr("静态合成");
    }
    m_id.reset();
    m_entry.clear();
    load({}, std::move(command));
}

void Window::updateActions()
{
    const bool ready = !m_busy && !nativeMode && !m_path.isEmpty();
    newAction->setEnabled(!m_busy && !nativeMode);
    recoveryAction->setEnabled(localDataEnabled && !m_busy && !nativeMode);
    checkpointAction->setEnabled(recoveryAvailable && ready && !editor->hasDraft() && !pendingEdit);
    recoveryNotice->setEnabled(!m_busy && !nativeMode);
    importAction->setEnabled(ready && !editor->hasDraft());
    videoAction->setEnabled(!m_busy && !nativeMode && !editor->hasDraft());
    for (auto *action : {wallpaperAction,webAction,newWebAction})
        action->setEnabled(!m_busy && !nativeMode && !editor->hasDraft());
    const auto *layer = canvas->selection();

    const bool canPlay = !stopping && (nativeMode || (ready && !editor->hasDraft()));
    const auto caption = nativeMode ? tr("停止预览") : tr("动态预览");
    nativeAction->setEnabled(canPlay);
    nativeAction->setText(caption);
    nativeToggle->setEnabled(canPlay);
    nativeToggle->setText(caption);
    nativeToggle->setAccessibleName(caption);
    nativeToggle->setToolTip(nativeMode ? tr("返回静态编辑  F5 或 Esc") :
        editor->hasDraft() ? tr("请先应用文本  Ctrl+Enter") : tr("使用 Wallpaper Engine 播放当前场景  F5"));
    nativeFocus->setEnabled(nativeMode && !stopping && !liveFrame.pixels.isNull() && !liveSurface->editing());
    playerAction->setEnabled(!nativeMode);
    clearPlayer->setEnabled(!nativeMode && !playerPath.isEmpty());
    clearPlayer->setToolTip(playerPath.toHtmlEscaped());
    const bool liveReady = nativeMode && !m_busy && !stopping && !liveFrame.pixels.isNull();
    const bool adjusting=liveSurface->adjusting;
    modeSwitch->setEnabled(liveReady && !adjusting && !m_id && m_entry.isEmpty());
    modeSwitch->setToolTip((m_id || !m_entry.isEmpty()) ? tr("从整张场景启动预览后可编辑图层") :
        tr("交互操作壁纸，编辑移动图层  F6"));
    if (nativeMode) {
        const bool editReady=liveReady && liveSurface->editing();
        panel->widget()->setEnabled(editReady && !adjusting);
        entries->setEnabled(false);
        all->setEnabled(false);
        tabs->setEnabled(false);
    } else {
        entries->setEnabled(true);
        all->setEnabled(true);
        tabs->setEnabled(true);
    }
    const bool allowHistory = ready || (liveReady && liveSurface->editing() && !adjusting);
    propertiesAction->setEnabled(allowHistory && !editor->hasDraft() && !projectControls.isEmpty());
    const bool editable=allowHistory && layer && selected && !editor->hasDraft() && !m_id && m_entry.isEmpty();
    const auto image=layer ? plain(layer->object.value("image")).toString() : QString();
    const bool text=layer && plain(layer->object.value("text")).isString();
    const bool writable=editable && !layer->locked && layer->id==*selected;
    const bool canAdd=allowHistory && !m_busy && !editor->hasDraft() && !m_id && m_entry.isEmpty();
    for (auto *action : createLayerActions) action->setEnabled(canAdd);
    createLayerButton->setEnabled(canAdd);
    styleAction->setEnabled(writable && (text || image=="models/util/solidlayer.json" || image=="models/util/composelayer.json"));
    editor->styleEnabled(styleAction->isEnabled());
    effectAction->setEnabled(writable && (text || !image.isEmpty()));
    programAction->setEnabled(effectAction->isEnabled());
    newProgramAction->setEnabled(effectAction->isEnabled());
    designAction->setEnabled(canAdd);
    bindingAction->setEnabled(writable);
    scriptAction->setEnabled(canAdd && !canvas->sceneLayout().layers.isEmpty());
    timelineAction->setEnabled(scriptAction->isEnabled());
    cameraPathsAction->setEnabled(canAdd);
    audioAction->setEnabled(canAdd);
    rigAction->setEnabled(canAdd);
    newRigAction->setEnabled(canAdd && writable && !image.isEmpty() &&
        !image.startsWith("models/util/",Qt::CaseInsensitive) && !image.startsWith("models/wpe_rigs/"));
    componentAction->setEnabled(allowHistory && !editor->hasDraft() && !m_id && m_entry.isEmpty());
    stackAction->setEnabled(editable);
    particleAction->setEnabled(writable && !m_busy && layer->object.value("particle").isString());
    inspectorTabs->setTabEnabled(1,!editor->hasDraft());
    effectsPanel->setEnabled(((adjusting && !effectChanges.isEmpty() && layer && selected) || editable) &&
                             !layer->locked && layer->id==*selected && requestedStack==selected &&
                             effectsPanel->property("loaded").toBool());
    for (auto it=layerActions.cbegin();it!=layerActions.cend();++it) {
        auto key=it.key();
        it.value()->setEnabled(editable && (!layer->locked || key=="lock" || key=="duplicate")
                               && (key!="group" || canvas->group.size()>=2));
    }
    layerActions.value("lock")->setText(layer && layer->locked ? tr("解锁图层") : tr("锁定图层"));
    undoAction->setEnabled(adjusting || (allowHistory && !editor->hasDraft() && history.value("canUndo").toBool()));
    redoAction->setEnabled(allowHistory && !editor->hasDraft() && history.value("canRedo").toBool());
    replaceAction->setEnabled(writable && !image.isEmpty() && !image.startsWith("models/util/",Qt::CaseInsensitive)
                              && !layer->object.value("size").isObject());
    assetAction->setEnabled(ready && !editor->hasDraft());
    fontAction->setEnabled(ready && !editor->hasDraft());
    projectionAction->setEnabled(ready && !editor->hasDraft() && !m_id && m_entry.isEmpty());
    clearRoot->setEnabled(!assetRoot.isEmpty());
    clearRoot->setToolTip(assetRoot.toHtmlEscaped());
    soloAction->setEnabled(ready && selected.has_value() && !editor->hasDraft());
    soloAction->setText(m_id ? tr("返回画布") : tr("单层预览"));
    saveAction->setEnabled(ready);
    saveAction->setText(history.value("requiresProject").toBool() ? tr("另存完整工程…") : tr("另存场景包…"));
    exportAction->setEnabled(ready);
    if (m_busy) canvas->cancel();
    canvas->locked = m_busy || nativeMode;
    editor->setEnabled(ready && !(layer && layer->locked));
    setWindowModified(history.value("dirty").toBool() || editor->hasDraft() || adjusting || bool(pendingEdit));
}

void Window::runJob(std::function<QJsonObject(scene::Document &)> work,
                    std::function<void(const QJsonObject &)> finished)
{
    if (m_busy || m_path.isEmpty()) return;
    exclusive = true;
    progress(true);
    panel->widget()->setEnabled(false);
    openButton->setEnabled(false);
    step->setEnabled(false);
    QMetaObject::invokeMethod(worker, [this, work, finished] {
        QJsonObject result;
        QString error;
        try { result = work(*worker->doc); }
        catch (const pkg::Error &e) { error = QString::fromUtf8(e.what()); }
        const auto info = worker->doc->status();
        const auto cacheState = worker->renderer->textures.status();
        QMetaObject::invokeMethod(this, [this, info, result, error, cacheState, finished] {
            history = info;
            updateCache(cacheState);
            exclusive = false;
            progress(false);
            panel->widget()->setEnabled(true);
            openButton->setEnabled(true);
            step->setEnabled(true);
            if (error.isEmpty()) finished(result);
            else {
                status->setText(tr("操作失败    ") + error);
                status->setToolTip(error.toHtmlEscaped());
            }
        });
    });
}

void Window::savePackage(const QString &path)
{
    if (path.isEmpty() || m_busy || nativeMode || stopping || pendingEdit) return;
    status->setText(tr("正在另存场景包…"));
    if (selected && editor->hasDraft()) {
        change([path, owner=worker, id = *selected, text = editor->draft()](scene::Document &doc) {
            editLayer(doc, id, {{"text", text}});
            doc.save(path);
            owner->recovery.noteSaved(path);
        });
        return;
    }
    runJob([path,owner=worker](scene::Document &doc) {
        doc.save(path);
        owner->recovery.noteSaved(path);
        return QJsonObject{};
    }, [this, path](const QJsonObject &) {
        status->setText(tr("已保存    ") + path);
        status->setToolTip(path.toHtmlEscaped());
    });
}

void Window::exportProject(bool savePoint)
{
    if (editor->hasDraft()) {
        inspectorAction->setChecked(true);
        QMessageBox::information(this, tr("未应用的文本"),
            tr("请先在属性面板中应用文本（Ctrl+Enter），然后再导出项目。"));
        return;
    }
    const auto options = showExportDialog(this, m_path);
    if (!options) return;
    status->setText(tr("正在导出项目…"));
    runJob([owner = worker, request = *options,savePoint](scene::Document &doc) {
        auto result=owner->renderer->exportProject(request.directory,request.format,request.title,request.preview);
        if (savePoint) doc.markProjectSaved();
        owner->recovery.noteSaved(QDir(request.directory).filePath("project.json"));
        return result;
    }, [this, path = QDir::toNativeSeparators(options->directory)](const QJsonObject &) {
        status->setText(tr("已导出项目    ") + path);
        status->setToolTip(path.toHtmlEscaped());
    });
}

void Window::replaceMediaFile(const QString &path)
{
    if (!selected || !replaceAction->isEnabled() || path.isEmpty()) return;
    change([id=*selected,path](scene::Document &doc) { replaceMedia(doc,id,path); });
}

void Window::fontReport()
{
    if (nativeMode || m_busy || editor->hasDraft()) return;
    const auto root=assetRoot;
    status->setText(tr("正在检查文本图层…"));
    runJob([root](scene::Document &doc){return scene::checkFonts(doc,root);},[this](const QJsonObject &data){
        status->setText(tr("已检查 %1 个文本图层").arg(data.value("total").toInteger()));
        const auto choice=fontDialog(this,data,selected);
        if (!choice) return;
        auto *item=layerItems.value(*choice);
        if (!item) return;
        tabs->setCurrentIndex(0);
        if (item->isHidden()) search->clear();
        for (auto *p=item->parent();p;p=p->parent()) p->setExpanded(true);
        select(item);
        layers->scrollToItem(item,QAbstractItemView::PositionAtCenter);
    });
}

void Window::assetReport(scene::ObjectId id)
{
    if (editor->hasDraft()) {status->setText(tr("请先应用文本    Ctrl+Enter"));return;}
    const auto root = assetRoot;
    status->setText(tr("正在读取资产引用…"));
    runJob([root, id](scene::Document &doc) {
        auto report = scene::AssetCatalog(doc, root).check(id);
        if (id) report.insert("selectedId", *id);
        return report;
    }, [this, id, root](const QJsonObject &report) {
        status->setText(tr("已读取资产引用"));
        const auto choice = showAssets(this, report, root);
        if (!choice.target.isEmpty()) {
            change([root,choice](scene::Document &doc){restoreAsset(doc,root,choice.target,choice.source);});
            return;
        }
        const auto output=choice.output;
        if (output.isEmpty() || !id) return;
        status->setText(tr("正在提取图层资产…"));
        runJob([root, id, output](scene::Document &doc) {
            return scene::AssetCatalog(doc, root).extract(*id, output);
        }, [this, output](const QJsonObject &result) {
            status->setText(tr("已提取 %1 个文件    ").arg(result.value("files").toInt()) + output);
            status->setToolTip(output.toHtmlEscaped());
        });
    });
}

void Window::enableRecovery(const QString &base,int seconds)
{
    if (localDataEnabled) return;
    localDataEnabled=true;
    const auto bounded=[](int value) { return value>=5 && value<=3600 ? value : value==0 ? 0 : 120; };
    checkpointSeconds=bounded(seconds);
    const QSettings prefs;
    for (const auto &type : {QString("video"),QString("web")})
        standaloneSeconds[type]=bounded(prefs.value(type+"/checkpointSeconds",checkpointSeconds).toInt());
    localRoot=base.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                            : QFileInfo(base).absoluteFilePath();
    QMetaObject::invokeMethod(worker,[this,base,path=localRoot,seconds=checkpointSeconds,other=standaloneSeconds] {
        auto &service=worker->recovery;
        try {
            if (path.isEmpty()) throw pkg::Error("未找到应用数据目录");
            if (base.isEmpty() && !QFileInfo::exists(path)) {
                QDir parent(QFileInfo(path).absolutePath());
                while (!parent.exists() && !parent.isRoot()) {
                    const auto next=QFileInfo(parent.absolutePath()).absolutePath();
                    if (next==parent.absolutePath()) break;
                    parent=QDir(next);
                }
                pkg::checkInputDirectory(parent.absolutePath());
                if (!QDir().mkpath(path)) throw pkg::Error("无法创建应用数据目录");
            }
            worker->localData=path;
            QMap<QString,QJsonArray> lists;
            QMap<QString,QString> errors;
            auto initialize=[&](const QString &type,int delay) {
                try {
                    auto &store=worker->history(type);
                    store.configure(path,delay);
                    lists.insert(type,store.list());
                } catch (const pkg::Error &e) { errors.insert(type,QString::fromUtf8(e.what())); }
            };
            initialize("scene",seconds);
            for (auto it=other.cbegin();it!=other.cend();++it) initialize(it.key(),it.value());
            const bool ready=service.configured();
            QMetaObject::invokeMethod(this,[this,ready,lists,errors] {
                recoveryAvailable=ready;
                recoveryErrors=errors;
                updateActions();
                for (auto it=lists.cbegin();it!=lists.cend();++it) countRecovery(it.key(),it.value());
                showBackupState(backupStatus);
            });
            auto *clock=new QTimer(worker);
            auto tick=[this,previous=QJsonObject{}]() mutable {
                worker->recovery.poll();
                const auto state=worker->recovery.status();
                if (state==previous) return;
                previous=state;
                QMetaObject::invokeMethod(this,[this,state] { showBackupState(state); });
            };
            connect(clock,&QTimer::timeout,worker,std::move(tick));
            clock->start(1000);
        } catch (const pkg::Error &e) {
            QMetaObject::invokeMethod(this,[this,error=QString::fromUtf8(e.what())] {
                showBackupState({{"error",error}});
            });
        }
    });
}

void Window::countRecovery(const QString &type,const QJsonArray &points)
{
    auto &orphanCount=orphanCounts[type];
    orphanCount=0;
    for (const auto &v : points) {
        const auto item=v.toObject();
        if (!item.value("current").toBool() && !item.value("active").toBool() &&
            item.value("automatic").toBool() && !item.contains("error")) ++orphanCount;
    }
    showBackupState(backupStatus);
}

void Window::showBackupState(const QJsonObject &state)
{
    backupStatus=state;
    auto error=state.value("error").toString();
    if (error.isEmpty()) error=state.value("recentError").toString();
    if (error.isEmpty() && !recoveryErrors.isEmpty()) error=recoveryErrors.first();
    int orphanCount=0;
    for (const auto count : std::as_const(orphanCounts)) orphanCount+=count;
    QString text;
    if (!error.isEmpty()) text=tr("备份与历史异常");
    else if (state.value("saving").toBool()) text=tr("正在备份…");
    else if (orphanCount) text=tr("可恢复 %1").arg(orphanCount);
    recoveryNotice->setText(text);
    recoveryNotice->setVisible(!text.isEmpty());
    recoveryNotice->setToolTip(error.isEmpty() ? tr("最近项目与恢复  Ctrl+Shift+O") : error.toHtmlEscaped());
}

void Window::manageRecovery()
{
    if (m_busy || nativeMode) return;
    if (!recoveryAvailable && recoveryErrors.isEmpty()) {
        QMessageBox error(QMessageBox::Warning,tr("本地备份不可用"),{},QMessageBox::Ok,this);
        error.setTextFormat(Qt::PlainText);
        error.setText(backupStatus.value("error").toString(tr("正在检查恢复目录，请稍后重试。")));
        error.exec();
        return;
    }
    RecoveryHost host;
    host.canSave=recoveryAvailable && !m_path.isEmpty() && !editor->hasDraft() && !pendingEdit;
    host.interval=checkpointSeconds;
    if (!orphanCounts.value("scene")) {
        if (orphanCounts.value("video")) host.initialType="video";
        else if (orphanCounts.value("web")) host.initialType="web";
    }
    host.open=[this](const QString &type,const QString &path,const QString &project) {
        if (type!="scene") { openWallpaper(path,type=="web"); return; }
        if (!path.isEmpty() && openButton->isEnabled() && discardChanges()) load(path,{},{},false,project);
    };
    host.restore=[this](const QString &type,const QString &key,QString name) {
        if (type!="scene") { openWallpaper({},type=="web",{},key); return; }
        if (!discardChanges()) return;
        // A record label is never an input filename.
        name.replace(QRegularExpression(R"([\\/:*?"<>|\x00-\x1F])"),"_");
        load(tr("恢复副本 · ")+name.left(120)+".pkg",{},
             [owner=worker,key]{return owner->recovery.restore(key);},true);
    };
    host.submit=[this](QString type,QString op,QString key,int seconds,RecoveryHost::Reply done) {
        QMetaObject::invokeMethod(worker,[this,type,op,key,seconds,done,library=assetRoot,delay=standaloneSeconds.value(type,checkpointSeconds)] {
            QJsonObject result;
            QString error;
            auto &service=worker->history(type);
            try {
                if (!service.configured()) service.configure(worker->localData,delay);
                if (op=="check") result=type=="scene" ? service.verify(key,library)
                                                       : project::Wallpaper::verify(service,key);
                else if (op=="resolve") result=service.recentProject(key);
                else {
                    if (op=="save" && type=="scene") result.insert("selected",service.save().value("key"));
                    else if (op=="remove") service.remove(key);
                    else if (op=="forget") service.forget(key);
                    else if (op=="configure") service.configure(worker->localData,seconds);
                    result.insert("intervalSeconds",service.status().value("intervalSeconds"));
                    result.insert("points",service.list());
                    // A corrupt recent list must never hide otherwise valid backups.
                    try { result.insert("recent",service.recent()); }
                    catch (const pkg::Error &e) { result.insert("recentError",QString::fromUtf8(e.what())); }
                }
            } catch (const pkg::Error &e) { error=QString::fromUtf8(e.what()); }
            QMetaObject::invokeMethod(this,[this,type,op,result,error,done] {
                if (result.contains("points")) {
                    if (type=="scene") recoveryAvailable=true;
                    recoveryErrors.remove(type);
                    countRecovery(type,result.value("points").toArray());
                    updateActions();
                }
                if (op=="configure" && result.contains("intervalSeconds")) {
                    const int delay=result.value("intervalSeconds").toInt();
                    if (type=="scene") checkpointSeconds=delay;
                    else standaloneSeconds[type]=delay;
                    QSettings().setValue(type=="scene" ? "checkpointSeconds" : type+"/checkpointSeconds",delay);
                }
                done(result,error);
            });
        });
    };
    showRecoveryDialog(this,std::move(host));
}

void Window::open(const QString &path)
{
    if (!path.isEmpty() && openButton->isEnabled() && discardChanges()) load(path);
}

void Window::createScene()
{
    const auto request = showNewScene(this);
    if (!request || !discardChanges()) return;
    load(request->title + ".pkg", {}, [options = *request] {
        return std::make_unique<scene::Document>(options.title, options.width, options.height, options.background);
    });
}

void Window::importPicture(const QString &path)
{
    if (!importAction->isEnabled() || path.isEmpty()) return;
    change([path](scene::Document &doc) { scene::importImage(doc, path); });
    status->setText(tr("正在导入图片…"));
}

void Window::openWallpaper(const QString &path,bool web,const QString &newTitle,const QString &recoveryKey)
{
    if ((recoveryKey.isEmpty() && path.isEmpty() && (!web || newTitle.isEmpty())) || !wallpaperAction->isEnabled() || findChild<QDialog *>("wallpaperEditor")) return;
    auto *window=new WallpaperDialog(this,path,[this] {
        if (!QFileInfo::exists(playerPath) && !choosePlayer()) return QString();
        return playerPath;
    },web,newTitle,{localRoot,recoveryKey,standaloneSeconds.value(web ? "web" : "video",checkpointSeconds)});
    window->open();
}

void Window::importVideo(const QString &path)
{
    if (!videoAction->isEnabled() || path.isEmpty()) return;
    if (m_path.isEmpty()) {
        open(path);
        return;
    }
    change([path](scene::Document &doc) { VideoInput::read(path).insert(doc); });
    status->setText(tr("正在检查并导入视频图层…"));
}

void Window::showEffects()
{
    inspectorAction->setChecked(true);
    inspectorTabs->setCurrentIndex(1);
    refreshEffects();
}

void Window::refreshEffects()
{
    if (inspectorTabs->currentIndex()!=1) return;
    if (requestedStack==selected) {
        if (!selected && effectsPanel->property("loaded").toBool()) {
            effectsPanel->display({});
            effectsPanel->setProperty("loaded",false);
        }
        return;
    }
    requestedStack=selected;
    const auto ticket=++stackTicket;
    effectsPanel->setEnabled(false);
    effectsPanel->setProperty("loaded",false);
    if (!selected) { effectsPanel->display({}); return; }
    QMetaObject::invokeMethod(worker,[this,ticket,id=*selected]{
        QJsonObject result;
        try { if (worker->renderer) result=worker->renderer->effectStack(id); }
        catch (const pkg::Error &) {}
        QMetaObject::invokeMethod(this,[this,ticket,result]{
            if (ticket!=stackTicket) return;
            effectsPanel->display(result);
            effectsPanel->setProperty("loaded",!result.isEmpty());
            updateActions();
        });
    });
}

void Window::openMask(const QJsonObject &request)
{
    const auto ticket=stackTicket;
    const auto heading=m_title;
    effectsPanel->setProperty("loaded",false);
    effectsPanel->setEnabled(false);
    status->setText(tr("正在读取遮罩…"));
    QMetaObject::invokeMethod(worker,[this,ticket,heading,request]{
        std::shared_ptr<MaskDraft> draft;
        QString error;
        try {
            if (worker->doc) draft=std::make_shared<MaskDraft>(*worker->doc,*worker->renderer,request);
        } catch (const pkg::Error &e) { error=QString::fromUtf8(e.what()); }
        QMetaObject::invokeMethod(this,[this,ticket,heading,draft,error]{
            if (ticket!=stackTicket) return;
            effectsPanel->setProperty("loaded",true);
            updateActions();
            if (!draft) {
                status->setText(tr("无法打开遮罩    ")+error);
                status->setToolTip(error.toHtmlEscaped());
                return;
            }
            if (!effectsPanel->isEnabled()) return;
            status->setText(tr("绘制遮罩"));
            if (paintMask(this,*draft,theme,heading) && ticket==stackTicket)
                change([draft](scene::Document &doc){draft->apply(doc);});
            else status->setText(tr("已取消遮罩绘制"));
        });
    });
}

void Window::designLayer(const QString &kind,scene::ObjectId id)
{
    if (m_busy || m_path.isEmpty() || editor->hasDraft() || (nativeMode && !liveSurface->editing())) return;
    const auto root=assetRoot;
    runJob([=](scene::Document &doc) {
        QJsonObject info;
        if (id) info.insert("layer",doc.get(id,""));
        if (kind=="text") {
            try { info.insert("fonts",scene::fontList(doc,root).value("fonts")); }
            catch (const pkg::Error &) { info.insert("fonts",scene::fontList(doc,{}).value("fonts")); }
        }
        return info;
    },[this,kind,id,root](const QJsonObject &info){
        if (nativeMode && (!liveSurface->editing() || stopping)) return;
        auto sample=[this,kind,id,root](QJsonObject args,SampleReady finished) {
            if (kind=="text" && !root.isEmpty()) args.insert("root",root);
            QMetaObject::invokeMethod(worker,[this,kind,id,args,finished] {
                scene::TextSample result;
                QString error;
                try { scene::designLayer(*worker->doc,kind,id,args,&result); }
                catch (const pkg::Error &e) { error=QString::fromUtf8(e.what()); }
                QMetaObject::invokeMethod(this,[result,error,finished] { finished(result,error); });
            });
        };
        auto chosen=layerDialog(this,kind,info.value("layer").toObject(),info.value("fonts").toArray(),sceneExtent,sample);
        if (!chosen || chosen->isEmpty()) return;
        if (kind=="text" && !root.isEmpty()) chosen->insert("root",root);
        inspectorTabs->setCurrentIndex(0);
        change([owner=worker,kind,id,args=*chosen](scene::Document &doc) {
            const auto result=scene::designLayer(doc,kind,id,args);
            owner->newSelection=QList<qint64>{result.value("id").toInteger()};
        });
    });
}

void Window::showAudio()
{
    if (!audioAction->isEnabled() || m_busy) return;
    const quint64 ticket=serial;
    runJob([root=assetRoot](scene::Document &doc) {
        return scene::audio::inspect(doc,{},root);
    },[this,ticket](const QJsonObject &state) {
        if (ticket!=serial || stopping || (nativeMode && !liveSurface->editing())) return;
        SpectrumHost host;
        if (nativeMode) host.unavailable=tr("停止 F5 预览后可读取频谱");
        else if (playerPath.isEmpty()) host.unavailable=tr("请先在播放菜单选择 Wallpaper Engine 播放器");
        host.cancel=[this]{worker->player.cancel();};
        host.start=[this,ticket,player=playerPath](const QJsonObject &args,SpectrumHost::Reply sample,SpectrumHost::Reply done) {
            if (ticket!=serial || m_busy || nativeMode || m_path.isEmpty() || player.isEmpty()) {
                done({{"error","场景已更改，或播放器正忙"}});
                return;
            }
            runJob([this,player,args,sample](scene::Document &) {
                try {
                    return worker->player.spectrum(player,args,{},[this,sample](const QJsonObject &row) {
                        QMetaObject::invokeMethod(this,[sample,row]{sample(row);},Qt::QueuedConnection);
                    });
                } catch (const pkg::Error &e) {
                    return QJsonObject{{"error",QString::fromUtf8(e.what())}};
                }
            },done);
        };
        const auto result=editAudio(this,state,selected,theme,host);
        if (!result || ticket!=serial || stopping || (nativeMode && !liveSurface->editing())) return;
        if (result->contains("locate")) {
            const auto row=result->value("locate").toObject();
            const auto id=row.value("id").toInteger();
            if (!layerItems.contains(id)) return;
            if (nativeMode) nativeSelect(id);
            else select(layerItems.value(id));
            if (row.value("kind")=="effect" || row.value("kind")=="particle") showEffects();
            return;
        }
        change([request=*result](scene::Document &doc){
            scene::audio::bind(doc,request.value("id").toInteger(),request.value("path").toString(),
                               request.value("response"),request.value("expectedHash").toString());
        });
    });
}

void Window::showParticleEditor()
{
    if (!particleAction->isEnabled() || !selected || m_busy) return;
    const auto id=*selected;
    const auto root=assetRoot;
    runJob([id,root](scene::Document &doc) {
        return QJsonObject{{"state",scene::particles::inspect(doc,id,root)},
                           {"name",doc.get(id,"").toObject().value("name")}};
    },[this,id,root](const QJsonObject &reply) {
        if (selected!=id || stopping || (nativeMode && !liveSurface->editing())) return;
        const auto state=reply.value("state").toObject();
        const auto result=editParticles(this,reply.value("name").toString(),state);
        if (!result || result->isEmpty() || selected!=id || stopping || (nativeMode && !liveSurface->editing())) return;
        change([id,root,steps=*result,sig=state.value("signature").toString()](scene::Document &doc) {
            scene::particles::edit(doc,id,root,steps,sig);
        });
    });
}

void Window::addComponent()
{
    if (assetRoot.isEmpty()) findChild<QAction *>("addAssetRoot")->trigger();
    if (assetRoot.isEmpty()) return;
    try {
        const auto root=assetRoot;
        auto catalog=scene::componentList(root);
        if (catalog.isEmpty()) {status->setText("未找到可用的原生组件，请检查资产目录");return;}
        const auto key=chooseComponent(this,catalog);
        if (key.isEmpty()) return;
        showEffects();
        change([root,key](scene::Document &doc){scene::addComponent(doc,root,key);});
    } catch (const pkg::Error &e) {status->setText(QString::fromUtf8(e.what()));}
}

void Window::newRig()
{
    if (!newRigAction->isEnabled() || !selected || m_busy) return;
    const auto id=*selected;
    const quint64 ticket=serial;
    const bool live=nativeMode;
    auto source=std::make_shared<scene::rig::Source>();
    runJob([id,source](scene::Document &doc) {
        *source=scene::rig::Source::open(doc,id);
        return QJsonObject{{"name",doc.get(id,"").toObject().value("name")}};
    },[this,id,ticket,live,source](const QJsonObject &layer) {
        const auto valid=[&]{
            return serial==ticket && selected==id && !stopping && nativeMode==live &&
                   (!live || liveSurface->editing());
        };
        if (!valid() || source->locked) return;
        const auto setup=setupRig(this,*source,layer.value("name").toString(QString::number(id)),theme);
        if (!setup || !valid()) return;
        change([id,data=*setup,expected=source->signature](scene::Document &doc) {
            scene::rig::create(doc,id,data.recipe,data.steps,expected);
        });
    });
}

void Window::showRig()
{
    if (!rigAction->isEnabled() || m_busy) return;
    const auto root=assetRoot;
    const quint64 ticket=serial;
    const bool live=nativeMode;
    runJob([root](scene::Document &doc){return scene::rig::list(doc,root);},
           [this,root,ticket,live](const QJsonObject &report) {
        if (serial!=ticket || nativeMode!=live || stopping || (live && !liveSurface->editing())) return;
        const auto models=report.value("layers").toArray();
        const auto issues=report.value("issues").toArray();
        scene::ObjectId choice;
        QMenu menu(this);
        for (const auto &v : models) {
            const auto item=v.toObject();
            const auto id=item.value("id").toInteger();
            if (!layerItems.contains(id)) continue;
            const bool locked=item.value("locked").toBool();
            if (selected==id && !locked) choice=id;
            const auto text=QString("%1  %2    ·    %3 根骨骼    %4 个顶点").arg(id)
                .arg(QString(layerItems.value(id)->text(0)).replace("&","&&"))
                .arg(item.value("boneCount").toInt()).arg(item.value("vertices").toInt());
            auto *action=menu.addAction(text+(locked ? tr("    已锁定") : QString()));
            action->setData(id);
            action->setEnabled(!locked);
        }
        for (const auto &v : issues) {
            const auto error=v.toObject();
            auto *text=menu.addAction(QString("%1    %2").arg(error.value("id").toInteger())
                                                .arg(error.value("message").toString().left(80)));
            text->setEnabled(false);
        }
        if (!choice) {
            if (menu.isEmpty()) {
                status->setText(tr("场景中未找到网格，选中图片后按 Ctrl+Shift+F11 创建。"));
                return;
            }
            const auto *target=menu.exec(canvas->mapToGlobal(QPoint(20,28)));
            if (!target || serial!=ticket || nativeMode!=live || stopping) return;
            choice=target->data().toLongLong();
            pickLayers(choice,false);
        }
        if (selected!=choice || m_busy) return;
        const qint64 id=*choice;
        auto draft=std::make_shared<scene::rig::Draft>();
        auto texture=std::make_shared<QImage>();
        runJob([owner=worker,root,id,draft,texture](scene::Document &doc) {
            *draft=scene::rig::Draft::open(doc,id,root);
            try { *texture=owner->renderer->layer(id,2048).pixels; }
            catch (const pkg::Error &) { /* The dialog labels the untextured view. */ }
            return QJsonObject{{"name",doc.get(id,"").toObject().value("name")}};
        },[this,ticket,id,root,live,draft,texture](const QJsonObject &layer) {
            const auto valid=[&] {
                return serial==ticket && !stopping && selected==id && live==nativeMode &&
                       (!live || liveSurface->editing());
            };
            if (!valid()) return;
            const auto steps=editRig(this,*draft,layer.value("name").toString(QString::number(id)),*texture,theme);
            if (!steps || steps->isEmpty() || !valid()) return;
            change([root,id,ops=*steps,signature=draft->expected](scene::Document &doc){
                scene::rig::edit(doc,id,root,ops,signature);
            });
        });
    });
}

void Window::showProgram(bool create)
{
    if (!programAction->isEnabled() || !selected || m_busy) return;
    const auto id=*selected;
    const quint64 ticket=serial;
    const auto current=effectsPanel->current();
    int index=-1;
    if (!create && selected==requestedStack && effectsPanel->property("loaded").toBool() &&
        current.value("file").toString().startsWith("effects/wpe_"))
        index=current.value("index").toInt(-1);
    const bool live=nativeMode;
    runJob([id,index](scene::Document &doc) {
        auto info=scene::program::inspect(doc,id,index);
        info.insert("layer",doc.get(id,"").toObject().value("name"));
        return info;
    },[this,ticket,id,index,live](const QJsonObject &state) {
        const auto valid=[&]{
            return ticket==serial && selected==id && !stopping && nativeMode==live &&
                   (!nativeMode || liveSurface->editing());
        };
        if (!valid()) return;
        const auto result=editProgram(this,state,theme,live);
        if (!result || !valid()) return;
        showEffects();
        change([id,index,program=*result,revision=state.value("expected").toString()](scene::Document &doc) {
            scene::program::build(doc,id,program,index,revision);
        });
    });
}

void Window::chooseEffect()
{
    if (!effectAction->isEnabled() || !selected) return;
    if (assetRoot.isEmpty()) findChild<QAction *>("addAssetRoot")->trigger();
    if (assetRoot.isEmpty()) return;
    status->setText(tr("正在读取原生效果…"));
    const auto id = *selected;
    const auto root = assetRoot;
    try {
        const auto effects = scene::effectTemplates(root);
        if (effects.isEmpty()) {
            status->setText(tr("未找到兼容效果，请检查资源菜单中的 Wallpaper 资产目录"));
            return;
        }
        status->setText(tr("已读取 %1 个原生效果").arg(effects.size()));
        const auto choice = showEffectDialog(this, m_title, effects);
        if (!choice) return;
        showEffects();
        change([id, root, option = *choice](scene::Document &doc) {
            scene::addEffect(doc, id, root, option.name, option.parameters);
        });
    } catch (const pkg::Error &e) {status->setText(QString::fromUtf8(e.what()));}
}

void Window::load(const QString &path, Command command, Factory create,bool restored,const QString &project)
{
    if (nativeMode) return;
    const quint64 ticket = ++serial;
    const auto id = m_id;
    const auto entry = m_entry;
    const int mib = limit->currentData().toInt();
    const int position = step->value();
    const bool movie = m_preview.meta.value("codec") == "MP4";
    exclusive = bool(command);
    progress(true);
    if (!path.isEmpty() || exclusive) {
        panel->widget()->setEnabled(false);
        openButton->setEnabled(false);
        step->setEnabled(false);
        limit->setEnabled(false);
    }
    exportPng->setEnabled(false);
    status->setText(path.isEmpty() ? "正在解码…" : "正在打开并合成场景…");
    const bool mayReuse=command && path.isEmpty() && !id && entry.isEmpty() &&
        m_preview.meta.value("mode")=="static-defaults" && !m_preview.pixels.isNull() &&
        !m_preview.meta.value("failed").toInt();
    // Qt shares both objects until a write. Never use a scaled thumbnail here.
    QMetaObject::invokeMethod(worker, [this, ticket, path, id, entry, mib, position, movie, command, create, restored, project, fonts=assetRoot,
                                      oldLayout=mayReuse ? canvas->sceneLayout() : Layout{},
                                      oldImage=mayReuse ? m_preview : Preview{}] {
        const auto report = [this, ticket](int percent) { if (ticket == serial) completed = percent; };
        if (ticket != serial) return;
        Reply reply;
        try {
            if (!path.isEmpty()) {
                auto opened=create ? OpenedDocument{create(),{}} : openEditable(path,project);
                auto doc=std::move(opened.document);
                if (!opened.conversion.isEmpty()) {
                    reply.newTitle=opened.conversion.value("name").toString();
                    reply.newSelection=QList<qint64>{opened.conversion.value("id").toInteger()};
                    reply.videoImported=reply.structural=true;
                }
                auto renderer = std::make_unique<Renderer>(*doc);
                renderer->assetRoot=fonts;
                renderer->textures.setLimit(mib);
                reply.render(*doc, *renderer, report);
                reply.path = path;
                reply.restored=restored;
                if (create) reply.newTitle = path.chopped(4);
                if (restored) worker->recovery.finish();
                const QFileInfo info(path);
                const auto label=info.fileName()=="scene.pkg" || info.fileName()=="project.json"
                    ? info.dir().dirName() : info.fileName();
                worker->recovery.attach(*doc,reply.newTitle.isEmpty() ? label : reply.newTitle,create ? QString() : path,project);
                worker->renderer = std::move(renderer);
                worker->doc = std::move(doc);
            } else {
                auto &r = *worker->renderer;
                const bool reuse=!oldImage.pixels.isNull() && r.assetRoot==fonts;
                r.assetRoot=fonts;
                const int frame = movie ? 0 : position, time = movie ? position : 0;
                if (id) reply.preview = r.layer(*id, 0, frame, time);
                else if (!entry.isEmpty()) reply.preview = r.texture(entry, 0, frame, time);
                else {
                    if (command) {
                        const auto before=reuse ? worker->doc->get({},"").toObject() : QJsonObject{};
                        const auto revision = worker->doc->revision();
                        const auto assets=worker->doc->assetVersion();
                        try { command(*worker->doc); }
                        catch (const pkg::Error &e) { reply.editError = QString::fromUtf8(e.what()); }
                        reply.newSelection=std::exchange(worker->newSelection,{});
                        if (worker->doc->revision() != revision) {
                            reply.structural = true;
                            if (assets!=worker->doc->assetVersion()) r.textures.clear();
                            else if (reuse && !reply.newSelection && reply.editError.isEmpty()) {
                                auto layout=oldLayout;
                                if (layout.refreshEffects(before,worker->doc->get({},"").toObject())) {
                                    reply.structural=false;
                                    reply.sameImage=true;
                                    reply.layout=std::move(layout);
                                    reply.preview=oldImage;
                                }
                            }
                        }
                    }
                    if (!reply.sameImage) reply.render(*worker->doc, r, report);
                }
            }
        } catch (const pkg::Error &e) {
            reply.error = QString::fromUtf8(e.what());
        }
        if (worker->doc) {
            reply.history=worker->doc->status();
            reply.projectControls=worker->doc->controls();
            reply.sceneRoot=worker->doc->get({},"").toObject();
        }
        if (worker->renderer) reply.cache = worker->renderer->textures.status();
        QMetaObject::invokeMethod(this, [this, ticket, reply, path] {
            if (ticket != serial) return;
            exclusive = false;
            progress(false);
            panel->widget()->setEnabled(!reply.path.isEmpty() || !m_path.isEmpty());
            openButton->setEnabled(true);
            step->setEnabled(true);
            limit->setEnabled(true);
            if (!path.isEmpty() && !reply.error.isEmpty()) {
                auto explanation = reply.error;
                if (explanation.contains("MP4") || explanation.contains("Video project"))
                    explanation=tr("视频导入失败，请检查同目录 MP4 文件、编码和大小。  ")+explanation;
                else if (explanation.startsWith("Unsupported web project"))
                    explanation = tr("这是网页壁纸。请使用「文件 → 编辑网页工程」或 Ctrl+Shift+W 打开 project.json。");
                status->setText(tr("打开失败    ") + explanation);
                status->setToolTip(explanation);
                exportPng->setEnabled(!m_preview.pixels.isNull());
                if (m_path.isEmpty()) canvas->display({}, "无法打开场景\n\n" + explanation);
                return;
            }
            apply(reply);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Window::apply(Reply reply)
{
    ++stackTicket;
    requestedStack.reset();
    effectsPanel->setProperty("loaded",false);
    if (!selected || !reply.path.isEmpty() || (reply.structural && !reply.layout.index.contains(*selected))) effectsPanel->display({});
    if (!reply.layout.size.isEmpty() || !reply.path.isEmpty()) sceneExtent = reply.layout.size;
    if (!reply.path.isEmpty()) {
        if (m_path.isEmpty()) inspectorAction->setChecked(layoutName == "studio" && width() >= 1140);
        m_path = reply.path;
        selected.reset();
        editor->reset();

        const QFileInfo file(m_path);
        const QString filename = !reply.newTitle.isEmpty() ? reply.newTitle
            : file.fileName() == "scene.pkg" || file.fileName() == "project.json"
            ? file.dir().dirName() + "  /  " + file.fileName() : file.fileName();
        project->setText(filename);
        setWindowTitle(filename + tr("[*] — WPE 壁纸编辑器"));
        project->setToolTip(reply.newTitle.isEmpty() ? m_path :
                            reply.restored ? tr("已恢复独立副本    Ctrl+Shift+E 导出项目") :
                                             tr("新建场景    Ctrl+Shift+E 导出项目"));
    }
    if (!reply.path.isEmpty() || reply.structural) {
        if (reply.structural) {
            if (reply.newSelection) {
                canvas->group=*reply.newSelection;
                selected=canvas->group.isEmpty() ? scene::ObjectId{} : scene::ObjectId(canvas->group.last());
            } else if (reply.nodes.size() > objectCount)
                selected = reply.nodes.last().toObject().value("id").toInteger();
            else if (selected && !reply.layout.index.contains(*selected)) selected.reset();
            editor->reset();
        }
        populate(reply.nodes, reply.textures);
        for (QTreeWidgetItemIterator i(layers); *i; ++i) {
            const auto thumb = reply.thumbnails.value((*i)->data(0, Qt::UserRole).toLongLong());
            if (!thumb.isNull()) {
                (*i)->setData(0, Qt::UserRole + 1, {});
                const auto key=(*i)->data(0,Qt::UserRole).toLongLong();
                const bool video=reply.preview.meta.value("videoLayers").toArray().contains(key);
                (*i)->setIcon(0, thumbnail(thumb,video));
                if (video) (*i)->setToolTip(0,tr("视频图层    Ctrl+L 按毫秒查看    F5 原生播放"));
            }
        }
        m_id.reset();
        m_entry.clear();
        m_title = "静态合成";
        noMatch->setVisible(reply.nodes.isEmpty());
        all->setChecked(!selected);
        if (auto *item = selected ? layerItems.value(*selected) : nullptr) {
            QSignalBlocker block(layers);
            layers->setCurrentItem(item);
            layers->scrollToItem(item);
            m_title = item->text(0);
            inspectorAction->setChecked(true);
        } else {
            all->setFocus();
        }
    }
    history = reply.history;
    projectControls=reply.projectControls;
    sceneRoot=reply.sceneRoot;
    updateActions();
    const bool ok = reply.error.isEmpty();
    const bool composite = !m_id && m_entry.isEmpty();
    const bool keepZoom = composite && reply.path.isEmpty() && m_preview.meta.contains("mode");
    canvas->setLayers(std::move(reply.layout), composite ? selected : scene::ObjectId{});
    if (!selected || !composite) canvas->group.clear();
    else if (!canvas->group.contains(*selected)) canvas->group={*selected};
    canvas->group.removeIf([this](qint64 id){ return !canvas->sceneLayout().index.contains(id); });
    exportPng->setEnabled(ok);
    controls->setEnabled(ok);
    one->setEnabled(ok);
    fit->setEnabled(ok);
    title->setText(m_title);
    title->setToolTip(m_title);
    status->setToolTip({});
    updateCache(reply.cache);
    problems->clear();
    auto meta = reply.preview.meta;
    const auto notes = meta.value("issues").toArray();
    const auto summary=meta.value("issueSummary").toObject();
    const auto info=summary.value("info").toObject();
    const int failures=summary.value("errors").toInt()+int(!ok);
    QMap<QString,QStringList> details;
    for (const auto &v : notes) {
        const auto note=v.toObject();
        const auto code=note.value("code").toString();
        if (note.value("severity")=="error") {
            auto *item=new QListWidgetItem(tr("错误    ")+diagnostic(note),problems);
            item->setToolTip(item->text().toHtmlEscaped());
        } else {
            const auto key=note.value("category").toString(code);
            details[key].append(diagnostic(note));
        }
    }
    const auto group=[&](const QString &key,const QString &caption) {
        const int count=info.value(key).toArray().size();
        if (!count) return;
        auto *item=new QListWidgetItem(caption.arg(count),problems);
        item->setToolTip(details.value(key).join('\n').toHtmlEscaped());
    };
    group("native",tr("原生预览    静态画布未运行 %1 个对象的引擎功能，按 F5 查看"));
    group("static-limit",tr("静态近似    %1 个对象未完整呈现，悬停查看详情"));
    group("system-font",tr("字体替代    %1 个文本层暂用系统字体，请检查资产目录"));
    group("glyph-fallback",tr("字体覆盖    %1 层的主字体不含部分字符，可从“资源”查看字体检查"));
    group("glyph-missing",tr("静态缺字    %1 个文本层仍有字形无法绘制，悬停查看编码"));
    group("off-canvas",tr("画布之外    %1 个图层超出画布，可在「视图」中查看工程投影"));
    QString explanation = reply.error;
    if (!ok) {
        if (reply.error == "Layer has no base image") explanation = tr("此图层没有基础贴图。请选择图片图层或返回整张场景。");
        else if (reply.error.startsWith("Engine-only")) explanation = tr("此图层需要引擎支持，暂时无法单独预览。");
        else if (reply.error.startsWith("Cannot decode video")) explanation = tr("此时间点没有可用画面。请调小毫秒值重试。");
        problems->insertItem(0,tr("错误    ")+explanation);
    }
    issues->setEnabled(problems->count() != 0);
    issues->setText(failures ? tr("  错误  %1").arg(failures) : tr("  预览说明"));
    issues->setToolTip(tr("错误 %1 项，静态说明 %2 类。Ctrl+D 展开，悬停查看图层明细。").arg(failures).arg(info.size()));
    issues->setAccessibleName(issues->text());
    if (ok && !composite) {
        auto *item = m_id ? layers->currentItem() : entries->currentItem();
        if (item) {
            item->setData(0, Qt::UserRole + 1, {});
            item->setIcon(0, thumbnail(reply.preview.pixels,meta.value("codec")=="MP4"));
        }
    }
    if (!reply.path.isEmpty() || !problems->count()) issues->setChecked(false);
    if (!ok) {
        dimensions->clear();
        status->setText("无法预览所选内容");
        status->setToolTip(reply.error);
        canvas->display({}, tr("无法预览所选内容\n\n") + explanation);
        canvas->setAccessibleDescription(explanation);
        responsive();
        m_preview.pixels = {};
        refreshInspector();
        return;
    }
    m_preview = std::move(reply.preview);
    refreshInspector();
    updateActions();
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
        all->setIcon(QIcon(QPixmap::fromImage(m_preview.pixels.scaled(156,90,Qt::KeepAspectRatio,
                                                                    Qt::SmoothTransformation))));
        all->setIconSize({44,26});
        status->setText(QString("静态默认值    ·    已绘制 %1 层    ·    隐藏 %2 层")
                            .arg(meta.value("drawn").toInt()).arg(meta.value("hidden").toInt()));
        status->setToolTip(tr("静态合成未运行脚本、粒子和特效。按 F5 用 Wallpaper Engine 预览。"));
    } else {
        const auto path = meta.value("entry").toString("纯色图层");
        const auto info = frames ? QString("图集共 %1 帧    ·    ").arg(frames)
                         : m_id ? QString("图层原图    ·    ") : QString();
        status->setText(info + path);
        status->setToolTip(path);
    }
    canvas->setAccessibleDescription(m_title + "  " + dim);
    responsive();
    if (selected && composite) {
        status->setText(tr("Ctrl+点击多选    Shift+点击选层    方向键微调    右键平移    Ctrl+滚轮缩放"));
        if (!reply.path.isEmpty() || !reply.thumbnails.isEmpty()) {
            auto *item = layerItems.value(*selected);
            const auto thumb = reply.thumbnails.value(*selected);
            if (item && !thumb.isNull()) item->setIcon(0, thumbnail(thumb,meta.value("videoLayers").toArray().contains(*selected)));
        }
    }
    if (!reply.editError.isEmpty()) {
        status->setText(tr("编辑失败    ") + reply.editError);
        status->setToolTip(reply.editError.toHtmlEscaped());
    } else if (reply.videoImported) {
        status->setText(tr("已用原视频新建场景    F5 原生播放    Ctrl+Shift+E 导出独立项目"));
    } else if (composite && selected && meta.value("videoLayers").toArray().contains(*selected)) {
        status->setText(tr("视频图层    Ctrl+L 按毫秒查看    F5 原生播放"));
    } else if (composite && objectCount == 0) {
        status->setText(tr("Ctrl+I 导入图片    Ctrl+Alt+V 导入视频    也可拖入画布"));
    } else if (reply.structural && canvas->selection() &&
               !canvas->selection()->object.value("effects").toArray().isEmpty()) {
        status->setText(tr("图层含原生效果    按 F5 查看动态预览"));
    }
    if (!reply.sameImage) canvas->display(m_preview.pixels, {}, keepZoom);
    if (canvas->group.size()>1) showGroup();
    if (resumeView) {
        if (reply.editError.isEmpty()) startNative(activePlayer);
        else resumeView.reset();
    }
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
    const auto current = nativeMode ? liveFrame : m_preview;
    if (current.pixels.isNull()) return;
    auto path = QFileDialog::getSaveFileName(this, "导出到新的 PNG 文件", "preview.png", "PNG (*.png)",
                                              nullptr, QFileDialog::DontConfirmOverwrite);
    if (path.isEmpty()) return;
    if (!path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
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
        const auto path = urls.first().toLocalFile();
        if (QStringList{"png", "jpg", "jpeg", "bmp"}.contains(QFileInfo(path).suffix().toLower())) {
            if (!importAction->isEnabled()) {
                status->setText(tr("请先新建或打开可编辑场景，再导入图片"));
                return;
            }
            importPicture(path);
        } else if (path.endsWith(".mp4",Qt::CaseInsensitive)) {
            if (!videoAction->isEnabled()) return;
            importVideo(path);
        } else open(path);
        event->acceptProposedAction();
    }
}

Preview Window::snapshot(scene::Document &doc, Renderer &renderer, const QString &filename,
                         const QString &layout, const QString &mode, QSize size, scene::ObjectId selected, GuideOptions guides, QList<qint64> group, QPoint pan, double zoom)
{
    // No desktop capture or preference writes. Render only our own widget tree.
    Window window(layout, mode);
    window.canvas->guides.options = guides;
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(size);
    Reply reply;
    reply.path = filename;
    reply.render(doc, renderer);
    window.panel->widget()->setEnabled(true);
    window.apply(std::move(reply));
    if (selected) window.select(window.layerItems.value(*selected));
    window.show();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    if (group.size()>1) {
        window.canvas->group=group;
        window.showGroup();
    }
    if (zoom!=1.) window.canvas->zoom(zoom);
    window.canvas->pan(pan);
    auto pixels = window.grab().toImage().convertToFormat(QImage::Format_RGBA8888);
    if (pixels.isNull()) throw pkg::Error("Unable to capture Qt workspace");
    return {pixels, {{"layout", layout}, {"theme", mode},
                     {"resolvedTheme", window.theme.surface.lightness() > 128 ? "light" : "dark"},
                     {"width", window.width()}, {"height", window.height()},
                     {"devicePixelRatio", window.devicePixelRatioF()}}};
}
} // namespace wpe::gui
