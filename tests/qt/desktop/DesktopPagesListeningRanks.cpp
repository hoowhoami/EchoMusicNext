#include "DesktopPagesTest.h"
#include "DesktopPagesTestFixture.h"
#include "ListeningRankService.h"

namespace EchoMusic
{
class ListeningRankTestAccess
{
public:
    static quint64 pending(ListeningRankService &s)
    {
        return s.m_buckets[s.m_category].request;
    }
    static quint64 request(ListeningRankService &s, ApiClient &api, int page = 1)
    {
        auto &b = s.m_buckets[s.m_category];
        s.cancel(b);
        s.m_revision = api.sessionRevision();
        b.requestedPage = page;
        b.token =
            b.publication.begin(api.sessionRevision(), QString::number(s.m_category), b.loaded)
                .token;
        return b.request = api.capabilities();
    }
    static void complete(ListeningRankService &s, quint64 id, const QJsonObject &value)
    {
        s.succeeded(id, QJsonDocument(value).toJson(QJsonDocument::Compact));
        s.m_api.cancel(id);
    }
    static void fail(ListeningRankService &s, quint64 id)
    {
        s.failed(id, R"({"kind":"transport","message":"榜单读取失败","code":503})");
        s.m_api.cancel(id);
    }
};
} // namespace EchoMusic
namespace
{
// Canonical business inputs exercise Qt state/presentation. Raw response mapping
// is independently checked against the six real account captures in Rust.
QJsonObject rankDomain(int account, int scope, int page = 1)
{
    QJsonArray entries;
    for (int i = 0; i < 30; ++i) {
        entries.append(QJsonObject{
            {"user_id", 910000 + i},
            {"rank", (page - 1) * 30 + i + 1},
            {"nickname", i == 0 ? "听歌的每一天 Music" : QString("音乐爱好者 %1").arg(i + 1)},
            {"avatar_url", ""},
            {"listening_speed", i % 2 ? 1.5 : 2.},
            {"points", 82344 - i * 900},
            {"membership", QJsonObject{{"user_type_code", 16}, {"annual_type_code", 21}}}});
    }
    return {{"user_id", account == 1 ? 900001 : 900002},
            {"grade", account == 1 ? 15 : 6},
            {"listening_speed", account == 1 ? 2. : 1.5},
            {"current_points", account == 1 ? 1637254 : 27611},
            {"grade_points", account == 1 ? 1200000 : 20000},
            {"next_grade_points", account == 1 ? 1800000 : 30000},
            {"next_grade", account == 1 ? 16 : 7},
            {"remaining_minutes", account == 1 ? 81373 : 1592},
            {"listening_minutes", account == 1 ? 834175 : 24810},
            {"registered_at", account == 1 ? "2015-02-01 11:51:06" : "2025-03-25 09:19:49"},
            {"province_name", account == 1 ? "江苏省" : "四川省"},
            {"city_name", account == 1 ? "南京市" : "成都市"},
            {"rank", account == 1 && scope != 2 ? QJsonValue(scope == 3 ? 12 : 6)
                                                : QJsonValue(QJsonValue::Null)},
            {"rank_percent", account == 1 ? 1 : 3},
            {"period_points", 73276},
            {"next_update", 0},
            {"total", scope == 2 ? 1000 : 100},
            {"entries", entries},
            {"speed_tiers", QJsonObject{{"p0", 1.}, {"p1", 1.5}, {"p2", 2.}, {"p3", 2.5}}}};
}
} // namespace
void DesktopPagesTest::accountListeningRanksRejectLatePages()
{
    ApiClient api(DeviceIdentity::temporary());
    AccountService accountService(api);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900001)));
    auto &s = *accountService.listeningRank();
    QAbstractItemModelTester tester(s.entries(),
                                    QAbstractItemModelTester::FailureReportingMode::QtTest);
    QCOMPARE(s.entries()->count(), 0);
    QVERIFY(!s.loaded());
    QVERIFY(!s.loading());
    auto id = ListeningRankTestAccess::request(s, api);
    ListeningRankTestAccess::complete(s, id, rankDomain(1, 2));
    QCOMPARE(s.entries()->count(), 30);
    QCOMPARE(s.page(), 1);
    QVERIFY(s.hasNext());
    QCOMPARE(s.ownRank(), QStringLiteral("TOP 1%"));
    QCOMPARE(s.growth().value("level").toString(), QStringLiteral("Lv.15"));
    QCOMPARE(s.growth().value("speed").toString(), QStringLiteral("2×"));
    QVERIFY(qAbs(s.growth().value("progress").toDouble() - 437254. / 600000) < 1e-6);
    id = ListeningRankTestAccess::request(s, api, 2);
    ListeningRankTestAccess::fail(s, id);
    QCOMPARE(s.entries()->count(), 30);
    QCOMPARE(s.page(), 1);
    QVERIFY(s.error().contains(QStringLiteral("榜单读取失败")));
    id = ListeningRankTestAccess::request(s, api, 2);
    ListeningRankTestAccess::complete(s, id, rankDomain(1, 2, 2));
    QCOMPARE(s.page(), 2);
    QCOMPARE(s.entries()->count(), 30);
    QCOMPARE(
        s.entries()->data(s.entries()->index(0), Qt::UserRole + 1).toMap().value("rank").toString(),
        QStringLiteral("31"));
    const auto late = ListeningRankTestAccess::request(s, api, 3);
    s.deactivate();
    QVERIFY(!s.loading());
    ListeningRankTestAccess::complete(s, late, rankDomain(1, 2, 3));
    QCOMPARE(s.page(), 2);
    s.selectCategory(1);
    QVERIFY(!s.loaded());
    QCOMPARE(s.entries()->count(), 0);
    id = ListeningRankTestAccess::request(s, api);
    ListeningRankTestAccess::complete(s, id, rankDomain(1, 3));
    QCOMPARE(s.ownRank(), QStringLiteral("第 12 名"));
    const auto old = ListeningRankTestAccess::request(s, api, 2);
    QVERIFY(AccountServiceTestAccess::adopt(accountService, account(900002)));
    QCOMPARE(s.entries()->count(), 0);
    QVERIFY(!s.loaded());
    QCOMPARE(s.growth().value("level").toString(), QStringLiteral("—"));
    ListeningRankTestAccess::complete(s, old, rankDomain(1, 3));
    QCOMPARE(s.entries()->count(), 0);
    id = ListeningRankTestAccess::request(s, api);
    ListeningRankTestAccess::complete(s, id, rankDomain(2, 2));
    QCOMPARE(s.growth().value("level").toString(), QStringLiteral("Lv.6"));
    QCOMPARE(s.growth().value("speed").toString(), QStringLiteral("1.5×"));
    QCOMPARE(s.labels().at(1), QStringLiteral("四川省月榜"));
    auto sparse = rankDomain(2, 2);
    sparse["grade"] = QJsonValue::Null;
    sparse["current_points"] = QJsonValue::Null;
    sparse["listening_speed"] = QJsonValue::Null;
    sparse["remaining_minutes"] = QJsonValue::Null;
    id = ListeningRankTestAccess::request(s, api);
    ListeningRankTestAccess::complete(s, id, sparse);
    QVERIFY(!s.growth().value("known").toBool());
    QVERIFY(!s.growth().value("progressKnown").toBool());
    QVERIFY(s.growth().value("speed").toString().isEmpty());
    api.shutdown();
}
void DesktopPagesTest::profileListeningRanksAreScopedAndVirtualized()
{
    Session session;
    QSignalSpy warnings(&session.engine, &QQmlEngine::warnings);
    QVERIFY(session.create());
    session.window->resize(1150, 850);
    QVERIFY(Test::prepareNativeInput(session.window));
    QVERIFY(AccountServiceTestAccess::adopt(session.accounts.account, account(900001)));
    const auto profile =
        AccountServiceTestAccess::profileRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, profile,
        R"({"id":900001,"nickname":"听歌的每一天","biography":"在音乐里，收藏每一天。","ip_location":"江苏","grade":5,"identity":{"business":true}})");
    const auto vip = AccountServiceTestAccess::vipRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(
        session.accounts.account, vip,
        R"({"user_type_code":29,"vip_type_code":6,"annual_type_code":13,"super_expires_at":"2028-01-06T00:00:00","deluxe_expires_at":"2030-01-02T00:00:00","products":[{"business":"concept","product":"svip","active":true,"paid":true,"year_code":0,"expires_at":"2029-04-09T01:57:58"},{"business":"concept","product":"tvip","active":true,"paid":true,"year_code":0,"expires_at":"2030-05-20T07:57:58"}]})");
    const auto identity =
        AccountServiceTestAccess::identityRequest(session.accounts.account, session.api);
    AccountServiceTestAccess::complete(session.accounts.account, identity,
                                       R"({"student_status":1,"tags":["摇滚","旅行"]})");
    auto &s = *session.accounts.account.listeningRank();
    auto id = ListeningRankTestAccess::request(s, session.api);
    ListeningRankTestAccess::complete(s, id, rankDomain(1, 2));
    session.router.invalidateAccount();
    session.router.navigate("profile");
    QTRY_VERIFY(visual(session.window->contentItem(), "profileGrowthDetails"));
    auto *profilePage = visual(session.window->contentItem(), "profilePage");
    QVERIFY(profilePage);
    QVERIFY(!profilePage->findChild<QObject *>("profileGradeDialog"));
    const auto captures = qEnvironmentVariable("ECHO_LISTENING_RANK_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    for (const auto mode : {ThemeStore::Light, ThemeStore::Dark}) {
        session.theme.setMode(mode);
        for (const bool zoomed : {false, true}) {
            session.window->resize(zoomed ? 800 : 1150, 850);
            session.shell.resetZoom();
            if (zoomed)
                for (int i = 0; i < 5; ++i)
                    session.shell.zoomIn();
            QVERIFY(session.clickItem("profileGrowthDetails"));
            QPointer<QObject> dialog;
            QTRY_VERIFY((dialog = profilePage->findChild<QObject *>("profileGradeDialog")) &&
                        dialog->property("opened").toBool());
            QQuickItem *list = nullptr;
            QTRY_VERIFY(
                (list = visual(session.window->contentItem(), "profileListeningRankList")) &&
                list->height() > 0);
            QTRY_VERIFY(visual(session.window->contentItem(), "profileConceptGrade"));
            QCOMPARE(visual(session.window->contentItem(), "profileConceptGrade")
                         ->property("text")
                         .toString(),
                     QStringLiteral("Lv.15"));
            QCOMPARE(visual(session.window->contentItem(), "profileConceptSpeed")
                         ->property("text")
                         .toString(),
                     QStringLiteral("2× 加速中"));
            QTRY_VERIFY(visualAll(list, "profileListeningRankRow").size() > 0);
            QVERIFY(visualAll(list, "profileListeningRankRow").size() < 20);
            if (!captures.isEmpty()) {
                QTest::qWait(200);
                QVERIFY(session.window->grabWindow().save(
                    captures + QString("/concept-%1-%2.png")
                                   .arg(mode == ThemeStore::Light ? "light" : "dark")
                                   .arg(zoomed ? "125" : "100")));
            }
            for (int category : {1, 2, 0}) {
                auto *tabs = visual(session.window->contentItem(), "profileListeningRankTabs");
                QVERIFY(tabs);
                QVERIFY(QMetaObject::invokeMethod(tabs, "picked", Q_ARG(int, category)));
                id = ListeningRankTestAccess::pending(s);
                if (id)
                    ListeningRankTestAccess::complete(s, id, rankDomain(1, category + 2));
                QCOMPARE(s.category(), category);
                QCOMPARE(s.entries()->count(), 30);
                if (category == 1 && !captures.isEmpty()) {
                    QTest::qWait(100);
                    QVERIFY(session.window->grabWindow().save(
                        captures + QString("/province-%1-%2.png")
                                       .arg(mode == ThemeStore::Light ? "light" : "dark")
                                       .arg(zoomed ? "125" : "100")));
                }
            }
            QVERIFY(session.clickItem("profileListeningRankNext"));
            id = ListeningRankTestAccess::pending(s);
            QVERIFY(id);
            ListeningRankTestAccess::complete(s, id, rankDomain(1, 2, 2));
            QCOMPARE(s.page(), 2);
            QCOMPARE(s.entries()->count(), 30);
            QTRY_COMPARE(visual(session.window->contentItem(), "profileListeningRankPage")
                             ->property("text")
                             .toString(),
                         QStringLiteral("2"));
            QVERIFY(session.clickItem("profileListeningRankPrevious"));
            id = ListeningRankTestAccess::pending(s);
            QVERIFY(id);
            ListeningRankTestAccess::complete(s, id, rankDomain(1, 2));
            QCOMPARE(s.page(), 1);
            QTRY_COMPARE(visual(session.window->contentItem(), "profileListeningRankPage")
                             ->property("text")
                             .toString(),
                         QStringLiteral("1"));
            QVERIFY(!visual(session.window->contentItem(), "profileGradeSections"));
            QVERIFY(!visual(session.window->contentItem(), "profileMembershipGrowthScore"));
            list->setProperty(
                "contentY", qMax(0., list->property("contentHeight").toDouble() - list->height()));
            QTest::qWait(50);
            QVERIFY2(visualAll(list, "profileListeningRankRow").size() < 20,
                     qPrintable(QString("delegates=%1 viewport=%2 content=%3")
                                    .arg(visualAll(list, "profileListeningRankRow").size())
                                    .arg(list->height())
                                    .arg(list->property("contentHeight").toDouble())));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(dialog.isNull());
            QVERIFY(!ListeningRankTestAccess::pending(s));
            QTRY_VERIFY(!visual(session.window->contentItem(), "profileListeningRankList"));
            QVERIFY(session.clickItem("profileMembershipGrowthTag"));
            QPointer<QObject> growthDialog;
            QTRY_VERIFY((growthDialog =
                             profilePage->findChild<QObject *>("profileMembershipGrowthDialog")) &&
                        growthDialog->property("opened").toBool());
            QTRY_VERIFY(visual(session.window->contentItem(), "profileMembershipGrowthScore"));
            QVERIFY(!visual(session.window->contentItem(), "profileListeningRankList"));
            QVERIFY(!visual(session.window->contentItem(), "profileGradeCard"));
            QVERIFY(!ListeningRankTestAccess::pending(s));
            QVERIFY(QMetaObject::invokeMethod(growthDialog, "close"));
            QTRY_VERIFY(growthDialog.isNull());
        }
    }
    QCOMPARE(warnings.size(), 0);
}

