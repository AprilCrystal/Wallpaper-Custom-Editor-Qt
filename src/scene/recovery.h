// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"
#include <functional>

namespace wpe::scene {

// All public methods run on the document's owner thread. No timers, stdin
// handles or widgets are owned here. Hosts drive poll() on their event loop.
class Recovery final {
public:
    using Resolve = std::function<QString(const QString &)>;
    explicit Recovery(Resolve resolver={});
    ~Recovery();
    Recovery(const Recovery &)=delete;
    Recovery &operator=(const Recovery &)=delete;

    // directory is a local, existing parent. Zero disables automatic writes.
    void configure(const QString &directory,int intervalSeconds);
    bool configured() const;
    bool polling() const;
    void attach(Document &document,const QString &title,const QString &source={},const QString &project={});
    void finish(bool discardAutomatic=false);
    void poll();
    QJsonObject status() const;
    QJsonObject save();

    QJsonArray list() const;
    std::unique_ptr<Document> restore(const QString &key,QString *label=nullptr);
    QJsonObject verify(const QString &key,const QString &assetRoot={});
    void remove(const QString &key);

    QJsonArray recent() const;
    QJsonObject recentProject(const QString &key) const;
    QString recentPath(const QString &key) const;
    void remember(const QString &path,const QString &project={});
    void noteSaved(const QString &path);
    void forget(const QString &key);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace wpe::scene
