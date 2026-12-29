#include "DesktopPagesTest.h"
#include "DesktopPagesTestFixture.h"
#include "EchoWheelScroll.h"
#include <QBuffer>
#include <QTcpServer>
#include <QTcpSocket>

void DesktopPagesTest::transparentAvatarsRetireFallbackInCommentsAndSidebar()
{
    Session session;
    QVERIFY(session.create());
    auto *sidebar = visual(session.window->contentItem(), "sidebarAccountAvatar");
    QVERIFY(sidebar);
    CommentsController comments(session.api, false, nullptr);
    QQmlComponent component(&session.engine, QUrl("qrc:/qt/qml/EchoMusic/Details/CommentRow.qml"));
    const QVariantMap entry{{"id", "avatar-probe"},
                            {"user_name", "账号已注销"},
                            {"created_at", "2023-08-26 01:02:38"},
                            {"location", "湖南"}};
    QScopedPointer<QObject> comment(
        component.createWithInitialProperties({{"entry", entry},
                                               {"rootId", "avatar-probe"},
                                               {"controller", QVariant::fromValue(&comments)},
                                               {"width", 420.0}}));
    QVERIFY2(comment, qPrintable(component.errorString()));
    auto *commentItem = qobject_cast<QQuickItem *>(comment.data());
    QVERIFY(commentItem);
    commentItem->setParentItem(session.window->contentItem());
    commentItem->setPosition({360, 100});
    commentItem->setZ(100);
    auto *commentAvatar = visual(commentItem, "commentAvatar");
    QVERIFY(commentAvatar);

    // A decoded PNG with a transparent center must not reveal a second user
    // silhouette. The opaque edge also proves a real image was decoded.
    QImage alpha(64, 64, QImage::Format_ARGB32_Premultiplied);
    alpha.fill(Qt::transparent);
    for (int y = 0; y < alpha.height(); ++y)
        for (int x = 0; x < 8; ++x)
            alpha.setPixelColor(x, y, QColor("#35c9c0"));
    QByteArray png;
    QBuffer buffer(&png);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(alpha.save(&buffer, "PNG"));
    const auto alphaPath = session.directory.filePath("transparent-avatar.png");
    QVERIFY(alpha.save(alphaPath));
    QImage opaque(64, 64, QImage::Format_RGB32);
    opaque.fill(QColor("#35c9c0"));
    const auto opaquePath = session.directory.filePath("opaque-avatar.png");
    QVERIFY(opaque.save(opaquePath));
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    int sequence = 0;
    for (auto *avatar : {commentAvatar, sidebar}) {
        QPointer<QQuickItem> glyph;
        const auto hasGlyph = [&] {
            glyph = visual(avatar, "coverPlaceholderGlyph");
            return glyph && glyph->isVisible();
        };
        avatar->setProperty("source", QUrl());
        QTRY_COMPARE(avatar->property("status").toInt(), 0);
        QTRY_VERIFY(hasGlyph());
        const QUrl delayed(
            QString("http://127.0.0.1:%1/avatar-%2.png").arg(server.serverPort()).arg(++sequence));
        avatar->setProperty("source", delayed);
        QTRY_COMPARE(avatar->property("status").toInt(), 2);
        QVERIFY(hasGlyph());
        QTRY_VERIFY(server.hasPendingConnections());
        QScopedPointer<QTcpSocket> socket(server.nextPendingConnection());
        QVERIFY(socket);
        QTRY_VERIFY(socket->bytesAvailable() > 0);
        socket->readAll();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                      QByteArray::number(png.size()) + "\r\nConnection: close\r\n\r\n");
        socket->write(png);
        socket->disconnectFromHost();
        QTRY_COMPARE(avatar->property("status").toInt(), 1);
        QTRY_VERIFY(glyph.isNull());
        QVERIFY(!visual(avatar, "coverPlaceholderGlyph"));

        auto *recipe = avatar->property("transitionPlaceholder").value<QQmlComponent *>();
        QVERIFY(recipe);
        QScopedPointer<QObject> flight(recipe->create(recipe->creationContext()));
        QVERIFY2(flight, qPrintable(recipe->errorString()));
        auto *flightItem = qobject_cast<QQuickItem *>(flight.data());
        QVERIFY(flightItem);
        flightItem->setParentItem(session.window->contentItem());
        flightItem->setPosition({800, 100});
        flightItem->setSize({36, 36});
        auto *flightGlyph = visual(flightItem, "coverPlaceholderGlyph");
        QVERIFY(flightGlyph && flightGlyph->isVisible());

        avatar->setProperty("source",
                            QUrl::fromLocalFile(session.directory.filePath("missing-avatar.png")));
        // A missing file is rejected by the cover source, which then resolves to
        // nothing: the image settles back on Null and keeps showing the fallback
        // rather than retaining an Error status.
        QTRY_COMPARE(avatar->property("status").toInt(), 0);
        QTRY_VERIFY(hasGlyph());
        avatar->setProperty("source", QUrl::fromLocalFile(opaquePath));
        QTRY_COMPARE(avatar->property("status").toInt(), 1);
        QTRY_VERIFY(glyph.isNull());
        avatar->setProperty("resourceActive", false);
        QTRY_COMPARE(avatar->property("status").toInt(), 0);
        QTRY_VERIFY(hasGlyph());
        avatar->setProperty("resourceActive", true);
        QTRY_COMPARE(avatar->property("status").toInt(), 1);
        QTRY_VERIFY(!visual(avatar, "coverPlaceholderGlyph"));
        avatar->setProperty("source", QUrl::fromLocalFile(alphaPath));
        QTRY_COMPARE(avatar->property("displayedSource").toUrl(), QUrl::fromLocalFile(alphaPath));
        QTRY_COMPARE(avatar->property("status").toInt(), 1);
        QTRY_VERIFY(!visual(avatar, "coverPlaceholderGlyph"));
        if (QSGRendererInterface::isApiRhiBased(
                session.window->rendererInterface()->graphicsApi())) {
            QVERIFY(session.settleScene());
            const auto frame = session.window->grabWindow();
            const qreal dpr = frame.devicePixelRatio();
            const auto area = avatar->mapRectToScene({avatar->width() * .3, avatar->height() * .3,
                                                      avatar->width() * .4, avatar->height() * .4});
            const auto pixels = QRectF(area.topLeft() * dpr, area.size() * dpr).toAlignedRect();
            const auto reference = frame.pixelColor(pixels.center());
            int difference = 0;
            for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                for (int x = pixels.left(); x <= pixels.right(); ++x) {
                    const auto c = frame.pixelColor(x, y);
                    difference = qMax(difference, qMax(qAbs(c.red() - reference.red()),
                                                       qMax(qAbs(c.green() - reference.green()),
                                                            qAbs(c.blue() - reference.blue()))));
                }
            qInfo() << avatar->objectName() << "transparent-center pixel variation" << difference;
            QVERIFY2(difference <= 2, "A loaded transparent avatar must not show a fallback glyph");
        }
    }
    const auto captures = qEnvironmentVariable("ECHO_AVATAR_FALLBACK_CAPTURE_DIR");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(session.window->grabWindow().save(captures + "/avatars.png"));
    }
}

void DesktopPagesTest::audibleTransitionPublishesOneToastThroughShell()
{
    Session session;
    const auto path = session.directory.filePath("transition-a.wav");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    constexpr quint32 bytes = 48000 * 10 * 2;
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + bytes);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000)
           << quint16(2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << bytes;
    for (int i = 0; i < 48000 * 10; ++i)
        stream << qint16(std::sin(i * 2. * 3.141592653589793 * 220 / 48000) * 1000);
    file.close();
    const auto second = session.directory.filePath("transition-b.wav");
    QVERIFY(QFile::copy(path, second));
    PlaybackTracks tracks;
    for (const auto &source : {path, second}) {
        PlaybackTrack track;
        track.id = source;
        track.localPath = source;
        track.title = "Native transition";
        track.durationMs = 10000;
        tracks.append(track);
    }
    PlaybackService playback(session.api, session.preferences);
    playback.setVolume(0);
    QVERIFY(session.create(&playback));
    session.theme.setMotionEnabled(false);
    auto *toasts = session.commands.toasts();
    playback.transition()->setMode("gapless");
    QVERIFY(!toasts->visible());
    playback.playTracks(tracks, 0, "Toast regression", "native-toast");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(TrackTransitionControllerTestAccess::prepared(*playback.transition()),
                             15000);
    QVERIFY(!toasts->visible());
    // Only the actual automatic native boundary publishes an audible-mode
    // notice. A manual next command deliberately bypasses the prepared mix.
    QTRY_COMPARE_WITH_TIMEOUT(playback.currentTrack().key(), tracks[1].key(), 15000);
    QTRY_VERIFY(toasts->visible());
    QCOMPARE(toasts->message(), QString("直接衔接"));
    QCOMPARE(toasts->tone(), ToastService::Info);
    QCOMPARE(toasts->repetitions(), 1);
    auto *message = visual(session.window->contentItem(), "toastMessage");
    auto *card = visual(session.window->contentItem(), "toastCard");
    QVERIFY(message && card);
    QTRY_VERIFY(card->isVisible());
    QCOMPARE(message->property("text").toString(), QString("直接衔接"));
    QTRY_VERIFY_WITH_TIMEOUT(!toasts->visible(), 5000);
    session.root.reset();
    session.window = nullptr;
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::nativePlaybackFailurePublishesVisibleToast()
{
    Session session;
    const auto path = session.directory.filePath("invalid-audio.wav");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("This is deliberately invalid audio data.");
    file.close();
    PlaybackTrack track;
    track.id = path;
    track.localPath = path;
    track.title = "播放失败测试 · 长标题 ABC";
    PlaybackService playback(session.api, session.preferences);
    playback.setVolume(0);
    playback.preferences()->setAutoNext(true);
    QVERIFY(session.create(&playback));
    session.theme.setMotionEnabled(false);
    auto *toasts = session.commands.toasts();
    const auto capture = qEnvironmentVariable("ECHO_TOAST_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const auto zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            playback.playTracks({track}, 0, "Failure notification", "native-failure");
            QTRY_VERIFY_WITH_TIMEOUT(toasts->visible(), 15000);
            QCOMPARE(toasts->tone(), ToastService::Danger);
            QCOMPARE(toasts->title(), QString("播放失败 · %1").arg(track.title));
            QVERIFY(!toasts->message().contains("尝试下一首")); // Single song: no scheduled skip.
            QCOMPARE(toasts->repetitions(), 1);
            auto *message = visual(session.window->contentItem(), "toastMessage");
            auto *card = visual(session.window->contentItem(), "toastCard");
            QVERIFY(message && card);
            QTRY_VERIFY(card->isVisible());
            QVERIFY(card->height() >= 48);
            QCOMPARE(message->property("text").toString(), toasts->message());
            if (!capture.isEmpty()) {
                QTest::qWait(150);
                const auto image = session.window->grabWindow();
                QVERIFY(!image.isNull());
                QVERIFY(image.save(capture + QString("/playback-failure-%1-%2.png")
                                                 .arg(mode == ThemeStore::Light ? "light" : "dark")
                                                 .arg(zoomed ? 125 : 100)));
            }
            toasts->dismiss(toasts->noticeId());
        }
    }
    session.root.reset();
    session.window = nullptr;
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::nativeOutputDeviceSelectHasOneDefaultChoice()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.theme.setFloatingFrosted(false);
    session.router.navigate("settings");
    auto *settings = session.root->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QTRY_VERIFY(settings->property("opened").toBool());
    auto *catalog = settings->property("catalog").value<SettingsCatalog *>();
    QVERIFY(catalog);
    catalog->select("audioDevice");
    QQuickItem *select = nullptr;
    QTRY_VERIFY((select = visual(session.window->contentItem(), "audioOutputDevice")));
    // This case uses real native enumeration, not a fabricated API sample.
    QTRY_VERIFY_WITH_TIMEOUT(!playback.audioControls()->devices().isEmpty(), 15000);
    const auto capture = qEnvironmentVariable("ECHO_AUDIO_DEVICE_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        QVERIFY(!select->property("popup").value<QObject *>());
        QVERIFY(session.clickItem(select));
        QPointer<QObject> popup;
        QTRY_VERIFY((popup = select->property("popup").value<QObject *>()));
        QTRY_VERIFY(popup->property("opened").toBool());
        const auto names = select->property("model").value<QJSValue>().toVariant().toStringList();
        QCOMPARE(names.count(QStringLiteral("系统默认")), 1);
        QVERIFY(!names.contains("Autoselect device"));
        QVERIFY(visualText(session.window->contentItem(), QStringLiteral("系统默认")));
        QTest::qWait(150);
        for (const auto &device : playback.audioControls()->devices()) {
            const auto name = device.toMap().value("name").toString();
            QVERIFY(!name.isEmpty() && name != "auto" && name != "default" && name != "null");
        }
        if (!capture.isEmpty())
            QVERIFY(session.window->grabWindow().save(
                capture + (mode == ThemeStore::Dark ? "/output-dark.png" : "/output-light.png")));
        QVERIFY(QMetaObject::invokeMethod(popup.data(), "close"));
        QTRY_VERIFY(popup.isNull());
    }
    QCOMPARE(warnings.size(), 0);
    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    session.root.reset();
    session.window = nullptr;
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::committedTrackClimaxFromLiveNativeApi()
{
    if (!qEnvironmentVariableIsSet("ECHO_CLIMAX_LIVE_TEST"))
        QSKIP("Explicit live read-only CDN test");
    Session session;
    session.preferences.setValue("playback/volume", 0);
    QVERIFY(session.api.setNetworkTimeout(10));
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 750);
    QVERIFY(Test::prepareNativeInput(session.window));
    const auto path = session.directory.filePath("climax-diagnostic-silence.wav");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    const quint32 bytes = 48000 * 4 * 240;
    out.writeRawData("RIFF", 4);
    out << quint32(36 + bytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << quint32(48000) << quint32(192000)
        << quint16(4) << quint16(16);
    out.writeRawData("data", 4);
    out << bytes;
    QVERIFY(file.resize(44 + bytes));
    file.close();
    PlaybackTrack song;
    song.id = "climax-native-diagnostic";
    song.hash = "105A2705BEEE36A8BED029A8E1A6311D";
    song.localPath = path;
    song.title = QStringLiteral("真实高潮元数据 · 诊断静音音轨");
    song.durationMs = 240000;
    playback.playTracks({song}, 0, "Climax verification", "climax-verification");
    QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(playback.climax()->rowCount(), 1, 15000);
    QCOMPARE(
        playback.climax()->data(playback.climax()->index(0), PlaybackClimaxModel::Start).toDouble(),
        81000. / 240000);
    QCOMPARE(
        playback.climax()->data(playback.climax()->index(0), PlaybackClimaxModel::End).toDouble(),
        117100. / 240000);
    auto *page = session.root->findChild<QObject *>("playbackPage");
    QVERIFY(page);
    const auto capture = qEnvironmentVariable("ECHO_CLIMAX_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const bool playingPage : {false, true}) {
            if (playingPage) {
                QVERIFY(QMetaObject::invokeMethod(page, "open"));
                QTRY_VERIFY(page->property("opened").toBool());
            }
            auto *bar = playingPage ? page->property("toastAnchor").value<QQuickItem *>()
                                    : visual(session.window->contentItem(), "playerbar");
            QVERIFY(bar);
            // PlayerBar owns both compact and edge-to-edge progress rows;
            // inspect the active row rather than its hidden sibling.
            QQuickItem *slider = nullptr;
            for (auto *candidate : visualAll(bar, "playbackSeekSlider")) {
                if (candidate->isVisible()) {
                    slider = candidate;
                    break;
                }
            }
            QVERIFY(slider);
            QQuickItem *tick = nullptr;
            QTRY_VERIFY((tick = visual(slider, "progressClimaxStart-0")));
            auto *end = visual(slider, "progressClimaxEnd-0");
            QVERIFY(end && end->isVisible());
            const auto track = slider->property("background").value<QQuickItem *>();
            QVERIFY(track);
            QVERIFY(qAbs(tick->mapToItem(track, {1, 3}).x() / track->width() - 81000. / 240000) <
                    .0001);
            QVERIFY(qAbs(tick->property("color").value<QColor>().alphaF() -
                         (playingPage                 ? .78
                          : theme == ThemeStore::Dark ? .65
                                                      : .8)) < .005);
            if (!capture.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    capture +
                    QString("/%1-%2.png").arg(playingPage ? "page" : "bar").arg(int(theme))));
            if (playingPage) {
                QVERIFY(QMetaObject::invokeMethod(page, "close"));
                QTRY_VERIFY(!page->property("visible").toBool());
            }
        }
    }
    // Stop invalidates the model immediately; no old marker survives navigation/replay.
    playback.stop();
    QCOMPARE(playback.climax()->rowCount(), 0);
    QSignalSpy closed(&playback, &PlaybackService::closed),
        apiClosed(&session.api, &ApiClient::closed);
    playback.shutdown();
    session.api.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
    QTRY_COMPARE_WITH_TIMEOUT(apiClosed.size(), 1, 15000);
}

