// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "texture.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::texture {
namespace {
QString helperPath()
{
    QString helper = QCoreApplication::applicationDirPath() + "/ffmpeg";
#ifdef Q_OS_WIN
    helper += ".exe";
#endif
    if (!QFileInfo(helper).isExecutable())
        throw pkg::Error("Missing FFmpeg helper beside the application");
    return helper;
}

void configure(QProcess &process)
{
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.setStandardErrorFile(QProcess::nullDevice());
}

QStringList movieInput(int timeMs)
{
    QStringList args{"-nostdin", "-v", "error", "-max_alloc", "268435456",
                     "-protocol_whitelist", "file,pipe", "-f", "mov",
                     "-enable_drefs", "0", "-use_absolute_path", "0", "-threads", "2", "-noautorotate"};
    if (timeMs) args << "-ss" << QString::number(timeMs / 1000.0, 'f', 3);
    return args;
}

QStringList inputArgs(const QString &file,int timeMs)
{
    auto args=movieInput(timeMs);
    // Uppercase V excludes attached album art.
    args << "-i" << file << "-map" << "0:V:0" << "-an" << "-sn" << "-dn"
         << "-frames:v" << "1" << "-threads" << "1";
    return args;
}

QImage decode(const QString &file,QSize size,int timeMs)
{
    QProcess process;
    configure(process);
    const auto helper=helperPath();
    auto args=inputArgs(file,timeMs);
    args << "-pix_fmt" << "rgba" << "-f" << "rawvideo" << "pipe:1";
    QImage image(size, QImage::Format_RGBA8888);
    if (image.isNull()) throw pkg::Error("Cannot allocate video frame");
    process.start(helper, args, QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) throw pkg::Error("Cannot start FFmpeg");
    QElapsedTimer elapsed;
    elapsed.start();
    qint64 done = 0;
    while (process.state() != QProcess::NotRunning || process.bytesAvailable()) {
        if (elapsed.elapsed() > 30000 || process.bytesAvailable() > image.sizeInBytes() - done) {
            process.kill();
            process.waitForFinished(3000);
            throw pkg::Error("Video frame too large or timed out");
        }
        if (!process.bytesAvailable()) {
            process.waitForReadyRead(250);
            continue;
        }
        const auto n = process.read(reinterpret_cast<char *>(image.bits()) + done, image.sizeInBytes() - done);
        if (n <= 0) break;
        done += n;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() || done != image.sizeInBytes())
        throw pkg::Error("Cannot decode video frame at requested time and dimensions");
    return image;
}
} // namespace

QImage movieFrame(const QString &localSnapshot,QSize size,int timeMs)
{
    if (timeMs<0) throw pkg::Error("Negative video time");
    return decode(localSnapshot,size,timeMs);
}

void exportMovie(const QString &localSnapshot,const QString &output,int start,int end,
                 int audioTrack,bool encode,const std::function<bool(int)> &progress)
{
    if (start<0 || end<=start || audioTrack< -2 || (!encode && start!=0))
        throw pkg::Error("Invalid MP4 export range");
    const int length=end-start;
    auto seconds=[](int ms){return QString::number(ms/1000.0,'f',3);};
    auto args=movieInput(start);
    args << "-n" << "-progress" << "pipe:1" << "-nostats" << "-xerror" << "-i" << localSnapshot;
    if (encode) args << "-t" << seconds(length);
    args << "-map" << "0:V:0";
    if (audioTrack== -1) args << "-an";
    else if (audioTrack== -2) args << "-map" << "0:a?";
    else args << "-map" << QString("0:a:%1").arg(audioTrack);
    args << "-sn" << "-dn" << "-map_chapters" << "-1" << "-map_metadata" << "-1";
    if (encode) {
        args << "-c:v" << "libx264" << "-preset" << "veryfast" << "-crf" << "17"
             << "-pix_fmt" << "yuv420p" << "-fps_mode" << "passthrough" << "-threads:v" << "3";
        if (audioTrack!= -1) args << "-c:a" << "aac" << "-b:a" << "192k" << "-threads:a" << "1";
    } else {
        args << "-c" << "copy"; // muting or selecting a track over the complete duration
    }
    args << "-movflags" << "+faststart" << "-f" << "mp4" << output;
    if (progress && !progress(0)) throw pkg::Error("Video export cancelled");
    QProcess process;
    configure(process);
    process.start(helperPath(),args,QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) throw pkg::Error("Cannot start FFmpeg for MP4 export");
    QElapsedTimer idle;
    idle.start();
    int percent=0;
    qint64 latest=0;
    auto abort=[&](const QString &message){
        if (process.state()!=QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(5000);
        }
        throw pkg::Error(message);
    };
    while (process.state()!=QProcess::NotRunning) {
        process.waitForReadyRead(150);
        while (process.canReadLine()) {
            auto line=process.readLine(4096);
            if (!line.startsWith("out_time_us=")) continue;
            const auto us=line.sliced(12).trimmed().toLongLong();
            if (us>latest) {
                latest=us;
                percent=int(qMin<qint64>(99,us/10/length));
                idle.restart();
            }
        }
        if (progress && !progress(percent)) abort("Video export cancelled");
        if (idle.elapsed()>120000) abort("MP4 encoder stopped reporting progress");
        if (QFileInfo(output).size()>MaxMovie) abort("Edited MP4 exceeds the 1 GiB limit");
    }
    if (process.exitStatus()!=QProcess::NormalExit || process.exitCode()!=0 || QFileInfo(output).size()<24)
        throw pkg::Error("Cannot export MP4. Verify the selected interval, file and available disk space.");
    if (progress && !progress(100)) throw pkg::Error("Video export cancelled");
}

