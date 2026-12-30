// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "recoverydialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QHeaderView>
#include <QFileInfo>
#include <QLocale>
#include <utility>
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QTabBar>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace wpe::gui {
namespace {
using Obj=QJsonObject;

QString sourceName(const QString &file)
{
    const QFileInfo info(file);
    const auto name=info.fileName();
    if (name=="project.json" || name=="scene.pkg") return info.dir().dirName();
    return name;
}

QString readable(QString path)
{
    if (path.startsWith(QDir::homePath()+'/',Qt::CaseInsensitive)) path="~"+path.mid(QDir::homePath().size());
    return QDir::toNativeSeparators(path);
}

QString pointState(const Obj &r)
{
    if (r.contains("error")) return "无法读取";
    if (r.value("active").toBool()) return "其他窗口使用中";
    if (r.value("sourceState")=="unavailable") return "来源不可用";
    if (r.value("sourceState")=="changed") return "来源有变动";
    if (r.value("current").toBool()) return "本次编辑";
    if (r.value("automatic").toBool()) return "待恢复";
    return "可恢复";
}

class Manager final : public QDialog {
public:
    Manager(QWidget *parent,RecoveryHost options) : QDialog(parent),host(std::move(options))
    {
        setObjectName("projectRecovery");
        setProperty("authoring",true);
        setWindowTitle("最近项目与恢复");
        setWindowFlag(Qt::WindowContextHelpButtonHint,false);
        setAttribute(Qt::WA_DeleteOnClose);
        if (parent->testAttribute(Qt::WA_DontShowOnScreen)) setAttribute(Qt::WA_DontShowOnScreen);
        setSizeGripEnabled(true);
        auto *body=new QVBoxLayout(this);
        body->setContentsMargins(14,12,14,14);
        body->setSpacing(9);

        auto *top=new QHBoxLayout;
        tabs=new QTabBar;
        tabs->setAccessibleName("项目来源");
        tabs->setObjectName("recoveryTabs");
        tabs->setExpanding(false);
        tabs->addTab("恢复点");
        tabs->addTab("最近项目");
        top->addWidget(tabs);
        top->addStretch();
        kinds=new QComboBox;
        kinds->setObjectName("recoveryType");
        kinds->setAccessibleName("工程类型");
        kinds->addItem("场景工程","scene");
        kinds->addItem("视频工程","video");
        kinds->addItem("网页工程","web");
        kinds->setCurrentIndex(qMax(0,kinds->findData(host.initialType)));
        top->addWidget(kinds);
        reload=button("刷新","recoveryReload");
        top->addWidget(reload);
        body->addLayout(top);

        list=new QTreeWidget;
        list->setObjectName("recoveryList");
        list->setSelectionMode(QAbstractItemView::SingleSelection);
        list->setRootIsDecorated(false);
        list->setItemsExpandable(false);
        list->setUniformRowHeights(true);
        list->setAlternatingRowColors(false);
        list->setTextElideMode(Qt::ElideMiddle);
        list->header()->setStretchLastSection(false);
        list->header()->setSectionsMovable(false);
        list->setMinimumHeight(fontMetrics().height()*6);
        body->addWidget(list,1);
        pathLabel=caption("recoverySource");
        pathLabel->setTextInteractionFlags(Qt::TextSelectableByKeyboard|Qt::TextSelectableByMouse);
        body->addWidget(pathLabel);
        note=caption("recoveryInfo");
        note->setWordWrap(true);
        note->setMinimumHeight(fontMetrics().lineSpacing()*2);
        body->addWidget(note);

        auto *settings=new QHBoxLayout;
        automatic=new QCheckBox("自动保存");
        automatic->setObjectName("automaticSave");
        interval=new QSpinBox;
        interval->setObjectName("recoverySeconds");
        interval->setAccessibleName("自动保存间隔，秒");
        interval->setRange(5,3600);
        interval->setSuffix(" 秒");
        interval->setSingleStep(5);
        cycle=button("应用","applyInterval");
        cycle->setToolTip("保存自动备份设置");
        settings->addWidget(automatic);
        settings->addWidget(interval);
        settings->addWidget(cycle);
        settings->addSpacing(8);
        auto *policy=caption("recoveryHint","本次会话保留最近两份自动备份。手动备份单独保留。");
        policy->setWordWrap(true);
        settings->addWidget(policy,1);
        body->addLayout(settings);

        auto *actions=new QHBoxLayout;
        save=button("创建恢复点","checkpointNow");
        save->setToolTip(host.canSave ? "备份当前场景和已导入资源" : "先打开场景并应用待确认的编辑");
        check=button("检查资源","verifyPoint");
        remove=button("移除…","removePoint");
        use=button("恢复为副本","restorePoint");
        cancel=button("关闭","recoveryClose");
        actions->addWidget(save);
        actions->addWidget(check);
        actions->addWidget(remove);
        actions->addStretch();
        actions->addWidget(use);
        actions->addWidget(cancel);
        body->addLayout(actions);

        resetInterval();
        connect(automatic,&QCheckBox::toggled,this,[this]{updateButtons();});
        connect(interval,&QSpinBox::valueChanged,this,[this]{updateButtons();});
        connect(cycle,&QPushButton::clicked,this,[this]{request("configure");});
        connect(kinds,&QComboBox::currentIndexChanged,this,[this]{
            data={};
            populate();
            request("list");
        });
        connect(tabs,&QTabBar::currentChanged,this,[this]{populate();});
        connect(reload,&QPushButton::clicked,this,[this]{request("list");});
        connect(list,&QTreeWidget::currentItemChanged,this,[this]{detail();});
        connect(list,&QTreeWidget::itemActivated,this,[this]{activate();});
        connect(save,&QPushButton::clicked,this,[this]{request("save");});
        connect(check,&QPushButton::clicked,this,[this]{request("check");});
        connect(remove,&QPushButton::clicked,this,[this]{drop();});
        connect(use,&QPushButton::clicked,this,[this]{activate();});
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        resize(QSize(796,488).boundedTo(screen()->availableGeometry().size()-QSize(32,64)));
        list->setFocus();
        request("list");
    }

protected:
    void reject() override
    {
        if (!writing) QDialog::reject();
    }
    void resizeEvent(QResizeEvent *e) override
    {
        QDialog::resizeEvent(e);
        if (pathLabel) elidePath();
    }
private:
    QLabel *caption(const char *id,const QString &text={})
    {
        auto *label=new QLabel(text);
        label->setObjectName(id);
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        return label;
    }
    QPushButton *button(const QString &text,const char *id)
    {
        auto *b=new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        return b;
    }
    void resetInterval()
    {
        automatic->setChecked(host.interval>0);
        interval->setValue(host.interval>0 ? host.interval : 120);
    }
    QString kind() const { return kinds->currentData().toString(); }
    bool recent() const { return tabs->currentIndex()==1; }
    Obj selected() const
    {
        auto *r=list->currentItem();
        return r ? r->data(0,Qt::UserRole).toJsonObject() : Obj{};
    }
    void updateButtons()
    {
        auto item=selected();
        bool enabled=!busy && !item.isEmpty() && !item.value("active").toBool() && !item.contains("error");
        use->setEnabled(enabled && (!recent() || item.value("available").toBool()));
        check->setEnabled(!recent() && enabled);
        remove->setEnabled(enabled);
        save->setVisible(kind()=="scene" && !recent());
        save->setEnabled(host.canSave && kind()=="scene" && !busy);
        kinds->setEnabled(!busy);
        interval->setEnabled(!busy && automatic->isChecked());
        automatic->setEnabled(!busy);
        cycle->setEnabled(!busy && (automatic->isChecked() ? interval->value() : 0)!=host.interval);
        tabs->setEnabled(!busy);
        reload->setEnabled(!busy);
        cancel->setEnabled(!writing);
    }
    void populate(QString keep={})
    {
        if (keep.isEmpty()) keep=selected().value("key").toString();
        const bool files=recent();
        list->blockSignals(true);
        list->clear();
        const QStringList labels=files ? QStringList{"项目","位置","状态"}
                                      : QStringList{"项目","保存时间","方式","资源大小","状态"};
        list->setColumnCount(labels.size());
        list->setHeaderLabels(labels);
        list->setAccessibleName(files ? "最近打开或另存的项目" : "本地恢复点");
        for (int i=0;i<labels.size();++i) list->header()->setSectionResizeMode(i,QHeaderView::Interactive);
        const auto widths=files ? QStringList{QString(10,QChar(u'项')),"","来源不可用"}
                                : QStringList{"","2026-12-30 12:00:00","手动 ","999.9 MiB","其他窗口使用中"};
        for (int i=0;i<widths.size();++i) {
            if (widths[i].isEmpty()) list->header()->setSectionResizeMode(i,QHeaderView::Stretch);
            else list->setColumnWidth(i,fontMetrics().horizontalAdvance(widths[i])+28);
        }
        QTreeWidgetItem *current=nullptr;
        const auto rows=data.value(files ? "recent" : "points").toArray();
        for (const auto &v : rows) {
            const auto item=v.toObject();
            QStringList cells;
            if (files) {
                const auto path=item.value("path").toString();
                cells={path.isEmpty() ? "无法访问" : sourceName(path),path.isEmpty() ? QString() :
                       readable(QFileInfo(path).absolutePath()),item.value("available").toBool() ? "可打开" : "来源不可用"};
            } else {
                const auto stamp=item.value("utcMs").toInteger();
                cells={item.value("title").toString("损坏的记录"),
                       stamp ? QDateTime::fromMSecsSinceEpoch(stamp).toString("yyyy-MM-dd HH:mm:ss") : "—",
                       !stamp ? "—" : item.value("automatic").toBool() ? "自动" : "手动",
                       !stamp ? "—" : QLocale::c().formattedDataSize(item.value("assetBytes").toInteger(),1),
                       pointState(item)};
            }
            auto *row=new QTreeWidgetItem(list,cells);
            row->setData(0,Qt::UserRole,item);
            for (int i=0;i<cells.size();++i) row->setToolTip(i,cells[i].toHtmlEscaped());
            if (!files) row->setTextAlignment(3,Qt::AlignRight|Qt::AlignVCenter);
            if (item.value("key")==keep) current=row;
        }
        tabs->setTabText(0,QString("恢复点  %1").arg(data.value("points").toArray().size()));
        tabs->setTabText(1,QString("最近项目  %1").arg(data.value("recent").toArray().size()));
        list->setCurrentItem(current ? current : list->topLevelItem(0));
        list->blockSignals(false);
        check->setVisible(!files);
        remove->setText(files ? "移出列表" : "移除…");
        use->setText(files ? "打开项目" : "恢复为副本");
        detail();
    }
    void elidePath()
    {
        pathLabel->setText(pathLabel->fontMetrics().elidedText(path,Qt::ElideMiddle,qMax(100,width()-34)));
        pathLabel->setToolTip(path.toHtmlEscaped());
    }
    void message(const QString &text)
    {
        note->setText(text.left(240));
        note->setToolTip(text.toHtmlEscaped());
    }
    void detail()
    {
        updateButtons();
        const auto item=selected();
        const auto file=item.value(recent() ? "path" : "source").toString();
        path=file.isEmpty() ? QString() : readable(file);
        if (!recent() && !item.isEmpty() && path.isEmpty() && !item.contains("error"))
            path=item.value("sourceState")=="detached" ? "独立副本" : "原路径不可访问";
        if (item.contains("project")) path+="    工程属性    "+readable(item.value("project").toString());
        elidePath();
        if (busy) return;
        if (recent() && data.contains("recentError")) message("最近项目列表读取失败。"+data.value("recentError").toString());
        else if (item.isEmpty()) message(recent() ? "还没有最近项目。" : kind()=="scene" ?
                               "还没有恢复点。编辑场景后可在此创建一份。" :
                               "还没有恢复点。打开"+kinds->currentText()+"后，按 Ctrl+Alt+S 创建。");
        else if (item.contains("error")) message("无法读取这份恢复点。"+item.value("error").toString());
        else if (recent()) message(item.value("available").toBool() ? "移出列表会保留磁盘上的工程。" :
                                  "找不到原工程，请检查文件位置或从恢复点打开副本。");
        else if (item.value("active").toBool()) message("另一个编辑器正在使用这份记录，请先在原窗口处理。");
        else if (item.value("sourceState")=="changed") message("来源文件的大小或时间已变动。恢复会打开独立副本，保留当前磁盘文件。");
        else message(QString("%1 个%2    恢复会打开独立副本。请另存到新位置。")
                     .arg(item.value("objects").toInteger()).arg(kind()=="scene" ? "图层" : "资源"));
    }
    void drop()
    {
        if (!remove->isEnabled()) return;
        if (recent()) { request("forget"); return; }
        QMessageBox box(QMessageBox::Warning,"移除恢复点","",QMessageBox::Yes|QMessageBox::Cancel,this);
        box.setTextFormat(Qt::PlainText);
        box.setText("移除「"+selected().value("title").toString().left(96)+"」的这份恢复点？");
        box.setInformativeText("将一并删除仅由这份恢复点使用的备份资源。原工程不受影响。");
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec()==QMessageBox::Yes) request("remove");
    }
    void activate()
    {
        if (!use->isEnabled()) return;
        if (recent()) { request("resolve"); return; }
        const auto item=selected();
        const auto type=kind();
        auto restore=host.restore;
        accept();
        restore(type,item.value("key").toString(),item.value("title").toString());
    }
    void request(const QString &op)
    {
        if (busy) return;
        busy=true;
        writing=op=="save" || op=="remove" || op=="forget" || op=="configure";
        list->setEnabled(false);
        updateButtons();
        message(op=="check" ? "正在校验恢复点和资源…" : op=="save" ? "正在写入恢复点…" : "正在读取…");
        const auto key=selected().value("key").toString();
        const int seconds=automatic->isChecked() ? interval->value() : 0;
        host.submit(kind(),op,key,seconds,[this,guard=QPointer<Manager>(this),op,key](const Obj &result,const QString &error) {
            if (!guard) return;
            busy=writing=false;
            list->setEnabled(true);
            updateButtons();
            if (!error.isEmpty()) { message("操作失败    "+error); return; }
            if (op=="resolve") {
                const auto type=kind();
                auto openFile=host.open;
                accept();
                openFile(type,result.value("path").toString(),result.value("project").toString());
                return;
            }
            if (op=="check") {
                const auto gaps=result.value("missingAssets").toArray();
                QStringList paths;
                int unchecked=0;
                for (const auto &value : gaps) {
                    const auto item=value.toObject();
                    const bool unknown=item.value("resolution")=="library-unchecked";
                    if (unknown) ++unchecked;
                    if (paths.size()<20)
                        paths.append((unknown ? "未核对资产库    " : "未定位    ")+item.value("path").toString());
                }
                auto summary=QString("备份校验通过    %1 个资源").arg(result.value("resources").toInt());
                if (unchecked) summary+=QString("    %1 项待核对引擎资产库").arg(unchecked);
                if (gaps.size()>unchecked) summary+=QString("    %1 项未定位").arg(gaps.size()-unchecked);
                if (kind()=="scene") summary+=QString("    %1 项解析错误").arg(result.value("parseErrors").toInt());
                else if (kind()=="web") {
                    auto refs=result.value("references").toObject();
                    summary+=QString("    %1 项未定位    %2 个文件跳过语法检查")
                             .arg(refs.value("counts").toObject().value("missing").toInt())
                             .arg(refs.value("skipped").toInt());
                } else {
                    auto movie=result.value("document").toObject().value("video").toObject();
                    summary+=QString("    %1 × %2    %3 秒").arg(movie.value("width").toInt())
                             .arg(movie.value("height").toInt()).arg(movie.value("durationMs").toDouble()/1000,0,'f',2);
                }
                message(summary);
                if (!paths.isEmpty()) note->setToolTip((summary+"\n"+paths.join('\n')).toHtmlEscaped());
                return;
            }
            data=result;
            if (op=="configure" || op=="list") {
                host.interval=data.value("intervalSeconds").toInt();
                resetInterval();
            }
            populate(data.value("selected").toString(key));
            if (op=="save") message("恢复点已创建。当前场景的未保存标记和撤销历史保持不变。");
            if (op=="configure") message(host.interval ? QString("已设置为每 %1 秒自动保存。").arg(host.interval) :
                                                        "自动保存已关闭。仍可手动创建恢复点。");
        });
    }

    RecoveryHost host;
    Obj data;
    QString path;
    bool busy=false,writing=false;
    QTabBar *tabs;
    QComboBox *kinds;
    QTreeWidget *list;
    QLabel *pathLabel=nullptr,*note;
    QCheckBox *automatic;
    QSpinBox *interval;
    QPushButton *cycle,*check,*save,*remove,*reload,*use,*cancel;
};
} // namespace

void showRecoveryDialog(QWidget *parent,RecoveryHost host)
{
    auto *dialog=new Manager(parent,std::move(host));
    dialog->open();
}
} // namespace wpe::gui
