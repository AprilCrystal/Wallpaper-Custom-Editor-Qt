// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"
#include <QImage>

namespace wpe::scene {
struct FontInput {
    QByteArray bytes;
    QString origin, error;
};
FontInput fontInput(Document &doc,const QString &root,const QString &path);
QString fontIssue(const QJsonObject &meta);
QJsonObject checkFonts(Document &doc,const QString &root,ObjectId id={});

struct TextSample {
    QImage image;
    QJsonObject meta;
};
// Both the editable size hint and static raster come from the same layout.
TextSample typeset(const QJsonObject &layer, const QByteArray &fontBytes, const QString &source,
                   bool paint);
QJsonObject fontList(Document &doc, const QString &root);
QByteArray resolveFont(Document &doc, const QString &root, const QString &name, QString &source);
QJsonObject designLayer(Document &doc, const QString &kind, ObjectId id, const QJsonObject &args,
                        TextSample *draft = nullptr);
} // namespace wpe::scene
