#include "DohProtocol.h"
#include "TestDohServer.h"
#include "DohResolver.h"
#include "NetworkTransport.h"
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QScopeGuard>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtEndian>
#include <QtTest>

using namespace EchoMusic;

// Record which providers were scheduled before any I/O and keep all traffic local.
class RoutedDohNetwork final : public QNetworkAccessManager
{
public:
    QStringList hosts;
    QUrl local;
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request,
                                 QIODevice *data) override
    {
        hosts.append(request.url().host());
        auto routed = request;
        routed.setUrl(local);
        return QNetworkAccessManager::createRequest(op, routed, data);
    }
};

class DohTest final : public QObject
{
    Q_OBJECT
private slots:
    void protocolBindsQuestionAndRejectsMalformedResponses()
    {
        const auto query = DohProtocol::query("Example.COM.", 1, 123);
        QVERIFY(!query.isEmpty());
        auto good = answer(query);
        QCOMPARE(DohProtocol::parse(good, query).addresses,
                 QList<QHostAddress>{QHostAddress::LocalHost});
        QCOMPARE(DohProtocol::parse(answer(query, 3), query).ttlSeconds, quint32(15));
        QVERIFY(DohProtocol::parse(answer(query, 3), query).error.isEmpty());
        QVERIFY(!DohProtocol::parse(answer(query, 2), query).error.isEmpty());
        for (int mutation = 0; mutation < 8; ++mutation) {
            auto invalid = good;
            switch (mutation) {
            case 0:
                invalid[0] ^= 1;
                break;
            case 1:
                invalid[2] = char(1);
                break;
            case 2:
                invalid[2] = char(0x83);
                break;
            case 3:
                invalid[13] = 'x';
                break;
            case 4:
                invalid[5] = char(2);
                break;
            case 5:
                invalid.chop(1);
                break;
            case 6:
                invalid.append('x');
                break;
            case 7:
                invalid[12] = char(0xc0);
                invalid[13] = char(12);
                break;
            }
            QVERIFY2(!DohProtocol::parse(invalid, query).error.isEmpty(),
                     qPrintable(QString::number(mutation)));
        }
        auto unrelated = good;
        unrelated.replace(query.size(), 2,
                          DohProtocol::query("unrelated.invalid", 1, 0).mid(12).chopped(4));
        QVERIFY(DohProtocol::parse(unrelated, query).addresses.isEmpty());
        const auto v6 = DohProtocol::query("example.com", 28, 7);
        QCOMPARE(DohProtocol::parse(answer(v6), v6).addresses,
                 QList<QHostAddress>{QHostAddress::LocalHostIPv6});
        QVERIFY(DohProtocol::query(QString(64, 'a') + ".invalid", 1, 0).isEmpty());
        QCOMPARE(DohProtocol::normalizedHost("[::1]"), QString("::1"));
    }
    void cnameAddressesMustBelongToTheQuestion()
    {
        const auto query = DohProtocol::query("example.com", 1, 12);
        auto bytes = answer(query, 0, 60, true);
        bytes[7] = 2;
        const auto alias = DohProtocol::query("alias.example.com", 1, 0).mid(12).chopped(4);
        bytes += QByteArray::fromHex("c00c000500010000001e");
        append16(bytes, quint16(alias.size()));
        bytes += alias;
        bytes += alias + QByteArray::fromHex("000100010000003c00047f000001");
        const auto result = DohProtocol::parse(bytes, query);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.addresses, QList<QHostAddress>{QHostAddress::LocalHost});
        QCOMPARE(result.ttlSeconds, quint32(30));
    }
    void httpsServiceBindingIsBoundToTheOrigin()
    {
        const auto query = DohProtocol::query("stats.example", DohProtocol::Https, 42);
        QCOMPARE(query.right(4), QByteArray::fromHex("00410001"));
        const auto config = testEchList();
        const auto good =
            httpsAnswer(query, config, QByteArray::fromHex("00010000010006026833026832"));
        const auto result = DohProtocol::parse(good, query);
        QCOMPARE(result.echConfig, config);
        QVERIFY(result.addresses.isEmpty());
        QCOMPARE(result.ttlSeconds, 60U);
        const auto explicitHttp = httpsAnswer(
            query, config, QByteArray::fromHex("0001000001000908687474702f312e3100020000"));
        QCOMPARE(DohProtocol::parse(explicitHttp, query).echConfig, config);
        const auto h2Only =
            httpsAnswer(query, config, QByteArray::fromHex("0001000001000302683200020000"));
        QVERIFY(DohProtocol::parse(h2Only, query).echConfig.isEmpty());
        const auto compressed = httpsAnswer(query, config, QByteArray::fromHex("0001c00c"));
        QVERIFY(!DohProtocol::parse(compressed, query).error.isEmpty());
        auto unrelated = good;
        unrelated.replace(query.size(), 2, QByteArray::fromHex("0362616400"));
        QVERIFY(DohProtocol::parse(unrelated, query).echConfig.isEmpty());
        for (const auto &prefix : {"000000", "00010362616400", "0001000003000201bb0004000000040000",
                                   "000100000300020050", "00010000000002000900090000",
                                   "00010000050000", "00010000020000", "0001000001000105"}) {
            const auto bytes = httpsAnswer(query, config, QByteArray::fromHex(prefix));
            QVERIFY2(DohProtocol::parse(bytes, query).echConfig.isEmpty(), prefix);
        }
        auto bad = config;
        bad[1] ^= 1;
        QVERIFY(!DohProtocol::parse(httpsAnswer(query, bad), query).error.isEmpty());
        bad = config;
        bad[5] ^= 1;
        QVERIFY(!DohProtocol::parse(httpsAnswer(query, bad), query).error.isEmpty());
        QVERIFY(!DohProtocol::parse(good.chopped(1), query).error.isEmpty());
        auto cname = answer(query, 0, 0, true);
        cname[7] = 2;
        const auto alias = DohProtocol::query("alias.example", 1, 0).mid(12).chopped(4);
        cname += QByteArray::fromHex("c00c000500010000000a");
        append16(cname, quint16(alias.size()));
        cname += alias + alias + good.mid(query.size() + 2);
        const auto chained = DohProtocol::parse(cname, query);
        QCOMPARE(chained.echConfig, config);
        QCOMPARE(chained.ttlSeconds, 10U);
    }

    void systemEchRacesProvidersWithoutSwitchingAddressDns()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh server;
        QVERIFY(server.start());
        RoutedDohNetwork network;
        network.local = server.url();
        network.setProxy(QNetworkProxy::NoProxy);
        DohResolver resolver(network);
        const QStringList providers{"dns.alidns.com", "doh.pub", "cloudflare-dns.com"};
        int completed = 0;
        DohProtocol::Answer last;
        const auto done = [&](auto result) {
            last = result;
            ++completed;
        };
        server.respond = [&](const QByteArray &q) {
            if (q.right(4) != QByteArray::fromHex("00410001"))
                return QByteArray();
            if (server.requests == 1)
                return answer(q, 0, 30, true);
            if (server.requests == 2)
                return httpsAnswer(q, QByteArray::fromHex("0005ffff000100"));
            return httpsAnswer(q, testEchList());
        };
        resolver.lookupEch("stats.example", this, done);
        resolver.lookupEch("stats.example", this, done);
        QCOMPARE(network.hosts, providers);
        QTRY_COMPARE(completed, 2);
        QCOMPARE(last.echConfig, testEchList());
        const auto winner = last.echProvider;
        QVERIFY(winner == "alidns" || winner == "dnspod" || winner == "cloudflare");
        QVERIFY(!last.fromCache);
        QCOMPARE(server.requests, 3);
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 3);
        QCOMPARE(last.echProvider, winner);
        QVERIFY(last.fromCache);
        QCOMPARE(network.hosts, providers);

        // Neither all errors nor a mixture of empty and unusable replies can
        // poison the next attempt. The first valid response cancels slow peers.
        server.respond = [&](const QByteArray &q) {
            return server.requests == 4 ? answer(q, 0, 30, true) : answer(q, 2);
        };
        resolver.lookupEch("stats.example", this, done, true);
        QTRY_COMPARE(completed, 4);
        QVERIFY(!last.error.isEmpty());
        QVERIFY(last.echConfig.isEmpty());
        QVERIFY(last.echProvider.isEmpty());
        QVERIFY(!last.fromCache);
        QCOMPARE(server.requests, 6);
        int cancelled = 0;
        connect(&network, &QNetworkAccessManager::finished, &network, [&](QNetworkReply *reply) {
            if (reply->error() == QNetworkReply::OperationCanceledError)
                ++cancelled;
        });
        server.respond = [&](const QByteArray &q) {
            server.hold = true;
            return httpsAnswer(q, testEchList());
        };
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE_WITH_TIMEOUT(completed, 5, 2000);
        QCOMPARE(last.echConfig, testEchList());
        QCOMPARE(network.hosts, providers + providers + providers);
        QCOMPARE(cancelled, 2);
        network.hosts.clear();
        server.hold = false;
        server.respond = [](const auto &q) { return answer(q, 0, 30, true); };
        resolver.lookupEch("stats.example", this, done, true);
        QTRY_COMPARE(completed, 6);
        QVERIFY(last.error.isEmpty());
        QVERIFY(last.echConfig.isEmpty());
        QCOMPARE(network.hosts, providers);
        network.hosts.clear();
        NetworkConfiguration config;
        config.dohProvider = "google";
        resolver.configureEndpoints(config.dohEndpoints());
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 7);
        QCOMPARE(network.hosts, QStringList({"8.8.8.8", "dns.google", "8.8.4.4"}));
        network.hosts.clear();
        resolver.configure(QUrl("https://custom.example/dns-query"));
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 8);
        QCOMPARE(network.hosts, QStringList{"custom.example"});
        server.respond = [](const auto &q) { return httpsAnswer(q, testEchList()); };
        resolver.lookupEch("stats.example", this, done, true);
        QTRY_COMPARE(completed, 9);
        QCOMPARE(last.echProvider, "custom");
        resolver.configureEndpoints(config.dohEndpoints(), config.dohProvider);
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 10);
        QCOMPARE(last.echProvider, "google");
        QVERIFY(!last.fromCache);
    }
    void echQueriesUseIndependentCacheAndCoalesce()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh server;
        QVERIFY(server.start());
        server.respond = [](const auto &query) {
            return query.right(4) == QByteArray::fromHex("00410001")
                       ? httpsAnswer(query, testEchList())
                       : answer(query);
        };
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        DohResolver resolver(network);
        resolver.configure(server.url());
        int completed = 0;
        const auto done = [&](const DohProtocol::Answer &result) {
            QCOMPARE(result.echConfig, testEchList());
            ++completed;
        };
        resolver.lookupEch("stats.example", this, done);
        resolver.lookupEch("STATS.example.", this, done);
        resolver.lookup("stats.example", this, [&](const auto &result) {
            QCOMPARE(result.addresses.size(), 2);
            QVERIFY(result.echConfig.isEmpty());
            ++completed;
        });
        QTRY_COMPARE(completed, 3);
        QCOMPARE(server.requests, 3);
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 4);
        QCOMPARE(server.requests, 3);
        resolver.lookupEch("stats.example", this, done, true);
        resolver.lookupEch("stats.example", this, done, true);
        QTRY_COMPARE(completed, 6);
        QCOMPARE(server.requests, 4);
        resolver.clear();
        resolver.lookupEch("stats.example", this, done);
        QTRY_COMPARE(completed, 7);
        QCOMPARE(server.requests, 5);
        server.hold = true;
        auto *ticket = resolver.lookupEch("stats.example", this, done, true);
        QTRY_COMPARE(server.requests, 6);
        delete ticket;
        resolver.clear();
        QCOMPARE(completed, 7);
    }
    void resolverCoalescesCachesAndCancelsWithoutFallback()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh server;
        QVERIFY(server.start());
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        DohResolver resolver(network);
        resolver.configure(server.url());
        int completed = 0;
        DohProtocol::Answer last;
        const auto done = [&](auto result) {
            last = result;
            ++completed;
        };
        resolver.lookup("only-doh.invalid", this, done);
        resolver.lookup("only-doh.invalid", this, done);
        QTRY_COMPARE(completed, 2);
        QVERIFY2(last.error.isEmpty(), qPrintable(last.error));
        QCOMPARE(last.addresses.size(), 2);
        QCOMPARE(server.requests, 2);
        resolver.lookup("only-doh.invalid", this, done);
        QTRY_COMPARE(completed, 3);
        QCOMPARE(server.requests, 2);
        server.respond = [](const auto &q) { return answer(q, 3); };
        resolver.lookup("missing.invalid", this, done);
        QTRY_COMPARE(completed, 4);
        QVERIFY(last.addresses.isEmpty() && last.error.isEmpty());
        resolver.lookup("missing.invalid", this, done);
        QTRY_COMPARE(completed, 5);
        QCOMPARE(server.requests, 4);
        server.respond = [](const auto &q) { return answer(q, 2); };
        resolver.lookup("failure.invalid", this, done);
        QTRY_COMPARE(completed, 6);
        QVERIFY(!last.error.isEmpty());
        resolver.lookup("failure.invalid", this, done);
        QTRY_COMPARE(completed, 7);
        QCOMPARE(server.requests, 8);
        server.hold = true;
        auto *ticket = resolver.lookup("cancel.invalid", this, done);
        QTRY_COMPARE(server.requests, 10);
        delete ticket;
        QTest::qWait(30);
        QCOMPARE(completed, 7);
        resolver.lookup("stale.invalid", this, done);
        QTRY_COMPARE(server.requests, 12);
        resolver.clear();
        QTRY_COMPARE(completed, 8);
        QVERIFY(last.addresses.isEmpty() && !last.error.isEmpty());
        server.hold = false;
        server.respond = [](const auto &q) { return answer(q, 0, 0); };
        resolver.lookup("zero-ttl.invalid", this, done);
        QTRY_COMPARE(completed, 9);
        resolver.lookup("zero-ttl.invalid", this, done);
        QTRY_COMPARE(completed, 10);
        QCOMPARE(server.requests, 16);
        resolver.lookup("localhost", this, done);
        QTRY_COMPARE(completed, 11);
        QCOMPARE(server.requests, 16);
    }
    void redundantAddressesAndLocalNames()
    {
        const auto saved = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(saved); });
        trustTestAuthority();
        LocalDoh slow, fast;
        QVERIFY(slow.start() && fast.start());
        slow.hold = true;
        QNetworkAccessManager manager;
        manager.setProxy(QNetworkProxy::NoProxy);
        DohResolver resolver(manager);
        resolver.configureEndpoints({slow.url(), fast.url()});
        int count = 0;
        resolver.lookup("racing.invalid", this, [&](const auto &answer) {
            QCOMPARE(answer.addresses.size(), 2);
            ++count;
        });
        QTRY_COMPARE_WITH_TIMEOUT(count, 1, 3000);
        QCOMPARE(slow.requests, 2);
        QCOMPARE(fast.requests, 2);
        for (auto name : {"printer", "nas.lan", "router.home.arpa", "test.local", "in.corp"})
            QVERIFY(DohResolver::privateHost(name));
        QVERIFY(!DohResolver::privateHost("notlocal.example"));
        QVERIFY(!DohResolver::privateHost("nas.lan.example"));
    }
    void resolverEnforcesBodyBudgetAndTotalDeadline()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh server;
        QVERIFY(server.start());
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy::NoProxy);
        DohResolver resolver(network);
        resolver.configure(server.url());
        int completed = 0;
        DohProtocol::Answer last;
        server.respond = [](const auto &) { return QByteArray(65537, 'x'); };
        resolver.lookup("large.invalid", this, [&](auto result) {
            last = result;
            ++completed;
        });
        QTRY_COMPARE(completed, 1);
        QVERIFY(last.addresses.isEmpty());
        QVERIFY(last.error.contains(QStringLiteral("过大")));
        server.hold = true;
        QElapsedTimer elapsed;
        elapsed.start();
        resolver.lookup("timeout.invalid", this, [&](auto result) {
            last = result;
            ++completed;
        });
        QTRY_COMPARE_WITH_TIMEOUT(completed, 2, 7000);
        QVERIFY(last.addresses.isEmpty());
        QVERIFY(last.error.contains(QStringLiteral("超时")));
        QVERIFY(elapsed.elapsed() >= 4500 && elapsed.elapsed() < 7000);
    }
    void dohRequestsHonorProxyAndNeverBypassItsFailure()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh dns;
        QVERIFY(dns.start());
        QTcpServer proxy;
        proxy.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        QByteArray requests;
        QObject observation;
        connect(&proxy, &QTcpServer::newConnection, &observation, [&] {
            auto *socket = proxy.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, &observation, [&, socket] {
                requests += socket->readAll();
                socket->write(
                    "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
        NetworkTransport transport;
        NetworkConfiguration config;
        config.mode = NetworkConfiguration::Mode::FixedServers;
        config.proxyRules = QString("http://127.0.0.1:%1").arg(proxy.serverPort());
        config.bypassRules = "<-loopback>";
        config.dohProvider = "custom";
        config.dohCustomUrl = dns.url().toString();
        transport.apply(config, {});
        int completed = 0;
        QString failure;
        transport.lookupHost("only-doh.invalid", this, [&](auto addresses, const auto &error) {
            QVERIFY(addresses.isEmpty());
            failure = error;
            ++completed;
        });
        QTRY_COMPARE(completed, 1);
        QVERIFY(!failure.isEmpty());
        QVERIFY(
            requests.contains("CONNECT 127.0.0.1:" + QByteArray::number(dns.server.serverPort())));
        QCOMPARE(dns.requests, 0);
        config.mode = NetworkConfiguration::Mode::Direct;
        transport.apply(config, {});
        transport.lookupHost("only-doh.invalid", this, [&](auto addresses, const auto &error) {
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(addresses.size(), 2);
            ++completed;
        });
        QTRY_COMPARE(completed, 2);
        QCOMPARE(dns.requests, 2);
    }
    void unifiedHttpAndNativeLookupUseTheSamePolicy()
    {
        const auto original = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&] { QSslConfiguration::setDefaultConfiguration(original); });
        trustTestAuthority();
        LocalDoh server;
        QVERIFY(server.start());
        QTcpServer origin;
        origin.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(origin.listen(QHostAddress::LocalHost));
        QByteArray received;
        connect(&origin, &QTcpServer::newConnection, &origin, [&] {
            auto *socket = origin.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                received += socket->readAll();
                if (received.contains("\r\n\r\n")) {
                    socket->write(
                        "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                    socket->disconnectFromHost();
                }
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        });
        NetworkTransport transport;
        NetworkConfiguration config;
        QCOMPARE(config.dohProvider, QString("system"));
        config.dohProvider = "custom";
        config.dohCustomUrl = server.url().toString();
        transport.apply(config, {});
        QNetworkAccessManager client;
        client.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1",
                                      quint16(transport.endpoint().port())));
        auto *reply = client.get(QNetworkRequest(
            QUrl(QString("http://only-doh.invalid:%1/a").arg(origin.serverPort()))));
        QSignalSpy finished(reply, &QNetworkReply::finished);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(reply->error(), QNetworkReply::NoError);
        QCOMPARE(reply->readAll(), QByteArray("ok"));
        QVERIFY(received.contains("Host: only-doh.invalid:"));
        QCOMPARE(server.requests, 2);
        int lookups = 0;
        transport.lookupHost("native.invalid", this, [&](auto addresses, const auto &error) {
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(addresses.size(), 2);
            ++lookups;
        });
        QTRY_COMPARE(lookups, 1);
        QCOMPARE(server.requests, 4);
        config.dohProvider = "system";
        transport.apply(config, {});
        transport.lookupHost("127.0.0.1", this, [&](auto addresses, const auto &) {
            QCOMPARE(addresses, QList<QHostAddress>{QHostAddress::LocalHost});
            ++lookups;
        });
        QTRY_COMPARE(lookups, 2);
        QCOMPARE(server.requests, 4);
    }
};
QTEST_GUILESS_MAIN(DohTest)
#include "DohTest.moc"
