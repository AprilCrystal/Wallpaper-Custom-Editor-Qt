// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"

namespace wpe::scene::audio {
bool externalSampler(const QString &variable,const QJsonObject &meta);
// Resolve the sampler from the pass without decoding the texture or running the shader.
QJsonObject sourceInfo(const Document &doc,const QJsonObject &pass,const QJsonObject &material,
                       const QJsonObject &route,const QJsonObject &combos);
void validateSwitch(const Document &doc,const QJsonObject &input,int source);
void changeSource(Document &doc,QJsonObject &pass,const QJsonObject &input,
                  const QJsonObject &args,QMap<QString,QByteArray> &files);
} // namespace wpe::scene::audio