void DesktopPagesTest::productionEffectPanelAlignmentAndCompactContentTabs()
{
    Session session;
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 850);
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(!session.root->findChild<QObject *>("playbackEffectPopup"));
    const auto provider = qEnvironmentVariable("ECHO_DSP_TEST_PROVIDER");
    if (!provider.isEmpty()) {
        QTRY_VERIFY(playback.engineReady() && !playback.audioControls()->providers()->busy());
        playback.audioControls()->providers()->importFile(QUrl::fromLocalFile(provider));
        QTRY_VERIFY_WITH_TIMEOUT(!playback.audioControls()->effectPending() &&
                                     !playback.audioControls()->providerId().isEmpty(),
                                 15000);
    }
    const auto capture = qEnvironmentVariable("ECHO_EFFECT_ALIGNMENT_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    const auto centerY = [](QQuickItem *item) {
        return item->mapToScene(QPointF(0, item->height() / 2)).y();
    };
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1.0, 1.25}) {
            session.shell.resetZoom();
            if (scale > 1)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            auto popup = session.openPlayerPopup("effect", "playbackEffectPopup");
            QVERIFY(popup);
            for (int tab = 0; tab < 5; ++tab) {
                popup->setProperty("tab", tab);
                QTest::qWait(150);
                const auto image = session.window->grabWindow();
                QVERIFY(!image.isNull());
                auto *navigation =
                    visual(session.window->contentItem(), "effectTab-" + QString::number(tab));
                QVERIFY(navigation);
                QCOMPARE(navigation->height(), 32.);
                QCOMPARE(navigation->property("font").value<QFont>().pixelSize(), 13);
                if (tab != 4) {
                    auto *heading = visual(session.window->contentItem(), "playbackEffectHeading");
                    QVERIFY(heading);
                    QVERIFY(qAbs(glyphCenterY(session.window, image, heading) - centerY(heading)) <
                            1.5 * scale);
                }
                if (tab == 0) {
                    auto *preset = visual(session.window->contentItem(), "songEffect-piano");
                    QVERIFY(preset);
                    auto *label = visual(preset, "effectPresetLabel");
                    QVERIFY(label);
                    QVERIFY(qAbs(glyphCenterY(session.window, image, label) - centerY(preset)) <
                            1.5 * scale);
                }
                if (tab == 2) {
                    auto *picker = visual(session.window->contentItem(), "effectEnginePicker");
                    QCOMPARE(picker != nullptr, !provider.isEmpty());
                    if (!provider.isEmpty()) {
                        QCOMPARE(picker->height(), 32.);
                        auto *title =
                            visual(session.window->contentItem(), "playbackEffectHeading");
                        QVERIFY(qAbs(centerY(title) - centerY(picker)) < .5);
                        auto *name = visual(session.window->contentItem(), "dspProviderNameRow");
                        auto *version = visual(name, "dspProviderVersion");
                        auto *status =
                            visual(session.window->contentItem(), "dspProviderStatusText");
                        QVERIFY(name && version && status);
                        QVERIFY(qAbs(centerY(name) - centerY(status)) < .5);
                        for (auto *row : {name, version, status})
                            QVERIFY(qAbs(glyphCenterY(session.window, image, row) - centerY(name)) <
                                    1.5 * scale);
                        auto *outputTabs =
                            visual(session.window->contentItem(), "dspOutputDeviceTabs");
                        QVERIFY(outputTabs);
                        QCOMPARE(outputTabs->size(), QSizeF(160, 32));
                        QVERIFY(outputTabs->property("compact").toBool());
                        for (int output = 0; output < 2; ++output) {
                            auto *choice = visual(outputTabs, "tab-" + QString::number(output));
                            QVERIFY(choice);
                            auto *text = visualText(choice, output == 0 ? QStringLiteral("扬声器")
                                                                        : QStringLiteral("耳机"));
                            QVERIFY(text);
                            QCOMPARE(text->property("font").value<QFont>().pixelSize(), 12);
                            QVERIFY(qAbs(glyphCenterY(session.window, image, text) -
                                         centerY(choice)) < 1.5 * scale);
                        }
                        auto *engine =
                            visual(session.window->contentItem(), "dspProviderEngineCard");
                        auto *heading =
                            visual(session.window->contentItem(), "dspPresetSectionHeading");
                        QVERIFY(engine && heading);
                        const auto bounds = [](QQuickItem *item) {
                            return item->mapRectToScene(QRectF(QPointF(), item->size()));
                        };
                        const auto presets = playback.audioControls()->providerPresets();
                        QVERIFY(presets.size() >= 6);
                        QList<QRectF> options;
                        int headphoneTags = 0, settingsButtons = 0;
                        // The host's original-sound tile precedes the first six provider presets.
                        for (int index = 0; index <= 6; ++index) {
                            const auto data = index ? presets[index - 1].toMap() : QVariantMap{};
                            const auto id = data.value("id").toString();
                            auto *option = visual(session.window->contentItem(),
                                                  index ? "dspPresetOption-" + id
                                                        : QStringLiteral("dspOriginalOption"));
                            QVERIFY(option);
                            QCOMPARE(option->height(), 46.);
                            options.append(bounds(option));
                            auto *button =
                                visual(option, index ? "dspPresetButton-" + id
                                                     : QStringLiteral("dspOriginalButton"));
                            auto *label = visual(option, "dspPresetLabel");
                            auto *tag = visual(option, "dspPresetDeviceTag");
                            auto *settings =
                                visual(option, index ? "dspPresetSettings-" + id
                                                     : QStringLiteral("dspOriginalSettings"));
                            QVERIFY(button && label && tag && settings);
                            if (index == 0) {
                                QCOMPARE(button->property("text").toString(),
                                         QStringLiteral("原声"));
                                QVERIFY(!settings->isVisible());
                            }
                            QCOMPARE(label->property("font").value<QFont>().pixelSize(), 12);
                            QVERIFY(qAbs(glyphCenterY(session.window, image, label) -
                                         centerY(option)) < 1.5 * scale);
                            const bool headphone =
                                data.value("recommendedDevice").toString() == "headphone";
                            QCOMPARE(tag->isVisible(), headphone);
                            if (headphone) {
                                ++headphoneTags;
                                QCOMPARE(tag->height(), 18.);
                                QCOMPARE(tag->property("font").value<QFont>().pixelSize(), 10);
                                QVERIFY(qAbs(bounds(button).right() - bounds(tag).right() -
                                             9 * scale) < .5);
                                QVERIFY(qAbs(centerY(tag) - centerY(option)) < .5);
                                auto *text = visualText(tag, QStringLiteral("耳机"));
                                QVERIFY(text);
                                QVERIFY(qAbs(glyphCenterY(session.window, image, text) -
                                             centerY(option)) < 1.5 * scale);
                            }
                            if (settings->isVisible()) {
                                ++settingsButtons;
                                QCOMPARE(settings->size(), QSizeF(28, 28));
                                QVERIFY(qAbs(bounds(option).right() - bounds(settings).right() -
                                             4 * scale) < .5);
                                QVERIFY(qAbs(centerY(settings) - centerY(option)) < .5);
                            }
                        }
                        QVERIFY(headphoneTags > 0 && settingsButtons > 0);
                        for (int row = 0; row < 3; ++row) {
                            const auto &left = options[row * 2];
                            const auto &right = options[row * 2 + 1];
                            QVERIFY(qAbs(left.top() - right.top()) < .5);
                            QVERIFY(qAbs(left.left() - bounds(engine).left()) < .5);
                            QVERIFY(qAbs(right.right() - bounds(engine).right()) < .5);
                            QVERIFY(qAbs(right.left() - left.right() - 7 * scale) < .5);
                            if (row > 0)
                                QVERIFY(qAbs(left.top() - options[(row - 1) * 2].bottom() -
                                             7 * scale) < .5);
                        }
                        QVERIFY(qAbs(options[0].top() - bounds(heading).bottom() - 8 * scale) < .5);
                    }
                }
                if (tab == 3) {
                    auto *source = visual(session.window->contentItem(), "myEffectSource-0");
                    auto *label = visual(source, "myEffectSourceLabel-0");
                    QVERIFY(source && label);
                    auto *box = label->property("textBox").value<QQuickItem *>();
                    QVERIFY(box);
                    QVERIFY(qAbs(glyphCenterY(session.window, image, box) - centerY(source)) <
                            1.5 * scale);
                }
                if (tab == 4) {
                    auto *categories =
                        visual(session.window->contentItem(), "effectPlazaCategoryTabs");
                    auto *sorts = visual(session.window->contentItem(), "effectPlazaSortTabs");
                    QVERIFY(categories && sorts);
                    const QStringList ids{"artist", "headphone", "market"};
                    for (int category = 0; category < ids.size(); ++category) {
                        auto *choice = visual(categories, "tab-" + QString::number(category));
                        QVERIFY(choice);
                        QVERIFY(QMetaObject::invokeMethod(choice, "clicked"));
                        QTRY_COMPARE(playback.effectCatalog()->category(), ids[category]);
                        QTRY_COMPARE(categories->height(), 32.);
                        QCOMPARE(categories->property("currentIndex").toInt(), category);
                        auto *text = visualText(choice, choice->property("text").toString());
                        QVERIFY(text);
                        QCOMPARE(text->property("font").value<QFont>().pixelSize(), 12);
                        if (category == 2) {
                            QTRY_VERIFY(sorts->isVisible());
                            QTRY_COMPARE(sorts->height(), 32.);
                            QTRY_COMPARE(sorts->width(), 220.);
                            auto *latest = visual(sorts, "tab-2");
                            QVERIFY(latest && QMetaObject::invokeMethod(latest, "clicked"));
                            QTRY_COMPARE(sorts->property("currentIndex").toInt(), 2);
                            auto *label = visualText(latest, QStringLiteral("最新"));
                            QVERIFY(label);
                            QCOMPARE(label->property("font").value<QFont>().pixelSize(), 12);
                        } else {
                            QVERIFY(!sorts->isVisible());
                        }
                        QTest::qWait(100);
                        const auto categoryImage = session.window->grabWindow();
                        QVERIFY(qAbs(glyphCenterY(session.window, categoryImage, text) -
                                     centerY(choice)) < 1.5 * scale);
                        if (!capture.isEmpty())
                            QVERIFY(categoryImage.save(
                                capture + QString("/plaza-%1-%2-%3.png")
                                              .arg(ids[category])
                                              .arg(theme == ThemeStore::Light ? "light" : "dark")
                                              .arg(scale)));
                    }
                    playback.effectCatalog()->selectCategory("artist");
                }
                if (!capture.isEmpty())
                    QVERIFY(
                        image.save(capture + QString("/effect-%1-%2-%3.png")
                                                 .arg(tab)
                                                 .arg(theme == ThemeStore::Light ? "light" : "dark")
                                                 .arg(scale)));
            }
            QVERIFY(QMetaObject::invokeMethod(popup.data(), "close"));
            QTRY_VERIFY(popup.isNull());
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionResolvedQualityMarksPickerAndToolbar()
{
    Session session;
    // 蝰蛇音质默认关闭：本测试校验含蝰蛇档位的完整音质列表，显式开启。
    session.preferences.setValue("playback/viperQualityEnabled", true);
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    playback.setQuality("viper_tape");
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(!session.root->findChild<QObject *>("playbackOptionsPopup"));
    auto *actions = session.commands.playerbarActions();
    int qualityRow = -1;
    for (int i = 0; i < actions->rowCount(); ++i)
        if (actions->index(i, 0).data(ShellActionModel::IdRole).toString() == "quality")
            qualityRow = i;
    QVERIFY(qualityRow >= 0);
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        PlaybackServiceTestAccess::quality(playback, "hi_res");
        auto popup = session.openPlayerPopup("quality", "playbackOptionsPopup");
        QVERIFY(popup);
        auto *hiRes = visual(session.window->contentItem(), "playbackOption-hi_res");
        auto *tape = visual(session.window->contentItem(), "playbackOption-viper_tape");
        QVERIFY(hiRes && tape);
        QTRY_VERIFY(hiRes->property("selected").toBool());
        QVERIFY(!tape->property("selected").toBool());
        QCOMPARE(actions->index(qualityRow, 0).data(ShellActionModel::BadgeRole).toString(),
                 QString("HR"));
        PlaybackServiceTestAccess::quality(playback, "flac");
        auto *flac = visual(session.window->contentItem(), "playbackOption-flac");
        QVERIFY(flac);
        QTRY_VERIFY(flac->property("selected").toBool());
        QVERIFY(!hiRes->property("selected").toBool());
        QCOMPARE(actions->index(qualityRow, 0).data(ShellActionModel::BadgeRole).toString(),
                 QString("SQ"));
        QCOMPARE(playback.quality(), QString("viper_tape"));
        QCOMPARE(playback.preferences()->defaultQuality(), QString("viper_tape"));
        QVERIFY(QMetaObject::invokeMethod(popup.data(), "close"));
        QTRY_VERIFY(popup.isNull());
    }
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::productionCastQualityLimitFollowsDevice()
{
    Session session;
    session.shell.setMotionEnabled(false);
    session.preferences.setValue("playback/volume", 0);
    QVariantMap connectCommand;
    PlaybackService playback(session.api, session.preferences);
    playback.setQuality("hi_res");
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    auto &cast = *playback.cast();
    cast.setEnabled(true);
    QVariantMap device{{"id", "one"}, {"title", "Speaker"}, {"direct", true}, {"maxQuality", 2}};
    const QVariantMap other{{"id", "two"}, {"title", "Other"}, {"direct", true}, {"maxQuality", 0}};
    const auto send = [&](const QVariantMap &command) {
        if (command.value("action") == "connect")
            connectCommand = command;
    };
    QVERIFY(cast.publishDevices("output", {device}, send));
    cast.connectTarget("plugin:output:one");
    QVERIFY(!connectCommand.isEmpty());
    connectCommand["event"] = "connected";
    QVERIFY(cast.reportOutput("output", connectCommand));
    PlaybackServiceTestAccess::sourcePresentation(playback, "catalog",
                                                  {"128", "320", "flac", "high"});
    const auto option = [&](const QString &key) {
        return visual(session.window->contentItem(), "playbackOption-" + key);
    };
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        auto popup = session.openPlayerPopup("quality", "playbackOptionsPopup");
        QVERIFY(popup);
        for (const int limit : {0, 1, 2, 6}) {
            if (limit == 6)
                device.remove("maxQuality");
            else
                device["maxQuality"] = limit;
            QVERIFY(cast.publishDevices("output", {device, other}, send));
            QVERIFY(session.settleScene());
            QVERIFY(popup && popup->property("visible").toBool());
            QVERIFY(option("cloud") && option("cloud")->isEnabled());
            QVERIFY(option("standard") && option("standard")->property("selected").toBool());
            const QStringList keys{"standard", "higher", "flac", "hi_res"};
            for (int i = 0; i < keys.size(); ++i) {
                auto *item = option(keys[i]);
                QVERIFY(item);
                QCOMPARE(item->isEnabled(), i <= limit);
                QCOMPARE(item->opacity(), i <= limit ? 1. : .5);
                if (i > limit) {
                    auto *detail = visual(item, "playbackOptionDetail");
                    QVERIFY(detail);
                    QCOMPARE(detail->property("text").toString(), QString("超出投放音质上限"));
                    QVERIFY(detail->width() >= detail->implicitWidth());
                }
            }
            QCOMPARE(playback.quality(), QString("hi_res"));
            QCOMPARE(playback.effectiveQuality(), QString("standard"));
            const auto captures = qEnvironmentVariable("ECHO_CAST_CAPTURES");
            if (!captures.isEmpty() && limit == 0) {
                QVERIFY(QDir().mkpath(captures));
                QVERIFY(session.window->grabWindow().save(captures + (theme == ThemeStore::Light
                                                                          ? "/quality-light.png"
                                                                          : "/quality-dark.png")));
            }
        }
        QVERIFY(QMetaObject::invokeMethod(popup.data(), "close"));
        QTRY_VERIFY(popup.isNull());
    }
    QSignalSpy closed(&playback, &PlaybackService::closed);
    playback.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
}

