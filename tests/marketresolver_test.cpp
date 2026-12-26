#include "marketresolver.h"

#include "testnetwork.h"
#include <QSignalSpy>
#include <QTest>

class MarketResolverTest : public QObject
{
    Q_OBJECT

private slots:
    void eventAndSelection();
    void explicitSelectionMustNotChange();
    void directMarketAndFallback();
    void invalidLinks();
    void badResponses();
    void cancellationIgnoresLateReplies();
};

namespace {
const QByteArray eventBody = R"({
    "title": "Forecast",
    "markets": [
        {"slug":"closed", "closed":true, "outcomes":["Yes","No"], "clobTokenIds":["1","2"]},
        {"slug":"first", "id":"45", "question":"First?",
         "outcomes":"[\"Up\",\"Down\"]", "clobTokenIds":"[\"123\",\"456\"]",
         "orderPriceMinTickSize":0.001},
        {"slug":"other", "question":"Other?", "id":"46", "version":"v2",
         "outcomes":["Home","Away"], "clobTokenIds":["1","2"],
         "positionIds":["651150819117105875331414918119047680898421632356043490229292782433651916800",
                        "651150819117105875331414918119047680898421632356043490229292782433651916801"]}
    ]
})";
} // namespace

void MarketResolverTest::eventAndSelection()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy ok(&resolver, &MarketResolver::resolved);
    resolver.resolve(" https://www.polymarket.com/ru/event/forecast/other/?tid=123#comments ");
    QVERIFY(network.last);
    QCOMPARE(network.last->url(), QUrl("https://gamma-api.polymarket.com/events/slug/forecast"));
    network.last->finish(200, eventBody);
    QCOMPARE(ok.count(), 1);
    const auto args = ok.takeFirst();
    QCOMPARE(args[0].toString(), "Forecast");
    QCOMPARE(args[2].toInt(), 1);
    const auto markets = args[1].value<QList<MarketInfo>>();
    QCOMPARE(markets.size(), 2);
    QCOMPARE(markets[0].question, "First?");
    QCOMPARE(markets[0].outcomes, QStringList({"Up", "Down"}));
    QCOMPARE(markets[0].tokenIds, QStringList({"123", "456"}));
    QCOMPARE(markets[0].tickSize, "0.001");
    QCOMPARE(markets[1].outcomes, QStringList({"Home", "Away"}));
    QCOMPARE(markets[1].tokenIds[1],
        "651150819117105875331414918119047680898421632356043490229292782433651916801");
    resolver.resolve("polymarket.com/event/forecast?marketId=46");
    network.last->finish(200, eventBody);
    QCOMPARE(ok.count(), 1);
    QCOMPARE(ok.takeFirst()[2].toInt(), 1);
    resolver.resolve("polymarket.com/event/forecast");
    network.last->finish(200, eventBody);
    QCOMPARE(ok.count(), 1);
    QCOMPARE(ok.takeFirst()[2].toInt(), 0);
}

void MarketResolverTest::explicitSelectionMustNotChange()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy ok(&resolver, &MarketResolver::resolved);
    QSignalSpy failed(&resolver, &MarketResolver::failed);
    for (auto slug : {"closed", "unknown"}) {
        resolver.resolve(QString("polymarket.com/event/forecast/") + slug);
        network.last->finish(200, eventBody);
    }
    QCOMPARE(failed.count(), 2);
    QCOMPARE(ok.count(), 0);
}

void MarketResolverTest::directMarketAndFallback()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy ok(&resolver, &MarketResolver::resolved);
    for (auto route : {"event", "market"}) {
        resolver.resolve(QString("polymarket.com/%1/some-market").arg(route));
        if (network.last->url().path().startsWith("/events/"))
            network.last->finish(404);
        QCOMPARE(network.last->url(), QUrl("https://gamma-api.polymarket.com/markets/slug/some-market"));
        network.last->finish(200, R"({"question":"When?", "slug":"some-market",
            "version":"v1", "outcomes":["Yes","No"], "clobTokenIds":["11","22"],
            "positionIds":["33","44"]})");
        QCOMPARE(ok.count(), 1);
        const auto args = ok.takeFirst();
        QCOMPARE(args[0].toString(), "When?");
        QCOMPARE(args[1].value<QList<MarketInfo>>().first().tokenIds, QStringList({"11","22"}));
    }
}

void MarketResolverTest::invalidLinks()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy failed(&resolver, &MarketResolver::failed);
    for (auto link : {"", "https://polymarket.com", "https://polymarket.com.evil.test/event/abc",
                      "polymarket.com/event/../bad", "file:///event/example", "polymarket.com/profile/x"}) {
        resolver.resolve(link);
        QCOMPARE(failed.count(), 1);
        failed.clear();
        QVERIFY(!network.last);
    }
}

void MarketResolverTest::badResponses()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy failed(&resolver, &MarketResolver::failed);
    QSignalSpy ok(&resolver, &MarketResolver::resolved);
    for (auto body : {"not json", "{}", R"({"closed":true})",
                      R"({"outcomes":["A","B"], "clobTokenIds":["12"]})",
                      R"({"outcomes":["A","B"], "clobTokenIds":[123,456]})",
                      R"({"outcomes":["A","B"], "clobTokenIds":["12","34"], "enableOrderBook":false})"}) {
        resolver.resolve("polymarket.com/market/a");
        network.last->finish(200, body);
        QCOMPARE(failed.count(), 1);
        failed.clear();
    }
    for (int code : {0, 403, 404, 429, 503}) {
        resolver.resolve("polymarket.com/event/a/b");
        network.last->finish(code);
        QCOMPARE(failed.count(), 1);
        failed.clear();
    }
    QCOMPARE(ok.count(), 0);
}

void MarketResolverTest::cancellationIgnoresLateReplies()
{
    TestNetwork network;
    MarketResolver resolver(network);
    QSignalSpy ok(&resolver, &MarketResolver::resolved);
    QSignalSpy failed(&resolver, &MarketResolver::failed);
    resolver.resolve("polymarket.com/event/old");
    auto *old = network.last;
    resolver.resolve("polymarket.com/event/forecast");
    QVERIFY(old->cancelled);
    old->finish(404);
    QCOMPARE(network.last->url().path(), "/events/slug/forecast");
    network.last->finish(200, eventBody);
    resolver.resolve("polymarket.com/event/unwanted");
    resolver.cancel();
    QVERIFY(network.last->cancelled);
    network.last->finish(200, eventBody);
    QCOMPARE(ok.count(), 1);
    QCOMPARE(failed.count(), 0);
}

QTEST_GUILESS_MAIN(MarketResolverTest)
#include "marketresolver_test.moc"
