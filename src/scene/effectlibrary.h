// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QMap>

namespace wpe::scene {
struct EffectBundle {
    QMap<QString,QByteArray> files;
    QJsonArray routes, buffers, passes;
};
const QMap<QString,QString> &additionalEffects();
EffectBundle loadAdditionalEffect(const QString &effects,const QString &name);
} // namespace wpe::scene
