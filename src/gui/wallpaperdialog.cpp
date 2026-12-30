// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "wallpaperdialog.h"
#include "videopane.h"
#include "webpane.h"
#include "project/web.h"
#include "propertydialog.h"
#include "project/wallpaper.h"
#include "scene/recovery.h"
#include "native/preview.h"
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <atomic>
#include <utility>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;
QPushButton *button(const QString &name,const QString &text)
{
    auto *b=new QPushButton(text);
    b->setObjectName(name);
    b->setAutoDefault(false);
    return b;
}

QLabel *plain(const QString &name)
{
    auto *label=new QLabel;
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return label;
}

QString errorText(const QString &message)
{
    if (message.contains("Expected a Web")) return "请选择网页壁纸的 project.json。";
    if (message.contains("Web asset already exists")) return "工程中已有同名文件。请选择其他名称或使用替换。";
    if (message.contains("Local Web references")) return "部分引用越过工程目录或路径无效。请先修正再预览。";
    if (message.contains("Stale Web")) return "文件已经改变，请重新读取最新内容。";
    if (message.contains("Missing HTML")) return "找不到入口文件，请核对相对路径和大小写。";
    if (message.contains("Expected 0 <=")) return "请把出点设在入点之后，且不超过原片时长。";
    if (message.contains("Input project",Qt::CaseInsensitive)) return "请选择原工程外的新目录。";
    if (message.contains("already exists")) return "目标已存在，请输入一个新的目录名。";
    if (message.contains("cancel",Qt::CaseInsensitive)) return "操作已取消。";
    if (message.contains("Duplicate",Qt::CaseInsensitive) && message.contains("tag"))
        return "标签请每行写一项，名称不能重复。";
    if (message.contains("not running") || message.contains("before previewing"))
        return "请先运行所选的 Wallpaper Engine 播放器。";
    if (message.contains("Expected a title")) return "标题与标签不能为空，也不能包含换行或控制字符。";
    if (message.contains("Missing preview image")) return "找不到封面文件，请更换或移除封面。";
    if (message.contains("Choose a project directory") || message.contains("Expected a Video wallpaper project")) return "请选择视频壁纸的 project.json 或一个 MP4。";
    return message;
}
} // namespace

class WallpaperInfo final : public QWidget {
public:
    std::function<void()> changed;
    std::function<void(const Obj &)> modify;
    std::function<void(const QString &)> setCover;

