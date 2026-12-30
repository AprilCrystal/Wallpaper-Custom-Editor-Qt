// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "preview.h"
#include "project/wallpaper.h"
#include "seek.h"
#include "shaderdiagnostics.h"
#include "scene/properties.h"
#include "scene/assets.h"
#include <QJsonDocument>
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
#include <dwmapi.h>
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
    return result;
}

void control(const QString &exe, const QStringList &args, const QJsonObject &values = {})
{
    QProcess process;
    process.setWorkingDirectory(QFileInfo(exe).absolutePath());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    if (!values.isEmpty()) {
        // QProcess normally escapes JSON quotes. The player's RAW parser
        // expects intact JSON. There is no shell in this command path.
        const auto data=QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact));
        if (data.contains(")~END") || data.contains("RAW~(") || data.size()>16384)
            throw Error("Invalid native properties command");
        process.setNativeArguments("-properties RAW~("+data+")~END");
    }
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

QJsonObject NativePreview::checkPlayer(const QString &player)
{
#ifdef Q_OS_WIN
    const QFileInfo file(player);
    const auto name=file.fileName().toLower();
    if (!file.isAbsolute() || !file.isFile() || file.isSymLink() ||
        (name!="wallpaper32.exe" && name!="wallpaper64.exe"))
        throw Error("Select an installed wallpaper32.exe or wallpaper64.exe");
    const auto exe=file.canonicalFilePath();
    if (exe.isEmpty()) throw Error("Cannot resolve player path");
    QJsonObject result{{"selected",name},{"running",bool(runningPlayer(exe))}};
    if (!result.value("running").toBool()) {
        const QString other=name=="wallpaper32.exe" ? "wallpaper64.exe" : "wallpaper32.exe";
        const QFileInfo sibling(file.dir(),other);
        const auto path=sibling.canonicalFilePath();
        if (sibling.isFile() && !sibling.isSymLink() && !path.isEmpty() &&
            QFileInfo(path).absolutePath().compare(QFileInfo(exe).absolutePath(),Qt::CaseInsensitive)==0 &&
            runningPlayer(path)) result.insert("alternative",other);
    }
    return result;
#else
    throw Error("Native preview requires Windows");
#endif
}

bool NativeTarget::valid() const
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(handle);
    DWORD actual = 0;
    wchar_t title[128]{};
    return hwnd && pid && token.startsWith("WPE-Preview-") && IsWindow(hwnd) &&
           GetWindowThreadProcessId(hwnd, &actual) && actual == pid &&
           GetWindowTextW(hwnd, title, 128) && QString::fromWCharArray(title) == token &&
           matches(pid, executable);
#else
    return false;
#endif
}

struct NativePreview::Session {
#ifdef Q_OS_WIN
    QString exe, token;
    QJsonObject controls;
    std::unique_ptr<TimelineSeek> timeline;
    QJsonValue scene;
    quint64 assets=0;
    int updates=0;
    DWORD pid = 0;
    HWND window = nullptr;
    bool requested = false, standalone = false;
    std::unique_ptr<QTemporaryDir> scratch;
    QByteArray buffer, latest;
    qint64 serial = 0, lastTime = -1;
    QProcess stream;
    ShaderDiagnostics shaderErrors;
    bool invalid = false;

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

