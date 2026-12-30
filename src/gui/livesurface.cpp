// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "livesurface.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QWheelEvent>
#include <QtMath>
#include <cmath>
#include <utility>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace wpe::gui {
bool showIsolatedHost(QWidget &host)
{
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")!=1) return false;
    host.setAttribute(Qt::WA_ShowWithoutActivating);
    host.setWindowFlags(host.windowFlags()|Qt::Tool|Qt::WindowDoesNotAcceptFocus);
    const int boundary=GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int x=boundary+128;
    host.move(qCeil(x/host.devicePixelRatioF()),60);
    auto hwnd=reinterpret_cast<HWND>(host.winId());
    const auto place=[&] {
        return SetWindowPos(hwnd,HWND_BOTTOM,x,60,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
    };
    if (!place()) throw pkg::Error("Could not position isolated viewport");
    host.show();
    RECT box{};
    if (!place() || !GetWindowRect(hwnd,&box) || box.left<boundary) {
        host.hide();
        throw pkg::Error("Could not isolate the viewport outside the desktop");
    }
    return true;
#else
    Q_UNUSED(host);
    return false;
#endif
}

void Viewport::fit(QSize viewport)
{
    area = viewport;
    zoom = 1;
    if (scene.isEmpty() || area.isEmpty()) { content = {}; return; }
    const auto size = scene.scaled(area.boundedTo({1920,1080}), Qt::KeepAspectRatio);
    content = QRect({(area.width()-size.width())/2, (area.height()-size.height())/2}, size);
}

void Viewport::setZoom(double factor, QPoint point)
{
    if (content.isEmpty() || !std::isfinite(factor)) return;
    const auto base = scene.scaled(area.boundedTo({1920,1080}), Qt::KeepAspectRatio);
    const auto before = point - content.topLeft();
    const double limit = 3072. / qMax(base.width(), base.height());
    const double minimum = qMin(1., qMax(160. / base.width(), 90. / base.height()));
    zoom = qBound(qMax(.25, minimum), factor, qMin(4., limit));
    const QSize size = base * zoom;
    auto position = [&](int anchor, int last, int oldLength, int length, int view) {
        const int start = anchor - qRound(double(last) * length / oldLength);
        // Keep the point stable, while keeping the scaled scene reachable.
        const int edge = std::min({32,view/2,length/2});
        return qBound(edge-length,start,view-edge);
    };
    content = QRect({position(point.x(), before.x(), content.width(), size.width(), area.width()),
                     position(point.y(), before.y(), content.height(), size.height(), area.height())}, size);
}

void Viewport::pan(QPoint shift)
{
    if (content.isEmpty()) return;
    const auto edge = QSize(48,48).boundedTo(area/2).boundedTo(content.size()/2);
    const auto next = content.topLeft()+shift;
    content.moveTo(qBound(edge.width()-content.width(),next.x(),area.width()-edge.width()),
                   qBound(edge.height()-content.height(),next.y(),area.height()-edge.height()));
}

void Viewport::wheel(int angle, Qt::KeyboardModifiers modifiers, QPoint point, double ratio)
{
    if (modifiers.testFlag(Qt::ControlModifier)) setZoom(zoom*std::pow(1.2,angle/120.),point);
    else {
        const int pixels=qRound(angle*.4*ratio);
        pan(modifiers.testFlag(Qt::AltModifier) ? QPoint(pixels,0) : QPoint(0,pixels));
    }
}

QPointF Viewport::map(QPointF point) const
{
    if (content.isEmpty()) return {};
    const auto delta = point - content.topLeft();
    return {delta.x() * scene.width()/content.width(), delta.y() * scene.height()/content.height()};
}

#ifdef Q_OS_WIN
namespace {
qint64 ticks()
{
    LARGE_INTEGER qpc{}, freq{};
    QueryPerformanceCounter(&qpc);
    QueryPerformanceFrequency(&freq);
    return qint64(qpc.QuadPart * 1e7 / freq.QuadPart);
}

QRect client(HWND hwnd)
{
    RECT r{};
    POINT p{};
    if (!GetClientRect(hwnd, &r) || !ClientToScreen(hwnd, &p)) return {};
    return {p.x,p.y,r.right,r.bottom};
}

QRect outer(HWND hwnd)
{
    RECT r{};
    if (!GetWindowRect(hwnd, &r)) return {};
    return {r.left,r.top,r.right-r.left,r.bottom-r.top};
}

HWND hit(QPoint pt)
{
    return GetAncestor(WindowFromPoint({pt.x(),pt.y()}), GA_ROOT);
}

int hits(const QRect &r, HWND target)
{
    int count = 0;
    for (int x : {r.left()+8, r.center().x(), r.right()-8})
        for (int y : {r.top()+8, r.center().y(), r.bottom()-8})
            count += hit({x,y}) == target;
    return count;
}

HRGN region(QRect r)
{
    return CreateRectRgn(r.left(), r.top(), r.right()+1, r.bottom()+1);
}

// SetWindowRgn transfers ownership on success only.
bool install(HWND hwnd, HRGN mask)
{
    if (mask && SetWindowRgn(hwnd, mask, TRUE)) return true;
    if (mask) DeleteObject(mask);
    return false;
}

bool dragging()
{
    return GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0 ||
           GetAsyncKeyState(VK_MBUTTON) < 0;
}
} // namespace
#endif

struct LiveSurface::Bridge {
    NativeTarget target;
    bool open = false, registered = false, busy = false, aligned = false;
    std::optional<QPoint> right;
    QRect placed, visible;
    qint64 after = 0;
    int clicks = 0, drags = 0;
    QJsonObject lastClick, lastDrag;
#ifdef Q_OS_WIN
    HWND root = nullptr, player = nullptr, view = nullptr, guard = nullptr;
    QWidget shield{nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus |
                             Qt::NoDropShadowWindowHint};
    HRGN saved = nullptr;
    bool clipping = false, sizing = false;
    std::optional<QPoint> pressed;
    qint64 retry = 0, transfer = 0;

    Bridge()
    {
        shield.setAttribute(Qt::WA_ShowWithoutActivating);
        shield.setStyleSheet("background:#202326");
    }

    void listen(bool enable)
    {
        if (enable == registered) return;
        // Never take another Qt component's mouse registration.
        UINT count = 0;
        if (GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE)) != 0) return;
        std::vector<RAWINPUTDEVICE> list(count);
        if (count && GetRegisteredRawInputDevices(list.data(), &count, sizeof(RAWINPUTDEVICE)) == UINT(-1)) return;
        for (const auto &d : list) {
            if (d.usUsagePage != 1 || (d.usUsage != 2 && d.usUsage != 0)) continue;
            if (enable) return;
            if (d.hwndTarget != root) { registered = false; return; }
        }
        RAWINPUTDEVICE mouse{1, 2, DWORD(enable ? RIDEV_INPUTSINK : RIDEV_REMOVE), enable ? root : nullptr};
        if (RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) registered = enable;
    }

    bool foreground() const
    {
        auto fg = GetForegroundWindow();
        return (fg == root || fg == player) && !QApplication::activePopupWidget() &&
               !QApplication::activeModalWidget() && !sizing && !IsIconic(root);
    }

    // While Windows transfers first-click activation between processes,
    // GetForegroundWindow can briefly return NULL. Preserve the existing
    // guarded opening only during a press, never create one in this state.
    bool transferring()
    {
        if (!open || GetForegroundWindow() || (!transfer && !dragging()) || sizing ||
            QApplication::activePopupWidget() || QApplication::activeModalWidget()) {
            transfer = 0;
            return false;
        }
        if (!transfer) transfer = ticks();
        return ticks() - transfer < 1500000;
    }

    void cover()
    {
        listen(false);
        transfer = 0;
        pressed.reset();
        if (!open) return;
        open = false;
        if (IsWindow(root)) {
            if (!SetWindowRgn(root, saved, TRUE)) {
                if (saved) DeleteObject(saved);
                SetWindowRgn(root, nullptr, TRUE);
            }
        } else if (saved) DeleteObject(saved);
        saved = nullptr;
        ShowWindow(guard, SW_HIDE);
    }

    void park()
    {
        cover();
        if (target.valid() && !placed.isEmpty())
            SetWindowPos(player, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    bool reveal()
    {
        const auto host = outer(root);
        if (host.isEmpty() || !host.contains(visible) || !target.valid()) return false;
        // Any failure before cutting out the Qt region leaves a solid Qt client.
        guard = reinterpret_cast<HWND>(shield.winId());
        if (!SetWindowPos(guard, root, visible.x(), visible.y(), visible.width(), visible.height(),
                          SWP_NOACTIVATE | SWP_SHOWWINDOW) || client(guard) != visible ||
            (GetWindowLongW(guard, GWL_EXSTYLE) & WS_EX_TRANSPARENT) ||
            !SetWindowPos(player, root, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) ||
            !target.valid() || client(player) != placed || !foreground()) {
            ShowWindow(guard, SW_HIDE);
            return false;
        }
        saved = CreateRectRgn(0,0,0,0);
        if (!saved) { ShowWindow(guard, SW_HIDE); return false; }
        if (GetWindowRgn(root, saved) == ERROR) { DeleteObject(saved); saved = nullptr; }
        HRGN mask = region(QRect(QPoint(), host.size()));
        HRGN slot = region(visible.translated(-host.topLeft()));
        bool ok = mask && slot && (!saved || CombineRgn(mask,saved,nullptr,RGN_COPY) != ERROR) &&
                  CombineRgn(mask,mask,slot,RGN_DIFF) != ERROR;
        if (slot) DeleteObject(slot);
        if (ok) ok = install(root, mask);
        else if (mask) DeleteObject(mask);
        if (!ok) {
            if (saved) DeleteObject(saved);
            saved = nullptr;
            ShowWindow(guard, SW_HIDE);
            return false;
        }
        open = true;
        if (!target.valid() || hits(visible,player) != 9) { cover(); return false; }
        listen(true);
        return true;
    }

    bool locate(const QRect &wanted, const QRect &clip)
    {
        if (!target.valid()) return false;
        park();
        aligned = false;
        // Limit the borderless HWND itself to the visible part. If the player
        // is subsequently activated, it cannot cover the toolbar or docks.
        if (clipping && !SetWindowRgn(player, nullptr, TRUE)) return false;
        clipping = false;
        if (!SetWindowPos(player, HWND_BOTTOM, wanted.x(), wanted.y(), wanted.width(), wanted.height(),
                          SWP_NOACTIVATE) || !target.valid()) return false;
        if (clip != wanted) {
            if (!install(player, region(clip.translated(-wanted.topLeft())))) return false;
            clipping = true;
        }
        if (client(player) != wanted || outer(player) != wanted) return false;
        placed = wanted;
        visible = clip;
        after = ticks();
        return true;
    }

    void update(Viewport &mapping, QSize frame, qint64 timestamp, bool editing)
    {
        if (busy) return;
        QScopedValueRollback block(busy, true);
        const auto area = client(view);
        if (!target.valid() || area.isEmpty() || !IsWindowVisible(view) || IsIconic(root) ||
            IsIconic(player) || !IsWindowVisible(player) || sizing) {
            if (open) park();
            aligned = false;
            return;
        }
        if (mapping.area != area.size()) {
            const auto factor = mapping.zoom;
            mapping.fit(area.size());
            if (factor != 1) mapping.setZoom(factor,mapping.content.center());
        }
        if (right) {
            POINT p{};
            if (GetAsyncKeyState(VK_RBUTTON)>=0 || (!foreground() && !transferring()) || editing || !GetCursorPos(&p)) right.reset();
            else {
                const QPoint pos(p.x,p.y);
                if (!area.contains(pos) || (hit(pos)!=root && hit(pos)!=player)) right.reset();
                else {
                    mapping.pan(pos-*right);
                    right=pos;
                }
            }
        }
        const auto wanted = mapping.content.translated(area.topLeft());
        const auto clip = area.intersected(wanted);
        if (clip.width() < 32 || clip.height() < 32) { park(); aligned = false; return; }
        if (wanted != placed || clip != visible || client(player) != wanted || outer(player) != wanted) {
            locate(wanted, clip);
            return;
        }
        aligned = timestamp > after && frame == wanted.size() && ticks() - timestamp < 15000000;
        const bool active = foreground();
        if (active) transfer = 0;
        if (!aligned || editing || (!active && !transferring())) {
            if (open) park();
            return;
        }
        if (open) {
            if (!IsWindowVisible(guard) || client(guard) != clip || hits(clip, player) != 9) {
                park();
                retry = ticks() + 2000000;
            }
        } else if (!dragging() && ticks() > retry) {
            if (!reveal()) retry = ticks() + 2000000;
        }
    }
#endif
};

LiveSurface::LiveSurface(QWidget *parent) : QWidget(parent)
{
    setObjectName("nativeSurface");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Wallpaper Engine 原生画布"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    watch.setInterval(24);
    connect(&watch, &QTimer::timeout, this, &LiveSurface::sync);
}

LiveSurface::~LiveSurface() { detach(); }

void LiveSurface::attach(NativeTarget target, QSize scene, bool edit)
{
    detach();
    if (!target.valid()) throw pkg::Error("Native window unavailable");
    bridge = std::make_unique<Bridge>();
    auto &b = *bridge;
    b.target = std::move(target);
    editMode = edit;
    if (scene.isEmpty()) throw pkg::Error("Cannot preview an empty scene extent");
    if (edit) setFocus();
    geometry.scene = scene;
    guides.scene = scene;
#ifdef Q_OS_WIN
    b.root = reinterpret_cast<HWND>(window()->winId());
    b.view = reinterpret_cast<HWND>(winId());
    b.player = reinterpret_cast<HWND>(b.target.handle);
    geometry.fit(client(b.view).size());
    if (GetForegroundWindow()==b.player && qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")!=1)
        SetForegroundWindow(b.root);
    qApp->installNativeEventFilter(this);
#endif
    watch.start();
    sync();
}

void LiveSurface::detach()
{
    watch.stop();
    if (bridge) {
        qApp->removeNativeEventFilter(this);
#ifdef Q_OS_WIN
        bridge->park();
        if (bridge->clipping && bridge->target.valid())
            SetWindowRgn(bridge->player, nullptr, TRUE);
#endif
        bridge.reset();
    }
    frame = {};
    timestamp = 0;
    moving = false;
    setSelection(nullptr);
    extra.clear();
    rightDrag.reset();
    unsetCursor();
    setProperty("nativeAligned", false);
    setProperty("nativeDirect", false);
    update();
}

void LiveSurface::present(const Preview &preview)
{
    frame = preview.pixels;
    timestamp = preview.meta.value("timestamp100ns").toInteger();
    sync();
    update();
}

void LiveSurface::setEditing(bool edit)
{
    cancelGesture();
    editMode = edit;
    if (edit) setFocus();
    rightDrag.reset();
    moving = false;
    delta = {};
    sync();
    notify();
}

void LiveSurface::setSelection(const Layer *layer)
{
    cancelGesture();
    active.reset();
    if (layer && !layer->locked) { active=*layer; draft=layer->pose; }
    setHitTransform({});
}

void LiveSurface::setHitTransform(const QTransform &map)
{
    hitTransform=map.isInvertible() ? map : QTransform{};
    selection=active && !active->rect.isEmpty()
        ? (active->imageMatrix()*hitTransform).map(QPolygonF(active->rect)) : QPolygonF{};
    update();
}

bool LiveSurface::cancelGesture()
{
    if (!moving) return false;
    moving=false;
    grip=Grip::None;
    delta={};
    if (active) draft=active->pose;
    unsetCursor();
    update();
    return true;
}

// Handle positions are in physical viewport pixels. Rotation and scaling are
// measured in the layer parent's space, including reflected/nonuniform parents.
QPolygonF LiveSurface::handles() const
{
    if (!editMode || !active || selection.isEmpty() || !extra.isEmpty() || !active->visible ||
        !active->world.isInvertible() || geometry.scene.isEmpty() || geometry.content.isEmpty()) return {};
    const auto matrix=QTransform::fromScale(1,-1)*draft.matrix()*active->parent;
    auto points=matrix.map(QPolygonF(active->rect)).mid(0,4);
    for (auto &pt : points) {
        pt=hitTransform.map(pt)+delta;
        pt=QPointF(pt.x()*geometry.content.width()/geometry.scene.width(),
                   pt.y()*geometry.content.height()/geometry.scene.height())+geometry.content.topLeft();
    }
    const auto middle=(points[0]+points[1])/2;
    QLineF stem((points[0]+points[2])/2,middle);
    if (stem.length()<.01) return {};
    const double reach=24*devicePixelRatioF();
    stem.setLength(stem.length()+reach);
    auto knob=stem.p2();
    if (!QRectF(QPointF(),geometry.area).adjusted(7,7,-7,-7).contains(knob))
        knob=middle*2-knob;
    points<<middle<<knob;
    return points;
}

LiveSurface::Grip LiveSurface::gripAt(QPointF point) const
{
    const auto h=handles();
    if (h.isEmpty()) return Grip::None;
    const auto radius=9*devicePixelRatioF();
    if (QLineF(point,h[5]).length()<=radius) return Grip::Rotate;
    for (int i=0;i<4;++i)
        if (QLineF(point,h[i]).length()<=radius) return Grip::Scale;
    return Grip::None;
}

QJsonObject LiveSurface::transformAt(QPointF point)
{
    if (!active || grip==Grip::None) return {};
    draft=active->pose;
    const auto anchor=active->anchor();
    const auto base=hitTransform.inverted();
    const auto a=active->localDelta(base.map(start)-anchor), b=active->localDelta(base.map(point)-anchor);
    if (QLineF({},a).length()<.001 || QLineF(start,point).length()<.01) return {};
    if (grip==Grip::Scale) {
        const auto factor=qBound(.001,QLineF({},b).length()/QLineF({},a).length(),1000.);
        draft.sx*=factor;
        draft.sy*=factor;
        return {{"scaleX",draft.sx},{"scaleY",draft.sy}};
    }
    if (QLineF({},b).length()<.001) return {};
    draft.rotation+=qRadiansToDegrees(std::atan2(a.x()*b.y()-a.y()*b.x(),QPointF::dotProduct(a,b)));
    return {{"rotation",draft.rotation}};
}

void LiveSurface::zoomTo(double factor, QPoint anchor)
{
    if (!bridge || moving || geometry.content.isEmpty()) return;
#ifdef Q_OS_WIN
    if (bridge->open && dragging()) return;
#endif
    if (!geometry.visible().contains(anchor)) anchor = geometry.visible().center();
    geometry.setZoom(factor, anchor);
    sync();
    notify();
}

void LiveSurface::pan(QPoint offset)
{
    if (!bridge || moving) return;
    geometry.pan(offset);
    sync();
    notify();
}

void LiveSurface::resetZoom()
{
    if (!bridge || moving) return;
    geometry.fit(geometry.area);
    sync();
    notify();
}

void LiveSurface::restore(const Viewport &saved)
{
    if (!bridge || saved.scene != geometry.scene) return;
    if (saved.area == geometry.area) geometry = saved;
    else geometry.setZoom(saved.zoom, geometry.content.center());
    sync();
    notify();
}

NativeTarget LiveSurface::target() const { return bridge ? bridge->target : NativeTarget{}; }
bool LiveSurface::direct() const { return bridge && bridge->open && bridge->aligned; }

QJsonObject LiveSurface::state() const
{
    auto rect = [](QRect r) {
        return QJsonObject{{"x", r.x()}, {"y", r.y()}, {"width", r.width()}, {"height", r.height()}};
    };
    const auto *b = bridge.get();
    QJsonObject data{{"mode",editMode ? "edit" : "interact"}, {"direct",direct()},
        {"aligned", b && b->aligned}, {"wheel", b && (b->registered || editMode)},
        {"zoom", geometry.zoom}, {"client", rect(geometry.content)}, {"visible", rect(geometry.visible())}};
    if (b) {
        data.insert("clicks", b->clicks);
        data.insert("drags", b->drags);
        data.insert("lastClick", b->lastClick);
        data.insert("lastDrag", b->lastDrag);
    }
    return data;
}

void LiveSurface::notify()
{
    setProperty("nativeAligned", bridge && bridge->aligned);
    setProperty("nativeDirect", direct());
    setProperty("nativeZoom", geometry.zoom);
    if (changed) changed();
    update();
}

void LiveSurface::sync()
{
#ifdef Q_OS_WIN
    if (!bridge || bridge->busy) return;
    const auto previous = geometry.content;
    bridge->update(geometry, frame.size(), timestamp, editMode);
    if (previous != geometry.content || property("nativeAligned").toBool() != bridge->aligned ||
        property("nativeDirect").toBool() != direct()) notify();
#endif
}

void LiveSurface::hideEvent(QHideEvent *event)
{
#ifdef Q_OS_WIN
    if (bridge) bridge->park();
#endif
    QWidget::hideEvent(event);
}

bool LiveSurface::nativeEventFilter(const QByteArray &, void *message, qintptr *)
{
#ifdef Q_OS_WIN
    if (!bridge || bridge->busy) return false;
    auto &b = *bridge;
    auto *msg = static_cast<MSG *>(message);
    if (msg->hwnd != b.root && msg->hwnd != b.view) return false;
    if (msg->message == WM_ENTERSIZEMOVE) b.sizing = true;
    if (msg->message == WM_EXITSIZEMOVE) b.sizing = false;
    if (msg->message == WM_ENTERSIZEMOVE || msg->message == WM_DPICHANGED ||
        (msg->message == WM_SHOWWINDOW && !msg->wParam) ||
        (msg->message == WM_WINDOWPOSCHANGING &&
            (~reinterpret_cast<WINDOWPOS *>(msg->lParam)->flags & (SWP_NOMOVE | SWP_NOSIZE)))) {
        QScopedValueRollback block(b.busy, true);
        if (b.open) b.park();
    }
    if (msg->message != WM_INPUT || !b.open || !b.registered || (!b.foreground() && !b.transferring())) return false;
    POINT mouse{};
    if (!GetCursorPos(&mouse)) return false;
    const QPoint point(mouse.x, mouse.y);
    if (!b.visible.contains(point) || hit(point) != b.player || !b.target.valid()) {
        b.pressed.reset();
        return false;
    }
    RAWINPUT data{};
    UINT size = sizeof(data);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT, &data, &size,
                        sizeof(RAWINPUTHEADER)) != sizeof(data) || data.header.dwType != RIM_TYPEMOUSE)
        return false;
    const auto flags = data.data.mouse.usButtonFlags;
    if ((flags & RI_MOUSE_RIGHT_BUTTON_DOWN) && !b.pressed) b.right=point;
    if (flags & RI_MOUSE_RIGHT_BUTTON_UP) b.right.reset();
    if (flags & RI_MOUSE_LEFT_BUTTON_DOWN) b.pressed = point - b.placed.topLeft();
    if ((flags & RI_MOUSE_LEFT_BUTTON_UP) && b.pressed) {
        const auto start = *std::exchange(b.pressed, std::nullopt);
        const auto end = point - b.placed.topLeft();
        if ((end-start).manhattanLength() < 4) {
            ++b.clicks;
            b.lastClick = {{"x",end.x()},{"y",end.y()}};
        } else {
            ++b.drags;
            b.lastDrag = {{"x",start.x()},{"y",start.y()},{"toX",end.x()},{"toY",end.y()}};
        }
    }
    if ((flags & RI_MOUSE_WHEEL) && !dragging()) {
        Qt::KeyboardModifiers mods;
        if (GetAsyncKeyState(VK_CONTROL)<0) mods |= Qt::ControlModifier;
        if (GetAsyncKeyState(VK_MENU)<0) mods |= Qt::AltModifier;
        geometry.wheel(static_cast<SHORT>(data.data.mouse.usButtonData),mods,
                       point-client(b.view).topLeft(),devicePixelRatioF());
        // Do not report the new view as directly interactive until the HWND catches up.
        b.aligned = false;
        // Finish raw input dispatch before changing native regions.
        QTimer::singleShot(0,this,[this]{ sync(); notify(); });
    }
#else
    Q_UNUSED(message)
#endif
    // Allow DefWindowProc to release WM_INPUT, and normal input to reach the player.
    return false;
}