QSize inspectMovie(const QString &file)
{
    QProcess process;
    configure(process);
    auto args=inputArgs(file,0);
    args << "-f" << "framecrc" << "pipe:1";
    process.start(helperPath(),args,QIODevice::ReadOnly);
    if (!process.waitForStarted(5000)) throw pkg::Error("Cannot start FFmpeg");
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(3000);
        throw pkg::Error("Video probe timed out");
    }
    const auto text=QString::fromLatin1(process.readAllStandardOutput());
    static const QRegularExpression header(R"((?:^|\n)#dimensions 0:\s*(\d+)x(\d+)\s*\r?\n)");
    const auto size=header.match(text);
    if (process.exitStatus()!=QProcess::NormalExit || process.exitCode() || !size.hasMatch() ||
        !text.contains("\n0,") || text.size()>8192)
        throw pkg::Error("Cannot decode MP4 video stream");
    const QSize result(size.captured(1).toInt(),size.captured(2).toInt());
    if (result.width()<16 || result.height()<16 || result.width()>8192 || result.height()>8192 ||
        qint64(result.width())*result.height()>32*1024*1024)
        throw pkg::Error("Video dimensions outside 16..8192 pixels or over 32 Mi pixels");
    return result;
}

QImage videoFrame(const QByteArray &mp4,QSize size,int timeMs)
{
    if (mp4.mid(4,4)!="ftyp") throw pkg::Error("Invalid embedded MP4");
    QTemporaryFile file;
    if (!file.open() || file.write(mp4)!=mp4.size() || !file.flush())
        throw pkg::Error("Cannot stage embedded MP4");
    return decode(file.fileName(),size,timeMs);
}

QImage videoFrame(pkg::Archive &archive,const QString &entry,const Page &page,int timeMs)
{
    if (page.stored<12 || archive.readRange(entry,page.offset+4,4)!="ftyp")
        throw pkg::Error("Invalid embedded MP4");
    const auto existing=archive.stagedMedia(entry,page.offset,page.stored);
    if (!existing.isEmpty()) return decode(existing,page.size,timeMs);
    // Stream the movie to a private seekable file. Some MP4 indices are at
    // the end, so an unseekable pipe would lose otherwise valid videos.
    QTemporaryFile file;
    if (!file.open()) throw pkg::Error("Cannot create video scratch file");
    for (qint64 pos=0;pos<page.stored;) {
        const auto n=qMin<qint64>(4*1024*1024,page.stored-pos);
        const auto bytes=archive.readRange(entry,page.offset+pos,n);
        if (file.write(bytes)!=n) throw pkg::Error("Cannot stage embedded MP4");
        pos+=n;
    }
    if (!file.flush()) throw pkg::Error("Cannot finish staging MP4");
    return decode(file.fileName(),page.size,timeMs);
}
} // namespace wpe::texture
