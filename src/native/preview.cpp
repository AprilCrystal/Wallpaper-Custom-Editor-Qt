// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QUuid>
#include <QtEndian>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>
#endif

namespace wpe {
using pkg::Error;
namespace {
#ifdef Q_OS_WIN
// Serialize WPE control transitions for the same player within the Windows
// session. There is no global pause, desktop switch or process termination.
class PlayerCommand final {
public:
    explicit PlayerCommand(DWORD pid)
    {
        const auto name = QString("Local\\WPE-Native-Control-%1").arg(pid);
        handle = CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>(name.utf16()));
        if (!handle) throw Error("Could not synchronize player commands");
        const auto wait = WaitForSingleObject(handle, 10000);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            CloseHandle(handle);
            throw Error("Another WPE window is updating this player. Retry shortly.");
        }
    }
    ~PlayerCommand() { ReleaseMutex(handle); CloseHandle(handle); }
    PlayerCommand(const PlayerCommand &) = delete;
    PlayerCommand &operator=(const PlayerCommand &) = delete;
private:
    HANDLE handle;
};

qint64 clockTicks()
{
    LARGE_INTEGER now{}, frequency{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    return qint64(now.QuadPart * 1.e7 / frequency.QuadPart);
}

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
    const QImage native(data, w, h, w * 4, QImage::Format_ARGB32);
    auto image = native.convertToFormat(QImage::Format_RGBX8888);
    image.reinterpretAsFormat(QImage::Format_RGBA8888);
    if (image.isNull()) throw Error("Cannot allocate preview image");
    for (int y = 0; y < h; ++y) {
        const auto *src = data + y*w*4;
        const auto *dst = image.constScanLine(y);
        for (int x = 0; x < w; ++x, src += 4, dst += 4) {
            if (dst[0] != src[2] || dst[1] != src[1] || dst[2] != src[0] || dst[3] != 255)
                throw Error("Qt RGB pixels differ from the native client");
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
    QByteArray buffer, latest;
    qint64 serial = 0, lastTime = -1;
    QProcess stream;
    bool invalid = false;
    QSize initialSize;
    QRect lastRequest;
    qint64 lastPlacement = 0;

    // Qt continues reading the pipe during modal GUI operations. Keep only
    // the newest complete packet plus a possible partial packet.
    void drain()
    {
        buffer.append(stream.readAllStandardOutput());
        while (buffer.size() >= 32 && !invalid) {
            const auto *header = buffer.constData();
            const auto w = qFromLittleEndian<quint64>(header), h = qFromLittleEndian<quint64>(header + 8);
            if (!w || !h || w > 4096 || h > 4096) {
                invalid = true;
                stream.kill();
                return;
            }
            const auto length = qsizetype(w*h*4 + 32);
            if (buffer.size() < length) return;
            if (qFromLittleEndian<qint64>(header + 16) > lastTime)
                latest = buffer.first(length);
            buffer.remove(0, length);
        }
    }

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
    bool align(QSize frame)
    {
        if (!view || !IsWindowVisible(view) || !owned()) return false;
        if (interacting && GetForegroundWindow() == window) return false;
        const bool placeBehind = interacting || GetForegroundWindow() == window;
        interacting = false;
        RECT bounds{}, client{}, area{};
        POINT origin{}, dst{};
        if (!GetWindowRect(window, &bounds) || !GetClientRect(window, &client)
            || !GetClientRect(view, &area) || !ClientToScreen(window, &origin)
            || !ClientToScreen(view, &dst) || area.right <= 0 || area.bottom <= 0) return false;
        const QSize viewport(area.right, area.bottom);
        const auto target = initialSize.scaled(viewport.boundedTo({1920, 1080}), Qt::KeepAspectRatio);
        // During an interactive resize the Qt mirror temporarily fits the
        // previous frame. Restore physical 1:1 geometry on the same HWND.
        if (target.width() < 160 || target.height() < 90) return false;
        dst.x += (area.right - target.width()) / 2;
        dst.y += (area.bottom - target.height()) / 2;
        const QRect request(QPoint(dst.x, dst.y), target);
        const bool same = origin.x == dst.x && origin.y == dst.y &&
                          client.right == target.width() && client.bottom == target.height();
        if (!same || placeBehind) {
            const auto now = clockTicks();
            if (placeBehind || lastRequest != request || now - lastPlacement > 5000000) {
                lastRequest = request;
                lastPlacement = now;
                SetWindowPos(window, HWND_BOTTOM, bounds.left + dst.x - origin.x,
                             bounds.top + dst.y - origin.y,
                             bounds.right - bounds.left + target.width() - client.right,
                             bounds.bottom - bounds.top + target.height() - client.bottom,
                             SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            }
        }
        return same && target == frame;
    }

    bool closeWindow()
    {
        if (!requested || !matches(pid, exe)) return true;
        PlayerCommand guard(pid);
        const auto title = reinterpret_cast<LPCWSTR>(token.utf16());
        // Esc can arrive after dispatch, before the player creates the HWND.
        // Reacquire by token, then verify both process and title before use.
        if (!window) {
            for (int i = 0; i < 50 && !window; ++i) {
                window = FindWindowW(nullptr, title);
                if (!window) QThread::msleep(40);
            }
        }
        if (owned()) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            for (int i = 0; i < 80 && owned(); ++i) QThread::msleep(25);
        }
        if (window && !owned()) return true;
        if (!matches(pid, exe)) return true;
        control(exe, {"closeWallpaper", "-location", token});
        for (int i = 0; i < 100; ++i) {
            if (!window) window = FindWindowW(nullptr, title);
            if (window && !owned()) return true;
            if (owned() && i % 30 == 0) PostMessageW(window, WM_CLOSE, 0, 0);
            QThread::msleep(30);
        }
        return !owned();
    }

    bool close()
    {
        if (stream.state() != QProcess::NotRunning) {
            stream.kill(); // Private WPE frame reader, never the player.
            stream.waitForFinished(2000);
        }
        try { if (!closeWindow()) return false; }
        catch (const Error &) { return false; }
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
        for (int i = 0; i < 10 && GetForegroundWindow() != s.window; ++i) QThread::msleep(20);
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
    s.initialSize = size;
    s.token = "WPE-Preview-" + QUuid::createUuid().toString(QUuid::Id128);
    const auto title = reinterpret_cast<LPCWSTR>(s.token.utf16());
    try {
        if (FindWindowW(nullptr, title)) throw Error("Native window name collision");
        const auto parent = scratchRoot.isEmpty() ? QDir::tempPath() : scratchRoot;
        s.scratch = std::make_unique<QTemporaryDir>(QDir(parent).filePath("wpe-native-XXXXXX"));
        if (!s.scratch->isValid()) throw Error(s.scratch->errorString());
        const auto project = s.scratch->filePath("project");
        doc.exportProject(project, "packed", "WPE Preview");
        PlayerCommand guard(pid);
        if (cancelled || !matches(pid, path)) throw Error("Native preview cancelled or player exited");
        s.requested = true;
        control(path, {"openWallpaper", "-file", QDir::toNativeSeparators(project + "/project.json"),
                       "-playInWindow", s.token, "-width", QString::number(size.width()),
                       "-height", QString::number(size.height()), "-x", "60", "-y", "60"});
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 20000 && !cancelled) {
            if (!matches(pid, path)) throw Error("Wallpaper Engine exited while opening the preview");
            s.window = FindWindowW(nullptr, title);
            if (s.owned() && IsWindowVisible(s.window)) break;
            QThread::msleep(40);
        }
        if (cancelled || !s.owned() || !IsWindowVisible(s.window))
            throw Error("Wallpaper Engine preview window unavailable or cancelled");
        QObject::connect(&s.stream, &QProcess::readyReadStandardOutput, &s.stream, [&s] { s.drain(); });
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
    // A stdio client may leave the synchronous pipe idle between requests.
    // WGC timestamps share the host QPC clock. Skip queued stale packets.
    const auto earliest = s.view ? qint64(0) : clockTicks() - 1500000;
    while (timer.elapsed() < timeoutMs && !cancelled) {
        if (!s.owned()) throw Error("Wallpaper Engine closed the preview window");
        s.drain();
        if (s.invalid) throw Error("Invalid client frame dimensions");
        if (!s.latest.isEmpty()) {
            auto packet = std::exchange(s.latest, {});
            const auto *header = packet.constData();
            s.lastTime = qFromLittleEndian<qint64>(header + 16);
            if (s.lastTime < earliest) continue;
            auto frame = decode(packet, int(qFromLittleEndian<quint64>(header)),
                                int(qFromLittleEndian<quint64>(header + 8)), s.lastTime,
                                qFromLittleEndian<quint64>(header + 24), ++s.serial);
            if (s.view) frame.meta.insert("aligned", s.align(frame.pixels.size()));
            return frame;
        }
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