void LiveSurface::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), backdrop);
    if (frame.isNull()) {
        p.setPen(palette().windowText().color());
        p.drawText(rect(), Qt::AlignCenter, tr("正在连接 Wallpaper Engine…"));
        return;
    }
    const auto ratio = devicePixelRatioF();
    p.scale(1. / ratio, 1. / ratio);
    p.setRenderHint(QPainter::SmoothPixmapTransform, frame.size() != geometry.content.size());
    p.drawImage(geometry.content, frame);
    if (!editMode || geometry.scene.isEmpty()) return;
    guides.paint(p,geometry.content,ratio,moving && grip==Grip::None ? &guideMove : nullptr);
    if (selection.isEmpty()) return;
    auto draw = [&](const QPolygonF &shape) {
        QPolygonF polygon;
        for (auto point : shape) {
            point += delta;
            polygon << QPointF(point.x() * geometry.content.width()/geometry.scene.width(),
                               point.y() * geometry.content.height()/geometry.scene.height()) + geometry.content.topLeft();
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(0, 24, 44, 160), ratio*3));
        p.drawPolygon(polygon);
        p.setPen(QPen(QColor("#9ad1ff"), ratio*1.5));
        p.drawPolygon(polygon);
        p.setBrush(Qt::white);
        for (const auto &point : polygon) p.drawEllipse(point, ratio*3, ratio*3);
    };
    for (const auto &shape : extra) { p.setBrush(Qt::NoBrush); draw(shape); }
    p.setBrush(Qt::NoBrush);
    const auto h=handles();
    if (h.isEmpty()) { draw(selection); return; }
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto &pen : {QPen(QColor(255,255,255,220),ratio*3),QPen(QColor("#326eae"),ratio*1.5)}) {
        p.setPen(pen);
        p.drawPolygon(h.constData(),4);
        p.drawLine(h[4],h[5]);
    }
    p.setBrush(Qt::white);
    for (int i=0;i<4;++i) p.drawRect(QRectF(h[i]-QPointF(4,4)*ratio,QSizeF(8,8)*ratio));
    p.drawEllipse(h[5],5*ratio,5*ratio);
}

