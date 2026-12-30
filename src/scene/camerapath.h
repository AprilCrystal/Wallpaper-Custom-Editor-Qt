// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "document.h"

namespace wpe::scene::camera {
constexpr int MaxPaths=256, MaxEdits=512, MaxBytes=8*1024*1024;
// A value snapshot is safe to edit in a modal window without sharing the
// document or an open package across threads. The stamp protects the commit.
QJsonObject open(Document &doc,ObjectId id,const QString &library={});
QJsonObject apply(const QJsonObject &draft,const QJsonArray &steps);
QJsonObject sample(const QJsonObject &draft,int index,double frame);
QJsonArray keys(const QJsonObject &path);
QJsonObject edit(Document &doc,ObjectId id,const QString &library,const QJsonArray &steps,
                 const QString &expected={},bool validateOnly=false);
} // namespace wpe::scene::camera