void DesktopPagesTest::profileMembershipPaymentUsesBatchAndRejectsLateResults()
{
    Session session;
    QVERIFY(session.create());
    auto &owner = session.accounts.account;
    QVERIFY(AccountServiceTestAccess::adopt(owner, account(900001)));
    auto primary = AccountServiceTestAccess::vipRequest(owner, session.api);
    auto batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    const QByteArray member =
        R"({"products":[{"business":"concept","product":"svip","active":true,"paid":true,"year_code":0}]})";
    const QByteArray paid =
        R"([{"user_id":"900001","products":[{"business":"concept","product":"svip","active":true,"paid":true}]}])";
    AccountServiceTestAccess::complete(owner, batch, paid);
    QVERIFY(owner.profileLoading());
    AccountServiceTestAccess::complete(owner, primary, member);
    QCOMPARE(owner.conceptMembershipStatus(), QStringLiteral("付费会员 · 非年费"));
    const auto label = [&owner] {
        for (const auto &entry : owner.memberships())
            if (entry.toMap().value("kind") == "concept")
                return entry.toMap().value("paidLabel").toString();
        return QString();
    };
    QCOMPARE(label(), QStringLiteral("付费会员"));
    batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    AccountServiceTestAccess::failBusiness(owner, batch);
    QCOMPARE(label(), QStringLiteral("付费会员"));
    batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    QVERIFY(AccountServiceTestAccess::adopt(owner, account(900002)));
    AccountServiceTestAccess::complete(owner, batch, paid);
    primary = AccountServiceTestAccess::vipRequest(owner, session.api);
    AccountServiceTestAccess::complete(owner, primary, member);
    QVERIFY(label().isEmpty());
    QCOMPARE(owner.conceptMembershipStatus(), QStringLiteral("已开通"));
    batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    AccountServiceTestAccess::complete(owner, batch, paid);
    QVERIFY(label().isEmpty());
    batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    AccountServiceTestAccess::complete(
        owner, batch,
        R"([{"user_id":"900002","products":[{"business":"concept","product":"svip","active":true,"paid":false}]}])");
    QCOMPARE(label(), QStringLiteral("试用 / 赠送"));
    QCOMPARE(owner.conceptMembershipStatus(), QStringLiteral("试用 / 赠送会员"));
    // Adopting identical credentials still retires old reads and payment data.
    batch = AccountServiceTestAccess::businessRequest(owner, session.api);
    QVERIFY(AccountServiceTestAccess::adopt(owner, account(900002)));
    AccountServiceTestAccess::complete(owner, batch, paid);
    primary = AccountServiceTestAccess::vipRequest(owner, session.api);
    AccountServiceTestAccess::complete(owner, primary, member);
    QVERIFY(label().isEmpty());
}

