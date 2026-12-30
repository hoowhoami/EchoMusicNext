#include "PluginRuntimeTest.h"
#include "PluginRuntimeTestFixture.h"
#include "EchoPluginLyrics.h"
#include "LyricExtensions.h"

namespace
{
EchoPluginContext *lyricsPlugin(Host &host, const QString &id, const QByteArray &body)
{
    const auto source = pluginPackage(
        host.temporary.path(), id, "export function activate(c){" + body + "}",
        {{"capabilities", QJsonArray{"lyrics", "unrestrictedNetwork"}},
         {"requires",
          QJsonObject{{"hostVersion", ">=0.1.0"},
                      {"sdkVersion", ">=1.0.0"},
                      {"features", QJsonArray{"lifecycle", "lyrics.resolvers", "lyrics.write"}}}}});
    host.runtime.importDirectory(source);
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000 &&
           host.runtime.state(host.runtime.installationForId(id)) != PluginRuntime::Active)
        QTest::qWait(1);
    return host.runtime.context(host.runtime.installationForId(id));
}
PlaybackTrack localLyricsTrack(Host &host, const QString &id)
{
    constexpr int rate = 8000;
    QByteArray wave;
    QDataStream data(&wave, QIODevice::WriteOnly);
    data.setByteOrder(QDataStream::LittleEndian);
    data.writeRawData("RIFF", 4);
    data << quint32(36 + rate * 40);
    data.writeRawData("WAVEfmt ", 8);
    data << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2)
         << quint16(2) << quint16(16);
    data.writeRawData("data", 4);
    data << quint32(rate * 40);
    wave.append(QByteArray(rate * 40, char(0)));
    const auto path = host.temporary.path() + '/' + id + ".wav";
    write(path, wave);
    PlaybackTrack track;
    track.id = id;
    track.localPath = path;
    track.durationMs = 20000;
    return track;
}
QString firstLine(LyricModel *model)
{
    return model->lineAt(0).value("lineText").toString();
}
int sourceRow(LyricSourceController *source, const QString &id)
{
    for (int i = 0; i < source->rowCount(); ++i)
        if (source->data(source->index(i), Qt::UserRole + 1).toString() == id)
            return i;
    return -1;
}
QVariantMap lyricDocument(const QString &text)
{
    return {{"format", "lrc"}, {"content", "[00:01]" + text}, {"source", "Writer"}};
}
} // namespace
void PluginRuntimeTest::lyricRomanizationSnapshotsUseBaseTiming()
{
    Host host;
    auto *scope = lyricsPlugin(host, "lyric-romanization", "");
    QVERIFY(scope);
    const QJsonObject document{
        {"offset_ms", 120},
        {"lines",
         QJsonArray{QJsonObject{
             {"text", "你好"},
             {"start_ms", 1000},
             {"duration_ms", 600},
             {"translation", "Hello"},
             {"romanization", "ni hao"},
             {"words",
              QJsonArray{
                  QJsonObject{{"text", "你"}, {"start_ms", 1000}, {"duration_ms", 200}},
                  QJsonObject{{"text", "好"}, {"start_ms", 1200}, {"duration_ms", 400}}}}}}}};
    QVERIFY(host.playback.lyrics()->replace(document));
    host.playback.lyrics()->setPosition(1300);
    host.engine.globalObject().setProperty("lyricContext", host.engine.newQObject(scope));
    const auto result = host.engine.evaluate(R"((function(){
      var s=lyricContext.lyrics.snapshot, line=s.lines[0], r=line.romanizationWords;
      try{r[0].start_ms=9999;}catch(e){}
      return Array.isArray(r)&&r.length===2&&r[0].text==='ni'&&r[1].text==='hao'&&
        r[0].start_ms===1000&&r[1].start_ms===1200&&r[1].duration_ms===400&&
        line.startMs===1120&&s.offsetMs===120&&!('translationWords' in line)&&
        lyricContext.player.lyricSnapshot().lines===s.lines&&
        s.currentLine.romanizationWords[0].start_ms===1000;
    })())");
    QVERIFY2(!result.isError(), qPrintable(result.toString()));
    QVERIFY(result.toBool());
    auto *lease = scope->lyrics()->onSnapshot("romanization", host.engine.evaluate(R"((function(s){
      lyricContext.ui.setState({text:s.lines[0].romanizationWords[1].text});
    }))"));
    QVERIFY(lease);
    QTRY_COMPARE(scope->ui()->state().value("text").toString(), "hao");
    scope->beginRetire();
    QVERIFY(scope->lyrics()->snapshot().property("lines").isUndefined());
}
void PluginRuntimeTest::lyricSnapshotsShareDocumentsAcrossLineChanges()
{
    Host host;
    auto *scope = lyricsPlugin(host, "lyric-snapshot-cache", "");
    QVERIFY(scope);
    QJsonArray lines;
    for (int i = 0; i < 1000; ++i)
        lines.append(QJsonObject{
            {"text", QString("line %1").arg(i)},
            {"start_ms", i * 100},
            {"duration_ms", 100},
            {"words", QJsonArray{QJsonObject{
                          {"text", "word"}, {"start_ms", i * 100}, {"duration_ms", 100}}}}});
    QJsonObject document{{"lines", lines}, {"offset_ms", 0}};
    QVERIFY(host.playback.lyrics()->replace(document));
    host.engine.globalObject().setProperty("legacyLyrics", host.engine.newQObject(scope->lyrics()));
    host.engine.globalObject().setProperty("legacyPlayer", host.engine.newQObject(scope->player()));
    const auto firstLegacy = host.engine.evaluate("legacyLyrics.snapshot");
    QVERIFY2(!firstLegacy.isError(), qPrintable(firstLegacy.toString()));
    const auto firstLines = firstLegacy.property("lines");
    QVERIFY2(firstLines.isObject(), qPrintable(firstLegacy.toString()));
    QVERIFY(host.engine.evaluate("Array.isArray(legacyLyrics.snapshot.lines)").toBool());
    QCOMPARE(firstLines.property("length").toInt(), 1000);
    const auto firstWord = firstLines.property(0).property("words").property(0);
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 100; ++i) {
        host.playback.lyrics()->setPosition(i * 100);
        const auto legacy = host.engine.evaluate("legacyLyrics.snapshot");
        const auto player = host.engine.evaluate("legacyPlayer.lyricSnapshot()");
        QCOMPARE(legacy.property("currentIndex").toInt(), i);
        QCOMPARE(player.property("currentIndex").toInt(), i);
        QVERIFY(legacy.property("lines").strictlyEquals(firstLines));
        QVERIFY(player.property("lines").strictlyEquals(firstLines));
        QVERIFY(legacy.property("lines").property(0).property("words").property(0).strictlyEquals(
            firstWord));
        QCoreApplication::processEvents();
    }
    const auto legacyProjectionMs = timer.elapsed();
    // Mutations through either old entry must not poison the shared document.
    const auto legacyMutation = host.engine.evaluate(R"((function(){
      var v=legacyLyrics.snapshot, p=legacyPlayer.lyricSnapshot(), caught=0;
      try{v.lines.push({});}catch(e){++caught;}
      try{p.lines[0].words[0].text='changed';}catch(e){}
      try{Array.prototype.push.call(p.lines,{});}catch(e){++caught;}
      try{delete v.lines[0];}catch(e){}
      v.currentIndex=-999;
      return caught===2 && legacyLyrics.snapshot.currentIndex===99 &&
        p.lines.length===1000 && v.lines[0].lineText==='line 0' &&
        p.lines[0].words[0].text==='word';
    })())");
    QVERIFY2(!legacyMutation.isError(), qPrintable(legacyMutation.toString()));
    QVERIFY(legacyMutation.toBool());
    host.engine.collectGarbage();
    host.engine.evaluate(R"(
      var cachedLyricCalls=0,cachedLyricReuses=0,cachedLyricDocuments=0,cachedLyricLast=null,cachedLyricFirst=null;
      var cachedLyricImmutable=true,cachedLyricIndex=-1;
    )");
    auto *lease = scope->lyrics()->onSnapshot("cache", host.engine.evaluate(R"((function(v){
      ++cachedLyricCalls;
      if(cachedLyricLast===v.lines)++cachedLyricReuses;else ++cachedLyricDocuments;
      cachedLyricLast=v.lines;if(!cachedLyricFirst)cachedLyricFirst=v.lines;
      cachedLyricImmutable=cachedLyricImmutable&&Array.isArray(v.lines)&&Array.isArray(v.lines[0].words);
      cachedLyricIndex=v.currentIndex;
    }))"));
    QVERIFY(lease);
    const auto global = host.engine.globalObject();
    QTRY_COMPARE(global.property("cachedLyricCalls").toInt(), 1);
    timer.restart();
    for (int i = 100; i < 200; ++i) {
        host.playback.lyrics()->setPosition(i * 100);
        QCoreApplication::processEvents();
        QCOMPARE(global.property("cachedLyricIndex").toInt(), i);
    }
    const auto subscriptionMs = timer.elapsed();
    QCOMPARE(global.property("cachedLyricDocuments").toInt(), 1);
    QVERIFY(global.property("cachedLyricReuses").toInt() >= 100);
    QVERIFY(global.property("cachedLyricImmutable").toBool());
    const auto mutation = host.engine.evaluate(R"((function(){
      var before=cachedLyricLast.length,caught=false;
      try{cachedLyricLast.push({});}catch(e){caught=true;}
      try{cachedLyricLast[0].lineText='changed';}catch(e){}
      try{cachedLyricLast[0].words[0].text='changed';}catch(e){}
      try{Array.prototype.push.call(cachedLyricLast,{});}catch(e){}
      try{delete cachedLyricLast[0];}catch(e){}
      return JSON.stringify({before:before,after:cachedLyricLast.length,caught:caught});
    })())");
    qInfo() << "Read-only document mutation check:" << mutation.toString();
    const auto mutationResult = QJsonDocument::fromJson(mutation.toString().toUtf8()).object();
    QCOMPARE(mutationResult.value("before").toInt(), 1000);
    QCOMPARE(mutationResult.value("after").toInt(), 1000);
    QVERIFY(mutationResult.value("caught").toBool());
    QCOMPARE(global.property("cachedLyricLast").property(0).property("lineText").toString(),
             "line 0");
    QCOMPARE(global.property("cachedLyricLast")
                 .property(0)
                 .property("words")
                 .property(0)
                 .property("text")
                 .toString(),
             "word");
    qInfo() << "100 line changes / 1000 rows, cached legacy reads ms:" << legacyProjectionMs
            << "leased projection ms:" << subscriptionMs;
    host.playback.lyrics()->setFilter(true, "^line 0$");
    QTRY_COMPARE(global.property("cachedLyricDocuments").toInt(), 2);
    QVERIFY(global.property("cachedLyricLast").property(0).property("filtered").toBool());
    QVERIFY(!global.property("cachedLyricFirst").property(0).property("filtered").toBool());
    const auto filteredLegacy = host.engine.evaluate("legacyLyrics.snapshot").property("lines");
    QVERIFY(!filteredLegacy.strictlyEquals(firstLines));
    QVERIFY(filteredLegacy.property(0).property("filtered").toBool());
    QVERIFY(!firstLines.property(0).property("filtered").toBool());
    document["offset_ms"] = 125;
    QVERIFY(host.playback.lyrics()->replace(document));
    QTRY_COMPARE(global.property("cachedLyricDocuments").toInt(), 3);
    QCOMPARE(global.property("cachedLyricLast").property(0).property("startMs").toInt(), 125);
    const auto offsetLegacy =
        host.engine.evaluate("legacyPlayer.lyricSnapshot()").property("lines");
    QVERIFY(!offsetLegacy.strictlyEquals(filteredLegacy));
    QCOMPARE(offsetLegacy.property(0).property("startMs").toInt(), 125);
    QCOMPARE(firstLines.property(0).property("startMs").toInt(), 0);
    lease->dispose();
    const auto calls = global.property("cachedLyricCalls").toInt();
    host.playback.lyrics()->setPosition(1000);
    QTest::qWait(10);
    QCOMPARE(global.property("cachedLyricCalls").toInt(), calls);
    auto *reopened = scope->lyrics()->onSnapshot("cache", host.engine.evaluate(R"((function(v){
      cachedLyricImmutable=cachedLyricImmutable&&v.lines!==cachedLyricLast;
      ++cachedLyricCalls;
    }))"));
    QVERIFY(reopened);
    QTRY_VERIFY(global.property("cachedLyricCalls").toInt() > calls);
    QVERIFY(global.property("cachedLyricImmutable").toBool());
    auto replacement = document;
    auto replacementLines = lines;
    auto replacementFirst = replacementLines[0].toObject();
    replacementFirst["text"] = "replacement";
    replacementLines[0] = replacementFirst;
    replacement["lines"] = replacementLines;
    QVERIFY(host.playback.lyrics()->replace(replacement));
    const auto replaced = scope->player()->lyricSnapshot().property("lines");
    QVERIFY(!replaced.strictlyEquals(offsetLegacy));
    QCOMPARE(replaced.property(0).property("lineText").toString(), "replacement");
    QCOMPARE(firstLines.property(0).property("lineText").toString(), "line 0");
    host.playback.lyrics()->clear();
    QCOMPARE(scope->lyrics()->snapshot().property("lines").property("length").toInt(), 0);
    QVERIFY(host.playback.lyrics()->replace(document));
    const auto beforeRetirement = scope->lyrics()->snapshot().property("lines");
    scope->beginRetire();
    QVERIFY(scope->lyrics()->snapshot().property("lines").isUndefined());
    QVERIFY(scope->player()->lyricSnapshot().property("lines").isUndefined());
    host.engine.collectGarbage();
    QCOMPARE(beforeRetirement.property("length").toInt(), 1000);
    QCOMPARE(firstLines.property(0).property("lineText").toString(), "line 0");
}
void PluginRuntimeTest::lyricResolversFormatsAndManualPriority()
{
    Host host;
    auto *scope = lyricsPlugin(host, "lyric-formats", R"(
      c.ui.setState({format:'lrc',calls:0});
      c.lyrics.registerResolver('main',{order:10,match:function(v){return Promise.resolve(true);},resolve:function(v){
        var f=c.ui.state.format;c.ui.setState({format:f,calls:c.ui.state.calls+1});
        return {format:f,source:'Plugin lyrics',content:f==='lrc'?'[offset:125]\n[00:01]LRC':f==='krc'?'[1000,1000]<0,500,0>K<500,500,0>RC':'[1000,1000](1000,500,0)Y(1500,500,0)RC',translation:'[00:01]Translated',romanization:'[00:01]Romanized'};
      }});
    )");
    QVERIFY(scope);
    auto *source = host.playback.lyricSource();
    QAbstractItemModelTester rows(source, QAbstractItemModelTester::FailureReportingMode::QtTest);
    const auto track = localLyricsTrack(host, "one");
    host.playback.playTracks({track}, 0, "Lyrics", "queue:manual");
    QTRY_VERIFY_WITH_TIMEOUT(host.playback.playing(), 15000);
    host.playback.ensureLyrics();
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "LRC");
    QCOMPARE(source->currentId(), "plugin/lyric-formats/main");
    QCOMPARE(scope->lyrics()->snapshot().property("source").toString(), "Plugin lyrics");
    QVERIFY(host.playback.lyrics()->hasTranslation());
    QVERIFY(host.playback.lyrics()->hasRomanization());
    for (const auto &format : {"krc", "yrc"}) {
        scope->ui()->setState({{"format", format}, {"calls", 0}});
        source->reload();
        QTRY_COMPARE(firstLine(host.playback.lyrics()), QString(format).toUpper());
        const auto words = host.playback.lyrics()->lineAt(0).value("words").toList();
        QCOMPARE(words.size(), 2);
        QCOMPARE(words[1].toMap().value("start_ms").toInt(), 1500);
    }
    // Existing source/preview model carries the resolver result; applying it
    // persists a manual preference that both reload and writes must respect.
    source->select(sourceRow(source, "plugin/lyric-formats/main"));
    QTRY_COMPARE(firstLine(source->preview()), "YRC");
    source->applySelected();
    QVERIFY(source->manual());
    auto *blocked = scope->lyrics()->write(scope->player()->revision(), lyricDocument("Override"));
    auto root = host.engine.newQObject(blocked);
    QCOMPARE(blocked->state(), EchoPluginOperation::Failed);
    QCOMPARE(blocked->errorCode(), "ManualSelection");
    source->updateEmbedded(track.stableKey(), "Local", "Artist",
                           {{"scrollable", true},
                            {"offset_ms", 0},
                            {"lines", QJsonArray{QJsonObject{{"text", "Embedded"},
                                                             {"start_ms", 1000},
                                                             {"duration_ms", 1000},
                                                             {"words", QJsonArray{}}}}}});
    QVERIFY(sourceRow(source, "embedded") >= 0);
    source->select(sourceRow(source, "embedded"));
    QCOMPARE(firstLine(source->preview()), "Embedded");
    source->applySelected();
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "Embedded");
    const auto calls = scope->ui()->state().value("calls").toInt();
    source->reload();
    QCOMPARE(scope->ui()->state().value("calls").toInt(), calls);
    QCOMPARE(firstLine(host.playback.lyrics()), "Embedded");
    source->restoreAuto();
    QTRY_VERIFY(!source->manual());
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "YRC");
}
void PluginRuntimeTest::lyricWritesLayersCancellationAndRetirement()
{
    Host host;
    auto *base = lyricsPlugin(host, "lyric-base",
                              "c.lyrics.registerResolver('main',{resolve:function(){return "
                              "{format:'lrc',content:'[00:01]Base'};}});");
    auto *one = lyricsPlugin(host, "lyric-one", "");
    auto *two = lyricsPlugin(host, "lyric-two", "");
    QVERIFY(base && one && two);
    const auto track = localLyricsTrack(host, "one");
    host.playback.playTracks({track}, 0, "Lyrics", "queue:manual");
    QTRY_VERIFY_WITH_TIMEOUT(host.playback.playing(), 15000);
    host.playback.ensureLyrics();
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "Base");
    QList<QJSValue> roots;
    const auto keep = [&](EchoPluginOperation *op) {
        roots.append(host.engine.newQObject(op));
        return op;
    };
    host.engine.evaluate("var lyricSnapshotCount=0;");
    auto *watch = one->lyrics()->onSnapshot(
        "watch", host.engine.evaluate("(function(){++lyricSnapshotCount;})"));
    QVERIFY(watch);
    QTRY_VERIFY(host.engine.globalObject().property("lyricSnapshotCount").toInt() > 0);
    auto revision = one->player()->revision();
    auto *op = keep(one->lyrics()->write(revision, lyricDocument("One")));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    // A retained result must have no playback listener left to disconnect.
    QVERIFY(!disconnect(&host.playback, &PlaybackService::changed, op, nullptr));
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "One");
    QTRY_VERIFY(host.engine.globalObject().property("lyricSnapshotCount").toInt() > 1);
    watch->dispose();
    const auto deliveries = host.engine.globalObject().property("lyricSnapshotCount").toInt();
    op = keep(two->lyrics()->write(revision, lyricDocument("Two")));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(firstLine(host.playback.lyrics()), "Two");
    QTest::qWait(1);
    QCOMPARE(host.engine.globalObject().property("lyricSnapshotCount").toInt(), deliveries);
    op = keep(two->lyrics()->write(revision, {{"format", "yrc"}, {"content", "invalid"}}));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Failed);
    QCOMPARE(op->errorCode(), "InvalidLyrics");
    QVERIFY(!disconnect(&host.playback, &PlaybackService::changed, op, nullptr));
    QCOMPARE(firstLine(host.playback.lyrics()), "Two");
    op = keep(two->lyrics()->clear(revision));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(firstLine(host.playback.lyrics()), "One");
    op = keep(two->lyrics()->write(revision, {{"format", "lrc"}, {"content", ""}}));
    QTRY_COMPARE(op->state(), EchoPluginOperation::Succeeded);
    QCOMPARE(host.playback.lyrics()->rowCount(), 0);
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("lyric-two"), false));
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "One");
    // Stop retains the displayed lyrics and their owner, so disabling a writer
    // after Stop still restores the accepted resolver result.
    host.playback.stop();
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("lyric-one"), false));
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "Base");
    revision = base->player()->revision();
    op = keep(base->lyrics()->write(revision, lyricDocument("Late")));
    const auto next = localLyricsTrack(host, "two");
    host.playback.playTracks({next}, 0, "Lyrics", "queue:manual");
    QTRY_COMPARE(op->state(), EchoPluginOperation::Canceled);
    QVERIFY(!disconnect(&host.playback, &PlaybackService::changed, op, nullptr));
    op = keep(base->lyrics()->write(revision, lyricDocument("Stale")));
    QCOMPARE(op->errorCode(), "StaleTrack");
    host.playback.ensureLyrics();
    QTRY_COMPARE(firstLine(host.playback.lyrics()), "Base");
    // Both the production lyric model and snapshot must lose provider content
    // on retirement, without keeping a dangling copy in the playback service.
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("lyric-base"), false));
    QTRY_VERIFY(firstLine(host.playback.lyrics()) != "Base");
}
void PluginRuntimeTest::lyricResolverCancellationAbortsLinkedTransport()
{
    Host host;
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QList<QPointer<QTcpSocket>> sockets;
    connect(&server, &QTcpServer::newConnection, &server,
            [&] { sockets.append(server.nextPendingConnection()); });
    const auto url = QString("http://127.0.0.1:%1/pending").arg(server.serverPort());
    auto *scope = lyricsPlugin(
        host, "lyric-cancel",
        "c.lyrics.registerResolver('io',{resolve:function(v){var op=c.net.request({url:'" +
            url.toUtf8() +
            "'});v.request.track(op);v.request.canceledChanged.connect(function(){c.ui.setState({"
            "canceled:op.state===4,invalidated:v.request.canceled});});return new "
            "Promise(function(){});}});");
    QVERIFY(scope);
    auto *source = host.playback.lyricSource();
    PlaybackTrack track;
    track.id = "one";
    source->load(track);
    QTRY_COMPARE(sockets.size(), 1);
    track.id = "two";
    source->load(track);
    QTRY_VERIFY(scope->ui()->state().value("canceled").toBool());
    QTRY_VERIFY(scope->ui()->state().value("invalidated").toBool());
    QTRY_COMPARE(sockets[0]->state(), QAbstractSocket::UnconnectedState);
    QTRY_COMPARE(sockets.size(), 2);
    QVERIFY(QMetaObject::invokeMethod(&host.api, "sessionChanged", Q_ARG(quint64, 1)));
    QTRY_COMPARE(sockets[1]->state(), QAbstractSocket::UnconnectedState);
    track.id = "three";
    source->load(track);
    QTRY_COMPARE(sockets.size(), 3);
    QVERIFY(host.runtime.setEnabled(host.runtime.installationForId("lyric-cancel"), false));
    QTRY_COMPARE(sockets[2]->state(), QAbstractSocket::UnconnectedState);
    QTRY_VERIFY(!source->loading());
    for (auto socket : sockets)
        if (socket)
            socket->deleteLater();
}
void PluginRuntimeTest::lyricResolverErrorsContinueAndLateResultsAreDiscarded()
{
    Host host;
    auto *scope = lyricsPlugin(host, "lyric-errors", R"(
      c.lyrics.registerResolver('throws',{order:0,resolve:function(){throw new Error('bad');}});
      c.lyrics.registerResolver('invalid',{order:1,resolve:function(){return {format:'yrc',content:'bad'};}});
      c.lyrics.registerResolver('never',{order:2,resolve:function(){return new Promise(function(){});}});
      c.lyrics.registerResolver('good',{order:3,resolve:function(v){return {format:'lrc',content:'[00:01]'+v.track.id};}});
    )");
    QVERIFY(scope);
    QSignalSpy errors(scope, &EchoPluginContext::callbackFailed);
    auto *source = host.playback.lyricSource();
    PlaybackTrack track;
    track.id = "one";
    source->load(track);
    QTRY_COMPARE_WITH_TIMEOUT(source->currentId(), "plugin/lyric-errors/good", 7000);
    QCOMPARE(firstLine(source->preview()), "one");
    QVERIFY(errors.size() >= 3);
    auto *lease = scope->lyrics()->registerResolver(
        "late", host.engine.evaluate("({order:-1,resolve:function(v){return new "
                                     "Promise(function(resolve){pendingLyric=resolve;});}})"));
    QVERIFY(lease);
    QTRY_VERIFY(host.engine.globalObject().property("pendingLyric").isCallable());
    source->clear();
    host.engine.evaluate(
        "if(typeof pendingLyric==='function') pendingLyric({format:'lrc',content:'[00:01]Late'});");
    QTest::qWait(30);
    QCOMPARE(source->currentId(), QString());
    QCOMPARE(source->preview()->rowCount(), 0);
    QCOMPARE(source->rowCount(), 0);
}
