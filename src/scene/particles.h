// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"

namespace wpe::scene::particles {
// A node is addressed by child indexes ("", "0", "0/1"), not just by file
// name: two links to the same file can have independent edits in one batch.
constexpr int MaxSteps=512;
QJsonArray templates(const QString &assets);
QString label(const QString &type);
QJsonArray parameters(const QString &section,const QJsonObject &row);
QJsonArray hierarchy(Document &doc,qint64 id,const QString &assets={});
QJsonObject inspect(Document &doc,qint64 id,const QString &assets={});
QJsonObject fields(const QJsonObject &state,const QString &node,const QString &section,int index=-1);
QJsonObject preview(QJsonObject state,const QJsonArray &steps);
QJsonObject edit(Document &doc,qint64 id,const QString &assets,const QJsonArray &steps,
                 const QString &expected={});
} // namespace wpe::scene::particles
