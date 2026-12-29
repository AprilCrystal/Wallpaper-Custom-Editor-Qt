// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "texture.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::texture {
QImage videoFrame(const QByteArray &mp4, QSize size, int timeMs)
{
    if (mp4.mid(4, 4) != "ftyp") throw pkg::Error("Invalid embedded MP4");
    QString helper = QCoreApplication::applicationDirPath() + "/ffmpeg";
#ifdef Q_OS_WIN
    helper += ".exe";
#endif
    if (!QFileInfo(helper).isExecutable())
        throw pkg::Error("Missing FFmpeg helper beside the application");
    // MOV may place its index at the end. Use a private seekable input and
    // allow neither external tracks nor network protocols. Never decode audio.
    QTemporaryDir temp;
    if (!temp.isValid()) throw pkg::Error("Cannot create video scratch directory");
    QFile file(temp.filePath("input.mp4"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || file.write(mp4) != mp4.size() || !file.flush())
        throw pkg::Error("Cannot stage embedded MP4");
    file.close();

    QProcess process;
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.setStandardErrorFile(QProcess::nullDevice());
    QStringList args{"-nostdin", "-v", "error", "-max_alloc", "268435456",
                     "-protocol_whitelist", "file,pipe", "-f", "mov",
                     "-enable_drefs", "0", "-use_absolute_path", "0", "-threads", "2", "-noautorotate"};
    if (timeMs) args << "-ss" << QString::number(timeMs / 1000.0, 'f', 3);
    args << "-i" << file.fileName() << "-map" << "0:v:0" << "-an" << "-sn" << "-dn"
         << "-frames:v" << "1" << "-threads" << "1" << "-pix_fmt" << "rgba" << "-f" << "rawvideo" << "pipe:1";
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
} // namespace wpe::texture
