// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QJsonArray>
#include <QJsonObject>

namespace wpe::scene::blend {
// Native colorBlendMode is independent of shader BLENDMODE combos and the
// material's "blending" property. Never normalize an unknown stored value.
inline constexpr int last=32;

inline QJsonValue value(QJsonValue field)
{
    return field.isObject() ? field.toObject().value("value") : field;
}

inline int mode(const QJsonObject &object)
{
    const auto field=object.value("colorBlendMode");
    return field.isUndefined() ? 0 : value(field).toInt(-1);
}

inline bool surface(const QJsonObject &object)
{
    return value(object.value("image")).isString() || value(object.value("text")).isString();
}

inline bool ignoresOpacity(int id) { return id==5 || id==10; }
inline bool supported(int id) { return id>=0 && id<=last; }

inline const QJsonArray &catalog()
{
    static const QJsonArray items=[] {
        const char *const labels[]{
            "正常", "变暗", "正片叠底", "颜色加深", "线性加深", "逐通道最小值",
            "变亮", "滤色", "颜色减淡", "线性减淡", "逐通道最大值",
            "叠加", "柔光", "强光", "亮光", "线性光", "点光", "实色混合",
            "差值", "排除", "减去", "反射", "发光", "凤凰", "平均", "反相相加",
            "色相", "饱和度", "颜色", "明度", "着色", "相加", "底色 + 乘积"
        };
        static_assert(sizeof(labels)/sizeof(*labels)==last+1);
        QJsonArray result;
        for (int i=0; i<=last; ++i)
            result.append(QJsonObject{{"mode",i},{"name",QString::fromUtf8(labels[i])},{"ignoresOpacity",ignoresOpacity(i)},
                                      {"textIgnoresOpacity",false}});
        return result;
    }();
    return items;
}
} // namespace wpe::scene::blend
