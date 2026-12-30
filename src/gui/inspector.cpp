// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "inspector.h"
#include "preview/layout.h"
#include "scene/blend.h"
#include <QComboBox>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace wpe::gui {
namespace {
class BlendBox final : public QComboBox {
    void wheelEvent(QWheelEvent *event) override
    {
        if (hasFocus()) QComboBox::wheelEvent(event);
        else event->ignore();
    }
};

class LayerName final : public QLabel {
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(palette().windowText().color());
        painter.drawText(contentsRect(), alignment(),
                         fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
    }
};
} // namespace

class PropertyBox final : public QDoubleSpinBox {
public:
    void refresh(double v, bool changing)
    {
        if (!changing && hasFocus() && v == source) return; // Keep an unfinished edit.
        const QSignalBlocker block(this);
        source = v;
        setValue(v);
        lineEdit()->deselect();
        shown = value(); // Qt may round or clamp a high-precision document value.
    }

    bool takeChange()
    {
        if (shown == value()) return false;
        source = shown = value(); // Return and the following focus-out can both finish an edit.
        return true;
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        if (hasFocus()) QDoubleSpinBox::wheelEvent(event);
        else event->ignore();
    }

private:
    double source = 0, shown = 0;
};

Inspector::Inspector(QWidget *parent) : QWidget(parent)
{
    setObjectName("layerInspector");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_scroll = new QScrollArea;
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidgetResizable(true);
    outer->addWidget(m_scroll);
    auto *body = new QWidget;
    auto *column = new QVBoxLayout(body);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(7);

    auto *header = new QHBoxLayout;
    m_name = new LayerName;
    m_name->setObjectName("layerName");
    m_name->setTextFormat(Qt::PlainText);
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto bold = font();
    bold.setBold(true);
    m_name->setFont(bold);
    m_number = new QLabel;
    m_number->setObjectName("layerId");
    header->addWidget(m_name, 1);
    header->addWidget(m_number);
    column->addLayout(header);
    m_anchor = new QLabel;
    m_anchor->setObjectName("layerAnchor");
    m_anchor->setWordWrap(true);
    m_anchor->setToolTip(tr("画布左上角为原点，X 向右，Y 向下"));
    column->addWidget(m_anchor);

    auto *actions = new QHBoxLayout;
    m_visible = new QCheckBox(tr("可见"));
    m_visible->setObjectName("layerVisible");
    connect(m_visible, &QCheckBox::clicked, this, [this](bool on) { submit("visible", on); });
    m_assets = new QPushButton(tr("图层资产…"));
    m_assets->setObjectName("layerAssets");
    connect(m_assets, &QPushButton::clicked, this, [this] {
        if (!m_updating && m_id >= 0 && assets) assets();
    });
    actions->addWidget(m_visible);
    actions->addStretch();
    actions->addWidget(m_assets);
    column->addLayout(actions);

    auto hint = [column](const QString &text) {
        auto *label = new QLabel(text);
        label->setObjectName("muted");
        label->setWordWrap(true);
        column->addWidget(label);
        return label;
    };
    hint(tr("本地坐标 · X 向右，Y 向上"));
    auto *grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    grid->setSpacing(5);
    column->addLayout(grid);
    auto number = [this, grid](int row, const QString &label, const QString &name, const QString &key,
                               int decimals, double step, const QString &unit, double divisor = 1.) {
        auto *box = new PropertyBox;
        box->setObjectName(name);
        box->setAccessibleName(label);
        box->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        box->setFocusPolicy(Qt::StrongFocus);
        box->setKeyboardTracking(false);
        box->setDecimals(decimals);
        box->setRange(-1e7, 1e7);
        box->setSingleStep(step);
        box->setSuffix(unit);
        box->setAlignment(Qt::AlignRight);
        auto *title = new QLabel(label);
        title->setBuddy(box);
        grid->addWidget(title, row, 0);
        grid->addWidget(box, row, 1);
        connect(box, &QDoubleSpinBox::editingFinished, this, [this, box, key, divisor] {
            if (!m_updating && box->takeChange()) submit(key, box->value() / divisor);
        });
        return box;
    };
    m_x = number(0, tr("位置 X"), "layerX", "x", 3, 1, " px");
    m_y = number(1, tr("位置 Y"), "layerY", "y", 3, 1, " px");
    m_scaleX = number(2, tr("缩放 X"), "layerScaleX", "scaleX", 4, .05, " ×");
    m_scaleY = number(3, tr("缩放 Y"), "layerScaleY", "scaleY", 4, .05, " ×");
    m_rotation = number(4, tr("旋转"), "layerRotation", "rotation", 3, 1, "°");
    m_opacity = number(5, tr("不透明度"), "layerOpacity", "opacity", 2, 1, " %", 100.);
    m_opacity->setRange(0, 100);

    m_blendLabel=new QLabel(tr("混合模式"));
    m_blend=new BlendBox;
    m_blend->setObjectName("layerBlend");
    m_blend->setAccessibleName(m_blendLabel->text());
    m_blend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    m_blend->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_blend->setMaxVisibleItems(14);
    m_blend->setFocusPolicy(Qt::StrongFocus);
    for (const auto &v : scene::blend::catalog()) {
        const auto item=v.toObject();
        const auto mode=item.value("mode").toInt();
        m_blend->addItem(item.value("name").toString(),mode);
        m_blend->setItemData(m_blend->count()-1,QString("colorBlendMode = %1").arg(mode),Qt::ToolTipRole);
    }
    m_blendLabel->setBuddy(m_blend);
    grid->addWidget(m_blendLabel,6,0);
    grid->addWidget(m_blend,6,1);
    connect(m_blend,&QComboBox::activated,this,[this](int index){
        if (index>=0) submit("blendMode",m_blend->itemData(index).toInt());
    });

    m_blendNote=hint(tr("此模式忽略不透明度。取消勾选“可见”可隐藏图层。"));
    m_blendNote->setObjectName("blendNotice");
    m_style=new QPushButton(tr("图层样式…"));
    m_style->setObjectName("editLayerStyle");
    m_style->setToolTip(tr("调整图层样式    Ctrl+Alt+T"));
    connect(m_style,&QPushButton::clicked,this,[this]{ if (openStyle) openStyle(); });
    m_style->hide();
    column->addWidget(m_style);
    m_caption = new QWidget;
    auto *caption = new QVBoxLayout(m_caption);
    caption->setContentsMargins(0, 0, 0, 0);
    caption->setSpacing(4);
    m_text = new QPlainTextEdit;
    m_text->setObjectName("layerText");
    m_text->setAccessibleName(tr("图层文本"));
    m_text->setTabChangesFocus(true);
    m_text->setMinimumHeight(78);
    m_text->setMaximumHeight(136);
    auto *captionActions = new QHBoxLayout;
    m_apply = new QPushButton(tr("应用"));
    m_apply->setObjectName("applyText");
    m_apply->setToolTip(tr("应用文本 (Ctrl+Enter)"));
    m_apply->setEnabled(false);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_updating) {
            m_apply->setEnabled(hasDraft());
            if (draftChanged) draftChanged();
        }
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        const auto text = m_text->toPlainText();
        m_apply->setEnabled(false);
        if (text != m_cleanText) submit("text", text);
    });
    for (auto key : {Qt::Key_Return, Qt::Key_Enter}) {
        auto *shortcut = new QShortcut(QKeySequence(Qt::CTRL | key), m_text);
        shortcut->setContext(Qt::WidgetShortcut);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, m_apply, &QPushButton::click);
    }
    captionActions->addWidget(new QLabel(tr("文本")));
    captionActions->addStretch();
    captionActions->addWidget(m_apply);
    caption->addLayout(captionActions);
    caption->addWidget(m_text);
    column->addWidget(m_caption);
    m_caption->hide();
    m_binding = hint(tr("编辑默认值时保留原有属性绑定。"));
    m_binding->hide();
    column->addStretch();
    m_scroll->setWidget(body);
}

