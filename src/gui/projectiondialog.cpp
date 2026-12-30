// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "projectiondialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace wpe::gui {
namespace {
class ProjectionImage final : public QWidget {
public:
    explicit ProjectionImage(const QImage &image) : pixels(image) { setMinimumSize(200,100); }
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(),palette().base());
        QSize fitted=pixels.size().scaled(size(),Qt::KeepAspectRatio);
        QRect target(QPoint(),fitted);
        target.moveCenter(rect().center());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(target,pixels);
    }
private:
    QImage pixels;
};
} // namespace

std::optional<QJsonObject> showProjection(QWidget *parent,const Preview &preview)
{
    QDialog dialog(parent);
    dialog.setObjectName("projectionDialog");
    dialog.setWindowTitle("工程投影与相机");
    dialog.resize(QSize(1000,655).boundedTo(parent->screen()->availableGeometry().size()-QSize(36,72)));
    auto *body=new QVBoxLayout(&dialog);
    auto *split=new QSplitter;
    body->addWidget(split,1);
    const auto report=preview.meta.value("projection").toObject();
    const auto resolved=report.value("resolvedOrigins").toArray();
    const auto pending=report.value("runtimeOrigins").toArray();
    const auto warnings=report.value("unresolvedBindings").toArray();
    QHash<qint64,QStringList> missing;
    for (const auto &value : warnings) {
        const auto entry=value.toObject();
        if (entry.contains("user")) missing[entry.value("id").toInteger()].append(entry.value("user").toString());
    }
    auto *left=new QWidget;
    auto *column=new QVBoxLayout(left);
    column->setContentsMargins(0,0,6,0);
    column->addWidget(new QLabel(QString("工程默认值    %1 项绑定    %2 个比例定位    %3 个运行时定位")
        .arg(report.value("bindings").toInt()).arg(resolved.size()).arg(pending.size())));
    auto *stack=new QSplitter(Qt::Vertical);
    stack->addWidget(new ProjectionImage(preview.pixels));
    auto *table=new QTreeWidget;
    table->setObjectName("projectionLayers");
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->setHeaderLabels({"图层","保存位置","投影位置","定位方式"});
    table->header()->setStretchLastSection(false);
    table->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    for (int k=1;k<=3;++k) table->header()->setSectionResizeMode(k,QHeaderView::ResizeToContents);
    auto coords=[](double x,double y){return QString("%1, %2").arg(x,0,'f',1).arg(y,0,'f',1);};
    for (const auto &v : report.value("layers").toArray()) {
        const auto row=v.toObject();
        const auto id=row.value("id");
        const auto label=QString("%1    %2").arg(id.toInteger()).arg(row.value("name").toString());
        const auto position=coords(row.value("x").toDouble(),row.value("y").toDouble());
        auto *item=new QTreeWidgetItem(table,{label,coords(row.value("savedX").toDouble(),row.value("savedY").toDouble()),
            row.value("visible").toBool() ? position : QString("隐藏"),
            missing.contains(id.toInteger()) ? "绑定未找到" : resolved.contains(id) ? "比例" : pending.contains(id) ? "需原生" : "基础"});
        item->setToolTip(0,label.toHtmlEscaped());
        item->setToolTip(2,position);
        item->setToolTip(3,missing.value(id.toInteger()).join("、").toHtmlEscaped());
    }
    stack->addWidget(table);
    stack->setSizes({355,200});
    stack->setChildrenCollapsible(false);
    column->addWidget(stack,1);
    split->addWidget(left);
    auto *right=new QWidget;
    auto *form=new QFormLayout(right);
    form->setContentsMargins(10,0,0,0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setVerticalSpacing(10);
    auto *list=new QComboBox;
    list->setObjectName("cameraList");
    list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    list->setMinimumContentsLength(12);
    int selected=0;
    const auto cameras=report.value("cameras").toArray();
    for (const auto &v : cameras) {
        const auto c=v.toObject();
        const auto id=c.value("id").toInteger();
        const bool active=report.value("activeCamera").toInteger(-1)==id;
        if (active) selected=list->count();
        list->addItem(QString("%1相机  %2").arg(active ? "当前" : "").arg(id));
    }
    list->addItem("新建相机");
    form->addRow(list);
    auto *visible=new QCheckBox("启用相机");
    form->addRow(visible);
    auto spin=[&](const QString &label,const QString &key,double lo,double hi,double step,const QString &unit) {
        auto *box=new QDoubleSpinBox;
        box->setObjectName(key);
        box->setDecimals(4);
        box->setRange(lo,hi);
        box->setSingleStep(step);
        box->setSuffix(unit);
        box->setKeyboardTracking(false);
        form->addRow(label,box);
        return box;
    };
    auto *x=spin("偏移 X","cameraX",-1e7,1e7,1," px");
    auto *y=spin("偏移 Y","cameraY",-1e7,1e7,1," px");
    auto *zoom=spin("缩放","cameraZoom",.01,100,.05," ×");
    auto *fov=spin("视场角","cameraFov",1,179,1,"°");
    auto *track=new QLabel;
    track->setWordWrap(true);
    track->setTextFormat(Qt::PlainText);
    form->addRow(track);
    auto *description=new QLabel;
    description->setWordWrap(true);
    description->setObjectName("muted");
    form->addRow(description);
    split->addWidget(right);
    split->setSizes({665,295});
    split->setStretchFactor(0,1);
    split->setChildrenCollapsible(false);
    auto *buttons=new QDialogButtonBox;
    auto *close=buttons->addButton("关闭",QDialogButtonBox::RejectRole);
    auto *apply=buttons->addButton("应用设置",QDialogButtonBox::AcceptRole);
    apply->setObjectName("applyCamera");
    close->setDefault(true);
    auto *bottom=new QHBoxLayout;
    auto *hint=new QLabel("静态投影只读，坐标从画布左上角起算。脚本与路径动画请按 F5 查看。");
    hint->setWordWrap(true);
    bottom->addWidget(hint,1);
    bottom->addWidget(buttons);
    body->addLayout(bottom);
    auto refresh=[&] {
        const auto index=list->currentIndex();
        const bool create=index==cameras.size();
        const auto c=cameras.at(index).toObject();
        const bool editable=create || (!c.value("locked").toBool() && c.value("type")=="default");
        visible->setChecked(c.value("visible").toBool(true));
        x->setValue(c.value("x").toDouble());
        y->setValue(c.value("y").toDouble());
        zoom->setValue(c.value("zoom").toDouble(1));
        fov->setValue(c.value("fov").toDouble(50));
        x->setEnabled(editable && !c.value("originControlled").toBool());
        y->setEnabled(x->isEnabled());
        zoom->setEnabled(editable && !c.value("zoomControlled").toBool());
        fov->setEnabled(editable && !c.value("fovControlled").toBool());
        visible->setEnabled(editable && !c.value("visibleControlled").toBool());
        const auto path=c.value("pathState").toString();
        track->setText(create || path=="none" ? "未设置运动路径" :
            path=="empty" ? "路径文件已找到，轨道为空" :
            path=="native" ? QString("原生运动路径    %1 条").arg(c.value("paths").toInt()) :
            path=="library-unchecked" ? "请指定资产目录以检查路径" : "无法读取路径或格式未知");
        track->setToolTip(c.value("path").toString().toHtmlEscaped());
        QStringList limits;
        if (!x->isEnabled()) limits.append("偏移");
        if (!zoom->isEnabled()) limits.append("缩放");
        if (!visible->isEnabled()) limits.append("启用状态");
        if (!fov->isEnabled()) limits.append("视场角");
        for (auto *field : {x,y,zoom,fov})
            field->setButtonSymbols(field->isEnabled() ? QAbstractSpinBox::UpDownArrows : QAbstractSpinBox::NoButtons);
        description->setText(!editable ? "相机已锁定或类型不支持编辑。" :
            !x->isEnabled() || !zoom->isEnabled() || !visible->isEnabled() || !fov->isEnabled()
            ? limits.join("、")+"由属性或脚本控制，仅供查看。"
            : "偏移向右、向上为正。二维投影使用缩放，视场角保留给原生播放器。");
        apply->setEnabled(editable);
        apply->setText(create ? "添加相机" : "应用设置");
    };
    QObject::connect(list,&QComboBox::currentIndexChanged,&dialog,refresh);
    list->setCurrentIndex(selected);
    refresh();
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted) return {};
    const auto c=cameras.at(list->currentIndex()).toObject();
    QJsonObject args;
    if (visible->isEnabled() && visible->isChecked()!=c.value("visible").toBool(true)) args.insert("visible",visible->isChecked());
    auto changed=[&](QDoubleSpinBox *b,const QString &key,double initial) {
        return b->isEnabled() && std::abs(b->value()-c.value(key).toDouble(initial))>=.00005;
    };
    if (changed(x,"x",0) || changed(y,"y",0)) {
        args.insert("x",x->value());
        args.insert("y",y->value());
    }
    if (changed(zoom,"zoom",1)) args.insert("zoom",zoom->value());
    if (changed(fov,"fov",50)) args.insert("fov",fov->value());
    if (!c.isEmpty()) {
        if (args.isEmpty()) return {};
        args.insert("id",c.value("id"));
    }
    return args;
}
} // namespace wpe::gui
