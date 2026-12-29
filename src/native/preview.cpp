// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QUuid>
#include <QtEndian>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#endif

namespace wpe {
using pkg::Error;
namespace {
#ifdef Q_OS_WIN
bool matches(DWORD pid, const QString &exe)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[32768];
    DWORD length = DWORD(std::size(path));
    const bool ok = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    return ok && !exe.compare(QDir::fromNativeSeparators(QString::fromWCharArray(path, length)),
                              Qt::CaseInsensitive);
}

DWORD runningPlayer(const QString &exe)
{
    const auto name = QFileInfo(exe).fileName();
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) throw Error("Cannot check the running player");
    PROCESSENTRY32W info{};
    info.dwSize = sizeof(info);
    DWORD result = 0;
    for (auto ok = Process32FirstW(snapshot, &info); ok; ok = Process32NextW(snapshot, &info)) {
        if (!name.compare(QString::fromWCharArray(info.szExeFile), Qt::CaseInsensitive)
            && matches(info.th32ProcessID, exe)) {
            result = info.th32ProcessID;
            break;
        }
    }
    CloseHandle(snapshot);
    if (!result) throw Error("Start the selected Wallpaper Engine player before previewing");
    return result;
}

void control(const QString &exe, const QStringList &args)
{
    QProcess process;
    process.setWorkingDirectory(QFileInfo(exe).absolutePath());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(exe, QStringList{"-control"} + args);
    if (!process.waitForStarted(5000))
        throw Error("Could not send the native preview command: " + process.errorString());
    if (!process.waitForFinished(15000) || process.exitStatus() != QProcess::NormalExit || process.exitCode())
        throw Error("Wallpaper Engine did not accept the named window command");
}

Preview decode(const QByteArray &bytes, int w, int h, qint64 timestamp, quint64 source, qint64 serial)
{
    // Windows supplies little-endian BGRA. The visible client is opaque.
    const auto *data = reinterpret_cast<const uchar *>(bytes.constData() + 32);
    quint64 hash = 14695981039346656037ULL;
    for (int i = 0; i < w*h*4; ++i) hash = (hash ^ data[i]) * 1099511628211ULL;
    if (hash != source) throw Error("Native client frame checksum mismatch");
    QImage image(w, h, QImage::Format_RGBA8888);
    if (image.isNull()) throw Error("Cannot allocate preview image");
    for (int y = 0; y < h; ++y) {
        const auto *src = data + y*w*4;
        auto *dst = image.scanLine(y);
        for (int x = 0; x < w; ++x, src += 4, dst += 4) {
            dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; dst[3] = 255;
        }
    }
    return {std::move(image), {{"width", w}, {"height", h}, {"frame", serial},
        {"timestamp100ns", timestamp}, {"sourceHash", QString::number(hash, 16).rightJustified(16, '0')},
        {"sourceMatch", true}, {"source", "Wallpaper Engine"}}};
}
#endif
} // namespace

struct NativePreview::Session {
#ifdef Q_OS_WIN
    QString exe, token;
    DWORD pid = 0;
    HWND window = nullptr, view = nullptr;
    bool requested = false, interacting = false;
    std::unique_ptr<QTemporaryDir> scratch;
    QProcess stream;
    QByteArray buffer;
    qint64 serial = 0, lastTime = -1;

    bool owned() const
    {
        if (!window || !IsWindow(window)) return false;
        DWORD found = 0;
        GetWindowThreadProcessId(window, &found);
        wchar_t caption[128]{};
        return found == pid && GetWindowTextW(window, caption, 128) &&
               QString::fromWCharArray(caption) == token && matches(pid, exe);
    }
    bool active() const { return owned() && stream.state() == QProcess::Running; }

