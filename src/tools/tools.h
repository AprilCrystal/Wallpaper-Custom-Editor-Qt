// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "preview/preview.h"

namespace wpe {
class Tools {
public:
    // An unrestricted instance is used only for direct local CLI invocations.
    Tools() = default;
    Tools(const QString &root, const QStringList &readRoots);
    static const QJsonArray &list();
    QJsonObject call(const QString &name, const QJsonObject &args);

private:
    QString path(const QString &value, bool output = false) const;
    scene::ObjectId m_selected;
    QString m_root;
    QString m_filename;
    QStringList m_readRoots;
    std::unique_ptr<scene::Document> m_doc;
    std::unique_ptr<Renderer> m_renderer;
};

int serveMcp(Tools &tools);
} // namespace wpe