    WallpaperInfo()
    {
        setObjectName("wallpaperInfo");
        auto *form=new QVBoxLayout(this);
        form->setContentsMargins(0,0,0,0);
        form->setSpacing(6);
        auto caption=[&](const QString &name,QWidget *widget) {
            auto *label=new QLabel(name);
            label->setBuddy(widget);
            widget->setAccessibleName(name);
            form->addWidget(label);
        };
        title=new QLineEdit;
        title->setObjectName("wallpaperTitle");
        caption("标题",title);
        form->addWidget(title);
        description=new QPlainTextEdit;
        description->setTabChangesFocus(true);
        description->setObjectName("wallpaperDescription");
        description->setMinimumHeight(52);
        description->setPlaceholderText("添加工程说明");
        caption("说明",description);
        form->addWidget(description,2);
        tags=new QPlainTextEdit;
        tags->setObjectName("wallpaperTags");
        tags->setPlaceholderText("每行一个标签");
        tags->setTabChangesFocus(true);
        tags->setMinimumHeight(48);
        caption("标签",tags);
        form->addWidget(tags,1);
        auto *applyRow=new QHBoxLayout;
        reset=button("wallpaperReset","还原信息");
        apply=button("wallpaperApply","应用信息");
        applyRow->addStretch();
        applyRow->addWidget(reset);
        applyRow->addWidget(apply);
        form->addLayout(applyRow);
        form->addSpacing(4);
        auto *images=new QHBoxLayout;
        auto *right=new QVBoxLayout;
        right->setSpacing(4);
        cover=plain("wallpaperCover");
        cover->setAccessibleName("封面");
        cover->setAlignment(Qt::AlignCenter);
        cover->setMinimumSize(90,74);
        cover->setFrameStyle(QFrame::StyledPanel);
        choose=button("wallpaperPickCover","更换封面…");
        remove=button("wallpaperRemoveCover","移除封面");
        right->addWidget(choose);
        right->addWidget(remove);
        images->addWidget(cover,1);
        images->addLayout(right);
        form->addLayout(images);
        connect(choose,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(this,"更换封面",{},"封面图片 (*.jpg *.jpeg *.png *.gif *.bmp)");
            if (!path.isEmpty() && setCover) setCover(path);
        });
        connect(remove,&QPushButton::clicked,this,[this]{ if (setCover) setCover({}); });
        auto notify=[this]{ if (!sync && changed) changed(); };
        connect(title,&QLineEdit::textChanged,this,notify);
        connect(description,&QPlainTextEdit::textChanged,this,notify);
        connect(tags,&QPlainTextEdit::textChanged,this,notify);
        connect(reset,&QPushButton::clicked,this,&WallpaperInfo::restore);
        connect(apply,&QPushButton::clicked,this,[this]{ if (modify) modify(edits()); });
    }

    void restore()
    {
        sync=true;
        title->setText(initialTitle);
        description->setPlainText(initialDescription);
        tags->setPlainText(initialTags);
        // Qt normalizes line endings for plain text. Remember the displayed
        // strings so editing just a title never rewrites a description.
        initialTitle=title->text();
        initialDescription=description->toPlainText();
        initialTags=tags->toPlainText();
        sync=false;
        if (changed) changed();
    }

    void load(const Obj &state,const QImage &poster)
    {
        initialTitle=state.value("title").toString();
        initialDescription=state.value("description").toString();
        QStringList lines;
        for (const auto &v : state.value("tags").toArray()) lines.append(v.toString());
        initialTags=lines.join('\n');
        hasCover=!state.value("preview").toString().isEmpty();
        cover->setToolTip(state.value("preview").toString());
        if (poster.isNull()) cover->setText(hasCover ? "封面不可用" : "无封面");
        else {
            auto picture=QPixmap::fromImage(poster);
            picture.setDevicePixelRatio(devicePixelRatioF());
            cover->setPixmap(picture);
        }
        restore();
    }

    Obj edits() const
    {
        Obj result;
        if (title->text()!=initialTitle) result.insert("title",title->text());
        if (description->toPlainText()!=initialDescription) result.insert("description",description->toPlainText());
        if (tags->toPlainText()!=initialTags) {
            QJsonArray lines;
            for (const auto &line : tags->toPlainText().split('\n'))
                if (!line.trimmed().isEmpty()) lines.append(line.trimmed());
            result.insert("tags",lines);
        }
        return result;
    }

    void updateAccess(bool enable)
    {
        title->setEnabled(enable);
        description->setEnabled(enable);
        tags->setEnabled(enable);
        const bool dirty=!edits().isEmpty();
        apply->setEnabled(enable && dirty);
        reset->setEnabled(enable && dirty);
        choose->setEnabled(enable && !dirty);
        remove->setEnabled(enable && !dirty && hasCover);
    }
private:
    QLineEdit *title;
    QPlainTextEdit *description,*tags;
    QLabel *cover;
    QPushButton *apply,*reset,*choose,*remove;
    QString initialTitle,initialDescription,initialTags;
    bool hasCover=false,sync=false;
};

struct WallpaperDialog::Worker final : QObject {
    std::unique_ptr<project::Wallpaper> doc;
    std::unique_ptr<scene::Recovery> store;
    QString storeError;
    std::atomic_bool orderlyClose=false;
    ~Worker() override { if (store) store->finish(orderlyClose.load()); }
    NativePreview player;
    WebPane::Index index;
    std::atomic_bool cancelled=false;
    bool playing=false;
};

struct WallpaperDialog::Result {
    Obj state,backup;
    QImage poster;
    WebPane::Page page;
    QString error;
    bool playing=false;
};

