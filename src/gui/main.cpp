// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "window.h"
#include <QApplication>
#include <QStyleHints>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("WPE");
    app.setStyle("Fusion");
    wpe::gui::Window window(app.styleHints()->colorScheme() == Qt::ColorScheme::Light);
    window.show();
    if (app.arguments().size() > 1) window.open(app.arguments().at(1));
    return app.exec();
}