void DesktopPagesTest::productionAddToReopenStableHeight()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    PlaybackTrack track;
    track.id = "add-reopen";
    track.localPath = "/ui-test/add-reopen.wav";
    playback.appendTracks({track});
    playback.queueCatalog()->activate("test-second", "Second queue", {track}, 0);
    playback.queueCatalog()->activate("test-third", "Third queue", {track}, 0);
    for (int cycle = 0; cycle < 4; ++cycle) {
        // 弹层按需创建：由服务入口打开后取得新实例，关闭即释放。
        playback.libraryActions()->prepareViewedQueue();
        QPointer<QObject> dialog;
        QTRY_VERIFY((dialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *targets = visual(session.window->contentItem(), "playlistAddTargets");
        QVERIFY(targets);
        QTRY_COMPARE(targets->property("count").toInt(), 4);
        QTest::qWait(100);
        qInfo() << "Add dialog cycle" << cycle << "height" << dialog->property("height")
                << "viewport" << targets->height() << "content"
                << targets->property("contentHeight");
        QVERIFY2(targets->height() >= 155,
                 "Three targets and their section headers must fit on every open");
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(dialog.isNull());
    }
}

void DesktopPagesTest::productionAddToQueueActions()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    PlaybackTrack first, second, last;
    first.id = "first";
    first.title = "当前歌曲";
    first.localPath = "/ui-test/first.wav";
    second.id = "second";
    second.localPath = "/ui-test/second.wav";
    last.id = "last";
    last.localPath = "/ui-test/last.wav";
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 12);
    // Complete the local presentation to avoid racing an external favorites read.
    session.accounts.playlists.favoriteSongs()->acceptReadback(
        {{"cloud_list_id", 2},
         {"revision", 1},
         {"page", QJsonObject{{"items", QJsonArray{}}, {"total", 0}}}},
        session.api.sessionRevision());
    const auto capture = qEnvironmentVariable("ECHO_ADD_TO_QUEUE_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    auto *actions = playback.libraryActions();
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (bool multiple : {false, true}) {
            session.shell.resetZoom();
            if (multiple)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            for (bool next : {true, false}) {
                playback.queue()->replace({first, last}, 0);
                actions->prepareTracks({second});
                QPointer<QObject> dialog;
                QTRY_VERIFY((dialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
                QTRY_VERIFY(dialog->property("opened").toBool());
                actions->setMultiple(multiple);
                auto *button =
                    visual(session.window->contentItem(), next ? "addToPlayNext" : "addToEnqueue");
                auto *other =
                    visual(session.window->contentItem(), next ? "addToEnqueue" : "addToPlayNext");
                auto *targets = visual(session.window->contentItem(), "playlistAddTargets");
                QVERIFY(button && other && targets);
                QVERIFY(button->isEnabled());
                QTRY_VERIFY(qAbs(button->width() - other->width()) < .5);
                QCOMPARE(button->height(), 40.);
                QVERIFY(button->mapToScene({0, button->height()}).y() <
                        targets->mapToScene({0, 0}).y());
                QVERIFY(Test::settleNativeItem(button));
                QVERIFY(Test::settleNativeItem(targets));
                const auto fixedPosition = button->mapToScene({0, 0});
                QVERIFY(QMetaObject::invokeMethod(targets, "forceLayout"));
                QVERIFY(QMetaObject::invokeMethod(targets, "positionViewAtEnd"));
                QVERIFY(Test::settleNativeItem(targets));
                QVERIFY(QMetaObject::invokeMethod(targets, "positionViewAtEnd"));
                QTRY_VERIFY(targets->property("atYEnd").toBool());
                QCOMPARE(button->mapToScene({0, 0}), fixedPosition);
                QVERIFY(QMetaObject::invokeMethod(targets, "positionViewAtBeginning"));
                if (!capture.isEmpty()) {
                    QTest::qWait(120);
                    QVERIFY(session.window->grabWindow().save(
                        capture + QString("/queue-actions-%1-%2-%3.png")
                                      .arg(theme == ThemeStore::Light ? "light" : "dark")
                                      .arg(multiple ? "multi-125" : "single-100")
                                      .arg(next ? "next" : "tail")));
                }
                const auto point = button->mapToScene({button->width() / 2, button->height() / 2});
                QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point.toPoint());
                QTRY_VERIFY(dialog.isNull());
                QCOMPARE(playback.queue()->nextKeys(), QStringList{second.key()});
                QVERIFY(playback.queue()->at(playback.queue()->currentIndex()));
                QCOMPARE(playback.queue()->at(playback.queue()->currentIndex())->id, first.id);
                QCOMPARE(playback.queue()->rowCount(), 3);
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionAddToFailureUsesOnlyToast()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 5);
    const QString message = QStringLiteral("音乐服务拒绝了写操作");
    PlaybackTrack track;
    track.id = "add-toast";
    track.title = "添加提示测试";
    track.localPath = "/ui-test/add-toast.wav";
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark})
        for (const qreal scale : {1., 1.25}) {
            session.theme.setMode(mode);
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            auto *actions = playback.libraryActions();
            actions->prepareTracks({track}, false);
            QVERIFY(actions->rowCount() > 0);
            QPointer<QObject> dialog = session.root->findChild<QObject *>("addToPlaylistDialog");
            QTRY_VERIFY(dialog && dialog->property("opened").toBool());
            PlaylistMutationServiceTestAccess::rejectedAdd(session.accounts.mutations, message);
            PlaybackLibraryActionsTestAccess::failAdd(*actions, message);
            auto *toasts = session.commands.toasts();
            QTRY_VERIFY(toasts->visible());
            QCOMPARE(toasts->message(), message);
            QCOMPARE(toasts->tone(), ToastService::Warning);
            QCOMPARE(toasts->repetitions(), 1);
            QVERIFY(session.accounts.library.errorMessage().isEmpty());
            auto *targets = visual(session.window->contentItem(), "playlistAddTargets");
            QVERIFY(targets);
            QTest::qWait(100);
            QVERIFY(!visualText(targets, QStringLiteral("添加失败")));
            const auto capture = qEnvironmentVariable("ECHO_ADD_TO_FAILURE_CAPTURE_DIR");
            if (!capture.isEmpty()) {
                QVERIFY(QDir().mkpath(capture));
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/add-failure-%1-%2.png").arg(int(mode)).arg(scale)));
            }
            toasts->dismiss(toasts->noticeId());
            QTRY_VERIFY(!toasts->visible());
            QVERIFY(!visualText(session.window->contentItem(), message));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
}

void DesktopPagesTest::productionAddToHeaderAlignment()
{
    Session session;
    session.preferences.setValue("playback/volume", 0);
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    PlaybackTrack track;
    track.id = "header-layout";
    track.localPath = "/ui-test/header.wav";
    track.title = "标题行布局";
    playback.appendTracks({track});
    QVERIFY(!session.root->findChild<QObject *>("addToPlaylistDialog"));
    const auto capture = qEnvironmentVariable("ECHO_ADD_TO_HEADER_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1.0, 1.25}) {
            session.shell.resetZoom();
            if (scale > 1)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            playback.libraryActions()->prepareViewedQueue();
            QPointer<QObject> dialog;
            QTRY_VERIFY((dialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *title = visual(session.window->contentItem(), "dialogHeadingTitle");
            auto *label = visual(session.window->contentItem(), "addToMultipleLabel");
            auto *toggle = visual(session.window->contentItem(), "addToMultipleSwitch");
            auto *close = visual(session.window->contentItem(), "dialogCloseButton");
            QVERIFY(title && label && toggle && close);
            const auto center = [](QQuickItem *item) {
                return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
            };
            QTRY_VERIFY(qAbs(center(title).y() - center(toggle).y()) < .5);
            QTRY_VERIFY(qAbs(center(label).y() - center(toggle).y()) < .5);
            QTRY_VERIFY(qAbs(center(close).y() - center(toggle).y()) < .5);
            QCOMPARE(toggle->size(), QSizeF(36, 20));
            QTest::qWait(100);
            const auto image = session.window->grabWindow();
            QVERIFY(!image.isNull());
            const qreal ratio = image.width() / qreal(session.window->width());
            // Check actual glyph pixels as well as the shared line boxes.
            // A centered Text item can still place fallback Chinese ink too low.
            for (auto *row : {title, label}) {
                auto *text = row->property("textItem").value<QQuickItem *>();
                QVERIFY(text);
                const auto bounds =
                    text->mapRectToScene(QRectF(0, 0, text->width(), text->height()));
                const auto pixels = QRectF(bounds.topLeft() * ratio, bounds.size() * ratio)
                                        .toAlignedRect()
                                        .intersected(image.rect());
                int top = image.height(), bottom = -1;
                for (int y = pixels.top(); y <= pixels.bottom(); ++y)
                    for (int x = pixels.left(); x <= pixels.right(); ++x) {
                        const auto pixel = image.pixelColor(x, y);
                        if (theme == ThemeStore::Dark ? pixel.lightness() > 150
                                                      : pixel.lightness() < 100) {
                            top = std::min(top, y);
                            bottom = std::max(bottom, y);
                        }
                    }
                QVERIFY(bottom >= top);
                QVERIFY(qAbs((top + bottom + 1) / (2 * ratio) - center(toggle).y()) <= 1.5);
            }
            if (!capture.isEmpty())
                QVERIFY(image.save(capture + QString("/add-to-single-%1-%2.png")
                                                 .arg(theme == ThemeStore::Light ? "light" : "dark")
                                                 .arg(scale)));
            QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier,
                              center(toggle).toPoint());
            QTRY_VERIFY(playback.libraryActions()->multiple());
            QTest::qWait(150);
            if (!capture.isEmpty())
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/add-to-%1-%2.png")
                                  .arg(theme == ThemeStore::Light ? "light" : "dark")
                                  .arg(scale)));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::preferencesPreserveUnknownTagsValidateAndKeepFailedDraft()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService accountService(api);
    ListeningPreferencesService service(api, accountService, nullptr);
    QAbstractItemModelTester strengthTester(service.strengths(),
                                            QAbstractItemModelTester::FailureReportingMode::QtTest);
    QSignalSpy resets(service.strengths(), &QAbstractItemModel::modelReset);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900001)));
    const auto read = ListeningPreferencesTestAccess::read(service, api);
    ListeningPreferencesTestAccess::complete(service, read, preferencesDomain());
    QVERIFY(service.loaded());
    QVERIFY(!service.dirty());
    QCOMPARE(service.modeIndex(), 1);
    QCOMPARE(service.genderOptions().last().toMap().value("value").toString(),
             QString("other-version"));
    service.setMode(1);
    QVERIFY(!service.dirty());
    service.resetRecommendation();
    QVERIFY(!service.dirty()); // Explicit 50 equals an omitted strength.
    service.setStrength("L1", 20);
    QCOMPARE(resets.size(), 0); // A pressed slider must not lose its delegate.
    auto patch = ListeningPreferencesTestAccess::patch(service);
    QVERIFY(patch.recommendation);
    const auto weights = QJsonDocument::fromJson(patch.recommendation->toUtf8()).object();
    QCOMPARE(weights.value("125").toInt(), 100);
    QCOMPARE(weights.value("L1").toInt(), 20);
    QVERIFY(!patch.languages);
    service.load();
    QVERIFY(!service.loading()); // Never replace an unsaved draft.
    for (const auto &id : QStringList{"L1", "L2", "L5", "L4", "L3", "L6"})
        service.setStrength(id, 0);
    service.save();
    QVERIFY(!service.saving());
    QCOMPARE(service.error(), QStringLiteral("语种不能全部屏蔽，请至少保留一种。"));
    service.setStrength("L1", 50);
    service.setStrength("S9", 100);
    service.setStrength("T1", 0);
    service.save();
    QCOMPARE(service.error(),
             QStringLiteral("加大 DJ 推荐强度时，请保留翻唱推荐；许多 DJ 歌曲属于翻唱。"));
    service.setStrength("T1", 50);
    const auto write = ListeningPreferencesTestAccess::submitted(service, api);
    ListeningPreferencesTestAccess::fail(service, write);
    QVERIFY(!service.saving());
    QVERIFY(service.dirty());
    QVERIFY(!service.error().isEmpty());
    const auto retried = ListeningPreferencesTestAccess::submitted(service, api);
    QSignalSpy saved(&service, &ListeningPreferencesService::saved);
    ListeningPreferencesTestAccess::complete(service, retried, R"({"updated":true})");
    QCOMPARE(saved.size(), 1);
    QVERIFY(!service.dirty());
    const auto stale = ListeningPreferencesTestAccess::read(service, api);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900002)));
    ListeningPreferencesTestAccess::complete(service, stale, "{}");
    QVERIFY(!service.loaded());
    service.shutdown();
    api.shutdown();
}

