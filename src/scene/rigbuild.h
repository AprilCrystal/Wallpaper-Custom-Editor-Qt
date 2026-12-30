// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "rig.h"
#include <QImage>

namespace wpe::scene::rig {
// Only the selected image is converted. The original files and all shared
// users keep their original references. Positions are image-centred, Y up.
struct Source {
    qint64 id=0,nextId=0;
    QString image,material,texture,signature,shader;
    QByteArray descriptor;
    bool locked=false;
    QSize size,storage;
    QImage pixels;
    static Source open(Document &doc,qint64 id);
    QJsonObject info() const;
    static void validateRecipe(const QJsonObject &recipe);
    Draft build(const QJsonObject &recipe) const;
};

QJsonObject create(Document &doc,qint64 id,const QJsonObject &recipe,const QJsonArray &steps={},
                   const QString &expected={},bool validateOnly=false);
} // namespace wpe::scene::rig
