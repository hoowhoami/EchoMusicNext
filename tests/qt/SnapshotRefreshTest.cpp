#include "SnapshotRefresh.h"
#include <QtTest>
#include <memory>
using namespace EchoMusic;
class SnapshotRefreshTest : public QObject
{
    Q_OBJECT
    static SnapshotRefresh::Result publish(SnapshotRefresh &refresh, quint64 token,
                                           const QStringList &rows, bool complete,
                                           QStringList &visible,
                                           std::optional<quint64> version = {})
    {
        return refresh.publish(
            token, rows, complete, version, [](const QString &id) { return id; },
            [&](QStringList result) { visible = std::move(result); });
    }
private slots:
    void coldPrefixesAndCachedAtomicReplacement()
    {
        SnapshotRefresh refresh;
        QStringList visible;
        auto start = refresh.begin(1, "playlist:a", false);
        QVERIFY(start.clear);
        QCOMPARE(publish(refresh, start.token, {"a"}, false, visible, 1),
                 SnapshotRefresh::Result::Published);
        QCOMPARE(visible, QStringList{"a"});
        publish(refresh, start.token, {"a", "b"}, true, visible, 1);
        start = refresh.begin(1, "playlist:a", true);
        QVERIFY(!start.clear);
        QCOMPARE(publish(refresh, start.token, {"c"}, false, visible, 2),
                 SnapshotRefresh::Result::Retained);
        QCOMPARE(visible, (QStringList{"a", "b"}));
        publish(refresh, start.token, {"c", "b"}, true, visible, 2);
        QCOMPARE(visible, (QStringList{"c", "b"}));
        QVERIFY(!refresh.active());
        QCOMPARE(publish(refresh, start.token, {"late"}, true, visible, 2),
                 SnapshotRefresh::Result::Ignored);
    }
    void lazyLoadedExtentsKeepAckObservationsUntilFullEof()
    {
        SnapshotRefresh refresh;
        auto start = refresh.begin(1, "videos", false);
        QStringList visible;
        refresh.remove({"a"});
        start = refresh.begin(1, "videos", true);
        auto accept = [&](QStringList rows, bool eof) {
            return refresh.publish(
                start.token, rows, true, {}, [](const auto &id) { return id; },
                [&](auto rows) { visible = rows; }, eof);
        };
        QCOMPARE(accept({"a", "b"}, false), SnapshotRefresh::Result::Published);
        QCOMPARE(visible, QStringList{"b"});
        QVERIFY(refresh.accepts(start.token));
        QCOMPARE(accept({"b", "c"}, true), SnapshotRefresh::Result::Published);
        QVERIFY(!refresh.allows("a")); // It was returned in an earlier page.
        start = refresh.begin(1, "videos", true);
        accept({"b", "c"}, true); // A new full read really observes absence.
        QVERIFY(refresh.allows("a"));
    }
    void aggregateValuesShareAdmissionWithoutBypassingMemberDeletes()
    {
        SnapshotRefresh refresh;
        auto start = refresh.begin(1, "groups", false);
        int commits = 0;
        refresh.publishValue(start.token, true, {}, [&] { ++commits; });
        start = refresh.begin(1, "groups", true);
        QCOMPARE(refresh.publishValue(start.token, false, {}, [&] { ++commits; }),
                 SnapshotRefresh::Result::Retained);
        QCOMPARE(commits, 1);
        refresh.publishValue(start.token, true, {}, [&] {
            QVERIFY(refresh.isCurrent(start.token));
            ++commits;
        });
        refresh.remove({"member"});
        start = refresh.begin(1, "groups", true);
        QCOMPARE(refresh.publishValue(start.token, true, {}, [&] { ++commits; }),
                 SnapshotRefresh::Result::Ignored);
        QCOMPARE(commits, 2);
        refresh.cancel();
        QVERIFY(!refresh.isCurrent(start.token));
    }
    void failureAndAccountResourceOrQueryChanges()
    {
        SnapshotRefresh refresh;
        QStringList visible{"accepted"};
        auto first = refresh.begin(1, "search:song:old", false);
        refresh.cancel();
        QCOMPARE(publish(refresh, first.token, {"late"}, true, visible),
                 SnapshotRefresh::Result::Ignored);
        QCOMPARE(visible, QStringList{"accepted"});
        const auto next = refresh.begin(1, "search:song:new", true);
        QVERIFY(next.clear);
        QVERIFY(!refresh.retaining());
        const auto account = refresh.begin(2, "search:song:new", true);
        QVERIFY(account.clear);
        QCOMPARE(publish(refresh, next.token, {"private-old"}, true, visible),
                 SnapshotRefresh::Result::Ignored);
        publish(refresh, account.token, {}, true, visible);
        QVERIFY(visible.isEmpty());
    }
    void deletionSurvivesOldPagesFailureAndReadback()
    {
        SnapshotRefresh refresh;
        QStringList visible;
        auto start = refresh.begin(1, "playlist:a", false);
        publish(refresh, start.token, {"a", "b"}, true, visible, 7);
        start = refresh.begin(1, "playlist:a", true);
        refresh.remove({"a"});
        visible.removeAll("a"); // The canonical model applies the ACK immediately.
        refresh.confirmRemovalVersion(8);
        QCOMPARE(publish(refresh, start.token, {"a", "b"}, true, visible, 7),
                 SnapshotRefresh::Result::Outdated);
        QCOMPARE(visible, QStringList{"b"});
        refresh.cancel();
        start = refresh.begin(1, "playlist:a", true);
        publish(refresh, start.token, {"a", "b", "c"}, true, visible, 8);
        QCOMPARE(visible, (QStringList{"b", "c"}));
        start = refresh.begin(1, "playlist:a", true);
        publish(refresh, start.token, {"a", "b", "c"}, true, visible, 9);
        QCOMPARE(visible, (QStringList{"a", "b", "c"})); // A genuinely newer add.
    }
    void unknownRevisionNeedsFreshAbsenceOrConfirmedAdd()
    {
        SnapshotRefresh refresh;
        QStringList visible;
        auto start = refresh.begin(1, "source", false);
        refresh.remove({"a"});
        publish(refresh, start.token, {"a", "b"}, true, visible);
        QCOMPARE(visible, QStringList{"b"});
        start = refresh.begin(1, "source", true);
        publish(refresh, start.token, {"b"}, true, visible);
        QVERIFY(refresh.allows("a"));
        refresh.remove({"a"});
        refresh.restore({"a"});
        QVERIFY(refresh.allows("a"));
        const auto other = refresh.begin(1, "other-playlist", true);
        QVERIFY(other.clear);
        QVERIFY(refresh.allows("a"));
    }
    void prefilteredSqlRowsDoNotRetireDeletionGuards()
    {
        SnapshotRefresh refresh;
        QStringList visible;
        auto start = refresh.begin(1, "source", false);
        refresh.remove({"a"}, 8);
        start = refresh.begin(1, "source", true);
        QVERIFY(!refresh.admit("a", 8));
        publish(refresh, start.token, {"b"}, true, visible, 8);
        QVERIFY(!refresh.allows("a", 8));
        start = refresh.begin(1, "source", true);
        publish(refresh, start.token, {"a", "b"}, true, visible, 8);
        QCOMPARE(visible, QStringList{"b"});
    }
    void emptyRefreshRemovesAllAndNewerSnapshotCannotRegress()
    {
        SnapshotRefresh refresh;
        QStringList visible;
        auto start = refresh.begin(1, "source", false);
        publish(refresh, start.token, {"a"}, true, visible, 9);
        start = refresh.begin(1, "source", true);
        publish(refresh, start.token, {}, true, visible, 10);
        QVERIFY(visible.isEmpty());
        start = refresh.begin(1, "source", true);
        QCOMPARE(publish(refresh, start.token, {"a"}, true, visible, 9),
                 SnapshotRefresh::Result::Outdated);
        QVERIFY(visible.isEmpty());
    }
    void commitCanStartAnotherScopeOrDestroyOwner()
    {
        SnapshotRefresh refresh;
        const auto token = refresh.begin(1, "source", false).token;
        refresh.publish(
            token, QStringList{"a"}, true, {}, [](const auto &id) { return id; },
            [&](auto) { refresh.begin(2, "other", false); });
        QVERIFY(refresh.sameScope(2, "other"));
        QVERIFY(!refresh.accepts(token));
        auto dying = std::make_unique<SnapshotRefresh>();
        const auto doomed = dying->begin(1, "source", false).token;
        dying->publish(
            doomed, QStringList{"a"}, true, {}, [](const auto &id) { return id; },
            [&](auto) { dying.reset(); });
        QVERIFY(!dying);
    }
};
QTEST_GUILESS_MAIN(SnapshotRefreshTest)
#include "SnapshotRefreshTest.moc"
