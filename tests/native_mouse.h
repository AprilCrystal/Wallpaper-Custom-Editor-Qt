// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
// Opt-in Windows integration test only. Never linked into the editor or tools.
#include "gui/livesurface.h"
#include <QtTest>
#include <qt_windows.h>

class TestPointer {
    wpe::gui::LiveSurface &view;
    HWND host;
    QPoint saved, last;
    bool held = false, moved = false, right = false;

    static QPoint pointer()
    {
        POINT p{};
        return GetCursorPos(&p) ? QPoint(p.x,p.y) : QPoint(INT_MIN,INT_MIN);
    }

    static bool send(DWORD flags, int delta = 0)
    {
        INPUT event{};
        event.type = INPUT_MOUSE;
        event.mi.dwFlags = flags;
        event.mi.mouseData = DWORD(delta);
        return SendInput(1,&event,sizeof(event)) == 1;
    }

    bool safe(QPoint point, bool hostOnly) const
    {
        auto fail = [&](const char *why) {
            qInfo() << why << "delta" << pointer()-last << "held" << held << "direct" << view.direct();
            return false;
        };
        if (qEnvironmentVariable("WPE_TEST_POINTER") != "1" || pointer() != last ||
            (GetAsyncKeyState(VK_LBUTTON)<0) != held || (GetAsyncKeyState(VK_RBUTTON)<0) != right) return fail("pointer interrupted");
        for (int key : {VK_SHIFT,VK_CONTROL,VK_MENU,VK_LWIN,VK_RWIN,VK_MBUTTON})
            if (GetAsyncKeyState(key)<0) return fail("key interruption");
        const auto owned = view.target();
        if (!owned.valid()) return fail("lost player");
        auto hwnd = GetAncestor(WindowFromPoint({point.x(),point.y()}),GA_ROOT);
        if (hostOnly) return hwnd == host && host == reinterpret_cast<HWND>(view.window()->winId());
        auto player = reinterpret_cast<HWND>(owned.handle);
        const auto fg = GetForegroundWindow();
        if (!view.direct() || hwnd != player || (fg != host && fg != player)) {
            qInfo() << "hit" << (hwnd == player) << "qt" << (hwnd == host) << "active" << (fg==host || fg==player);
            return fail("target occluded");
        }
        const auto geometry = view.viewport();
        RECT client{};
        if (!GetClientRect(player,&client) || QSize(client.right,client.bottom) != geometry.content.size())
            return fail("geometry change");
        if (topLeft(player) == topLeft(reinterpret_cast<HWND>(view.winId())) + geometry.content.topLeft() &&
               geometry.visible().adjusted(6,6,-6,-6).contains(point-topLeft(reinterpret_cast<HWND>(view.winId())))) return true;
        return fail("target moved");
    }

    static QPoint topLeft(HWND hwnd)
    {
        POINT p{};
        ClientToScreen(hwnd,&p);
        return {p.x,p.y};
    }

public:
    explicit TestPointer(wpe::gui::LiveSurface &v) : view(v),
        host(reinterpret_cast<HWND>(v.window()->winId())), saved(pointer()), last(saved) {}
    ~TestPointer() { restore(); }

    bool restore()
    {
        if (right) { send(MOUSEEVENTF_RIGHTUP); right=false; }
        if (held) { send(MOUSEEVENTF_LEFTUP); held = false; }
        if (!moved) return true;
        if (pointer() != last || !SetCursorPos(saved.x(),saved.y())) return false;
        moved = false;
        last = saved;
        return pointer()==saved;
    }

    bool activate()
    {
        if (GetForegroundWindow()==host || view.direct()) return true;
        // Use a blank preview margin only if this exact Qt test window owns it.
        const auto area = view.viewport();
        const auto base = topLeft(reinterpret_cast<HWND>(view.winId()));
        const QPoint point = base + QPoint(area.area.width()/2,12);
        if (area.visible().contains(point-base) || !move(point,40,true)) return false;
        if (!safe(last,true) || !send(MOUSEEVENTF_LEFTDOWN)) return false;
        held = true;
        QTest::qWait(30);
        if (!safe(last,true) || !send(MOUSEEVENTF_LEFTUP)) return false;
        held = false;
        QTest::qWait(160);
        return restore() && GetForegroundWindow()==host;
    }

    QPoint origin() const { return topLeft(reinterpret_cast<HWND>(view.target().handle)); }
    bool move(QPoint point, int ms=60, bool hostOnly=false)
    {
        if (!safe(point,hostOnly) || !SetCursorPos(point.x(),point.y())) return false;
        last = point;
        moved = true;
        QTest::qWait(ms);
        return safe(point,hostOnly);
    }
    bool button(bool down)
    {
        if (!safe(last,false) || held==down || !send(down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP)) return false;
        held = down;
        QTest::qWait(75);
        return pointer()==last;
    }
    bool pan(QPoint offset)
    {
        if (!safe(last,false) || !send(MOUSEEVENTF_RIGHTDOWN)) return false;
        right=true;
        QTest::qWait(100);
        const auto next=last+offset;
        if (!safe(next,false) || !SetCursorPos(next.x(),next.y())) return false;
        last=next;
        QTest::qWait(200);
        // The Qt guard takes over while the player is repositioned.
        if (!safe(last,!view.direct()) || !send(MOUSEEVENTF_RIGHTUP)) return false;
        right=false;
        QTest::qWait(160);
        return safe(last,false);
    }
    bool click() { return button(true) && button(false); }
    bool wheel(int delta) { return safe(last,false) && send(MOUSEEVENTF_WHEEL,delta); }
};

inline QPoint markerCenter(const QImage &frame)
{
    const auto image = frame.convertToFormat(QImage::Format_RGB32);
    qint64 sx=0,sy=0,count=0;
    for (int y=0; y<image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x=0; x<image.width(); ++x)
            if (qBlue(row[x])>180 && qRed(row[x])<80 && qGreen(row[x])>85) {
                sx+=x; sy+=y; ++count;
            }
    }
    return count ? QPoint(int(sx/count),int(sy/count)) : QPoint(-1,-1);
}
