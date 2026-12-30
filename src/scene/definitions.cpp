// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "properties.h"
#include "document.h"
#include <QRegularExpression>
#include <cmath>

namespace wpe::scene {
namespace {
using pkg::Error;
void require(bool ok,const QString &why)
{
    if (!ok) throw Error(why);
}

void keysOnly(const QJsonObject &o,const QStringList &allowed)
{
    for (auto i=o.constBegin();i!=o.constEnd();++i)
        require(allowed.contains(i.key()),"Unexpected property field: "+i.key());
}

void validatePatch(const QJsonObject &patch,QJsonObject &spec,bool adding)
{
    const auto type=spec.value("type").toString();
    const bool marker=type=="group" || type=="text";
    QStringList allowed{"text","condition"};
    if (adding) allowed.append("type");
    require(!type.isEmpty(),"Missing property type");
    if (!marker) allowed.append("value");
    if (type=="slider") allowed.append({"min","max","step","precision","fraction"});
    if (type=="combo") allowed.append("options");
    keysOnly(patch,allowed);
    if (adding || patch.contains("text")) {
        const auto label=spec.value("text").toString();
        require(!label.trimmed().isEmpty() && label.size()<=4096 && !label.contains(QChar::Null),"Supply a non-empty property title");
    }
    if (adding && marker) spec.insert("value","");
    if (marker) return;
    if (type=="slider") {
        if (adding) {
            if (!spec.contains("precision")) spec.insert("precision",2);
            if (!spec.contains("step")) spec.insert("step",.01);
            if (!spec.contains("fraction")) spec.insert("fraction",true);
        }
        const int digits=spec.value("precision").toInt(-1);
        const double step=spec.value("step").toDouble();
        require(digits>=0 && digits<=8 && std::isfinite(step) && step>0 && spec.value("fraction").isBool() &&
                spec.value("min").toDouble()<spec.value("max").toDouble(),"Invalid slider limits or precision");
    }
    if (type=="combo" && (adding || patch.contains("options"))) {
        auto options=spec.value("options").toArray();
        require(!options.isEmpty() && options.size()<=256,"Expected 1 to 256 combo options");
        QSet<QString> values;
        for (const auto &v : std::as_const(options)) {
            require(v.isObject(),"Invalid combo option");
            const auto entry=v.toObject();
            keysOnly(entry,{"label","value"});
            const auto label=entry.value("label").toString();
            const auto key=entry.value("value");
            require(!label.trimmed().isEmpty() && label.size()<=512 && !label.contains(QChar::Null) &&
                    (key.isString() || key.isDouble()),"Invalid combo option");
            const auto id=key.toVariant().toString();
            require(!id.isEmpty() && id.size()<=512 && !id.contains(QChar::Null) && !values.contains(id),
                    "Combo values must be non-empty and unique");
            values.insert(id);
        }
    }
    require(editableControl(spec),"Invalid control type or default value");
}

bool referenced(QJsonValue item,const QString &key, const QString &option={})
{
    if (item.isArray()) {
        for (const auto &v : item.toArray()) if (referenced(v,key,option)) return true;
    } else if (item.isObject()) {
        const auto object=item.toObject();
        const auto user=object.value("user");
        const auto link=user.toObject();
        if (option.isEmpty() && user==key) return true;
        if (link.value("name")==key && (option.isEmpty() || link.value("condition").toVariant().toString()==option))
            return true;
        if (object.value("script").toString().contains(key)) return true;
        for (auto i=object.constBegin();i!=object.constEnd();++i) if (referenced(i.value(),key,option)) return true;
    }
    return false;
}

void move(QJsonObject &properties, const QString &key, int to)
{
    auto order=controlOrder(properties);
    require(to>=0 && to<order.size(),"Invalid zero-based property position");
    const int from=order.indexOf(key);
    if (from==to) return;
    const auto initial=properties.value(order.first()).toObject().value("order").toInteger(0);
    order.move(from,to);
    // Existing files can have ties. Keep the untouched prefix and suffix,
    // extending the affected interval only as far as needed for unique ranks.
    const int start=qMin(from,to),end=qMax(from,to);
    const auto rank=[&](int n) { return properties.value(order.at(n)).toObject().value("order").toInteger(0); };
    if (start) require(rank(start-1)<1000000000,"Property order limit reached");
    qint64 next=start ? rank(start-1)+1 : initial;
    for (int i=start;i<order.size();++i) {
        if (i>end && rank(i)>=next) break;
        require(next>=0 && next<=1000000000,"Cannot reposition a property with this order");
        const auto key=order.at(i);
        auto spec=properties.value(key).toObject();
        require(!spec.isEmpty(),"Cannot reorder malformed properties");
        spec.insert("order",next++);
        properties.insert(key,spec);
    }
}

QJsonObject definition(const QJsonObject &old,const QJsonObject &patch,bool adding)
{
    auto spec=old;
    for (auto i=patch.constBegin();i!=patch.constEnd();++i)
        spec.insert(i.key(),i.value());
    if (patch.contains("condition")) {
        require(patch.value("condition").isString(),"Use a string for the display condition");
        if (patch.value("condition").toString().trimmed().isEmpty()) spec.remove("condition");
    }
    validatePatch(patch,spec,adding);
    // Preserve unknown per-option fields on edits, matched by the stable value.
    if (!adding && patch.contains("options")) {
        auto options=spec.value("options").toArray();
        for (int i=0;i<options.size();++i) {
            const auto changed=options.at(i).toObject();
            for (const auto &entry : old.value("options").toArray()) {
                auto previous=entry.toObject();
                if (previous.value("value")!=changed.value("value")) continue;
                previous.insert("label",changed.value("label"));
                options.replace(i,previous);
                break;
            }
        }
        spec.insert("options",options);
    }
    return spec;
}
} // namespace

QJsonObject authorControls(QJsonObject properties,const QJsonArray &steps,const QJsonObject &root)
{
    if (steps.isEmpty() || steps.size()>256) throw Error("Expected 1 to 256 property changes");
    QSet<QString> checkRules,removed;
    QHash<QString,QJsonArray> originalOptions;
    for (const auto &value : steps) {
        const auto step=value.toObject();
        const auto op=step.value("op").toString(),key=step.value("key").toString();
        require(!key.isEmpty() && !key.contains(QChar::Null),"Missing property key");
        const bool adding=op=="add";
        if (!adding) require(properties.contains(key),"Unknown property: "+key);
        if (op=="move") {
            keysOnly(step,{"op","key","to"});
            move(properties,key,step.value("to").toInt(-1));
        } else if (op=="remove") {
            keysOnly(step,{"op","key"});
            require(key!="schemecolor","The theme color is reserved");
            properties.remove(key);
            removed.insert(key);
        } else {
            require(adding || op=="edit","Unknown property operation");
            keysOnly(step,{"op","key","definition"});
            const auto patch=step.value("definition").toObject();
            require(!patch.isEmpty(),"Supply a property definition");
            const auto old=properties.value(key).toObject();
            if (!adding && patch.contains("options") && !originalOptions.contains(key))
                originalOptions.insert(key,old.value("options").toArray());
            auto spec=definition(old,patch,adding);
            if (adding) {
                static const QRegularExpression identifier(R"(\A[A-Za-z_][A-Za-z0-9_]{0,127}\z)");
                require(identifier.match(key).hasMatch() && key!="true" && key!="false" && key!="schemecolor" &&
                        key!="__proto__" && key!="constructor" && key!="prototype","Invalid or reserved property key");
                require(!properties.contains(key) && !removed.contains(key),"Property already exists: "+key);
                qint64 index=-1,order=99;
                for (auto i=properties.constBegin();i!=properties.constEnd();++i) {
                    require(i.key().compare(key,Qt::CaseInsensitive)!=0,"Property key differs only in case");
                    const auto row=i.value().toObject();
                    index=qMax(index,row.value("index").toInteger(-1));
                    order=qMax(order,row.value("order").toInteger(0));
                }
                require(index<1000000000 && order<1000000000,"Property index limit reached");
                spec.insert("index",index+1);
                spec.insert("order",order+1);
            }
            properties.insert(key,spec);
            if (patch.contains("condition")) checkRules.insert(key);
        }
    }
    for (const auto &key : std::as_const(removed)) {
        require(!referenced(root,key),"Property still used by a binding or script: "+key);
        const QRegularExpression reference("(?<![\\p{L}\\p{N}_$])"+QRegularExpression::escape(key)+"\\s*\\.\\s*value\\b");
        for (auto i=properties.constBegin();i!=properties.constEnd();++i)
            require(!reference.match(i.value().toObject().value("condition").toString()).hasMatch(),
                    "Display condition still uses property: "+key);
    }
    // Check the final state. A batch can move or relabel a choice temporarily.
    // Dropping the stable value would leave the scene's bool binding dangling.
    for (auto it=originalOptions.constBegin();it!=originalOptions.constEnd();++it) {
        if (!properties.contains(it.key())) continue;
        const auto updated=properties.value(it.key()).toObject().value("options").toArray();
        for (const auto &v : it.value()) {
            const auto before=v.toObject().value("value");
            bool present=false;
            for (const auto &row : updated)
                if (before==row.toObject().value("value")) { present=true; break; }
            if (!present)
                require(!referenced(root,it.key(),before.toVariant().toString()),
                        "Combo option used by a binding or script: "+it.key());
        }
    }
    for (const auto &key : std::as_const(checkRules)) {
        if (!properties.contains(key)) continue;
        const auto report=displayCondition(properties,properties.value(key).toObject().value("condition").toString());
        require(!report.contains("error"),report.value("error").toString());
    }
    return properties;
}

void Document::editControls(const QJsonArray &steps)
{
    commitControls(authorControls(controls(),steps,m_scene));
}
} // namespace wpe::scene
