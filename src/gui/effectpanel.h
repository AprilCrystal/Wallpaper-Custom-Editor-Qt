// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <QWidget>
#include <functional>

class QVBoxLayout;
class QListWidget;
class QScrollArea;
class QComboBox;
class QCheckBox;
class QPushButton;

namespace wpe::gui {
QString spectrumLabel(const QJsonObject &input);
QString effectParameterLabel(const QString &key);
QString chooseComponent(QWidget *parent, const QJsonArray &items);

class EffectPanel final : public QWidget {
public:
    explicit EffectPanel(QWidget *parent=nullptr);
    void display(const QJsonObject &stack);
    std::function<void(QString,QJsonObject)> submit;
    std::function<void()> add,particles,custom;
    QJsonObject current() const;
    std::function<void(const QString &)> browseTexture;
private:
    void selectEffect();
    void showPass();
    void spectrum(QVBoxLayout *box,const QJsonObject &input);
    void edit(const QString &op, QJsonObject options={});
    void fields(QVBoxLayout *box, const QJsonObject &params, bool particle);
    QJsonObject data;
    QListWidget *effects;
    QCheckBox *visible, *follow;
    QComboBox *passes;
    QPushButton *up, *down, *remove, *insert, *particleButton, *sourceButton;
    QScrollArea *scroll;
};
} // namespace wpe::gui
