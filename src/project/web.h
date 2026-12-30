// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QDir>
#include <QJsonObject>
#include <QMap>

namespace wpe::project::web {
using Assets=QMap<QString,QByteArray>;
constexpr int MaxFiles=4096;
constexpr qint64 MaxBytes=256*1024*1024;
constexpr int MaxText=16*1024*1024;
constexpr int MaxPage=262144;
constexpr int MaxSyntax=1024*1024;

struct Library {
    Assets assets;
    int omitted=0;
};
Library load(const QDir &root,const QString &entry);
void validate(const Assets &assets);
QString language(const QString &path);
QString digest(const QByteArray &bytes);
QString checkedPath(QString path);
QByteArray importFile(const QString &path);
QByteArray newText(const QString &path,const QString &source);
QJsonObject files(const Assets &assets);
QJsonObject page(const Assets &assets,const QString &path,int start=0,int length=65536,bool alignStart=false);
QByteArray edit(const QByteArray &input,int start,int length,const QString &text);
const QByteArray &asset(const Assets &assets,const QString &path,const QString &expectedHash);
QJsonObject analyze(const QString &language,const QString &text,bool tokens);
QJsonObject check(const Assets &assets,const QString &entry);
} // namespace wpe::project::web