    // Keep the real player's client behind the Qt surface at the same screen
    // position. Do not move the mouse, reparent the player or send fake input.
    void align()
    {
        if (!view || !IsWindowVisible(view) || !owned()) return;
        if (interacting && GetForegroundWindow() == window) return;
        const bool placeBehind = interacting || GetForegroundWindow() == window;
        interacting = false;
        RECT bounds{}, client{}, area{};
        POINT origin{}, dst{};
        if (!GetWindowRect(window, &bounds) || !GetClientRect(window, &client)
            || !GetClientRect(view, &area) || !ClientToScreen(window, &origin)
            || !ClientToScreen(view, &dst)) return;
        dst.x += (area.right - client.right) / 2;
        dst.y += (area.bottom - client.bottom) / 2;
        if (dst.x != origin.x || dst.y != origin.y || placeBehind)
            SetWindowPos(window, HWND_BOTTOM, bounds.left + dst.x - origin.x,
                         bounds.top + dst.y - origin.y, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }

    bool close()
    {
        if (stream.state() != QProcess::NotRunning) {
            stream.kill(); // Private WPE frame reader, never the player.
            stream.waitForFinished(2000);
        }
        if (requested && !window)
            window = FindWindowW(nullptr, reinterpret_cast<LPCWSTR>(token.utf16()));
        if (owned()) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            for (int i = 0; i < 80 && owned(); ++i) QThread::msleep(25);
        }
        if (requested && ((!window && matches(pid, exe)) || owned())) {
            try { control(exe, {"closeWallpaper", "-location", token}); }
            catch (const Error &) { /* check the exact HWND below */ }
            for (int i = 0; i < 100 && owned(); ++i) QThread::msleep(30);
        }
        if (owned()) return false;
        requested = false;
        window = nullptr;
        if (scratch && scratch->isValid()) {
            for (int i = 0; i < 10; ++i) {
                if (scratch->remove()) return true;
                QThread::msleep(100);
            }
            return false;
        }
        return true;
    }
#else
    bool close() { return true; }
#endif
};

NativePreview::NativePreview() = default;
NativePreview::~NativePreview()
{
    if (session) session->close();
}

QJsonObject NativePreview::status() const
{
#ifdef Q_OS_WIN
    if (session) return {{"active", session->active()}, {"frame", session->serial},
                         {"windowName", session->token}, {"source", "Wallpaper Engine"}};
#endif
    return {{"active", false}};
}

QJsonObject NativePreview::focus()
{
#ifdef Q_OS_WIN
    if (session && session->active()) {
        auto &s = *session;
        s.interacting = true;
        if (IsIconic(s.window)) ShowWindowAsync(s.window, SW_RESTORE);
        SetWindowPos(s.window, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_ASYNCWINDOWPOS);
        SetForegroundWindow(s.window);
        auto result = status();
        result.insert("foreground", GetForegroundWindow() == s.window);
        return result;
    }
#endif
    throw Error("Start native preview before focusing the player window");
}

QJsonObject NativePreview::stop()
{
    if (session && !session->close())
        throw Error("Could not close the preview window or remove its temporary project. Retry native_stop.");
    session.reset();
    return status();
}

