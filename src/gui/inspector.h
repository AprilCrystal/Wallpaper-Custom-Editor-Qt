// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QJsonObject>
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;

namespace wpe {
struct Layer;
}

namespace wpe::gui {
class PropertyBox;

class Inspector final : public QWidget {
public:
    explicit Inspector(QWidget *parent = nullptr);
    void display(const Layer &layer, bool live = false);
    bool hasDraft() const;
    QString draft() const;
    void reset();
    std::function<void()> draftChanged;
    std::function<void(qint64, const QJsonObject &)> edited;
    std::function<void()> assets,openStyle;
    void styleEnabled(bool enabled);

private:
    void submit(const QString &key, const QJsonValue &value);
    qint64 m_id = -1;
    bool m_updating = false;
    QScrollArea *m_scroll;
    QLabel *m_name, *m_number, *m_anchor, *m_binding;
    QCheckBox *m_visible;
    QLabel *m_blendLabel, *m_blendNote;
    QComboBox *m_blend;
    PropertyBox *m_x, *m_y, *m_scaleX, *m_scaleY, *m_rotation, *m_opacity;
    QWidget *m_caption;
    QPlainTextEdit *m_text;
    QPushButton *m_apply, *m_assets, *m_style;
    QString m_sourceText, m_cleanText;
};
} // namespace wpe::gui
