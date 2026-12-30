// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "gui/window.h"
#include "scene/typography.h"
#include "scene/camerapath.h"
#include <QSlider>
#include "gui/wallpaperdialog.h"
#include "gui/webpane.h"
#include "project/wallpaper.h"
#include "moviefixture.h"
#include "gui/rigcanvas.h"
#include "rigfixture.h"
#include "audioinputfixture.h"
#include "gui/effectpanel.h"
#include <QCryptographicHash>
#include "native/preview.h"
#include "gui/timelineview.h"
#include "gui/canvas.h"
#include "gui/livesurface.h"
#include "scene/authoring.h"
#include "scene/effects.h"
#include "scene/components.h"
#include "scene/particles.h"
#include "scene/assets.h"
#include "scene/recovery.h"
#include <QAction>
#include <QProcess>
#include "preview/media.h"
#include "preview/blend.h"
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QDialog>
#include <QMessageBox>
#include <QMenu>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QStyleHints>
#include <QComboBox>
#include <QFontInfo>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QtTest>
#include <QApplication>
#include <cmath>
#include <cstring>
#ifdef Q_OS_WIN
#include "native_mouse.h"
#endif

using namespace wpe;
namespace {
QByteArray json(const QJsonObject &obj)
{
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

// Original geometric fixture. Every layer travels through PKG -> model ->
// material -> embedded PNG in TEX -> RGBA; no workshop data in captures.
QString fixture(const QTemporaryDir &dir, bool caption = false)
{
    QList<QPair<QByteArray, QByteArray>> files;
    QJsonArray objects;
    QRandomGenerator random(7654);
    auto layer = [&](const QString &name, const QByteArray &key, auto draw, int parent = -1) {
        QImage image(1280, 720, QImage::Format_RGBA8888);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        draw(p);
        p.end();
        const bool sun = key == "sunset";
        if (sun) image = image.copy(540, 59, 530, 530);
        const auto png = Preview{image, {}}.png();
        QByteArray tex("TEXV0005\0TEXI0001\0", 18);
        QDataStream s(&tex, QIODevice::Append);
        s.setByteOrder(QDataStream::LittleEndian);
        s << 0 << 0 << image.width() << image.height() << image.width() << image.height() << 0;
        s.writeRawData("TEXB0003\0", 9);
        s << 1 << 13 << 1 << image.width() << image.height() << 0 << 0 << int(png.size());
        const auto model = "models/" + key + ".json", mat = "materials/" + key + ".json";
        files.append({model, json({{"material", QString::fromLatin1(mat)}})});
        files.append({mat, json({{"passes", QJsonArray{QJsonObject{{"textures", QJsonArray{QString::fromLatin1(key)}}}}}})});
        files.append({"materials/" + key + ".tex", tex + png});
        QJsonObject obj{{"name", name}, {"id", objects.size() + 1}, {"image", QString::fromLatin1(model)},
                        {"size", "1280 720"}, {"origin", "640 360 0"}};
        if (sun) {
            obj.insert("size", "530 530");
            obj.insert("origin", "805 396 0");
        }
        if (parent != -1) obj.insert("parent", parent);
        objects.append(obj);
    };
    layer("暮色天空", "sky", [&](QPainter &p) {
        QLinearGradient grad(0, 0, 0, 476);
        grad.setColorAt(0, QColor("#192455")); grad.setColorAt(.45, QColor("#76599b"));
        grad.setColorAt(.78, QColor("#ef8486")); grad.setColorAt(1, QColor("#ffca87"));
        p.fillRect(0, 0, 1280, 720, grad);
        for (int i = 0; i < 240; ++i) {
            p.setBrush(QColor(255, 244, 219, random.bounded(75, 240)));
            const double r = .3 + random.generateDouble() * 1.25;
            p.drawEllipse(QPointF(random.bounded(1280), random.bounded(265)), r, r);
        }
    });
    objects.append(QJsonObject{{"id", 2}, {"name", "山谷与湖面"}});
    layer("落日", "sunset", [](QPainter &p) {
        QRadialGradient halo(805, 324, 265);
        halo.setColorAt(0, QColor(255, 197, 127, 230)); halo.setColorAt(1, QColor(255, 142, 110, 0));
        p.fillRect(0, 0, 1280, 720, halo);
        QLinearGradient sun(0, 208, 0, 438);
        sun.setColorAt(0, QColor("#fff8dc")); sun.setColorAt(1, QColor("#ffc38b"));
        p.setBrush(sun);
        p.drawEllipse(QPoint(805, 324), 116, 116);
    }, 2);
    layer("远山", "ridges", [&](QPainter &p) {
        for (int n = 0; n < 4; ++n) {
            QPolygonF path{{0, 480}};
            for (int x = 0; x <= 1296; x += 12) {
                const double height = (1 - std::exp(-std::pow((x - 805.) / 350., 2))) * (190 - n * 30);
                path.append({double(x), 405. + n * 22 - height * (.8 + .18 * std::sin(x * .03 + n)
                            + .28 * std::cos(x * .014 - n)) - random.bounded(10)});
            }
            path.append({1280, 480});
            p.setBrush(QColor(QList<QString>{"#d17684", "#945680", "#513f72", "#303463"}.at(n)));
            p.drawPolygon(path);
        }
    }, 2);
    layer("湖光", "water", [&](QPainter &p) {
        QLinearGradient g(0, 475, 0, 720);
        g.setColorAt(0, QColor("#ffa287")); g.setColorAt(.4, QColor("#ab6392"));
        g.setColorAt(1, QColor("#363868"));
        p.fillRect(0, 475, 1280, 245, g);
        for (int i = 0; i < 850; ++i) {
            int y = random.bounded(475, 720), x = random.bounded(1280);
            const bool light = std::abs(x - 800) < random.bounded(40, 165);
            p.fillRect(x, y, random.bounded(7, 98), random.bounded(1, 4),
                       light ? QColor(255, 209, 139, 170) : QColor(57, 56, 125, 46));
        }
    }, 2);
    layer("帆船", "sail", [](QPainter &p) {
        p.setBrush(QColor("#26234c"));
        p.drawPolygon(QPolygon{{692, 573}, {793, 573}, {778, 585}, {708, 585}});
        p.drawPolygon(QPolygon{{749, 465}, {749, 566}, {694, 566}});
        p.drawPolygon(QPolygon{{754, 491}, {754, 566}, {789, 566}});
    });
    layer("前景松林", "pines", [&](QPainter &p) {
        for (int side = 0; side < 2; ++side) {
            p.setBrush(QColor("#141d40"));
            for (int x = 0; x < 490; x += 8) {
                const int y = 470 + x * .52 + 14 * std::sin(x / 47.) + random.bounded(20);
                const int h = random.bounded(30, 346) * (490 - x) / 490;
                p.drawRect(x, y, 9, 720 - y);
                for (int j = 0; j < 6; ++j) {
                    const int a = y - h + h * j / 8, w = 2 + (h / 35) * (j + 1);
                    p.drawPolygon(QPolygon{{x + 4, a}, {x - w, a + h / 2}, {x + 8 + w, a + h / 2}});
                }
            }
            p.translate(1280, 0);
            p.scale(-1, 1);
        }
    });
    objects.append(QJsonObject{{"id", 8}, {"name", "萤火 · 粒子"}, {"particle", "particle.json"}});
    if (caption) objects.append(QJsonObject{{"id",9},{"name","标题"},{"origin","228 568 0"},
        {"text",QJsonObject{{"value","暮色湖湾"},{"user","caption"}}},{"size","288 96"},{"pointsize",38}});
    QJsonObject projection{{"width", 1280}, {"height", 720}};
    files.append({"scene.json", json({{"objects", objects},
        {"general", QJsonObject{{"orthogonalprojection", projection}}}})});
    QByteArray raw;
    QDataStream stream(&raw, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << QByteArray("PKGV0024") << int(files.size());
    quint32 offset = 0;
    for (const auto &[name, bytes] : files) {
        stream << name << offset << quint32(bytes.size());
        offset += bytes.size();
    }
    for (const auto &pair : files) raw += pair.second;
    const auto path = dir.filePath("暮色湖湾.pkg");
    pkg::writeNewFile(path, raw);
    return path;
}

void capture(QWidget &w, const QString &name)
{
    const auto folder = qEnvironmentVariable("WPE_TEST_CAPTURES");
    if (folder.isEmpty()) return;
    QVERIFY(QDir().mkpath(folder));
    QCoreApplication::processEvents();
    QVERIFY(w.grab().save(QDir(folder).filePath(name + ".png")));
}

void extraWallpaperThemes()
{
    // Do not multiply native launches during the serial two-layout player run.
    if (!qEnvironmentVariableIsSet("WPE_TEST_WALLPAPER_THEMES") ||
        !qEnvironmentVariableIsEmpty("WPE_TEST_PLAYER")) return;
    QTest::newRow("studio-light") << QString("studio") << QString("light");
    QTest::newRow("classic-dark") << QString("classic") << QString("dark");
    QTest::newRow("studio-system") << QString("studio") << QString("system");
    QTest::newRow("classic-system") << QString("classic") << QString("system");
}

bool hasContent(const QImage &frame)
{
    // The player can initially present a solid clear color while loading.
    if (frame.isNull()) return false;
    const auto reference = frame.pixel(frame.width() / 2, frame.height() / 2);
    for (int y = 1; y < 16; ++y)
        for (int x = 1; x < 16; ++x)
            if (frame.pixel(x * frame.width() / 16, y * frame.height() / 16) != reference)
                return true;
    return false;
}

void comparePixels(const QImage &expected, const QImage &observed)
{
    QCOMPARE(observed.size(), expected.size());
    const auto a = expected.convertToFormat(QImage::Format_RGBA8888);
    const auto b = observed.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < a.height(); ++y)
        QVERIFY2(std::memcmp(a.constScanLine(y), b.constScanLine(y), size_t(a.width()) * 4) == 0,
                 qPrintable(QString("RGBA mismatch in row %1").arg(y)));
}
} // namespace

class ViewerTest : public QObject {
    Q_OBJECT
private slots:
    void contrast()
    {
        // Test both palettes normally and with simulated deuteranopia
        // using a linear-light red/green cone deficiency transform.
        for (bool studio : {false, true}) for (bool light : {false, true}) for (bool simulate : {false, true}) {
            const auto t = gui::Theme::create(light, studio);
            const auto luminance = [simulate](QColor color) {
                auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
                const double r = linear(color.redF()), g = linear(color.greenF()), b = linear(color.blueF());
                if (!simulate) return .2126 * r + .7152 * g + .0722 * b;
                return .2126 * qBound(0., .367*r + .861*g - .228*b, 1.)
                    + .7152 * qBound(0., .280*r + .673*g + .047*b, 1.)
                    + .0722 * qBound(0., -.012*r + .043*g + .969*b, 1.);
            };
            const auto ratio = [&](QColor a, QColor b) {
                const double x = luminance(a), y = luminance(b);
                return (qMax(x, y) + .05) / (qMin(x, y) + .05);
            };
            QVERIFY(ratio(t.primary, t.surface) >= 4.5);
            QVERIFY(ratio(t.secondary, t.raised) >= 4.5);
            QVERIFY(ratio(t.onAction, t.action) >= 4.5);
            QVERIFY(ratio(t.accent, t.selection) >= 4.5);
            QVERIFY(ratio(t.hint, t.surface) >= 4.5);
            QVERIFY(ratio(t.border, t.raised) >= 3.);
        }
    }

    void view()
    {
        QApplication::setStyle("Fusion");
        QTemporaryDir dir;
        if (qEnvironmentVariableIsSet("WPE_TEST_LARGE")) {
            QFont large = QApplication::font();
            large.setPointSize(15);
            QApplication::setFont(large);
        }
        gui::Window w("studio", "dark");
        w.setAttribute(Qt::WA_DontShowOnScreen);
        // Keep the reference size independent of the virtual Qt platform's screen.
        w.resize(1280, 820);
        w.show();
        QTest::qWait(60);
        capture(w, "empty");
        const auto path = fixture(dir);
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 15000);
        const auto composite = w.image();
        QCOMPARE(composite.size(), QSize(1280, 720));
        auto *all = w.findChild<QPushButton *>("all");
        QVERIFY(all->isChecked());
        QVERIFY(QFontInfo(all->font()).pointSizeF() >= 11.5);
        auto *tabs = w.findChild<QTabBar *>("tabs");
        auto *search = w.findChild<QLineEdit *>("search");
        QCOMPARE(search->nextInFocusChain(), all);
        QCOMPARE(tabs->nextInFocusChain(), search);
        const auto *open = w.findChild<QPushButton *>("open");
        QCOMPARE(open->nextInFocusChain(), w.findChild<QPushButton *>("export"));
        auto *layers = w.findChild<QTreeWidget *>("layers");
        auto *textures = w.findChild<QTreeWidget *>("textures");
        QCOMPARE(layers->topLevelItemCount(), 5);
        QCOMPARE(textures->topLevelItemCount(), 6);
        QCOMPARE(layers->topLevelItem(1)->childCount(), 3);
        auto *canvas = w.findChild<QGraphicsView *>("canvas");
        const auto scale = canvas->transform().m11();
        w.findChild<QPushButton *>("plus")->click();
        QVERIFY(canvas->transform().m11() > scale);
        w.findChild<QPushButton *>("fit")->click();
        QCOMPARE(canvas->transform().m11(), scale);
        w.findChild<QPushButton *>("actual")->click();
        QVERIFY(qAbs(canvas->transform().m11() * canvas->devicePixelRatioF() - 1) < .001);
        w.findChild<QPushButton *>("fit")->click();
        capture(w, "scene");
        auto *properties = w.findChild<QTreeWidget *>("properties");
        QVERIFY(properties->isVisible());
        QVERIFY(properties->topLevelItemCount() > 4);
        auto switchTo = [&](const QString &option) {
            auto *action = w.findChild<QAction *>(option);
            QVERIFY(action);
            action->trigger();
            QVERIFY(action->isChecked());
            QCoreApplication::processEvents();
            QCOMPARE(w.image(), composite);
        };
        switchTo("light");
        capture(w, "studio-light");
        switchTo("classic");
        QVERIFY(!properties->isVisible());
        capture(w, "classic-light");
        switchTo("dark");
        capture(w, "classic-dark");
        switchTo("system");
        const bool systemLight = QApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
        QCOMPARE(w.palette().window().color().lightness() > 128, systemLight);
        switchTo("dark");
        switchTo("studio");
        QVERIFY(properties->isVisible());
        auto *cache = w.findChild<QPushButton *>("cache");
        cache->click();
        QVERIFY(w.findChild<QComboBox *>("limit")->isVisible());
        capture(w, "cache");
        cache->click();
        layers->setCurrentItem(layers->topLevelItem(0));
        layers->setCurrentItem(layers->topLevelItem(1)->child(0));
        QCOMPARE(w.image(), composite);
        w.findChild<QAction *>("layerPreview")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.image().isNull() && w.image() != composite);
        QCOMPARE(w.image().pixelColor(0, 0).alpha(), 0);
        const auto selected = w.image();
        w.findChild<QPushButton *>("actual")->click();
        w.findChild<QAction *>("classic")->trigger();
        w.findChild<QAction *>("light")->trigger();
        QCOMPARE(w.image(), selected);
        QCOMPARE(layers->currentItem(), layers->topLevelItem(1)->child(0));
        QVERIFY(qAbs(canvas->transform().m11() * canvas->devicePixelRatioF() - 1) < .001);
        w.findChild<QAction *>("dark")->trigger();
        w.findChild<QAction *>("studio")->trigger();
        w.findChild<QPushButton *>("fit")->click();
        capture(w, "layer");
        w.resize(960, 640);
        w.findChild<QTabBar *>("tabs")->setCurrentIndex(1);
        search->setText("sail");
        QVERIFY(textures->topLevelItem(0)->isHidden());
        search->clear();
        QVERIFY(!textures->topLevelItem(0)->isHidden());
        textures->setCurrentItem(textures->topLevelItem(3));
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.image().isNull());
        capture(w, "texture");
        w.findChild<QTabBar *>("tabs")->setCurrentIndex(0);
        layers->setCurrentItem(layers->topLevelItem(4));
        QTRY_VERIFY(!w.busy());
        w.findChild<QAction *>("layerPreview")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(),composite);
        QVERIFY(w.findChild<QPushButton *>("export")->isEnabled());
        capture(w, "unsupported");
        all->click();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(), composite);
        w.findChild<QPushButton *>("issues")->click();
        QVERIFY(w.findChild<QListWidget *>()->isVisible());
        capture(w, "diagnostics");
        w.open(dir.filePath("missing.pkg"));
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(), composite);
        w.findChild<QComboBox *>("limit")->setCurrentIndex(0);
        w.resize(740, 560);
        QVERIFY(!layers->isVisible());
        w.findChild<QPushButton *>("panel")->click();
        QVERIFY(layers->isVisible());
        w.findChild<QPushButton *>("panel")->click();
        capture(w, "compact");
    }

    void edit()
    {
        QTemporaryDir dir;
        const auto path = fixture(dir, true);
        gui::Window w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280, 820);
        w.show();
        w.open(path);
        QTRY_VERIFY(!w.busy());
        const auto original = w.image();
        auto *canvas = w.findChild<QGraphicsView *>("canvas");
        auto *view = canvas->viewport();
        auto *layers = w.findChild<QTreeWidget *>("layers");
        auto *x = w.findChild<QDoubleSpinBox *>("layerX");
        auto *y = w.findChild<QDoubleSpinBox *>("layerY");
        auto *sx = w.findChild<QDoubleSpinBox *>("layerScaleX");
        auto *sy = w.findChild<QDoubleSpinBox *>("layerScaleY");
        auto *rotation = w.findChild<QDoubleSpinBox *>("layerRotation");
        auto *opacity = w.findChild<QDoubleSpinBox *>("layerOpacity");
        auto *visible = w.findChild<QCheckBox *>("layerVisible");
        auto *undo = w.findChild<QAction *>("undo");
        auto *redo = w.findChild<QAction *>("redo");
        QVERIFY(!undo->isEnabled() && !redo->isEnabled());
        auto center = canvas->mapFromScene(805, 324);
        QTest::mouseClick(view, Qt::LeftButton, {}, center);
        QCOMPARE(layers->currentItem(), layers->topLevelItem(1)->child(0));
        QCOMPARE(x->value(), 805.);
        QCOMPARE(y->value(), 396.);
        QVERIFY(x->isVisible());
        QTest::mousePress(view, Qt::LeftButton, {}, center);
        QTest::mouseMove(view, center + QPoint(14, 4));
        QTest::mouseRelease(view, Qt::RightButton, {}, center + QPoint(14, 4));
        QVERIFY(!w.busy());
        QVERIFY(x->value() > 805 && y->value() < 396);
        QTest::mouseMove(view, center + QPoint(21, 7));
        QTest::mouseRelease(view, Qt::LeftButton, {}, center + QPoint(21, 7));
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.isWindowModified());
        QVERIFY(undo->isEnabled());
        auto edited = w.image();
        QVERIFY(edited != original);
        const auto finalX = x->value();
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!undo->isEnabled() && redo->isEnabled());
        QCOMPARE(x->value(), 805.);
        QCOMPARE(w.image(), original);
        redo->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(x->value(), finalX);
        QCOMPARE(w.image(), edited);
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QTest::mousePress(view, Qt::LeftButton, {}, center);
        QTest::mouseMove(view, center + QPoint(12, 8));
        QTest::keyClick(canvas, Qt::Key_Escape);
        QTest::mouseRelease(view, Qt::LeftButton, {}, center + QPoint(12, 8));
        QCOMPARE(x->value(), 805.);
        QVERIFY(!w.isWindowModified());
        const auto corner = canvas->mapFromScene(1070, 589);
        QTest::mousePress(view, Qt::LeftButton, {}, corner);
        QTest::mouseMove(view, corner - QPoint(28, 28));
        QTest::mouseRelease(view, Qt::LeftButton, {}, corner - QPoint(28, 28));
        QTRY_VERIFY(!w.busy());
        QVERIFY(sx->value() > .1 && sx->value() < .99);
        QCOMPARE(sx->value(), sy->value());
        const auto handle = canvas->mapFromScene(805, 324 - sx->value()*265) - QPoint(0,24);
        QTest::mousePress(view, Qt::LeftButton, {}, handle);
        QTest::mouseMove(view, handle + QPoint(29, 6));
        QTest::mouseRelease(view, Qt::LeftButton, {}, handle + QPoint(29, 6));
        QTRY_VERIFY(!w.busy());
        QVERIFY(rotation->value() < -1);
        opacity->setValue(72.5);
        QTest::keyClick(opacity, Qt::Key_Return);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(opacity->value(), 72.5);
        const auto faded = w.image();
        visible->click();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!visible->isChecked() && w.image() != faded);
        visible->click();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(), faded);
        x->setValue(790.);
        QTest::keyClick(x, Qt::Key_Return);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(x->value(), 790.);
        capture(w, "edit-studio");
        bool checked = false;
        QTimer poll;
        connect(&poll, &QTimer::timeout, &w, [&] {
            if (auto *dialog = w.findChild<QDialog *>("assetDialog")) {
                if (dialog->isVisible()) {
                    poll.stop();
                    auto *links = dialog->findChild<QTreeView *>("assetLinks");
                    checked = links && links->model()->rowCount() >= 3 &&
                              dialog->findChild<QPushButton *>("assetExtract");
                    capture(*dialog, "assets");
                    dialog->reject();
                }
            }
        });
        poll.start(40);
        w.findChild<QPushButton *>("layerAssets")->click();
        QTRY_VERIFY(!w.busy());
        QVERIFY(checked);
        w.findChild<QAction *>("classic")->trigger();
        w.findChild<QAction *>("light")->trigger();
        QCoreApplication::processEvents();
        QVERIFY(x->isVisible());
        QCOMPARE(x->value(), 790.);
        QTest::keyClick(canvas, Qt::Key_Right, Qt::ShiftModifier);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(x->value(), 800.);
        capture(w, "edit-classic");
        layers->setCurrentItem(layers->topLevelItem(5));
        auto *text = w.findChild<QPlainTextEdit *>("layerText");
        QCOMPARE(text->toPlainText(), QString("暮色湖湾"));
        auto before = w.image();
        text->setPlainText("山湖日落");
        w.findChild<QPushButton *>("applyText")->click();
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.image() != before);
        capture(w, "edit-text");
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(text->toPlainText(), QString("暮色湖湾"));
        QCOMPARE(w.image(), before);
        redo->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(text->toPlainText(), QString("山湖日落"));
        text->setPlainText("山湖日落\n第二行");
        const auto dest = dir.filePath("edited.pkg");
        w.savePackage(dest);
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        scene::Document doc(dest);
        QCOMPARE(doc.get(9, "/text/value").toString(), QString("山湖日落\n第二行"));
        QCOMPARE(doc.get(9, "/text/user").toString(), QString("caption"));
        const auto layer = Layout::from(doc).at(3);
        QCOMPARE(layer.pose.origin.x(), 800.);
        QCOMPARE(layer.pose.opacity, .725);
        QVERIFY(layer.pose.sx < 1 && layer.pose.rotation < -1);
        const auto saved = w.image();
        w.open(dest);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(), saved);
        QVERIFY(!undo->isEnabled());
    }

    void projectExport_data()
    {
        QTest::addColumn<QString>("layout");
        QTest::addColumn<QString>("format");
        QTest::addColumn<bool>("cover");
        QTest::newRow("studio-packed") << QString("studio") << QString("packed") << true;
        QTest::newRow("studio-loose") << QString("studio") << QString("loose") << false;
        QTest::newRow("classic-packed") << QString("classic") << QString("packed") << false;
        QTest::newRow("classic-loose") << QString("classic") << QString("loose") << true;
    }

    void projectExport()
    {
        QFETCH(QString, layout);
        QFETCH(QString, format);
        QFETCH(bool, cover);
        QTemporaryDir source, dir;
        QVERIFY(source.isValid() && dir.isValid());
        const auto path = fixture(source, true);
        const auto destination = dir.filePath("山湖日落");
        const auto occupied = dir.filePath("existing");
        QVERIFY(QDir().mkdir(occupied));
        pkg::writeNewFile(occupied + "/project.json", "keep");
        const auto mode = layout == "studio" ? "dark" : "light";
        gui::Window w(layout, mode);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280, 820);
        w.show();
        auto *action = w.findChild<QAction *>("exportProject");
        QVERIFY(action && !action->isEnabled());
        QCOMPARE(action->shortcut(), QKeySequence("Ctrl+Shift+E"));
        QCOMPARE(w.findChild<QAction *>("savePackage")->shortcut(), QKeySequence(QKeySequence::Save));
        w.open(path);
        QTRY_VERIFY(!w.busy());
        QVERIFY(action->isEnabled());
        auto *layers = w.findChild<QTreeWidget *>("layers");
        layers->setCurrentItem(layers->topLevelItem(5));
        auto *text = w.findChild<QPlainTextEdit *>("layerText");
        text->setPlainText("秋日湖湾");
        bool warned = false;
        QTimer::singleShot(0, &w, [&] {
            auto *dialog = w.findChild<QDialog *>();
            if (!dialog) return;
            warned = qobject_cast<QMessageBox *>(dialog) && dialog->windowTitle().contains("未应用");
            dialog->reject();
        });
        action->trigger();
        QVERIFY(warned && !w.busy());
        QCOMPARE(text->toPlainText(), QString("秋日湖湾"));
        w.findChild<QPushButton *>("applyText")->click();
        QTRY_VERIFY(!w.busy());
        const auto edited = w.image();
        QVERIFY(w.isWindowModified());
        auto *undo = w.findChild<QAction *>("undo");
        QVERIFY(undo->isEnabled());

        bool submitted = false;
        QTimer::singleShot(0, &w, [&] {
            auto *dialog = w.findChild<QDialog *>();
            QVERIFY(dialog);
            const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
            QCOMPARE(dialog->objectName(), QString("exportDialog"));
            auto *combo = dialog->findChild<QComboBox *>("exportFormat");
            auto *title = dialog->findChild<QLineEdit *>("exportTitle");
            auto *output = dialog->findChild<QLineEdit *>("exportDirectory");
            auto *preview = dialog->findChild<QCheckBox *>("exportPreview");
            auto *error = dialog->findChild<QLabel *>("exportError");
            auto *submit = dialog->findChild<QPushButton *>("exportConfirm");
            QVERIFY(combo && title && output && preview && error && submit);
            QVERIFY(preview->isChecked() && !submit->isEnabled());
            QCOMPARE(combo->currentData().toString(), QString("packed"));
            combo->setCurrentIndex(combo->findData(format));
            QCOMPARE(combo->currentData().toString(), format);
            title->setText("山湖日落 · 副本");
            preview->setChecked(cover);
            output->setText(occupied);
            submit->click();
            QVERIFY(dialog->isVisible() && error->isVisible() && error->text().contains("已存在"));
            if (cover) {
                // Capture synthetic paths only, never the system temporary directory.
                output->setText(QDir::toNativeSeparators("D:/Projects/山湖日落"));
                capture(*dialog, "export-" + layout);
            }
            output->setText(destination);
            QVERIFY(!error->isVisible() && submit->isEnabled());
            submit->click();
            submitted = dialog->result() == QDialog::Accepted;
        });
        action->trigger();
        QVERIFY(submitted && w.busy() && !action->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 15000);
        QVERIFY(w.findChild<QLabel *>("status")->text().startsWith("已导出项目"));
        QVERIFY(w.isWindowModified() && undo->isEnabled() && action->isEnabled());
        QCOMPARE(w.image(), edited);
        QCOMPARE(layers->currentItem(), layers->topLevelItem(5));
        QFile original(occupied + "/project.json");
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("keep"));
        const auto descriptor = destination + "/project.json";
        QFile meta(descriptor);
        QVERIFY(meta.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(meta.readAll()).object().value("title").toString(), QString("山湖日落 · 副本"));
        QCOMPARE(QFileInfo::exists(destination + "/scene.pkg"), format == "packed");
        QCOMPARE(QFileInfo::exists(destination + "/scene.json"), format == "loose");
        QCOMPARE(QFileInfo::exists(destination + "/wpe-package.json"), format == "loose");
        QCOMPARE(QFileInfo::exists(destination + "/preview.png"), cover);
        if (cover) QVERIFY(!QImage(destination + "/preview.png").isNull());
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        QCOMPARE(text->toPlainText(), QString("暮色湖湾"));
        scene::Document exported(descriptor);
        QCOMPARE(exported.get(9, "/text/value").toString(), QString("秋日湖湾"));
        QCOMPARE(exported.get(9, "/text/user").toString(), QString("caption"));
        gui::Window reopened(layout, mode);
        reopened.setAttribute(Qt::WA_DontShowOnScreen);
        reopened.show();
        reopened.open(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.busy(), 15000);
        QCOMPARE(reopened.image(), edited);
        QVERIFY(!reopened.isWindowModified());
        QVERIFY(!reopened.findChild<QAction *>("undo")->isEnabled());
    }

    void blockBrokenParticles()
    {
#ifdef Q_OS_WIN
        // An inert file in a new private directory cannot match a running
        // player. Dependency failure must precede even the process lookup.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto exe=dir.filePath("wallpaper64.exe");
        pkg::writeNewFile(exe,"not an executable");
        scene::Document doc("Offline check",640,360,"#000000");
        doc.appendLayer({{"particle","particles/missing.json"},{"id",31}},{});
        const auto status=doc.status();
        NativePreview preview;
        QString message;
        try { preview.start(doc,exe,QSize(640,360),dir.path()); }
        catch (const pkg::Error &error) { message=QString::fromUtf8(error.what()); }
        QVERIFY2(message.contains("particles/missing.json") && message.contains("31"),qPrintable(message));
        QCOMPARE(doc.status(),status);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Dirs|QDir::NoDotAndDotDot).size(),0);
