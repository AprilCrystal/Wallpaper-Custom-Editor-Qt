// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QDialog>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QThread>
#include <functional>

class QProgressBar;
class QLabel;
class QTimer;
class QStackedWidget;
class QPushButton;

namespace wpe::gui {
class VideoPane;
class WebPane;
class MovieScreen;
class WallpaperInfo;

struct WallpaperRecovery {
    QString directory,key;
    int seconds=120;
};

class WallpaperDialog final : public QDialog {
public:
    WallpaperDialog(QWidget *parent,const QString &input,std::function<QString()> getPlayer,
                    bool webpage=false,const QString &newTitle={},WallpaperRecovery local={});
    ~WallpaperDialog() override;
    void saveAs(const QString &path);
    void replaceMovie(const QString &path);
    void changeCover(const QString &path);
    void playTrusted(const QString &player);
    void stop();
    bool busy() const { return working || seeking; }
    bool playing() const { return live; }
    const QJsonObject &status() const { return current; }
    void reject() override;

private:
    struct Worker;
    struct Result;
    using Job=std::function<void(Worker &)>;
    void run(const QString &label,Job job,bool cancelable=false);
    void finish(const Result &result);
    void updateAccess();
    void backupState(const QJsonObject &state);
    void createPoint();
    void message(const QString &text);
    bool pending() const;
    void videoFrame(int ms,bool source);
    void nextLiveFrame();
    void chooseExport();
    void choosePlayer();
    bool mayEdit() const;

    QString fileName,normalHint,playbackError;
    QElapsedTimer liveWait;
    std::function<QString()> playerPath;
    QThread thread;
    Worker *worker;
    QJsonObject current;
    QStackedWidget *views;
    VideoPane *video;
    WebPane *web=nullptr;
    MovieScreen *native;
    WallpaperInfo *details;
    QLabel *notice,*file;
    QProgressBar *progress;
    QPushButton *play,*undo,*redo,*replace,*properties,*save,*cancel,*closeButton;
    QPushButton *checkpoint;
    bool backupReady=false;
    QTimer *heartbeat;
    bool workerBlocked=false,working=false,live=false,seeking=false,repoll=false,reading=false;
    quint64 change=0;
};
} // namespace wpe::gui