void LiveSurface::mousePressEvent(QMouseEvent *event)
{
    if (!bridge || moving || rightDrag || adjusting) return;
    if (event->button()==Qt::RightButton) {
        rightDrag=(event->position()*devicePixelRatioF()).toPoint();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (!editMode || !bridge->aligned || event->button()!=Qt::LeftButton) return;
    const auto position = event->position() * devicePixelRatioF();
    const bool toggle=event->modifiers().testFlag(Qt::ControlModifier);
    if (event->modifiers()==Qt::ShiftModifier && listHits && geometry.visible().contains(position.toPoint())) {
        listHits(geometry.map(position),event->globalPosition().toPoint());
        return;
    }
    grip=toggle ? Grip::None : gripAt(position);
    if (grip==Grip::None && !geometry.visible().contains(position.toPoint())) return;
    start = geometry.map(position);
    delta = {};
    guideMove = {};
    if (grip!=Grip::None) { moving=true; return; }
    if (pick) pick(start,toggle);
    if (toggle) return;
    moving = active.has_value();
}

void LiveSurface::mouseMoveEvent(QMouseEvent *event)
{
    if (rightDrag) {
        const auto point=(event->position()*devicePixelRatioF()).toPoint();
        pan(point-*rightDrag);
        rightDrag=point;
        return;
    }
    if (!moving && editMode) {
        const auto handle=gripAt(event->position()*devicePixelRatioF());
        setCursor(handle==Grip::Rotate ? Qt::CrossCursor : handle==Grip::Scale ? Qt::SizeFDiagCursor : Qt::ArrowCursor);
    }
    if (moving && grip!=Grip::None) {
        transformAt(geometry.map(event->position()*devicePixelRatioF()));
        update();
    } else if (moving) {
        guideMove = guides.move(geometry.map(event->position() * devicePixelRatioF()) - start,viewScale());
        delta = guideMove.delta;
        update();
    }
}

void LiveSurface::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button()==Qt::RightButton) { rightDrag.reset(); unsetCursor(); return; }
    if (!moving || event->button() != Qt::LeftButton) return;
    if (grip!=Grip::None) {
        const auto fields=transformAt(geometry.map(event->position()*devicePixelRatioF()));
        cancelGesture();
        if (!fields.isEmpty() && transformLayer) transformLayer(fields);
        return;
    }
    moving = false;
    const auto motion = guides.move(geometry.map(event->position() * devicePixelRatioF()) - start,viewScale()).delta;
    delta = {};
    if (moveBy && motion.manhattanLength() > .01) moveBy(motion);
    update();
}