#endif
    }

    void badPlayer()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        gui::Window w;
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280, 820);
        w.show();
        w.open(fixture(dir));
        QTRY_VERIFY(!w.busy());
        auto *layers = w.findChild<QTreeWidget *>("layers");
        auto *canvas = w.findChild<QGraphicsView *>("canvas");
        auto *toggle = w.findChild<QPushButton *>("nativeToggle");
        auto *focus = w.findChild<QAction *>("nativeFocus");
        auto *undo = w.findChild<QAction *>("undo");
        QVERIFY(toggle && toggle->isEnabled() && focus && !focus->isEnabled());
        const auto pristine = w.image();
        auto *sun = layers->topLevelItem(1)->child(0);
        layers->setCurrentItem(sun);
        auto *visible = w.findChild<QCheckBox *>("layerVisible");
        visible->click();
        QTRY_VERIFY(!w.busy());
        const auto edited = w.image();
        QVERIFY(edited != pristine && w.isWindowModified() && undo->isEnabled());
        w.findChild<QPushButton *>("actual")->click();
        const auto zoom = canvas->transform();
        w.startNative(dir.filePath("missing/wallpaper64.exe"));
        QVERIFY(w.nativeActive() && w.image().isNull());
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(), 10000);
        QVERIFY(!w.findChild<QLabel *>("status")->toolTip().isEmpty());
        QVERIFY(!w.findChild<QWidget *>("nativeSurface")->isVisible());
        QVERIFY(canvas->isVisible() && toggle->isEnabled() && !focus->isEnabled());
        QVERIFY(visible->isEnabled() && !visible->isChecked());
        QVERIFY(w.isWindowModified() && undo->isEnabled());
        QCOMPARE(layers->currentItem(), sun);
        QCOMPARE(canvas->transform(), zoom);
        QCOMPARE(w.image(), edited);
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        QCOMPARE(w.image(), pristine);
    }

    void imageInputs()
    {
        QTemporaryDir temp;
        scene::Document doc("Images", 64, 64, "#123456");
        QImage image(127, 53, QImage::Format_RGBA8888);
        image.fill(QColor(120, 220, 44, 127));
        image.setPixelColor(0, 0, Qt::red);
        image.setPixelColor(126, 52, Qt::blue);
        int n = 0;
        for (const auto &ext : {"png", "jpg", "bmp"}) {
            const auto path = temp.filePath(QString("素材.") + ext);
            QVERIFY(image.save(path));
            const QImage expected(path);
            const auto info = scene::importImage(doc, path);
            const auto id = info.value("id").toInteger();
            QCOMPARE(id, ++n);
            QCOMPARE(info.value("name").toString(), "素材");
            QCOMPARE(info.value("scale").toDouble(), 64. / 127);
            Renderer renderer(doc);
            comparePixels(expected, renderer.layer(id, 0).pixels);
            if (id == 1) comparePixels(image, expected);
            QCOMPARE(renderer.textures.list().size(), n);
        }
        const auto out = temp.filePath("new.pkg");
        doc.save(out);
        scene::Document opened(out);
        Renderer rendered(opened);
        comparePixels(image, rendered.layer(1, 0).pixels);
        QCOMPARE(opened.assets().entries().size(), 10);
    }

    void authoring_data() { nativePreview_data(); }

    void authoring()
    {
        QFETCH(QString, layout);
        QFETCH(QString, theme);
        QTemporaryDir dir;
        // Only use the geometric fixture to make our own ordinary PNG.
        // The new document never reads the fixture package or its metadata.
        scene::Document reference(fixture(dir));
        Renderer renderer(reference);
        const auto art = renderer.scene(0).pixels;
        const auto output = qEnvironmentVariable("WPE_TEST_CAPTURES");
        if (!output.isEmpty()) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(art.save(QDir(output).filePath("landscape.png")));
        }
        const auto imageFile = dir.filePath("暮色湖湾.png");
        QVERIFY(art.save(imageFile));
        const auto library = qEnvironmentVariable("WPE_TEST_ASSETS");
        const auto oldFormat = QSettings::defaultFormat();
        const auto restore = qScopeGuard([&] { QSettings::setDefaultFormat(oldFormat); });
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        if (!library.isEmpty()) QSettings().setValue("assetRoot", library);
        gui::Window w(layout, theme);
        w.resize(1280, 820);
        w.show();
        auto action = [&](const char *key) { return w.findChild<QAction *>(key); };
        auto *create = action("newScene");
        auto *add = action("importImage");
        auto *effect = action("addEffect");
        QVERIFY(create && add && effect && !add->isEnabled() && !effect->isEnabled());
        bool created = false;
        QTimer::singleShot(50, &w, [&] {
            auto *dialog = w.findChild<QDialog *>("newSceneDialog");
            if (!dialog) return;
            QTimer::singleShot(3000, dialog, &QDialog::reject);
            dialog->findChild<QLineEdit *>("sceneTitle")->setText("暮色湖湾");
            dialog->findChild<QSpinBox *>("sceneWidth")->setValue(1280);
            dialog->findChild<QSpinBox *>("sceneHeight")->setValue(720);
            auto *hex = dialog->findChild<QLineEdit *>("sceneBackground");
            auto *confirm = dialog->findChild<QPushButton *>("createConfirm");
            hex->setText("#oops");
            QVERIFY(!confirm->isEnabled());
            hex->setText("#20252b");
            capture(*dialog, "create-" + layout);
            created = true;
            confirm->click();
        });
        create->trigger();
        QVERIFY(created);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image().size(), art.size());
        QCOMPARE(w.image().pixelColor(47, 19), QColor("#20252b"));
        QVERIFY(add->isEnabled() && !effect->isEnabled());
        w.importPicture(imageFile);
        QTRY_VERIFY(!w.busy());
        auto *layers = w.findChild<QTreeWidget *>("layers");
        auto *textures = w.findChild<QTreeWidget *>("textures");
        QCOMPARE(layers->topLevelItemCount(), 1);
        QCOMPARE(textures->topLevelItemCount(), 1);
        QCOMPARE(layers->currentItem(), layers->topLevelItem(0));
        QVERIFY(effect->isEnabled());
        comparePixels(art, w.image());
        capture(w, "author-" + layout);
        action("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(textures->topLevelItemCount(), 0);
        QCOMPARE(layers->topLevelItemCount(), 0);
        QVERIFY(!effect->isEnabled());
        action("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(effect->isEnabled());
        comparePixels(art, w.image());
        if (library.isEmpty()) return;
        bool added = false;
        QTimer poll;
        connect(&poll, &QTimer::timeout, &w, [&] {
            auto *dialog = w.findChild<QDialog *>("effectDialog");
            if (!dialog) return;
            poll.stop();
            QTimer::singleShot(4000, dialog, &QDialog::reject);
            auto *search = dialog->findChild<QLineEdit *>("effectSearch");
            auto *confirm = dialog->findChild<QPushButton *>("createConfirm");
            search->setText("_nothing_");
            QVERIFY(!confirm->isEnabled());
            search->setText("scroll");
            auto *list = dialog->findChild<QListWidget *>("effectList");
            const auto row = list->currentRow();
            search->clear();
            list->setCurrentRow(row);
            auto *speed = dialog->findChild<QDoubleSpinBox *>("effect_speedx");
            QVERIFY(speed);
            speed->setValue(0.3);
            dialog->findChild<QDoubleSpinBox *>("effect_speedy")->setValue(0);
            auto *repeat = dialog->findChild<QLineEdit *>("effect_repeat");
            QVERIFY(repeat);
            repeat->setText("invalid");
            QVERIFY(!confirm->isEnabled());
            repeat->setText("1 1");
            QVERIFY(confirm->isEnabled());
            capture(*dialog, "effect-" + layout);
            added = true;
            confirm->click();
        });
        poll.start(60);
        effect->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(added && !w.busy(), 10000);
        comparePixels(art, w.image());
        const auto file = dir.filePath("saved.pkg");
        w.savePackage(file);
        QTRY_VERIFY(!w.busy());
        scene::Document reopened(file);
        QCOMPARE(reopened.get(1, "/effects/0/passes/0/constantshadervalues/speedx").toDouble(), 0.3);
        QCOMPARE(reopened.get(1, "/effects/0/passes/0/constantshadervalues/speedy").toDouble(), 0.);
        QVERIFY(action("nativeToggleAction")->isEnabled());
    }

    void nativePreview_data()
    {
        QTest::addColumn<QString>("layout");
        QTest::addColumn<QString>("theme");
        QTest::newRow("studio-dark") << QString("studio") << QString("dark");
        QTest::newRow("classic-light") << QString("classic") << QString("light");
    }

    void propertyDialog_data() { nativePreview_data(); }
    void propertyDialog()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        const auto fmt=QSettings::defaultFormat();
        auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        scene::Document blank("Sky",640,360,"#345678");
        const auto source=dir.filePath("scene.pkg");
        blank.save(source);
        pkg::writeNewFile(dir.filePath("project.json"),R"({"type":"scene","file":"scene.json","general":{"properties":{
          "clock":{"type":"bool","text":"<b>显示时钟</b>","value":true,"order":100},
          "brightness":{"type":"slider","text":"天空亮度","min":0,"max":1,"step":0.01,"precision":2,"value":0.85,"order":101},
          "clouds":{"type":"slider","text":"云层速度","min":0,"max":5,"step":0.1,"precision":1,"value":1.2,"order":102},
          "color":{"type":"color","text":"星光颜色","value":"0.25 0.73 0.92","order":103},
          "time":{"type":"combo","text":"时间格式","value":"24","options":[{"value":"12","label":"12 小时"},{"value":"24","label":"24 小时"}],"condition":"clock.value","order":104},
          "caption":{"type":"textinput","text":"标题","value":"暮色湖湾","order":105},
          "follow":{"type":"bool","text":"视差跟随鼠标","value":false,"order":106}
        }}})");
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280,820);
        w.show();
        auto act=[&](const char *name){return w.findChild<QAction *>(name);};
        w.open(source);
        QTRY_VERIFY(!w.busy());
        auto *action=act("projectProperties");
        QVERIFY(action && action->isEnabled());
        auto open=[&](double expected,bool apply) {
            bool done=false;
            QTimer poll;
            connect(&poll,&QTimer::timeout,&w,[&] {
                auto *dialog=w.findChild<QDialog *>("propertyDialog");
                if (!dialog || !dialog->isVisible()) return;
                poll.stop();
                QTimer::singleShot(5000,dialog,&QDialog::reject);
                auto *list=dialog->findChild<QTreeWidget *>("controlList");
                auto *value=dialog->findChild<QDoubleSpinBox *>("propertyNumber");
                auto *filter=dialog->findChild<QLineEdit *>("propertyFilter");
                auto *submit=dialog->findChild<QPushButton *>("applyProperties");
                auto *revert=dialog->findChild<QPushButton *>("revertProperty");
                QVERIFY(list && value && filter && submit && revert);
                QCOMPARE(list->topLevelItemCount(),7);
                QCOMPARE(list->topLevelItem(0)->text(0),QString("显示时钟"));
                filter->setText("brightness");
                QCOMPARE(list->currentItem(),list->topLevelItem(1));
                QCOMPARE(value->value(),expected);
                filter->clear();
                value->setValue(.15);
                QVERIFY(submit->isEnabled());
                revert->click();
                QVERIFY(!submit->isEnabled());
                value->setValue(apply ? .62 : .9);
                if (apply) capture(*dialog,"properties-"+layout+"-"+theme);
                done=true;
                if (apply) submit->click(); else dialog->reject();
            });
            poll.start(20);
            action->trigger();
            QVERIFY(done);
            QTRY_VERIFY(!w.busy());
        };
        open(.85,true);
        QVERIFY(w.isWindowModified());
        QVERIFY(act("savePackage")->text().contains("完整工程"));
        open(.62,false);
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        open(.85,false);
        act("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        open(.62,false);
    }

    void directWeb_data() { nativePreview_data(); extraWallpaperThemes(); }
    void directWeb()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto original=fixture(dir);
        gui::Window window(layout,theme);
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1260,732);
        window.show();
        window.open(original);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(),15000);
        const auto sceneImage=window.image();
        QVERIFY(!sceneImage.isNull());
        QCOMPARE(window.findChild<QAction *>("editWebWallpaper")->shortcut(),QKeySequence("Ctrl+Shift+W"));
        QCOMPARE(window.findChild<QAction *>("newWebWallpaper")->shortcut(),QKeySequence("Ctrl+Alt+W"));
        window.openWallpaper({},true,"海岸晨光");
        auto find=[&]{return dynamic_cast<gui::WallpaperDialog *>(window.findChild<QDialog *>("wallpaperEditor"));};
        auto *d=find();
        QVERIFY(d);
        auto btn=[&](const char *name){return d->findChild<QPushButton *>(name);};
        auto label=[&](const char *name){return d->findChild<QLabel *>(name);};
        auto *pane=dynamic_cast<gui::WebPane *>(d->findChild<QWidget *>("webPane"));
        auto *text=d->findChild<QPlainTextEdit *>("webText");
        auto *files=d->findChild<QTreeWidget *>("webFiles");
        auto *links=d->findChild<QTreeWidget *>("webLinks");
        auto *title=d->findChild<QLineEdit *>("wallpaperTitle");
        auto *play=btn("wpPlay");
        auto *live=d->findChild<QWidget *>("wallpaperNative");
        QVERIFY(pane && text && files && links && play && live && title);
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),15000);
        QCOMPARE(d->status()["type"],"web");
        QCOMPARE(d->status()["resources"],3);
        QCOMPARE(files->topLevelItemCount(),3);
        QCOMPARE(links->topLevelItemCount(),2);
        QVERIFY(text->toPlainText().contains("main.js"));
        QTRY_COMPARE(label("webDiagnostics")->text(),"HTML");
        title->setText("临时标题");
        QVERIFY(text->isReadOnly());
        btn("wallpaperReset")->click();
        QVERIFY(!text->isReadOnly());
        const auto code=text->toPlainText();
        text->appendPlainText("<script>let x = ;</script>");
        QTRY_VERIFY(label("webDiagnostics")->text().contains("语法"));
        QVERIFY(!btn("wpSave")->isEnabled() && !play->isEnabled() && !title->isEnabled());
        QVERIFY(!files->isEnabled());
        pane->openFile("main.js");
        QVERIFY(!d->busy() && text->toPlainText().contains("let x"));
        btn("webRestore")->click();
        QCOMPARE(text->toPlainText(),code);
        text->appendPlainText("<img src=\"../not-local.png\">");
        btn("webApply")->click();
        QTRY_VERIFY(!d->busy());
        QVERIFY(!play->isEnabled() && label("webSummary")->text().contains("越界"));
        btn("wpUndo")->click();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(text->toPlainText(),code);
        QVERIFY(play->isEnabled());
        auto html=code;
        html.replace("<body></body>","<body>\n    <div id=\"beacon\"></div>\n</body>");
        text->setPlainText(html);
        text->setFocus();
        QTest::keyClick(text,Qt::Key_Return,Qt::ControlModifier);
        QTRY_VERIFY(!pane->pending());
        QTRY_VERIFY(!d->busy());
        links->itemActivated(links->topLevelItem(0),0);
        QTRY_VERIFY(!d->busy());
        QVERIFY(text->textCursor().position()>0);
        files->setCurrentItem(files->findItems("style.css",Qt::MatchExactly).first());
        QTRY_VERIFY(!d->busy());
        const QString style="body {\n    margin: 0;\n    overflow: hidden;\n}\n\n"
            "#beacon {\n    position: absolute;\n    top: 25%;\n    left: 40%;\n"
            "    width: 20%;\n    height: 50%;\n    background: #e67731;\n}\n\n"
            "#beacon.lit {\n    background: #29bc81;\n}\n";
        text->setPlainText(style);
        btn("webApply")->click();
        QTRY_VERIFY(!d->busy());
        pane->openFile("main.js");
        QTRY_VERIFY(!d->busy());
        auto script=text->toPlainText();
        QVERIFY(script.contains("wallpaperPropertyListener"));
        script+="\nconst beacon = document.getElementById('beacon');\n"
                "window.setInterval(() => {\n    beacon.classList.toggle('lit');\n}, 400);\n";
        text->setPlainText(script);
        btn("webApply")->click();
        QTRY_VERIFY(!d->busy());
        btn("wpUndo")->click();
        QTRY_VERIFY(!d->busy());
        QVERIFY(!text->toPlainText().contains("setInterval"));
        btn("wpRedo")->click();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(text->toPlainText(),script);
        pane->addFile("parts/page.html");
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["resources"],4);
        auto *entry=d->findChild<QAction *>("webSetEntry");
        QVERIFY(entry && entry->isEnabled());
        entry->trigger();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["file"],"parts/page.html");
        btn("wpUndo")->click();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["file"],"index.html");
        pane->removeFile();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["resources"],3);
        const auto cover=dir.filePath("晨光.png");
        QVERIFY(moviefixture::draw(72).save(cover));
        d->changeCover(cover);
        QTRY_VERIFY(!d->busy());
        d->findChild<QPlainTextEdit *>("wallpaperDescription")->setPlainText("清晨的海岸，信标每隔 400 毫秒切换一次颜色。");
        d->findChild<QPlainTextEdit *>("wallpaperTags")->setPlainText("风景\n海岸");
        btn("wallpaperApply")->click();
        QTRY_VERIFY(!d->busy());
        pane->openFile("style.css",style.indexOf("left:"));
        QTRY_VERIFY(!d->busy());
        QTRY_COMPARE(label("webDiagnostics")->text(),"CSS");
        const auto size=d->size();
        d->resize(900,500);
        QCoreApplication::processEvents();
        QVERIFY2(d->width()<=934 && d->height()<=530,qPrintable(QString("%1x%2").arg(d->width()).arg(d->height())));
        QVERIFY(text->width()>=320 && text->height()>=110);
        QVERIFY(btn("wpSave")->mapTo(d,QPoint()).y()+btn("wpSave")->height()<=d->height());
        d->resize(size);
        text->setFocus();
        QTest::qWait(75);
        capture(*d,"web-"+layout+"-"+theme);
        auto *search=d->findChild<QLineEdit *>("webFind");
        search->setText("#beacon.lit");
        search->returnPressed();
        QCOMPARE(text->textCursor().selectedText(),"#beacon.lit");
        const auto big=dir.filePath("large.js");
        pkg::writeNewFile(big,QByteArray(65535,'x')+QString("🌕").toUtf8()+";\n");
        pane->addFile("assets/data.js",big);
        QTRY_VERIFY(!d->busy());
        QCOMPARE(text->toPlainText().size(),65535);
        QVERIFY(btn("webNext")->isVisible() && btn("webNext")->isEnabled());
        btn("webNext")->click();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(text->toPlainText(),QString("🌕;\n"));
        btn("webPrevious")->click();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(text->toPlainText().size(),65535);
        pane->openFile("assets/data.js",65536);
        QTRY_VERIFY(!d->busy());
        QVERIFY(text->toPlainText().startsWith("🌕"));
        pane->replaceFile(cover);
        QTRY_VERIFY(!d->busy());
        QVERIFY(text->isReadOnly());
        pane->removeFile();
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["resources"],4);
        d->saveAs(dir.filePath("网页工程"));
        QTRY_VERIFY(!d->busy());
        QVERIFY2(!d->status()["dirty"].toBool(),qPrintable(label("wallpaperMessage")->text()));
        project::Wallpaper saved(dir.filePath("网页工程"),"web");
        QCOMPARE(saved.webPage("main.js")["text"],script);
        QCOMPARE(saved.webPage("style.css")["text"],style);
        const auto player=qEnvironmentVariable("WPE_TEST_PLAYER");
        if (!player.isEmpty() && qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1) {
            d->playTrusted(player);
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),30000);
            QVERIFY2(d->playing(),qPrintable(label("wallpaperMessage")->text()));
            QTRY_VERIFY_WITH_TIMEOUT(live->property("hasFrame").toBool(),15000);
            int orange=0,green=0,flips=0,previous=0;
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed()<3500) {
                QTest::qWait(65);
                QVERIFY(d->playing() && !btn("wpSave")->isEnabled());
                const auto image=live->grab().toImage();
                const auto center=image.pixelColor(image.width()/2,image.height()/2);
                const auto edge=image.pixelColor(image.width()/4,image.height()/2);
                const int state=(center.red()>180 && center.green()<155) ? 1 :
                            (center.green()>160 && center.red()<146 ? 2 : 0);
                if (!previous && !state) continue;
                QVERIFY(state && edge.blue()>edge.red() && edge.blue()<100);
                orange+=state==1;
                green+=state==2;
                if (previous && state!=previous) ++flips;
                previous=state;
            }
            d->stop();
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),20000);
            QVERIFY(!d->playing());
            qInfo()<<"Web GUI"<<layout<<"orange"<<orange<<"green"<<green<<"transitions"<<flips;
            QVERIFY(orange>=10 && green>=10 && flips>=5);
        }
        d->close();
        QTRY_VERIFY(!find());
        window.openWallpaper(dir.filePath("网页工程/project.json"),true);
        d=find();
        QVERIFY(d);
        QTRY_VERIFY(!d->busy());
        QCOMPARE(d->status()["file"],"index.html");
        QVERIFY(!d->status()["dirty"].toBool());
        d->close();
        QTRY_VERIFY(!find());
        QCOMPARE(window.image(),sceneImage);
    }

    void directVideo_data() { nativePreview_data(); extraWallpaperThemes(); }
    void directVideo()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto original=fixture(dir);
        const auto path=dir.filePath("海湾日落.mp4");
        const auto cover=dir.filePath("岸线.png");
        QVERIFY(moviefixture::write(path,2));
        QVERIFY(moviefixture::draw(45).save(cover));
        gui::Window window(layout,theme);
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1260,732);
        window.show();
        window.open(original);
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(),15000);
        const auto sceneImage=window.image();
        QVERIFY(!sceneImage.isNull());
        const auto action=window.findChild<QAction *>("editVideoWallpaper");
        QVERIFY(action && action->isEnabled());
        QCOMPARE(action->shortcut(),QKeySequence("Ctrl+Shift+V"));
        QCOMPARE(window.findChild<QAction *>("importVideo")->shortcut(),QKeySequence("Ctrl+Alt+V"));
        window.openWallpaper(path);
        auto *d=dynamic_cast<gui::WallpaperDialog *>(window.findChild<QDialog *>("wallpaperEditor"));
        QVERIFY(d);
        auto btn=[d](const char *name){return d->findChild<QPushButton *>(name);};
        auto spin=[d](const char *name){return d->findChild<QSpinBox *>(name);};
        const auto frame=d->findChild<QWidget *>("movieFrame");
        const auto live=d->findChild<QWidget *>("wallpaperNative");
        const auto feedback=d->findChild<QLabel *>("wallpaperMessage");
        QVERIFY(frame && live && feedback);
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),15000);
        QVERIFY2(frame->property("hasFrame").toBool(),qPrintable(feedback->text()));
        QCOMPARE(d->status()["title"],"海湾日落");
        QCOMPARE(d->status()["video"].toObject()["audioTracks"],2);
        const auto title=d->findChild<QLineEdit *>("wallpaperTitle");
        QTest::keyClicks(title,"io");
        QCOMPARE(spin("movieOut")->value(),4000);
        title->setText("海湾日落 · 片段");
        auto *desc=d->findChild<QPlainTextEdit *>("wallpaperDescription");
        desc->setPlainText("日落穿过远山，水面渐渐暗下来。");
        d->findChild<QPlainTextEdit *>("wallpaperTags")->setPlainText("风景\n海岸");
        QVERIFY(!btn("wpPlay")->isEnabled() && !btn("wpSave")->isEnabled());
        btn("wallpaperApply")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),6000);
        QCOMPARE(d->status()["undoCount"],1);
        d->changeCover(cover);
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),6000);
        QCOMPARE(d->status()["preview"],"preview.png");
        QVERIFY(!d->findChild<QLabel *>("wallpaperCover")->pixmap().isNull());
        auto *position=spin("moviePosition");
        auto *view=d->findChild<QComboBox *>("movieView");
        auto *audio=d->findChild<QComboBox *>("movieAudio");
        QCOMPARE(audio->count(),4);
        QCOMPARE(position->maximum(),3999);
        position->setValue(3000);
        QTest::keyClick(position,Qt::Key_O);
        position->setValue(3200);
        btn("movieMarkIn")->click();
        QVERIFY(!btn("movieTrim")->isEnabled());
        QVERIFY(!btn("wpUndo")->isEnabled() && !title->isEnabled());
        position->setValue(1000);
        position->setFocus();
        QTest::keyClick(position,Qt::Key_I);
        QCOMPARE(spin("movieIn")->value(),1000);
        QCOMPARE(spin("movieOut")->value(),3000);
        audio->setCurrentIndex(audio->findData(-1));
        QVERIFY(btn("movieTrim")->isEnabled());
        position->setValue(1900);
        QTest::qWait(190);
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),10000);
        QVERIFY(frame->property("hasFrame").toBool());
        const auto dimensions=d->size();
        d->resize(820,452);
        QCoreApplication::processEvents();
        QVERIFY2(d->width()<=850 && d->height()<=500,qPrintable(QString("%1x%2").arg(d->width()).arg(d->height())));
        QVERIFY(frame->width()>=300 && frame->height()>=126);
        QVERIFY(btn("movieTrim")->mapTo(d,QPoint()).y()+btn("movieTrim")->height()<=d->height());
        d->resize(dimensions);
        capture(*d,"direct-video-"+layout+"-"+theme);
        btn("movieTrim")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),25000);
        QCOMPARE(d->status()["video"].toObject()["durationMs"],2000);
        QCOMPARE(d->status()["video"].toObject()["audioTracks"],0);
        QCOMPARE(view->currentIndex(),1);
        QCOMPARE(position->maximum(),1999);
        QCOMPARE(audio->currentData().toInt(),-1);
        btn("wpUndo")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),8000);
        QCOMPARE(d->status()["video"].toObject()["durationMs"],4000);
        btn("wpRedo")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),8000);
        QCOMPARE(d->status()["video"].toObject()["durationMs"],2000);
        d->saveAs(dir.filePath("输出"));
        QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),8000);
        QVERIFY2(!d->status()["dirty"].toBool(),qPrintable(feedback->text()));
        project::Wallpaper exported(dir.filePath("输出"));
        QCOMPARE(exported.status()["video"],d->status()["video"]);
        QCOMPARE(exported.status()["tags"].toArray().size(),2);
        QCOMPARE(exported.cover().size(),QSize(320,180));
        auto player=qEnvironmentVariable("WPE_TEST_PLAYER");
        if (!player.isEmpty() && qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")==1) {
            // Only this generated silent clip. Check the sun's motion inside
            // the cropped time interval, in the actual Qt widget pixels.
            d->playTrusted(player);
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),30000);
            QVERIFY2(d->playing(),qPrintable(feedback->text()));
            QVERIFY(!btn("wpSave")->isEnabled());
            QTRY_VERIFY_WITH_TIMEOUT(live->property("hasFrame").toBool(),15000);
            int count=0;
            double low=320,high=0;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed()<3600) {
                QTest::qWait(65);
                QVERIFY(d->playing());
                const auto image=live->grab().toImage();
                QRect r(QPoint(),QSize(320,180).scaled(image.size(),Qt::KeepAspectRatio));
                r.moveCenter(image.rect().center());
                const auto scaled=image.copy(r).scaled(320,180,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
                int n=0;
                double sum=0;
                for (int y=40;y<80;++y)
                    for (int x=0;x<320;++x) {
                        auto pixel=scaled.pixel(x,y);
                        if (qRed(pixel)>230 && qGreen(pixel)>215) {++n; sum+=x+.5;}
                    }
                if (!count && n==0) continue;
                QVERIFY2(n>530 && n<820,qPrintable(QString::number(n)));
                const auto center=sum/n;
                low=qMin(center,low);
                high=qMax(center,high);
                ++count;
            }
            d->stop();
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),20000);
            QVERIFY(!d->playing());
            qInfo()<<"Video GUI"<<layout<<count<<"frames, x range"<<low<<high;
            QVERIFY(count>=24 && low>=96 && low<=104 && high>=190 && high<=198);
        }
        d->close();
        QTRY_VERIFY(!window.findChild<QDialog *>("wallpaperEditor"));
        QCOMPARE(window.image(),sceneImage);
        window.openWallpaper(cover);
        QTRY_VERIFY(window.findChild<QDialog *>("wallpaperEditor"));
        d=dynamic_cast<gui::WallpaperDialog *>(window.findChild<QDialog *>("wallpaperEditor"));
        QTRY_VERIFY(!d->busy());
        QVERIFY(d->status().isEmpty());
        QVERIFY(!d->findChild<QPushButton *>("wpSave")->isEnabled());
        d->close();
    }

    void wallpaperRecovery_data() { nativePreview_data(); extraWallpaperThemes(); }
    void wallpaperRecovery()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto format=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(format);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("web/checkpointSeconds",5);
        const auto original=fixture(dir);
        const auto movie=dir.filePath("海湾日落.mp4");
        QVERIFY(moviefixture::write(movie,0));
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1172,730);
        w.enableRecovery(dir.path(),60);
        w.show();
        w.open(original);
        auto action=[&](const char *name){return w.findChild<QAction *>(name);};
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && action("saveCheckpoint")->isEnabled(),15000);
        const auto image=w.image();
        const auto caption=w.windowTitle();
        QVERIFY(!image.isNull());
        auto editor=[&]{return dynamic_cast<gui::WallpaperDialog *>(w.findChild<QDialog *>("wallpaperEditor"));};
        auto manager=[&]{return w.findChild<QDialog *>("projectRecovery");};
        for (const bool web : {false,true}) {
            const auto type=web ? QString("web") : QString("video");
            const auto title=web ? QString("海岸晨光 · 网页") : QString("海湾日落 · 片段");
            if (web) w.openWallpaper({},true,"海岸晨光");
            else w.openWallpaper(movie);
            auto *d=editor();
            QVERIFY(d);
            auto button=[&](const char *name){return d->findChild<QPushButton *>(name);};
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),15000);
            auto *backup=button("wpCheckpoint");
            auto *label=d->findChild<QLabel *>("wallpaperMessage");
            QVERIFY(backup && backup->isVisible() && backup->isEnabled() && label);
            d->findChild<QLineEdit *>("wallpaperTitle")->setText(title);
            QVERIFY(!backup->isEnabled());
            button("wallpaperApply")->click();
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy() && backup->isEnabled(),6000);
            const auto before=d->status();
            QVERIFY(before["dirty"].toBool());
            if (web) {
                scene::Recovery readOnly({},scene::Recovery::Kind::Web);
                readOnly.configure(dir.path(),0);
                QTRY_VERIFY_WITH_TIMEOUT(!readOnly.list().isEmpty(),12000);
                const auto automatic=readOnly.list().first().toObject();
                QVERIFY(automatic["automatic"].toBool() && automatic["active"].toBool());
            }
            QSignalSpy clicked(backup,&QPushButton::clicked);
            if (web) backup->click();
            else {
                // The Windows test never raises an HWND. Give the modal dialog
                // Qt's internal shortcut focus without activating it on the desktop.
                QVERIFY(d->testAttribute(Qt::WA_DontShowOnScreen));
                QT_WARNING_PUSH
                QT_WARNING_DISABLE_DEPRECATED
                QApplication::setActiveWindow(d);
                QT_WARNING_POP
                QCOMPARE(QApplication::activeWindow(),d);
                QTest::keyClick(d,Qt::Key_S,Qt::ControlModifier|Qt::AltModifier);
            }
            QCOMPARE(clicked.count(),1);
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy(),10000);
            QVERIFY2(label->text().contains("恢复点已创建"),qPrintable(label->text()));
            QCOMPARE(d->status(),before);
            QVERIFY(!d->playing() && label->isVisible());
            capture(*d,"backup-"+type+"-"+suffix);
            d->saveAs(dir.filePath("saved-"+type));
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy() && !d->status()["dirty"].toBool(),10000);
            d->reject();
            QTRY_VERIFY(!editor());
            if (!web) QVERIFY(QFile::rename(movie,dir.filePath("moved.mp4")));
            action("projectHistory")->trigger();
            QTRY_VERIFY(manager());
            auto *m=manager();
            auto *kinds=m->findChild<QComboBox *>("recoveryType");
            auto *tabs=m->findChild<QTabBar *>("recoveryTabs");
            auto *list=m->findChild<QTreeWidget *>("recoveryList");
            auto *interval=m->findChild<QSpinBox *>("recoverySeconds");
            auto *info=m->findChild<QLabel *>("recoveryInfo");
            auto command=[&](const char *name){return m->findChild<QPushButton *>(name);};
            QVERIFY(kinds && tabs && list && interval && info);
            QTRY_VERIFY(kinds->isEnabled());
            QCOMPARE(kinds->currentData().toString(),"scene");
            QCOMPARE(list->topLevelItemCount(),0);
            QCOMPARE(interval->value(),60);
            kinds->setCurrentIndex(kinds->findData(type));
            QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==1);
            QCOMPARE(list->currentItem()->text(0),title);
            QCOMPARE(interval->value(),web ? 5 : 60);
            QVERIFY(!command("checkpointNow")->isVisible());
            interval->setValue(web ? 30 : 90);
            command("applyInterval")->click();
            QTRY_VERIFY(kinds->isEnabled() && QSettings().value(type+"/checkpointSeconds").toInt()==interval->value());
            QVERIFY(!QSettings().contains("checkpointSeconds"));
            tabs->setCurrentIndex(1);
            QCOMPARE(list->topLevelItemCount(),web ? 1 : 2);
            QVERIFY(command("restorePoint")->isEnabled());
            tabs->setCurrentIndex(0);
            command("verifyPoint")->click();
            QTRY_VERIFY_WITH_TIMEOUT(list->isEnabled() && info->text().contains("备份校验通过"),10000);
            QVERIFY(info->text().contains(web ? "未定位" : "秒"));
            capture(*m,"history-"+type+"-"+suffix);
            m->resize(650,418);
            QCoreApplication::processEvents();
            for (auto *b : m->findChildren<QPushButton *>())
                if (b->isVisible()) QVERIFY(m->rect().contains(QRect(b->mapTo(m,QPoint()),b->size())));
            command("restorePoint")->click();
            QTRY_VERIFY_WITH_TIMEOUT(!manager() && editor() && !editor()->busy(),15000);
            d=editor();
            QVERIFY(!d->playing() && d->status()["dirty"].toBool() && !d->status()["canUndo"].toBool());
            QCOMPARE(d->status()["title"],title);
            QCOMPARE(d->status()["type"],type);
            QCOMPARE(d->status()[web ? "resources" : "video"],before[web ? "resources" : "video"]);
            d->saveAs(dir.filePath("recovered-"+type));
            QTRY_VERIFY_WITH_TIMEOUT(!d->busy() && !d->status()["dirty"].toBool(),10000);
            d->reject();
            QTRY_VERIFY(!editor());
            action("projectHistory")->trigger();
            QTRY_VERIFY(manager());
            m=manager();
            kinds=m->findChild<QComboBox *>("recoveryType");
            QTRY_VERIFY(kinds->isEnabled());
            kinds->setCurrentIndex(kinds->findData(type));
            QTRY_VERIFY(kinds->isEnabled());
            m->findChild<QTabBar *>("recoveryTabs")->setCurrentIndex(1);
            command("restorePoint")->click();
            QTRY_VERIFY_WITH_TIMEOUT(!manager() && editor() && !editor()->busy(),15000);
            QCOMPARE(editor()->status()["title"],title);
            QVERIFY(!editor()->playing() && !editor()->status()["dirty"].toBool());
            editor()->reject();
            QTRY_VERIFY(!editor());
            QCOMPARE(w.image(),image);
            QCOMPARE(w.windowTitle(),caption);
            QVERIFY(!w.nativeActive() && !w.isWindowModified());
        }
    }

    void recovery_data() { nativePreview_data(); }
    void recovery()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto format=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(format);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto source=fixture(dir);
        QString selected;
        {
            scene::Document doc(source);
            scene::Recovery copies;
            copies.configure(dir.path(),5);
            copies.attach(doc,"暮色湖湾 · 蓝调",source);
            doc.set(3,"/origin","510 396 0");
            selected=copies.save()["key"].toString();
            doc.set(3,"/origin","625 396 0");
            copies.poll();
            QTest::qWait(5100);
            copies.poll();
            copies.finish(); // Leave the automatic copy, as after an interruption.
            scene::Document small("海风",640,360,"#254069");
            small.appendLayer({{"id",1},{"name","标题"},{"text","海风"}},{});
            copies.attach(small,"海风 · 片头");
            copies.save();
            const auto other=dir.filePath("海风 · 片头.pkg");
            small.save(other);
            copies.remember(other);
            const auto old=dir.filePath("流星轨迹.pkg");
            small.save(old);
            copies.remember(old);
            QVERIFY(QFile::rename(old,dir.filePath("archived.pkg")));
        }
        gui::Window w(layout,theme);
        w.resize(1160,730);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.enableRecovery(dir.path());
        w.show();
        auto action=[&](const char *name){return w.findChild<QAction *>(name);};
        auto *history=action("projectHistory"),*save=action("saveCheckpoint");
        auto *badge=w.findChild<QPushButton *>("backupNotice");
        QVERIFY(history && save && badge);
        QTRY_VERIFY_WITH_TIMEOUT(history->isEnabled() && badge->isVisible(),5000);
        QCOMPARE(history->shortcut(),QKeySequence("Ctrl+Shift+O"));
        QCOMPARE(save->shortcut(),QKeySequence("Ctrl+Alt+S"));
        QVERIFY(!save->isEnabled());
        badge->click();
        auto find=[&]{return w.findChild<QDialog *>("projectRecovery");};
        QTRY_VERIFY(find() && find()->isVisible());
        QPointer<QDialog> d=find();
        auto btn=[&](const char *name){return d->findChild<QPushButton *>(name);};
        auto *list=d->findChild<QTreeWidget *>("recoveryList");
        auto *tabs=d->findChild<QTabBar *>("recoveryTabs");
        auto *note=d->findChild<QLabel *>("recoveryInfo");
        auto *interval=d->findChild<QSpinBox *>("recoverySeconds");
        QVERIFY(list && tabs && note && interval);
        QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==3);
        QVERIFY(!btn("checkpointNow")->isEnabled());
        QCOMPARE(interval->value(),120);
        interval->setValue(60);
        btn("applyInterval")->click();
        QTRY_VERIFY(list->isEnabled() && QSettings().value("checkpointSeconds").toInt()==60);
        tabs->setCurrentIndex(1);
        QCOMPARE(list->topLevelItemCount(),3);
        QCOMPARE(list->currentItem()->text(0),"流星轨迹.pkg");
        QVERIFY(!btn("restorePoint")->isEnabled());
        btn("removePoint")->click();
        QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==2);
        QVERIFY(btn("restorePoint")->isEnabled());
        tabs->setCurrentIndex(0);
        auto select=[&]{
            for (int i=0;i<list->topLevelItemCount();++i) {
                auto *item=list->topLevelItem(i);
                if (item->data(0,Qt::UserRole).toJsonObject().value("key")==selected)
                    list->setCurrentItem(item);
            }
        };
        select();
        QCOMPARE(list->currentItem()->text(0),"暮色湖湾 · 蓝调");
        btn("verifyPoint")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->isEnabled() && note->text().contains("备份校验通过"),10000);
        QVERIFY(note->text().contains("待核对引擎资产库"));
        QVERIFY(!note->text().contains("缺失"));
        capture(*d,"recovery-"+suffix);
        d->resize(650,418);
        QCoreApplication::processEvents();
        for (auto *b : d->findChildren<QPushButton *>())
            if (b->isVisible()) QVERIFY(d->rect().contains(QRect(b->mapTo(d,QPoint()),b->size())));
        btn("restorePoint")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!d && !w.busy() && w.isWindowModified(),10000);
        QVERIFY(save->isEnabled() && !action("undo")->isEnabled() && !w.nativeActive());
        save->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.isWindowModified());
        w.savePackage(dir.filePath("copy.pkg"));
        QTRY_VERIFY(!w.busy() && !w.isWindowModified());
        scene::Document original(source),copy(dir.filePath("copy.pkg"));
        QCOMPARE(copy.get(3,"/origin"),"510 396 0");
        QCOMPARE(original.get(3,"/origin"),"805 396 0");
        history->trigger();
        QTRY_VERIFY(find() && find()->isVisible());
        d=find();
        list=d->findChild<QTreeWidget *>("recoveryList");
        QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==4);
        btn("checkpointNow")->click();
        QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==5);
        d->findChild<QTabBar *>("recoveryTabs")->setCurrentIndex(1);
        QCOMPARE(list->topLevelItemCount(),3);
        list->setCurrentItem(list->topLevelItem(2));
        QCOMPARE(list->currentItem()->text(0),"暮色湖湾.pkg");
        QTest::keyClick(list,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!d && !w.busy() && w.windowTitle().startsWith("暮色湖湾.pkg"),10000);
        QVERIFY(!w.isWindowModified() && !w.nativeActive());
        QFile historyFile(dir.filePath(".wpe-local-v1/recent.json"));
        QVERIFY(historyFile.open(QIODevice::WriteOnly|QIODevice::Truncate));
        QCOMPARE(historyFile.write("{"),1);
        historyFile.close();
        history->trigger();
        QTRY_VERIFY(find() && find()->isVisible());
        d=find();
        list=d->findChild<QTreeWidget *>("recoveryList");
        QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount()==5);
        d->findChild<QTabBar *>("recoveryTabs")->setCurrentIndex(1);
        QVERIFY(d->findChild<QLabel *>("recoveryInfo")->text().contains("列表读取失败"));
        d->reject();
    }

    void rigBuilder_data() { nativePreview_data(); }
    void rigBuilder()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto player=qEnvironmentVariable("WPE_TEST_GRID_PLAYER");
        const auto library=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (!library.isEmpty()) QSettings().setValue("assetRoot",library);
        // A striped windsock with an asymmetric outline makes a UV flip or
        // lost transparency visible without ever opening a third-party scene.
        QImage tile(480,224,QImage::Format_RGBA8888);
        tile.fill(Qt::transparent);
        {
            QPainter p(&tile);
            p.setRenderHint(QPainter::Antialiasing);
            QPainterPath sleeve;
            sleeve.moveTo(40,26);
            sleeve.lineTo(446,70);
            sleeve.lineTo(446,144);
            sleeve.lineTo(40,198);
            sleeve.closeSubpath();
            p.setClipPath(sleeve);
            p.fillRect(tile.rect(),QColor(239,228,199));
            for (int left : {20,134,254,374})
                p.fillRect(QRect(left,0,64,tile.height()),QColor(208,83,48));
            p.fillRect(QRect(0,112,480,112),QColor(83,36,14,45));
            p.setClipping(false);
            p.setPen(QPen(QColor(52,65,73),5));
            p.setBrush(QColor(106,124,130));
            p.drawEllipse(QRect(26,27,34,170));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(222,215,180));
            p.drawEllipse(QRect(39,31,8,162));
        }
        const auto input=dir.filePath("windsock.png");
        QVERIFY(tile.save(input));
        scene::Document doc("Grid",720,420,"#000000");
        scene::importImage(doc,input,"风向袋");
        doc.exportProject(dir.filePath("source"),"packed","Grid");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        if (player.isEmpty()) {
            w.setAttribute(Qt::WA_DontShowOnScreen);
            w.show();
        } else {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QVERIFY(gui::showIsolatedHost(w));
        }
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *build=act("newRig");
        QVERIFY(build && !build->isEnabled());
        QCOMPARE(build->shortcut(),QKeySequence("Ctrl+Shift+F11"));
        w.open(dir.filePath("source/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *view=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        auto *base=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(tree && view && base);
        tree->setCurrentItem(tree->topLevelItem(0));
        QTRY_VERIFY(build->isEnabled());
        const auto cleanup=qScopeGuard([&]{if (w.nativeActive()) w.stopNative();});
        auto shape=[](const QImage &image) {
            double x=0,y=0,n=0;
            for (int j=0;j<image.height();++j) for (int i=0;i<image.width();++i) {
                if (image.pixelColor(i,j).red()<=98) continue;
                x+=i+.5; y+=j+.5; ++n;
            }
            return QVector3D(x/qMax(n,1.)/image.width(),y/qMax(n,1.)/image.height(),n/image.width()/image.height());
        };
        const auto ref=shape(tile);
        auto at=[&](int offset) {
            if (w.busy()) return false;
            if (player.isEmpty()) return true;
            if (!w.nativeActive() || w.image().isNull()) return false;
            const auto v=shape(w.image());
            return qAbs((v.x()-.5)*720-(ref.x()-.5)*480-offset)<2 &&
                   qAbs((v.y()-.5)*420-(ref.y()-.5)*224)<2 &&
                   qAbs(v.z()*720*420-ref.z()*480*224)<650;
        };
        if (!player.isEmpty()) {
            w.startNative(player);
            QTRY_VERIFY_WITH_TIMEOUT(at(0),24000);
            w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
            QTRY_VERIFY(view->editing() && !view->direct());
            tree->setCurrentItem(tree->topLevelItem(0));
            QTRY_VERIFY(build->isEnabled());
        }
        auto exercise=[&](bool apply) {
            QTimer timer;
            bool done=false;
            connect(&timer,&QTimer::timeout,&w,[&]{
                auto *d=w.findChild<QDialog *>("rigBuilder");
                if (!d || !d->isVisible()) return;
                timer.stop();
                const auto closer=qScopeGuard([&]{if (d->isVisible()) d->reject();});
                auto btn=[&](const char *key){return d->findChild<QPushButton *>(key);};
                auto *board=static_cast<gui::RigCanvas *>(d->findChild<QWidget *>("rigCanvas"));
                auto *joints=d->findChild<QTreeWidget *>("gridSkeleton");
                auto *parent=d->findChild<QComboBox *>("gridParent");
                auto *actions=d->findChild<QComboBox *>("gridMotions");
                auto *last=d->findChild<QSpinBox *>("gridLast");
                auto *x=d->findChild<QDoubleSpinBox *>("gridX");
                auto *y=d->findChild<QDoubleSpinBox *>("gridY");
                QVERIFY(board && joints && actions && parent && last && x && y);
                QCOMPARE(joints->topLevelItemCount(),1);
                QCOMPARE(joints->topLevelItem(0)->childCount(),1);
                QVERIFY(!btn("gridUndo")->isEnabled());
                QCOMPARE(board->bone,1);
                QCOMPARE(x->value(),120.);
                if (!apply) {
                    x->setValue(-85);
                    const auto joint=board->jointPoint(1);
                    auto send=[&](QEvent::Type kind,QPointF pos,Qt::MouseButton b,Qt::MouseButtons buttons) {
                        QMouseEvent event(kind,pos,board->mapToGlobal(pos),b,buttons,Qt::NoModifier);
                        QApplication::sendEvent(board,&event);
                    };
                    send(QEvent::MouseButtonPress,joint,Qt::LeftButton,Qt::LeftButton);
                    send(QEvent::MouseMove,joint+QPointF(35,-8),Qt::NoButton,Qt::LeftButton);
                    send(QEvent::MouseButtonRelease,joint+QPointF(35,-8),Qt::LeftButton,Qt::NoButton);
                    QVERIFY(QLineF(board->jointPoint(1),joint+QPointF(35,-8)).length()<.1);
                    QVERIFY(x->value()>-85 && y->value()>0);
                    const auto p=board->rect().center()+QPoint(70,0);
                    send(QEvent::MouseButtonPress,p,Qt::LeftButton,Qt::LeftButton);
                    send(QEvent::MouseButtonRelease,p,Qt::LeftButton,Qt::NoButton);
                    QCOMPARE(board->bone,2);
                    QCOMPARE(parent->currentData().toInt(),1);
                    parent->setCurrentIndex(0);
                    QCOMPARE(joints->topLevelItem(0)->childCount(),2);
                    btn("gridUndo")->click();
                    QCOMPARE(parent->currentData().toInt(),1);
                    btn("gridRedo")->click();
                    QCOMPARE(parent->currentData().toInt(),0);
                    btn("gridUndo")->click();
                    btn("gridAdd")->click();
                    QCOMPARE(board->bone,3);
                    x->setValue(196);
                    y->setValue(4);
                    joints->setCurrentItem(joints->topLevelItem(0)->child(0));
                    btn("gridRemove")->click();
                    QCOMPARE(joints->topLevelItem(0)->childCount(),1);
                    QCOMPARE(joints->topLevelItem(0)->child(0)->childCount(),1);
                    btn("gridUndo")->click();
                    btn("gridAddMotion")->click();
                    QCOMPARE(actions->count(),2);
                    btn("gridRemoveMotion")->click();
                    QCOMPARE(actions->count(),1);
                    last->setValue(72);
                    auto *entry=d->findChild<QLineEdit *>("gridMotionName");
                    entry->setText("迎风摆动");
                    QTest::keyClick(entry,Qt::Key_Return);
                    QCOMPARE(actions->currentText(),"迎风摆动");
                    if (player.isEmpty()) capture(*d,"grid-build-"+suffix);
                    d->findChild<QCheckBox *>("gridHeat")->click();
                    if (player.isEmpty()) capture(*d,"grid-weight-"+suffix);
                    btn("gridCancel")->click();
                } else {
                    last->setValue(2);
                    bool changed=false;
                    QTimer::singleShot(80,d,[&]{
                        auto *nested=d->findChild<QDialog *>("rigDialog");
                        QVERIFY(nested);
                        const auto close=qScopeGuard([&]{if(nested->isVisible()) nested->reject();});
                        auto *frames=nested->findChild<QSpinBox *>("rigFrameNo");
                        auto *pose=nested->findChild<QDoubleSpinBox *>("rigPose_x");
                        auto *bones=nested->findChild<QTreeWidget *>("rigBones");
                        QVERIFY(frames && pose && bones);
                        bones->setCurrentItem(bones->topLevelItem(0));
                        nested->findChild<QPushButton *>("rigFrame")->click();
                        QCOMPARE(frames->maximum(),2);
                        for (int i=0;i<=2;++i) {
                            frames->setValue(i);
                            QCOMPARE(pose->value(),-120.);
                            pose->setValue(-88);
                        }
                        nested->findChild<QPushButton *>("rigApply")->click();
                        changed=true;
                    });
                    btn("gridAdjust")->click();
                    QVERIFY(changed && !d->isVisible());
                }
                done=true;
            });
            timer.start(55);
            build->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done,15000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),20000);
        };
        exercise(false);
        QVERIFY(!w.isWindowModified());
        QTRY_VERIFY_WITH_TIMEOUT(at(0),20000);
        exercise(true);
        QTRY_VERIFY_WITH_TIMEOUT(at(32),24000);
        QVERIFY(w.isWindowModified());
        QTRY_VERIFY(!build->isEnabled());
        if (player.isEmpty()) {
            QVERIFY(base->selection()->object.value("image").toString().startsWith("models/wpe_rigs/"));
            QCOMPARE(base->selection()->object.value("animationlayers").toArray().size(),1);
        }
        act("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(at(0),24000);
        QTRY_VERIFY(build->isEnabled());
        QVERIFY(!w.isWindowModified());
        act("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(at(32),24000);
        QTRY_VERIFY(!build->isEnabled());
        if (w.nativeActive()) {
            w.stopNative();
            QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(),18000);
        }
    }

    void rigEditor_data() { nativePreview_data(); }
    void rigEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto player=qEnvironmentVariable("WPE_TEST_RIG_PLAYER");
        const auto source=qEnvironmentVariable("WPE_TEST_RIG_PROJECT");
        const auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (!root.isEmpty()) QSettings().setValue("assetRoot",root);
        QString file=source;
        if (file.isEmpty()) {
            QVERIFY(player.isEmpty());
            scene::Document doc("Mesh",128,128,"#000000");
            rigfixture::append(doc);
            QImage solid(64,64,QImage::Format_RGBA8888);
            solid.fill(QColor(203,166,90));
            doc.appendAsset("materials/body.tex",scene::effectTexture(solid,false));
            file=dir.filePath("mesh.pkg");
            doc.save(file);
        } else {
            QFile package(QFileInfo(file).dir().filePath("scene.pkg"));
            QVERIFY(package.open(QIODevice::ReadOnly));
            QCOMPARE(QCryptographicHash::hash(package.readAll(),QCryptographicHash::Sha256).toHex(),
                     QByteArray("8a4e90a4a4f8d7441e70e6df9f66dd98ea1684f2536df0fa883a5086022ab260"));
        }
        gui::Window w(layout,theme);
        w.resize(1190,734);
        if (player.isEmpty()) {
            w.setAttribute(Qt::WA_DontShowOnScreen);
            w.show();
        } else {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QVERIFY(gui::showIsolatedHost(w));
        }
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *action=act("editRig");
        QVERIFY(action && !action->isEnabled());
        QCOMPARE(action->shortcut(),QKeySequence("Ctrl+F11"));
        w.open(file);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *view=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        auto *base=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(tree && view && base);
        const int row=source.isEmpty() ? 0 : 1;
        tree->setCurrentItem(tree->topLevelItem(row));
        QTRY_VERIFY(action->isEnabled());
        const auto cleanup=qScopeGuard([&] {if (w.nativeActive()) w.stopNative();});
        auto centroid=[&](bool animated) {
            if (w.busy()) return false;
            if (player.isEmpty()) return true;
            if (!w.nativeActive() || w.image().isNull()) return false;
            const auto im=w.image();
            double x=0,y=0;
            int n=0;
            for (int j=0;j<im.height();++j) for (int i=im.width()/3;i<im.width()*2/3;++i) {
                const auto c=im.pixelColor(i,j);
                if (c.red()<150 || c.green()<145) continue;
                n++;
                x+=i+.5;
                y+=j+.5;
            }
            if (!n) return false;
            const double projectedArea=double(n)*960*420/(im.width()*im.height());
            return qAbs(x/n*960/im.width()-320-(animated ? 179.70 : 160.89))<2 &&
                   qAbs(y/n*420/im.height()-(animated ? 214.79 : 221.17))<2 &&
                   qAbs(projectedArea-(animated ? 21183 : 22238))<500;
        };
        if (!player.isEmpty()) {
            w.startNative(player);
            QTRY_VERIFY_WITH_TIMEOUT(centroid(true),24000);
            w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
            QTRY_VERIFY(view->editing() && !view->direct());
            tree->setCurrentItem(tree->topLevelItem(row));
            QTRY_VERIFY(action->isEnabled());
        }
        auto exercise=[&](bool apply){
            QTimer timer;
            bool done=false;
            connect(&timer,&QTimer::timeout,&w,[&] {
                auto *d=w.findChild<QDialog *>("rigDialog");
                if (!d || !d->isVisible()) return;
                timer.stop();
                const auto closer=qScopeGuard([&]{if(d->isVisible()) d->reject();});
                auto btn=[&](const char *key){return d->findChild<QPushButton *>(key);};
                auto spin=[&](const char *key){return d->findChild<QDoubleSpinBox *>(key);};
                auto *board=static_cast<gui::RigCanvas *>(d->findChild<QWidget *>("rigCanvas"));
                auto *bones=d->findChild<QTreeWidget *>("rigBones");
                auto *accept=btn("rigApply");
                QVERIFY(board && bones && accept && !accept->isEnabled());
                QCOMPARE(bones->topLevelItemCount(),1);
                QCOMPARE(bones->topLevelItem(0)->childCount(),1);
                auto drag=[&](QPointF p,QPointF offset,Qt::MouseButton button=Qt::LeftButton){
                    auto send=[&](QEvent::Type kind,QPointF pos,Qt::MouseButton b,Qt::MouseButtons buttons) {
                        QMouseEvent event(kind,pos,board->mapToGlobal(pos),b,buttons,Qt::NoModifier);
                        QApplication::sendEvent(board,&event);
                    };
                    send(QEvent::MouseButtonPress,p,button,button);
                    send(QEvent::MouseMove,p+offset,Qt::NoButton,button);
                    send(QEvent::MouseButtonRelease,p+offset,button,Qt::NoButton);
                };
                if (!apply) {
                    const auto start=board->jointPoint(0);
                    drag(start,{8,9},Qt::RightButton);
                    QVERIFY(QLineF(board->jointPoint(0),start+QPointF(8,9)).length()<.01);
                    QVERIFY(!accept->isEnabled());
                    btn("rigFit")->click();
                    if (player.isEmpty()) capture(*d,"rig-bind-"+suffix);
                    const auto before=board->jointPoint(1);
                    drag(before,{16,-8});
                    QVERIFY(QLineF(board->jointPoint(1),before+QPointF(16,-8)).length()<.1);
                    QVERIFY(accept->isEnabled());
                    btn("rigUndo")->click();
                    QVERIFY(!accept->isEnabled());
                    btn("rigRedo")->click();
                    QVERIFY(accept->isEnabled());
                    btn("rigUndo")->click();
                    btn("rigMesh")->click();
                    auto *choice=d->findChild<QSpinBox *>("rigPoint");
                    QVERIFY(choice);
                    choice->setValue(1);
                    const auto p=board->vertexPoint(1);
                    drag(p,{8,-6});
                    QVERIFY(QLineF(board->vertexPoint(1),p+QPointF(8,-6)).length()<.1);
                    if (player.isEmpty()) capture(*d,"rig-mesh-"+suffix);
                    btn("rigUndo")->click();
                    auto *owner=d->findChild<QComboBox *>("rigOwner0");
                    QVERIFY(owner);
                    owner->setCurrentIndex(owner->currentIndex()==1 ? 2 : 1);
                    QVERIFY(btn("rigNormalize")->isEnabled() && !accept->isEnabled());
                    btn("rigNormalize")->click();
                    QVERIFY(accept->isEnabled());
                    btn("rigUndo")->click();
                    btn("rigPaint")->click();
                    bones->setCurrentItem(bones->topLevelItem(0)->child(0));
                    if (player.isEmpty()) capture(*d,"rig-weight-"+suffix);
                    spin("rigRadius")->setValue(500);
                    drag(board->vertexPoint(0),{20,6});
                    QVERIFY(accept->isEnabled());
                    btn("rigUndo")->click();
                    auto *frame=d->findChild<QSpinBox *>("rigFrameNo");
                    frame->setValue(source.isEmpty() ? 2 : 60);
                    QCOMPARE(board->mode,gui::RigCanvas::Frame);
                    spin("rigPose_angle")->setValue(18);
                    if (player.isEmpty()) capture(*d,"rig-pose-"+suffix);
                    frame->setValue(0);
                    QVERIFY(btn("rigTween")->isEnabled());
                    btn("rigTween")->click();
                    btn("rigAttach")->click();
                    QCOMPARE(d->findChild<QTreeWidget *>("rigInstances")->topLevelItemCount(),2);
                    btn("rigDetach")->click();
                    QCOMPARE(d->findChild<QTreeWidget *>("rigInstances")->topLevelItemCount(),1);
                    btn("rigCancel")->click();
                } else {
                    btn("rigPlay")->click();
                    auto *visible=d->findChild<QCheckBox *>("rig_visible");
                    QVERIFY(visible && visible->isChecked());
                    visible->click();
                    QVERIFY(!visible->isChecked() && accept->isEnabled());
                    if (player.isEmpty()) capture(*d,"rig-play-"+suffix);
                    accept->click();
                }
                done=true;
            });
            timer.start(55);
            action->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done,15000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),24000);
        };
        exercise(false);
        QVERIFY(!w.isWindowModified());
        QTRY_VERIFY_WITH_TIMEOUT(centroid(true),18000);
        exercise(true);
        QTRY_VERIFY_WITH_TIMEOUT(centroid(false),24000);
        QVERIFY(w.isWindowModified());
        if (player.isEmpty()) QVERIFY(!base->selection()->object["animationlayers"][0]["visible"].toBool());
        act("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(centroid(true),24000);
        QVERIFY(!w.isWindowModified());
        QTRY_VERIFY(act("redo")->isEnabled());
        act("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(centroid(false),24000);
        if (w.nativeActive()) {
            w.stopNative();
            QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(),18000);
        }
    }

    void programEditor_data() { nativePreview_data(); }
    void programEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto player=qEnvironmentVariable("WPE_TEST_PROGRAM");
        const auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (!root.isEmpty()) QSettings().setValue("assetRoot",root);
        QImage image(384,220,QImage::Format_RGBA8888);
        image.fill(QColor(28,112,204));
        const auto file=dir.filePath("tile.png");
        QVERIFY(image.save(file));
        scene::Document doc("Graph",640,360,"#000000");
        scene::importImage(doc,file,"蓝色图块");
        doc.exportProject(dir.filePath("original"),"packed","Graph");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        if (player.isEmpty()) {
            w.setAttribute(Qt::WA_DontShowOnScreen);
            w.show();
        } else {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QVERIFY(gui::showIsolatedHost(w));
        }
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *open=act("editProgram");
        QVERIFY(open && !open->isEnabled());
        QCOMPARE(open->shortcut(),QKeySequence("F12"));
        QCOMPARE(act("newProgram")->shortcut(),QKeySequence("Shift+F12"));
        w.open(dir.filePath("original/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),12000);
        auto *layers=w.findChild<QTreeWidget *>("layers");
        auto *canvas=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        auto *view=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        QVERIFY(layers && canvas && view);
        layers->setCurrentItem(layers->topLevelItem(0));
        QTRY_VERIFY(open->isEnabled());
        const auto cleanup=qScopeGuard([&] {if (w.nativeActive()) w.stopNative();});
        auto color=[&](int r,int g,int b){
            if (w.busy()) return false;
            if (player.isEmpty()) return true;
            if (!w.nativeActive() || w.image().isNull()) return false;
            const auto im=w.image();
            for (int x : {-20,0,20}) for (int y : {-20,0,20}) {
                const auto c=im.pixelColor(im.width()/2+x,im.height()/2+y);
                if (qAbs(c.red()-r)>2 || qAbs(c.green()-g)>2 || qAbs(c.blue()-b)>2) return false;
            }
            return true;
        };
        if (!player.isEmpty()) {
            w.startNative(player);
            QTRY_VERIFY_WITH_TIMEOUT(color(28,112,204),24000);
            w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
            QTRY_VERIFY(view->editing() && !view->direct());
            layers->setCurrentItem(layers->topLevelItem(0));
            QTRY_VERIFY(open->isEnabled());
        } else if (!root.isEmpty()) {
            QTimer poll;
            bool inspected=false;
            connect(&poll,&QTimer::timeout,&w,[&]{
                auto *d=w.findChild<QDialog *>("effectDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                const auto closer=qScopeGuard([&]{d->reject();});
                auto *search=d->findChild<QLineEdit *>("effectSearch");
                auto *list=d->findChild<QListWidget *>("effectList");
                QVERIFY(search && list);
                search->setText("blur");
                QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(),"blur");
                QVERIFY(d->findChild<QLabel *>("effectPass_3"));
                capture(*d,"routes-"+suffix);
                inspected=true;
            });
            poll.start(40);
            act("addEffect")->trigger();
            QVERIFY(inspected);
        }
        act("editEffects")->trigger();
        auto *launch=w.findChild<QPushButton *>("programButton");
        auto *effects=w.findChild<QListWidget *>("effectStack");
        QVERIFY(launch && effects);
        QTRY_VERIFY(launch->isVisible() && launch->isEnabled());
        auto exercise=[&](int phase) {
            QTimer poll;
            bool done=false;
            connect(&poll,&QTimer::timeout,&w,[&]{
                auto *d=w.findChild<QDialog *>("programDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                auto guard=qScopeGuard([&]{if(d->isVisible()) d->reject();});
                auto btn=[&](const char *k){return d->findChild<QPushButton *>(k);};
                auto combo=[&](const char *k){return d->findChild<QComboBox *>(k);};
                auto *passes=d->findChild<QTreeWidget *>("programPasses");
                auto *name=d->findChild<QLineEdit *>("programName");
                auto *pages=d->findChild<QStackedWidget *>("programSources");
                auto *trust=d->findChild<QCheckBox *>("programTrust");
                auto *apply=btn("programApply");
                auto *preset=combo("programPreset");
                QVERIFY(passes && name && pages && apply && preset && trust);
                QCOMPARE(trust->isVisible(),!player.isEmpty());
                if (phase==1 || phase==2) {
                    QCOMPARE(passes->topLevelItemCount(),3);
                    QCOMPARE(name->text(),"柔和反相");
                    QVERIFY(!apply->isEnabled());
                    passes->setCurrentItem(passes->topLevelItem(2));
                    QCOMPARE(combo("programInput1")->currentData().toString(),"p1");
                    btn("programRemove")->click();
                    if (phase==1) {
                        btn("programCancel")->click();
                        done=true;
                        return;
                    }
                    QCOMPARE(passes->topLevelItemCount(),2);
                } else {
                    QCOMPARE(passes->topLevelItemCount(),1);
                    if (phase==3) {
                        btn("programCancel")->click();
                        done=true;
                        return;
                    }
                    name->setText("柔和反相");
                    preset->setCurrentIndex(preset->findData("negative"));
                    btn("programAdd")->click();
                    btn("programUp")->click();
                    QVERIFY(!btn("programUp")->isEnabled());
                    btn("programDown")->click();
                    passes->setCurrentItem(passes->topLevelItem(0));
                    auto *scale=combo("programScale");
                    scale->setCurrentIndex(scale->findData(2));
                    auto *vp=pages->currentWidget()->findChild<QPlainTextEdit *>("vertexSource");
                    QVERIFY(vp && vp->isReadOnly() && !vp->toPlainText().contains("ProjectionMatrix"));
                    auto *aut=pages->currentWidget()->findChild<QCheckBox *>("programAutoVertex");
                    aut->click();
                    QVERIFY(!vp->isReadOnly());
                    aut->click();
                    preset->setCurrentIndex(preset->findData("mix"));
                    btn("programAdd")->click();
                    auto *frag=pages->currentWidget()->findChild<QPlainTextEdit *>("fragmentSource");
                    QVERIFY(frag && frag->toPlainText().contains("g_Texture1"));
                    frag->insertPlainText("}");
                    QTest::qWait(180);
                    QVERIFY(!apply->isEnabled());
                    frag->undo();
                    btn("programLess")->click();
                    QVERIFY(!apply->isEnabled());
                    btn("programMore")->click();
                    auto *second=combo("programInput1");
                    QVERIFY(second->findData("tex:materials/wpe_image_1.tex")>=0);
                    second->setCurrentIndex(second->findData("p1"));
                    btn("programUp")->click();
                    btn("programUp")->click();
                    QVERIFY(!apply->isEnabled()); // input p1 is now downstream
                    btn("programDown")->click();
                    btn("programDown")->click();
                    QTRY_VERIFY(d->findChild<QLabel *>("programStatus")->text().contains("检查通过"));
                    if (player.isEmpty()) capture(*d,"program-"+suffix);
                }
                if (!player.isEmpty()) {
                    QVERIFY(!apply->isEnabled());
                    trust->click();
                }
                QTRY_VERIFY(apply->isEnabled());
                apply->click();
                done=true;
            });
            poll.start(40);
            if (phase==1) launch->click();
            else if (phase==3) act("newProgram")->trigger();
            else open->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done,12000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),24000);
            QTRY_VERIFY_WITH_TIMEOUT(launch->isEnabled(),12000);
        };
        exercise(0);
        QTRY_COMPARE(effects->count(),1);
        QTRY_VERIFY(launch->text().contains("编辑"));
        QTRY_VERIFY_WITH_TIMEOUT(color(128,128,128),22000);
        QVERIFY(w.isWindowModified());
        if (player.isEmpty()) {
            QCOMPARE(canvas->selection()->object["effects"][0]["passes"].toArray().size(),3);
            capture(w,"program-stack-"+suffix);
        }
        exercise(1);
        QTRY_VERIFY_WITH_TIMEOUT(color(128,128,128),22000);
        exercise(2);
        QTRY_VERIFY_WITH_TIMEOUT(color(227,143,51),22000);
        if (player.isEmpty()) QCOMPARE(canvas->selection()->object["effects"][0]["passes"].toArray().size(),2);
        act("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(color(128,128,128),22000);
        if (player.isEmpty()) QCOMPARE(canvas->selection()->object["effects"][0]["passes"].toArray().size(),3);
        QTRY_VERIFY(act("redo")->isEnabled());
        act("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(color(227,143,51),22000);
        if (player.isEmpty()) QCOMPARE(canvas->selection()->object["effects"][0]["passes"].toArray().size(),2);
        exercise(3);
        if (w.nativeActive()) {
            w.stopNative();
            QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(),18000);
        }
    }

    void audioInput_data() { nativePreview_data(); }
    void audioInput()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        scene::Document doc("Spectrum",640,360,"#101519");
        audiofixture::add(doc,{{"combos",QJsonObject{{"SOURCE",0}}}});
        doc.exportProject(dir.filePath("meters"),"packed","Spectrum");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        w.open(dir.filePath("meters/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        QVERIFY(tree && tree->topLevelItemCount()>0);
        tree->setCurrentItem(tree->topLevelItem(0));
        QTRY_VERIFY(act("editEffects")->isEnabled());
        act("editEffects")->trigger();
        auto combo=[&](){return w.findChild<QComboBox *>("spectrumSource");};
        auto clear=[&](){return w.findChild<QPushButton *>("clearSpectrum");};
        auto source=[&](){return combo() && combo()->isVisible() && combo()->isEnabled() && !w.busy();};
        auto invoke=[&](int i){
            auto *box=combo();
            box->setCurrentIndex(i);
            emit box->activated(i);
        };
        auto inspect=[&](const QString &state) {
            QTimer poll;
            bool done=false;
            connect(&poll,&QTimer::timeout,&w,[&] {
                auto *d=w.findChild<QDialog *>("audioDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                auto guard=qScopeGuard([&]{d->reject();});
                auto *sources=d->findChild<QTreeWidget *>("audioSources");
                QVERIFY(sources && sources->topLevelItemCount()==1);
                QCOMPARE(sources->topLevelItem(0)->text(1),state);
                done=true;
            });
            poll.start(50);
            act("editAudio")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done,10000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        };
        QTRY_VERIFY_WITH_TIMEOUT(source(),8000);
        QVERIFY(!w.findChild<QComboBox *>("combo_SOURCE"));
        QCOMPARE(combo()->currentIndex(),-1);
        QCOMPARE(combo()->placeholderText(),QString("未绑定"));
        QVERIFY(clear() && !clear()->isEnabled());
        QVERIFY(!w.findChild<QPushButton *>("viewSpectrum")->isEnabled());
        QVERIFY(w.findChild<QPushButton *>("importSpectrum")->isEnabled());
        const auto suffix=layout+"-"+theme;
        if (layout=="classic") capture(w,"audio-input-"+suffix);
        inspect("未绑定");
        QTRY_VERIFY(source());
        const auto row=combo()->findData("materials/meters.tex");
        QVERIFY(row>0);
        invoke(row);
        QTRY_VERIFY(source() && w.isWindowModified() && clear()->isEnabled());
        QCOMPARE(combo()->currentData().toString(),QString("materials/meters.tex"));
        QVERIFY(w.findChild<QPushButton *>("viewSpectrum")->isEnabled());
        QVERIFY(!w.findChild<QComboBox *>("inputTextures"));
        if (layout=="studio") capture(w,"audio-input-"+suffix);
        inspect("外部纹理");
        QTRY_VERIFY(source());
        invoke(0);
        QTRY_VERIFY(source() && combo()->currentIndex()==0 && clear()->isEnabled());
        QTRY_VERIFY(w.findChild<QLabel *>("spectrumHint")->text().contains("已保留"));
        clear()->click();
        QTRY_VERIFY(source() && !clear()->isEnabled());
        act("undo")->trigger();
        QTRY_VERIFY(source() && clear()->isEnabled() && combo()->currentIndex()==0);
        act("undo")->trigger();
        QTRY_VERIFY(source() && combo()->currentIndex()==row);
        act("undo")->trigger();
        QTRY_VERIFY(source() && combo()->currentIndex()==-1 && !w.isWindowModified());
        act("redo")->trigger();
        QTRY_VERIFY(source() && combo()->currentIndex()==row && clear()->isEnabled());
        w.findChild<QPushButton *>("viewSpectrum")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),8000);
        scene::Document controlled("Controlled",640,360,"#101519");
        audiofixture::add(controlled,{}, {},true);
        const auto stack=scene::effectStack(controlled,1);
        gui::EffectPanel panel;
        panel.display(stack);
        QVERIFY(!panel.findChild<QComboBox *>("spectrumSource")->isEnabled());
        QVERIFY(!panel.findChild<QPushButton *>("importSpectrum")->isEnabled());
        QVERIFY(!panel.findChild<QPushButton *>("clearSpectrum")->isEnabled());
    }

    void audioEditor_data() { nativePreview_data(); }
    void audioEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto player=qEnvironmentVariable("WPE_TEST_SPECTRUM");
        const auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (!player.isEmpty()) {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QSettings().setValue("nativePlayer",player);
        }
        scene::Document doc("Spectrum",640,360,"#000000");
        auto light=[&](int id,const QString &name,const QString &origin) {
            doc.appendLayer({{"name",name},{"id",id},{"alpha",1},{"size","120 120"},{"color","0.4 0.6 0.9"},
                             {"origin",origin},{"image","models/util/solidlayer.json"},{"solid",true}},{});
        };
        light(1,"前景灯光","200 180 0");
        light(2,"环境反光","440 180 0");
        doc.editScript(2,"/alpha","const data=engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_16);\n"
                                  "export function update(value) {return data.right[2];}");
        if (!root.isEmpty()) {
            QSettings().setValue("assetRoot",root);
            scene::addComponent(doc,root,"audio-bars");
        }
        doc.exportProject(dir.filePath("original"),"packed","Spectrum");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *open=act("editAudio");
        QVERIFY(open && !open->isEnabled());
        QCOMPARE(open->shortcut(),QKeySequence("F11"));
        w.open(dir.filePath("original/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *canvas=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(tree && canvas);
        tree->setCurrentItem(tree->topLevelItem(0));
        QTRY_VERIFY(open->isEnabled() && canvas->selection());
        auto exercise=[&](int phase) {
            QTimer poll;
            bool done=false;
            connect(&poll,&QTimer::timeout,&w,[&] {
                auto *d=w.findChild<QDialog *>("audioDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                auto guard=qScopeGuard([&]{if(d->isVisible()) d->reject();});
                auto *targets=d->findChild<QTreeWidget *>("audioTargets");
                auto *sources=d->findChild<QTreeWidget *>("audioSources");
                auto *plot=d->findChild<QWidget *>("spectrumPlot");
                auto b=[&](const char *key){return d->findChild<QPushButton *>(key);};
                auto spin=[&](const char *key){return d->findChild<QSpinBox *>(key);};
                auto *low=d->findChild<QDoubleSpinBox *>("audioLow");
                auto *bands=d->findChild<QComboBox *>("audioResolution");
                auto *channel=d->findChild<QComboBox *>("audioChannel");
                auto *filter=d->findChild<QLineEdit *>("audioFilter");
                QVERIFY(targets && sources && plot && low && bands && channel && filter);
                QVERIFY(sources->topLevelItemCount()>=1);
                auto *target=targets->currentItem();
                QVERIFY(target && target->text(0).contains("前景灯光"));
                QVERIFY(b("audioApply")->isEnabled());
                QCOMPARE(b("audioDetach")->isEnabled(),phase>0);
                if (phase>0) {
                    QCOMPARE(low->value(),.125);
                    QCOMPARE(spin("audioFirst")->value(),2);
                    QCOMPARE(spin("audioLast")->value(),6);
                    QCOMPARE(channel->currentData().toString(),"left");
                    if (phase==1) {
                        low->setValue(.25);
                        b("audioCancel")->click();
                    } else b("audioDetach")->click();
                    done=true;
                    return;
                }
                filter->setText("环境");
                QVERIFY(!b("audioApply")->isEnabled());
                filter->setText("不存在");
                QVERIFY(!b("audioApply")->isEnabled() && !b("locateAudio")->isEnabled());
                filter->clear();
                targets->setCurrentItem(target);
                QCOMPARE(b("audioRead")->isEnabled(),!player.isEmpty());
                bands->setCurrentIndex(bands->findData(64));
                QCOMPARE(spin("audioLast")->maximum(),63);
                spin("audioLast")->setValue(25);
                bands->setCurrentIndex(bands->findData(16));
                QCOMPARE(spin("audioLast")->value(),15);
                bands->setCurrentIndex(bands->findData(32));
                QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,{plot->width()-44,50});
                QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,{55,50});
                QVERIFY(spin("audioFirst")->value()<2 && spin("audioLast")->value()>=26);
                spin("audioFirst")->setValue(2);
                spin("audioLast")->setValue(6);
                low->setValue(.125);
                channel->setCurrentIndex(channel->findData("left"));
                if (!player.isEmpty()) {
                    b("audioRead")->click();
                    QVERIFY(!b("audioApply")->isEnabled());
                    QTRY_VERIFY_WITH_TIMEOUT(plot->property("samples").toInt()>8,15000);
                    QTRY_VERIFY_WITH_TIMEOUT(b("audioApply")->isEnabled(),25000);
                    QCOMPARE(plot->property("samples").toInt(),100);
                    QVERIFY(!w.nativeActive());
                    capture(*d,"audio-"+suffix);
                } else capture(*d,"audio-idle-"+suffix);
                b("audioApply")->click();
                done=true;
            });
            poll.start(50);
            open->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done,45000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        };
        exercise(0);
        QVERIFY(canvas->selection());
        const auto current=canvas->selection()->object;
        const auto code=current.value("alpha").toObject().value("script").toString();
        QVERIFY(code.contains("buffers.left"));
        exercise(1);
        QCOMPARE(canvas->selection()->object,current);
        act("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),12000);
        QVERIFY(!w.isWindowModified());
        QCOMPARE(canvas->selection()->object.value("alpha"),1);
        act("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),12000);
        QCOMPARE(canvas->selection()->object,current);
        exercise(2);
        QCOMPARE(canvas->selection()->object.value("alpha"),1);
    }

    void particleEditor_data() { nativePreview_data(); }
    void particleEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto player=qEnvironmentVariable("WPE_TEST_PARTICLE_NATIVE");
        auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (root.isEmpty()) {
            QVERIFY(player.isEmpty());
            root=dir.filePath("assets");
            QVERIFY(QDir().mkpath(root+"/materials/particle"));
            QVERIFY(QDir().mkpath(root+"/particles"));
            pkg::writeNewFile(root+"/particles/example.json",R"({"material":"materials/particle/halo.json",
              "maxcount":120,"starttime":0,"emitter":[{"name":"sphererandom","rate":8}],
              "initializer":[{"name":"lifetimerandom"},{"name":"sizerandom"},{"name":"velocityrandom"},{"name":"colorrandom"}],
              "operator":[{"name":"movement","gravity":"0 0 0"},{"name":"alphafade"}]})");
            pkg::writeNewFile(root+"/materials/particle/halo.json",R"({"passes":[{"shader":"sample"}]})");
            const auto base=root+"/scenes/particleelementpreviews/boxrandom/particles";
            QVERIFY(QDir().mkpath(base));
            pkg::writeNewFile(base+"/new_particle_system.json",R"({"emitter":[{"name":"boxrandom","rate":7}]})");
        }
        QSettings().setValue("assetRoot",root);
        scene::Document doc("Particle",640,360,"#000000");
        const auto id=scene::addComponent(doc,root,"particle-basic").value("id").toInteger();
        const QJsonArray setup=QJsonDocument::fromJson(R"([
          {"op":"set","section":"emitter","index":0,"values":{"distancemin":0,"distancemax":0,"rate":12,"controlpoint":1}},
          {"op":"set","section":"controlpoint","index":1,"values":{"offset":"96 42 0"}},
          {"op":"set","section":"initializer","index":0,"values":{"min":0.55,"max":0.55}},
          {"op":"set","section":"initializer","index":1,"values":{"min":22,"max":22}},
          {"op":"set","section":"initializer","index":2,"values":{"min":"0 0 0","max":"0 0 0"}},
          {"op":"set","section":"initializer","index":3,"values":{"min":"255 0 0","max":"255 0 0"}},
          {"op":"remove","section":"operator","index":1}
        ])").array();
        scene::particles::edit(doc,id,root,setup);
        const auto before=doc.get(id,"").toObject();
        scene::AssetCatalog(doc,root).requireNativeParticles();
        doc.exportProject(dir.filePath("original"),"packed","Particle");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        if (player.isEmpty()) {
            w.setAttribute(Qt::WA_DontShowOnScreen);
            w.show();
        } else {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QVERIFY(gui::showIsolatedHost(w));
        }
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *open=act("editParticles");
        QVERIFY(open && !open->isEnabled());
        QCOMPARE(open->shortcut(),QKeySequence("Ctrl+F10"));
        w.open(dir.filePath("original/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *list=w.findChild<QTreeWidget *>("layers");
        auto *canvas=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        auto *view=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        QVERIFY(list && canvas && view);
        list->setCurrentItem(list->topLevelItem(0));
        QTRY_VERIFY(open->isEnabled());
        const auto cleanup=qScopeGuard([&] { if (w.nativeActive()) w.stopNative(); });
        auto correct=[&](int x) {
            if (w.busy()) return false;
            if (player.isEmpty()) return true;
            if (!w.nativeActive() || w.image().isNull()) return false;
            const auto im=w.image().convertToFormat(QImage::Format_RGB32);
            QRect region;
            for (int y=0;y<im.height();++y) {
                const auto *line=reinterpret_cast<const QRgb *>(im.constScanLine(y));
                for (int i=0;i<im.width();++i)
                    if (qRed(line[i])-qMax(qGreen(line[i]),qBlue(line[i]))>=34)
                        region|=QRect(i,y,1,1);
            }
            if (region.isEmpty()) return false;
            const auto pos=QRectF(region).center();
            return qAbs(pos.x()*640/im.width()-x)<1.5 && qAbs(pos.y()*360/im.height()-138)<1.5;
        };
        if (!player.isEmpty()) {
            w.startNative(player);
            QTRY_VERIFY_WITH_TIMEOUT(correct(416),22000);
            w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
            QTRY_VERIFY(view->editing() && !view->direct());
            list->setCurrentItem(list->topLevelItem(0));
            QTRY_VERIFY(open->isEnabled());
        }
        act("editEffects")->trigger();
        auto *launch=w.findChild<QPushButton *>("openParticleEditor");
        QTRY_VERIFY(launch && launch->isVisible() && launch->isEnabled());
        auto exercise=[&](bool cancel) {
            QTimer poll;
            bool done=false;
            connect(&poll,&QTimer::timeout,&w,[&] {
                auto *d=w.findChild<QDialog *>("particleDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                const auto guard=qScopeGuard([&]{if(d->isVisible()) d->reject();});
                auto *tree=d->findChild<QTreeWidget *>("particleTree");
                auto *templates=d->findChild<QComboBox *>("particlePresets");
                auto b=[&](const char *name){return d->findChild<QPushButton *>(name);};
                auto input=[&](QString key){return d->findChild<QLineEdit *>("particleValue_"+key);};
                QVERIFY(tree && templates && b("particleApply") && input("rate"));
                QVERIFY(!b("particleApply")->isEnabled());
                auto *emitter=tree->currentItem();
                QCOMPARE(emitter->data(0,Qt::UserRole+1).toString(),"emitter");
                QCOMPARE(input("rate")->text(),QString(cancel ? "26" : "12"));
                auto mode=[&]{return d->findChild<QComboBox *>("particleValue_audioprocessingmode");};
                if (cancel) {
                    QVERIFY(mode());
                    QCOMPARE(mode()->currentData().toInt(),2);
                    QCOMPARE(input("audioprocessingfrequencystart")->text(),"6");
                    QCOMPARE(input("audioprocessingfrequencyend")->text(),"11");
                    QCOMPARE(input("audioprocessingbounds")->text(),"0.54 0.8");
                    auto *scroll=d->findChild<QScrollArea *>();
                    QVERIFY(scroll);
                    scroll->ensureWidgetVisible(input("audioprocessingbounds"));
                    QTest::qWait(80);
                    capture(*d,"emitters-"+suffix);
                    mode()->setCurrentIndex(mode()->findData(0));
                    input("rate")->setText("40");
                    b("particleCancel")->click();
                    done=true;
                    return;
                }
                QVERIFY(mode() && !mode()->currentData().isValid());
                QCOMPARE(mode()->findText("右声道"),mode()->findData(2));
                QVERIFY(mode()->findData(2)>=0);
                mode()->setCurrentIndex(mode()->findData(2));
                QVERIFY(b("particleApply")->isEnabled());
                b("particleReset")->click();
                QVERIFY(mode() && !mode()->currentData().isValid());
                QVERIFY(!b("particleApply")->isEnabled());
                input("rate")->setText("-1");
                tree->setCurrentItem(tree->topLevelItem(0));
                QCOMPARE(tree->currentItem(),emitter);
                b("particleReset")->click();
                QVERIFY(input("rate") && input("rate")->text()=="12");
                templates->setCurrentIndex(templates->findData("boxrandom"));
                QVERIFY(templates->currentIndex()>=0);
                b("particleAdd")->click();
                QCOMPARE(tree->currentItem()->parent()->childCount(),2);
                b("particleUp")->click();
                QCOMPARE(tree->currentItem()->data(0,Qt::UserRole+2).toInt(),0);
                b("particleRemove")->click();
                QVERIFY(input("rate") && input("rate")->text()=="12");
                b("particleDuplicate")->click();
                b("particleUndo")->click();
                b("particleRedo")->click();
                b("particleUndo")->click();
                auto *system=tree->topLevelItem(1);
                auto *emitters=system->child(0);
                QCOMPARE(emitters->childCount(),1);
                tree->setCurrentItem(emitters->child(0));
                input("rate")->setText("26");
                if (player.isEmpty()) {
                    mode()->setCurrentIndex(mode()->findData(2));
                    input("audioprocessingfrequencystart")->setText("6");
                    input("audioprocessingfrequencyend")->setText("11");
                    input("audioprocessingbounds")->setText("0.54 0.8");
                }
                QTest::keyClick(input("rate"),Qt::Key_Return);
                auto *points=system->child(4);
                tree->setCurrentItem(points->child(1));
                QVERIFY(input("offset") && input("offset")->text()=="96 42 0");
                input("offset")->setText("-96 42 0");
                tree->setCurrentItem(emitters->child(0));
                QVERIFY(b("particleApply")->isEnabled());
                if (player.isEmpty()) {
                    tree->scrollToTop();
                    QTest::qWait(90);
                    capture(*d,"particles-"+suffix);
                }
                b("particleApply")->click();
                done=true;
            });
            poll.start(55);
            if (cancel) open->trigger();
            else launch->click();
            QTRY_VERIFY_WITH_TIMEOUT(done,8000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),20000);
        };
        exercise(false);
        QVERIFY(w.isWindowModified());
        QTRY_VERIFY_WITH_TIMEOUT(correct(224),20000);
        if (player.isEmpty()) {
            QVERIFY(canvas->selection());
            const auto after=canvas->selection()->object;
            QVERIFY(before["particle"]!=after["particle"]);
            exercise(true);
            QCOMPARE(canvas->selection()->object,after);
        }
        QTRY_VERIFY(act("undo")->isEnabled());
        act("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(correct(416),20000);
        QVERIFY(!w.isWindowModified());
        if (player.isEmpty()) QCOMPARE(canvas->selection()->object,before);
        act("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(correct(224),20000);
        QVERIFY(w.isWindowModified());
        if (w.nativeActive()) {
            w.stopNative();
            QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(),18000);
        }
    }

    void timelineEditor_data() { nativePreview_data(); }
    void timelineEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("assetRoot",qEnvironmentVariable("WPE_TEST_ASSETS"));
        const auto player=qEnvironmentVariable("WPE_TEST_TIMELINE");
        if (!player.isEmpty()) {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QSettings().setValue("nativePlayer",player);
        }
        scene::Document doc("Night",640,360,"#172234");
        doc.appendLayer({{"name","远处的云层"},{"id",1},{"origin","92 180 0"},{"size","56 24"},
                         {"color","0.22 0.74 0.92"},{"alpha",.88},{"image","models/util/solidlayer.json"},{"solid",true}}, {});
        auto create=[](QString path) {
            return QJsonObject{{"op","create"},{"id",1},{"path",path},{"mode","mirror"},{"length",60},{"fps",30}};
        };
        auto key=[](QString path,int axis,int f,double v) {
            return QJsonObject{{"op","key"},{"id",1},{"path",path},{"channel",axis},
                               {"frame",f},{"value",v},{"interpolation","smooth"}};
        };
        auto mid=key("/origin",0,30,326);
        mid.insert("interpolation","custom");
        mid.insert("front",QJsonObject{{"x",.9},{"y",54}});
        mid.insert("back",QJsonObject{{"x",-.75},{"y",-54}});
        QVERIFY(doc.editTimeline({create("/origin"),create("/alpha"),key("/origin",0,0,92),key("/origin",0,12,137),
            mid,key("/origin",0,45,415),key("/origin",0,60,548),key("/origin",1,20,222),key("/origin",1,40,136),
            key("/origin",1,60,180),key("/alpha",0,15,.58),key("/alpha",0,35,1),key("/alpha",0,60,.88)}));
        const auto file=dir.filePath("scene.pkg");
        doc.save(file);
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1230,760);
        w.show();
        auto act=[&](const char *name){return w.findChild<QAction *>(name);};
        QVERIFY(act("editTimeline") && !act("editTimeline")->isEnabled());
        w.open(file);
        QTRY_VERIFY(!w.busy());
        auto *layers=w.findChild<QTreeWidget *>("layers");
        auto *canvas=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(layers && canvas);
        layers->setCurrentItem(layers->topLevelItem(0));
        QTRY_VERIFY(canvas->selection() && act("editTimeline")->isEnabled());
        QCOMPARE(act("editTimeline")->shortcut(),QKeySequence("F10"));
        const auto before=canvas->selection()->object;
        bool finished=false;
        QTimer::singleShot(90,&w,[&]{
            auto *d=w.findChild<QDialog *>("timelineDialog");
            QVERIFY(d);
            auto closeEditor=qScopeGuard([&]{if (d->isVisible() && !w.busy()) d->done(QDialog::Rejected);});
            QTimer::singleShot(60000,d,[d]{d->reject();});
            auto *v=static_cast<gui::TimelineView *>(d->findChild<QWidget *>("timelineView"));
            auto *f=d->findChild<QDoubleSpinBox *>("timelineFrame");
            auto *value=d->findChild<QDoubleSpinBox *>("timelineValue");
            auto *tabs=d->findChild<QTabWidget *>("timelineTabs");
            auto *curve=d->findChild<QComboBox *>("timelineCurve");
            auto button=[&](const char *s){return d->findChild<QPushButton *>(s);};
            QVERIFY(v && f && value && tabs && curve && button("timelineApply"));
            QCOMPARE(v->property("channels").toInt(),4);
            QCOMPARE(v->current().path,"/origin");
            f->setValue(30);
            QCOMPARE(value->value(),326.);
            QCOMPARE(curve->currentData().toString(),"custom");
            QVERIFY(!button("timelineApply")->isEnabled());
            capture(*d,"timeline-"+suffix);
            auto mouse=[&](QEvent::Type type,QPointF pos,Qt::KeyboardModifiers mods=Qt::NoModifier) {
                QMouseEvent ev(type,pos,v->mapToGlobal(pos),type==QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                               type==QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,mods);
                QApplication::sendEvent(v,&ev);
            };
            auto drag=[&](QPointF a,QPointF b,Qt::KeyboardModifiers mods=Qt::NoModifier) {
                mouse(QEvent::MouseButtonPress,a,mods);
                if (a!=b) mouse(QEvent::MouseMove,b,mods);
                mouse(QEvent::MouseButtonRelease,b,mods);
            };
            auto at=v->keyPosition(0,30);
            const auto near20=v->keyPosition(0,20)*.45+v->keyPosition(0,21)*.55;
            mouse(QEvent::MouseButtonPress,at);
            mouse(QEvent::MouseMove,near20);
            QTest::keyClick(v,Qt::Key_Escape);
            mouse(QEvent::MouseButtonRelease,near20);
            QCOMPARE(v->time(),30.);
            QVERIFY(!button("timelineApply")->isEnabled());
            drag(at,near20);
            QCOMPARE(v->time(),20.);
            button("timelineUndo")->click();
            drag(at,near20,Qt::ShiftModifier);
            QCOMPARE(v->time(),21.);
            button("timelineUndo")->click();
            drag(at,v->keyPosition(0,33));
            QCOMPARE(v->time(),33.);
            QCOMPARE(value->value(),326.);
            QVERIFY(button("timelineApply")->isEnabled());
            button("timelineUndo")->click();
            QCOMPARE(v->time(),30.);
            button("timelineRedo")->click();
            QCOMPARE(v->time(),33.);
            button("timelineUndo")->click();
            auto out=v->handlePosition(30,true);
            QVERIFY(!out.isNull());
            drag(out,out+QPointF(0,-12));
            QVERIFY(d->findChild<QDoubleSpinBox *>("timelineOutY")->value()>54);
            button("timelineUndo")->click();
            drag(v->keyPosition(0,12),v->keyPosition(0,12));
            drag(v->keyPosition(1,20),v->keyPosition(1,20),Qt::ControlModifier);
            QCOMPARE(v->selection().size(),2);
            QTest::keyClick(v,Qt::Key_Right);
            QCOMPARE(v->selection().size(),2);
            QVERIFY(v->selection().contains({0,13}) && v->selection().contains({1,21}));
            button("timelineUndo")->click();
            QVERIFY(v->selection().contains({0,12}) && v->selection().contains({1,20}));
            button("timelineRedo")->click();
            QVERIFY(v->selection().contains({0,13}) && v->selection().contains({1,21}));
            button("timelineUndo")->click();
            drag(v->keyPosition(0,30),v->keyPosition(0,30));
            v->copySelection();
            v->removeSelection();
            QVERIFY(v->currentKey().isEmpty());
            f->setValue(36);
            v->pasteSelection();
            QCOMPARE(v->currentKey()["value"].toDouble(),326.);
            QCOMPARE(v->currentKey()["front"].toObject()["y"].toDouble(),54.);
            button("timelineUndo")->click();
            button("timelineUndo")->click();
            QCOMPARE(v->currentKey()["value"].toDouble(),326.);
            f->setValue(36);
            v->pasteSelection();
            QCOMPARE(v->currentKey()["value"].toDouble(),326.);
            v->removeSelection();
            QVERIFY(v->currentKey().isEmpty());
            f->setValue(30);
            value->setValue(352);
            button("timelineWrite")->click();
            QCOMPARE(v->currentKey()["value"].toDouble(),352.);
            f->setValue(15.25);
            QVERIFY(!button("timelineWrite")->isEnabled());
            f->setValue(30);
            const auto x=v->keyPosition(0,30).x();
            v->magnify(1.2,x);
            QVERIFY(qAbs(v->keyPosition(0,30).x()-x)<.01);
            v->fit();
            tabs->setCurrentIndex(1);
            auto *mode=d->findChild<QComboBox *>("timelineMode");
            mode->setCurrentIndex(mode->findData("single"));
            button("timelineOptions")->click();
            QCOMPARE(mode->currentData().toString(),"single");
            capture(*d,"timeline-options-"+suffix);
            button("timelineUndo")->click();
            QCOMPARE(mode->currentData().toString(),"mirror");
            auto *available=d->findChild<QComboBox *>("timelineTarget");
            available->setCurrentIndex(available->findData("/scale"));
            button("timelineAdd")->click();
            QCOMPARE(v->current().path,"/scale");
            tabs->setCurrentIndex(1);
            auto *parent=d->findChild<QComboBox *>("timelineParent");
            parent->setCurrentIndex(parent->findData("/origin"));
            button("timelineOptions")->click();
            QVERIFY(v->current().linked);
            button("timelineUndo")->click();
            QVERIFY(!v->current().linked);
            button("timelineUndo")->click();
            QCOMPARE(v->current().path,"/origin");
            tabs->setCurrentIndex(2);
            f->setValue(30);
            QVERIFY(!button("timelineSeek")->isEnabled());
            auto *trust=d->findChild<QCheckBox *>("timelineTrust");
            if (!player.isEmpty()) {
                QVERIFY(trust->isEnabled());
                trust->setChecked(true);
                auto *state=d->findChild<QLabel *>("timelineNativeInfo");
                auto *image=d->findChild<QLabel *>("timelinePicture");
                for (const auto &target : {std::pair{30.,352.},std::pair{12.,137.}}) {
                    f->setValue(target.first);
                    QVERIFY(button("timelineSeek")->isEnabled());
                    button("timelineSeek")->click();
                    QVERIFY(!button("timelineApply")->isEnabled());
                    if (target.first==30.) {
                        // The immutable request remains valid while local history changes.
                        button("timelineUndo")->click();
                        QCOMPARE(value->value(),326.);
                        button("timelineRedo")->click();
                        QCOMPARE(value->value(),352.);
                    }
                    QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),30000);
                    QVERIFY2(!image->pixmap().isNull(),qPrintable(state->text()));
                    const auto shot=image->pixmap().toImage();
                    qint64 sum=0,count=0;
                    for (int y=0;y<shot.height();++y) for (int x=0;x<shot.width();++x)
                        if (qBlue(shot.pixel(x,y))>105) {sum+=(2*x+1); ++count;}
                    QVERIFY(count>5);
                    QVERIFY(qAbs(double(sum)*320/count/shot.width()-target.second)<2);
                    if (target.first==12.) QVERIFY(state->text().contains("复用"));
                }
                f->setValue(11);
                QVERIFY(image->pixmap().isNull());
                f->setValue(12);
                QVERIFY(!image->pixmap().isNull());
                capture(*d,"timeline-seek-"+suffix);
            } else QVERIFY(!trust->isEnabled());
            finished=true;
            button("timelineApply")->click();
            if (!player.isEmpty()) {
                QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
                QTRY_VERIFY(!d->isVisible());
            }
        });
        act("editTimeline")->trigger();
        QVERIFY(finished);
        QTRY_VERIFY(!w.busy());
        QTRY_VERIFY(canvas->selection() && w.isWindowModified());
        const auto changed=canvas->selection()->object;
        const auto anim=changed["origin"].toObject()["animation"].toObject();
        QCOMPARE(anim["c0"].toArray().at(2).toObject()["value"].toDouble(),352.);
        QCOMPARE(anim["options"].toObject()["mode"].toString(),"mirror");
        QVERIFY(!changed.contains("scale"));
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        QCOMPARE(canvas->selection()->object,before);
        act("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(canvas->selection()->object,changed);
        bool cancelled=false;
        QTimer::singleShot(80,&w,[&] {
            auto *d=w.findChild<QDialog *>("timelineDialog");
            QVERIFY(d);
            auto closeEditor=qScopeGuard([&]{if (d->isVisible()) d->done(QDialog::Rejected);});
            d->findChild<QDoubleSpinBox *>("timelineFrame")->setValue(30);
            d->findChild<QDoubleSpinBox *>("timelineValue")->setValue(123);
            d->findChild<QPushButton *>("timelineWrite")->click();
            QVERIFY(d->findChild<QPushButton *>("timelineApply")->isEnabled());
            QTimer::singleShot(0,d,[&] {
                if (auto *box=w.findChild<QMessageBox *>()) {
                    cancelled=true;
                    box->button(QMessageBox::Discard)->click();
                }
            });
            d->findChild<QPushButton *>("timelineCancel")->click();
        });
        act("editTimeline")->trigger();
        QVERIFY(cancelled && !w.busy());
        QCOMPARE(canvas->selection()->object,changed);
    }

    void scriptEditor_data() { nativePreview_data(); }
    void scriptEditor()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("assetRoot",qEnvironmentVariable("WPE_TEST_ASSETS"));
        const QString selectedPlayer=qEnvironmentVariable("WPE_TEST_WATCH");
        if (!selectedPlayer.isEmpty()) {
            QCOMPARE(qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED"),1);
            QSettings().setValue("nativePlayer",selectedPlayer);
        }
        scene::Document doc("Twilight",640,360,"#1b2638");
        const QString code=QString::fromUtf8(R"js('use strict';

// 按画布宽度设置起点，保持原来的高度
let center;
let elapsed = 0;

export const scriptProperties = createScriptProperties()
    .addSlider({name: 'speed', label: '速度', value: 0.65, min: 0, max: 3})
    .addSlider({name: 'range', label: '范围', value: 120, min: 0, max: 240})
    .finish();

export function init(value) {
    center = engine.canvasSize.x / 2;
    return new Vec3(center, value.y, 0);
}

export function update(value) {
    const speed = scriptProperties.speed;
    const range = scriptProperties.range;
    elapsed += engine.frametime;

    const dx = Math.sin(elapsed * speed) * range;
    return new Vec3(center + dx, value.y, 0);
}
)js");
        QJsonObject origin{{"value","320 180 0"},{"script",code},
            {"scriptproperties",QJsonObject{{"speed",.65},{"range",QJsonObject{{"value",120},{"user","amplitude"}}}}}};
        doc.appendLayer({{"name","远处的云层"},{"id",1},{"origin",origin},{"size","152 68"},{"color","0.35 0.68 0.85"},
                         {"scale","1 1 1"},{"angles","0 0 0"},{"brightness",1},{"alpha",.86},
                         {"image","models/util/solidlayer.json"},{"solid",true}}, {});
        const auto file=dir.filePath("scene.pkg");
        doc.save(file);
        pkg::writeNewFile(dir.filePath("project.json"),R"({"type":"scene","file":"scene.json","general":{"properties":{
            "amplitude":{"type":"slider","value":75,"min":0,"max":240,"text":"幅度"}
        }}})");
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1230,760);
        w.show();
        auto act=[&](const char *name){return w.findChild<QAction *>(name);};
        QVERIFY(!act("editScript")->isEnabled());
        w.open(file);
        QTRY_VERIFY(!w.busy());
        auto *layers=w.findChild<QTreeWidget *>("layers");
        auto *c=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(layers && c);
        layers->setCurrentItem(layers->topLevelItem(0));
        QTRY_VERIFY(c->selection() && act("editScript")->isEnabled());
        bool finished=false, inputDone=false;
        QTimer::singleShot(80,&w,[&] {
            auto *d=w.findChild<QDialog *>("scriptEditor");
            QVERIFY(d);
            auto closeEditor=qScopeGuard([&]{ if (d->isVisible()) d->done(QDialog::Rejected); });
            QTimer::singleShot(46000,d,[d]{d->done(QDialog::Rejected);});
            auto *edit=d->findChild<QPlainTextEdit *>("scriptText");
            auto *apply=d->findChild<QPushButton *>("applyScript");
            auto *list=d->findChild<QTreeWidget *>("scriptFields");
            auto *diag=d->findChild<QTreeWidget *>("scriptDiagnostics");
            auto *outline=d->findChild<QComboBox *>("scriptOutline");
            auto *inputs=d->findChild<QPushButton *>("editScriptInputs");
            QVERIFY(edit && apply && list && diag && inputs && outline);
            QVERIFY(!edit->isReadOnly() && !apply->isEnabled());
            QCOMPARE(edit->toPlainText(),code);
            QCOMPARE(outline->count(),3);
            QVERIFY(list->topLevelItemCount()>=6);
            QCOMPARE(diag->topLevelItemCount(),0);
            QVERIFY(!edit->document()->findBlockByNumber(3).layout()->formats().isEmpty());
            edit->moveCursor(QTextCursor::Start);
            capture(*d,"script-"+suffix);
            auto *watch=d->findChild<QPushButton *>("watchScript");
            QVERIFY(watch && watch->isEnabled());
            bool inspected=false;
            QTimer::singleShot(90,d,[&] {
                auto *dialog=d->findChild<QDialog *>("watchDialog");
                QVERIFY(dialog);
                auto closeMonitor=qScopeGuard([&]{ if (dialog->isVisible()) dialog->reject(); });
                QTimer::singleShot(40000,dialog,&QDialog::reject);
                auto *mode=dialog->findChild<QComboBox *>("watchMode");
                auto *event=dialog->findChild<QComboBox *>("watchEvent");
                auto *where=dialog->findChild<QComboBox *>("watchLine");
                auto *start=dialog->findChild<QPushButton *>("watchStart");
                auto *trust=dialog->findChild<QCheckBox *>("watchTrust");
                auto *names=dialog->findChild<QTreeWidget *>("watchNames");
                auto *history=dialog->findChild<QTreeWidget *>("watchHistory");
                auto *state=dialog->findChild<QLabel *>("watchStatus");
                QVERIFY(mode && event && where && start && trust && names && history && state);
                QCOMPARE(event->currentText(),"update");
                QVERIFY(!start->isEnabled() && !trust->isChecked() && !where->isEnabled());
                mode->setCurrentIndex(2);
                QVERIFY(where->isEnabled());
                QCOMPARE(where->findData(19)>=0,true);
                mode->setCurrentIndex(0);
                auto *name=dialog->findChild<QComboBox *>("watchName1");
                QVERIFY(name);
                name->setEditText("elapsed");
                QCOMPARE(names->topLevelItem(2)->text(1),"120");
                QCOMPARE(names->topLevelItem(2)->text(2),"75");
                QVERIFY(history->topLevelItemCount()==0);
                trust->setChecked(true);
                if (!selectedPlayer.isEmpty()) {
                    QVERIFY(start->isEnabled());
                    start->click();
                    QVERIFY(!mode->isEnabled() && !name->isEnabled());
                    QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),30000);
                    QVERIFY2(history->topLevelItemCount()==8,qPrintable(state->text()));
                    double previous=0;
                    for (int i=0;i<8;++i) {
                        const auto sample=history->topLevelItem(i)->data(0,Qt::UserRole).toJsonObject();
                        const auto values=sample.value("values").toArray();
                        QCOMPARE(values.size(),4);
                        QCOMPARE(values[0].toObject().value("name"),"$return");
                        const auto vec=values[0].toObject().value("value").toArray();
                        QCOMPARE(vec.size(),3);
                        const double elapsed=values[1].toObject().value("value").toDouble();
                        QVERIFY(elapsed>previous);
                        previous=elapsed;
                        QCOMPARE(values[2].toObject().value("value").toDouble(),75.);
                        QVERIFY(std::abs(values[3].toObject().value("value").toDouble()-.65)<.00001);
                        QVERIFY(std::abs(vec[0].toDouble()-320.-std::sin(elapsed*.65)*75)<.001);
                        QCOMPARE(vec[1].toDouble(),180.);
                    }
                    history->setCurrentItem(history->topLevelItem(2));
                    history->scrollToTop();
                    QVERIFY(mode->isEnabled());
                    capture(*dialog,"watch-"+suffix);
                    inspected=true;
                    history->itemActivated(history->currentItem(),0);
                } else {
                    QVERIFY(!start->isEnabled());
                    inspected=true;
                    dialog->reject();
                }
            });
            watch->click();
            QVERIFY(inspected && !apply->isEnabled());
            if (!selectedPlayer.isEmpty()) QCOMPARE(edit->textCursor().blockNumber(),22);
            edit->moveCursor(QTextCursor::Start);

            outline->activated(2);
            QCOMPARE(edit->textCursor().blockNumber(),16);
            edit->moveCursor(QTextCursor::Start);
            QTest::keyClick(edit,Qt::Key_Tab);
            QVERIFY(edit->toPlainText().startsWith("    'use strict'"));
            edit->undo();
            QCOMPARE(edit->toPlainText(),code);
            edit->moveCursor(QTextCursor::Start);
            auto cursor=edit->textCursor();
            cursor.setPosition(code.indexOf("export function init"));
            cursor.movePosition(QTextCursor::EndOfLine);
            edit->setTextCursor(cursor);
            QTest::keyClick(edit,Qt::Key_Return);
            QCOMPARE(edit->textCursor().positionInBlock(),4);
            edit->undo();
            QCOMPARE(edit->toPlainText(),code);
            QTimer::singleShot(30,d,[&] {
                auto *prompt=d->findChild<QDialog *>("scriptInputs");
                QVERIFY(prompt);
                QTimer::singleShot(3000,prompt,&QDialog::reject);
                auto *value=prompt->findChild<QLineEdit *>("scriptValue_range");
                QVERIFY(value);
                value->setText("90");
                inputDone=true;
                prompt->findChild<QPushButton *>("applyInputs")->click();
            });
            inputs->click();
            QVERIFY(inputDone && apply->isEnabled() && !watch->isEnabled());
            d->findChild<QPushButton *>("scriptSearch")->click();
            d->findChild<QLineEdit *>("scriptQuery")->setText("elapsed");
            d->findChild<QLineEdit *>("scriptReplacement")->setText("seconds");
            d->findChild<QPushButton *>("scriptReplaceAll")->click();
            QVERIFY(edit->toPlainText().contains("seconds") && !edit->toPlainText().contains("elapsed"));
            edit->undo();
            QCOMPARE(edit->toPlainText(),code);
            edit->redo();
            edit->moveCursor(QTextCursor::End);
            edit->insertPlainText("const bad = ;");
            QTRY_VERIFY_WITH_TIMEOUT(diag->topLevelItemCount()>0,1600);
            QVERIFY(!apply->isEnabled());
            diag->itemActivated(diag->topLevelItem(0),0);
            QVERIFY(edit->textCursor().blockNumber()>=18);
            edit->undo();
            QTRY_VERIFY_WITH_TIMEOUT(diag->topLevelItemCount()==0 && apply->isEnabled(),1600);
            finished=true;
            apply->click();
        });
        act("editScript")->trigger();
        QVERIFY(finished);
        QTRY_VERIFY(!w.busy());
        QTRY_VERIFY(c->selection() && c->selection()->object.value("origin").toObject().value("script").toString().contains("seconds"));
        const auto changed=c->selection()->object.value("origin").toObject();
        const auto range=changed.value("scriptproperties").toObject().value("range").toObject();
        QCOMPARE(range.value("value").toInt(),90);
        QCOMPARE(range.value("user").toString(),QString("amplitude"));
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        QCOMPARE(c->selection()->object.value("origin").toObject(),origin);
        act("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(c->selection()->object.value("origin").toObject(),changed);
    }

    void controlDesign_data() { nativePreview_data(); }
    void controlDesign()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto suffix=layout+"-"+theme;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        auto reset=qScopeGuard([&]{ QSettings::setDefaultFormat(fmt); });
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        scene::Document doc("Clouds",640,360,"#345678");
        doc.appendLayer({{"name","晨雾"},{"id",1},{"origin","320 180 0"},{"size","224 140"},
                         {"color","0.2 0.4 0.7"},{"solid",true},{"image","models/util/solidlayer.json"}},{});
        const auto source=dir.filePath("scene.pkg");
        doc.save(source);
        pkg::writeNewFile(dir.filePath("project.json"),R"({"type":"scene","file":"scene.json","general":{"properties":{
          "sky":{"type":"group","text":"天空","order":100},
          "clock":{"type":"bool","text":"显示时钟","value":false,"order":101},
          "time":{"type":"combo","text":"时间格式","value":"24","options":[{"value":"12","label":"12 小时"},{"value":"24","label":"24 小时"}],"condition":"clock.value","order":102},
          "color":{"type":"color","text":"星光颜色","value":"0.25 0.73 0.92","order":103},
          "clouds":{"type":"group","text":"云层与雾","order":104},
          "mist":{"type":"bool","text":"显示晨雾","value":true,"order":105},
          "speed":{"type":"slider","text":"云层速度","min":0,"max":5,"step":0.1,"precision":1,"value":1.2,"order":106}
        }}})");
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280,820);
        w.show();
        auto act=[&](const char *name){return w.findChild<QAction *>(name);};
        QVERIFY(!act("designProperties")->isEnabled());
        w.open(source);
        QTRY_VERIFY(!w.busy());
        auto *c=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        auto *layers=w.findChild<QTreeWidget *>("layers");
        QVERIFY(c && layers && layers->topLevelItemCount()==1);
        layers->setCurrentItem(layers->topLevelItem(0));
        QTRY_VERIFY(c->selection() && c->selection()->id==1);
        QTRY_VERIFY(act("designProperties")->isEnabled());
        bool created=false, applied=false, bound=false;
        QTimer::singleShot(50,&w,[&] {
            auto *d=w.findChild<QDialog *>("controlDesigner");
            QVERIFY(d);
            QTimer::singleShot(5000,d,&QDialog::reject);
            auto *table=d->findChild<QTreeWidget *>("designList");
            auto *visible=d->findChild<QCheckBox *>("visibleControls");
            QVERIFY(table && visible);
            QCOMPARE(table->topLevelItemCount(),2);
            QCOMPARE(table->topLevelItem(0)->childCount(),3);
            QCOMPARE(table->topLevelItem(1)->childCount(),2);
            visible->setChecked(true);
            QVERIFY(table->topLevelItem(0)->child(1)->isHidden());
            visible->setChecked(false);
            QTimer::singleShot(50,d,[&] {
                auto *form=w.findChild<QDialog *>("controlDefinition");
                QVERIFY(form);
                QTimer::singleShot(3000,form,&QDialog::reject);
                auto *type=form->findChild<QComboBox *>("controlType");
                QVERIFY(type && type->findData("slider")>=0);
                type->setCurrentIndex(type->findData("slider"));
                form->findChild<QLineEdit *>("controlKey")->setText("density");
                form->findChild<QLineEdit *>("controlTitle")->setText("晨雾浓度");
                form->findChild<QDoubleSpinBox *>("initialNumber")->setValue(.65);
                form->findChild<QLineEdit *>("controlCondition")->setText("mist.value");
                capture(*form,"control-form-"+suffix);
                form->findChild<QPushButton *>("commitDefinition")->click();
                created=true;
            });
            d->findChild<QPushButton *>("newControl")->click();
            QVERIFY(created);
            QCOMPARE(table->topLevelItem(1)->childCount(),3);
            d->findChild<QPushButton *>("undoControl")->click();
            QCOMPARE(table->topLevelItem(1)->childCount(),2);
            d->findChild<QPushButton *>("redoControl")->click();
            QCOMPARE(table->currentItem()->data(0,Qt::UserRole).toString(),QString("density"));
            capture(*d,"control-design-"+suffix);
            applied=true;
            d->findChild<QPushButton *>("applyDesign")->click();
        });
        act("designProperties")->trigger();
        QVERIFY(applied);
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.isWindowModified());
        auto *bind=act("bindProperty");
        QVERIFY(bind && bind->isEnabled());
        QTimer::singleShot(50,&w,[&] {
            auto *d=w.findChild<QDialog *>("bindControl");
            QVERIFY(d);
            QTimer::singleShot(4000,d,&QDialog::reject);
            auto *list=d->findChild<QTreeWidget *>("bindingTargets");
            auto *key=d->findChild<QComboBox *>("bindingKey");
            auto *submit=d->findChild<QPushButton *>("applyBinding");
            QVERIFY(list && key && submit);
            for (int i=0;i<list->topLevelItemCount();++i)
                if (list->topLevelItem(i)->data(0,Qt::UserRole).toJsonObject().value("path")=="/alpha")
                    list->setCurrentItem(list->topLevelItem(i));
            QVERIFY(key->findData("density")>=0 && key->findData("mist")<0);
            key->setCurrentIndex(key->findData("density"));
            QVERIFY(submit->isEnabled());
            capture(*d,"control-binding-"+suffix);
            bound=true;
            submit->click();
        });
        bind->trigger();
        QVERIFY(bound);
        QTRY_VERIFY(!w.busy());
        auto isLinked=[&]{ return c->selection() && c->selection()->object.value("alpha").toObject().value("user")=="density"; };
        QTRY_VERIFY(isLinked());
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!isLinked() && w.isWindowModified());
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        for (int i=0;i<2;++i) {
            act("redo")->trigger();
            QTRY_VERIFY(!w.busy());
        }
        QVERIFY(isLinked());
    }

    void repairDialog_data() { nativePreview_data(); }
    void repairDialog()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        const auto fmt=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto root=dir.filePath("assets");
        QVERIFY(QDir().mkpath(root));
        QSettings().setValue("assetRoot",root);
        auto rootScene=scene::blankScene(640,360,"#101010");
        QJsonArray items;
        for (int i=1;i<3;++i) {
            items.append(QJsonObject{{"id",i},{"name",i==1 ? "左侧灯光" : "右侧灯光"},
                {"image","models/light.json"},{"size","48 48"},{"origin",i==1 ? "160 180 0" : "480 180 0"}});
        }
        rootScene.insert("objects",items);
        const auto raw=json(rootScene);
        pkg::Archive archive("PKGV0024",raw);
        archive.prepareAppend({{"models/light.json",R"({"material":"materials/light.json"})"},
            {"materials/light.json",R"({"passes":[{"textures":["light"]}]})"}},raw.size()).apply(true);
        const auto path=dir.filePath("source.pkg");
        archive.saveWithEntry("scene.json",raw,path);
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280,820);
        w.show();
        auto act=[&](const char *name){return w.findChild<QAction *>(name);};
        w.open(path);
        QTRY_VERIFY(!w.busy());
        QImage image(48,48,QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("red.png")));
        image.fill(Qt::blue);
        QVERIFY(image.save(dir.filePath("blue.png")));
        bool done=false;
        QTimer poll;
        connect(&poll,&QTimer::timeout,&w,[&] {
            auto *d=w.findChild<QDialog *>("assetDialog");
            if (!d || !d->isVisible()) return;
            poll.stop();
            QTimer::singleShot(5000,d,&QDialog::reject);
            auto *tabs=d->findChild<QTabWidget *>("assetTabs");
            auto *list=d->findChild<QTreeView *>("missingAssets");
            auto *file=d->findChild<QLineEdit *>("repairPath");
            auto *apply=d->findChild<QPushButton *>("restoreAsset");
            QVERIFY(tabs && list && file && apply);
            QCOMPARE(tabs->count(),4);
            tabs->setCurrentIndex(3);
            QCOMPARE(list->model()->rowCount(),1);
            QCOMPARE(list->model()->index(0,2).data().toString(),QString("1, 2"));
            QVERIFY(file->isEnabled() && !apply->isEnabled());
            capture(*d,"repair-"+layout+"-"+theme);
            file->setText(dir.filePath("red.png"));
            QVERIFY(apply->isEnabled());
            done=true;
            apply->click();
        });
        poll.start(30);
        act("sceneAssets")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(done && !w.busy(),10000);
        QCOMPARE(w.image().pixelColor(160,180),QColor(Qt::red));
        QCOMPARE(w.image().pixelColor(480,180),QColor(Qt::red));
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image().pixelColor(160,180),QColor("#101010"));
        act("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        auto *tree=w.findChild<QTreeWidget *>("layers");
        tree->setCurrentItem(tree->topLevelItem(0));
        QTRY_VERIFY(act("replaceMedia")->isEnabled());
        w.replaceMediaFile(dir.filePath("blue.png"));
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image().pixelColor(160,180),QColor(Qt::blue));
        QCOMPARE(w.image().pixelColor(480,180),QColor(Qt::red));
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image().pixelColor(160,180),QColor(Qt::red));
    }

    void layerAuthoring_data() { nativePreview_data(); }
    void layerAuthoring()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        const auto fmt=QSettings::defaultFormat();
        auto reset=qScopeGuard([&]{ QSettings::setDefaultFormat(fmt); });
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (!root.isEmpty()) QSettings().setValue("assetRoot",root);
        scene::Document blank("Title",1280,720,"#182437");
        const auto source=dir.filePath("scene.pkg");
        blank.save(source);
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280,820);
        w.show();
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        QVERIFY(!act("create_text")->isEnabled());
        w.open(source);
        QTRY_VERIFY(!w.busy());
        auto *tree=w.findChild<QTreeWidget *>("layers");
        QVERIFY(tree);
        const QString suffix=layout+"-"+theme;
        auto enter=[&](const char *key,bool apply) {
            bool done=false;
            QTimer check;
            connect(&check,&QTimer::timeout,&w,[&] {
                auto *dialog=w.findChild<QDialog *>("layerDialog");
                if (!dialog || !dialog->isVisible()) return;
                check.stop();
                QTimer::singleShot(9000,dialog,&QDialog::reject);
                auto *ok=dialog->findChild<QPushButton *>("createConfirm");
                auto field=[&](const char *key){return dialog->findChild<QDoubleSpinBox *>(key);};
                auto *name=dialog->findChild<QLineEdit *>("styleName");
                QVERIFY(ok && name);
                if (QString(key)=="create_text") {
                    name->setText("标题");
                    dialog->findChild<QPlainTextEdit *>("styleText")->setPlainText("Twilight Bay");
                    field("style_pointSize")->setValue(28);
                    auto *font=dialog->findChild<QComboBox *>("styleFont");
                    if (!root.isEmpty()) {
                        const int index=font->findData("fonts/RobotoMono-Regular.ttf");
                        QVERIFY(index>=0);
                        font->setCurrentIndex(index);
                    }
                    auto *color=dialog->findChild<QLineEdit *>("style_color");
                    color->setText("bad");
                    QVERIFY(!ok->isEnabled());
                    color->setText("#f1dec0");
                    QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(),4000);
                    capture(*dialog,"text-"+suffix);
                } else if (QString(key)=="styleLayer") {
                    auto *tabs=dialog->findChild<QTabBar *>("styleTabs");
                    tabs->setCurrentIndex(1);
                    field("style_letterSpacing")->setValue(9);
                    field("style_lineSpacing")->setValue(3);
                    dialog->findChild<QCheckBox *>("style_limitRows")->setChecked(true);
                    dialog->findChild<QCheckBox *>("style_ellipsis")->setChecked(true);
                    QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(),4000);
                    capture(*dialog,"layout-"+suffix);
                } else {
                    field("style_width")->setValue(360);
                    field("style_height")->setValue(170);
                    QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(),4000);
                    if (QString(key)=="create_solid") capture(*dialog,"solid-"+suffix);
                }
                done=true;
                if (apply) ok->click(); else dialog->reject();
            });
            check.start(30);
            QVERIFY(act(key)->isEnabled());
            act(key)->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(done && !w.busy(),12000);
        };
        enter("create_text",false);
        QVERIFY(!act("undo")->isEnabled());
        enter("create_text",true);
        QCOMPARE(tree->topLevelItemCount(),1);
        QVERIFY(act("styleLayer")->isEnabled() && act("addEffect")->isEnabled());
        const auto title=w.image();
        enter("styleLayer",true);
        QVERIFY(title!=w.image());
        act("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(title,w.image());
        act("redo")->trigger();
        QTRY_VERIFY(!w.busy());
        capture(w,"type-canvas-"+suffix);
        enter("create_solid",true);
        QCOMPARE(tree->topLevelItemCount(),2);
        QCOMPARE(w.image().pixelColor(640,360),QColor(Qt::white));
        enter("create_compose",true);
        QCOMPARE(tree->topLevelItemCount(),3);
        const auto result=dir.filePath("saved.pkg");
        w.savePackage(result);
        QTRY_VERIFY(!w.busy());
        scene::Document saved(result);
        QCOMPARE(saved.get(1,"/spacing").toString(),QString("9 3"));
        QCOMPARE(saved.get(2,"/size").toString(),QString("360 170"));
        QCOMPARE(saved.get(3,"/image").toString(),QString("models/util/composelayer.json"));
    }

    void videoLayer_data() { nativePreview_data(); }
    void videoLayer()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto helper=QCoreApplication::applicationDirPath()+"/ffmpeg.exe";
        if (!QFileInfo::exists(helper)) QSKIP("Requires a deployed FFmpeg");
        QTemporaryDir dir;
        scene::Document source(fixture(dir));
        QVERIFY(Renderer(source).scene(0).pixels.save(dir.filePath("lake.png")));
        QProcess encoder;