void Inspector::styleEnabled(bool enabled)
{
    m_style->setEnabled(enabled);
}

bool Inspector::hasDraft() const
{
    return m_id >= 0 && draft() != m_cleanText;
}

QString Inspector::draft() const { return m_text->toPlainText(); }

void Inspector::reset()
{
    m_id = -1;
}

void Inspector::submit(const QString &key, const QJsonValue &value)
{
    if (!m_updating && m_id >= 0 && edited) edited(m_id, {{key, value}});
}

void Inspector::display(const Layer &layer, bool live)
{
    const QScopedValueRollback<bool> guard(m_updating, true);
    const bool changing = m_id != layer.id;
    if (changing) {
        if (auto *focus = focusWidget(); focus && isAncestorOf(focus)) focus->clearFocus();
        m_visible->setDown(false);
        m_apply->setDown(false);
        m_assets->setDown(false);
        m_scroll->verticalScrollBar()->setValue(0);
        m_id = layer.id;
    }
    const auto &p = layer.pose;
    m_x->refresh(p.origin.x(), changing);
    m_y->refresh(p.origin.y(), changing);
    m_scaleX->refresh(p.sx, changing);
    m_scaleY->refresh(p.sy, changing);
    m_rotation->refresh(p.rotation, changing);
    m_opacity->refresh(p.opacity * 100, changing);
    m_visible->setChecked(p.visible);
    const auto anchor = layer.anchor();
    m_anchor->setText(tr("画布锚点  %1, %2").arg(anchor.x(), 0, 'f', 1).arg(anchor.y(), 0, 'f', 1));
    if (live && !changing) return;

    const auto &obj = layer.object;
    const bool blends=scene::blend::surface(obj);
    m_blendLabel->setVisible(blends);
    m_blend->setVisible(blends);
    m_blendNote->setVisible(blends && layer.ignoresOpacity());
    if (blends) {
        const auto mode=scene::blend::mode(obj);
        const bool known=scene::blend::supported(mode);
        m_blend->setPlaceholderText(mode<0 ? tr("保留原值") : tr("未知模式 %1").arg(mode));
        m_blend->setCurrentIndex(m_blend->findData(mode));
        m_blend->setEnabled(known && !layer.locked);
        m_blend->setToolTip(known ? tr("图层与下方内容的混合方式。静态画布为近似结果，按 F5 查看原生效果。")
                                  : tr("当前编号或绑定无法识别，保留工程中的原始值。"));
    }
    const auto name = obj.value("name").toString().simplified();
    m_name->setText(name.isEmpty() ? tr("未命名图层") : name);
    m_name->setToolTip(m_name->text().toHtmlEscaped());
    m_number->setText(tr("ID %1").arg(m_id));
    bool bound = false;
    for (auto key : {"origin", "scale", "angles", "alpha", "visible", "text", "colorBlendMode"})
        bound |= obj.value(key).isObject();
    m_binding->setVisible(bound);
    const auto caption = plain(obj.value("text"));
    const auto path=plain(obj.value("image")).toString();
    m_style->setVisible(caption.isString() || path=="models/util/solidlayer.json" || path=="models/util/composelayer.json");
    m_style->setText(caption.isString() ? tr("字体与排版…") : tr("尺寸与颜色…"));
    m_caption->setVisible(caption.isString());
    if (changing || m_sourceText != caption.toString()) {
        m_sourceText = caption.toString();
        if (changing || m_text->toPlainText() != m_sourceText)
            m_text->setPlainText(m_sourceText);
        m_cleanText = m_text->toPlainText(); // The editor normalizes CRLF to LF.
    }
    m_apply->setEnabled(m_text->toPlainText() != m_cleanText);
}
} // namespace wpe::gui
