// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QJsonObject>
#include <QStringList>

namespace wpe::scene::json {
QJsonObject object(const QByteArray &raw, const QString &label);
QJsonObject uniqueObject(const QByteArray &raw,const QString &label);
QStringList splitPointer(const QString &pointer);
QString escape(QString token);
QJsonValue at(QJsonValue root, const QStringList &path);
struct Patch {
    qsizetype offset;
    QByteArray before;
    QByteArray after;
};
QList<Patch> objectFlags(const QByteArray &raw,const QJsonArray &before,const QJsonArray &after,const QString &name);
Patch reorderObjects(const QByteArray &raw, const QJsonArray &before, const QJsonArray &after);
Patch replacement(const QByteArray &raw, const QStringList &path, const QJsonValue &value);
Patch removeMember(const QByteArray &raw, const QStringList &path, const QString &key);
Patch insertMembers(const QByteArray &raw, const QStringList &path, const QJsonObject &fields);
Patch appendObjects(const QByteArray &raw,const QStringList &path,const QJsonArray &objects);
Patch appendObject(const QByteArray &raw, const QStringList &path, const QJsonObject &object);
} // namespace wpe::scene::json