WallpaperDialog::WallpaperDialog(QWidget *parent,const QString &input,std::function<QString()> getPlayer,
                                 bool webpage,const QString &newTitle,WallpaperRecovery local)
    : QDialog(parent),fileName(newTitle.isEmpty() ? QFileInfo(input).fileName() : newTitle),playerPath(std::move(getPlayer)),worker(new Worker)
{
    if (!local.key.isEmpty()) fileName="恢复副本";
    if (fileName.compare("project.json",Qt::CaseInsensitive)==0) fileName=QFileInfo(input).dir().dirName();
    setObjectName("wallpaperEditor");
    setProperty("authoring",true);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_WindowPropagation);
    if (parent->testAttribute(Qt::WA_DontShowOnScreen)) setAttribute(Qt::WA_DontShowOnScreen);
    setWindowFlag(Qt::WindowContextHelpButtonHint,false);
    setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    setSizeGripEnabled(true);
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(12,10,12,10);
    layout->setSpacing(9);
    auto *top=new QHBoxLayout;
    file=plain("wallpaperFile");
    file->setText(fileName);
    file->setToolTip(QDir::toNativeSeparators(input));
    top->addWidget(file,1);
    undo=button("wpUndo","撤销");
    redo=button("wpRedo","重做");
    replace=button("wpReplace","替换视频…");
    properties=button("wpProperties","用户属性…");
    play=button("wpPlay","原生预览");
    for (auto b : {undo,redo,replace,properties,play}) top->addWidget(b);
    layout->addLayout(top);

    video=new VideoPane;
    native=new MovieScreen;
    native->setObjectName("wallpaperNative");
    views=new QStackedWidget;
    views->addWidget(video);
    if (webpage) {
        web=new WebPane(parent->palette().color(QPalette::Window).lightness()<128);
        views->addWidget(web);
        views->setCurrentWidget(web);
        replace->hide();
    }
    views->addWidget(native);
    details=new WallpaperInfo;
    auto *row=new QHBoxLayout;
    row->setSpacing(14);
    row->addWidget(views,web ? 76 : 7);
    row->addWidget(details,web ? 24 : 3);
    layout->addLayout(row,1);
    auto *bottom=new QHBoxLayout;
    notice=plain("wallpaperMessage");
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    progress=new QProgressBar;
    progress->setMaximumWidth(148);
    progress->setAccessibleName("处理进度");
    cancel=button("wpCancel","取消剪辑");
    checkpoint=button("wpCheckpoint","创建恢复点");
    checkpoint->setVisible(!local.directory.isEmpty());
    connect(checkpoint,&QPushButton::clicked,this,&WallpaperDialog::createPoint);
    save=button("wpSave","另存工程…");
    closeButton=button("wpClose","关闭");
    bottom->addWidget(notice,1);
    for (QWidget *w : QList<QWidget *>{progress,cancel,checkpoint,save,closeButton}) bottom->addWidget(w);
    layout->addLayout(bottom);

    connect(undo,&QPushButton::clicked,this,[this]{ run("正在撤销…",[](Worker &w){ w.doc->undo(); }); });
    connect(redo,&QPushButton::clicked,this,[this]{ run("正在重做…",[](Worker &w){ w.doc->redo(); }); });
    connect(properties,&QPushButton::clicked,this,[this] {
        if (auto change=propertyDialog(this,current.value("properties").toObject(),false))
            details->modify({{"values",*change}});
    });
    connect(replace,&QPushButton::clicked,this,[this]{
        replaceMovie(QFileDialog::getOpenFileName(this,"选择替换视频",{},"视频 (*.mp4)"));
    });
    connect(save,&QPushButton::clicked,this,&WallpaperDialog::chooseExport);
    connect(play,&QPushButton::clicked,this,[this]{ if (live) stop(); else choosePlayer(); });
    connect(closeButton,&QPushButton::clicked,this,&WallpaperDialog::reject);
    connect(cancel,&QPushButton::clicked,this,[this]{
        worker->cancelled=true;
        cancel->setEnabled(false);
        message("正在取消…");
    });
    details->modify=[this](const Obj &edits) {
        run("正在应用属性…",[edits](Worker &w){ w.doc->update(edits); });
    };
    details->setCover=[this](const QString &path){changeCover(path);};
    video->draftChanged=details->changed=[this]{ updateAccess(); };
    if (web) {
        web->changed=[this]{updateAccess();};
        web->run=[this](WebPane::Command command) {
            const auto label=command ? "正在更新工程…" : "正在读取文件…";
            run(label,[cmd=std::move(command)](Worker &w){if (cmd) cmd(*w.doc);});
        };
        web->analyze=[this](quint64 id,const QString &lang,const QString &source) {
            QMetaObject::invokeMethod(worker,[this,id,lang,source]{
                Obj report;
                try { report=project::web::analyze(lang,source,true); }
                catch (const std::exception &) { report={{"incomplete",true}}; }
                QMetaObject::invokeMethod(this,[this,id,report]{web->syntaxResult(id,report);},Qt::QueuedConnection);
            },Qt::QueuedConnection);
        };
    }
    video->request=[this](int ms,bool source){ videoFrame(ms,source); };
    video->apply=[this](project::Range range) {
        run("正在从原片生成剪辑…",[this,range](Worker &w) {
            w.doc->trim(range,[this,&w](int percent) {
                QMetaObject::invokeMethod(this,[this,percent]{ progress->setValue(percent); },Qt::QueuedConnection);
                return !w.cancelled;
            });
        },true);
    };
    auto key=[this](const QKeySequence &ks,QPushButton *action) {
        action->setToolTip(ks.toString(QKeySequence::NativeText));
        new QShortcut(ks,this,[action]{ action->click(); });
    };
    key(QKeySequence::Undo,undo);
    key(QKeySequence::Redo,redo);
    key(QKeySequence("Ctrl+S"),save);
    key(QKeySequence("Ctrl+Alt+S"),checkpoint);
    key(QKeySequence(Qt::Key_F5),play);
    key(QKeySequence(Qt::Key_F8),properties);

    heartbeat=new QTimer(this);
    heartbeat->setInterval(16);
    connect(heartbeat,&QTimer::timeout,this,&WallpaperDialog::nextLiveFrame);
    worker->moveToThread(&thread);
    connect(&thread,&QThread::finished,worker,&QObject::deleteLater);
    thread.start();
    resize((web ? QSize(1120,600) : QSize(974,540)).boundedTo(screen()->availableGeometry().size()-QSize(24,56)));
    const auto label=!local.key.isEmpty() ? "正在恢复独立副本…" : webpage ? "正在读取网页工程…" : "正在打开视频…";
    run(label,[this,input,newTitle,webpage,local](Worker &w) {
        if (!local.directory.isEmpty()) {
            try {
                w.store=std::make_unique<scene::Recovery>(scene::Recovery::Resolve{},
                             webpage ? scene::Recovery::Kind::Web : scene::Recovery::Kind::Video);
                w.store->configure(local.directory,local.seconds);
            } catch (const pkg::Error &e) {
                if (!local.key.isEmpty()) throw;
                w.store.reset();
                w.storeError=QString::fromUtf8(e.what());
            }
        }
        if (!local.key.isEmpty()) {
            if (!w.store) throw pkg::Error("本地备份不可用");
            w.doc=project::Wallpaper::restore(*w.store,local.key);
        } else if (!newTitle.isEmpty()) {
            w.doc=std::make_unique<project::Wallpaper>(project::Wallpaper::NewWeb{newTitle});
        } else w.doc=std::make_unique<project::Wallpaper>(input,webpage ? "web" : "video");
        if (!w.store) return;
        w.doc->attach(*w.store,input);
        auto *clock=new QTimer(&w);
        connect(clock,&QTimer::timeout,&w,[this,&w,last=Obj{}]() mutable {
            w.store->poll();
            const auto state=w.store->status();
            if (state==last) return;
            last=state;
            QMetaObject::invokeMethod(this,[this,state]{ backupState(state); },Qt::QueuedConnection);
        });
        clock->start(1000);
    });
}

