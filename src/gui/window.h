// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "preview/preview.h"
#include "theme.h"
#include "livesurface.h"
#include <QThread>
#include <QMap>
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
class EffectPanel;
class Worker;
class LiveSurface;
struct Reply;
class Window final : public QMainWindow {
public:
    explicit Window(QString layout = "studio", QString mode = "dark");
    ~Window() override;
    void open(const QString &path);
    void enableRecovery(const QString &base={},int seconds=120);
    void importPicture(const QString &path);
    void importVideo(const QString &path);
    void openWallpaper(const QString &path,bool web=false,const QString &newTitle={},const QString &recoveryKey={});
    void replaceMediaFile(const QString &path);
    bool busy() const { return m_busy; }
    const QImage &image() const { return nativeMode ? liveFrame.pixels : m_preview.pixels; }
    bool nativeActive() const { return nativeMode; }
    void startNative(const QString &player);
    void stopNative(const QString &reason = {});
    std::function<void(const QString &, const QString &)> preferenceChanged;
    static Preview snapshot(scene::Document &doc, Renderer &renderer, const QString &filename,
                            const QString &layout, const QString &mode, QSize size, scene::ObjectId selected = {},
                            GuideOptions guides = {}, QList<qint64> group = {}, QPoint pan = {}, double zoom = 1);
    void savePackage(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    using Command = std::function<void(scene::Document &)>;
    using Factory = std::function<std::unique_ptr<scene::Document>()>;
    void load(const QString &path = {}, Command command = {}, Factory create = {},bool restored=false,const QString &project={});
    void manageRecovery();
    void countRecovery(const QString &type,const QJsonArray &points);
    void showBackupState(const QJsonObject &state);
    void createScene();
    void chooseEffect();
    void showRig();
    void newRig();
    void showProgram(bool create);
    void addComponent();
    void showParticleEditor();
    void showAudio();
    void designLayer(const QString &kind,scene::ObjectId id={});
    void showEffects();
    void openMask(const QJsonObject &request);
    void refreshEffects();
    bool discardChanges();
    void change(Command command);
    void changeControls(Command command);
    void scheduleAdjustment(int delayMs);
    Command takeAdjustment();
    void cancelAdjustment();
    void flushAdjustment();
    void updateActions();
    void exportProject(bool savePoint = false);
    void assetReport(scene::ObjectId id);
    void fontReport();
    void runJob(std::function<QJsonObject(scene::Document &)> work,
                std::function<void(const QJsonObject &)> finished);
    void apply(Reply reply);
    void populate(const QJsonArray &nodes, const QJsonArray &textures);
    void filter();
    void select(QTreeWidgetItem *item, bool revealInspector = true);
    void pickLayers(scene::ObjectId hit, bool toggle);
    QHash<QString,QAction *> layerActions;
    void arrangeLayers(QString operation);
    void showGroup();
    bool eventFilter(QObject *, QEvent *) override;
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
    bool choosePlayer();
    void toggleNative();
    void nextNativeFrame(quint64 ticket);
    void nativeStatus();
    void nativeSelect(scene::ObjectId id);

    QString layoutName, colorMode;
    Theme theme;
    QThread thread;
    Worker *worker;
    std::atomic<quint64> serial{0};
    std::atomic<int> completed{0};
    Preview m_preview;
    Preview liveFrame;
    Layout liveDefaults;
    QSize sceneExtent;
    LiveSurface *liveSurface;
    QPushButton *nativeToggle;
    QComboBox *modeSwitch;
    Command pendingEdit;
    QTimer adjustmentTimer;
    QJsonArray effectChanges;
    QPointF shift;
    QList<qint64> adjustingLayers;
    std::optional<Viewport> resumeView;
    QString activePlayer;
    int savedScale = 100;
    bool savedFit = false;
    QAction *nativeAction, *nativeFocus, *playerAction, *clearPlayer;
    QString playerPath, savedDimensions, savedStatus, savedTip;
    bool nativeMode = false, stopping = false, closeAfterStop = false;
    bool m_busy = false;
    QString m_path, m_entry, m_title;
    scene::ObjectId m_id, selected;
    QHash<qint64, QTreeWidgetItem *> layerItems;
    QJsonObject history, projectControls, sceneRoot;
    QAction *propertiesAction, *designAction, *bindingAction, *scriptAction, *timelineAction, *audioAction;
    Inspector *editor;
    EffectPanel *effectsPanel;
    QTabBar *inspectorTabs;
    QWidget *propertyPage;
    QAction *componentAction, *particleAction, *rigAction, *newRigAction, *stackAction, *styleAction, *replaceAction;
    QList<QAction *> createLayerActions;
    QPushButton *createLayerButton;
    scene::ObjectId requestedStack;
    quint64 stackTicket=0;
    QAction *undoAction, *redoAction, *saveAction, *exportAction, *soloAction, *assetAction, *fontAction, *clearRoot, *projectionAction, *cameraPathsAction;
    QAction *wallpaperAction,*webAction,*newWebAction, *newAction, *importAction, *videoAction, *effectAction, *programAction, *newProgramAction;
    QString assetRoot;
    QAction *recoveryAction=nullptr,*checkpointAction=nullptr;
    QPushButton *recoveryNotice=nullptr;
    bool localDataEnabled=false,recoveryAvailable=false;
    int checkpointSeconds=120;
    QString localRoot;
    QMap<QString,int> standaloneSeconds,orphanCounts;
    QMap<QString,QString> recoveryErrors;
    QJsonObject backupStatus;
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
