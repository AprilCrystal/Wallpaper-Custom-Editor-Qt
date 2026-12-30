// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "window.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QSettings>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("WPE");
    app.setOrganizationName("WallpaperCustomEditor");
    app.setStyle("Fusion");
    QSettings preferences;
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"state-dir", "Existing local directory for the recovery and recent project store", "directory"});
    parser.addOption({"layout", "studio or classic", "name", preferences.value("layout", "studio").toString()});
    parser.addOption({"theme", "dark, light or system", "name", preferences.value("theme", "dark").toString()});
    parser.addOption({"light", "Use the light palette"});
    parser.addPositionalArgument("input", "Scene PKG, MP4, Video or Scene project.json, exported project directory or workspace", "[input]");
    parser.process(app);
    const auto layout = parser.value("layout");
    const auto mode = parser.isSet("light") ? QString("light") : parser.value("theme");
    if ((layout != "classic" && layout != "studio") ||
        (mode != "system" && mode != "light" && mode != "dark")) parser.showHelp(2);
    wpe::gui::Window window(layout, mode);
    window.preferenceChanged = [&](const QString &layout, const QString &mode) {
        preferences.setValue("layout", layout);
        preferences.setValue("theme", mode);
    };
    window.enableRecovery(parser.value("state-dir"),preferences.value("checkpointSeconds",120).toInt());
    window.show();
    if (!parser.positionalArguments().isEmpty()) window.open(parser.positionalArguments().first());
    return app.exec();
}
