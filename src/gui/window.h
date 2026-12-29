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
                            const QString &layout, const QString &mode, QSize size);

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void load(const QString &path = {});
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
    scene::ObjectId m_id;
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
