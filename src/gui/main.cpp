// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "window.h"
#include <QApplication>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("WPE");
    app.setStyle("Fusion");
    auto args = app.arguments().mid(1);
    const bool light = args.removeAll("--light") > 0;
    wpe::gui::Window window(light);
    window.show();
    if (!args.isEmpty()) window.open(args.first());
    return app.exec();
}
