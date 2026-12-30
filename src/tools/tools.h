// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "gui/livesurface.h"
#include "scene/recovery.h"
#include "project/wallpaper.h"
#include "preview/layout.h"
#include "preview/preview.h"
#include "preview/mask.h"

namespace wpe {
class Tools {
public:
    // An unrestricted instance is used only for direct local CLI invocations.
    Tools() = default;
    Tools(const QString &root, const QStringList &readRoots, const QString &player = {});
    const QJsonArray &list() const;
    bool readLine(std::string &line);
    QJsonObject call(const QString &name, const QJsonObject &args);

private:
    QString path(const QString &value, bool output = false) const;
    QJsonObject stopNative();
    scene::ObjectId m_selected;
    QList<qint64> m_group;
    QPoint m_pan;
    double m_zoom = 1;
    void select(scene::ObjectId id,bool toggle=false);
    QList<qint64> selection() const;
    GuideOptions m_guides;
    GuideMove alignment(qint64 id, const QJsonObject &args, double scale);
    QString m_root;
    QString m_filename;
    QStringList m_readRoots;
    std::unique_ptr<scene::Document> m_doc;
    scene::Recovery m_recovery{[this](const QString &name){return path(name);}};
    std::unique_ptr<Renderer> m_renderer;
    std::unique_ptr<MaskDraft> m_mask;
    std::unique_ptr<project::Wallpaper> m_wallpaper;
    scene::Recovery m_videoRecovery{[this](const QString &name){return path(name);},scene::Recovery::Kind::Video};
    scene::Recovery m_webRecovery{[this](const QString &name){return path(name);},scene::Recovery::Kind::Web};
    scene::Recovery &directRecovery(const project::Wallpaper &w) {
        return w.isWeb() ? m_webRecovery : m_videoRecovery;
    }
    bool recoveryPolling() const {
        return m_recovery.polling() || m_videoRecovery.polling() || m_webRecovery.polling();
    }
    void pollRecovery() {
        for (auto *s : {&m_recovery,&m_videoRecovery,&m_webRecovery})
            if (s->configured()) s->poll();
    }
    bool m_wallpaperPlaying=false;
    QString m_player;
    NativePreview m_native;
    std::unique_ptr<gui::LiveSurface> m_surface;
    QString m_activePlayer, m_interactionError;
    QSize m_initialSize;
    std::optional<QPointF> m_motion;
    QJsonObject m_transform;
    bool stale() const;
    void pump();
    const Layout &pickingLayout();
    HitList liveHits(QPointF at);
    void clearPickingLayout() { m_picking={}; }
    struct PickCache {
        QJsonValue scene;
        quint64 assets=0;
        QString root;
        Layout layout;
    } m_picking;
    void outline();
    QJsonObject refresh();
    QJsonObject interact(const QString &name, const QJsonObject &args);
};

int serveMcp(Tools &tools);
} // namespace wpe
