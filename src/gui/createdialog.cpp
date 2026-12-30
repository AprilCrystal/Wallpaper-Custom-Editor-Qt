// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "createdialog.h"
#include "routeview.h"
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <cmath>

namespace wpe::gui {
namespace {
QDialogButtonBox *actions(QDialog &dialog, const QString &caption)
{
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *ok = box->button(QDialogButtonBox::Ok);
    ok->setText(caption);
    ok->setObjectName("createConfirm");
    ok->setDefault(true);
    box->button(QDialogButtonBox::Cancel)->setText("取消");
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return box;
}

QGridLayout *grid(QDialog &dialog)
{
    if ((dialog.parentWidget() && dialog.parentWidget()->testAttribute(Qt::WA_DontShowOnScreen)) ||
        qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1) dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.setProperty("authoring", true);
    auto *layout = new QGridLayout(&dialog);
    layout->setContentsMargins(18, 16, 18, 14);
    layout->setHorizontalSpacing(12);
    layout->setVerticalSpacing(12);
    layout->setColumnStretch(1, 1);
    return layout;
}

QLabel *caption(const QString &text, QWidget *buddy)
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setBuddy(buddy);
    return label;
}
} // namespace

std::optional<NewScene> showNewScene(QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle("新建场景");
    dialog.setObjectName("newSceneDialog");
    auto *form = grid(dialog);
    auto *name = new QLineEdit("未命名场景");
    name->setObjectName("sceneTitle");
    name->setMaxLength(128);
    form->addWidget(caption("项目名称(&N)", name), 0, 0);
    form->addWidget(name, 0, 1, 1, 3);
    auto *preset = new QComboBox;
    preset->setObjectName("scenePreset");
    preset->addItem("自定义");
    for (QSize size : {QSize(1920, 1080), QSize(2560, 1440), QSize(3840, 2160),
                       QSize(3440, 1440), QSize(1080, 1920), QSize(1080, 1080)}) {
        const auto ratio = size.width() == size.height() ? "1∶1" : size.height() > size.width() ? "9∶16"
                         : size.width() == 3440 ? "超宽" : "16∶9";
        preset->addItem(QString("%1 × %2     %3").arg(size.width()).arg(size.height()).arg(ratio), size);
    }
    form->addWidget(caption("画布预设(&P)", preset), 1, 0);
    form->addWidget(preset, 1, 1, 1, 3);
    auto dimension = [&](const QString &key, int column, const QString &title) {
        auto *spin = new QSpinBox;
        spin->setObjectName(key);
        spin->setRange(16, 8192);
        spin->setSuffix(" px");
        form->addWidget(caption(title, spin), 2, column);
        form->addWidget(spin, 2, column + 1);
        QObject::connect(spin, &QSpinBox::valueChanged, &dialog, [preset] { preset->setCurrentIndex(0); });
        return spin;
    };
    auto *width = dimension("sceneWidth", 0, "宽度(&W)");
    auto *height = dimension("sceneHeight", 2, "高度(&H)");
    QObject::connect(preset, &QComboBox::currentIndexChanged, &dialog, [=](int index) {
        if (!index) return;
        QSignalBlocker a(width), b(height);
        width->setValue(preset->currentData().toSize().width());
        height->setValue(preset->currentData().toSize().height());
    });
    preset->setCurrentIndex(1);
    auto *hex = new QLineEdit("#20252b");
    hex->setObjectName("sceneBackground");
    hex->setMaxLength(7);
    hex->setPlaceholderText("#RRGGBB");
    auto *picker = new QPushButton("选色…");
    picker->setAutoDefault(false);
    form->addWidget(caption("背景色(&B)", hex), 3, 0);
    form->addWidget(hex, 3, 1);
    form->addWidget(picker, 3, 2, 1, 2);
    QObject::connect(picker, &QPushButton::clicked, &dialog, [&] {
        const auto color = QColorDialog::getColor(QColor(hex->text()), &dialog, "选择场景背景色");
        if (color.isValid()) hex->setText(color.name());
    });
    auto *buttons = actions(dialog, "创建");
    form->addWidget(buttons, 4, 0, 1, 4);
    auto validate = [=] {
        const auto text = hex->text();
        const QColor color(text);
        const bool valid = text.startsWith('#') && text.size() == 7 && color.isValid();
        QPixmap swatch(22, 16);
        swatch.fill(valid ? color : QColor(Qt::transparent));
        picker->setIcon(QIcon(swatch));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().trimmed().isEmpty() && valid);
    };
    QObject::connect(name, &QLineEdit::textChanged, &dialog, validate);
    QObject::connect(hex, &QLineEdit::textChanged, &dialog, validate);
    validate();
    form->setColumnStretch(3, 1);
    dialog.resize(460, dialog.sizeHint().height());
    name->selectAll();
    name->setFocus();
    if (dialog.exec() != QDialog::Accepted) return {};
    return NewScene{name->text().trimmed(), width->value(), height->value(), hex->text()};
}

