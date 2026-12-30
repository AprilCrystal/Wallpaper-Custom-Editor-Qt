// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "project/movie.h"
#include <QWidget>

class QSpinBox;
class QComboBox;
class QSlider;
class QTimer;
class QPushButton;
class QLabel;

namespace wpe::gui {
class MovieScreen final : public QWidget {
public:
    MovieScreen();
    void showFrame(QImage pixels,const QString &notice={});
    void paintEvent(QPaintEvent *) override;
private:
    QImage image;
    QString text;
};

class VideoPane final : public QWidget {
public:
    VideoPane();
    std::function<void()> draftChanged;
    std::function<void(project::Range)> apply;
    std::function<void(int timeMs,bool source)> request;
    void load(const QJsonObject &status);
    void showFrame(QImage frame,const QString &error);
    void updateAccess(bool edit,bool scrub);
    bool pending() const;
    bool showingSource() const;
    int position() const;
    void setSource(bool source);
    void refresh();
protected:
    bool eventFilter(QObject *watched,QEvent *event) override;
private:
    project::Range selected() const;
    void seek(int ms);
    void rangeChanged();
    void reset();
    void selectView();
    MovieScreen *display;
    QComboBox *view,*sound;
    QSpinBox *cursor,*in,*out;
    QSlider *track;
    QTimer *debounce;
    QLabel *length,*details,*interval;
    QPushButton *markIn,*markOut,*execute,*revert,*full;
    QWidget *controls;
    project::Range committed;
    QJsonObject src,result;
    bool blocked=false;
};
} // namespace wpe::gui
