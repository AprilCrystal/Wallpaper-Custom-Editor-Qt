// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "properties.h"
#include "pkg/archive.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace wpe::scene {
using pkg::Error;
namespace {
bool numeric(QJsonValue value)
{
    return value.isDouble() && std::isfinite(value.toDouble());
}

bool rgb(const QString &value)
{
    if (value.size()>96) return false;
    const auto parts=value.simplified().split(' ');
    if (parts.size()!=3) return false;
    for (const auto &p : parts) {
        bool ok=false;
        const double n=p.toDouble(&ok);
        if (!ok || !std::isfinite(n) || n<0 || n>1) return false;
    }
    return true;
}

bool allowed(const QJsonObject &spec,const QJsonValue &value)
{
    const auto type=spec.value("type").toString();
    if (type=="bool") return value.isBool();
    if (type=="color") return value.isString() && rgb(value.toString());
    if (type=="slider") {
        const auto low=spec.value("min"),high=spec.value("max");
        return numeric(value) && numeric(low) && numeric(high) &&
               value.toDouble()>=low.toDouble() && value.toDouble()<=high.toDouble();
    }
    if (type=="combo") {
        if (!value.isString() && !numeric(value)) return false;
        for (const auto &entry : spec.value("options").toArray())
            if (entry.toObject().value("value")==value) return true;
        return false;
    }
    if (type=="textinput") return value.isString() && value.toString().size()<=16384 &&
                                 !value.toString().contains(QChar::Null);
    return false;
}
}

QString controlLabel(const QString &key,const QJsonObject &spec)
{
    // Descriptors can contain rich text, links and remote images. Keep all
    // display/search text inert and never load the referenced resources.
    static const QRegularExpression tag("<[^>]*>");
    auto text=spec.value("text").toString().left(2048).replace(tag," ").simplified();
    return text.isEmpty() ? key : text;
}

bool editableControl(const QJsonObject &spec)
{
    const auto v=spec.value("value");
    return !v.isUndefined() && allowed(spec,v);
}

bool liveControl(const QString &key,const QJsonObject &spec)
{
    // Only use the verified native command for short, inert property names
    // and typed values. Never interpolate a free text field into RAW~(...).
    static const QRegularExpression safe(R"(\A[A-Za-z0-9_]{1,256}\z)");
    const auto t=spec.value("type").toString();
    return (t=="bool" || t=="slider" || t=="color") && safe.match(key).hasMatch() &&
           editableControl(spec);
}

QStringList controlOrder(const QJsonObject &controls)
{
    auto keys=controls.keys();
    std::stable_sort(keys.begin(),keys.end(),[&](const QString &a,const QString &b) {
        return controls.value(a).toObject().value("order").toDouble()<
               controls.value(b).toObject().value("order").toDouble();
    });
    return keys;
}

QJsonObject controlIndex(const QJsonObject &controls)
{
    QJsonArray rows;
    int editable=0,live=0,shown=0,warnings=0;
    QString group;
    bool groupVisible=true;
    for (const auto &key : controlOrder(controls)) {
        const auto spec=controls.value(key).toObject();
        const bool write=editableControl(spec),fast=liveControl(key,spec);
        editable+=write;
        live+=fast;
        const auto rule=displayCondition(controls,spec.value("condition").toString());
        const auto type=spec.value("type").toString();
        if (type=="group" || type=="groupend") { group.clear(); groupVisible=true; }
        const bool visible=groupVisible && rule.value("visible").toBool() && type!="groupend";
        warnings+=rule.contains("error");
        shown+=visible;
        rows.append(QJsonObject{{"key",key},{"label",controlLabel(key,spec)},{"group",group},
            {"editable",write},{"live",fast},{"definition",spec},{"display",rule},{"visible",visible}});
        if (type=="group") { group=key; groupVisible=visible; }
    }
    return {{"properties",rows},{"editable",editable},{"live",live},{"shown",shown},{"warnings",warnings}};
}

QJsonObject changedControls(const QJsonObject &controls,const QJsonObject &values)
{
    if (values.isEmpty()) throw Error("Supply at least one project property");
    QJsonObject result=controls;
    for (auto i=values.begin();i!=values.end();++i) {
        if (!controls.contains(i.key())) throw Error("Unknown property: "+i.key());
        auto spec=controls.value(i.key()).toObject();
        if (!editableControl(spec) || !allowed(spec,i.value())) throw Error("Invalid value for property: "+i.key());
        spec.insert("value",i.value());
        result.insert(i.key(),spec);
    }
    return result;
}

QJsonObject liveDelta(const QJsonObject &before,const QJsonObject &after)
{
    if (before.size()!=after.size()) return {};
    QJsonObject changes;
    for (auto i=before.begin();i!=before.end();++i) {
        auto old=i.value().toObject();
        const auto entry=after.value(i.key());
        if (i.value()==entry) continue;
        const auto spec=entry.toObject();
        if (!liveControl(i.key(),old) || !liveControl(i.key(),spec)) return {};
        const auto value=spec.value("value");
        old.insert("value",value);
        if (old!=spec) return {};
        changes.insert(i.key(),value.isString() ? QJsonValue(value.toString().simplified()) : value);
    }
    if (QJsonDocument(changes).toJson(QJsonDocument::Compact).size()>16384) return {};
    return changes;
}
} // namespace wpe::scene
