// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"

namespace wpe::scene::program {
// A missing index starts a new effect. Existing programs are editable only
// when the recipe still reproduces every material, shader and definition.
QJsonObject inspect(const Document &doc,qint64 id,int index=-1);
QString vertex(bool finalPass);
QJsonObject stage(const QString &preset,const QString &key);
// Pure graph and shader-interface validation. This does not run a GPU compiler.
QJsonObject check(const QJsonObject &program,const QJsonArray &textures,const QJsonObject &existing={});
QJsonObject build(Document &doc,qint64 id,const QJsonObject &program,
                  int index=-1,const QString &expected={},bool validateOnly=false);
} // namespace wpe::scene::program