WallpaperDialog::~WallpaperDialog()
{
    heartbeat->stop();
    worker->cancelled=true;
    worker->player.cancel();
    thread.quit();
    thread.wait();
}

void WallpaperDialog::message(const QString &text)
{
    notice->setText(text);
    notice->setToolTip(text);
    notice->setAccessibleDescription(text);
}

bool WallpaperDialog::pending() const
{
    return (web ? web->pending() : video->pending()) || !details->edits().isEmpty();
}

bool WallpaperDialog::mayEdit() const
{
    return !working && !live && !current.isEmpty() && !pending();
}

void WallpaperDialog::updateAccess()
{
    const bool enabled=!working && !live && !current.isEmpty();
    const bool direct=mayEdit();
    const bool editingInfo=!details->edits().isEmpty();
    const bool editingClip=web ? web->pending() : video->pending();
    undo->setEnabled(direct && current.value("canUndo").toBool());
    redo->setEnabled(direct && current.value("canRedo").toBool());
    properties->setEnabled(direct && !current.value("properties").toObject().isEmpty());
    replace->setEnabled(direct);
    const bool valid=!current.contains("previewError");
    const bool blocked=web && workerBlocked;
    play->setEnabled((!working && live) || (direct && valid && !blocked));
    play->setText(live ? "停止预览" : "原生预览");
    save->setEnabled(direct && valid);
    checkpoint->setEnabled(direct && backupReady);
    closeButton->setEnabled(!working);
    details->updateAccess(enabled && !editingClip);
    if (web) web->updateAccess(enabled && !editingInfo);
    else video->updateAccess(enabled && !editingInfo,enabled);
    const auto marker=current.value("dirty").toBool() || pending() ? "*" : "";
    setWindowTitle(fileName+marker+(web ? " — 网页壁纸" : " — 视频壁纸"));
    if (working) return;
    if (live) normalHint="Wallpaper Engine 原生播放    F5 停止";
    else if (editingInfo) normalHint="请先应用或还原右侧的工程信息";
    else if (web && editingClip) normalHint="当前页尚未应用    Ctrl+Enter 应用源码    还原可放弃修改";
    else if (editingClip) normalHint="本次选区尚未应用    更改时段将重新编码视频";
    else if (!valid) normalHint=errorText(current.value("previewError").toString());
    else if (blocked) normalHint="引用越界或路径无效，请先修正再预览";
    else if (web && current.value("omitted").toInt())
        normalHint=QString("有 %1 项未纳入工程    另存时仅保留文件树中的内容").arg(current.value("omitted").toInt());
    else if (web) normalHint="离线编辑    Ctrl+S 另存工程    F5 原生预览";
    else if (!video->showingSource()) normalHint="当前显示剪辑结果    切换到原片可重新选段";
    else normalHint="原片取帧    I 设入点    O 设出点    F5 原生预览";
    message(normalHint);
}