#ifdef Q_OS_WIN
        encoder.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags|=CREATE_NO_WINDOW;
        });
#endif
        const auto movie=dir.filePath("暮色湖湾.mp4");
        encoder.start(helper,{"-v","error","-nostdin","-loop","1","-framerate","20",
            "-i",dir.filePath("lake.png"),"-vf","hue=h=30*t","-an","-frames:v","24",
            "-pix_fmt","yuv420p","-threads","2","-c:v","libx264",movie});
        QVERIFY(encoder.waitForFinished(20000));
        QCOMPARE(encoder.exitCode(),0);
        const auto meta=dir.filePath("project.json");
        pkg::writeNewFile(meta,json({{"type","video"},{"file","暮色湖湾.mp4"}}));
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1280,820);
        w.show();
        auto action=[&](const char *name){return w.findChild<QAction *>(name);};
        QVERIFY(action("importVideo")->isEnabled());
        w.open(meta);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        QCOMPARE(tree->topLevelItemCount(),1);
        QCOMPARE(tree->currentItem(),tree->topLevelItem(0));
        QVERIFY(action("addEffect")->isEnabled());
        QVERIFY(action("undo")->isEnabled());
        QCOMPARE(w.image().size(),QSize(1280,720));
        const auto first=w.image();
        capture(w,"video-"+layout+"-"+theme);
        w.importVideo(movie);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        QCOMPARE(tree->topLevelItemCount(),2);
        action("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        QCOMPARE(tree->topLevelItemCount(),1);
        action("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        QCOMPARE(tree->topLevelItemCount(),2);
        const auto broken=dir.filePath("broken.mp4");
        pkg::writeNewFile(broken,"truncated");
        w.importVideo(broken);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        QCOMPARE(tree->topLevelItemCount(),2);
        QCOMPARE(w.image(),first);
        const auto copy=dir.filePath("check.pkg");
        w.savePackage(copy);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        scene::Document doc(copy);
        Renderer renderer(doc);
        QCOMPARE(renderer.scene(0).pixels,first);
        QVERIFY(renderer.layer(2,0,0,700).pixels!=first);
    }

    void projectedCamera_data() { nativePreview_data(); }
    void projectedCamera()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto path=qEnvironmentVariable("WPE_TEST_SCREEN");
        if (path.isEmpty()) QSKIP("Set WPE_TEST_SCREEN to the local S24 package");
        gui::Window w(layout,theme);
        w.resize(1260,800);
        w.show();
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),30000);
        auto *action=w.findChild<QAction *>("sceneProjection");
        QVERIFY(action && action->isEnabled());
        bool complete=false;
        QTimer watch;
        connect(&watch,&QTimer::timeout,&w,[&] {
            auto *dlg=w.findChild<QDialog *>("projectionDialog");
            if (!dlg || !dlg->isVisible()) return;
            watch.stop();
            auto *table=dlg->findChild<QTreeWidget *>("projectionLayers");
            auto *zoom=dlg->findChild<QDoubleSpinBox *>("cameraZoom");
            auto *cameras=dlg->findChild<QComboBox *>("cameraList");
            complete=table && table->topLevelItemCount()==54 && zoom && !zoom->isEnabled() &&
                     cameras && cameras->count()==2;
            capture(*dlg,"projection-"+layout+"-"+theme);
            if (complete) {
                cameras->setCurrentIndex(1);
                complete=zoom->isEnabled();
                zoom->setValue(1.2);
                dlg->findChild<QPushButton *>("applyCamera")->click();
            } else dlg->reject();
        });
        watch.start(100);
        action->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(complete,30000);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),30000);
        QVERIFY(w.windowTitle().contains("*"));
    }

    void fontCoverage()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid() && QDir().mkpath(folder.filePath("assets/fonts")));
        const auto root=folder.filePath("assets");
        scene::Document doc("Fonts",640,360,"#000000");
        doc.appendLayer({{"id",1},{"text","Plain"},{"font","systemfont_arial"}},
                        {{"fonts/Bad.ttf","invalid"}});
        doc.appendLayer({{"id",2},{"text","Missing"},{"font","fonts/Missing.ttf"}},{});
        doc.appendLayer({{"id",3},{"text",QJsonObject{{"script","function x() {}"}}},{"font","systemfont_arial"}},{});
        doc.appendLayer({{"id",4},{"text","Bad"},{"font","fonts/Bad.ttf"}},{});
        doc.appendLayer({{"id",5},{"text","Long"},{"font","systemfont_unknownwpetest"}},{});
        const auto before=doc.get({},"");
        const auto layers=scene::checkFonts(doc,root).value("layers").toArray();
        QCOMPARE(layers.size(),5);
        auto at=[&](int index){return layers.at(index).toObject();};
        auto info=[&](int index){return at(index).value("details").toObject();};
        QCOMPARE(info(0).value("unresolvedGlyphCount").toInt(),0);
        QCOMPARE(info(1).value("fontStatus").toString(),"missing");
        QCOMPARE(at(2).value("state").toString(),"runtime");
        QCOMPARE(at(2).value("bindings").toArray(),QJsonArray{"text.script"});
        QCOMPARE(info(3).value("fontStatus").toString(),"invalid");
        QCOMPARE(at(4).value("state").toString(),"alias-unavailable");
        QCOMPARE(scene::fontInput(doc,root,"fonts/../escape.ttf").error,"unreadable");
        QCOMPARE(scene::fontInput(doc,root,"remote.ttf").error,"unsupported");
        QCOMPARE(scene::fontInput(doc,{},"fonts/Missing.ttf").error,"library-unset");
        const auto single=scene::checkFonts(doc,root,2).value("layers").toArray();
        QCOMPARE(single,QJsonArray{layers.at(1)});
        QCOMPARE(before,doc.get({},""));
        auto text=QJsonObject{{"font","systemfont_arial"},{"text",QString::fromUcs4(U"A\U0010fffd")}};
        auto meta=scene::typeset(text,{}, {},false).meta;
        QCOMPARE(meta,scene::typeset(text,{}, {},true).meta);
        QCOMPARE(meta.value("missingGlyphs").toArray(),QJsonArray{"U+10FFFD"});
        QCOMPARE(meta.value("unresolvedGlyphs").toArray(),QJsonArray{"U+10FFFD"});
        QCOMPARE(scene::fontIssue(meta),"unresolved");
        text["text"]="Hello\n\nWorld";
        meta=scene::typeset(text,{}, {},true).meta;
        QCOMPARE(meta.value("rows").toInt(),3);
        QCOMPARE(meta.value("unresolvedGlyphCount").toInt(),0);
    }

    void textSurfaceMetrics()
    {
        QJsonObject text{{"font","systemfont_consolas"},{"text","WPE\n19"},{"pointsize",18},
                         {"padding","8 5"},{"spacing","2 7"},{"verticalalign","top"},{"horizontalalign","left"}};
        auto measure=[&]{return scene::typeset(text,{}, {},false).meta;};
        auto m=measure();
        QCOMPARE(m.value("pixelSize").toDouble(),75.);
        QCOMPARE(m["left"].toDouble(),-8.);
        QCOMPARE(m["top"].toDouble(),-5.);
        const int step=m["rowStep"].toInt();
        const int ascent=m["baseline"].toInt()-5;
        const int descent=m["descent"].toInt();
        QCOMPARE(step,m["lineHeight"].toInt()+7);
        QCOMPARE(m["height"].toInt(),step*2+10);
        if (m["fontSource"]=="installed") {
            // The selected Windows font differs in hhea vs WinAscent.
            // Allow one scene pixel of rounding across font revisions.
            QVERIFY(qAbs(ascent-56)<=1);
            QVERIFY(qAbs(descent-20)<=1);
            QVERIFY(qAbs(step-95)<=1);
        }
        text["verticalalign"]="bottom";
        text["horizontalalign"]="right";
        m=measure();
        QCOMPARE(m["top"].toInt(),-5-ascent-descent-step);
        QCOMPARE(m["left"].toInt(),8-m["width"].toInt());
        text["spacing"]="-1 -4";
        text["verticalalign"]="center";
        text["horizontalalign"]="center";
        m=measure();
        QCOMPARE(m["height"].toInt(),(step-11)*2+10);
        QCOMPARE(m["top"].toInt(),-5-(ascent+step-11+1)/2);
        QCOMPARE(m["left"].toInt(),-(m["width"].toInt()+1)/2);
        text["text"]="WPE\n";
        QCOMPARE(measure().value("rows").toInt(),2);
        text["text"]="WPE";
        const auto plain=measure().value("width").toInt();
        text["text"]="WPE  ";
        QVERIFY(measure().value("width").toInt()>plain);
    }

    void cameraPaths_data() { nativePreview_data(); extraWallpaperThemes(); }
    void cameraPaths()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        scene::Document doc("观景台",1280,720,"#132944");
        using O=QJsonObject;
        const QJsonArray setup{
            O{{"op","create"},{"name","远景停留"},{"length",60}},
            O{{"op","create"},{"name","向右推进"},{"length",180}},
            O{{"op","create"},{"name","回到起点"},{"length",90}},
            O{{"op","queue"},{"queue","sequential"}},
            O{{"op","key"},{"index",1},{"frame",0},{"x",-120},{"y",10},{"zoom",1.}},
            O{{"op","key"},{"index",1},{"frame",30},{"x",-96},{"y",16},{"zoom",1.05}},
            O{{"op","key"},{"index",1},{"frame",75},{"x",-48},{"y",24},{"zoom",1.15},{"interpolation","smooth"}},
            O{{"op","key"},{"index",1},{"frame",120},{"x",24},{"y",30},{"zoom",1.25}},
            O{{"op","key"},{"index",1},{"frame",150},{"x",72},{"y",32},{"zoom",1.3}},
            O{{"op","key"},{"index",1},{"frame",180},{"x",96},{"y",32},{"zoom",1.3}}
        };
        const auto snap=scene::camera::edit(doc,{},{},setup);
        const auto owner=snap.value("id").toInteger();
        doc.exportProject(dir.filePath("camera"),"packed","观景台");
        gui::Window w(layout,theme);
        w.resize(1160,710);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        w.open(dir.filePath("camera/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *action=w.findChild<QAction *>("cameraPathsAction");
        QVERIFY(action && action->isEnabled());
        QCOMPARE(action->shortcut(),QKeySequence("Ctrl+Shift+F10"));
        int pass=0;
        QTimer watch;
        connect(&watch,&QTimer::timeout,&w,[&]{
            auto *dlg=w.findChild<QDialog *>("cameraPaths");
            if (!dlg || !dlg->isVisible()) return;
            watch.stop();
            bool done=false;
            auto guard=qScopeGuard([&]{if (!done) dlg->reject();});
            auto *list=dlg->findChild<QTreeWidget *>("pathList");
            auto *keys=dlg->findChild<QTreeWidget *>("pathKeys");
            auto *frame=dlg->findChild<QSpinBox *>("pathFrame");
            auto *x=dlg->findChild<QDoubleSpinBox *>("pathValue_x");
            auto *queue=dlg->findChild<QComboBox *>("pathQueue");
            auto *name=dlg->findChild<QLineEdit *>("pathName");
            auto *on=dlg->findChild<QCheckBox *>("pathVisible");
            auto *duration=dlg->findChild<QSpinBox *>("pathLength");
            auto *seek=dlg->findChild<QSlider *>("pathSlider");
            auto button=[&](const QString &id){return dlg->findChild<QPushButton *>("path"+id);};
            for (auto label : {"Undo","Redo","Insert","MoveKey","RemoveKey","Apply","Duplicate","Add",
                               "Up","Down","Remove"}) QVERIFY(button(label));
            QVERIFY(list && keys && frame && x && queue && name && on && duration && seek);
            QCOMPARE(list->topLevelItemCount(),3);
            QCOMPARE(queue->currentData().toString(),"sequential");
            QVERIFY(!button("Apply")->isEnabled());
            list->setCurrentItem(list->topLevelItem(1));
            QCOMPARE(keys->topLevelItemCount(),6);
            QCOMPARE(name->text(),"向右推进");
            keys->setCurrentItem(keys->topLevelItem(2));
            QCOMPARE(frame->value(),75);
            QCOMPARE(x->value(),-48.);
            if (!pass) {
                keys->setFocus();
                QTest::qWait(60);
                capture(*dlg,"paths-"+layout+"-"+theme);
                dlg->resize(734,453);
                QTest::qWait(25);
                QVERIFY(keys->height()>=78);
                QVERIFY(dlg->rect().contains(button("Apply")->mapTo(dlg,button("Apply")->rect().center())));
                button("Duplicate")->click();
                QCOMPARE(list->topLevelItemCount(),4);
                button("Up")->click();
                QCOMPARE(list->currentItem(),list->topLevelItem(1));
                button("Down")->click();
                QCOMPARE(list->currentItem(),list->topLevelItem(2));
                on->setChecked(false);
                QVERIFY(list->currentItem()->text(0).contains("停用"));
                queue->setCurrentIndex(1);
                button("Remove")->click();
                button("Add")->click();
                QCOMPARE(list->topLevelItemCount(),4);
                QVERIFY(button("Apply")->isEnabled());
                done=true;
                ++pass;
                dlg->reject();
                return;
            }
            seek->setValue(90);
            QCOMPARE(frame->value(),90);
            QVERIFY(x->value()>-48. && x->value()<24.);
            QVERIFY(button("MoveKey")->isEnabled());
            button("MoveKey")->click();
            QCOMPARE(keys->currentItem()->text(0),"90");
            QCOMPARE(x->value(),-48.);
            frame->setValue(120);
            button("MoveKey")->click();
            QCOMPARE(keys->topLevelItemCount(),6);
            QVERIFY(dlg->findChild<QLabel *>("pathStatus")->text().contains("未应用"));
            frame->setValue(95);
            x->setValue(-45.5);
            QCOMPARE(keys->topLevelItemCount(),7);
            QCOMPARE(keys->currentItem()->text(2),"—");
            button("Insert")->click();
            QVERIFY(!button("Insert")->isEnabled());
            QVERIFY(keys->currentItem()->text(2)!="—");
            button("RemoveKey")->click();
            QCOMPARE(keys->topLevelItemCount(),6);
            button("Undo")->click();
            QCOMPARE(keys->topLevelItemCount(),7);
            button("Redo")->click();
            QCOMPARE(keys->topLevelItemCount(),6);
            duration->setValue(90);
            QCOMPARE(keys->topLevelItem(2)->text(0),"45");
            QCOMPARE(seek->maximum(),90);
            QVERIFY(button("Apply")->isEnabled());
            done=true;
            ++pass;
            button("Apply")->click();
        });
        for (int i=1;i<=2;++i) {
            watch.start(20);
            action->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(pass==i && !w.busy(),10000);
            QTRY_COMPARE(w.isWindowModified(),i==2);
        }
        w.findChild<QAction *>("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && !w.isWindowModified(),10000);
        w.findChild<QAction *>("redo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && w.isWindowModified(),10000);
        const auto path=dir.filePath("camera-check.pkg");
        w.savePackage(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && QFileInfo::exists(path),10000);
        scene::Document reload(path);
        const auto current=scene::camera::open(reload,owner);
        QCOMPARE(current["count"].toInt(),3);
        QCOMPARE(scene::camera::sample(current,1,45)["x"].toDouble(),-48.);
        QCOMPARE(scene::camera::sample(current,1,90)["seconds"].toDouble(),3.);
    }

    void fontReview_data() { nativePreview_data(); }
    void fontReview()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        const bool engine=QFileInfo::exists(root+"/fonts/Segment7Standard.otf");
        if (!engine) {
            root=dir.filePath("assets");
            QVERIFY(QDir().mkpath(root));
        }
        QSettings().setValue("assetRoot",root);
        scene::Document doc("车站时刻表",960,540,"#162b46");
        auto add=[&](int id,QString name,QString font, QJsonValue content) {
            doc.appendLayer({{"id",id},{"name",name},{"font",font},{"text",content},
                             {"origin",QString("480 %1 0").arg(510-id*60)},
                             {"pointsize",9},{"visible",id!=6}},{});
        };
        add(1,"车站名称","systemfont_arial","Shinjuku");
        add(2,"发车时间",engine ? "fonts/Segment7Standard.otf" : "systemfont_arial",
            QJsonObject{{"value","08：26"},{"script","export function update(v) { return v; }"}});
        add(3,"站台编号","systemfont_consolas","04");
        add(4,"下一站","systemfont_arial","新宿");
        add(5,"日期",engine ? "fonts/RobotoMono-Regular.ttf" : "systemfont_arial","12 / 30");
        add(6,"到达时间","fonts/StationDisplay.ttf","09:08");
        add(7,"线路代号","systemfont_consolas","E-27");
        doc.exportProject(dir.filePath("station"),"packed","车站时刻表");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        w.open(dir.filePath("station/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *action=w.findChild<QAction *>("fontReviewAction");
        QVERIFY(tree && tree->topLevelItemCount()==7 && action && action->isEnabled());
        bool located=false;
        QTimer probe;
        connect(&probe,&QTimer::timeout,&w,[&]{
            auto *dialog=w.findChild<QDialog *>("fontReview");
            if (!dialog || !dialog->isVisible()) return;
            probe.stop();
            auto cleanup=qScopeGuard([&]{if (!located) dialog->reject();});
            auto *list=dialog->findChild<QTreeWidget *>("fontLayers");
            auto *query=dialog->findChild<QLineEdit *>("fontQuery");
            auto *only=dialog->findChild<QCheckBox *>("fontProblems");
            auto *details=dialog->findChild<QPlainTextEdit *>("fontDetails");
            auto *locate=dialog->findChild<QPushButton *>("locateFontLayer");
            QVERIFY(list && query && only && details && locate && details->isReadOnly());
            QCOMPARE(list->topLevelItemCount(),7);
            list->setCurrentItem(list->topLevelItem(1));
            QVERIFY(details->toPlainText().contains("text.script"));
            if (engine) {
                QVERIFY(details->toPlainText().contains("U+FF1A"));
                query->setText("u+ff1a");
                QVERIFY(list->topLevelItem(0)->isHidden());
                QVERIFY(!list->topLevelItem(1)->isHidden());
                query->clear();
            }
            list->setFocus();
            QTest::qWait(60);
            capture(*dialog,"fonts-"+layout+"-"+theme);
            dialog->resize(620,405);
            QTest::qWait(30);
            QVERIFY(list->height()>60);
            QVERIFY(dialog->rect().contains(locate->mapTo(dialog,locate->rect().center())));
            query->setText("no such layer");
            QVERIFY(!locate->isEnabled() && details->toPlainText().isEmpty());
            only->setChecked(true);
            query->setText("stationdisplay");
            QCOMPARE(list->currentItem(),list->topLevelItem(5));
            QVERIFY(locate->isEnabled());
            located=true;
            locate->click();
        });
        probe.start(25);
        action->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(located && !w.busy(),10000);
        QTRY_COMPARE(tree->currentItem(),tree->topLevelItem(5));
        QVERIFY(!w.isWindowModified());
    }

    void layerBlend_data() { nativePreview_data(); }
    void layerBlend()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto fmt=QSettings::defaultFormat();
        const auto reset=qScopeGuard([&]{QSettings::setDefaultFormat(fmt);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());

        scene::Document doc("远山",960,540,"#162b46");
        QImage img(960,540,QImage::Format_RGBA8888);
        {
            QPainter painter(&img);
            QLinearGradient sky(0,0,0,540);
            sky.setColorAt(0,QColor("#324470"));
            sky.setColorAt(.58,QColor("#de967f"));
            sky.setColorAt(1,QColor("#ffda97"));
            painter.fillRect(img.rect(),sky);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#fff3ce"));
            painter.drawEllipse(QPoint(646,235),61,61);
            const QColor ridges[]{"#9b667b","#674e70","#384160","#202d49","#162338"};
            for (int i=0;i<5;++i) {
                QPolygonF ridge{{0,540}};
                for (int x=0;x<=960;x+=6)
                    ridge << QPointF(x,268+44*i+40*std::sin(.008*x+3*i)+19*std::cos(.026*x+i)
                                         +6*std::cos(.082*x+2*i)+3*std::sin(.19*x));
                ridge << QPointF(960,540);
                painter.setBrush(ridges[i]);
                painter.drawPolygon(ridge);
            }
        }
        QVERIFY(img.save(dir.filePath("ridges.png")));
        scene::importImage(doc,dir.filePath("ridges.png"),"远山与落日");
        {
            QPainter painter(&img);
            QRadialGradient haze(QPointF(646,235),520);
            haze.setColorAt(0,QColor("#ffe5ac"));
            haze.setColorAt(.5,QColor("#b76c57"));
            haze.setColorAt(1,QColor("#223455"));
            painter.fillRect(img.rect(),haze);
        }
        QVERIFY(img.save(dir.filePath("haze.png")));
        scene::importImage(doc,dir.filePath("haze.png"),"暖色渐变");
        doc.exportProject(dir.filePath("ridges"),"packed","远山");
        gui::Window w(layout,theme);
        w.resize(1190,734);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        auto act=[&](const char *key){return w.findChild<QAction *>(key);};
        w.open(dir.filePath("ridges/project.json"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *tree=w.findChild<QTreeWidget *>("layers");
        QVERIFY(tree && tree->topLevelItemCount()==2);
        tree->setCurrentItem(tree->topLevelItem(1));
        auto *box=w.findChild<QComboBox *>("layerBlend");
        auto *hint=w.findChild<QLabel *>("blendNotice");
        auto ready=[&](int mode){
            return box && box->isVisible() && box->isEnabled() && box->currentData().toInt()==mode && !w.busy();
        };
        QTRY_VERIFY(ready(0) && hint && !hint->isVisible());
        QCOMPARE(box->count(),33);
        auto *whole=w.findChild<QPushButton *>("all");
        QVERIFY(whole && !whole->icon().isNull());
        auto sceneIcon=[&]{return whole->icon().pixmap(QSize(44,26)).toImage();};
        const auto initial=sceneIcon();
        auto choose=[&](int mode) {
            box->setCurrentIndex(box->findData(mode));
            emit box->activated(box->currentIndex());
        };
        choose(12);
        QTRY_VERIFY(ready(12) && w.isWindowModified() && act("undo")->isEnabled());
        const auto soft=sceneIcon();
        QVERIFY(soft!=initial);
        if (layout=="studio") capture(w,"layer-blend-"+layout+"-"+theme);
        choose(10);
        QTRY_VERIFY(ready(10) && hint->isVisible());
        QVERIFY(soft!=sceneIcon());
        if (layout=="classic") capture(w,"layer-blend-"+layout+"-"+theme);
        act("undo")->trigger();
        QTRY_VERIFY(ready(12) && !hint->isVisible());
        QCOMPARE(sceneIcon(),soft);
        act("undo")->trigger();
        QTRY_VERIFY(ready(0) && !w.isWindowModified());
        act("redo")->trigger();
        QTRY_VERIFY(ready(12));
        act("undo")->trigger();
        QTRY_VERIFY(ready(0) && !w.isWindowModified());
        w.close();
    }

    void blendCoverage()
    {
        QImage raw(8,8,QImage::Format_RGBA8888);
        raw.fill(QColor(80,224,16,0));
        QImage surface(32,32,QImage::Format_ARGB32_Premultiplied);
        const auto base=qRgb(180,20,100);
        const auto low=qRgb(80,20,16);
        Layer l;
        l.object={{"image","models/demo.json"},{"colorBlendMode",5}};
        l.rect=QRectF(-4,-4,8,8);
        l.world=QTransform::fromScale(1,-1)*QTransform::fromTranslate(16,16);
        l.opacity=0;
        l.proxy=raw;
        QVERIFY(l.hit({16,16}));
        QVERIFY(!l.hit({12,20}));
        QVERIFY(l.state().value("effectiveVisible").toBool());
        for (int angle : {0,45,90}) {
            surface.fill(base);
            QTransform view;
            view.translate(12,14);
            view.rotate(angle);
            view.scale(2,2);
            view.translate(-16,-16);
            QVERIFY(composite::draw(surface,l,view,l.rect,raw));
            QCOMPARE(surface.pixel(12,14),low);
            QCOMPARE(surface.pixel(1,1),base);
            if (angle==45) QCOMPARE(surface.pixel(4,6),base);
        }
        l.visible=false;
        QVERIFY(!l.drawn() && !l.hit({16,16}));
        l.visible=true;
        l.object["colorBlendMode"]=10;
        surface.fill(base);
        QVERIFY(composite::draw(surface,l,QTransform::fromTranslate(-17,-17),l.rect,raw));
        QCOMPARE(surface.pixel(0,0),qRgb(180,224,100));
        QCOMPARE(surface.pixel(3,3),base);
        l.object["colorBlendMode"]=21;
        QVERIFY(!l.drawn() && !l.hit({16,16}));
        l.opacity=.5;
        QVERIFY(l.drawn() && !l.hit({16,16}));
        raw.fill(QColor(80,224,16,128));
        surface.fill(Qt::transparent);
        QVERIFY(composite::draw(surface,l,{},l.rect,raw));
        QCOMPARE(surface.pixel(16,16),qRgba(20,56,4,64));
        surface.fill(Qt::transparent);
        l.proxy=raw;
        Layout layout;
        layout.layers={l};
        layout.size=surface.size();
        QPainter p(&surface);
        QVERIFY(composite::drag(p,layout,QRectF(14,14,5,5)));
        p.end();
        QCOMPARE(surface.pixel(16,16),qRgba(20,56,4,64));
        QCOMPARE(surface.pixel(13,13),0u);
        QCOMPARE(surface.pixel(19,19),0u);
    }

    void textBlendAndBindings()
    {
        Layer text;
        text.object={{"text","H"},{"colorBlendMode",5}};
        text.rect=QRectF(0,0,2,1);
        text.world=QTransform::fromScale(1,-1);
        text.proxy=QImage(2,1,QImage::Format_RGBA8888);
        text.proxy.fill(Qt::transparent);
        text.proxy.setPixelColor(0,0,QColor(191,98,64));
        text.opacity=.47;
        QVERIFY(text.hit({.5,.5}) && !text.hit({1.5,.5}) && !text.ignoresOpacity());
        QImage pixels(2,1,QImage::Format_ARGB32_Premultiplied);
        const auto blue=qRgb(69,130,216);
        const QMap<int,QRgb> reference{{5,qRgb(69,115,144)},{10,qRgb(126,130,216)},
                                       {2,qRgb(61,114,195)},{31,qRgb(159,176,246)},{32,qRgb(76,143,243)}};
        for (auto it=reference.cbegin();it!=reference.cend();++it) {
            pixels.fill(blue);
            text.object["colorBlendMode"]=it.key();
            QVERIFY(composite::draw(pixels,text,{},text.rect,text.proxy));
            QCOMPARE(pixels.pixel(1,0),blue);
            const auto ink=pixels.pixel(0,0);
            QVERIFY(qAbs(qRed(ink)-qRed(it.value()))<=2);
            QVERIFY(qAbs(qGreen(ink)-qGreen(it.value()))<=2);
            QVERIFY(qAbs(qBlue(ink)-qBlue(it.value()))<=2);
        }
        text.opacity=0;
        text.object["colorBlendMode"]=5;
        QVERIFY(!text.drawn() && !text.hit({.5,.5}));
        scene::Document doc("Binding",32,32,"#102030");
        QJsonObject wrapped{{"value",7},{"user","composite"},{"future",QJsonArray{6,1}},
                            {"script","export function update(value){return value;}"}};
        doc.appendLayer({{"id",1},{"text","H"},{"colorBlendMode",wrapped}}, {});
        const auto before=doc.get(1,"");
        const auto state=editLayer(doc,1,{{"blendMode",5}});
        QVERIFY(state.value("blendBound").toBool() && !state.value("ignoresOpacity").toBool());
        wrapped["value"]=5;
        QCOMPARE(doc.get(1,"/colorBlendMode").toObject(),wrapped);
        doc.undo();
        QCOMPARE(doc.get(1,""),before);
        doc.redo();
        QCOMPARE(doc.get(1,"/colorBlendMode").toObject(),wrapped);
        doc.appendLayer({{"id",2},{"text","Y"},{"colorBlendMode",77}},{});
        doc.appendLayer({{"id",3},{"name","Group"}},{});
        doc.appendLayer({{"id",4},{"image","models/test.json"}},{});
        const auto stamp=doc.editStamp();
        QVERIFY_THROWS_EXCEPTION(pkg::Error,editLayer(doc,2,{{"blendMode",2}}));
        QVERIFY_THROWS_EXCEPTION(pkg::Error,editLayer(doc,3,{{"blendMode",3}}));
        editLayer(doc,4,{{"blendMode",0}});
        QCOMPARE(doc.editStamp(),stamp);
        QVERIFY(!doc.get(4,"").toObject().contains("colorBlendMode"));
    }

    void staticBlendAndLibrary()
    {
        const QMap<int,QPainter::CompositionMode> modes {
            {1,QPainter::CompositionMode_Darken},{2,QPainter::CompositionMode_Multiply},
            {3,QPainter::CompositionMode_ColorBurn},{6,QPainter::CompositionMode_Lighten},
            {7,QPainter::CompositionMode_Screen},{8,QPainter::CompositionMode_ColorDodge},
            {9,QPainter::CompositionMode_Plus},{11,QPainter::CompositionMode_Overlay},
            {12,QPainter::CompositionMode_SoftLight},{13,QPainter::CompositionMode_HardLight},
            {18,QPainter::CompositionMode_Difference},{19,QPainter::CompositionMode_Exclusion},
            {31,QPainter::CompositionMode_Plus},{99,QPainter::CompositionMode_SourceOver}
        };
        Layer layer;
        for (auto it=modes.begin();it!=modes.end();++it) {
            layer.object.insert("colorBlendMode",QJsonObject{{"value",it.key()}});
            QCOMPARE(layer.composition(),it.value());
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto library=dir.filePath("assets");
        QVERIFY(QDir().mkpath(library+"/materials"));
        QVERIFY(QDir().mkpath(library+"/models"));
        scene::Document doc("Assets",32,32,"#000000");
        doc.appendLayer({{"id",1},{"image","models/demo.json"},{"origin","16 16 0"},
                         {"size","32 32"},{"colorBlendMode",99}}, {});
        Renderer renderer(doc);
        QCOMPARE(renderer.scene(0).meta.value("failed").toInt(),1);
        pkg::writeNewFile(library+"/models/demo.json",R"({"material":"materials/demo.json"})");
        pkg::writeNewFile(library+"/materials/demo.json",R"({"passes":[{"textures":["demo"]}]})");
        QImage image(32,32,QImage::Format_RGBA8888);
        image.fill(Qt::red);
        pkg::writeNewFile(library+"/materials/demo.tex",scene::maskTexture(image));
        renderer.assetRoot=library;
        auto rendered=renderer.scene(0);
        QCOMPARE(rendered.pixels.pixelColor(16,16),QColor(Qt::red));
        QCOMPARE(rendered.meta.value("issueSummary").toObject().value("info").toObject()
            .value("static-limit").toArray(),QJsonArray{1});
        image.fill(Qt::blue);
        doc.appendLayer({{"id",2}},{{"materials/demo.tex",scene::maskTexture(image)}});
        QCOMPARE(renderer.scene(0).pixels.pixelColor(16,16),QColor(Qt::blue));
        doc.undo();
        renderer.textures.clear();
        QCOMPARE(renderer.scene(0).pixels.pixelColor(16,16),QColor(Qt::red));
        doc.appendLayer({{"id",3}},{{"materials/demo.tex","broken"}});
        QCOMPARE(renderer.scene(0).meta.value("failed").toInt(),1);
    }

    void screenBlend()
    {
        const auto path=qEnvironmentVariable("WPE_TEST_SCREEN");
        const auto root=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (path.isEmpty() || root.isEmpty()) QSKIP("Set WPE_TEST_SCREEN to S24 and WPE_TEST_ASSETS to the engine library");
        QTemporaryDir dir;
        const auto oldFormat=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(oldFormat);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("assetRoot",root);
        scene::Document doc(path);
        Renderer renderer(doc);
        QCOMPARE(renderer.layer(267,120).meta.value("fontSource").toString(),QString("system"));
        QCOMPARE(renderer.layer(2045,120).meta.value("fontSource").toString(),QString("package"));
        renderer.assetRoot=root;
        auto result=renderer.scene(960);
        QCOMPARE(result.meta.value("failed").toInt(),0);
        auto layout=Layout::from(doc);
        QCOMPARE(layout.at(133).composition(),QPainter::CompositionMode_Screen);
        QCOMPARE(layout.at(131).composition(),QPainter::CompositionMode_SourceOver);
        QCOMPARE(result.meta.value("issueSummary").toObject().value("errors").toInt(),0);
        const auto info=result.meta.value("issueSummary").toObject().value("info").toObject();
        QVERIFY(!info.contains("system-font"));
        QCOMPARE(result.meta.value("fontSources").toObject().value("package").toInt(),5);
        QCOMPARE(result.meta.value("fontSources").toObject().value("engine").toInt(),3);
        QVERIFY(info.value("off-canvas").toArray().contains(267));
        doc.set(133,"/visible",false);
        const auto base=renderer.scene(960).pixels;
        int brighter=0;
        for (int y=214;y<372;++y) for (int x=400;x<560;++x) {
            const int diff=qGray(result.pixels.pixel(x,y))-qGray(base.pixel(x,y));
            QVERIFY(diff>=-4);
            brighter+=diff>12;
        }
        QVERIFY(brighter>60);
        const auto folder=qEnvironmentVariable("WPE_TEST_CAPTURES");
        if (!folder.isEmpty()) QVERIFY(result.pixels.save(QDir(folder).filePath("s24-screen.png")));
        gui::Window w("classic","dark");
        w.resize(1240,795);
        w.show();
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *button=w.findChild<QPushButton *>("issues");
        QVERIFY(button->text().contains("预览说明") && !button->isChecked());
        button->click();
        QCOMPARE(w.findChild<QListWidget *>("previewNotes")->count(),2);
        capture(w,"s24-notes");
    }

    void videoSources()
    {
        const auto path=qEnvironmentVariable("WPE_TEST_COMPOSE");
        if (path.isEmpty()) QSKIP("Set WPE_TEST_COMPOSE to the local S05 package");
        gui::Window w("studio","dark");
        w.resize(1280,820);
        w.show();
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        const auto full=w.image();
        QVERIFY(!full.isNull());
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *list=w.findChild<QListWidget *>("effectStack");
        tree->setCurrentItem(tree->topLevelItem(1));
        w.findChild<QAction *>("layerPreview")->trigger();
        QTRY_VERIFY(list->count()==1 && list->isVisible());
        QVERIFY(list->item(0)->text().contains("简单的音频响应"));
        QCOMPARE(w.image(),full);
        tree->setCurrentItem(tree->topLevelItem(0));
        auto inputs=[&]{return w.findChild<QComboBox *>("inputTextures");};
        QTRY_VERIFY(inputs() && inputs()->count()==4);
        QVERIFY(inputs()->itemText(2).contains("白天"));
        QVERIFY(inputs()->itemText(2).contains("视频"));
        QVERIFY(w.findChild<QLineEdit *>("field_multiply2")->accessibleName().contains("脚本"));
        inputs()->setCurrentIndex(2);
        capture(w,"video-sources");
        w.findChild<QPushButton *>("browseInput")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        QVERIFY(!w.image().isNull() && w.image()!=full);
    }

    void paintMask_data() { nativePreview_data(); }
    void paintMask()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto assets=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (assets.isEmpty()) QSKIP("Set WPE_TEST_ASSETS to exercise native mask slots");
        const bool flow=layout=="classic";
        QTemporaryDir dir;
        scene::Document reference(fixture(dir));
        Renderer renderer(reference);
        auto file=dir.filePath("lake.png");
        QVERIFY(renderer.scene(0).pixels.save(file));
        scene::Document doc("Lake",1280,720,"#000000");
        scene::importImage(doc,file,"暮色湖湾");
        scene::addEffect(doc,1,assets,flow?"shake":"opacity");
        auto path=dir.filePath("paint.pkg");
        doc.save(path);
        gui::Window w(layout,theme);
        w.resize(1280,820);
        w.show();
        w.open(path);
        QTRY_VERIFY(!w.busy());
        auto *tree=w.findChild<QTreeWidget *>("layers");
        tree->setCurrentItem(tree->topLevelItem(0));
        QTRY_VERIFY(w.findChild<QAction *>("editEffects")->isEnabled());
        w.findChild<QAction *>("editEffects")->trigger();
        auto open=[&]{return w.findChild<QPushButton *>("paintMask_1");};
        QTRY_VERIFY(open() && open()->isEnabled());
        for (bool apply : {false,true}) {
            bool done=false;
            QTimer poll;
            connect(&poll,&QTimer::timeout,&w,[&]{
                auto *d=w.findChild<QDialog *>("maskDialog");
                if (!d || !d->isVisible()) return;
                poll.stop();
                QTimer::singleShot(6000,d,&QDialog::reject);
                auto *board=d->findChild<QWidget *>("maskBoard");
                auto *ok=d->findChild<QPushButton *>("createConfirm");
                auto *undo=d->findChild<QPushButton *>("maskUndo");
                auto *redo=d->findChild<QPushButton *>("maskRedo");
                QVERIFY(board && ok && undo && redo && !ok->isEnabled());
                if (flow) d->findChild<QSpinBox *>("maskAngle")->setValue(35);
                d->findChild<QSpinBox *>("maskRadius")->setValue(65);
                d->findChild<QSpinBox *>("maskFeather")->setValue(62);
                const auto c=board->rect().center();
                const auto start=c+QPoint(-194,83);
                QTest::mousePress(board,Qt::LeftButton,{},start);
                for (int i=0;i<=34;++i) {
                    const auto pos=c+QPoint(-194+i*11,83+qRound(16*std::sin(i*.21)));
                    QMouseEvent event(QEvent::MouseMove,pos,board->mapToGlobal(pos),Qt::NoButton,Qt::LeftButton,{});
                    QApplication::sendEvent(board,&event);
                }
                QTest::mouseRelease(board,Qt::LeftButton,{},c+QPoint(188,92));
                QVERIFY(undo->isEnabled() && ok->isEnabled());
                undo->click();
                QVERIFY(redo->isEnabled() && !ok->isEnabled());
                redo->click();
                QVERIFY(ok->isEnabled());
                auto *mode=d->findChild<QComboBox *>("maskView");
                mode->setCurrentIndex(1);
                mode->setCurrentIndex(0);
                d->findChild<QPushButton *>("maskErase")->click();
                d->findChild<QSpinBox *>("maskRadius")->setValue(21);
                QTest::mouseClick(board,Qt::LeftButton,{},c+QPoint(0,83));
                undo->click();
                d->findChild<QPushButton *>("maskBrush")->click();
                d->findChild<QSpinBox *>("maskRadius")->setValue(65);
                if (apply) capture(*d,"mask-"+layout);
                done=true;
                if (apply) ok->click(); else d->reject();
            });
            poll.start(100);
            open()->click();
            QTRY_VERIFY_WITH_TIMEOUT(done && !w.busy(),12000);
            QCOMPARE(w.isWindowModified(),apply);
        }
        auto saved=dir.filePath("edited.pkg");
        w.savePackage(saved);
        QTRY_VERIFY(!w.busy());
        scene::Document edited(saved);
        const auto name=edited.get(1,"/effects/0/passes/0/textures/1").toString();
        QVERIFY(name.startsWith("masks/wpe_"));
        Renderer verify(edited);
        const auto pixels=verify.textures.image("materials/"+name+".tex");
        QCOMPARE(pixels.size(),QSize(1280,720));
        QVERIFY(pixels.pixelColor(640,499).red()>180);
        QCOMPARE(pixels.pixelColor(2,2).red(),flow?127:0);
        w.findChild<QAction *>("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.isWindowModified());
    }

    void refreshEffectProxies()
    {
        QJsonObject fx{{"name","Gain"},{"passes",QJsonArray{}}};
        QJsonObject a{{"id",1},{"origin","32 32 0"},{"effects",QJsonArray{fx}}};
        QJsonObject b{{"id",2},{"origin","64 32 0"}};
        QJsonObject base{{"objects",QJsonArray{a,b}}};
        auto layout=Layout::from(base);
        QImage image(16,16,QImage::Format_RGBA8888);
        image.fill(Qt::red);
        layout.cacheImage(1,image);
        fx.insert("visible",false);
        a.insert("effects",QJsonArray{fx});
        const QJsonObject edited{{"objects",QJsonArray{a,b}}};
        b.insert("scale","2 2 1");
        const QJsonObject transformed{{"objects",QJsonArray{a,b}}};
        QVERIFY(!layout.refreshEffects(base,transformed));
        QCOMPARE(layout.at(1).object,base.value("objects").toArray().first().toObject());
        QVERIFY(layout.refreshEffects(base,edited));
        QCOMPARE(layout.at(1).object,a);
        QCOMPARE(layout.at(1).proxy.cacheKey(),image.cacheKey());
        QVERIFY(!layout.refreshEffects(base,edited)); // stale source
        auto copy=edited;
        copy.insert("general",QJsonObject{{"clearenabled",true}});
        QVERIFY(!layout.refreshEffects(edited,copy));
        a.remove("effects");
        copy.insert("objects",QJsonArray{a,layout.at(2).object});
        copy.remove("general");
        QVERIFY(!layout.refreshEffects(edited,copy)); // last effect toggles carrier status
        QVERIFY(layout.refreshEffects(edited,base));
    }

    void pickList_data() { nativePreview_data(); }
    void pickList()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        scene::Document doc("Layers",640,360,"#223345");
        auto solid=[&](int id,QString name,QString color) {
            return QJsonObject{{"name",name},{"id",id},{"origin","320 180 0"},{"size","224 140"},
                {"color",color},{"solid",true},{"image","models/util/solidlayer.json"}};
        };
        doc.appendLayer(solid(1,"天空 & 云层","0.2 0.4 0.7"),{});
        auto moving=solid(2,"星光","0.9 0.7 0.3");
        moving.insert("origin",QJsonObject{{"script","export function update(v) {return v;}"},{"value","320 180 0"}});
        doc.appendLayer(moving,{});
        doc.appendLayer({{"name","标题组"},{"id",3},{"origin","320 180 0"}},{});
        auto top=solid(4,"前景","0.4 0.75 0.75");
        top.insert("parent",3);
        top.insert("origin","0 0 0");
        doc.appendLayer(top,{});
        auto locked=solid(5,"不可选","0 1 0");
        locked.insert("locktransforms",true);
        doc.appendLayer(locked,{});
        auto hidden=solid(6,"不显示","1 1 1");
        hidden.insert("visible",false);
        doc.appendLayer(hidden,{});
        const auto source=dir.filePath("scene.pkg");
        doc.save(source);
        gui::Window w(layout,theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1120,720);
        w.show();
        w.open(source);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto *c=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        QVERIFY(c && !w.image().isNull());
        const auto where=c->mapFromScene(300,170);
        QTest::mouseClick(c->viewport(),Qt::LeftButton,Qt::NoModifier,where);
        QTRY_VERIFY(c->selection() && c->selection()->id==4);
        QCoreApplication::processEvents();
        QCOMPARE(c->sceneLayout().hits({300,170}).candidates.size(),4);
        QTest::mouseClick(c->viewport(),Qt::LeftButton,Qt::ShiftModifier,c->mapFromScene(300,170));
        auto *menu=w.findChild<QMenu *>("pickList");
        QVERIFY(menu && menu->isVisible());
        QVERIFY2(menu->actions().size()==4,qPrintable(menu->actions().constFirst()->text()));
        QCOMPARE(menu->actions().at(0)->data().toInt(),4);
        QVERIFY(menu->actions().at(0)->isChecked());
        QCOMPARE(menu->actions().at(1)->data().toInt(),3);
        QVERIFY(menu->actions().at(1)->text().contains("仅边界"));
        QVERIFY(menu->actions().at(2)->text().contains("脚本初值"));
        auto *other=menu->actions().last();
        QCOMPARE(other->data().toInt(),1);
        menu->setActiveAction(other);
        capture(*menu,"picking-"+layout+"-"+theme);
        QTest::keyClick(menu,Qt::Key_Return);
        QTRY_VERIFY(c->selection() && c->selection()->id==1);
        QCOMPARE(c->group.size(),1);
        QVERIFY(!w.isWindowModified());
    }

    void liveAdjustments_data() { nativePreview_data(); }
    void liveAdjustments()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto player=qEnvironmentVariable("WPE_TEST_PLAYER");
        const auto library=qEnvironmentVariable("WPE_TEST_ASSETS");
        if (player.isEmpty() || library.isEmpty() || qEnvironmentVariableIntValue("WPE_TEST_UNATTENDED")!=1)
            QSKIP("Needs the selected player, assets and isolated regression option");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto oldFormat=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(oldFormat);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("assetRoot",library);
        scene::Document doc("Test",640,360,"#000000");
        doc.appendLayer({{"name","Flag"},{"id",1},{"origin","320 180 0"},{"size","64 56"},
            {"color","1 0 0"},{"alpha",QJsonObject{{"value",1},{"user","opacity"}}},
            {"solid",true},{"image","models/util/solidlayer.json"}},{});
        const auto bars=scene::addComponent(doc,library,"audio-bars").value("id").toInteger();
        doc.setLayerProperties(bars,{{"visible",false}});
        const auto source=dir.filePath("scene.pkg");
        doc.save(source);
        pkg::writeNewFile(dir.filePath("project.json"),R"({"type":"scene","file":"scene.json","general":{"properties":{
          "opacity":{"type":"slider","text":"可见度","min":0,"max":1,"step":0.01,"precision":2,"value":1,"order":101}
        }}})");
        gui::Window w(layout,theme);
        w.resize(1100,720);
        QVERIFY(gui::showIsolatedHost(w));
        w.open(source);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),10000);
        auto action=[&](const char *key){return w.findChild<QAction *>(key);};
        auto *list=w.findChild<QTreeWidget *>("layers");
        auto *view=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        QVERIFY(list && view);
        list->setCurrentItem(list->topLevelItem(0));
        auto red=[&](double x=.5){
            const auto &im=w.image();
            return im.isNull() ? -1 : qRed(im.pixel(int(im.width()*x),im.height()/2));
        };
        auto ready=[&]{return w.nativeActive() && view->property("nativeAligned").toBool() && !w.busy();};
        w.startNative(player);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && red()==255,20000);
        w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
        QVERIFY(view->editing() && !view->direct());
        auto tag=view->target().token;
        QTest::mouseClick(view,Qt::LeftButton,Qt::ShiftModifier,view->rect().center());
        auto *hits=w.findChild<QMenu *>("pickList");
        QVERIFY(hits && hits->isVisible());
        QCOMPARE(hits->actions().first()->data().toInt(),1);
        hits->setActiveAction(hits->actions().first());
        QTest::keyClick(hits,Qt::Key_Return);
        QTRY_VERIFY(ready());
        QCOMPARE(view->target().token,tag);
        QVERIFY(!w.isWindowModified());
        bool sent=false;
        QTimer::singleShot(80,&w,[&] {
            auto *d=w.findChild<QDialog *>("propertyDialog");
            QVERIFY(d);
            QTimer::singleShot(3000,d,&QDialog::reject);
            d->findChild<QDoubleSpinBox *>("propertyNumber")->setValue(.25);
            d->findChild<QPushButton *>("applyProperties")->click();
            sent=true;
        });
        action("projectProperties")->trigger();
        QVERIFY(sent);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && qAbs(red()-64)<=1,5000);
        QCOMPARE(view->target().token,tag);
        action("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(ready() && red()==255,5000);
        QCOMPARE(view->target().token,tag);
        QVERIFY(!w.isWindowModified());
        // A canceled burst should neither reload nor leave a document command.
        QTest::keyClick(view,Qt::Key_Right);
        QVERIFY(view->adjusting);
        action("undo")->trigger();
        QTest::qWait(260);
        QVERIFY(!w.isWindowModified() && !view->adjusting);
        QCOMPARE(view->target().token,tag);
        for (int i=0;i<7;++i) QTest::keyClick(view,Qt::Key_Right,Qt::ShiftModifier);
        for (int i=0;i<2;++i) QTest::keyClick(view,Qt::Key_Right);
        QVERIFY(view->adjusting);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && view->target().token!=tag && red()==0 && red(.6125)==255,20000);
        QVERIFY(view->editing() && action("undo")->isEnabled());
        auto *x=w.findChild<QDoubleSpinBox *>("layerX");
        QCOMPARE(x->value(),392.);
        tag=view->target().token;
        action("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(ready() && view->target().token!=tag && red()==255,20000);
        QVERIFY(!w.isWindowModified());
        list->setCurrentItem(list->topLevelItem(1));
        action("editEffects")->trigger();
        auto field=[&](const QString &key){return w.findChild<QLineEdit *>("field_"+key);};
        QTRY_VERIFY(field("Bar Count") && field("Bar Count")->isEnabled());
        const auto initial=field("Bar Count")->text();
        const auto bounds=field("Lower/Upper Bar Bounds")->text();
        tag=view->target().token;
        auto set=[&](const QString &name,const QString &value) {
            field(name)->setText(value);
            QTest::keyClick(field(name),Qt::Key_Return);
        };
        set("Bar Count","18");
        set("Bar Count","24");
        set("Lower/Upper Bar Bounds","0.45 0.9");
        QVERIFY(view->adjusting);
        QTRY_VERIFY_WITH_TIMEOUT(ready() && view->target().token!=tag && red()==255,20000);
        QTRY_VERIFY(field("Bar Count") && field("Bar Count")->text()=="24");
        QCOMPARE(field("Lower/Upper Bar Bounds")->text(),QString("0.45 0.9"));
        tag=view->target().token;
        action("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(ready() && view->target().token!=tag && red()==255,20000);
        QTRY_VERIFY(field("Bar Count") && field("Bar Count")->text()==initial);
        QCOMPARE(field("Lower/Upper Bar Bounds")->text(),bounds);
        QVERIFY(!w.isWindowModified());
        list->setCurrentItem(list->topLevelItem(0));
        QTest::keyClick(view,Qt::Key_Right);
        QVERIFY(view->adjusting);
        const auto output=dir.filePath("adjusted.pkg");
        w.savePackage(output);
        QVERIFY(!QFile::exists(output));
        w.stopNative();
        QVERIFY(w.isWindowModified());
        QVERIFY(!w.close());
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(),12000);
        QCOMPARE(x->value(),321.);
        w.savePackage(output);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && QFile::exists(output),10000);
        scene::Document reopened(output);
        QCOMPARE(Layout::from(reopened).at(1).pose.origin.x(),321.);
        QCOMPARE(Layout::from(doc).at(1).pose.origin.x(),320.);
    }

    void componentEdit_data() { nativePreview_data(); }

    void componentEdit()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        const auto player=qEnvironmentVariable("WPE_TEST_PLAYER");
        const auto library=qEnvironmentVariable("WPE_TEST_ASSETS");
        const auto path=qEnvironmentVariable("WPE_TEST_NATIVE_INPUT");
        if (player.isEmpty() || library.isEmpty() || path.isEmpty()) QSKIP("Set player, assets and trusted test scene");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto oldFormat=QSettings::defaultFormat();
        const auto restore=qScopeGuard([&]{QSettings::setDefaultFormat(oldFormat);});
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        QSettings().setValue("assetRoot",library);
        gui::Window w(layout,theme);
        w.resize(1280,820);
        w.show();
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *action=w.findChild<QAction *>("addComponent");
        QVERIFY(action && action->isEnabled());
        QTimer::singleShot(100,&w,[&]{
            auto *d=w.findChild<QDialog *>("componentDialog");
            QVERIFY(d);
            QTimer::singleShot(5000,d,&QDialog::reject);
            auto *list=d->findChild<QListWidget *>("componentList");
            QVERIFY(list && list->count()>10);
            QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(),QString("audio-bars"));
            capture(*d,"catalog-"+layout);
            d->accept();
        });
        action->trigger();
        auto field=[&](const QString &name){return w.findChild<QLineEdit *>("field_"+name);};
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy() && field("Bar Count") && field("Bar Count")->isEnabled(),15000);
        auto *surface=static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        auto ready=[&]{return w.nativeActive() && surface->property("nativeAligned").toBool() && hasContent(w.image());};
        w.startNative(player);
        QTRY_VERIFY_WITH_TIMEOUT(ready(),20000);
        w.findChild<QComboBox *>("nativeModeSwitch")->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(surface->editing() && field("Bar Count")->isEnabled(),5000);
        auto update=[&](const QString &key,const QString &value) {
            const auto token=surface->target().token;
            auto *input=field(key);
            QVERIFY(input && input->isEnabled());
            input->setText(value);
            QTest::keyClick(input,Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(ready() && surface->target().token!=token && surface->editing(),20000);
            QTRY_VERIFY(field(key) && field(key)->isEnabled());
            QCOMPARE(field(key)->text(),value);
        };
        update("Bar Count","24");
        update("Lower/Upper Bar Bounds","0.45 0.9");
        QTest::qWait(450);
        capture(w,"components-"+layout);
        const auto token=surface->target().token;
        w.findChild<QAction *>("undo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(ready() && surface->target().token!=token && surface->editing(),20000);
        QTRY_VERIFY(field("Lower/Upper Bar Bounds") && field("Lower/Upper Bar Bounds")->text()=="0 1");
        w.stopNative();
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive(),15000);
    }

    void nativeInput_data() { nativePreview_data(); }

    void nativeInput()
    {
#ifndef Q_OS_WIN
        QSKIP("Windows only");
#else
        const auto fixture = qEnvironmentVariable("WPE_TEST_DRAG_FIXTURE");
        if (qEnvironmentVariable("WPE_TEST_POINTER") != "1" || fixture.isEmpty())
            QSKIP("Opt in with a dedicated two-marker native input fixture and WPE_TEST_POINTER=1");
        QFETCH(QString, layout);
        QFETCH(QString, theme);
        gui::Window w(layout,theme);
        w.resize(1120,740);
        w.show();
        w.open(fixture);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),15000);
        auto *view = static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        auto cleanup = qScopeGuard([&] { if (w.nativeActive()) w.stopNative(); });
        w.startNative(qEnvironmentVariable("WPE_TEST_PLAYER"));
        QTRY_VERIFY_WITH_TIMEOUT(view->property("nativeAligned").toBool() && hasContent(w.image()),15000);
        QTest::qWait(250);
        w.raise();
        w.activateWindow();
        QTest::qWait(150);
        TestPointer mouse(*view);
        QVERIFY(mouse.activate());
        QTRY_VERIFY_WITH_TIMEOUT(view->direct(),2500);
        QTest::qWait(320);
        qInfo() << "before" << view->state();
        QVERIFY(view->state().value("wheel").toBool());
        const auto token = view->target().token;
        const auto lamp = [&] { return QPoint(w.image().width()*25/96,w.image().height()/2); };
        QCOMPARE(w.image().pixelColor(lamp()).name(),QString("#ff0000"));
        QVERIFY(mouse.move(mouse.origin()+lamp()));
        QVERIFY(mouse.click());
        QTest::qWait(200);
        qInfo() << "first click" << w.image().pixelColor(lamp()) << view->state();
        QCOMPARE(w.image().pixelColor(lamp()).name(),QString("#00ff00"));
        QCOMPARE(view->state().value("clicks").toInt(),1);
        const auto initial=view->viewport().content;
        QVERIFY(mouse.wheel(120));
        QTRY_VERIFY_WITH_TIMEOUT(view->direct() && view->viewport().content.y()>initial.y(),3000);
        QCOMPARE(view->zoom(),1.);
        QVERIFY(mouse.wheel(-120));
        QTRY_VERIFY_WITH_TIMEOUT(view->direct() && view->viewport().content==initial,3000);
        const QPoint dragPan(30,-20);
        QVERIFY(mouse.pan(dragPan));
        QCOMPARE(view->viewport().content,initial.translated(dragPan));
        QCOMPARE(view->state().value("drags").toInt(),0);
        QVERIFY(!w.isWindowModified());
        qInfo() << "right pan" << dragPan << view->state();
        view->resetZoom();
        QTRY_VERIFY_WITH_TIMEOUT(view->direct(),3000);
        view->zoomTo(1.2,initial.topLeft()+lamp());
        QTest::qWait(350);
        qInfo() << "wheel" << view->state();
        QTRY_VERIFY_WITH_TIMEOUT(view->direct(),3000);
        QCOMPARE(view->zoom(),1.2);
        const auto from = markerCenter(w.image());
        QVERIFY(from.x()>0);
        const auto center = mouse.origin()+from;
        QVERIFY(mouse.move(center,100));
        QVERIFY(mouse.click() && mouse.click());
        QTest::qWait(550);
        QVERIFY(mouse.button(true));
        const QPoint step(-8,4);
        for (int i=1;i<=12;++i) {
            QVERIFY(mouse.move(center+step*i,30));
            if (i==6) QVERIFY(mouse.wheel(120));
        }
        QTest::qWait(220);
        const auto held = markerCenter(w.image());
        QVERIFY(mouse.button(false));
        QVERIFY(mouse.move(center+QPoint(0,-90)));
        QTest::qWait(300);
        const auto released = markerCenter(w.image());
        qInfo() << "drag" << from << held << released << view->state();
        QVERIFY((held-from-step*12).manhattanLength()<=2);
        QCOMPARE(held,released);
        QCOMPARE(view->state().value("drags").toInt(),1);
        QCOMPARE(view->zoom(),1.2);
        view->resetZoom();
        QTRY_VERIFY_WITH_TIMEOUT(view->direct() && view->viewport().content==initial,3000);
        QCOMPARE(view->target().token,token);
        QVERIFY(!w.isWindowModified());
        QVERIFY(mouse.restore());

        // An unrelated top-level over the middle must close direct input.
        // This is our own opaque test widget, never another application's HWND.
        const auto host = reinterpret_cast<HWND>(w.winId());
        SetForegroundWindow(host);
        QTRY_VERIFY_WITH_TIMEOUT(view->direct() && GetForegroundWindow()==host,2000);
        QWidget blocker(&w, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        blocker.setAttribute(Qt::WA_ShowWithoutActivating);
        blocker.setGeometry(QRect(view->mapToGlobal(view->rect().center())-QPoint(45,45),QSize(90,90)));
        blocker.show();
        blocker.raise();
        QTRY_VERIFY_WITH_TIMEOUT(!view->direct(),2000);
        blocker.hide();
        QTRY_VERIFY_WITH_TIMEOUT(view->direct(),3000);
        const auto player = reinterpret_cast<HWND>(view->target().handle);
        const auto visible = view->viewport().visible().translated(mouse.origin()-view->viewport().content.topLeft());
        QVERIFY(view->target().valid());
        // Force just our preview below its shield. Before the next Qt timer,
        // all nine points must already belong to this process's guard.
        QVERIFY(SetWindowPos(player,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
        for (int x : {visible.left()+8,visible.center().x(),visible.right()-8})
            for (int y : {visible.top()+8,visible.center().y(),visible.bottom()-8}) {
                const auto guard = GetAncestor(WindowFromPoint({x,y}),GA_ROOT);
                DWORD pid=0;
                QVERIFY(guard && guard!=host && GetWindowThreadProcessId(guard,&pid));
                QCOMPARE(pid,GetCurrentProcessId());
            }
        QTRY_VERIFY_WITH_TIMEOUT(!view->direct(),1000);
        QTRY_VERIFY_WITH_TIMEOUT(view->direct(),3000);
        w.stopNative();
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive(),15000);
#endif
    }

    void layerMenu_data() { nativePreview_data(); }
    void layerMenu()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        gui::Window w(layout,theme);
        w.resize(1280,820);
        w.show();
        w.open(fixture(dir,true));
        QTRY_VERIFY(!w.busy());
        auto *c=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto trigger=[&](const char *name) {
            auto *action=w.findChild<QAction *>(name);
            QVERIFY2(action && action->isEnabled(),name);
            action->trigger();
            QTRY_VERIFY(!w.busy());
        };
        const auto original=w.image();
        QTest::mouseClick(c->viewport(),Qt::LeftButton,{},c->mapFromScene(805,324));
        trigger("layer_duplicate");
        QVERIFY(c->selection());
        const auto copy=c->selection()->id;
        QVERIFY(copy>9);
        QTest::mouseClick(c->viewport(),Qt::LeftButton,Qt::ControlModifier,c->mapFromScene(805,324));
        // Re-select the overlapping original via the tree.
        tree->setCurrentItem(tree->topLevelItem(1)->child(0));
        for (QTreeWidgetItemIterator it(tree);*it;++it) {
            if ((*it)->data(0,Qt::UserRole).toLongLong()!=copy) continue;
            tree->scrollToItem(*it);
            QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::ControlModifier,tree->visualItemRect(*it).center());
            break;
        }
        QCOMPARE(c->group.size(),2);
        trigger("layer_group");
        QVERIFY(c->selection());
        const auto group=c->selection()->id;
        QVERIFY(group>copy && !c->selection()->rect.isEmpty());
        QCOMPARE(c->sceneLayout().at(3).object.value("parent").toInteger(),group);
        trigger("layer_front");
        QCOMPARE(c->sceneLayout().layers.last().id,copy);
        trigger("layer_lock");
        QVERIFY(c->sceneLayout().at(3).locked);
        QVERIFY(!w.findChild<QAction *>("layer_delete")->isEnabled());
        capture(w,"layers-"+layout);
        trigger("layer_lock");
        QVERIFY(!c->sceneLayout().at(copy).locked);
        trigger("layer_delete");
        QVERIFY(!c->sceneLayout().index.contains(3));
        for (int i=0;i<6;++i) trigger("undo");
        QCOMPARE(w.image(),original);
        QVERIFY(!w.isWindowModified());
    }

    void gestures_data() { nativePreview_data(); }
    void gestures()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        gui::Window w(layout,theme);
        w.resize(1280,820);
        w.show();
        w.open(fixture(dir,true));
        QTRY_VERIFY(!w.busy());
        const auto original=w.image();
        auto *canvas=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
        auto *view=canvas->viewport();
        auto *tree=w.findChild<QTreeWidget *>("layers");
        auto *undo=w.findChild<QAction *>("undo");
        QTest::mouseClick(view,Qt::LeftButton,{},canvas->mapFromScene(805,324));
        QTest::qWait(80);
        QTest::mouseClick(view,Qt::LeftButton,Qt::ControlModifier,canvas->mapFromScene(743,554));
        QCOMPARE(canvas->group,QList<qint64>({3,6}));
        QCOMPARE(tree->selectedItems().size(),2);
        const auto sun=canvas->sceneLayout().at(3).anchor(), boat=canvas->sceneLayout().at(6).anchor();
        QTest::keyClick(canvas,Qt::Key_Left);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(canvas->sceneLayout().at(3).anchor(),sun+QPointF(-1,0));
        QCOMPARE(canvas->sceneLayout().at(6).anchor(),boat+QPointF(-1,0));
        capture(w,"multi-"+layout);
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(),original);
        QVERIFY(!w.isWindowModified());
        const auto from=canvas->mapFromScene(805,324);
        QTest::mousePress(view,Qt::LeftButton,{},from);
        QTest::mouseRelease(view,Qt::LeftButton,{},from+QPoint(13,14));
        QTRY_VERIFY(!w.busy());
        const auto offset=canvas->sceneLayout().at(3).anchor()-sun;
        QVERIFY(offset.x()>0 && offset.y()>0);
        QVERIFY((canvas->sceneLayout().at(6).anchor()-boat-offset).manhattanLength()<.001);
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QVERIFY(!w.isWindowModified());
        QTest::mouseClick(view,Qt::LeftButton,Qt::ControlModifier,canvas->mapFromScene(743,554));
        QCOMPARE(canvas->group,QList<qint64>{3});
        auto wheel=[&](Qt::KeyboardModifiers mods) {
            QWheelEvent event(from,view->mapToGlobal(from),{},QPoint(0,120),Qt::NoButton,mods,Qt::NoScrollPhase,false);
            QApplication::sendEvent(view,&event);
        };
        const auto scale=canvas->transform().m11();
        auto ref=canvas->mapFromScene(805,324);
        wheel({});
        QCOMPARE(canvas->mapFromScene(805,324)-ref,QPoint(0,48));
        wheel(Qt::AltModifier);
        QCOMPARE(canvas->mapFromScene(805,324)-ref,QPoint(48,48));
        const auto before=canvas->mapToScene(from);
        wheel(Qt::ControlModifier);
        QCOMPARE(canvas->transform().m11(),scale*1.2);
        QVERIFY((canvas->mapToScene(from)-before).manhattanLength()<4);
        ref=canvas->mapFromScene(805,324);
        const QPoint shift(21,-17);
        // Start over the selected object, hold through several movements and
        // return to a position already visited. Only the viewport may change.
        QTest::mousePress(view,Qt::RightButton,{},ref);
        for (QPoint offset : {shift,shift*2,shift}) {
            const auto point=ref+offset;
            QMouseEvent move(QEvent::MouseMove,point,view->mapToGlobal(point),Qt::NoButton,Qt::RightButton,{});
            QApplication::sendEvent(view,&move);
            QCOMPARE(canvas->mapFromScene(805,324)-ref,offset);
            QVERIFY(!undo->isEnabled());
        }
        QTest::mouseRelease(view,Qt::RightButton,{},ref+shift);
        QCOMPARE(canvas->mapFromScene(805,324)-ref,shift);
        QCOMPARE(canvas->sceneLayout().at(3).anchor(),sun);
        QCOMPARE(canvas->sceneLayout().at(6).anchor(),boat);
        QCOMPARE(canvas->group,QList<qint64>{3});
        QVERIFY(!undo->isEnabled());
        QVERIFY(!w.isWindowModified());

        QTreeWidgetItem *second=nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0,Qt::UserRole).toLongLong()==6) { second=*it; break; }
        QVERIFY(second);
        tree->scrollToItem(second);
        const QPoint row=tree->visualItemRect(second).center();
        QCOMPARE(tree->itemAt(row),second);
        QTest::mouseClick(tree->viewport(),Qt::LeftButton,Qt::ControlModifier,row);
        QCOMPARE(canvas->group,QList<qint64>({3,6}));
        QCOMPARE(tree->selectedItems().size(),2);
        QTest::keyClick(canvas,Qt::Key_Up);
        QTRY_VERIFY(!w.busy());
        QCOMPARE(canvas->sceneLayout().at(3).anchor(),sun+QPointF(0,-1));
        QCOMPARE(canvas->sceneLayout().at(6).anchor(),boat+QPointF(0,-1));
        undo->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(),original);
        QVERIFY(!undo->isEnabled());
    }

    void guideTargets()
    {
        Layout layout;
        layout.size={900,600};
        auto add = [&](int id, QRectF rect, bool visible, int parent=-1) {
            Layer layer;
            layer.id=id;
            layer.rect=rect;
            layer.visible=visible;
            layer.object.insert("parent",parent);
            layer.world.scale(1,-1);
            layout.index.insert(id,layout.layers.size());
            layout.hierarchy.append(layout.layers.size());
            layout.layers.append(layer);
        };
        add(1,{5,5,50,30},true);
        add(2,{115,145,50,30},true);
        add(3,{110,144,50,30},false);
        add(4,{111,141,50,30},true,1);
        Guides guides;
        guides.prepare(layout,1);
        QCOMPARE(guides.peers.size(),1);
        const QPointF raw(108,141);
        const auto hint=guides.move(raw,1);
        QCOMPARE(hint.delta,raw);
        QVERIFY(hint.x && hint.y);
        guides.options.snap=true;
        QCOMPARE(guides.move(raw,1).delta,QPointF(110,140));
        QCOMPARE(guides.move(raw,6).delta,raw);
        guides.options.thirds=true;
        QCOMPARE(guides.move({269,179},1).delta,QPointF(270,180));
        guides.options.grid=true;
        QCOMPARE(guides.move({33,45},1).delta,QPointF(34,44));
        QVERIFY(guides.move({},1).delta.isNull());
    }

    void designGuides_data() { nativePreview_data(); }

    void designGuides()
    {
        QFETCH(QString,layout);
        QFETCH(QString,theme);
        QTemporaryDir dir;
        gui::Window w(layout,theme);
        w.resize(1280,820);
        w.show();
        w.open(fixture(dir,true));
        QTRY_VERIFY(!w.busy());
        const auto original = w.image();
        auto *canvas = w.findChild<QGraphicsView *>("canvas");
        auto *view = canvas->viewport();
        const auto before = view->grab().toImage();
        for (auto name : {"guideGrid","guideThirds","guideSnap"}) {
            auto *action = w.findChild<QAction *>(name);
            QVERIFY(action && !action->isChecked());
            action->trigger();
        }
        QVERIFY(w.findChild<QAction *>("guideSmart")->isChecked());
        QVERIFY(before != view->grab().toImage());
        QCOMPARE(w.image(),original);
        QVERIFY(!w.isWindowModified());
        const auto from = canvas->mapFromScene(805,324);
        const auto to = canvas->mapFromScene(642,361);
        QTest::mousePress(view,Qt::LeftButton,{},from);
        QMouseEvent motion(QEvent::MouseMove,to,view->mapToGlobal(to),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(view,&motion);
        capture(w,"guides-"+layout);
        QVERIFY(hasContent(view->grab().toImage()));
        QTest::mouseRelease(view,Qt::LeftButton,{},to);
        QTRY_VERIFY(!w.busy());
        QVERIFY(w.isWindowModified());
        QCOMPARE(w.findChild<QDoubleSpinBox *>("layerX")->value(),640.);
        QCOMPARE(w.findChild<QDoubleSpinBox *>("layerY")->value(),360.);
        w.findChild<QAction *>("undo")->trigger();
        QTRY_VERIFY(!w.busy());
        QCOMPARE(w.image(),original);
        QVERIFY(!w.isWindowModified());
    }

    void nativeGeometry()
    {
        gui::Viewport v;
        v.scene = {3840,2160};
        v.fit({640,360});
        const QPoint anchor(360,180);
        const auto center = v.map(anchor);
        v.wheel(120,Qt::NoModifier,anchor,1.5);
        QCOMPARE(v.content.topLeft(),QPoint(0,72));
        v.wheel(-120,Qt::AltModifier,anchor,1.5);
        QCOMPARE(v.content.topLeft(),QPoint(-72,72));
        v.fit({640,360});
        v.wheel(120,Qt::ControlModifier,anchor,1.5);
        QCOMPARE(v.zoom,1.2);
        QCOMPARE(v.map(anchor),center);
        for (double factor : {1.2, 1., 1./1.2, 1., 4., .25}) {
            v.setZoom(factor,anchor);
            QVERIFY((v.map(anchor)-center).manhattanLength() < 5);
            QVERIFY(QRect({},v.area).contains(v.visible()));
        }
        v.fit({1600,900});
        v.setZoom(4.,v.content.center());
        QCOMPARE(v.content.width(),3072);
    }

    void nativePreview()
    {
        QFETCH(QString, layout);
        QFETCH(QString, theme);
        const QFileInfo player(qEnvironmentVariable("WPE_TEST_PLAYER"));
        const auto name = player.fileName().toLower();
        if (!player.isAbsolute() || !player.isFile() || player.isSymLink() ||
            (name != "wallpaper64.exe" && name != "wallpaper32.exe"))
            QSKIP("Set WPE_TEST_PLAYER to the absolute path of an already running Wallpaper Engine player");
        const auto path = qEnvironmentVariable("WPE_TEST_NATIVE_INPUT");
        if (path.isEmpty()) QSKIP("Set WPE_TEST_NATIVE_INPUT to a trusted, player-tested scene.pkg");
        const QFileInfo source(path);
        QVERIFY(source.isFile());
        const auto bytes = source.size();
        const auto modified = source.lastModified();
        gui::Window w(layout, theme);
        w.resize(1280, 820);
        w.show();
        w.open(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 120000);
        const auto original = w.image();
        QVERIFY(!original.isNull());
        auto *canvas = w.findChild<QGraphicsView *>("canvas");
        auto *surface = static_cast<gui::LiveSurface *>(w.findChild<QWidget *>("nativeSurface"));
        auto *toggle = w.findChild<QPushButton *>("nativeToggle");
        auto *play = w.findChild<QAction *>("nativeToggleAction");
        auto *focus = w.findChild<QAction *>("nativeFocus");
        auto *save = w.findChild<QAction *>("savePackage");
        auto *status = w.findChild<QLabel *>("status");
        QVERIFY(surface && !surface->isVisible() && canvas->isVisible());
        QVERIFY(toggle && toggle->isEnabled() && play && play->isEnabled());
        QVERIFY(focus && !focus->isEnabled() && save->isEnabled() && !w.isWindowModified());
        w.findChild<QPushButton *>("actual")->click();
        const auto zoom = canvas->transform();
        const auto initialStatus = status->text();
        const auto cleanup = qScopeGuard([&] { if (w.nativeActive()) w.stopNative(); });
        w.startNative(player.absoluteFilePath());
        QVERIFY(w.nativeActive() && w.image().isNull());
        QVERIFY(!save->isEnabled() && !focus->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() || hasContent(w.image()), 60000);
        QVERIFY2(w.nativeActive(), qPrintable(status->text()));
        const auto ready = [&] { return surface->property("nativeAligned").toBool(); };
        w.raise();
        w.activateWindow();
        QTest::qWait(250);
        QTRY_VERIFY_WITH_TIMEOUT(ready(), 5000);
#ifdef Q_OS_WIN
        if (qEnvironmentVariable("WPE_TEST_POINTER") == "1") {
            TestPointer pointer(*surface);
            QVERIFY(pointer.activate());
            qInfo() << "input" << surface->state();
            QTRY_VERIFY_WITH_TIMEOUT(surface->direct(), 2000);
        }
#endif
        qInfo() << "stable" << surface->state() << w.image().size() << surface->size();
        QVERIFY(surface->isVisible() && !canvas->isVisible());
        QVERIFY(toggle->isEnabled() && play->isEnabled() && focus->isEnabled());
        QVERIFY(!save->isEnabled() && !w.isWindowModified());

        // QWidget::grab paints synchronously. Do not process queued frame deliveries
        // between the image snapshot, the 1:1 client crop and the PNG comparison.
        const auto frame = w.image();
        const auto drawn = surface->grab().toImage();
        const auto area = surface->size() * surface->devicePixelRatioF();
        QCOMPARE(drawn.size(), area);
        QVERIFY(frame.width() <= area.width() && frame.height() <= area.height());
        QCOMPARE(surface->viewport().content.size(), frame.size());
        const auto crop = drawn.copy(surface->viewport().content);
        comparePixels(frame, crop);
        const auto png = Preview{frame, {}}.png();
        comparePixels(frame, QImage::fromData(png, "PNG"));
        QCOMPARE(w.image().cacheKey(), frame.cacheKey());
        capture(w, "native-" + layout);

        // Shrinking only the painted image would shift the player's
        // cursor coordinates. Wait for new client geometry and a new frame.
        const auto before = w.size();
        w.resize(880, 590);
        QTRY_VERIFY_WITH_TIMEOUT(w.image().width() < frame.width()
                                 && ready(), 15000);
        qInfo() << "resized" << surface->state() << w.image().size() << surface->size();
        const auto smaller = w.image();
        const auto reduced = surface->grab().toImage();
        comparePixels(smaller, reduced.copy(surface->viewport().content));
        w.resize(before);
        QTRY_VERIFY_WITH_TIMEOUT(w.image().size() == frame.size()
                                 && ready(), 15000);

        if (qEnvironmentVariable("WPE_TEST_EDIT") == "1") {
            auto *modes = w.findChild<QComboBox *>("nativeModeSwitch");
            QVERIFY(modes && modes->isEnabled());
            modes->setCurrentIndex(1);
            QVERIFY(surface->editing() && !surface->direct() && !focus->isEnabled());
            const auto atCenter=surface->rect().center();
            auto wheel=[&](Qt::KeyboardModifiers mods) {
                QWheelEvent e(atCenter,surface->mapToGlobal(atCenter),{},QPoint(0,120),Qt::NoButton,mods,Qt::NoScrollPhase,false);
                QApplication::sendEvent(surface,&e);
            };
            const auto fit=surface->viewport().content;
            wheel(Qt::AltModifier);
            wheel({});
            QCOMPARE(surface->viewport().content.topLeft()-fit.topLeft(),QPoint(48,48)*surface->devicePixelRatioF());
            wheel(Qt::ControlModifier);
            QCOMPARE(surface->zoom(),1.2);
            surface->resetZoom();
            surface->zoomTo(.8);
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 5000);
            auto at = surface->rect().center();
            QTest::mousePress(surface,Qt::LeftButton,Qt::NoModifier,at);
            QTest::mouseRelease(surface,Qt::LeftButton,Qt::NoModifier,at+QPoint(37,-19));
            auto *undo = w.findChild<QAction *>("undo");
            auto *redo = w.findChild<QAction *>("redo");
            QTRY_VERIFY_WITH_TIMEOUT(w.isWindowModified() && ready() && undo->isEnabled(),12000);
            QVERIFY(surface->editing() && !surface->direct());
            QCOMPARE(surface->zoom(),.8);
            QTest::qWait(200);
            capture(w,"edit-"+layout);
            if (qEnvironmentVariable("WPE_TEST_HANDLES")=="1") {
                auto *c=static_cast<gui::Canvas *>(canvas);
                QVERIFY(c->selection());
                const auto scale=c->selection()->pose.sx, angle=c->selection()->pose.rotation;
                auto gesture=[&](int index, bool cancel) {
                    const auto h=surface->handles();
                    QCOMPARE(h.size(),6);
                    auto ratio=surface->devicePixelRatioF();
                    const auto center=(h[0]+h[2])/2/ratio;
                    const auto from=(h[index]/ratio).toPoint();
                    const auto to=index==5 ? from+QPoint(42,7) : (center+(from-center)*.76).toPoint();
                    const auto token=surface->target().token;
                    QTest::mousePress(surface,Qt::LeftButton,{},from);
                    QMouseEvent move(QEvent::MouseMove,to,surface->mapToGlobal(to),Qt::NoButton,Qt::LeftButton,{});
                    QApplication::sendEvent(surface,&move);
                    if (cancel) QTest::keyClick(surface,Qt::Key_Escape);
                    QTest::mouseRelease(surface,Qt::LeftButton,{},to);
                    if (cancel) { QVERIFY(ready()); QCOMPARE(surface->target().token,token); }
                    else QTRY_VERIFY_WITH_TIMEOUT(ready() && surface->target().token!=token,15000);
                };
                gesture(2,true);
                gesture(2,false);
                QVERIFY(c->selection() && std::abs(c->selection()->pose.sx/scale-.76)<.02);
                gesture(5,false);
                QVERIFY(c->selection() && std::abs(c->selection()->pose.rotation-angle)>2);
                QTest::qWait(320);
                capture(w,"handles-"+layout);
                for (int i=0;i<2;++i) {
                    auto token=surface->target().token;
                    undo->trigger();
                    QTRY_VERIFY_WITH_TIMEOUT(ready() && surface->target().token!=token,15000);
                }
                QCOMPARE(c->selection()->pose.sx,scale);
                QCOMPARE(c->selection()->pose.rotation,angle);
            }
            const auto beforePan=surface->viewport().content;
            const auto tokenBeforePan=surface->target().token;
            const QPoint by(20,-12);
            QTest::mousePress(surface,Qt::RightButton,{},at);
            QMouseEvent move(QEvent::MouseMove,at+by,surface->mapToGlobal(at+by),Qt::NoButton,Qt::RightButton,{});
            QApplication::sendEvent(surface,&move);
            QTest::mouseRelease(surface,Qt::RightButton,{},at+by);
            QTRY_VERIFY_WITH_TIMEOUT(ready(),5000);
            QCOMPARE(surface->viewport().content,beforePan.translated(by*surface->devicePixelRatioF()));
            QCOMPARE(surface->target().token,tokenBeforePan);
            QCOMPARE(surface->zoom(),.8);
            const auto liveImage = w.image();
            w.findChild<QAction *>("guideThirds")->trigger();
            w.findChild<QAction *>("guideGrid")->trigger();
            QCOMPARE(w.image(),liveImage);
            QVERIFY(surface->guides.options.grid && surface->guides.options.thirds);
            capture(w,"live-guides-"+layout);
            QTest::keyClick(surface,Qt::Key_Right);
            QTRY_VERIFY_WITH_TIMEOUT(ready() && undo->isEnabled(),12000);
            undo->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.isWindowModified() && ready() && redo->isEnabled(),12000);
            undo->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(!w.isWindowModified() && ready() && redo->isEnabled(),12000);
            redo->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.isWindowModified() && ready() && undo->isEnabled(),12000);
            undo->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(!w.isWindowModified() && ready() && redo->isEnabled(),12000);
            QCOMPARE(surface->zoom(),.8);
            modes->setCurrentIndex(0);
            QVERIFY(!surface->editing());
        }
        if (layout == "studio") w.stopNative();
        else toggle->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.nativeActive() && !w.busy(), 30000);
        QVERIFY(!surface->isVisible() && canvas->isVisible());
        QVERIFY(save->isEnabled() && toggle->isEnabled() && play->isEnabled() && !focus->isEnabled());
        QVERIFY(!w.isWindowModified() && !w.findChild<QAction *>("undo")->isEnabled());
        if (qEnvironmentVariable("WPE_TEST_EDIT") != "1") QCOMPARE(status->text(), initialStatus);
        QCOMPARE(w.image(), original);
        QCOMPARE(canvas->transform(), zoom);
        w.findChild<QPushButton *>("plus")->click();
        QVERIFY(canvas->transform().m11() > zoom.m11());
        QCOMPARE(QFileInfo(path).size(), bytes);
        QCOMPARE(QFileInfo(path).lastModified(), modified);
    }

    void localSamples_data() { nativePreview_data(); }

    void localSamples()
    {
        const auto root = qEnvironmentVariable("WPE_TEST_SAMPLES");
        if (root.isEmpty()) return;
        QDirIterator it(root, {"scene.pkg"}, QDir::Files, QDirIterator::Subdirectories);
        QFETCH(QString, layout);
        QFETCH(QString, theme);
        gui::Window w(layout, theme);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        int scenes = 0, tex = 0;
        while (it.hasNext()) {
            const auto file = it.next();
            w.open(file);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 120000);
            QVERIFY(!w.image().isNull());
            QVERIFY(w.findChild<QPushButton *>("all")->isChecked());
            QVERIFY(w.findChild<QLabel *>("status")->text().startsWith("静态默认值"));
            tex += w.findChild<QTreeWidget *>("textures")->topLevelItemCount();
            auto *tree = w.findChild<QTreeWidget *>("layers");
            QTreeWidgetItem *image = nullptr;
            for (QTreeWidgetItemIterator item(tree); *item; ++item) {
                if ((*item)->toolTip(0).contains("    image")) {
                    image=*item;
                    if (!image->text(1).contains("锁")) break;
                }
            }
            QVERIFY(image);
            const auto imageID=image->data(0,Qt::UserRole).toLongLong();
            auto *cv=static_cast<gui::Canvas *>(w.findChild<QGraphicsView *>("canvas"));
            int unlocked=0;
            while (cv->sceneLayout().at(imageID).locked) {
                auto id=imageID;
                while (!cv->sceneLayout().at(id).object.value("locktransforms").toBool())
                    id=cv->sceneLayout().at(id).object.value("parent").toInteger();
                for (QTreeWidgetItemIterator it(tree);*it;++it)
                    if ((*it)->data(0,Qt::UserRole).toLongLong()==id) {tree->setCurrentItem(*it);break;}
                w.findChild<QAction *>("layer_lock")->trigger();
                QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),120000);
                QVERIFY(++unlocked<=cv->sceneLayout().layers.size());
            }
            for (QTreeWidgetItemIterator it(tree);*it;++it)
                if ((*it)->data(0,Qt::UserRole).toLongLong()==imageID) {tree->setCurrentItem(*it);break;}
            auto *x = w.findChild<QDoubleSpinBox *>("layerX");
            const auto oldX = x->value();
            x->setValue(oldX + 1);
            QTest::keyClick(x, Qt::Key_Return);
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 120000);
            QVERIFY(w.isWindowModified());
            QCOMPARE(x->value(), oldX + 1);
            w.findChild<QAction *>("undo")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(!w.busy(), 120000);
            QCOMPARE(x->value(), oldX);
            while (unlocked-->0) {
                w.findChild<QAction *>("undo")->trigger();
                QTRY_VERIFY_WITH_TIMEOUT(!w.busy(),120000);
            }
            QVERIFY(!w.isWindowModified());
            ++scenes;
        }
        QCOMPARE(scenes, 31);
        QCOMPARE(tex, 686);
    }
};
QTEST_MAIN(ViewerTest)
#include "tst_viewer.moc"
