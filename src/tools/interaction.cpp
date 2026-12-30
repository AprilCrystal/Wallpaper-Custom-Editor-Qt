// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "tools.h"
#include "preview/projection.h"
#include "gui/pickmenu.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QThread>
#include <future>
#include <iostream>

namespace wpe {
using pkg::Error;

QList<qint64> Tools::selection() const
{
    if (!m_selected) return {};
    return m_group.contains(*m_selected) ? m_group : QList<qint64>{*m_selected};
}

void Tools::select(scene::ObjectId id,bool toggle)
{
    if (!toggle) m_group.clear();
    if (id && !m_group.removeOne(*id)) m_group.append(*id);
    m_selected=m_group.isEmpty() ? scene::ObjectId{} : scene::ObjectId(m_group.last());
}

bool Tools::stale() const
{
    return m_doc && !m_native.current(*m_doc);
}

// Only stdin runs off the GUI thread. Keep the real HWND and the frame pipe
// responsive while a CLI session or an MCP client is waiting for a human.
bool Tools::readLine(std::string &line)
{
    if (!m_surface && !m_recovery.polling()) return bool(std::getline(std::cin,line));
    m_recovery.poll();
    auto input = std::async(std::launch::async, [&line] { return bool(std::getline(std::cin,line)); });
    while (input.wait_for(std::chrono::milliseconds(m_surface ? 12 : 150)) != std::future_status::ready) {
        if (m_recovery.polling()) m_recovery.poll();
        if (!m_surface) {
            if (!m_recovery.polling()) break;
            continue;
        }
        try { pump(); }
        catch (const Error &e) {
            try { stopNative(); } catch (const Error &) {}
            m_interactionError = QString::fromUtf8(e.what());
        }
    }
    return input.get();
}

void Tools::pump()
{
    QApplication::processEvents();
    if (!m_surface) return;
    if (!m_surface->isVisible()) { stopNative(); return; }
    if (!m_transform.isEmpty()) {
        const auto fields=std::exchange(m_transform,{});
        if (!stale() && m_surface->editing() && m_selected) {
            editLayer(*m_doc,*m_selected,fields);
            refresh();
        }
        return;
    }
    if (const auto motion = std::exchange(m_motion, {})) {
        if (!stale() && m_surface->editing() && m_selected) {
            moveLayers(*m_doc,selection(),*motion);
            refresh();
        }
        return;
    }
    const auto next = m_native.frame(0);
    if (!next.pixels.isNull()) m_surface->present(next);
}

// Reuse the same proxy and alpha masks for probes, selection and drawing
// handles. The structure revision alone would miss nonstructural edits.
const Layout &Tools::pickingLayout()
{
    const auto scene=m_doc->get({},"");
    const bool sameSource=m_picking.assets==m_doc->assetVersion() && m_picking.root==m_renderer->assetRoot;
    if (sameSource && m_picking.scene!=scene && m_picking.layout.refreshEffects(m_picking.scene.toObject(),scene.toObject()))
        m_picking.scene=scene;
    if (!sameSource || m_picking.scene!=scene) {
        clearPickingLayout();
        Layout layout;
        m_renderer->scene(64,{}, {}, &layout);
        m_picking={scene,m_doc->assetVersion(),m_renderer->assetRoot,std::move(layout)};
    }
    return m_picking.layout;
}

HitList Tools::liveHits(QPointF at)
{
    Layout defaults;
    try { defaults=projectDefaults(*m_doc,m_renderer->assetRoot).layout; }
    catch (const Error &) {} // A malformed optional projection cannot block document picking.
    return pickingLayout().hits(at,m_surface->currentFrame(),&defaults);
}

GuideMove Tools::alignment(qint64 id, const QJsonObject &args, double scale)
{
    const auto &layout=pickingLayout();
    layout.at(id);
    Guides guides;
    guides.options = m_guides;
    guides.prepare(layout,id,args.contains("id") ? QList<qint64>{id} : selection());
    return guides.move({args.value("dx").toDouble(),args.value("dy").toDouble()},scale);
}

void Tools::outline()
{
    m_surface->guides.options = m_guides;
    m_surface->extra.clear();
    m_surface->setSelection(nullptr);
    if (m_surface->editing() && m_selected) {
        const auto &layout=pickingLayout();
        m_surface->guides.prepare(layout,m_selected,selection());
        for (auto id : selection()) if (id!=m_selected && layout.index.contains(id)) {
            const auto &layer=layout.at(id);
            m_surface->extra.append(layer.imageMatrix().map(QPolygonF(layer.rect)));
        }
        if (layout.index.contains(*m_selected)) {
            m_surface->setSelection(&layout.at(*m_selected));
        }
    }
}

QJsonObject Tools::refresh()
{
    const auto size = Layout::from(*m_doc).size;
    const bool edit = m_surface && m_surface->editing();
    const auto previous = m_surface ? m_surface->viewport() : gui::Viewport{};
    if (m_surface) m_surface->detach();
    m_motion.reset();
    m_transform={};
    try {
        auto result = m_native.start(*m_doc, m_activePlayer, m_initialSize, m_root, true);
        if (!m_surface) {
            m_surface = std::make_unique<gui::LiveSurface>();
            m_surface->setMinimumSize(200,120);
            m_surface->resize(m_initialSize / m_surface->devicePixelRatioF());
            m_surface->setWindowTitle("WPE · Wallpaper Engine");
            m_surface->pick = [this](QPointF point,bool toggle) {
                try { interact("native_click", {{"x",point.x()},{"y",point.y()},{"toggle",toggle}}); }
                catch (const Error &e) {
                    m_surface->setSelection({});
                    m_interactionError = QString::fromUtf8(e.what());
                }
            };
            m_surface->listHits=[this](QPointF point,QPoint global) {
                if (stale() || !m_surface->editing()) return;
                try {
                    const auto token=m_surface->target().token;
                    const auto hits=liveHits(point);
                    gui::showPickMenu(m_surface.get(),global,pickingLayout(),hits,m_selected,[this,token](LivePick hit) {
                        if (!m_surface || stale() || !m_surface->editing() || m_surface->target().token!=token) return;
                        try {
                            select(hit.id);
                            outline();
                            m_surface->setHitOffset(hit.offset);
                        } catch (const Error &e) { m_interactionError=QString::fromUtf8(e.what()); }
                    });
                } catch (const Error &e) { m_interactionError=QString::fromUtf8(e.what()); }
            };
            // Defer reloading until Qt has released the mouse.
            m_surface->moveBy = [this](QPointF delta) { m_motion = delta; };
            m_surface->transformLayer=[this](QJsonObject fields){ m_transform=fields; };
            if (!gui::showIsolatedHost(*m_surface)) {
                m_surface->show();
                m_surface->raise();
                m_surface->activateWindow();
            }
        }
        m_surface->attach(m_native.target(),size,edit);
        m_surface->restore(previous);
        outline();
        m_interactionError.clear();
        result.insert("viewport",m_surface->state());
        return result;
    } catch (...) {
        stopNative();
        throw;
    }
}

QJsonObject Tools::interact(const QString &name, const QJsonObject &args)
{
    if (!m_surface) throw Error("Start a native preview with interactive=true first");
    if (name == "native_refresh") return refresh();
    const auto x = args.value("x"), y = args.value("y");
    if (name == "native_zoom") {
        if (args.isEmpty()) m_surface->resetZoom();
        else {
            if (!args.contains("factor") || x.isUndefined() != y.isUndefined())
                throw Error("Specify factor and optionally both viewport coordinates");
            const QPoint anchor(x.toInt(-1),y.toInt(-1));
            if (!x.isUndefined() && !m_surface->viewport().visible().contains(anchor))
                throw Error("Expected visible integer viewport coordinates");
            m_surface->zoomTo(args.value("factor").toDouble(),anchor);
        }
        return m_surface->state();
    }
    if (name == "native_mode") {
        if (args.value("mode") == "edit" && stale()) throw Error("Refresh the stale preview before editing");
        m_surface->setEditing(args.value("mode") == "edit");
        outline();
        return m_surface->state();
    }
    if (name=="native_pick" || name=="native_transform") {
        if (!m_surface->editing() || stale()) throw Error("Enter a current live edit view first");
        if (name=="native_pick") {
            if (!m_surface->state().value("aligned").toBool()) throw Error("Wait for an aligned frame");
            const auto hits=liveHits({x.toDouble(),y.toDouble()});
            return hits.json(pickingLayout());
        }
        if (!m_selected || selection().size()!=1 || args.isEmpty())
            throw Error("Select one layer and specify scaleX, scaleY or rotation");
        const auto layer=editLayer(*m_doc,*m_selected,args);
        auto result=refresh();
        result.insert("layer",layer);
        return result;
    }
    const bool click = name == "native_click";
    if (!m_surface->editing()) {
        if (args.size() > int(args.contains("timeoutMs")))
            throw Error("Real interaction is observation only. Switch to edit mode for coordinates");
        const int timeout = args.value("timeoutMs").toInt();
        const auto key = click ? "clicks" : "drags";
        const int count = m_surface->state().value(key).toInt();
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeout && m_surface && m_surface->state().value(key).toInt() == count) {
            QThread::msleep(10);
            pump();
        }
        if (!m_surface) throw Error("Preview closed");
        const auto state = m_surface->state();
        const auto current = state.value(key).toInt();
        const bool observed = current > (timeout ? count : 0);
        return {{"observed",observed},{"count",current},{"direct",m_surface->direct()},
                {"event",observed ? state.value(click ? "lastClick" : "lastDrag") : QJsonValue::Null}};
    }
    if (stale()) throw Error("Refresh the stale preview before editing");
    if (click) {
        if (args.contains("timeoutMs") || x.isUndefined() || y.isUndefined()) throw Error("Edit pick requires x and y");
        const bool explicitId=args.contains("candidate");
        if (explicitId && !m_surface->state().value("aligned").toBool()) throw Error("Wait for an aligned frame");
        const auto hits=liveHits({x.toDouble(),y.toDouble()});
        const auto &layout=pickingLayout();
        const auto hit=explicitId ? hits.choose(args.value("candidate").toInteger()) : hits.primary;
        const auto id=(explicitId || hit.matched || hit.projected || args.value("toggle").toBool()) ? hit.id :
                      layout.selectedGroup(hit.id,m_selected);
        if (args.value("toggle").toBool() || !id || !selection().contains(*id))
            select(id,args.value("toggle").toBool());
        outline();
        if ((hit.matched || hit.projected) && id==m_selected) m_surface->setHitOffset(hit.offset);
        return m_selected ? layout.at(*m_selected).state() : QJsonObject{{"selected",false}};
    }
    if (args.size()!=2 || !args.contains("dx") || !args.contains("dy") || !m_selected)
        throw Error("Edit drag requires a selected layer and dx,dy");
    auto fields = args;
    if (m_guides.snap) {
        const auto delta = alignment(*m_selected,args,m_surface->viewScale()).delta;
        fields = {{"dx",delta.x()},{"dy",delta.y()}};
    }
    moveLayers(*m_doc,selection(),{fields.value("dx").toDouble(),fields.value("dy").toDouble()});
    const auto layer = Layout::from(*m_doc).at(*m_selected).state();
    auto result = refresh();
    result.insert("layer",layer);
    return result;
}
} // namespace wpe
