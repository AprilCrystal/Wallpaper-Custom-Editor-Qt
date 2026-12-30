// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "authoring.h"
#include <algorithm>
#include <limits>

namespace wpe::scene {
using pkg::Error;

bool Document::locked(qint64 id) const
{
    for (int i=order(id); i>=0; i=m_nodes.at(i).parent)
        if (layer(i).value("locktransforms").toBool()) return true;
    return false;
}

QList<qint64> Document::arrange(const QList<qint64> &selection, const QString &op, const QString &name)
{
    if (selection.isEmpty()) throw Error("Select a layer first");
    QSet<qint64> chosen(selection.begin(),selection.end());
    if (chosen.size()!=selection.size()) throw Error("Repeated layer ID");
    for (auto id : selection) order(id);
    const auto before=m_scene.value("objects").toArray();
    QJsonArray after;
    QList<qint64> result=selection;
    // Resolve ancestry independently of the draw order. Children can precede parents.
    QSet<qint64> affected=chosen;
    QList<qint64> roots;
    QList<int> queue=m_roots;
    for (qsizetype i=0; i<queue.size(); ++i) {
        const auto &node=m_nodes.at(queue.at(i));
        queue.append(node.children);
        if (node.parent>=0 && affected.contains(m_nodes.at(node.parent).id)) affected.insert(node.id);
        else if (chosen.contains(node.id)) roots.append(node.id);
    }
    auto idOf=[](QJsonValue v) { return v.toObject().value("id").toInteger(); };
    if (op!="lock" && op!="unlock" && op!="duplicate")
        for (auto id : affected) if (locked(id)) throw Error("Unlock the layer or its parent first");

    if (op=="lock" || op=="unlock") {
        after=before;
        for (auto id : selection) {
            const int pos=order(id);
            auto obj=layer(pos);
            if (op=="unlock") {
                for (int j=m_nodes.at(pos).parent; j>=0; j=m_nodes.at(j).parent)
                    if (!chosen.contains(m_nodes.at(j).id) && layer(j).value("locktransforms").toBool())
                        throw Error("Unlock the parent first");
            }
            if (obj.value("locktransforms").toBool()==(op=="lock")) continue;
            obj.insert("locktransforms",op=="lock");
            after.replace(pos,obj);
        }
    } else if (op=="duplicate") {
        auto next=nextObjectId(*this);
        auto allocate=[&]() {
            if (next>=std::numeric_limits<int>::max()) throw Error("Scene IDs exhausted");
            return next++;
        };
        QHash<qint64,qint64> ids;
        int last=-1;
        for (int i=0; i<before.size(); ++i) {
            const auto id=idOf(before.at(i));
            if (affected.contains(id)) { ids.insert(id,allocate()); last=i; }
        }
        QJsonArray copies;
        for (auto value : before) {
            auto obj=value.toObject();
            const auto id=idOf(value);
            if (!ids.contains(id)) continue;
            obj.insert("id",ids.value(id));
            if (roots.contains(id)) obj.insert("name",obj.value("name").toString()+" 副本");
            auto parent=obj.value("parent").toInteger(-1);
            if (ids.contains(parent)) obj.insert("parent",ids.value(parent));
            if (obj.value("dependencies").isArray()) {
                auto deps=obj.value("dependencies").toArray();
                for (int j=0;j<deps.size();++j) {
                    const auto dep=deps.at(j).toInteger(-1);
                    if (ids.contains(dep)) deps.replace(j,ids.value(dep));
                }
                obj.insert("dependencies",deps);
            }
            // Allocate IDs only on component definitions, never in script properties.
            auto rekey=[&](auto &&self,QJsonObject &part,const QString &key)->void {
                if (!part.value(key).isArray()) return;
                auto items=part.value(key).toArray();
                for (int j=0;j<items.size();++j) {
                    if (!items.at(j).isObject()) continue;
                    auto child=items.at(j).toObject();
                    if (child.value("id").isDouble()) child.insert("id",allocate());
                    if (key=="effects") self(self,child,"passes");
                    items.replace(j,child);
                }
                part.insert(key,items);
            };
            rekey(rekey,obj,"effects");
            copies.append(obj);
        }
        for (int i=0; i<before.size(); ++i) {
            after.append(before.at(i));
            if (i==last) for (auto v : copies) after.append(v);
        }
        result.clear();
        for (auto id : selection) if (roots.contains(id)) result.append(ids.value(id));
    } else if (op=="delete") {
        for (auto v : before) {
            if (affected.contains(idOf(v))) continue;
            for (auto dep : v.toObject().value("dependencies").toArray())
                if (affected.contains(dep.toInteger(-1))) throw Error("Another layer depends on this selection");
            after.append(v);
        }
        result.clear();
    } else if (op=="group") {
        const int parent=m_nodes.at(order(roots.first())).parent;
        for (auto id : roots) {
            if (m_nodes.at(order(id)).parent!=parent) throw Error("Group layers with the same parent");
        }
        if (roots.size()<2) throw Error("Select at least two independent layers");
        const auto id=nextObjectId(*this);
        if (name.size()>256 || name.contains(QChar::Null)) throw Error("Invalid group name");
        QJsonObject group{{"id",id},{"name",name.trimmed().isEmpty()?QString("组"):name.trimmed()},
                          {"origin","0 0 0"},{"solid",true},{"disablepropagation",false}};
        if (parent>=0) group.insert("parent",m_nodes.at(parent).id);
        bool inserted=false;
        for (auto v : before) {
            auto obj=v.toObject();
            if (roots.contains(idOf(v))) {
                if (!inserted) { after.append(group); inserted=true; }
                obj.insert("parent",id);
            }
            after.append(obj);
        }
        result={id};
    } else if (op=="up" || op=="down" || op=="front" || op=="back") {
        // objects[] is back to front. Preserve order within the selection.
        QList<QJsonValue> items;
        for (auto v : before) items.append(v);
        auto selected=[&](QJsonValue v){return affected.contains(idOf(v));};
        if (op=="up") {
            for (int i=items.size()-2;i>=0;--i)
                if (selected(items.at(i)) && !selected(items.at(i+1))) items.swapItemsAt(i,i+1);
        } else if (op=="down") {
            for (int i=1;i<items.size();++i)
                if (selected(items.at(i)) && !selected(items.at(i-1))) items.swapItemsAt(i,i-1);
        } else {
            std::stable_partition(items.begin(),items.end(),[&](QJsonValue v){return selected(v)==(op=="back");});
        }
        for (auto v : items) after.append(v);
    } else throw Error("Unknown layer operation");
    if (before!=after && (op=="lock" || op=="unlock"))
        commit({"objects"},after,json::objectFlags(m_raw,before,after,"locktransforms"),op+" layers",nullptr,true);
    else if (before!=after)
        commit({"objects"},after,{json::reorderObjects(m_raw,before,after)},op+" layers",nullptr,true);
    return result;
}
} // namespace wpe::scene
