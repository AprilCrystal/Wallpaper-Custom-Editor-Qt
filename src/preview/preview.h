// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "scene/document.h"
#include "texture/texture.h"
#include "layout.h"
#include <functional>

namespace wpe {
struct Preview {
    QImage pixels;
    QJsonObject meta;
    QByteArray png() const;
};

class Renderer {
public:
    explicit Renderer(scene::Document &document) : textures(document.assets()), doc(document) {}
    QJsonObject effectStack(qint64 id);
    Preview texture(const QString &entry, int edge, int frame = 0, int timeMs = 0);
    Preview layer(qint64 id, int edge, int frame = 0, int timeMs = 0);
    // Render from the current scene, independent of the active TEX/solo view and zoom.
    QJsonObject exportProject(const QString &directory, const QString &format,
                              const QString &title, bool preview = true);
    using LayerObserver = std::function<void(qint64, const Preview &)>;
    Preview scene(int edge, const std::function<void(int)> &progress = {},
                  const LayerObserver &onLayer = {}, Layout *interactive = nullptr,
                  bool useProjectDefaults = false);
    texture::Store textures;
    QString assetRoot; // Only a user-selected library may supplement package resources.

private:
    Preview source(const QJsonObject &object, int frame, int timeMs, QJsonArray &issues);
    bool inPackage(const QString &name) const;
    QJsonObject resource(const QString &name);
    QCache<QByteArray, Preview> textImages{32 * 1024 * 1024};
    scene::Document &doc;
};
} // namespace wpe