void DesktopPagesTest::missingMembershipCodesKeepProductsWithoutInventingKnownRights()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService accountService(api);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900001)));
    const auto read = AccountServiceTestAccess::vipRequest(accountService, api);
    AccountServiceTestAccess::complete(
        accountService, read,
        R"({"user_id":900001,"user_type_code":null,"vip_type_code":null,"products":[{"product":"svip","business":"concept","active":null,"active_code":99}]})");
    QVERIFY(accountService.profileError().isEmpty());
    const auto membership = AccountServiceTestAccess::membershipDomain(accountService);
    QCOMPARE(membership["products"].toArray().size(), 1);
    QVERIFY(!AccountServiceTestAccess::membershipKnown(accountService));
    QVERIFY(accountService.memberships().isEmpty());
    QCOMPARE(accountService.membershipLabel(), QString("未确认"));
    api.shutdown();
}

void DesktopPagesTest::missingPreferenceFactsDoNotBecomeExplicitClears()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService accountService(api);
    ListeningPreferencesService service(api, accountService, nullptr);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900001)));
    const auto read = ListeningPreferencesTestAccess::read(service, api);
    ListeningPreferencesTestAccess::complete(
        service, read,
        R"({"recommendation_mode":null,"gender":null,"age":null,"languages":{"encoded":null,"weights":null},"styles":{"encoded":null,"weights":null},"recommendation":{"encoded":null,"weights":null}})");
    QVERIFY(service.loaded());
    QVERIFY(!service.dirty());
    QCOMPARE(service.modeIndex(), -1);
    QCOMPARE(service.genderOptions().first().toMap()["label"].toString(), QString("未提供"));
    service.setGender(1); // Explicit "不设置" differs from missing.
    auto patch = ListeningPreferencesTestAccess::patch(service);
    QVERIFY(patch.gender.has_value());
    QVERIFY(patch.gender->isEmpty());
    QVERIFY(!patch.mode && !patch.age && !patch.languages && !patch.styles &&
            !patch.recommendation);
    service.discard();
    QVERIFY(!service.dirty());
    service.setMode(1);
    patch = ListeningPreferencesTestAccess::patch(service);
    QCOMPARE(patch.mode, std::optional<QString>("0"));
    service.shutdown();
    api.shutdown();
}

void DesktopPagesTest::liveSameAvatarThroughQtService()
{
    if (qEnvironmentVariable("ECHO_LIVE_PROFILE_AVATAR") != "1")
        QSKIP("Explicit current-account same-avatar write probe only");
    const std::string input((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
    const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
    DeviceIdentity device;
    device.mid = identity.value("mid").toString();
    device.dfid = identity.value("dfid").toString();
    device.guid = identity.value("guid").toString();
    device.mac = identity.value("mac").toString();
    device.deviceName = identity.value("device_name").toString();
    ApiClient api(device);
    AccountService accountService(api);
    QJsonObject session{{"user_id", identity.value("userid")},
                        {"token", identity.value("token")},
                        {"refresh_credential", identity.value("t1")},
                        {"nickname", ""},
                        {"avatar_url", ""}};
    QVERIFY(AccountServiceTestAccess::adopt(accountService, QJsonDocument(session).toJson()));
    ProfileService profile(api, accountService);
    accountService.reloadProfile();
    QTRY_VERIFY_WITH_TIMEOUT(!accountService.profileLoading(), 30000);
    QVERIFY(accountService.profileDetailAvailable());
    QVERIFY(!accountService.avatarUrl().isEmpty());
    // Download the same public avatar; never send account credentials to
    // the image CDN. The temporary input is removed with this test scope.
    QNetworkAccessManager images;
    QNetworkRequest request{QUrl(accountService.avatarUrl())};
    request.setTransferTimeout(20000);
    std::unique_ptr<QNetworkReply> image(images.get(request));
    QTRY_VERIFY_WITH_TIMEOUT(image->isFinished(), 25000);
    QVERIFY(image->error() == QNetworkReply::NoError);
    const auto bytes = image->readAll();
    QVERIFY(!bytes.isEmpty() && bytes.size() <= 8 * 1024 * 1024);
    QTemporaryDir directory;
    QFile file(directory.filePath("same-current-avatar"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
    file.close();
    QSignalSpy completed(&profile, &ProfileService::avatarFinished);
    profile.uploadAvatar(QUrl::fromLocalFile(file.fileName()));
    QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(), 60000);
    QVERIFY(completed.first().at(0).toBool());
    QVERIFY(!profile.uploadingAvatar());
    QSignalSpy closed(&api, &ApiClient::closed);
    profile.shutdown();
    api.shutdown();
    QTRY_COMPARE(closed.size(), 1);
}

void DesktopPagesTest::screenshotTargetSnapshotAndDuplicateConfirmation()
{
    ApiClient api(DeviceIdentity::temporary());
    api.setAccount(900001, "domain-test-token");
    UserPlaylistModel source(api);
    PlaylistMutationService mutations(api);
    PlaylistImportService importer(api, source, mutations);
    QSignalSpy duplicate(&importer, &PlaylistImportService::duplicateConfirmationRequested);
    PlaylistImportServiceTestAccess::prepareScreenshot(importer, 0, "重复歌单");
    PlaylistImportServiceTestAccess::complete(
        importer,
        R"({"user_id":900001,"total_revision":1,"page":{"page":1,"page_size":200,"total":2,"items":[{"cloud_list_id":1,"kind":"owned","source_code":1,"creator_id":900001,"title":"重复歌单"},{"cloud_list_id":2,"kind":"collected","source_code":1,"creator_id":900003,"title":"他人的歌单"}]}})");
    QCOMPARE(importer.targets().size(), 1);
    QCOMPARE(duplicate.size(), 1);
    QCOMPARE(importer.duplicateName(), QString("重复歌单"));
    importer.confirmDuplicate(false, {});
    QCOMPARE(importer.phase(), PlaylistImportService::Stopped);
    PlaylistImportServiceTestAccess::prepareScreenshot(importer, 2, {});
    PlaylistImportServiceTestAccess::complete(
        importer,
        R"({"user_id":900001,"total_revision":1,"page":{"page":1,"page_size":200,"total":1,"items":[{"cloud_list_id":2,"kind":"collected","source_code":1,"creator_id":900003,"title":"他人的歌单"}]}})");
    QCOMPARE(importer.phase(), PlaylistImportService::Failed);
    QVERIFY(importer.errorMessage().contains("目标歌单"));
    api.shutdown();
}

void DesktopPagesTest::incompleteAndRepeatedLibraryIdsKeepEveryRow()
{
    ApiClient api(DeviceIdentity::temporary());
    api.setAccount(900001, "domain-test-token");
    UserPlaylistModel library(api);
    UserPlaylistModelTestAccess::complete(
        library, api,
        R"({"total_revision":12,"page":{"total":null,"items":[{"cloud_list_id":2,"title":"A"},{"cloud_list_id":2,"title":"B"},{"cloud_list_id":null,"title":"资料待补齐"}]}})");
    QCOMPARE(library.rowCount(), 3);
    QCOMPARE(library.data(library.index(1), UserPlaylistModel::TitleRole).toString(), QString("B"));
    QCOMPARE(library.data(library.index(2), UserPlaylistModel::TitleRole).toString(),
             QString("资料待补齐"));
    QVERIFY(!library.libraryIdAt(2));
    QVERIFY(!library.cloudIdAt(2));
    QVERIFY(library.errorMessage().isEmpty());
    api.shutdown();
}

void DesktopPagesTest::libraryConsumersAcceptPageEchoAndCountVariations()
{
    ApiClient api(DeviceIdentity::temporary());
    api.setAccount(900001, "domain-test-token");
    UserPlaylistModel library(api);
    PlaylistMutationService mutations(api);
    PlaylistOrderModel order(api, mutations);
    PlaylistImportService importer(api, library, mutations);
    const QByteArray snapshot =
        R"({"user_id":900001,"total_revision":12,"page":{"page":999,"page_size":1,"total":0,"items":[
            {"cloud_list_id":2,"kind":"owned","title":"A","sort_index":0,"song_count":2,"source_code":1,"creator_id":900001},
            {"cloud_list_id":3,"kind":"owned","title":"B","sort_index":1,"song_count":3,"source_code":1,"creator_id":900001}]}})";
    order.open(0);
    PlaylistOrderModelTestAccess::complete(order, PlaylistOrderModelTestAccess::request(order),
                                           snapshot);
    QVERIFY(order.errorMessage().isEmpty());
    QCOMPARE(order.rowCount(), 2);
    QCOMPARE(PlaylistOrderModelTestAccess::positions(order).size(), 2);
    importer.refreshTargets();
    PlaylistImportServiceTestAccess::complete(importer, snapshot);
    QVERIFY(importer.errorMessage().isEmpty());
    QCOMPARE(importer.targets().size(), 2);
    auto repeated = QJsonDocument::fromJson(snapshot).object();
    auto page = repeated["page"].toObject();
    page["total"] = 999;
    repeated["page"] = page;
    const auto payload = QJsonDocument(repeated).toJson();
    order.open(0);
    PlaylistOrderModelTestAccess::complete(order, PlaylistOrderModelTestAccess::request(order),
                                           payload);
    QVERIFY(order.busy());
    PlaylistOrderModelTestAccess::complete(order, PlaylistOrderModelTestAccess::request(order),
                                           payload);
    QVERIFY(!order.busy());
    QVERIFY(order.errorMessage().isEmpty());
    QCOMPARE(order.rowCount(), 2);
    importer.refreshTargets();
    PlaylistImportServiceTestAccess::complete(importer, payload);
    QVERIFY(importer.loadingTargets());
    PlaylistImportServiceTestAccess::complete(importer, payload);
    QVERIFY(!importer.loadingTargets());
    QVERIFY(importer.errorMessage().isEmpty());
    QCOMPARE(importer.targets().size(), 2);

    api.shutdown();
}

void DesktopPagesTest::identityProjectionAndSessionIsolation()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService service(api);
    QVERIFY(AccountServiceTestAccess::adopt(service, account(900001)));
    const auto detail = AccountServiceTestAccess::profileRequest(service, api);
    AccountServiceTestAccess::complete(
        service, detail,
        R"({"id":900001,"identity":{"talent_bits":3,"actor":true,"business":true,"star":true,"singer":true,"authorizations":[],"talent_authorizations":[],"singer_authorizations":[]}})");
    const auto identity = AccountServiceTestAccess::identityRequest(service, api);
    AccountServiceTestAccess::complete(
        service, identity,
        R"({"student_status":1,"student_school":"领域测试学校","student_expire_time":"2030-01-01","tags":["摇滚","旅行"]})");
    QCOMPARE(service.avatarIdentityKind(), QString("singer"));
    QCOMPARE(service.identityBadges().size(), 7);
    QCOMPARE(service.identityBadges().first().toMap()["label"].toString(), QStringLiteral("学生"));
    QCOMPARE(service.identityBadges().last().toMap()["label"].toString(),
             QStringLiteral("评论达人"));
    QCOMPARE(service.identityTags(), (QStringList{QStringLiteral("摇滚"), QStringLiteral("旅行")}));
    const auto stale = AccountServiceTestAccess::identityRequest(service, api);
    QVERIFY(AccountServiceTestAccess::adopt(service, account(900002)));
    AccountServiceTestAccess::complete(service, stale, R"({"student_status":1,"tags":["旧账号"]})");
    QVERIFY(service.identityBadges().isEmpty());
    QVERIFY(service.identityTags().isEmpty());
    QVERIFY(service.avatarIdentityIcon().isEmpty());
    QVERIFY(service.studentSchool().isEmpty());
    // Product projection tests use canonical data, not invented HTTP fixtures.
    AccountIdentity talent;
    talent.talentBits = 1 | (1 << 11);
    talent.authorizations = {QStringLiteral("歌单达人")};
    talent.talentAuthorizations = {QStringLiteral("歌单达人")};
    QCOMPARE(talent.avatarKind(), QString("talent"));
    QCOMPARE(talent.badges(false).size(), 1);
    talent.authorizations.clear();
    talent.talentAuthorizations.clear();
    QCOMPARE(talent.badges(false).size(), 1); // Reserved category has no label.
    api.shutdown();
}

