// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <QString>
#include <optional>

class QWidget;

namespace wpe::gui {
struct ProjectExport {
    QString directory, format, title;
    bool preview;
};

std::optional<ProjectExport> showExportDialog(QWidget *parent, const QString &source);
} // namespace wpe::gui
