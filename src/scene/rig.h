// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"
#include "rigformat.h"
#include <QImage>

namespace wpe::scene::rig {

struct Draft {
    qint64 id=0, nextId=0;
    QString image, file, expected;
    QByteArray descriptor;
    Model model;
    QJsonArray instances;
    bool locked=false, external=false;

    static Draft open(Document &doc,qint64 id,const QString &root={});
    QJsonObject info(bool detailed=true) const;
    QJsonObject pose(int clip=-1,int frame=0) const;
    QJsonObject mesh(int start,int limit,int triangles,int clip=-1,int frame=0) const;
    // Edits are staged on plain data, independent of both the widget and the
    // active document. A failed gesture leaves the previous draft usable.
    void apply(const QJsonArray &steps);
};

QJsonObject list(Document &doc,const QString &root={});
bool referencesMesh(Document &doc,const QString &image);
QJsonObject retexture(Document &doc,qint64 id,const QImage &image);
QJsonObject edit(Document &doc,qint64 id,const QString &root,const QJsonArray &steps,
                 const QString &expected={},bool validateOnly=false);

} // namespace wpe::scene::rig
