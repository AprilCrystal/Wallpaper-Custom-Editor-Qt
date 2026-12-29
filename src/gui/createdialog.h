// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <optional>
class QWidget;

namespace wpe::gui {
struct NewScene {
    QString title;
    int width, height;
    QString background;
};
struct EffectChoice {
    QString name;
    QJsonObject parameters;
};
std::optional<NewScene> showNewScene(QWidget *parent);
std::optional<EffectChoice> showEffectDialog(QWidget *parent, const QString &layer, const QJsonArray &effects);
} // namespace wpe::gui
