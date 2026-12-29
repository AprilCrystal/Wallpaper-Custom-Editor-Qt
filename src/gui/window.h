// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/preview.h"
#include "theme.h"
#include <QThread>
#include <QMainWindow>
#include <atomic>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QProgressBar;
class QDockWidget;
class QSlider;
class QTimer;
class QTabBar;
class QTreeWidget;
class QTreeWidgetItem;
namespace wpe::gui {
class Canvas;
class Inspector;
class Worker;
struct Reply;
class Window final : public QMainWindow {
public:
    explicit Window(QString layout = "studio", QString mode = "dark");
    ~Window() override;
    void open(const QString &path);
    bool busy() const { return m_busy; }
    const QImage &image() const { return m_preview.pixels; }
    std::function<void(const QString &, const QString &)> preferenceChanged;
    static Preview snapshot(scene::Document &doc, Renderer &renderer, const QString &filename,
                            const QString &layout, const QString &mode, QSize size, scene::ObjectId selected = {});
    void savePackage(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    using Command = std::function<void(scene::Document &)>;
    void load(const QString &path = {}, Command command = {});
    bool discardChanges();
    void change(Command command);
    void updateActions();
    void exportProject();
    void assetReport(scene::ObjectId id);
    void runJob(std::function<QJsonObject(scene::Document &)> work,
                std::function<void(const QJsonObject &)> finished);
    void apply(Reply reply);
    void populate(const QJsonArray &nodes, const QJsonArray &textures);
    void filter();
    void select(QTreeWidgetItem *item);
    void cache(int limit);
    void updateCache(const QJsonObject &state);
    void save();
    void menus();
    void setLook();
    void refreshInspector();
    QWidget *properties();
    QWidget *sidebar();
    QWidget *toolbar();
    QWidget *footer();
    void choose();
    void responsive();
    void progress(bool active);

    QString layoutName, colorMode;
    Theme theme;
    QThread thread;
    Worker *worker;
    std::atomic<quint64> serial{0};
    std::atomic<int> completed{0};
    Preview m_preview;
    bool m_busy = false;
    QString m_path, m_entry, m_title;
    scene::ObjectId m_id, selected;
    QHash<qint64, QTreeWidgetItem *> layerItems;
    QJsonObject history;
    Inspector *editor;
    QAction *undoAction, *redoAction, *saveAction, *exportAction, *soloAction, *assetAction, *clearRoot;
    QString assetRoot;
    bool exclusive = false;
    Canvas *canvas;
    QTreeWidget *layers, *entries;
    QLineEdit *search;
    QTabBar *tabs;
    QListWidget *problems;
    QPushButton *all, *exportPng, *fit, *issues, *openButton, *clear, *cacheButton, *toggle, *one;
    QComboBox *limit;
    QLabel *project, *title, *status, *scale, *unit, *dimensions, *noMatch;
    QSpinBox *step;
    QDockWidget *panel, *inspector;
    QAction *heading, *inspectorAction;
    QLabel *propertyTitle, *propertyImage;
    QTreeWidget *propertiesList;
    int objectCount = 0, textureCount = 0;
    QWidget *controls, *settings, *workspace;
    QSlider *slider;
    QProgressBar *meter, *busyBar;
    QTimer *timer;
    int elapsed = 0;
    bool compact = false;
};
} // namespace wpe::gui
