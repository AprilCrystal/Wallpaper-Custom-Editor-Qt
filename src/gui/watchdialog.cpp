// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "scriptdialog.h"
#include "scene/watchpoints.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QSet>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace wpe::gui {
namespace {
class WatchDialog final : public QDialog {
public:
    using QDialog::QDialog;
    bool running=false,closeAfter=false,stopping=false;
    std::function<void()> stop;
    void reject() override
    {
        if (!running) return QDialog::reject();
        closeAfter=true;
        if (!stopping) stop();
    }
};

QString print(const QJsonValue &v,int precision=10)
{
    if (v.isUndefined()) return "—";
    if (v.isNull()) return "null";
    if (v.isDouble()) return QString::number(v.toDouble(),'g',precision);
    if (v.isBool()) return v.toBool() ? "true" : "false";
    if (v.isArray()) {
        QStringList parts;
        for (const auto &value : v.toArray()) parts.append(print(value,precision));
        return parts.join(", ");
    }
    if (!v.isString()) return "…";
    return v.toString().replace("\r","\\r").replace("\n","\\n").replace("\t","\\t");
}

QString observed(const QJsonObject &item)
{
    const auto type=item.value("type").toString();
    if (type=="unavailable") return item.value("reason").toString();
    if (type=="unsupported") return "请指定成员";
    if (type=="undefined") return type;
    return print(item.value("value"))+(item.value("truncated").toBool() ? "…" : "");
}

QLabel *label(const QString &text)
{
    auto *l=new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    return l;
}

QTreeWidget *table(const QString &name)
{
    auto *t=new QTreeWidget;
    t->setObjectName(name);
    t->setRootIsDecorated(false);
    t->setAllColumnsShowFocus(true);
    t->setUniformRowHeights(true);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->header()->setStretchLastSection(false);
    t->setTextElideMode(Qt::ElideRight);
    return t;
}

void cell(QTreeWidgetItem *r,int col,const QString &text)
{
    r->setText(col,text.left(512));
    r->setToolTip(col,text.left(2048).toHtmlEscaped());
}

QString typeLabel(const QString &type)
{
    static const QMap<QString,QString> labels{{"number","数值"},{"boolean","布尔"},{"string","文本"},
        {"unavailable","不可读"},{"unsupported","对象"},{"undefined","未定义"}};
    return labels.value(type,type);
}
} // namespace

