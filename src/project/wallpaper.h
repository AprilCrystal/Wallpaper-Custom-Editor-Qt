// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "movie.h"
#include <QUndoStack>

namespace wpe::scene { class Recovery; }
namespace wpe::project {

// A loose wallpaper owns a complete working copy. It can stay open alongside
// the Scene editor. It never changes a source file or a scene selection.
class Wallpaper final {
public:
    struct NewWeb { QString title; };
    explicit Wallpaper(const QString &input,const QString &expected="video");
    explicit Wallpaper(NewWeb create);
    bool isWeb() const { return !current.source; }
    QJsonObject webFiles() const;
    QJsonObject webPage(const QString &path,int start=0,int length=65536,bool alignStart=false) const;
    QJsonObject webCheck() const;
    void editWeb(const QString &path,const QString &expectedHash,int start,int length,const QString &text);
    void addWeb(const QString &path,const QByteArray &bytes,const QString &replacing={});
    void removeWeb(const QString &path,const QString &expectedHash);
    void setEntry(const QString &path);
    Wallpaper(const Wallpaper &)=delete;
    Wallpaper &operator=(const Wallpaper &)=delete;
    QJsonObject status() const;
    QJsonObject metadata() const;
    QJsonObject controls() const;
    bool dirty() const { return !history.isClean(); }
    void update(const QJsonObject &fields);
    void replaceCover(const QString &path);
    void removeCover();
    QImage cover() const;

    void replaceVideo(const QString &path);
    void trim(Range range,const Movie::Progress &progress={});
    QImage frame(int timeMs,bool source=false,int *seekMs=nullptr) const;

    void undo();
    void redo();
    QJsonObject saveAs(const QString &directory);
    void previewProject(const QString &directory) const;
    void attach(scene::Recovery &store,const QString &path={});
    static std::unique_ptr<Wallpaper> restore(scene::Recovery &store,const QString &key);
    static QJsonObject verify(scene::Recovery &store,const QString &key);

private:
    struct State {
        QByteArray descriptor;
        QString entry,coverError;
        QMap<QString,QByteArray> assets;
        Movie::Ptr source,video;
        Range selection;
    };
    class Edit;
    void commit(State state,const QString &label);
    QString coverPath() const;
    QJsonObject publish(const QString &directory) const;
    void checkVideo() const;

    void requireWeb() const;
    QString originalDirectory;
    int omitted=0;
    State current;
    quint64 revision=0,mediaRevision=0;
    QUndoStack history;
};
} // namespace wpe::project
