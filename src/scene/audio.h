// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"

namespace wpe::scene::audio {
// Definition discovery is static. It never starts playback or executes scripts.
QJsonObject inspect(Document &doc,ObjectId id={},const QString &root={});
bool needsAudio(Document &doc);
QString source(const QJsonObject &response);
QJsonObject settings(const QString &code);
void bind(Document &doc,qint64 id,const QString &path,const QJsonValue &response,const QString &expectedHash={});
} // namespace wpe::scene::audio
