// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "recovery.h"
#include <QLockFile>

namespace wpe::scene::journal {

using Lock=std::unique_ptr<QLockFile>;

// A record owns its document, but may share a complete asset file with
// other records of the same session. No user-chosen path is a storage key.
struct Assets {
    QString id;
    QByteArray hash;
    quint64 version=0;
    qint64 bytes=0, modified=0;
};
struct Image {
    QByteArray scene,project,controls;
    QString inputDirectory, newTitle;
};
struct Entry {
    QJsonObject header;
    Image image;
    Assets assets;
    QString key() const { return header.value("key").toString(); }
};

QString token();
QString sessionOf(const QString &key);
QString makeRoot(const QString &directory,Recovery::Kind kind=Recovery::Kind::Scene);
QString startSession(const QString &root,Lock &lock);
Lock acquire(const QString &root,const QString &session);
QString payload(const QString &root,const QString &session,const QString &id);
bool reusable(const QString &root,const QString &session,const Assets &last,quint64 version);
Entry write(const QString &root,Entry entry,const std::function<void(QIODevice &)> &stream);
Entry read(const QString &root,const QString &key);
QJsonArray list(const QString &root,const QString &own,const Recovery::Resolve &resolve);
void erase(const QString &root,const QString &key);
void tidy(const QString &root,const QString &session,Lock &lock);
void checkCapacity(bool readOnly,qint64 available,qint64 required);

QString protectedPath(const QString &file);
QString localPath(const QString &file);
QString sourceStamp(const QString &file,const QString &metadata={});
QJsonArray recent(const QString &root,const Recovery::Resolve &resolve);
void changeRecent(const QString &root,const QString &add,const QString &remove,const QString &metadata={});

} // namespace wpe::scene::journal
