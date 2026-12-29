// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <QColor>
#include <QIcon>
#include <QPushButton>

namespace wpe::gui {
enum class Symbol { Brand, Image, Stack, Folder, Export, Plus, Minus, Search, Text, Group, Film, Dot,
                    Panel, Info, Fit, Check, Document, Memory };
struct Theme {
    QColor surface, raised, control, hover, line, border, primary, secondary, accent, selection,
           action, actionHover, onAction, hint, backdrop, grid, tileA, tileB;
    static Theme create(bool light, bool studio = false);
    QString sheet(qreal points, bool studio) const;
    QIcon icon(Symbol symbol, QColor ink = {}) const;
};

inline QPushButton *button(const QString &label, const char *name, const QString &tip = {})
{
    auto *b = new QPushButton(label);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAccessibleName(tip.isEmpty() ? label : tip);
    b->setCursor(Qt::PointingHandCursor);
    b->setIconSize({20, 20});
    return b;
}
} // namespace wpe::gui