void LiveSurface::wheelEvent(QWheelEvent *event)
{
    if (moving || rightDrag || !bridge || direct()) return;
    auto point=(event->position()*devicePixelRatioF()).toPoint();
    if (!geometry.visible().contains(point)) point=geometry.visible().center();
    geometry.wheel(event->angleDelta().y(),event->modifiers(),point,devicePixelRatioF());
    sync();
    notify();
    event->accept();
}

void LiveSurface::keyPressEvent(QKeyEvent *e)
{
    if (e->key()==Qt::Key_Escape && cancelGesture()) return;
    if (editMode && !moving && !rightDrag && active && moveBy && bridge && bridge->aligned) {
        const int dx=(e->key()==Qt::Key_Right)-(e->key()==Qt::Key_Left);
        const int dy=(e->key()==Qt::Key_Down)-(e->key()==Qt::Key_Up);
        if (dx || dy) {
            const auto amount=QPointF(dx,dy)*(e->modifiers().testFlag(Qt::ShiftModifier)?10:1);
            if (nudgeBy) nudgeBy(amount);
            else moveBy(amount);
            return;
        }
    }
    QWidget::keyPressEvent(e);
}

void LiveSurface::keyReleaseEvent(QKeyEvent *e)
{
    if (adjusting && nudgeEnd && !e->isAutoRepeat() && e->key()>=Qt::Key_Left && e->key()<=Qt::Key_Down) {
        nudgeEnd();
        return;
    }
    QWidget::keyReleaseEvent(e);
}
} // namespace wpe::gui
