#include "NativeWindow.h"
#include "RenderedInk.h"
#include "ThemeStore.h"
#include "UiTypography.h"
#include <QDir>
#include <QFontDatabase>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include "SettingsStore.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace EchoMusic;
namespace
{
QQuickItem *find(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *item = find(child, name))
            return item;
    return nullptr;
}

// Thin numerals can have only a few fully opaque pixels. Measure their
// half-coverage bounds against the actual background inside the border.
std::optional<qreal> inkCenter(const QImage &image, qreal ratio, QQuickItem *item,
                               const QColor &foreground, const QMarginsF &inset = {})
{
    const auto scene = item->mapRectToScene(item->boundingRect().marginsRemoved(inset));
    const auto region = QRectF(scene.topLeft() * ratio, scene.size() * ratio)
                            .toAlignedRect()
                            .intersected(image.rect());
    if (region.isEmpty())
        return std::nullopt;
    const auto background = image.pixelColor(region.topLeft());
    if (background == foreground)
        return std::nullopt;
    const auto distance = [](QColor a, QColor b) {
        const int r = a.red() - b.red(), g = a.green() - b.green(), blue = a.blue() - b.blue();
        return r * r + g * g + blue * blue;
    };
    int top = image.height(), bottom = -1;
    for (int y = region.top(); y <= region.bottom(); ++y)
        for (int x = region.left(); x <= region.right(); ++x) {
            const auto pixel = image.pixelColor(x, y);
            if (distance(pixel, foreground) <= distance(pixel, background)) {
                top = qMin(top, y);
                bottom = y;
                break;
            }
        }
    return bottom < top ? std::nullopt : std::optional<qreal>((top + bottom + 1) / (2 * ratio));
}
} // namespace
class TabCountAlignmentTest : public QObject
{
    Q_OBJECT
private slots:
    void selectionStretchesAndRetargets()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMotionEnabled(true);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Theme
            Window {
                visible: true; width: 600; height: 76; color: Theme.main
                EchoDetailTabs {
                    objectName: "tabs"
                    x: 20; y: 10; width: parent.width - 40
                    labels: ["歌曲", "歌手", "用户", "专辑", "有声", "视频"]
                    counts: [359, 4, 0, 1, "", 7]
                    currentIndex: 1
                    onPicked: index => currentIndex = index
                }
            }
        )",
                          QUrl("qrc:/detail-tabs-motion.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *tabs = find(window->contentItem(), "tabs");
        QVERIFY(tabs);
        auto *line = find(tabs, "detailTabIndicator");
        auto *first = find(tabs, "detailTab-0");
        auto *second = find(tabs, "detailTab-1");
        auto *last = find(tabs, "detailTab-5");
        QVERIFY(line && first && second && last);
        const auto aligned = [&](QQuickItem *tab) {
            return line->width() == 16 && line->height() == 3 &&
                   line->x() + line->width() / 2 ==
                       tab->x() + tab->property("titleCenter").toReal();
        };
        QTRY_VERIFY(aligned(second));
        QCOMPARE(second->x() - first->x() - first->width(), 6.);
        const auto initialWidth = tabs->property("contentWidth");
        const auto artifacts = qEnvironmentVariable("ECHO_TAB_ALIGNMENT_ARTIFACTS");
        auto frame = [&](const QString &name) {
            const auto image = window->grabWindow();
            if (!artifacts.isEmpty() && QDir().mkpath(artifacts))
                image.save(artifacts + "/" + name + ".png");
            const qreal ratio = qreal(image.width()) / window->width();
            const auto y = line->mapToScene({0, 0}).y() * ratio;
            return Test::renderedInkBounds(
                image, QRect(0, qFloor(y), image.width(), qCeil(line->height() * ratio)),
                line->property("lineColor").value<QColor>());
        };
        // The search page moves its count to the picked category. Capture both
        // the hit rectangles and the text, including the unselected siblings.
        const auto geometry = [&] {
            QList<QRectF> bounds;
            for (int i = 0; i < 6; ++i) {
                auto *button = find(tabs, QString("detailTab-%1").arg(i));
                auto *label = find(tabs, QString("detailTabLabel-%1").arg(i));
                auto *text = label->property("textBox").value<QQuickItem *>();
                bounds << button->mapRectToScene(button->boundingRect())
                       << text->mapRectToScene(text->boundingRect());
            }
            return bounds;
        };
        const auto initial = geometry();
        for (int i = 1; i < 6; ++i) {
            QCOMPARE(initial[2 * i].width(), initial.first().width());
            QCOMPARE(initial[2 * i].left() - initial[2 * i - 2].right(), 6.);
        }
        const auto before = frame("before");
        QVERIFY(before);
        const auto point = last->mapToScene(last->boundingRect().center()).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, point);
        const auto original = tabs->property("counts");
        QVERIFY(tabs->setProperty("counts", QVariantList{}));
        QTest::qWait(30);
        QVERIFY(frame("pending"));
        QCOMPARE(geometry(), initial);
        QVERIFY(aligned(second));
        QTest::mouseRelease(window, Qt::LeftButton, {}, point);
        QVERIFY(tabs->setProperty("counts", original));
        QCOMPARE(tabs->property("currentIndex").toInt(), 5);
        QVERIFY(QTest::qWaitFor([&] { return line->width() > 24; }, 500));
        const auto moving = frame("in-flight");
        QVERIFY(moving && moving->left() > before->left() && moving->width() > before->width());
        QCOMPARE(tabs->property("contentWidth"), initialWidth);
        QCOMPARE(geometry(), initial);
        for (int i = 0; i < 6; ++i) {
            auto *badge = find(tabs, QString("detailTabBadge-%1").arg(i));
            QVERIFY(badge);
            QCOMPARE(badge->isVisible(), i != 4);
            QCOMPARE(badge->opacity(), 1.);
        }
        const auto interrupted = line->mapRectToScene(line->boundingRect());
        tabs->setProperty("currentIndex", 0);
        QCOMPARE(line->mapRectToScene(line->boundingRect()), interrupted);
        QTRY_VERIFY(aligned(first));
        const auto after = frame("reversed");
        QVERIFY(after && after->left() < before->left());
        tabs->setProperty("currentIndex", 5);
        theme.setMotionEnabled(false);
        QVERIFY(aligned(last));
        theme.setMode(ThemeStore::Dark);
        theme.setAccent(QColor("#d77b4f"));
        tabs->setProperty("currentIndex", 0);
        QVERIFY(tabs->setProperty("counts", QVariantList{359, "", "", 1, "", ""}));
        QTest::qWait(30);
        QVERIFY(frame("favorites"));
        QCOMPARE(geometry(), initial);
        QVERIFY(aligned(first));
        tabs->setProperty("currentIndex", 1);
        QVERIFY(aligned(second));
        const QVariantList counts{1, 123456, 1234, 99999, 0, 12345678};
        QVERIFY(tabs->setProperty("counts", counts));
        QTest::qWait(30);
        QVERIFY(frame("long-counts"));
        QCOMPARE(geometry(), initial);
        QCOMPARE(tabs->property("contentWidth"), initialWidth);
        QVERIFY(aligned(second));
        for (int i = 0; i < 6; ++i) {
            auto *badge = find(tabs, QString("detailTabBadge-%1").arg(i));
            QVERIFY(badge->isVisible());
            QCOMPARE(badge->property("displayText").toString(), counts[i].toString());
            if (counts[i].toString().size() <= 4)
                QCOMPARE(badge->scale(), 1.);
            else {
                QVERIFY(badge->scale() < 1.);
                QCOMPARE(badge->width() * badge->scale(), badge->parentItem()->width());
            }
            const auto rect = badge->mapRectToScene(badge->boundingRect());
            QVERIFY(rect.left() >= initial[2 * i].left() - .001);
            QVERIFY(rect.right() <= initial[2 * i].right() + .001);
        }
        theme.setMotionEnabled(true);
        tabs->setProperty("currentIndex", 0);
        window->hide();
        QTRY_VERIFY(aligned(first));
        window->resize(190, 76);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        first->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_End);
        QTRY_VERIFY(aligned(last));
        QTRY_VERIFY(last->mapToItem(tabs, {last->width(), 0}).x() <= tabs->width());
        const auto scrolled = geometry();
        QVERIFY(tabs->setProperty("counts", QVariantList{"", "", "", "", "", 7}));
        QTest::qWait(30);
        QCOMPARE(geometry(), scrolled);
        QVERIFY(aligned(last));
        QCOMPARE(warnings.size(), 0);
    }

    void historyTabsKeepEqualSpacingWithOrWithoutCounts()
    {
        QTemporaryDir directory;
        SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMode(ThemeStore::Dark);
        theme.setAccent(QColor("#d77b4f"));
        theme.setMotionEnabled(false);
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Theme
            Window {
                visible: true; width: 420; height: 68; color: Theme.main
                EchoDetailTabs {
                    objectName: "tabs"
                    x: 16; y: 6
                    labels: ["最近播放", "听歌排行", "本机统计", "专辑"]
                    counts: [924, 120]
                    currentIndex: 2
                }
            }
        )",
                          QUrl("qrc:/history-tab-counts.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *tabs = find(window->contentItem(), "tabs");
        QVERIFY(tabs);
        auto *stats = find(tabs, "detailTab-2");
        auto *album = find(tabs, "detailTab-3");
        QVERIFY(stats && album);
        const auto artifacts = qEnvironmentVariable("ECHO_TAB_ALIGNMENT_ARTIFACTS");
        const auto statsX = stats->x();
        auto *rank = find(tabs, "detailTab-1");
        QVERIFY(rank);
        QCOMPARE(album->x() - statsX, statsX - rank->x());
        for (const auto &counts : {QVariantList{924, 120}, QVariantList{99999, 12345}}) {
            QVERIFY(tabs->setProperty("counts", counts));
            QTest::qWait(30);
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            if (!artifacts.isEmpty()) {
                QVERIFY(QDir().mkpath(artifacts));
                QVERIFY(
                    image.save(artifacts + (counts.first().toInt() == 924 ? "/history-regular.png"
                                                                          : "/history-large.png")));
            }
            QCOMPARE(stats->x(), statsX);
            for (int i = 0; i < 2; ++i) {
                auto *badge = find(tabs, QString("detailTabBadge-%1").arg(i));
                auto *next = find(tabs, QString("detailTab-%1").arg(i + 1));
                QVERIFY(badge && next && badge->isVisible());
                QCOMPARE(badge->property("displayText").toString(), counts[i].toString());
                QCOMPARE(badge->scale() < 1., counts[i].toString().size() > 4);
                QVERIFY(badge->mapToItem(next, {badge->width(), 0}).x() <= -6 + .001);
            }
        }
    }

    void inlineCountsSitJustAboveTitleCenter()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("settings.ini"));
        ThemeStore theme(settings);
        theme.setMotionEnabled(false);
        theme.setAccent(QColor("#ff3457"));
        QQmlEngine engine;
        theme.attachToEngine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EchoMusic.Controls
            import EchoMusic.Theme
            Window {
                id: window
                visible: true; width: 700; height: 72
                property real sampleScale: 1
                property real labelSize: 14
                property int labelWeight: Theme.semiboldWeight
                Rectangle { anchors.fill: parent; color: Theme.main }
                EchoDetailTabs {
                    objectName: "tabs"
                    x: 20; y: 8; scale: window.sampleScale
                    transformOrigin: Item.TopLeft
                    labels: ["单曲", "播客", "有声书", "单集", "歌单", "专辑"]
                    counts: [278, 0, 1, 0, 6, 1]
                    labelPixelSize: window.labelSize
                    labelWeight: window.labelWeight
                    onPicked: index => currentIndex = index
                }
            }
        )",
                          QUrl("qrc:/tab-count-alignment.qml"));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(window);
        QVERIFY(Test::prepareNativeInput(window));
        const auto artifacts = qEnvironmentVariable("ECHO_TAB_ALIGNMENT_ARTIFACTS");
        if (!artifacts.isEmpty())
            QVERIFY(QDir().mkpath(artifacts));
        auto *tabs = find(window->contentItem(), "tabs");
        QVERIFY(tabs);
        const QStringList families = QFontDatabase::hasFamily("Helvetica")
                                         ? QStringList{"system-ui", "Helvetica"}
                                         : QStringList{"system-ui"};
        for (int family = 0; family < families.size(); ++family) {
            theme.setGlobalFont(families[family]);
            for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
                theme.setMode(mode);
                for (const auto scale : {1., 1.25}) {
                    root->setProperty("sampleScale", scale);
                    for (const auto size : {14, 16}) {
                        root->setProperty("labelSize", size);
                        root->setProperty("labelWeight", size == 14 ? 600 : 700);
                        for (const auto active : {0, 2, 5}) {
                            tabs->setProperty("currentIndex", active);
                            QTest::qWait(80);
                            const auto image = window->grabWindow();
                            QVERIFY(!image.isNull());
                            const qreal ratio = qreal(image.width()) / window->width();
                            const auto key = QString("%1-%2-%3-%4-%5")
                                                 .arg(family)
                                                 .arg(int(mode))
                                                 .arg(scale)
                                                 .arg(size)
                                                 .arg(active);
                            if (!artifacts.isEmpty())
                                QVERIFY(image.save(artifacts + "/tabs-" + key + ".png"));
                            for (int index = 0; index < 6; ++index) {
                                auto *label = find(tabs, QString("detailTabLabel-%1").arg(index));
                                auto *badge = find(tabs, QString("detailTabBadge-%1").arg(index));
                                QVERIFY(label && badge && badge->isVisible());
                                QCOMPARE(badge->property("foreground"), label->property("color"));
                                QVERIFY(badge->property("plain").toBool());
                                QCOMPARE(badge->property("horizontalPadding").toReal(), 0.);
                                QCOMPARE(badge->scale(), 1.);
                                auto *box = label->property("textBox").value<QQuickItem *>();
                                QVERIFY(box);
                                const qreal textCenter =
                                    box->mapToScene({0, box->height() / 2}).y();
                                const qreal badgeCenter =
                                    badge->mapToScene({0, badge->height() / 2}).y();
                                const auto titleInk = inkCenter(
                                    image, ratio, box, label->property("color").value<QColor>());
                                const auto countInk =
                                    inkCenter(image, ratio, badge,
                                              badge->property("foreground").value<QColor>());
                                QVERIFY(titleInk && countInk);
                                qInfo()
                                    << key << index << "box centers" << textCenter << badgeCenter
                                    << "painted centers" << *titleInk << *countInk;
                                const auto bounds = badge->mapRectToScene(badge->boundingRect());
                                const auto corner =
                                    box->mapToScene({box->width(), box->height() / 2});
                                QVERIFY(qAbs(bounds.left() - corner.x() - 3 * scale) < .001);
                                QVERIFY(qAbs(corner.y() - badgeCenter - scale) < .001);
                                if (index == active) {
                                    auto *line = find(tabs, "detailTabIndicator");
                                    QVERIFY(line);
                                    QCOMPARE(line->width(), 16.);
                                    QCOMPARE(line->height(), 3.);
                                    const auto center = line->mapToScene({line->width() / 2, 0});
                                    QVERIFY(qAbs(center.x() -
                                                 box->mapToScene({box->width() / 2, 0}).x()) <
                                            .001);
                                }
                                QVERIFY(!label->property("truncated").toBool());
                                QVERIFY(
                                    tabs->mapRectToScene(tabs->boundingRect()).contains(bounds));
                                QVERIFY2(qAbs(*titleInk - textCenter) * ratio <= 1.5 + 1e-4,
                                         qPrintable(QString("%1/%2 painted title %3 center %4")
                                                        .arg(key)
                                                        .arg(index)
                                                        .arg(*titleInk)
                                                        .arg(textCenter)));
                                QVERIFY(qAbs(*countInk - badgeCenter) * ratio <= 1.5 + 1e-4);
                                QVERIFY(qAbs(*titleInk - *countInk - scale) * ratio <= 1 + 1e-4);
                            }
                        }
                    }
                }
            }
        }
    }
};
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    configureUiTypography();
    TabCountAlignmentTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "TabCountAlignmentTest.moc"