QJsonObject NativePreview::start(scene::Document &doc, const QString &player, QSize size,
                                 const QString &scratchRoot, quintptr surface)
{
#ifdef Q_OS_WIN
    const QFileInfo input(player);
    const auto file = input.fileName().toLower();
    if (!input.isAbsolute() || !input.isFile() || input.isSymLink() ||
        (file != "wallpaper64.exe" && file != "wallpaper32.exe"))
        throw Error("Select an absolute path to wallpaper64.exe or wallpaper32.exe");
    const QString path = input.canonicalFilePath();
    const auto helper = QCoreApplication::applicationDirPath() + "/wpe-capture.exe";
    if (!QFileInfo(helper).isFile()) throw Error("Missing wpe-capture.exe in the WPE directory");
    if (size.width() < 320 || size.height() < 180 || size.width() > 1920 || size.height() > 1080)
        throw Error("Native preview size must be within 320x180 to 1920x1080");
    const auto pid = runningPlayer(path);
    stop();
    cancelled = false;
    session = std::make_unique<Session>();
    Session &s = *session;
    s.exe = path;
    s.pid = pid;
    s.view = reinterpret_cast<HWND>(surface);
    s.token = "WPE-Preview-" + QUuid::createUuid().toString(QUuid::Id128);
    const auto title = reinterpret_cast<LPCWSTR>(s.token.utf16());
    try {
        if (FindWindowW(nullptr, title)) throw Error("Native window name collision");
        const auto parent = scratchRoot.isEmpty() ? QDir::tempPath() : scratchRoot;
        s.scratch = std::make_unique<QTemporaryDir>(QDir(parent).filePath("wpe-native-XXXXXX"));
        if (!s.scratch->isValid()) throw Error(s.scratch->errorString());
        const auto project = s.scratch->filePath("project");
        doc.exportProject(project, "packed", "WPE Preview");
        if (cancelled || !matches(pid, path)) throw Error("Native preview cancelled or player exited");
        s.requested = true;
        control(path, {"openWallpaper", "-file", QDir::toNativeSeparators(project + "/project.json"),
                       "-playInWindow", s.token, "-width", QString::number(size.width()),
                       "-height", QString::number(size.height()), "-x", "60", "-y", "60"});
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 20000 && !cancelled) {
            s.window = FindWindowW(nullptr, title);
            if (s.owned() && IsWindowVisible(s.window)) break;
            QThread::msleep(40);
        }
        if (cancelled || !s.owned() || !IsWindowVisible(s.window))
            throw Error("Wallpaper Engine preview window unavailable or cancelled");
        s.align();
        s.stream.start(helper, {QDir::toNativeSeparators(path), s.token, QString::number(pid),
                               QString::number(quintptr(s.window))}, QIODevice::ReadOnly);
        if (!s.stream.waitForStarted(4000)) throw Error("Could not start wpe-capture.exe");
        return status();
    } catch (...) {
        if (s.close()) session.reset();
        throw;
    }
#else
    Q_UNUSED(doc) Q_UNUSED(player) Q_UNUSED(size) Q_UNUSED(scratchRoot) Q_UNUSED(surface)
    throw Error("Native Wallpaper Engine preview requires Windows");
#endif
}

Preview NativePreview::frame(int timeoutMs)
{
#ifdef Q_OS_WIN
    if (!session) throw Error("Start native preview before requesting a frame");
    auto &s = *session;
    QElapsedTimer timer;
    timer.start();
    s.align();
    while (timer.elapsed() < timeoutMs && !cancelled) {
        if (!s.owned()) throw Error("Wallpaper Engine closed the preview window");
        s.buffer.append(s.stream.readAllStandardOutput());
        qsizetype offset = 0;
        qsizetype latest = -1;
        while (s.buffer.size() - offset >= 32) {
            const auto *header = s.buffer.constData() + offset;
            const auto w = qFromLittleEndian<quint64>(header), h = qFromLittleEndian<quint64>(header + 8);
            if (!w || !h || w > 4096 || h > 4096) throw Error("Invalid client frame dimensions");
            const auto length = qsizetype(w*h*4 + 32);
            if (s.buffer.size() - offset < length) break;
            if (qFromLittleEndian<qint64>(header + 16) > s.lastTime) latest = offset;
            offset += length;
        }
        if (latest >= 0) {
            auto packet = s.buffer.sliced(latest, offset - latest);
            s.buffer.remove(0, offset);
            const auto *header = packet.constData();
            s.lastTime = qFromLittleEndian<qint64>(header + 16);
            return decode(packet, int(qFromLittleEndian<quint64>(header)),
                          int(qFromLittleEndian<quint64>(header + 8)), s.lastTime,
                          qFromLittleEndian<quint64>(header + 24), ++s.serial);
        }
        if (offset) s.buffer.remove(0, offset);
        if (s.stream.state() == QProcess::NotRunning)
            throw Error(QString("Native frame capture exited (%1) %2")
                .arg(s.stream.exitCode()).arg(QString::fromUtf8(s.stream.readAllStandardError()).left(256)));
        s.stream.waitForReadyRead(qBound(1, timeoutMs - int(timer.elapsed()), 100));
    }
    throw Error(cancelled ? "Preview cancelled" : "Timed out waiting for a native frame");
#else
    Q_UNUSED(timeoutMs)
    throw Error("Native Wallpaper Engine preview requires Windows");
#endif
}
} // namespace wpe
