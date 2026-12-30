// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "preview/preview.h"
#include <atomic>

namespace wpe {
namespace project { class Wallpaper; }
// A value snapshot for UI-thread geometry checks. Never accepted from a client.
struct NativeTarget {
    quintptr handle = 0;
    quint32 pid = 0;
    QString token, executable;
    bool valid() const;
};
// Used synchronously by tools or on the GUI's document worker. Only cancel()
// may be called from another thread. Frame acquisition never edits the model.
class NativePreview final {
public:
    static QJsonObject checkPlayer(const QString &player);
    NativePreview();
    ~NativePreview();
    NativePreview(const NativePreview &) = delete;
    NativePreview &operator=(const NativePreview &) = delete;
    QJsonObject start(scene::Document &doc, const QString &player, QSize size,
                      const QString &scratchRoot = {}, bool borderless = false);
    QJsonObject startWallpaper(const project::Wallpaper &wallpaper,const QString &player,QSize size,
                               const QString &scratchRoot={});
    QJsonObject watch(scene::Document &doc,const QString &player,const QJsonObject &request,
                      const QString &scratchRoot={},const std::function<void(const QJsonObject &)> &onSample={});
    QJsonObject spectrum(const QString &player,const QJsonObject &request,const QString &scratchRoot={},
                         const std::function<void(const QJsonObject &)> &onSample={});
    Preview seek(scene::Document &doc,const QString &player,const QJsonObject &request,
                 const QString &scratchRoot={});
    NativeTarget target() const;
    QJsonObject status() const;
    QJsonObject focus();
    // Updates only a matching session's own verified control values.
    bool syncValues(const scene::Document &doc);
    bool current(const scene::Document &doc) const;
    Preview frame(int timeoutMs);
    QJsonObject stop();
    void cancel() { cancelled = true; }
private:
    QJsonObject startSession(scene::Document *doc,const QString &player,QSize size,
                             const QString &scratchRoot,bool borderless,
                             const std::function<void(const QTemporaryDir &)> &prepare);
    struct Session;
    std::unique_ptr<Session> session;
    std::atomic_bool cancelled{false};
};
} // namespace wpe
