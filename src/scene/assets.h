// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "document.h"

namespace wpe::scene {
// Read only the selected document and explicitly supplied loose assets.
// Never search installations, load scripts or rewrite scene references.
class AssetCatalog {
public:
    explicit AssetCatalog(Document &doc, const QString &root = {});
    static QString libraryDirectory(const QString &selected);
    QByteArray supplement(const QString &path, qint64 limit) const;
    QByteArray fontData(const QString &path, QString &origin);
    QJsonObject list(ObjectId id = {});
    QJsonObject check(ObjectId id = {});
    QJsonObject particleCheck(ObjectId id = {});
    void requireNativeParticles();
    QJsonObject rigCheck(ObjectId id = {});
    void requireNativeRigs();
    QJsonArray gaps(const QJsonObject &report) const;
    QJsonObject extract(qint64 id, const QString &newDirectory);

private:
    enum class Dependency { Particle, Rig };
    QJsonObject dependencyCheck(ObjectId id,Dependency kind);
    Document &doc;
    QString root;
};
} // namespace wpe::scene