    NativeTarget target() const { return {quintptr(window), quint32(pid), token, exe}; }
    bool owned() const { return target().valid(); }
    bool active() const { return owned() && stream.state() == QProcess::Running; }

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

NativeTarget NativePreview::target() const
{
#ifdef Q_OS_WIN
    if (session && session->active()) return session->target();
#endif
    return {};
}

QJsonObject NativePreview::status() const
{
#ifdef Q_OS_WIN
    if (session) return {{"active", session->active()}, {"frame", session->serial},
                         {"windowName", session->token}, {"source", "Wallpaper Engine"},
                         {"propertyUpdates",session->updates},{"timelineSeek",bool(session->timeline)}};
#endif
    return {{"active", false}};
}

bool NativePreview::current(const scene::Document &doc) const
{
#ifdef Q_OS_WIN
    return session && !session->standalone && !session->timeline && session->active() && session->assets==doc.assetVersion() &&
           session->scene==doc.get({},"") && session->controls==doc.controls();
#else
    Q_UNUSED(doc);
    return false;
#endif
}

bool NativePreview::syncValues(const scene::Document &doc)
{
#ifdef Q_OS_WIN
    if (!session || session->standalone || session->timeline || !session->active() || cancelled) return false;
    auto &s=*session;
    if (s.assets!=doc.assetVersion() || s.scene!=doc.get({},"")) return false;
    const auto next=doc.controls();
    if (s.controls==next) return true;
    const auto delta=scene::liveDelta(s.controls,next);
    if (delta.isEmpty()) return false;
    PlayerCommand guard(s.pid);
    if (!s.active() || cancelled || !matches(s.pid,s.exe)) return false;
    control(s.exe,{"applyProperties","-location",s.token},delta);
    if (!s.active() || cancelled) return false;
    s.controls=next;
    ++s.updates;
    return true;
#else
    Q_UNUSED(doc);
    return false;
#endif
}

QJsonObject NativePreview::focus()
{
#ifdef Q_OS_WIN
    if (session && session->active()) {
        auto &s = *session;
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
                                 const QString &scratchRoot, bool borderless)
{
    return startSession(&doc,player,size,scratchRoot,borderless,nullptr);
}

QJsonObject NativePreview::startWallpaper(const project::Wallpaper &wallpaper,const QString &player,
                                          QSize size,const QString &scratchRoot)
{
    if (session) throw Error("Stop the active player session before previewing this wallpaper");
    return startSession(nullptr,player,size,scratchRoot,false,[&](const QTemporaryDir &dir) {
        wallpaper.previewProject(dir.filePath("project"));
    });
}

QJsonObject NativePreview::startSession(scene::Document *doc,const QString &player,QSize size,
                                        const QString &scratchRoot,bool borderless,
                                        const std::function<void(const QTemporaryDir &)> &prepare)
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
    // Check before any open, including script sampling and timeline seeks.
    // Missing particle JSON has caused a real player crash. Resolve only the
    // indexed snapshot and the assets adjacent to the selected executable.
    if (!doc && !prepare) throw Error("Missing preview document");
    if (doc) {
        const auto assets=QFileInfo(path).dir().filePath("assets");
        scene::AssetCatalog catalog(*doc,QFileInfo(assets).isDir() ? assets : QString());
        catalog.requireNativeParticles();
        catalog.requireNativeRigs();
    }
    const auto pid = runningPlayer(path);
    if (!pid) {
        const auto other=checkPlayer(path).value("alternative").toString();
        throw Error(other.isEmpty() ? "Start "+file+" in the selected directory before previewing"
                                     : file+" is not running. Select "+other+" in the same directory");
    }
    stop();
    cancelled = false;
    session = std::make_unique<Session>();
    Session &s = *session;
    s.exe = path;
    s.pid = pid;
    s.token = "WPE-Preview-" + QUuid::createUuid().toString(QUuid::Id128);
    const auto title = reinterpret_cast<LPCWSTR>(s.token.utf16());
    try {
        if (FindWindowW(nullptr, title)) throw Error("Native window name collision");
        const auto parent = scratchRoot.isEmpty() ? QDir::tempPath() : scratchRoot;
        s.scratch = std::make_unique<QTemporaryDir>(QDir(parent).filePath("wpe-native-XXXXXX"));
        if (!s.scratch->isValid()) throw Error(s.scratch->errorString());
        const auto project = s.scratch->filePath("project");
        if (prepare) prepare(*s.scratch);
        else doc->exportProject(project, "packed", "WPE Preview");
        s.standalone=!doc;
        if (doc) {
            s.scene=doc->get({},"");
            s.controls=doc->controls();
            s.assets=doc->assetVersion();
        }
        PlayerCommand guard(pid);
        if (cancelled || !matches(pid, path)) throw Error("Native preview cancelled or player exited");
        s.requested = true;
        // Isolated regression probes request a background window, without touching
        // the user's editor, wallpaper settings, pointer or desktop geometry.
        const bool unattended=prepare || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1;
        const int x=unattended ? GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN)+32 : 60;
        QStringList args{"openWallpaper", "-file", QDir::toNativeSeparators(project + "/project.json"),
                       "-playInWindow", s.token, "-width", QString::number(size.width()),
                       "-height", QString::number(size.height()), "-x", QString::number(x), "-y", "60"};
        if (borderless) args << "-borderless" << "true";
        if (!prepare) s.shaderErrors.arm(s.scene,QFileInfo(path).dir().filePath("log.txt"));
        control(path, args);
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
        if (unattended && s.owned()) {
            SetWindowPos(s.window,HWND_BOTTOM,x,60,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
            if (prepare && s.owned()) {
                // Keep the requested client size. Only opt this temporary window
                // out of Windows 11's rounded corners. Older compositors ignore it.
                const DWORD corners=DWMWCP_DONOTROUND;
                DwmSetWindowAttribute(s.window,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners));
            }
        }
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
    Q_UNUSED(doc) Q_UNUSED(player) Q_UNUSED(size) Q_UNUSED(scratchRoot) Q_UNUSED(borderless) Q_UNUSED(prepare)
    throw Error("Native Wallpaper Engine preview requires Windows");
#endif
}

Preview NativePreview::seek(scene::Document &doc,const QString &player,const QJsonObject &request,
                            const QString &scratchRoot)
{
#ifdef Q_OS_WIN
    if (!request.value("trusted").toBool()) throw Error("Only seek explicitly trusted scenes with trusted=true");
    if (session && !session->timeline && session->active())
        throw Error("Stop normal playback before seeking an animation");
    QElapsedTimer elapsed;
    elapsed.start();
    const bool reuse=session && session->timeline && session->active() && !cancelled &&
        session->exe==QFileInfo(player).canonicalFilePath() && session->assets==doc.assetVersion() &&
        session->scene==doc.get({},"") && session->controls==doc.controls() && session->timeline->matches(request);
    try {
        if (!reuse) {
            auto seek=std::make_unique<TimelineSeek>(doc,request);
            startSession(&doc,player,seek->size(),scratchRoot,false,[&](const QTemporaryDir &dir){
                seek->publish(doc,dir);
            });
            session->timeline=std::move(seek);
        }
        auto &s=*session;
        auto &track=*s.timeline;
        auto send=[&](const QJsonObject &values) {
            PlayerCommand guard(s.pid);
            if (cancelled || !s.active() || !matches(s.pid,s.exe)) throw Error("Seek cancelled or player unavailable");
            control(s.exe,{"applyProperties","-location",s.token},values);
            ++s.updates;
        };
        if (reuse) send(track.requestFrame(request));
        QElapsedTimer wait;
        wait.start();
        bool received=false,matchedSize=false;
        int clean=0,markers=0;
        QSize actual;
        while (!cancelled && wait.elapsed()<9000) {
            auto captured=frame(received ? 2400 : 6000);
            actual=captured.pixels.size();
            if (actual!=track.size()) continue;
            matchedSize=true;
            const auto mask=track.receiptMask(captured.pixels);
            markers|=mask;
            if (!received && mask==7) {
                received=true;
                send(track.hideReceipt());
                continue;
            }
            if (!received) continue;
            clean=mask==0 ? clean+1 : 0;
            if (clean<2) continue;
            auto &data=captured.meta;
            data.insert("timeline",track.description());
            data.insert("reusedWindow",reuse);
            data.insert("windowName",s.token);
            data.insert("elapsedMs",elapsed.elapsed());
            if (!request.value("keepOpen").toBool()) stop();
            return captured;
        }
        if (!matchedSize && !cancelled)
            throw Error(QString("Timeline client was %1x%2, expected %3x%4").arg(actual.width()).arg(actual.height())
                        .arg(track.size().width()).arg(track.size().height()));
        throw Error(cancelled ? "Seek cancelled" : received ? "Could not clear the native frame markers"
               : markers ? "Partial timeline receipt. Check camera, postprocessing and occlusion"
               : "The player did not confirm this animation frame. Check animation, camera, scripts and postprocessing");
    } catch (...) {
        if (session && session->timeline) stop();
        throw;
    }
#else
    Q_UNUSED(doc) Q_UNUSED(player) Q_UNUSED(request) Q_UNUSED(scratchRoot)
    throw Error("Native timeline preview requires Windows");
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
    const auto earliest = clockTicks() - 1500000;
    while ((timeoutMs == 0 || timer.elapsed() < timeoutMs) && !cancelled) {
        if (!s.owned()) throw Error("Wallpaper Engine closed the preview window");
        s.drain();
        if (s.invalid) throw Error("Invalid client frame dimensions");
        if (!s.latest.isEmpty()) {
            const auto failure=s.shaderErrors.error();
            if (!failure.isEmpty()) throw Error(failure);
            auto packet = std::exchange(s.latest, {});
            const auto *header = packet.constData();
            s.lastTime = qFromLittleEndian<qint64>(header + 16);
            if (s.lastTime < earliest) continue;
            auto frame = decode(packet, int(qFromLittleEndian<quint64>(header)),
                                int(qFromLittleEndian<quint64>(header + 8)), s.lastTime,
                                qFromLittleEndian<quint64>(header + 24), ++s.serial);
            return frame;
        }
        if (s.stream.state() == QProcess::NotRunning)
            throw Error(QString("Native frame capture exited (%1) %2")
                .arg(s.stream.exitCode()).arg(QString::fromUtf8(s.stream.readAllStandardError()).left(256)));
        if (!timeoutMs) return {};
        s.stream.waitForReadyRead(qBound(1, timeoutMs - int(timer.elapsed()), 100));
    }
    throw Error(cancelled ? "Preview cancelled" : "Timed out waiting for a native frame");
#else
    Q_UNUSED(timeoutMs)
    throw Error("Native Wallpaper Engine preview requires Windows");
#endif
}
} // namespace wpe