void DesktopPagesTest::productionIdentitySummaryAndAvatarCorners()
{
    Session session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    // The page exists before network data arrives in the real application.
    // Exercise empty-to-populated summaries, rather than preloading every tag.
    session.router.invalidateAccount();
    session.router.navigate("profile");
    QTRY_VERIFY(visual(session.window->contentItem(), "profileIdentitySummary"));
    auto *summary = visual(session.window->contentItem(), "profileIdentitySummary");
    QTest::qWait(50);
    const auto detail =
        AccountServiceTestAccess::profileRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, detail,
        R"({"id":900001,"nickname":"一天 Qt","avatar_url":"","identity":{"talent_bits":3,"actor":false,"business":true,"star":false,"singer":false,"authorizations":[],"talent_authorizations":[],"singer_authorizations":[]}})");
    const auto identity =
        AccountServiceTestAccess::identityRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, identity,
        R"({"student_status":1,"tags":["摇滚","English 中文","用于验证长标签换行和主题颜色不会挤出个人中心边界的领域展示文字"]})");
    QCOMPARE(visual(session.window->contentItem(), "profileIdentitySummary"), summary);
    QTRY_VERIFY(summary->width() > 0);
    QTRY_COMPARE(visualAll(summary, "userIdentityBadge").size(), 4);
    QTRY_COMPARE(visualAll(summary, "userInterestTag").size(), 3);
    // Repeater.count changes before itemAt() is populated on Cocoa.
    // Verify the original page grows as delegates arrive, before a resize,
    // theme change or zoom could incidentally recompute its natural width.
    QTRY_VERIFY(summary->height() >= 18);
    QTRY_VERIFY(summary->property("naturalWidth").toReal() > 10);
    for (auto *tag : visualAll(summary, "userInterestTag"))
        QTRY_VERIFY(tag->width() > 0);
    auto *profileAvatar = visual(session.window->contentItem(), "profileAccountAvatar");
    QVERIFY(profileAvatar);
    QTRY_COMPARE(profileAvatar->size(), QSizeF(56, 56));
    QCOMPARE(profileAvatar->property("identityInset").toReal(), 3.0);
    QCOMPARE(profileAvatar->property("identityIcon").toUrl(),
             QUrl(session.accounts.account.avatarIdentityIcon()));
    auto *avatar = visual(session.window->contentItem(), "sidebarAccountAvatar");
    QVERIFY(avatar);
    QCOMPARE(avatar->property("identityIcon").toUrl(),
             QUrl(session.accounts.account.avatarIdentityIcon()));
    // Local icon input exercises the real mark loader without making a
    // network image download a prerequisite of a geometry regression.
    QVERIFY(
        avatar->setProperty("identityIcon", QUrl("qrc:/qt/qml/EchoMusic/Controls/icons/user.svg")));
    auto *mark = avatar->findChild<QQuickItem *>("avatarIdentityMark");
    QVERIFY(mark);
    QTRY_VERIFY(mark->isVisible());
    QCOMPARE(mark->width(), 16.0);
    QCOMPARE(mark->height(), 16.0);
    QCOMPARE(mark->x(), avatar->width() - 17);
    QCOMPARE(mark->y(), avatar->height() - 17);
    avatar->setProperty("resourceActive", false);
    QTRY_VERIFY(mark->property("source").toUrl().isEmpty());
    avatar->setProperty("resourceActive", true);
    QTRY_VERIFY(mark->isVisible());
    const auto capture = qEnvironmentVariable("ECHO_IDENTITY_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            QTRY_VERIFY(summary->height() >= 18);
            for (auto *tag : visualAll(summary, "userInterestTag")) {
                QTRY_VERIFY(tag->width() > 0);
                const auto position = tag->mapToItem(summary, QPointF());
                QVERIFY(position.x() >= -0.5);
                QVERIFY(position.x() + tag->width() <= summary->width() + 0.5);
                QVERIFY(position.y() + tag->height() <= summary->height() + 0.5);
            }
            if (!capture.isEmpty()) {
                QTest::qWait(120);
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/identity-%1-%2.png")
                                  .arg(mode == ThemeStore::Light ? "light" : "dark")
                                  .arg(zoomed ? "scaled" : "normal")));
            }
        }
    }
    QQmlComponent narrowComponent(&session.engine,
                                  QUrl("qrc:/qt/qml/EchoMusic/Profile/ProfileOverview.qml"));
    std::unique_ptr<QObject> narrow(narrowComponent.createWithInitialProperties(
        {{"account", QVariant::fromValue(&session.accounts.account)}, {"width", 360.0}}));
    QVERIFY2(narrow, qPrintable(narrowComponent.errorString()));
    auto *narrowItem = qobject_cast<QQuickItem *>(narrow.get());
    QVERIFY(narrowItem);
    narrowItem->setParentItem(session.window->contentItem());
    auto *narrowSummary = visual(narrowItem, "profileIdentitySummary");
    auto *narrowAvatar = visual(narrowItem, "profileAccountAvatar");
    QVERIFY(narrowSummary && narrowAvatar);
    auto *narrowAvatarButton = visual(narrowItem, "profileChangeAvatar");
    QVERIFY(narrowAvatarButton);
    for (int width : {220, 243, 320, 360}) {
        narrowItem->setWidth(width);
        QTRY_COMPARE(narrowAvatar->size(), QSizeF(56, 56));
        QCOMPARE(narrowAvatarButton->size(), QSizeF(56, 56));
    }
    QTRY_VERIFY(narrowSummary->height() > 50);
    QVERIFY(narrowSummary->mapToItem(narrowItem, QPointF()).y() >=
            narrowAvatar->mapToItem(narrowItem, QPointF(0, narrowAvatar->height())).y());
    for (auto *tag : visualAll(narrowSummary, "userInterestTag")) {
        const auto position = tag->mapToItem(narrowSummary, QPointF());
        QVERIFY(position.x() >= -0.5);
        QVERIFY(position.x() + tag->width() <= narrowSummary->width() + 0.5);
        QVERIFY(position.y() + tag->height() <= narrowSummary->height() + 0.5);
    }
    narrow.reset();
    session.shell.toggleSidebar();
    QTRY_COMPARE(avatar->width(), 32.0);
    QCOMPARE(mark->x(), 15.0);
    session.shell.toggleSidebar();
    QVERIFY(!session.root->findChild<QObject *>("sidebarAccountPopover"));
    QVERIFY(session.clickItem("sidebarAccountTrigger"));
    QPointer<QObject> panel;
    QTRY_VERIFY((panel = session.root->findChild<QObject *>("sidebarAccountPopover")));
    QTRY_VERIFY(panel->property("opened").toBool());
    QPointer<QQuickItem> popupAvatar =
        visual(session.window->contentItem(), "accountPopoverAvatar");
    QVERIFY(popupAvatar);
    QCOMPARE(popupAvatar->property("identityIcon").toUrl(),
             QUrl(session.accounts.account.avatarIdentityIcon()));
    QVERIFY(QMetaObject::invokeMethod(panel.data(), "close"));
    QTRY_VERIFY(panel.isNull());
    QTRY_VERIFY(popupAvatar.isNull());
    StoredAccounts rows{{900001, "Current", {}, {}, 2},
                        {900002, "Saved singer", {}, {}, 1, "singer"}};
    SavedAccountModelTestAccess::present(
        session.accounts.saved, rows, AccountServiceTestAccess::snapshot(session.accounts.account));
    QVERIFY(session.clickItem("sidebarAccountTrigger"));
    QVERIFY(session.clickItem("accountSwitchAction"));
    QPointer<QObject> switcher;
    QTRY_VERIFY((switcher = session.root->findChild<QObject *>("accountSwitcherDialog")));
    QTRY_VERIFY(switcher->property("opened").toBool());
    auto *list = visual(session.window->contentItem(), "savedAccountList");
    QVERIFY(list);
    QTRY_COMPARE(visualAll(list, "savedAccountAvatar").size(), 2);
    bool singerFound = false;
    for (auto *savedAvatar : visualAll(list, "savedAccountAvatar")) {
        QCOMPARE(savedAvatar->property("identityInset").toReal(), 0.0);
        singerFound |=
            savedAvatar->property("identityLabel").toString() == QStringLiteral("歌手认证");
    }
    QVERIFY(singerFound);
    QVERIFY(QMetaObject::invokeMethod(switcher.data(), "close"));
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::liveContentBlacklistThroughQtService()
{
    if (qEnvironmentVariable("ECHO_LIVE_CONTENT_BLACKLIST") != "1")
        QSKIP("Explicit current-account temporary blacklist roundtrip only");
    const std::string input((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
    const auto identity = QJsonDocument::fromJson(QByteArray::fromStdString(input)).object();
    DeviceIdentity device;
    device.mid = identity.value("mid").toString();
    device.dfid = identity.value("dfid").toString();
    device.guid = identity.value("guid").toString();
    device.mac = identity.value("mac").toString();
    device.deviceName = identity.value("device_name").toString();
    ApiClient api(device);
    AccountService accountService(api);
    QVERIFY(AccountServiceTestAccess::adopt(
        accountService, QJsonDocument(QJsonObject{{"user_id", identity.value("userid")},
                                                  {"token", identity.value("token")},
                                                  {"refresh_credential", identity.value("t1")},
                                                  {"nickname", ""},
                                                  {"avatar_url", ""}})
                            .toJson()));
    ContentBlacklistService service(api, accountService);
    QSignalSpy succeeded(&api, &ApiClient::succeeded), failed(&api, &ApiClient::failed);
    const auto waitFor = [&](quint64 id) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 30000) {
            for (const auto &args : failed)
                if (args[0].toULongLong() == id)
                    return false;
            for (const auto &args : succeeded)
                if (args[0].toULongLong() == id)
                    return true;
            QTest::qWait(10);
        }
        return false;
    };
    for (int category = 0; category < 2; ++category) {
        service.selectCategory(category);
        service.activate();
        QTRY_VERIFY_WITH_TIMEOUT(service.loaded() && !service.loading(), 30000);
        // Require the freshly observed empty baseline; never overwrite an
        // existing user's blocked resource or delete unrelated entries.
        QCOMPARE(service.entries()->count(), 0);
        QVERIFY(service.error().isEmpty());
        QCOMPARE(category == 0 ? service.songCount() : service.singerCount(), QString("0"));
        const auto kind =
            category == 0 ? ApiClient::BlacklistKind::Song : ApiClient::BlacklistKind::Singer;
        const auto key = category == 0 ? QString("105a2705beee36a8bed029a8e1a6311d")
                                       : identity.value("public_artist_id").toString();
        QVERIFY(!key.isEmpty());
        const auto name = QStringLiteral("EchoMusicNext blacklist verification");
        bool mayExist = true;
        const auto cleanup = qScopeGuard([&] {
            if (mayExist)
                waitFor(api.editContentBlacklist(kind, key, name, "32042818", true));
        });
        const auto add = api.editContentBlacklist(kind, key, name, "32042818", false);
        QVERIFY(add);
        QVERIFY(waitFor(add));
        service.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!service.loading() && !service.entries()->entry(key).isEmpty(),
                                 30000);
        QCOMPARE(service.entries()->count(), 1);
        QVERIFY(service.error().isEmpty());
        service.requestRemoval(key);
        QVERIFY(service.pendingRemoval());
        QSignalSpy removed(&service, &ContentBlacklistService::removalFinished);
        service.confirmRemoval();
        QVERIFY(service.removing());
        QTRY_COMPARE_WITH_TIMEOUT(removed.size(), 1, 30000);
        QVERIFY(removed.front()[0].toBool());
        QVERIFY(!service.pendingRemoval());
        service.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!service.loading(), 30000);
        QCOMPARE(service.entries()->count(), 0);
        QVERIFY(service.entries()->entry(key).isEmpty());
        QVERIFY(service.error().isEmpty());
        mayExist = false;
        service.deactivate();
    }
    service.shutdown();
    api.shutdown();
}

void DesktopPagesTest::contentBlacklistPaginationRemovalAndSessionIsolation()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService accountService(api);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900001)));
    ContentBlacklistService service(api, accountService);
    QSignalSpy finished(&service, &ContentBlacklistService::removalFinished);
    service.activate();
    auto read = ContentBlacklistTestAccess::read(service, api, 0);
    ContentBlacklistTestAccess::complete(
        service, api, read,
        R"({"page":1,"page_size":2,"total":5,"items":[{"key":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"歌曲 A","mix_song_id":"1"},{"key":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"歌曲 B"}]})");
    QVERIFY(service.loaded());
    QVERIFY(service.hasMore());
    QCOMPARE(service.entries()->count(), 2);
    service.loadMore();
    read = ContentBlacklistTestAccess::request(service, 0);
    QCOMPARE(
        ApiClientTestAccess::request(api, read).value("query").toObject().value("page").toInt(), 2);
    ContentBlacklistTestAccess::complete(
        service, api, read,
        R"({"page":2,"page_size":2,"total":5,"items":[{"key":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"歌曲 B 更新"},{"key":"cccccccccccccccccccccccccccccccc","name":"歌曲 C"}]})");
    QCOMPARE(service.entries()->count(), 3);
    service.requestRemoval("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    QVERIFY(service.pendingRemoval());
    service.cancelRemoval();
    QVERIFY(!service.pendingRemoval());
    QVERIFY(!service.removing());
    service.requestRemoval("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    service.confirmRemoval();
    auto write = ContentBlacklistTestAccess::write(service);
    QVERIFY(write);
    QVERIFY(!ApiClientTestAccess::automaticVerification(api, write));
    QVERIFY(ApiClientTestAccess::request(api, write)
                .value("query")
                .toObject()
                .value("remove")
                .toBool());
    service.confirmRemoval();
    QCOMPARE(ContentBlacklistTestAccess::write(service), write);
    ContentBlacklistTestAccess::fail(service, api, write);
    QCOMPARE(service.entries()->count(), 3);
    QVERIFY(service.pendingRemoval());
    QCOMPARE(finished.size(), 1);
    service.confirmRemoval();
    write = ContentBlacklistTestAccess::write(service);
    ContentBlacklistTestAccess::complete(service, api, write, R"({"updated":true})");
    QVERIFY(!service.pendingRemoval());
    QCOMPARE(service.entries()->count(), 2);
    QCOMPARE(service.songCount(), QString("4"));
    // A successful removal from an offset page realigns from page one.
    read = ContentBlacklistTestAccess::request(service, 0);
    QVERIFY(read);
    QCOMPARE(
        ApiClientTestAccess::request(api, read).value("query").toObject().value("page").toInt(), 1);
    ContentBlacklistTestAccess::complete(
        service, api, read,
        R"({"page":1,"page_size":30,"total":2,"items":[{"key":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"歌曲 B"},{"key":"cccccccccccccccccccccccccccccccc","name":"歌曲 C"}]})");
    service.requestRemoval("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    service.confirmRemoval();
    write = ContentBlacklistTestAccess::write(service);
    service.deactivate();
    service.activate();
    const auto overlap = ContentBlacklistTestAccess::request(service, 0);
    QVERIFY(overlap);
    ContentBlacklistTestAccess::complete(service, api, write, R"({"updated":true})");
    ContentBlacklistTestAccess::complete(
        service, api, overlap,
        R"({"page":1,"page_size":30,"total":2,"items":[{"key":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"过期读取不能恢复已移除项"}]})");
    QCOMPARE(service.entries()->count(), 1);
    QCOMPARE(finished.size(), 2); // No late closed-dialog toast.
    service.activate();
    read = ContentBlacklistTestAccess::read(service, api, 0);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900002)));
    ContentBlacklistTestAccess::complete(
        service, api, read,
        R"({"page":1,"page_size":30,"total":1,"items":[{"key":"old-account","name":"迟到的旧账号资料"}]})");
    QCOMPARE(service.entries()->count(), 0);
    QVERIFY(!service.pendingRemoval());
    QCOMPARE(service.songCount(), QString());
    service.shutdown();
    api.shutdown();
}

