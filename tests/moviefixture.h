// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QCoreApplication>
#include <QImage>
#include <QPainter>
#include <QProcess>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace moviefixture {
// Four seconds at 25 fps. A luminous disc travels two pixels per frame.
// The water and hills stay below the band used for the temporal controls.
inline QImage draw(int frame)
{
    QImage image(320,180,QImage::Format_RGB888);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient sky(0,0,0,128);
    sky.setColorAt(0,QColor("#233855"));
    sky.setColorAt(.6,QColor("#be7561"));
    sky.setColorAt(1,QColor("#f3b76e"));
    p.fillRect(image.rect(),sky);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#fff1b3"));
    p.drawEllipse(QPointF(48+2*frame,60),15,15);
    p.setBrush(QColor("#814f55"));
    p.drawPolygon(QPolygonF{{0,91},{63,107},{142,86},{191,103},{248,88},{278,93},{320,82},{320,180},{0,180}});
    p.setBrush(QColor("#483f53"));
    p.drawPolygon(QPolygonF{{0,94},{89,105},{134,99},{207,111},{266,94},{320,96},{320,180},{0,180}});
    QLinearGradient sea(0,111,0,180);
    sea.setColorAt(0,QColor("#e49d64"));
    sea.setColorAt(1,QColor("#444760"));
    p.fillRect(QRect(0,111,320,69),sea);
    for (int k=0;k<20;k++) {
        const int width=6+(k*11)%37;
        p.fillRect(QRect(48+2*frame-width/2,113+3*k,width,1),QColor(255,241,175,160-5*k));
    }
    p.setBrush(QColor("#282f43"));
    p.drawPolygon(QPolygonF{{0,102},{20,112},{76,125},{84,121},{95,125},{161,130},{0,145}});
    p.drawPolygon(QPolygonF{{320,106},{294,115},{283,113},{244,131},{222,135},{320,161}});
    p.setBrush(QColor("#182738"));
    p.drawPolygon(QPolygonF{{320,147},{290,139},{260,154},{203,159},{183,169},{108,180},{320,180}});
    return image;
}

inline bool write(const QString &path,int tracks=0)
{
    QProcess encoder;
#ifdef Q_OS_WIN
    encoder.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args){args->flags|=CREATE_NO_WINDOW;});
#endif
    QStringList args{"-hide_banner","-loglevel","error","-n","-filter_threads","1","-f","rawvideo",
                     "-pixel_format","rgb24","-video_size","320x180","-framerate","25","-i","pipe:0"};
    if (tracks) args<<"-f"<<"lavfi"<<"-i"<<"anullsrc=r=48000:cl=stereo:d=4";
    args<<"-map"<<"0:v";
    for (int i=0;i<tracks;++i) args<<"-map"<<"1:a";
    args<<"-c:v"<<"libx264"<<"-pix_fmt"<<"yuv420p"<<"-threads"<<"1"<<"-g"<<"100"<<"-crf"<<"15";
    if (tracks) args<<"-c:a"<<"aac";
    args<<path;
    encoder.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",args);
    if (!encoder.waitForStarted(5000)) return false;
    for (int i=0;i<100;++i) {
        const auto image=draw(i);
        if (encoder.write(reinterpret_cast<const char *>(image.constBits()),image.sizeInBytes())!=image.sizeInBytes())
            return false;
    }
    encoder.closeWriteChannel();
    if (!encoder.waitForFinished(30000) || encoder.exitStatus()!=QProcess::NormalExit || encoder.exitCode()) {
        qWarning()<<encoder.readAllStandardError();
        return false;
    }
    return true;
}
} // namespace moviefixture