void WallpaperDialog::run(const QString &label,Job job,bool cancelable)
{
    if (working) return;
    working=true;
    ++change;
    cancel->setVisible(cancelable);
    cancel->setEnabled(cancelable);
    progress->show();
    progress->setRange(0,cancelable ? 100 : 0);
    progress->setValue(0);
    updateAccess();
    message(label);
    worker->cancelled=false;
    const QSize thumb=QSize(116,74)*devicePixelRatioF();
    const auto selection=web ? web->requested() : WebPane::Location{};
    QMetaObject::invokeMethod(worker,[this,job=std::move(job),thumb,selection]{
        Result out;
        try {
            job(*worker);
            out.state=worker->doc->status();
            if (worker->doc->isWeb() && !worker->playing)
                out.page=WebPane::read(*worker->doc,worker->index,selection,out.state.value("revision").toInteger());
            if (!out.state.value("preview").toString().isEmpty() && !out.state.contains("previewError"))
                out.poster=worker->doc->cover().scaled(thumb,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        } catch (const std::exception &error) { out.error=QString::fromUtf8(error.what()); }
        if (worker->store) out.backup=worker->store->status();
        else if (!worker->storeError.isEmpty()) out.backup.insert("error",worker->storeError);
        out.playing=worker->playing;
        QMetaObject::invokeMethod(this,[this,out]{finish(out);},Qt::QueuedConnection);
    },Qt::QueuedConnection);
}

void WallpaperDialog::finish(const Result &out)
{
    working=false;
    progress->hide();
    cancel->hide();
    const bool wasLive=live;
    live=out.playing;
    if (out.error.isEmpty()) {
        current=out.state;
        file->setText((web ? QString("网页入口    ") : QString())+current.value("file").toString());
        details->load(current,out.poster);
        if (web) {
            if (!live) {
                workerBlocked=out.page.index.report.value("blocked").toInt()>0;
                web->display(out.page);
            }
        } else video->load(current);
    }
    if (live && !wasLive) {
        native->showFrame({},"正在等待原生画面…");
        views->setCurrentWidget(native);
        liveWait.start();
        heartbeat->start();
    }
    if (!live && wasLive) {
        views->setCurrentWidget(web ? static_cast<QWidget *>(web) : video);
        native->showFrame({});
    }
    updateAccess();
    if (!out.backup.isEmpty()) backupState(out.backup);
    if (!out.error.isEmpty()) {
        message(errorText(out.error));
        notice->setToolTip(out.error);
        if (web) web->failed();
        else if (current.isEmpty()) video->showFrame({},errorText(out.error));
    }
    if (!live && !playbackError.isEmpty()) message(std::exchange(playbackError,QString()));
    if (repoll && !live) video->refresh();
}

void WallpaperDialog::videoFrame(int ms,bool source)
{
    if (live || current.isEmpty()) return;
    if (seeking || working) { repoll=true; return; }
    seeking=true;
    repoll=false;
    QMetaObject::invokeMethod(worker,[this,ms,source,ticket=change] {
        QImage image;
        QString error;
        try { image=worker->doc->frame(ms,source); }
        catch (const std::exception &e) { error=QString::fromUtf8(e.what()); }
        QMetaObject::invokeMethod(this,[this,image,error,ms,source,ticket] {
            seeking=false;
            if (live) return;
            if (ticket==change && ms==video->position() && source==video->showingSource()) {
                video->showFrame(image,errorText(error));
                repoll=false;
                if (!error.isEmpty()) message(errorText(error));
            } else repoll=true;
            if (!working && repoll) video->refresh();
        },Qt::QueuedConnection);
    },Qt::QueuedConnection);
}

void WallpaperDialog::nextLiveFrame()
{
    if (working || reading || !live) return;
    reading=true;
    QMetaObject::invokeMethod(worker,[this,ticket=change]{
        QImage frame;
        QString error;
        try { frame=worker->player.frame(0).pixels; }
        catch (const std::exception &e) { error=QString::fromUtf8(e.what()); }
        QMetaObject::invokeMethod(this,[this,frame,error,ticket]{
            reading=false;
            if (change!=ticket || !live) return;
            // Unchanging Web pages stop presenting. Keep their last native
            // frame while the verified window and capture helper remain alive.
            const bool staticPage=web && native->property("hasFrame").toBool();
            if (!error.isEmpty() || (!staticPage && frame.isNull() && liveWait.elapsed()>15000)) {
                playbackError=error.isEmpty() ? "原生窗口长时间没有返回新画面，已停止预览。" : errorText(error);
                stop();
                return;
            }
            if (!frame.isNull()) {
                liveWait.restart();
                native->showFrame(frame);
            }
        },Qt::QueuedConnection);
    },Qt::QueuedConnection);
}

void WallpaperDialog::playTrusted(const QString &player)
{
    if (!mayEdit() || player.isEmpty() || !play->isEnabled()) return;
    auto info=current.value("video").toObject();
    const QSize movie(info.value("width").toInt(),info.value("height").toInt());
    const auto size=web ? QSize(960,540) : movie.scaled(960,540,Qt::KeepAspectRatio).expandedTo(QSize(320,180));
    run("正在启动原生预览…",[player,size](Worker &w) {
        try {
            w.player.startWallpaper(*w.doc,player,size);
            w.playing=true;
        } catch (...) {
            w.player.stop();
            throw;
        }
    });
}

void WallpaperDialog::choosePlayer()
{
    if (!mayEdit()) return;
    const QString player=playerPath();
    if (player.isEmpty()) return;
    if (QMessageBox::question(this,web ? "预览网页壁纸" : "预览视频壁纸",
        web ? "Wallpaper Engine 将执行当前副本中的网页代码。页面可能联网、读取资源或播放声音。\n"
              "静态检查无法验证所有运行时行为。\n\n仅当你信任此工程时继续。本次允许执行吗？" :
        "将在 Wallpaper Engine 中播放当前副本，可能发出声音。仅播放你信任的本地视频。\n\n开始预览？",
        QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes) playTrusted(player);
}

void WallpaperDialog::stop()
{
    if (!live || working) return;
    heartbeat->stop();
    run("正在关闭预览窗口…",[](Worker &w) {
        w.player.stop();
        w.playing=false;
    });
}

void WallpaperDialog::replaceMovie(const QString &path)
{
    if (mayEdit() && !path.isEmpty())
        run("正在读取替换视频…",[path](Worker &w){w.doc->replaceVideo(path);});
}

void WallpaperDialog::changeCover(const QString &path)
{
    if (!mayEdit()) return;
    run("正在更换封面…",[path](Worker &w) {
        if (path.isEmpty()) w.doc->removeCover();
        else w.doc->replaceCover(path);
    });
}

void WallpaperDialog::backupState(const Obj &state)
{
    backupReady=state.value("configured").toBool();
    auto error=state.value("error").toString();
    if (error.isEmpty()) error=state.value("recentError").toString();
    const bool active=state.value("saving").toBool();
    checkpoint->setText(!error.isEmpty() ? "备份异常" : active ? "正在备份…" : "创建恢复点");
    checkpoint->setToolTip(!error.isEmpty() ? error.toHtmlEscaped() :
        "Ctrl+Alt+S    备份已应用的编辑和本地资源。恢复时不会自动播放。");
    checkpoint->setEnabled(backupReady && mayEdit());
    if (!error.isEmpty() && !working && !pending() && !live) message("备份与历史异常    "+error);
}

void WallpaperDialog::createPoint()
{
    if (!mayEdit() || !backupReady) return;
    // No editor rebind or seek here. Keep the current source page and selection.
    working=true;
    updateAccess();
    message("正在写入恢复点…");
    QMetaObject::invokeMethod(worker,[this] {
        QString error;
        try { worker->store->save(); }
        catch (const std::exception &e) { error=QString::fromUtf8(e.what()); }
        const auto state=worker->store->status();
        QMetaObject::invokeMethod(this,[this,state,error] {
            working=false;
            updateAccess();
            backupState(state);
            message(error.isEmpty() ? "恢复点已创建。关闭工程后，按 Ctrl+Shift+O 查看。" : "备份失败    "+error);
        },Qt::QueuedConnection);
    },Qt::QueuedConnection);
}

void WallpaperDialog::saveAs(const QString &path)
{
    if (mayEdit() && !path.isEmpty())
        run("正在写入新工程…",[path](Worker &w){
            w.doc->saveAs(path);
            if (w.store) w.store->noteSaved(QDir(path).filePath("project.json"));
        });
}

void WallpaperDialog::chooseExport()
{
    const auto folder=QFileDialog::getExistingDirectory(this,"选择新工程的上级目录");
    if (folder.isEmpty()) return;
    const auto name=QInputDialog::getText(this,web ? "另存网页工程" : "另存视频工程","新目录名",
                                          QLineEdit::Normal,web ? "web-copy" : "video-copy");
    if (name.isEmpty()) return;
    try {
        if (name.contains('/') || name.contains('\\')) throw pkg::Error("请输入单个目录名。");
        pkg::checkRelativePaths({name});
        saveAs(QDir(folder).filePath(name));
    } catch (const std::exception &e) {
        message(errorText(QString::fromUtf8(e.what())));
    }
}

void WallpaperDialog::reject()
{
    if (working) return;
    if (current.value("dirty").toBool() || pending()) {
        if (QMessageBox::warning(this,web ? "关闭网页工程" : "关闭视频工程","未保存的修改将丢失。要放弃修改并关闭吗？",
            QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard) return;
    }
    heartbeat->stop();
    worker->orderlyClose=true;
    QDialog::reject();
}
} // namespace wpe::gui