void DesktopPagesTest::productionContentBlacklistKeepsPreferencesDraftAndVirtualScroll()
{
    Session session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 900);
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    session.router.invalidateAccount();
    session.router.navigate("profile");
    QTRY_VERIFY(visual(session.window->contentItem(), "profilePage"));
    auto *page = visual(session.window->contentItem(), "profilePage");
    QVERIFY(!page->findChild<QObject *>("listeningPreferencesDialog"));
    // RouteHost keeps the page it is leaving above the incoming one for its exit
    // animation (220ms by default), so a click placed inside that window is
    // delivered to the outgoing page instead of this trigger.
    QTest::qWait(300);
    QVERIFY(session.clickItem("profilePreferences"));
    QPointer<QObject> preferences;
    QTRY_VERIFY((preferences = page->findChild<QObject *>("listeningPreferencesDialog")));
    QPointer<QObject> blacklist;
    auto &preferenceService = *session.profile.preferences();
    auto prefRead = ListeningPreferencesTestAccess::read(preferenceService, session.api);
    ListeningPreferencesTestAccess::complete(preferenceService, prefRead, preferencesDomain());
    QVERIFY(preferences);
    QTRY_VERIFY(preferences->property("opened").toBool());
    prefRead = ListeningPreferencesTestAccess::read(preferenceService, session.api);
    ListeningPreferencesTestAccess::complete(preferenceService, prefRead, preferencesDomain());
    preferenceService.setStrength("L1", 20);
    QVERIFY(preferenceService.dirty());
    QTRY_VERIFY(visual(session.window->contentItem(), "preferencesBlacklist"));
    auto *trigger = visual(session.window->contentItem(), "preferencesBlacklist");
    QVERIFY(trigger->isEnabled());
    QMetaObject::invokeMethod(trigger, "clicked");
    QTRY_VERIFY((blacklist = page->findChild<QObject *>("contentBlacklistDialog")));
    QTRY_VERIFY(blacklist->property("opened").toBool());
    auto &service = *session.profile.blacklist();
    const auto populate = [&](int category, int count, int total = -1) {
        QJsonArray items;
        for (int i = 0; i < count; ++i)
            items.append(QJsonObject{
                {"key", category == 0 ? QString("%1").arg(i + 1, 32, 16, QLatin1Char('0'))
                                      : QString::number(i + 1)},
                {"name",
                 i == 0 ? QStringLiteral("很长的中文歌曲名称 Long Latin fallback title for elision")
                        : QString("呈现条目 %1").arg(i + 1)},
                {"created_at", "1700000000"}});
        const auto read = ContentBlacklistTestAccess::read(service, session.api, category);
        ContentBlacklistTestAccess::complete(
            service, session.api, read,
            QJsonDocument(QJsonObject{{"page", 1},
                                      {"page_size", qMax(1, count)},
                                      {"total", total < 0 ? count : total},
                                      {"items", items}})
                .toJson());
    };
    QPointer<QQuickItem> list = visual(session.window->contentItem(), "contentBlacklistList");
    QVERIFY(list);
    const auto captures = qEnvironmentVariable("ECHO_BLACKLIST_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    const auto held = ContentBlacklistTestAccess::hold(service, session.api, 0);
    QTRY_VERIFY(visual(session.window->contentItem(), "contentBlacklistState"));
    QTRY_COMPARE(
        visual(session.window->contentItem(), "contentBlacklistState")->property("text").toString(),
        QStringLiteral("正在加载"));
    if (!captures.isEmpty()) {
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(captures + "/blacklist-loading.png"));
    }
    ContentBlacklistTestAccess::fail(service, session.api, held);
    QTRY_VERIFY(visual(session.window->contentItem(), "contentBlacklistRetry"));
    auto *retry = visual(session.window->contentItem(), "contentBlacklistRetry");
    QTRY_VERIFY(retry->isVisible());
    if (!captures.isEmpty()) {
        QTest::qWait(80);
        QVERIFY(session.window->grabWindow().save(captures + "/blacklist-error.png"));
    }
    QMetaObject::invokeMethod(retry, "clicked");
    QVERIFY(service.loading());
    populate(0, 30, 60);
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
    QTRY_VERIFY(service.loading());
    auto continuation = ContentBlacklistTestAccess::request(service, 0);
    QVERIFY(continuation);
    QCOMPARE(ApiClientTestAccess::request(session.api, continuation)
                 .value("query")
                 .toObject()
                 .value("page")
                 .toInt(),
             2);
    ContentBlacklistTestAccess::fail(service, session.api, continuation);
    QTRY_VERIFY(visual(list, "loadErrorRetry"));
    QTest::qWait(60);
    QVERIFY(!service.loading()); // Failure stays idle until the explicit retry.
    QMetaObject::invokeMethod(visual(list, "loadErrorRetry"), "clicked");
    QTRY_VERIFY(service.loading());
    continuation = ContentBlacklistTestAccess::request(service, 0);
    QCOMPARE(ApiClientTestAccess::request(session.api, continuation)
                 .value("query")
                 .toObject()
                 .value("page")
                 .toInt(),
             2);
    ContentBlacklistTestAccess::complete(service, session.api, continuation,
                                         R"({"page":2,"page_size":30,"total":30,"items":[]})");
    QVERIFY(!service.hasMore());
    QCOMPARE(service.entries()->rowCount(), 30);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool zoomed : {false, true}) {
            session.shell.resetZoom();
            if (zoomed)
                for (int step = 0; step < 5; ++step)
                    session.shell.zoomIn();
            service.selectCategory(0);
            populate(0, 1000);
            QTRY_VERIFY(visualCount(list, "contentBlacklistRow") > 0);
            QVERIFY(visualCount(list, "contentBlacklistRow") < 30);
            verifyPopupScrollMapping(session.window, list);
            QVERIFY(!QTest::currentTestFailed());
            if (!captures.isEmpty()) {
                QTest::qWait(80);
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/blacklist-%1-%2.png")
                                   .arg(mode == ThemeStore::Light ? "light" : "dark")
                                   .arg(zoomed ? "125" : "100")));
            }
            QTRY_VERIFY(visual(list, "contentBlacklistUndo"));
            QMetaObject::invokeMethod(visual(list, "contentBlacklistUndo"), "clicked");
            QTRY_VERIFY(service.pendingRemoval());
            QPointer<QObject> confirmation =
                blacklist->findChild<QObject *>("contentBlacklistConfirmation");
            QVERIFY(confirmation);
            QTRY_VERIFY(confirmation->property("opened").toBool());
            if (!captures.isEmpty()) {
                QTest::qWait(80);
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/blacklist-confirm-%1-%2.png")
                                   .arg(mode == ThemeStore::Light ? "light" : "dark")
                                   .arg(zoomed ? "125" : "100")));
            }
            service.cancelRemoval();
            QTRY_VERIFY(confirmation.isNull());
            service.selectCategory(1);
            populate(1, 0);
            QTRY_VERIFY(visual(session.window->contentItem(), "contentBlacklistState"));
            QCOMPARE(service.singerCount(), QString("0"));
            auto *tabs = visual(session.window->contentItem(), "contentBlacklistCategories");
            auto *selection = visual(tabs, "tabSelection");
            QVERIFY(selection);
            QTRY_VERIFY(qAbs(selection->x() - (tabs->property("inset").toReal() +
                                               tabs->property("tabWidth").toReal() + 4)) < 0.5);
            if (!captures.isEmpty()) {
                QTest::qWait(80);
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/blacklist-empty-%1-%2.png")
                                   .arg(mode == ThemeStore::Light ? "light" : "dark")
                                   .arg(zoomed ? "125" : "100")));
            }
        }
    }
    QVERIFY(QMetaObject::invokeMethod(blacklist.data(), "close"));
    QTRY_VERIFY(blacklist.isNull());
    QVERIFY(preferences->property("visible").toBool());
    QVERIFY(preferenceService.dirty());
    QTRY_VERIFY(list.isNull());
    QVERIFY(QMetaObject::invokeMethod(preferences.data(), "close"));
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::toastKeepsPlacementAcrossPlaybackPageSwitches()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&] {
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    auto *owner = session.root->findChild<QObject *>("playbackPageOwner");
    QVERIFY(owner);
    auto *toasts = session.commands.toasts();
    for (const auto scale : {1., 1.25}) {
        session.shell.resetZoom();
        while (session.shell.uiScale() < scale - .001)
            session.shell.zoomIn();
        for (const bool fromPlayback : {false, true}) {
            if (fromPlayback) {
                QVERIFY(QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
                QTRY_VERIFY(session.root->findChild<QObject *>("playbackPage"));
                QTRY_VERIFY(session.root->findChild<QObject *>("playbackPage")
                                ->property("opened")
                                .toBool());
            }
            toasts->show("切换页面时保留提示位置", ToastService::Info, 0);
            auto *card = visual(session.window->contentItem(), "toastCard");
            QVERIFY(card);
            QTRY_COMPARE(card->scale(), 1.);
            QTRY_COMPARE(card->parentItem()->property("rise").toReal(), 0.);
            QCOMPARE(card->mapToScene(QPointF(card->width() / 2, 0)).x(),
                     session.window->width() / 2.);
            const auto before = card->mapToScene(QPointF());
            const auto notice = toasts->noticeId();
            QVERIFY(fromPlayback
                        ? QMetaObject::invokeMethod(owner, "close")
                        : QMetaObject::invokeMethod(owner, "open", Q_ARG(QVariant, QVariantMap{})));
            // Sample the production transition, including destruction of its controls.
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < 700) {
                QTest::qWait(16);
                QCOMPARE(card->mapToScene(QPointF()), before);
                QCOMPARE(toasts->noticeId(), notice);
            }
            const auto image = session.window->grabWindow();
            QVERIFY(!image.isNull());
            const auto capture = qEnvironmentVariable("ECHO_TOAST_SIDEBAR_CAPTURE_DIR");
            if (!capture.isEmpty()) {
                QVERIFY(QDir().mkpath(capture));
                QVERIFY(
                    image.save(capture + QString("/toast-%1-%2.png").arg(scale).arg(fromPlayback)));
            }
            toasts->dismiss(notice);
            QVERIFY(QMetaObject::invokeMethod(owner, "close"));
            QTRY_VERIFY(!session.root->findChild<QObject *>("playbackPage"));
        }
    }
}

void DesktopPagesTest::toastFrostedLayerKeepsBorderHuggingPanel()
{
    Session session;
    QVERIFY(session.create());
    QObject *store = nullptr;
    bool restoreFrosted = false;
    const auto cleanup = qScopeGuard([&] {
        if (store)
            store->setProperty("floatingFrosted", restoreFrosted);
        session.root.reset();
        session.window = nullptr;
    });
    QVERIFY(Test::prepareNativeInput(session.window));
    session.window->resize(1412, 856);
    // The field repro runs with floatingFrosted enabled (user preferences),
    // which routes the toast through the frosted layer recipe. The layer's
    // display quad must sit on the device grid, or its smoothed resample
    // smears the 1px stroke into neighboring rows and columns until the
    // border reads as detached from the panel. Where shaders are unavailable
    // the plain recipe renders instead, and the same assertions hold.
    QQmlComponent themeLoader(
        QQmlEngine::contextForObject(session.window->contentItem())->engine());
    themeLoader.setData(
        "import QtQml\nimport EchoMusic.Theme\nQtObject { property var s: Theme.store }",
        QUrl(QStringLiteral("qrc:/diagnostic")));
    const std::unique_ptr<QObject> themeHolder(themeLoader.create());
    QVERIFY(themeHolder && !themeLoader.isError());
    store = themeHolder->property("s").value<QObject *>();
    QVERIFY(store);
    restoreFrosted = store->property("floatingFrosted").toBool();
    store->setProperty("floatingFrosted", true);
    auto *toasts = session.commands.toasts();
    const auto capture = qEnvironmentVariable("ECHO_TOAST_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    const quint64 notice =
        toasts->show(QStringLiteral("获取歌曲播放地址失败\n3 秒后尝试下一首"), ToastService::Danger,
                     0, ToastService::Standard, QStringLiteral("播放失败 · INTRO"));
    QVERIFY(notice);
    auto *card = visual(session.window->contentItem(), "toastCard");
    QVERIFY(card);
    QTRY_VERIFY(card->isVisible());
    QTRY_COMPARE(card->scale(), 1.);
    QTRY_COMPARE(card->parentItem()->property("rise").toReal(), 0.);
    QTest::qWait(150);
    const qreal ratio = session.window->grabWindow().width() / qreal(session.window->width());
    // Scan the panel centerlines for the danger ring. A half-covered ring
    // pixel blends toward the fill or the backdrop and never reaches full
    // ring coverage, so "strong ring next to clean fill on all four edges"
    // fails exactly when the layer quad drifts off the device grid. The ring
    // is a desaturated red (green tracks blue); warm text anti-aliasing on
    // the centerlines has green well above blue and must not match.
    const auto isRing = [](const QColor &c) {
        return c.red() > 200 && c.green() < 170 && qAbs(c.green() - c.blue()) < 12 &&
               c.red() - c.green() > 60;
    };
    const auto isFill = [](const QColor &c) { return c.green() > 240; };
    const auto cardScene = card->mapRectToScene(QRectF(0, 0, card->width(), card->height()));
    const QPointF cardCenter = card->mapToScene(QPointF(card->width() / 2, card->height() / 2));
    const int centerX = qRound(cardCenter.x() * ratio);
    const int centerY = qRound(cardCenter.y() * ratio);
    QVector<int> ringRows, ringCols;
    // Under load the last snap correction can land a frame after the geometry
    // settles, so rescan until the painted edges hold steady.
    const auto edgesHold = [&]() -> bool {
        const auto image = session.window->grabWindow();
        if (image.isNull() || centerX <= 0 || centerX >= image.width() || centerY <= 0 ||
            centerY >= image.height())
            return false;
        ringRows.clear();
        ringCols.clear();
        for (int y = qRound((cardScene.y() - 4) * ratio);
             y <= qRound((cardScene.y() + cardScene.height() + 4) * ratio) && y < image.height();
             ++y) {
            if (y >= 0 && isRing(image.pixelColor(centerX, y)))
                ringRows.append(y);
        }
        for (int x = qRound((cardScene.x() - 4) * ratio);
             x <= qRound((cardScene.x() + cardScene.width() + 4) * ratio) && x < image.width();
             ++x) {
            if (x >= 0 && isRing(image.pixelColor(x, centerY)))
                ringCols.append(x);
        }
        if (ringRows.size() != 2 || ringCols.size() != 2)
            return false;
        if (!isFill(image.pixelColor(centerX, ringRows.first() + 1)) ||
            !isFill(image.pixelColor(centerX, ringRows.last() - 1)) ||
            isRing(image.pixelColor(centerX, ringRows.first() - 1)) ||
            isRing(image.pixelColor(centerX, ringRows.last() + 1)))
            return false;
        if (!isFill(image.pixelColor(ringCols.first() + 1, centerY)) ||
            !isFill(image.pixelColor(ringCols.last() - 1, centerY)) ||
            isRing(image.pixelColor(ringCols.first() - 1, centerY)) ||
            isRing(image.pixelColor(ringCols.last() + 1, centerY)))
            return false;
        // The painted box tracks the card's device footprint (the snapped
        // quad may round outward by at most a device pixel on right/bottom).
        return qAbs(ringCols.last() - ringCols.first() + 1 - cardScene.width() * ratio) <= 3 &&
               qAbs(ringRows.last() - ringRows.first() + 1 - cardScene.height() * ratio) <= 3;
    };
    QTRY_VERIFY_WITH_TIMEOUT(edgesHold(), 4000);
    const auto image = session.window->grabWindow();
    QVERIFY(!image.isNull());
    if (!capture.isEmpty())
        QVERIFY(image.save(capture + QStringLiteral("/toast-frosted-border.png")));
    toasts->dismiss(notice);
}

void DesktopPagesTest::sidebarPluginRegistrationKeepsHeaderVisible()
{
    Session session;
    QVERIFY(session.create());
    QVERIFY(Test::prepareNativeInput(session.window));
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 1000);
    auto *scroll = visual(session.window->contentItem(), "sidebarPlaylistScroll");
    QVERIFY(scroll);
    QObject provider;
    auto *layout = session.shell.sidebarLayout();
    for (const auto scale : {1., 1.25}) {
        session.shell.resetZoom();
        while (session.shell.uiScale() < scale - .001)
            session.shell.zoomIn();
        for (const bool collapsed : {false, true}) {
            if (session.shell.sidebarCollapsed() != collapsed)
                session.shell.toggleSidebar();
            QVERIFY(session.settleScene());
            QVERIFY(QMetaObject::invokeMethod(scroll, "scrollToStart"));
            QVERIFY(session.settleScene());
            QTRY_VERIFY(visual(scroll, "sidebarShortcut-home") &&
                        qAbs(visual(scroll, "sidebarShortcut-home")->width() -
                             (collapsed ? 38. : 198.)) < .01);
            QVERIFY(session.settleScene());
            QTRY_VERIFY(visual(scroll, "sidebarShortcut-home"));
            const auto top = visual(scroll, "sidebarShortcut-home")->mapToScene(QPointF()).y();
            const auto check = [&] {
                return visual(scroll, "sidebarShortcut-home") &&
                       qAbs(visual(scroll, "sidebarShortcut-home")->mapToScene(QPointF()).y() -
                            top) < .01 &&
                       scroll->property("atYBeginning").toBool();
            };
            for (int cycle = 0; cycle < 2; ++cycle) {
                const auto generation = layout->registerPluginEntry(
                    {"test:late-menu", {{"title", "延迟注册插件"}}, false, &provider});
                QVERIFY(generation);
                QTRY_VERIFY(visual(scroll, "sidebarMenu-test:late-menu"));
                QTRY_VERIFY(check());
                QVERIFY(session.settleScene());
                QVERIFY(check());
                const auto image = session.window->grabWindow();
                QVERIFY(!image.isNull());
                const auto capture = qEnvironmentVariable("ECHO_TOAST_SIDEBAR_CAPTURE_DIR");
                if (!capture.isEmpty() && cycle == 0) {
                    QVERIFY(QDir().mkpath(capture));
                    QVERIFY(image.save(capture +
                                       QString("/sidebar-%1-%2.png").arg(scale).arg(collapsed)));
                }
                layout->unregisterPluginEntry("test:late-menu", generation);
                QTRY_VERIFY(!visual(scroll, "sidebarMenu-test:late-menu"));
                QTRY_VERIFY(check());
            }
            // A late contribution must not pull a user who has scrolled back to the top.
            scroll->setProperty("contentY", 300.);
            QVERIFY(session.settleScene());
            int row = -1;
            QVERIFY(QMetaObject::invokeMethod(
                scroll, "rowAtPosition", Q_RETURN_ARG(int, row), Q_ARG(qreal, scroll->width() / 2),
                Q_ARG(qreal, scroll->property("contentY").toReal() + 1)));
            const auto anchor = layout->sidebarAnchor(row);
            QQuickItem *topItem = nullptr;
            QVERIFY(QMetaObject::invokeMethod(
                scroll, "itemAtRow", Q_RETURN_ARG(QQuickItem *, topItem), Q_ARG(int, row)));
            QVERIFY(topItem);
            const auto delta = scroll->property("contentY").toReal() - topItem->y();
            const auto generation = layout->registerPluginEntry(
                {"test:late-menu", {{"title", "延迟注册插件"}}, false, &provider});
            QTRY_VERIFY(layout->isPlugin("test:late-menu"));
            QVERIFY(session.settleScene());
            QVERIFY(layout->sidebarAnchorRow(anchor) >= 0);
            int restoredRow = -1;
            QVERIFY(
                QMetaObject::invokeMethod(scroll, "rowAtPosition", Q_RETURN_ARG(int, restoredRow),
                                          Q_ARG(qreal, scroll->width() / 2),
                                          Q_ARG(qreal, scroll->property("contentY").toReal() + 1)));
            QCOMPARE(layout->sidebarAnchor(restoredRow), anchor);
            QVERIFY(QMetaObject::invokeMethod(
                scroll, "itemAtRow", Q_RETURN_ARG(QQuickItem *, topItem), Q_ARG(int, restoredRow)));
            QVERIFY(topItem);
            QVERIFY(qAbs(scroll->property("contentY").toReal() - topItem->y() - delta) < .01);
            layout->unregisterPluginEntry("test:late-menu", generation);
            QTRY_VERIFY(!visual(scroll, "sidebarMenu-test:late-menu"));
        }
    }
}