std::optional<EffectChoice> showEffectDialog(QWidget *parent, const QString &layer, const QJsonArray &effects)
{
    QDialog dialog(parent);
    dialog.setObjectName("effectDialog");
    dialog.setWindowTitle("添加效果 — " + layer);
    auto *layout = grid(dialog);
    auto *search = new QLineEdit;
    search->setObjectName("effectSearch");
    search->setPlaceholderText("查找效果");
    search->setAccessibleName("查找效果");
    search->setClearButtonEnabled(true);
    layout->addWidget(search, 0, 0);
    auto *list = new QListWidget;
    list->setObjectName("effectList");
    list->setAccessibleName("原生效果");
    list->setMinimumWidth(169);
    list->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(list, 1, 0);
    for (const auto &entry : effects) {
        const auto effect = entry.toObject();
        const auto name = effect.value("name").toString();
        const auto count=effect.value("passCount").toInt(1);
        auto *item = new QListWidgetItem(effect.value("title").toString(name)+
            (count>1 ? QString("    ×%1").arg(count) : QString()), list);
        item->setData(Qt::UserRole, name);
        item->setToolTip(name);
    }
    auto *title = new QLabel;
    title->setTextFormat(Qt::PlainText);
    title->setObjectName("project");
    layout->addWidget(title, 0, 1);
    auto *area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setMinimumWidth(320);
    layout->addWidget(area, 1, 1);
    auto *note = new QLabel("使用 Wallpaper Engine 原生效果。添加后按 F5 预览。");
    note->setWordWrap(true);
    note->setObjectName("muted");
    layout->addWidget(note, 2, 0, 1, 2);
    auto *buttons = actions(dialog, "添加");
    layout->addWidget(buttons, 3, 0, 1, 2);
    auto *ok = buttons->button(QDialogButtonBox::Ok);
    EffectChoice choice;
    QObject::connect(list, &QListWidget::currentRowChanged, &dialog, [&](int row) {
        auto *body = new QWidget;
        auto *fields = new QFormLayout(body);
        fields->setContentsMargins(0, 4, 8, 4);
        fields->setSpacing(10);
        fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
        area->setWidget(body);
        ok->setEnabled(row >= 0);
        choice = {};
        note->setText("使用 Wallpaper Engine 原生效果。添加后按 F5 预览。");
        if (row < 0) {
            title->setText("没有匹配的效果");
            return;
        }
        const auto effect = effects.at(row).toObject();
        choice.name = effect.value("name").toString();
        title->setText(list->item(row)->text() + "    /    " + choice.name);
        for (const auto &entry : effect.value("parameters").toArray()) {
            const auto p = entry.toObject();
            const auto key = p.value("name").toString();
            const auto value = p.value("value");
            QWidget *field;
            if (value.isDouble()) {
                auto *number = new QDoubleSpinBox;
                number->setDecimals(5);
                number->setRange(p.value("min").toDouble(-100000), p.value("max").toDouble(100000));
                number->setValue(value.toDouble());
                number->setSingleStep(0.05);
                QObject::connect(number, &QDoubleSpinBox::valueChanged, &dialog,
                                 [&, key](double n) { choice.parameters.insert(key, n); });
                field = number;
            } else {
                auto *text = new QLineEdit(value.toString());
                text->setPlaceholderText(value.toString());
                const auto count = value.toString().simplified().split(' ').size();
                const auto minimum = p.value("min").toDouble(-1e30);
                const auto maximum = p.value("max").toDouble(1e30);
                const auto hint = QString("输入 %1 个数，以空格分隔。").arg(count)
                    + (p.contains("min") ? QString("最小值 %1。").arg(minimum) : QString())
                    + (p.contains("max") ? QString("最大值 %1。").arg(maximum) : QString());
                text->setToolTip(hint);
                QObject::connect(text, &QLineEdit::textChanged, &dialog,
                                 [&, key, count, minimum, maximum, text, body, ok, note](const QString &v) {
                    const auto vector = v.simplified();
                    const auto parts = vector.split(' ');
                    bool valid = parts.size() == count;
                    for (const auto &part : parts) {
                        bool numeric;
                        const double number = part.toDouble(&numeric);
                        valid &= numeric && std::isfinite(number) && number >= minimum && number <= maximum;
                    }
                    choice.parameters.insert(key, vector);
                    text->setProperty("invalid", !valid);
                    ok->setEnabled(true);
                    for (auto *input : body->findChildren<QLineEdit *>()) {
                        if (input->property("invalid").toBool()) {
                            ok->setEnabled(false);
                            note->setText(input->toolTip());
                            return;
                        }
                    }
                    note->setText("使用 Wallpaper Engine 原生效果。添加后按 F5 预览。");
                });
                field = text;
            }
            field->setObjectName("effect_" + key);
            field->setMinimumWidth(135);
            fields->addRow(caption(p.value("label").toString(key), field), field);
        }
        const auto routes=effect.value("routes").toArray();
        if (!routes.isEmpty()) {
            note->setText("按原生模板添加。在效果面板选择通道，再调整参数或绘制遮罩。");
            for (qsizetype i=0;i<routes.size();++i) {
                const auto row=routes.at(i).toObject();
                auto *column=new QVBoxLayout;
                column->setSpacing(2);
                const auto material=row["material"].toString();
                auto *stage=caption(passTitle(row),nullptr);
                stage->setObjectName("effectPass_"+QString::number(i));
                stage->setToolTip(material.toHtmlEscaped());
                stage->setWordWrap(true);
                column->addWidget(stage);
                auto *path=caption(passLinks(row,effect.value("fbos").toArray()),nullptr);
                path->setObjectName("muted");
                path->setWordWrap(true);
                path->setToolTip(row["target"].toString().toHtmlEscaped());
                column->addWidget(path);
                fields->addRow(QString("%1   ").arg(i+1,2,10,QChar('0')),column);
            }
        }
        if (!fields->rowCount()) fields->addRow(new QLabel("使用模板默认值"));
    });
    QObject::connect(search, &QLineEdit::textChanged, &dialog, [=](const QString &query) {
        int first = -1;
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            bool match = (item->text() + " " + item->toolTip()).contains(query.trimmed(), Qt::CaseInsensitive);
            item->setHidden(!match);
            if (match && first < 0) first = i;
        }
        list->setCurrentRow(first);
    });
    list->setCurrentRow(0);
    search->setFocus();
    dialog.resize(614, 424);
    if (dialog.exec() != QDialog::Accepted || choice.name.isEmpty()) return {};
    return choice;
}
} // namespace wpe::gui
