// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QMap>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace wpe::gui {
inline QString passTitle(const QJsonObject &row)
{
    if (row["command"]=="swap") return "交换缓冲";
    if (row["command"]=="copy") return "复制缓冲";
    if (row["compose"].toBool()) return "合成背景";
    const auto material=row["material"].toString().section('/',-1);
    const auto stem=material.endsWith(".json") ? material.chopped(5) : material;
    if (stem.startsWith("wpe_") && stem.size()>29 && stem[28]=='_') return stem.mid(29); // wpe_<24 hexadecimal digits>_<key>
    static const QMap<QString,QString> names{
        {"downsample4","四分之一采样"},{"downsample2","二分之一采样"},
        {"gaussian_x","横向高斯模糊"},{"gaussian_y","纵向高斯模糊"},
        {"combine","合并"},{"apply_force","施加外力"},{"simulate_force","模拟传播"},
        {"cast","投射"},{"accumulation","画面累积"},{"refract","折射"}};
    for (auto it=names.cbegin();it!=names.cend();++it)
        if (stem==it.key() || stem.endsWith("_"+it.key())) return it.value();
    return stem;
}

inline QString passLinks(const QJsonObject &row,const QJsonArray &buffers)
{
    const auto label=[&](const QString &key) {
        if (key=="previous") return QString("原图");
        if (key.isEmpty()) return QString("输出");
        for (qsizetype i=0;i<buffers.size();++i)
            if (buffers[i].toObject()["name"]==key) return QString("缓冲 %1").arg(i+1);
        return key;
    };
    QStringList inputs;
    for (const auto &v : row["inputs"].toArray()) {
        const auto item=v.toObject();
        inputs.append((item["history"].toBool() ? "上帧" : QString())+label(item["name"].toString()));
    }
    return inputs.join(" + ")+"  →  "+label(row["target"].toString());
}
} // namespace wpe::gui