void DesktopPagesTest::liveProfileMembershipPaymentThroughBatch()
{
    if (qEnvironmentVariable("ECHO_LIVE_PROFILE_MEMBERSHIPS") != "1")
        QSKIP("Explicit read-only saved-account membership verification only");
    const std::string input((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
    const auto identities = QJsonDocument::fromJson(QByteArray::fromStdString(input)).array();
    QCOMPARE(identities.size(), 2);
    int index = 0;
    for (const auto &value : identities) {
        const auto identity = value.toObject();
        DeviceIdentity device;
        device.mid = identity.value("mid").toString();
        device.dfid = identity.value("dfid").toString();
        ApiClient api(device);
        AccountService owner(api);
        QVERIFY(AccountServiceTestAccess::adopt(
            owner, QJsonDocument(QJsonObject{{"user_id", identity.value("userid")},
                                             {"token", identity.value("token")}})
                       .toJson()));
        owner.loadProfileOnce();
        QTRY_VERIFY_WITH_TIMEOUT(!owner.profileLoading(), 30000);
        QString conceptLabel, music;
        for (const auto &entry : owner.memberships()) {
            const auto member = entry.toMap();
            if (member.value("kind") == "concept")
                conceptLabel = member.value("paidLabel").toString();
            else if (member.value("kind") == "music")
                music = member.value("paidLabel").toString();
        }
        QCOMPARE(conceptLabel,
                 index == 0 ? QStringLiteral("付费会员") : QStringLiteral("试用 / 赠送"));
        QCOMPARE(music, QStringLiteral("试用 / 赠送"));
        qInfo().noquote() << "live profile account" << index + 1 << "concept" << conceptLabel
                          << "music" << music;
        api.shutdown();
        ++index;
    }
}

void DesktopPagesTest::liveListeningRanksThroughQtService()
{
    if (qEnvironmentVariable("ECHO_LIVE_LISTENING_RANK") != "1")
        QSKIP("Explicit read-only saved-account rank sampling only");
    const std::string input((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
    const auto identities = QJsonDocument::fromJson(QByteArray::fromStdString(input)).array();
    QVERIFY(!identities.isEmpty());
    int index = 0;
    for (const auto &value : identities) {
        const auto identity = value.toObject();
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
                                                      {"nickname", ""},
                                                      {"avatar_url", ""}})
                                .toJson()));
        auto &ranks = *accountService.listeningRank();
        ranks.activate();
        for (int scope : {0, 1, 2}) {
            ranks.selectCategory(scope);
            QTRY_VERIFY_WITH_TIMEOUT(!ranks.loading(), 30000);
            QVERIFY2(ranks.error().isEmpty(), qPrintable(ranks.error()));
            QVERIFY(ranks.loaded());
            QCOMPARE(ranks.entries()->count(), 30);
            QVERIFY(ranks.growth().value("known").toBool());
            qInfo().noquote() << "live account" << index + 1 << "scope" << scope + 2
                              << ranks.growth().value("level").toString()
                              << ranks.growth().value("speed").toString() << ranks.ownRank();
            if (scope == 0) {
                ranks.nextPage();
                QTRY_VERIFY_WITH_TIMEOUT(!ranks.loading(), 30000);
                QVERIFY2(ranks.error().isEmpty(), qPrintable(ranks.error()));
                QCOMPARE(ranks.page(), 2);
                QCOMPARE(ranks.entries()->count(), 30);
                QCOMPARE(ranks.entries()
                             ->data(ranks.entries()->index(0), Qt::UserRole + 1)
                             .toMap()
                             .value("rank")
                             .toString(),
                         QStringLiteral("31"));
            }
        }
        ranks.deactivate();
        api.shutdown();
        ++index;
    }
}