int watchScript(QWidget *parent,const QJsonObject &property,const QJsonObject &controls,
                int cursorLine,const WatchHost &host)
{
    const auto definitions=scene::script::callbacks(property.value("script").toString());
    if (definitions.isEmpty()) return -1;
    WatchDialog d(parent);
    d.setObjectName("watchDialog");
    d.setWindowTitle("SceneScript 监视");
    d.setWindowFlag(Qt::WindowMaximizeButtonHint,true);
    d.setProperty("authoring",true);
    if (parent->window()->testAttribute(Qt::WA_DontShowOnScreen) ||
        qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1)
        d.setAttribute(Qt::WA_DontShowOnScreen);
    d.resize(870,554);
    d.setMinimumSize(720,465);
    auto *body=new QVBoxLayout(&d);
    body->setContentsMargins(12,12,12,12);
    body->setSpacing(9);
    const auto title=QString("图层 %1    %2    存档值    %3").arg(property.value("id").toInteger())
                     .arg(property.value("path").toString(),print(property.value("fallback")).left(512));
    auto *path=label(title);
    path->setToolTip(title.toHtmlEscaped());
    path->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    body->addWidget(path);
    auto *line1=new QHBoxLayout;
    auto *event=new QComboBox;
    event->setObjectName("watchEvent");
    event->setMinimumContentsLength(10);
    event->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    int initial=0;
    for (int i=0;i<definitions.size();++i) {
        const auto &cb=definitions.at(i);
        event->addItem(cb.name);
        if (cb.name=="update") initial=i;
    }
    for (int i=0;i<definitions.size();++i)
        if (cursorLine>=definitions[i].line && cursorLine<=definitions[i].endLine) initial=i;
    event->setCurrentIndex(initial);
    auto *mode=new QComboBox;
    mode->setObjectName("watchMode");
    mode->addItem("返回时","return");
    mode->addItem("进入时","entry");
    mode->addItem("指定行前","before");
    auto *point=new QComboBox;
    point->setObjectName("watchLine");
    point->setMinimumContentsLength(7);
    point->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto *count=new QSpinBox;
    count->setObjectName("watchCount");
    count->setRange(1,60);
    count->setValue(8);
    count->setSuffix(" 次");
    auto *interval=new QSpinBox;
    interval->setObjectName("watchInterval");
    interval->setRange(0,1000);
    interval->setSingleStep(20);
    interval->setValue(80);
    interval->setSuffix(" ms");
    interval->setToolTip("相邻记录的最短采样间隔，总间隔最长 12 秒。");
    line1->addWidget(label("事件"));
    line1->addWidget(event,1);
    line1->addWidget(mode);
    line1->addWidget(point);
    line1->addSpacing(8);
    line1->addWidget(label("采样"));
    line1->addWidget(count);
    line1->addWidget(label("间隔"));
    line1->addWidget(interval);
    body->addLayout(line1);
    auto *split=new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    body->addWidget(split,1);
    auto *names=table("watchNames");
    names->setHeaderLabels({"监视变量","存档值","工程默认值","观测值","类型"});
    names->setSelectionMode(QAbstractItemView::NoSelection);
    names->header()->setSectionResizeMode(0,QHeaderView::Stretch);
    names->setColumnWidth(1,135);
    names->setColumnWidth(2,119);
    names->setColumnWidth(3,205);
    names->setColumnWidth(4,96);
    names->setMinimumHeight(153);
    split->addWidget(names);
    QList<QComboBox *> inputs;
    for (int i=0;i<4;++i) {
        auto *row=new QTreeWidgetItem(names);
        auto *field=new QComboBox;
        field->setEditable(true);
        field->setInsertPolicy(QComboBox::NoInsert);
        field->setDuplicatesEnabled(false);
        field->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        field->setMinimumContentsLength(10);
        field->setObjectName("watchName"+QString::number(i));
        field->lineEdit()->setMaxLength(192);
        field->lineEdit()->setPlaceholderText("输入变量或成员路径");
        field->lineEdit()->setClearButtonEnabled(true);
        field->setToolTip("变量或成员路径，例如 value.x、scriptProperties.speed。返回时可选 $return。");
        row->setSizeHint(0,QSize(0,qMax(33,field->sizeHint().height()+3)));
        names->setItemWidget(row,0,field);
        inputs.append(field);
    }
    auto *history=table("watchHistory");
    history->setMinimumHeight(106);
    history->setToolTip("选择记录查看观测值，双击返回脚本的对应行。");
    split->addWidget(history);
    split->setSizes({184,214});
    split->setStretchFactor(1,1);
    auto *state=label("");
    state->setObjectName("watchStatus");
    state->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    state->setTextInteractionFlags(Qt::TextSelectableByMouse);
    body->addWidget(state);
    auto *footer=new QHBoxLayout;
    auto *trust=new QCheckBox("信任此工程并允许运行脚本");
    trust->setObjectName("watchTrust");
    auto *start=new QPushButton("开始采样");
    start->setObjectName("watchStart");
    start->setAutoDefault(false);
    auto *close=new QPushButton("关闭");
    close->setAutoDefault(false);
    close->setObjectName("watchClose");
    footer->addWidget(trust);
    auto *info=label("临时原生预览可能播放声音");
    info->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    info->setToolTip(QDir::toNativeSeparators(host.player).toHtmlEscaped());
    footer->addWidget(info,1);
    footer->addWidget(start);
    footer->addWidget(close);
    body->addLayout(footer);
    int navigate=0;
    bool rebuilding=false;
    QStringList expressions;
    QString lastSummary;
    auto message=[&](const QString &s) {state->setText(s);state->setToolTip(s.toHtmlEscaped());};
    auto baseline=[&]{
        for (int i=0;i<inputs.size();++i) {
            auto *row=names->topLevelItem(i);
            const auto key=inputs[i]->currentText().trimmed();
            const auto v=scene::script::watchBaseline(property,controls,key);
            cell(row,1,key.isEmpty() ? "" : print(v.value("stored")));
            cell(row,2,key.isEmpty() ? "" : print(v.value("projectDefault")));
            if (v.contains("user")) row->setToolTip(2,(v.value("user").toString()+"    "+row->text(2)).toHtmlEscaped());
        }
    };
    auto clearValues=[&] {
        for (int i=0;i<inputs.size();++i) {
            auto *row=names->topLevelItem(i);
            cell(row,3,"");
            cell(row,4,"");
        }
    };
    auto validate=[&] {
        if (rebuilding || d.running) return;
        const bool byLine=mode->currentData()=="before";
        point->setVisible(byLine);
        point->setEnabled(byLine);
        QString problem;
        if (host.player.isEmpty()) problem="请在主窗口的「播放」菜单中选择已启动的原生播放器。";
        else if (byLine && point->currentIndex()<0) problem="此事件没有可选的语句行。";
        else if ((count->value()-1)*interval->value()>12000) problem="请减少次数或缩短间隔，采样间隔合计最多 12 秒。";
        else if (expressions.isEmpty()) problem="请至少输入一个变量名。";
        else {
            QSet<QString> seen;
            for (const auto &key : std::as_const(expressions)) {
                if (seen.contains(key)) problem="请删除重复的变量。";
                if (mode->currentData()!="return" && (key=="$return" || key.startsWith("$return.")))
                    problem="仅在「返回时」可以读取 $return。";
                seen.insert(key);
            }
        }
        if (!problem.isEmpty()) message(problem);
        else if (!history->topLevelItemCount()) message("使用临时工程采样。双击记录可定位脚本，原场景与播放进度保持独立。");
        else if (!lastSummary.isEmpty()) message(lastSummary);
        start->setEnabled(trust->isChecked() && problem.isEmpty());
    };
    auto refresh=[&] {
        if (rebuilding || d.running) return;
        history->clear();
        lastSummary.clear();
        clearValues();
        expressions.clear();
        for (auto *field : std::as_const(inputs)) {
            const auto s=field->currentText().trimmed();
            if (!s.isEmpty()) expressions.append(s);
        }
        QStringList headings{"命中","时间 (秒)","行"};
        headings.append(expressions);
        history->setColumnCount(headings.size());
        history->setHeaderLabels(headings);
        for (int i=0;i<headings.size();++i) {
            history->headerItem()->setToolTip(i,headings[i].toHtmlEscaped());
            history->header()->setSectionResizeMode(i,i<3 ? QHeaderView::Interactive : QHeaderView::Stretch);
        }
        history->setColumnWidth(0,73);
        history->setColumnWidth(1,107);
        history->setColumnWidth(2,60);
        baseline();
        validate();
    };
    auto populate=[&] {
        rebuilding=true;
        const auto &cb=definitions.at(event->currentIndex());
        point->clear();
        int nearest=0;
        for (const int n : cb.statements.keys()) {
            if (n<=cursorLine) nearest=point->count();
            point->addItem(QString("行 %1").arg(n),n);
        }
        point->setCurrentIndex(nearest);
        QStringList choices;
        if (mode->currentData()=="return") choices<<"$return";
        choices<<cb.parameters<<cb.variables<<"engine.runtime"<<"engine.frametime"<<"engine.canvasSize"
               <<"thisLayer.origin"<<"thisLayer.scale";
        const auto params=property.value("scriptproperties").toObject();
        for (auto i=params.begin();i!=params.end();++i) choices<<"scriptProperties."+i.key();
        for (auto i=controls.begin();i!=controls.end() && choices.size()<1024;++i)
            if (i.value().toObject().contains("value")) choices<<"engine.userProperties."+i.key();
        choices.removeDuplicates();
        for (int i=0;i<inputs.size();++i) {
            auto *field=inputs[i];
            field->clear();
            field->addItems(choices);
            QString value;
            if (i==0) value=choices.value(0);
            if (i==1) value=choices.value(1);
            if (i==2) value=params.isEmpty() ? QString("engine.runtime") : "scriptProperties."+params.keys()[0];
            if (i==3 && params.size()>1) value="scriptProperties."+params.keys()[1];
            if (i && (inputs[0]->currentText()==value || (i>1 && inputs[1]->currentText()==value))) value.clear();
            field->setCurrentIndex(-1);
            field->setEditText(value);
            field->lineEdit()->setCursorPosition(0);
        }
        rebuilding=false;
        refresh();
    };
    auto showRow=[&](QTreeWidgetItem *row) {
        if (!row) return;
        clearValues();
        const auto sample=row->data(0,Qt::UserRole).toJsonObject();
        if (sample.value("state")=="exception") {
            message(QString("原生异常    附近行 %1    %2").arg(sample.value("line").toInt())
                    .arg(sample.value("message").toString()));
            return;
        }
        const auto values=sample.value("values").toArray();
        int n=0;
        for (int i=0;i<inputs.size();++i) {
            if (inputs[i]->currentText().trimmed().isEmpty() || n>=values.size()) continue;
            const auto v=values.at(n++).toObject();
            auto *field=names->topLevelItem(i);
            cell(field,3,observed(v));
            cell(field,4,typeLabel(v.value("type").toString()));
        }
    };
    auto receive=[&,safe=QPointer<WatchDialog>(&d)](const QJsonObject &sample) {
        if (!safe || !d.running || d.stopping) return;
        auto *row=new QTreeWidgetItem(history);
        row->setData(0,Qt::UserRole,sample);
        row->setText(0,QString::number(sample.value("sequence").toInteger()));
        row->setText(1,QString::number(sample.value("seconds").toDouble(),'f',4));
        row->setText(2,QString::number(sample.value("line").toInt()));
        int i=3;
        for (const auto &v : sample.value("values").toArray()) {
            const auto obj=v.toObject();
            const auto value=obj.value("value");
            const auto full=observed(obj);
            cell(row,i,full);
            if (value.isArray() || value.isDouble()) row->setText(i,print(value,6));
            ++i;
        }
        if (sample.value("state")=="exception") cell(row,3,sample.value("message").toString());
        history->setCurrentItem(row);
        history->scrollToItem(row);
        if (sample.value("state")!="exception")
            message(QString("原生采样中    %1 / %2").arg(history->topLevelItemCount()).arg(count->value()));
    };
    auto active=[&](bool running) {
        d.running=running;
        for (QWidget *w : QList<QWidget *>{event,mode,count,interval,trust}) w->setEnabled(!running);
        for (auto *input : std::as_const(inputs)) input->setEnabled(!running);
        point->setEnabled(!running && mode->currentData()=="before");
        start->setEnabled(true);
        start->setText(running ? "停止采样" : "开始采样");
    };
    auto complete=[&,safe=QPointer<WatchDialog>(&d)](const QJsonObject &r) {
        if (!safe) return;
        active(false);
        if (d.closeAfter) {d.reject();return;}
        const auto outcome=r.value("state").toString();
        if (d.stopping) message("采样已停止");
        else if (r.contains("error")) message("未能采样    "+r.value("error").toString());
        else if (outcome=="not-reached") message("未观测到此位置。请检查执行条件、事件和脚本加载状态。");
        else if (outcome=="unreadable") message("原生画面未通过校验。请检查相机、遮挡或后处理。");
        else if (outcome=="exception") showRow(history->currentItem());
        else message(QString("已记录 %1 / %2 次    跳过 %3 帧    双击记录定位脚本")
            .arg(history->topLevelItemCount()).arg(count->value()).arg(r.value("rejectedFrames").toInt()));
        lastSummary=state->text();
        d.stopping=false;
    };
    d.stop=[&]{
        d.stopping=true;
        start->setEnabled(false);
        message("正在关闭原生采样窗口…");
        host.cancel();
    };
    QObject::connect(history,&QTreeWidget::currentItemChanged,&d,showRow);
    QObject::connect(history,&QTreeWidget::itemActivated,&d,[&](QTreeWidgetItem *item) {
        if (d.running) return;
        navigate=item->data(0,Qt::UserRole).toJsonObject().value("line").toInt();
        d.accept();
    });
    for (auto *field : std::as_const(inputs)) QObject::connect(field,&QComboBox::editTextChanged,&d,refresh);
    QObject::connect(event,&QComboBox::currentIndexChanged,&d,populate);
    QObject::connect(mode,&QComboBox::currentIndexChanged,&d,[&] {
        rebuilding=true;
        for (auto *field : std::as_const(inputs)) {
            const auto name=field->currentText();
            const auto index=field->findText("$return");
            if (index>=0 && mode->currentData()!="return") {
                field->removeItem(index);
                field->setEditText(name=="$return" || name.startsWith("$return.") ? "" : name);
            } else if (index<0 && mode->currentData()=="return") {
                field->insertItem(0,"$return");
                field->setEditText(field==inputs[0] && name.isEmpty() ? "$return" : name);
            }
        }
        rebuilding=false;
        refresh();
    });
    QObject::connect(count,&QSpinBox::valueChanged,&d,validate);
    QObject::connect(interval,&QSpinBox::valueChanged,&d,validate);
    QObject::connect(point,&QComboBox::currentIndexChanged,&d,refresh);
    QObject::connect(trust,&QCheckBox::toggled,&d,validate);
    QObject::connect(close,&QPushButton::clicked,&d,&WatchDialog::reject);
    QObject::connect(start,&QPushButton::clicked,&d,[&] {
        if (d.running) {d.stop();return;}
        refresh();
        if (!start->isEnabled() || !trust->isChecked()) return;
        QJsonObject options{{"id",property.value("id")},{"path",property.value("path")},{"trusted",true},
            {"event",event->currentText()},{"mode",mode->currentData().toString()},
            {"samples",count->value()},{"intervalMs",interval->value()},
            {"expectedHash",property.value("sha256")},{"expressions",QJsonArray::fromStringList(expressions)}};
        if (point->isEnabled()) options.insert("line",point->currentData().toInt());
        active(true);
        message("正在启动独立原生采样窗口…");
        host.start(options,receive,complete);
    });
    populate();
    d.exec();
    return navigate;
}
} // namespace wpe::gui
