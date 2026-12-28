#pragma once
#include "PlaybackAudioControls.h"
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
namespace EchoMusic::Test
{
inline QQuickItem *dspItem(QQuickItem *root, const QString &name)
{
    if (root->isVisible() && root->objectName() == name)
        return root;
    for (auto *child : root->childItems())
        if (auto *found = dspItem(child, name))
            return found;
    return nullptr;
}
inline void verifySliderRelease(QQuickWindow *window, PlaybackAudioControls &audio,
                                const QString &id, const QString &capture)
{
    const auto findCard = [&] {
        return dspItem(window->contentItem(), "dspProviderControl-" + id);
    };
    QPointer<QQuickItem> card = findCard();
    QVERIFY(card);
    QPointer<QQuickItem> slider;
    for (auto *item : card->findChildren<QQuickItem *>())
        if (item->inherits("QQuickSlider"))
            slider = item;
    QVERIFY(slider && slider->isEnabled());
    auto *handle = slider->property("handle").value<QQuickItem *>();
    QVERIFY(handle);
    const auto start = handle->mapToScene(handle->boundingRect().center()).toPoint();
    const bool toLeft = slider->property("position").toDouble() > .5;
    const auto end =
        slider->mapToScene({toLeft ? 0. : slider->width(), slider->height() / 2}).toPoint();
    const auto expected = slider->property(toLeft ? "from" : "to").toDouble();
    const auto previous = audio.providerControls();
    QTest::mousePress(window, Qt::LeftButton, {}, start);
    QTest::mouseMove(window, end);
    QVERIFY(slider && slider->property("pressed").toBool());
    QCOMPARE(slider->property("value").toDouble(), expected);
    QVERIFY(!audio.effectPending());
    QCOMPARE(audio.providerControls(), previous);

    // Compare the rendered heading (including the value) while the real
    // engine reply is still queued. The slider track itself has hover feedback.
    const auto dpr = window->devicePixelRatio();
    const auto pixels = [dpr](QPointF start, QPointF end) {
        return QRectF(start * dpr, end * dpr).toAlignedRect();
    };
    const auto top = card->mapToScene(QPointF());
    const auto bounds = pixels(top, slider->mapToScene({slider->width(), 0}));
    QVERIFY(!bounds.isEmpty());
    auto *editor = dspItem(window->contentItem(), QStringLiteral("dspPresetControlsPanel"));
    QVERIFY(editor);
    const auto header = pixels(editor->mapToScene(QPointF()),
                               QPointF(editor->mapToScene({editor->width(), 0}).x(), top.y()));
    QVERIFY(!header.isEmpty());
    const auto preview = window->grabWindow();
    QVERIFY(!preview.isNull());
    // QTest::mouseRelease processes queued events, including fast engine replies.
    // Sample the input lock before returning to the event loop.
    QImage pending;
    QObject observer;
    QObject::connect(&audio, &PlaybackAudioControls::changed, &observer, [&] {
        if (audio.effectPending() && pending.isNull() && slider && !slider->isEnabled())
            pending = window->grabWindow();
    });
    QTest::mouseRelease(window, Qt::LeftButton, {}, end);
    QVERIFY(!pending.isNull());
    if (audio.effectPending()) {
        const auto waiting = window->grabWindow();
        QCOMPARE(waiting.copy(bounds), preview.copy(bounds));
        QCOMPARE(waiting.copy(header), preview.copy(header));
    }
    if (!capture.isEmpty()) {
        QVERIFY(preview.save(capture + "/drag.png"));
        QVERIFY(pending.save(capture + "/pending.png"));
    }
    QVERIFY(card && card == findCard() && slider);
    QCOMPARE(card->opacity(), 1.);
    QCOMPARE(slider->isEnabled(), !audio.effectPending());
    QCOMPARE(slider->property("value").toDouble(), expected);
    QCOMPARE(pending.copy(bounds), preview.copy(bounds));
    QCOMPARE(pending.copy(header), preview.copy(header));
    QTRY_VERIFY_WITH_TIMEOUT(!audio.effectPending(), 10000);
    QVERIFY2(audio.errorMessage().isEmpty(), qPrintable(audio.errorMessage()));
    QVERIFY(card && card == findCard() && slider && slider->isEnabled());
    QCOMPARE(slider->property("value").toDouble(), expected);
    const auto applied = window->grabWindow();
    QCOMPARE(applied.copy(bounds), preview.copy(bounds));
    QCOMPARE(applied.copy(header), preview.copy(header));
}
} // namespace EchoMusic::Test