void DesktopPagesTest::sidebarRapidScrollKeepsViewportFilled()
{
    Session session;
    session.theme.setMotionEnabled(false);
    session.shell.setMotionEnabled(false);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 1000);
    UserPlaylistModelTestAccess::collectSecond(session.accounts.playlists);
    auto *scroll = visual(session.window->contentItem(), "sidebarPlaylistScroll");
    auto *bar = visual(scroll, "sidebarScrollBar");
    QVERIFY(scroll && bar);
    auto *layout = session.shell.sidebarLayout();
    const auto rowAt = [&](qreal y) {
        int row = -1;
        QMetaObject::invokeMethod(scroll, "rowAtPosition", Q_RETURN_ARG(int, row),
                                  Q_ARG(qreal, scroll->width() / 2), Q_ARG(qreal, y));
        return row;
    };
    const auto covered = [&] {
        return rowAt(scroll->property("contentY").toReal() + scroll->height() / 2) >= 0;
    };
    QObject provider;
    for (const bool plugins : {false, true}) {
        if (plugins)
            for (int index = 0; index < 248; ++index)
                QVERIFY(layout->registerPluginEntry(
                    {QString("rapid:%1").arg(index),
                     {{"title", QString("Plugin action %1").arg(index)},
                      {"section", QString("rapid-group:%1").arg(index / 8)},
                      {"sectionTitle", QString("Plugin group %1").arg(index / 8)}},
                     false,
                     &provider}));
        for (const qreal scale : {1., 1.25}) {
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            for (const bool collapsed : {false, true}) {
                if (session.shell.sidebarCollapsed() != collapsed)
                    session.shell.toggleSidebar();
                QTRY_COMPARE(scroll->width(), collapsed ? 80. : 230.);
                QVERIFY(session.settleScene());
                QTRY_VERIFY(scroll->property("rows").toInt() > 1000);
                qreal maximumDrift = 0;
                for (int cycle = 0; cycle < 3; ++cycle)
                    for (const bool bottom : {true, false}) {
                        const auto extent = scroll->property("contentHeight").toReal();
                        bar->setProperty("position",
                                         bottom ? 1 - bar->property("size").toReal() : 0.);
                        for (int frame = 0; frame < 4; ++frame) {
                            QVERIFY(session.settleScene());
                            QVERIFY(covered());
                            maximumDrift =
                                qMax(maximumDrift,
                                     qAbs(scroll->property("contentHeight").toReal() - extent));
                            QVERIFY(maximumDrift < 1.);
                            QVERIFY(scroll->property(bottom ? "atYEnd" : "atYBeginning").toBool());
                            const auto edge =
                                scroll->property(bottom ? "bottomRow" : "topRow").toInt();
                            QQuickItem *cell = nullptr;
                            QVERIFY(QMetaObject::invokeMethod(scroll, "itemAtRow",
                                                              Q_RETURN_ARG(QQuickItem *, cell),
                                                              Q_ARG(int, edge)));
                            QVERIFY(cell);
                            const auto rect = cell->mapRectToItem(scroll, cell->boundingRect());
                            QVERIFY(qAbs(bottom ? rect.bottom() - scroll->height() : rect.top()) <
                                    1.);
                        }
                    }
                // Real thumb input takes precedence over queued model anchoring.
                const auto point = [&](qreal y) {
                    return bar->mapToScene({bar->width() / 2, y}).toPoint();
                };
                QTest::mousePress(session.window, Qt::LeftButton, Qt::NoModifier,
                                  point(bar->height() / 2));
                QTRY_VERIFY(bar->property("pressed").toBool());
                QTest::mouseMove(session.window, point(bar->height() - 7));
                const auto rows = layout->sidebarModel()->rowCount();
                const auto generation = layout->registerPluginEntry(
                    {"rapid:late",
                     {{"title", "Late plugin"}, {"section", "rapid:late-group"}},
                     false,
                     &provider});
                QVERIFY(generation);
                QTRY_COMPARE(layout->sidebarModel()->rowCount(), rows + 2);
                QTest::mouseMove(session.window, point(7));
                QTest::mouseRelease(session.window, Qt::LeftButton, Qt::NoModifier, point(7));
                for (int frame = 0; frame < 4; ++frame) {
                    QVERIFY(session.settleScene());
                    QVERIFY(covered());
                    QVERIFY(scroll->property("atYBeginning").toBool());
                }
                layout->unregisterPluginEntry("rapid:late", generation);
                QTRY_COMPARE(layout->sidebarModel()->rowCount(), rows);
                if (plugins && scale == 1.25 && !collapsed) {
                    QVERIFY(QMetaObject::invokeMethod(scroll, "captureAnchor"));
                    QVERIFY(scroll->property("anchorPending").toBool());
                    QWheelEvent step({}, {}, {}, {0, -120}, Qt::NoButton, Qt::NoModifier,
                                     Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(scroll, &step);
                    QVERIFY(!scroll->property("anchorPending").toBool());
                    QVERIFY(QMetaObject::invokeMethod(scroll, "scrollToStart"));
                    QVERIFY(session.settleScene());
                    session.theme.setMotionEnabled(true);
                    auto *wheelController = qobject_cast<EchoWheelScrollAttached *>(
                        qmlAttachedPropertiesObject<EchoWheelScroll>(scroll));
                    QVERIFY(wheelController);
                    const auto wheelExtent = scroll->property("contentHeight").toReal();
                    for (const bool bottom : {true, false}) {
                        const auto position =
                            scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() / 2));
                        QTest::mouseMove(session.window, position.toPoint());
                        QWheelEvent wheel(position, session.window->mapToGlobal(position.toPoint()),
                                          QPoint(), QPoint(0, bottom ? -120000 : 120000),
                                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                        QCoreApplication::sendEvent(session.window, &wheel);
                        QElapsedTimer timer;
                        timer.start();
                        do {
                            QTest::qWait(8);
                            // Grab synchronizes polish/render with this animation
                            // tick; a queued frameSwapped can precede the next tick.
                            QVERIFY(!session.window->grabWindow().isNull());
                            QVERIFY2(covered(),
                                     qPrintable(QString("wheel=%1 t=%2 y=%3 first=%4 last=%5")
                                                    .arg(bottom)
                                                    .arg(timer.elapsed())
                                                    .arg(scroll->property("contentY").toReal())
                                                    .arg(scroll->property("topRow").toInt())
                                                    .arg(scroll->property("bottomRow").toInt())));
                            QVERIFY(qAbs(scroll->property("contentHeight").toReal() - wheelExtent) <
                                    1.);
                        } while (wheelController->running() && timer.elapsed() < 500);
                        QVERIFY(!wheelController->running());
                        QVERIFY(scroll->property(bottom ? "atYEnd" : "atYBeginning").toBool());
                    }
                    session.theme.setMotionEnabled(false);
                }
                QVERIFY(session.settleScene());
                QVERIFY(covered());
                QVERIFY(scroll->property("atYBeginning").toBool());
                QVERIFY(visualCount(scroll, "sidebarNavigationSlot") < 64);
                qInfo() << "sidebar_rapid_endpoints" << plugins << scale << collapsed
                        << "extent-drift" << maximumDrift;
            }
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::sidebarResizeKeepsContinuousGeometryAndIdentity()
{
    Session session;
    for (const auto &name : {QString("home"), QString("explore")})
        QVERIFY(session.router.registerPage(
            {name, "/test/" + name, QUrl("qrc:/qt/qml/EchoMusic/Shell/RoutePage.qml"), {}}));
    session.theme.setMotionEnabled(false);
    QVERIFY(session.create());
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 1000);
    const auto item = [&](const QString &name) {
        return visual(session.window->contentItem(), name);
    };
    auto *content = item("sidebarContent");
    QVERIFY(content);
    auto *sidebar = content->parentItem();
    while (sidebar && !sidebar->property("resizeProgress").isValid())
        sidebar = sidebar->parentItem();
    auto *cards = item("sidebarPlaylistScroll");
    QPointer<QQuickItem> header;
    QTRY_VERIFY((header = item("sidebarPlaylistHeader")));
    auto *avatar = item("sidebarAccountAvatar");
    auto *toggle = item("sidebarCollapseTrigger");
    QVERIFY(sidebar && cards && header && avatar && toggle);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const auto scale : {1., 1.25}) {
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            if (session.shell.sidebarCollapsed())
                session.shell.toggleSidebar();
            // Exercise both full-width and half-width trailing add slots.
            for (bool odd : {false, true}) {
                if (odd)
                    session.shell.sidebarLayout()->toggleShortcut("free-listen");
                QTRY_COMPARE(sidebar->width(), 230.);
                QVERIFY(session.settleScene());
                QPointer<QQuickItem> home(item("sidebarShortcut-home"));
                QPointer<QQuickItem> explore(item("sidebarShortcut-explore"));
                QVERIFY(home && explore);
                auto *activation = home->property("activation").value<QQuickItem *>();
                QVERIFY(activation);
                QVERIFY(activation->isEnabled());
                activation->forceActiveFocus(Qt::TabFocusReason);
                QTRY_COMPARE(home->property("activation").value<QQuickItem *>(),
                             session.window->activeFocusItem());
                const auto expandedY = explore->y();

                QVERIFY(Test::prepareNativeInput(session.window));
                QVERIFY(!session.window->grabWindow().isNull());
                session.theme.setMotionEnabled(true);
                session.shell.toggleSidebar();
                // The boolean preference must not immediately reflow the scene.
                QCOMPARE(sidebar->width(), 230.);
                QCOMPARE(explore->y(), expandedY);
                QCOMPARE(avatar->width(), 36.);
                qreal previous = 0;
                int frames = 0;
                while (sidebar->property("collapseProgress").toReal() < 1) {
                    QTest::qWait(16);
                    QVERIFY(session.settleScene());
                    const auto progress = sidebar->property("collapseProgress").toReal();
                    QVERIFY(progress >= previous);
                    QVERIFY(qAbs(sidebar->width() - (230 - 150 * progress)) < 1.1);
                    QVERIFY(qAbs(avatar->width() - (36 - 4 * progress)) < 1.1);
                    QCOMPARE(content->opacity(), 1.);
                    if (progress >= 1) {
                        home = item("sidebarShortcut-home");
                        explore = item("sidebarShortcut-explore");
                    }
                    QVERIFY(home && explore);
                    const auto homeBox = home->mapRectToItem(cards, home->boundingRect());
                    const auto exploreBox = explore->mapRectToItem(cards, explore->boundingRect());
                    if (homeBox.intersects(exploreBox))
                        qInfo() << "Collapsing entries" << mode << scale << odd << progress
                                << homeBox << exploreBox << home->property("entryIndex")
                                << explore->property("entryIndex");
                    QVERIFY(!homeBox.intersects(exploreBox));
                    if (sidebar->property("resizeProgress").toReal() > 0 && progress < 1)
                        ++frames;
                    previous = progress;
                }
                QVERIFY(frames >= 2);
                QCOMPARE(home.data(), item("sidebarShortcut-home"));
                QCOMPARE(explore.data(), item("sidebarShortcut-explore"));
                QTRY_COMPARE(home->property("activation").value<QQuickItem *>(),
                             session.window->activeFocusItem());
                QVERIFY(!item("sidebarLayoutTrigger")->isVisible());
                QVERIFY(!item("sidebarSettingsTrigger")->isVisible());
                QVERIFY(!item("sidebarThemeTrigger")->isVisible());
                QCOMPARE(toggle->mapToItem(sidebar, toggle->boundingRect().center()).x(),
                         sidebar->width() / 2);
                session.shell.toggleSidebar();
                QTest::qWait(60);
                const auto beforeReverse = sidebar->property("collapseProgress").toReal();
                QVERIFY(beforeReverse > 0 && beforeReverse < 1);
                const auto position = toggle->mapToScene(QPointF());
                session.shell.toggleSidebar();
                QCOMPARE(sidebar->property("collapseProgress").toReal(), beforeReverse);
                QCOMPARE(toggle->mapToScene(QPointF()), position);
                // Lifecycle changes complete the same clock, including width.
                session.theme.setMotionEnabled(false);
                QTRY_COMPARE(sidebar->width(), 80.);
                session.shell.toggleSidebar();
                QTRY_COMPARE(sidebar->width(), 230.);
                session.theme.setMotionEnabled(true);
                session.shell.toggleSidebar();
                QTest::qWait(40);
                session.window->hide();
                QTRY_COMPARE(sidebar->property("collapseProgress").toReal(), 1.);
                session.shell.toggleSidebar();
                QCOMPARE(sidebar->property("collapseProgress").toReal(), 0.);
                session.window->show();
                QVERIFY(Test::prepareNativeInput(session.window));
                session.theme.setMotionEnabled(false);
                QVERIFY(session.settleScene());
                if (odd)
                    session.shell.sidebarLayout()->toggleShortcut("free-listen");
            }
        }
    }

    QObject provider;
    auto *layout = session.shell.sidebarLayout();
    for (int index = 0; index < 40; ++index) {
        const auto key = QString("test:motion-card-%1").arg(index);
        QVERIFY(layout->registerPluginEntry({key, {{"title", key}}, true, &provider}));
        layout->toggleShortcut(key);
    }
    QTRY_VERIFY(layout->shortcuts().size() > 12);
    QTRY_VERIFY(item("sidebarLayoutTrigger")->isVisible());
    QVERIFY(session.settleScene());
    QPointer<QQuickItem> virtualHome(item("sidebarShortcut-home"));
    QPointer<QQuickItem> virtualExplore(item("sidebarShortcut-explore"));
    QVERIFY(virtualHome && virtualExplore);
    QVERIFY(cards->height() <= content->height());
    session.theme.setMotionEnabled(true);
    session.shell.toggleSidebar();
    int virtualFrames = 0;
    while (sidebar->property("collapseProgress").toReal() < 1) {
        QTest::qWait(16);
        QVERIFY(session.settleScene());
        const auto progress = sidebar->property("collapseProgress").toReal();
        if (progress >= 1) {
            virtualHome = item("sidebarShortcut-home");
            virtualExplore = item("sidebarShortcut-explore");
        }
        QVERIFY(virtualHome && virtualExplore);
        const auto position = virtualExplore->mapToItem(cards, QPointF());
        QVERIFY(qAbs(position.x() - (16 + 5 * progress)) < 1.1);
        QVERIFY(position.y() >=
                virtualHome->mapToItem(cards, QPointF()).y() + virtualHome->height());
        QVERIFY(visualCount(cards, "sidebarShortcutIcon") < layout->shortcuts().size());
        if (progress > 0 && progress < 1)
            ++virtualFrames;
    }
    QVERIFY(virtualFrames >= 2);
    QCOMPARE(virtualHome.data(), item("sidebarShortcut-home"));
    QCOMPARE(virtualExplore.data(), item("sidebarShortcut-explore"));
    session.theme.setMotionEnabled(false);
    for (const auto &warning : warnings)
        qWarning() << warning;
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::productionAddToGroupCollapse()
{
    Session session;
    PlaybackService playback(session.api, session.preferences);
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create(&playback));
    const auto cleanup = qScopeGuard([&session] {
        session.root.reset();
        session.window = nullptr;
    });
    session.window->resize(1150, 800);
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 12);
    // Complete the local presentation to avoid racing an external favorites read.
    session.accounts.playlists.favoriteSongs()->acceptReadback(
        {{"cloud_list_id", 2},
         {"revision", 1},
         {"page", QJsonObject{{"items", QJsonArray{}}, {"total", 0}}}},
        session.api.sessionRevision());
    PlaybackTrack track;
    track.id = "add-collapse";
    track.title = "折叠目标";
    track.localPath = "/ui-test/add-collapse.wav";
    playback.appendTracks({track});
    playback.queueCatalog()->activate("collapse-second", "Second queue", {track}, 0);
    auto *actions = playback.libraryActions();
    auto *model = actions->visibleTargets();
    QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    const auto roles = model->roleNames();
    const int keyRole = roles.key("targetKey"), rowRole = roles.key("sourceRow");
    const int selectedRole = roles.key("selected");
    const int collapsedRole = roles.key("sectionCollapsed");
    const auto click = [&](QQuickItem *item) {
        if (auto *view = visual(session.window->contentItem(), "playlistAddTargets"))
            QMetaObject::invokeMethod(view, "forceLayout");
        QVERIFY(Test::settleNativeItem(item));
        const auto point = item->mapToScene({item->width() / 2, item->height() / 2});
        Test::moveNativePointer(session.window, point.toPoint());
        QTest::mouseClick(session.window, Qt::LeftButton, Qt::NoModifier, point.toPoint());
    };
    const auto capture = qEnvironmentVariable("ECHO_ADD_TO_COLLAPSE_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(QDir().mkpath(capture));
    for (const auto theme : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(theme);
        for (const auto scale : {1., 1.25}) {
            session.shell.resetZoom();
            while (session.shell.uiScale() < scale - .001)
                session.shell.zoomIn();
            actions->prepareTracks({track});
            QPointer<QObject> dialog;
            QTRY_VERIFY((dialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *targets = visual(session.window->contentItem(), "playlistAddTargets");
            QVERIFY(targets);
            const int total = actions->rowCount();
            QCOMPARE(actions->sectionCount(), 2);
            QCOMPARE(actions->visibleTargetCount(), total);
            QCOMPARE(model->rowCount(), total + 2);
            auto *queueHeader = visual(targets, "addToSection-queues");
            QVERIFY(queueHeader);
            const auto queueKey = actions->index(0).data(keyRole).toString();
            QVERIFY(visual(targets, "addToTarget-" + queueKey));
            click(queueHeader);
            QTRY_COMPARE(actions->visibleTargetCount(), total - 2);
            QTRY_COMPARE(targets->property("count").toInt(), total);
            // Removed delegates may remain in Qt's bounded reuse pool.
            for (int row = 0; row < model->rowCount(); ++row)
                QVERIFY(!model->index(row, 0).data(keyRole).toString().startsWith("queue/"));
            auto *playlistHeader = visual(targets, "addToSection-playlists");
            QVERIFY(playlistHeader);
            QVERIFY(model->index(0, 0).data(collapsedRole).toBool());
            // The first visible playlist still maps to its original action row.
            actions->setMultiple(true);
            const auto firstPlaylist = model->index(2, 0);
            const int sourceRow = firstPlaylist.data(rowRole).toInt();
            QVERIFY(sourceRow >= 2);
            const auto key = firstPlaylist.data(keyRole).toString();
            auto *playlistTarget = visual(targets, "addToTarget-" + key);
            QVERIFY(playlistTarget);
            click(playlistTarget);
            QTRY_COMPARE(actions->selectedCount(), 1);
            QVERIFY(actions->index(sourceRow).data(selectedRole).toBool());
            if (!capture.isEmpty()) {
                QTest::qWait(100);
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/playlists-%1-%2.png").arg(int(theme)).arg(scale)));
            }
            click(playlistHeader);
            QTRY_COMPARE(model->rowCount(), 2);
            QCOMPARE(actions->selectedCount(), 1);
            actions->selectAll(true);
            QCOMPARE(actions->selectedCount(), total);
            actions->selectAll(false);
            QCOMPARE(actions->selectedCount(), 0);
            QTRY_VERIFY(targets->height() <=
                        dialog->property("targetViewportHeight").toReal() + .5);
            if (!capture.isEmpty()) {
                QTest::qWait(100);
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/collapsed-%1-%2.png").arg(int(theme)).arg(scale)));
            }
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
            actions->prepareTracks({track});
            QTRY_VERIFY((dialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
            QTRY_VERIFY(dialog->property("opened").toBool());
            targets = visual(session.window->contentItem(), "playlistAddTargets");
            QVERIFY(targets);
            QTRY_COMPARE(targets->property("count").toInt(), 2);
            queueHeader = visual(targets, "addToSection-queues");
            QVERIFY(queueHeader);
            queueHeader->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(session.window, Qt::Key_Space);
            QTRY_COMPARE(actions->visibleTargetCount(), 2);
            QVERIFY(queueHeader->hasActiveFocus());
            playlistHeader = visual(targets, "addToSection-playlists");
            QVERIFY(playlistHeader);
            click(playlistHeader);
            QTRY_COMPARE(actions->visibleTargetCount(), total);
            if (!capture.isEmpty()) {
                QTest::qWait(100);
                QVERIFY(session.window->grabWindow().save(
                    capture + QString("/expanded-%1-%2.png").arg(int(theme)).arg(scale)));
            }
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
        }
    }
    actions->toggleSection("queues");
    actions->toggleSection("playlists");
    session.preferences.sync();
    // New settings and action owners exercise startup restoration from disk.
    SettingsStore reloaded(session.preferences.fileName());
    PlaybackLibraryActions restored(playback, session.api, session.accounts.playlists,
                                    session.accounts.mutations, reloaded, nullptr);
    restored.prepareTracks({track});
    QCOMPARE(restored.visibleTargets()->rowCount(), 2);
    QCOMPARE(restored.visibleTargetCount(), 0);
    restored.toggleSection("playlists");
    QCOMPARE(restored.visibleTargetCount(), restored.rowCount() - 2);
    restored.prepareTracks({track}, false);
    QCOMPARE(restored.sectionCount(), 1);
    QCOMPARE(restored.visibleTargets()->index(0, 0).data(keyRole).toString(), QString("playlists"));
    QCOMPARE(restored.visibleTargetCount(), restored.rowCount());
    // The actual sidebar preference controls destinations without removing
    // canonical catalog data or favorite identity used by other commands.
    auto *layout = session.shell.sidebarLayout();
    QCOMPARE(layout->libraryController(), &session.accounts.library);
    actions->toggleSection("playlists");
    actions->prepareTracks({track}, false);
    QPointer<QObject> destinationDialog;
    QTRY_VERIFY((destinationDialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
    QTRY_VERIFY(destinationDialog->property("opened").toBool());
    actions->setMultiple(true);
    QCOMPARE(actions->rowCount(), 12);
    QCOMPARE(actions->index(0).data(keyRole).toString(), QString("playlist/1"));
    QCOMPARE(actions->index(1).data(keyRole).toString(), QString("playlist/2"));
    actions->choose(1);
    QCOMPARE(actions->selectedCount(), 1);
    PlaybackLibraryActionsTestAccess::failAdd(*actions, QStringLiteral("默认目标失败展示"), 1);
    QVERIFY(actions->hasFailures());
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(actions->rowCount(), 11);
    QCOMPARE(actions->selectedCount(), 1);
    layout->toggleHidden("playlist:created:liked");
    QTRY_COMPARE(actions->rowCount(), 10);
    QCOMPARE(session.accounts.library.ownedPlaylists()->rowCount(), 10);
    QCOMPARE(session.accounts.playlists.rowCount(), 12);
    QCOMPARE(session.accounts.playlists.likedRow(), 1);
    QCOMPARE(actions->selectedCount(), 0);
    QVERIFY(!actions->hasFailures());
    for (int row = 0; row < actions->rowCount(); ++row) {
        const auto key = actions->index(row).data(keyRole).toString();
        QVERIFY(key != "playlist/1" && key != "playlist/2");
    }
    actions->selectAll(true);
    QCOMPARE(actions->selectedCount(), 10);
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(actions->rowCount(), 11);
    QCOMPARE(actions->selectedCount(), 10);
    layout->toggleHidden("playlist:created:liked");
    QTRY_COMPARE(actions->rowCount(), 12);
    QCOMPARE(actions->selectedCount(), 10);
    // Only defaults are hidden: normal rows keep their existing selection.
    layout->toggleHidden("playlist:created:default");
    layout->toggleHidden("playlist:created:liked");
    QVERIFY(QMetaObject::invokeMethod(destinationDialog, "close"));
    QTRY_VERIFY(destinationDialog.isNull());
    actions->prepareTracks({track}, false);
    QTRY_VERIFY((destinationDialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
    QTRY_VERIFY(destinationDialog->property("opened").toBool());
    QCOMPARE(actions->rowCount(), 10);
    // A fresh layout owner reapplies persisted preference to the same catalog.
    session.preferences.sync();
    SettingsStore restoredPreferences(session.preferences.fileName());
    SidebarLayoutModel restoredLayout(restoredPreferences, nullptr);
    restoredLayout.setLibraryController(&session.accounts.library);
    QCOMPARE(actions->rowCount(), 10);
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 2);
    QTRY_COMPARE(actions->rowCount(), 0);
    QCOMPARE(actions->visibleTargets()->rowCount(), 0);
    QCOMPARE(actions->sectionCount(), 0);
    layout->restoreDefaults();
    QTRY_COMPARE(actions->rowCount(), 2);
    QCOMPARE(session.accounts.library.ownedPlaylists()->rowCount(), 2);
    QVERIFY(QMetaObject::invokeMethod(destinationDialog, "close"));
    QTRY_VERIFY(destinationDialog.isNull());
    UserPlaylistModelTestAccess::present(session.accounts.playlists, session.api, 12);
    actions->prepareTracks({track}, false);
    QTRY_VERIFY((destinationDialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
    QTRY_VERIFY(destinationDialog->property("opened").toBool());
    const auto destinationKeys = [&] {
        QStringList keys;
        for (int row = 0; row < actions->rowCount(); ++row) {
            const auto key = actions->index(row).data(keyRole).toString();
            if (key.startsWith("playlist/"))
                keys.append(key);
        }
        return keys;
    };
    const auto sidebarKeys = [&] {
        QStringList keys;
        auto *sidebar = session.accounts.library.ownedPlaylists();
        for (int row = 0; row < sidebar->rowCount(); ++row)
            keys.append("playlist/" +
                        sidebar->index(row, 0).data(UserPlaylistModel::CloudListIdRole).toString());
        return keys;
    };
    QCOMPARE(destinationKeys(), sidebarKeys());
    UserPlaylistModelTestAccess::setSortIndices(
        session.accounts.playlists, {50, 60, 30, 10, 10, 20, 70, 80, 90, 100, 110, 120});
    const QStringList reordered{"playlist/1", "playlist/2",  "playlist/4",  "playlist/5",
                                "playlist/6", "playlist/3",  "playlist/7",  "playlist/8",
                                "playlist/9", "playlist/10", "playlist/11", "playlist/12"};
    QTRY_COMPARE(destinationKeys(), reordered);
    QCOMPARE(sidebarKeys(), reordered);
    actions->setMultiple(true);
    actions->choose(5);
    QCOMPARE(actions->index(5).data(keyRole).toString(), QString("playlist/3"));
    QCOMPARE(actions->selectedCount(), 1);
    UserPlaylistModelTestAccess::setSortIndices(session.accounts.playlists,
                                                {50, 60, 5, 10, 10, 20, 70, 80, 90, 100, 110, 120});
    QTRY_COMPARE(destinationKeys(), sidebarKeys());
    QCOMPARE(actions->index(2).data(keyRole).toString(), QString("playlist/3"));
    QVERIFY(actions->index(2).data(selectedRole).toBool());
    QCOMPARE(actions->selectedCount(), 1);
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(destinationKeys(), sidebarKeys());
    QCOMPARE(destinationKeys().first(), QString("playlist/2"));
    layout->toggleHidden("playlist:created:default");
    QTRY_COMPARE(destinationKeys(), sidebarKeys());
    QCOMPARE(destinationKeys().first(), QString("playlist/1"));
    QVERIFY(QMetaObject::invokeMethod(destinationDialog, "close"));
    QTRY_VERIFY(destinationDialog.isNull());
    actions->prepareTracks({track});
    QTRY_VERIFY((destinationDialog = session.root->findChild<QObject *>("addToPlaylistDialog")));
    QTRY_VERIFY(destinationDialog->property("opened").toBool());
    QCOMPARE(destinationKeys(), sidebarKeys());
    QVERIFY(actions->index(0).data(keyRole).toString().startsWith("queue/"));
    QVERIFY(QMetaObject::invokeMethod(destinationDialog, "close"));
    QTRY_VERIFY(destinationDialog.isNull());
    QCOMPARE(warnings.size(), 0);
}
