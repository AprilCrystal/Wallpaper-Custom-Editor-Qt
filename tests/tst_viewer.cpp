// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "gui/window.h"
#include <QAction>
#include <QStyleHints>
#include <QComboBox>
#include <QFontInfo>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTabBar>
#include <QTreeWidget>
#include <QtTest>
#include <cmath>

using namespace wpe;
namespace {
QByteArray json(const QJsonObject &obj)
{
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

// Original geometric fixture. Every layer travels through PKG -> model ->
// material -> embedded PNG in TEX -> RGBA; no workshop data in captures.
QString fixture(const QTemporaryDir &dir)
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
        const auto png = Preview{image, {}}.png();
        QByteArray tex("TEXV0005\0TEXI0001\0", 18);
        QDataStream s(&tex, QIODevice::Append);
        s.setByteOrder(QDataStream::LittleEndian);
        s << 0 << 0 << 1280 << 720 << 1280 << 720 << 0;
        s.writeRawData("TEXB0003\0", 9);
        s << 1 << 13 << 1 << 1280 << 720 << 0 << 0 << int(png.size());
        const auto model = "models/" + key + ".json", mat = "materials/" + key + ".json";
        files.append({model, json({{"material", QString::fromLatin1(mat)}})});
        files.append({mat, json({{"passes", QJsonArray{QJsonObject{{"textures", QJsonArray{QString::fromLatin1(key)}}}}}})});
        files.append({"materials/" + key + ".tex", tex + png});
        QJsonObject obj{{"name", name}, {"id", objects.size() + 1}, {"image", QString::fromLatin1(model)},
                        {"size", "1280 720"}, {"origin", "640 360 0"}};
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
        QVERIFY(w.image().isNull());
        QVERIFY(!w.findChild<QPushButton *>("export")->isEnabled());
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

    void localSamples()
    {
        const auto root = qEnvironmentVariable("WPE_TEST_SAMPLES");
        if (root.isEmpty()) return;
        QDirIterator it(root, {"scene.pkg"}, QDir::Files, QDirIterator::Subdirectories);
        gui::Window w;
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
            ++scenes;
        }
        QCOMPARE(scenes, 31);
        QCOMPARE(tex, 686);
    }
};
QTEST_MAIN(ViewerTest)
#include "tst_viewer.moc"
