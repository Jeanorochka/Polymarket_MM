#include "spreadscanner.h"
#include "session.h"
#include "testnetwork.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>
#include <limits>

namespace {
class Network : public TestNetwork
{
public:
    int calls = 0; // Gamma and CLOB requests.
    int tradeCalls = 0;
    Operation operation = UnknownOperation;
    QByteArray payload;

    QStringList requestedAssets() const
    {
        QStringList result;
        const auto array = QJsonDocument::fromJson(payload).array();
        for (const auto &row : array)
            result.append(row.toObject()["token_id"].toString());
        result.sort();
        return result;
    }

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *body) override
    {
        if (req.url().path() == "/v2/trades") ++tradeCalls;
        else ++calls;
        operation = op;
        payload = body ? body->readAll() : QByteArray{};
        return TestNetwork::createRequest(op, req, body);
    }
};

QString condition(int id)
{
    return QString("0x%1").arg(id, 64, 16, QLatin1Char('0'));
}

QJsonObject trade(int id, qint64 timestamp, int index)
{
    return {{"condition_id", condition(id)}, {"timestamp", timestamp},
            {"token_id", QString::number(2 * id + index % 2)},
            {"side", index % 2 ? "SELL" : "BUY"}, {"size", index + 1}, {"price", 0.50},
            {"transaction_hash", condition(1000 * id + index)}};
}

QByteArray tradesPage(const QJsonArray &trades, const QString &cursor = {})
{
    const QJsonObject pagination{{"has_more", !cursor.isEmpty()},
                                 {"next_cursor", cursor.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                 : QJsonValue(cursor)}};
    return QJsonDocument(QJsonObject{{"data", trades}, {"pagination", pagination}}).toJson();
}

void startWithActiveMarkets(Network &net, SpreadScanner &scanner, int count)
{
    const int tradeCalls = net.tradeCalls;
    const int calls = net.calls;
    scanner.start();
    QTRY_COMPARE(net.tradeCalls, tradeCalls + 1);
    QVERIFY(scanner.scanStartedAt().isValid());
    const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
    QJsonArray trades;
    for (int fill = 0; fill < 5; ++fill)
        for (int id = 1; id <= count; ++id)
            trades.append(trade(id, now - fill, fill));
    net.last->finish(200, tradesPage(trades));
    QTRY_COMPARE(net.calls, calls + 1);
}

QJsonObject market(int id)
{
    return {{"id", QString::number(id)}, {"slug", QString("market-%1").arg(id)},
            {"conditionId", condition(id)},
            {"question", QString("Question %1?").arg(id)}, {"active", true}, {"closed", false},
            {"acceptingOrders", true}, {"enableOrderBook", true},
            {"outcomes", QJsonArray{"Yes", "No"}},
            {"clobTokenIds", QJsonArray{QString::number(2 * id), QString::number(2 * id + 1)}}};
}

QByteArray page(const QJsonArray &markets, const QString &cursor = {})
{
    QJsonObject data{{"markets", markets}};
    if (!cursor.isEmpty()) data["next_cursor"] = cursor;
    return QJsonDocument(data).toJson();
}

QJsonObject level(const QString &price, const QString &size = "10")
{
    return {{"price", price}, {"size", size}};
}

QJsonObject book(const QString &asset, const QString &bid, const QString &ask)
{
    return {{"asset_id", asset},
            {"bids", bid.isEmpty() ? QJsonArray{} : QJsonArray{level(bid)}},
            {"asks", ask.isEmpty() ? QJsonArray{} : QJsonArray{level(ask)}}};
}
} // namespace

class SpreadScannerTest : public QObject
{
    Q_OBJECT

private slots:
    void restoresAppliedFilters()
    {
        QSettings().clear();
        {
            SpreadScanner scanner;
            // Stop synchronously before start() can issue a network request.
            connect(&scanner, &SpreadScanner::progressChanged, &scanner, &SpreadScanner::stop);
            QCOMPARE(scanner.maxSpreadPercent(), 30.);
            QCOMPARE(scanner.minTrades(), 5);
            QVERIFY(scanner.startWithFilters(12.75, 0));
            QVERIFY(!scanner.running());
            QVERIFY(!scanner.startWithFilters(0, 3));
        }
        SpreadScanner restored;
        QCOMPARE(restored.maxSpreadPercent(), 12.75);
        QCOMPARE(restored.minTrades(), 0);
    }

    void manualFiltersKeepTwentyMinuteWindow()
    {
        Network net;
        SpreadScanner scanner(net);
        QVERIFY(scanner.startWithFilters(12.50, 2));
        QCOMPARE(scanner.maxSpreadPercent(), 12.50);
        QCOMPARE(scanner.minTrades(), 2);
        QCOMPARE(scanner.windowMinutes(), 20);
        QTRY_COMPARE(net.tradeCalls, 1);
        const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
        net.last->finish(200, tradesPage({trade(1, now, 0), trade(2, now, 0),
                                         trade(1, now - 1200, 1), trade(2, now - 1201, 1)}));
        QTRY_COMPARE(net.calls, 1);
        QCOMPARE(QUrlQuery(net.last->url()).allQueryItemValues("condition_ids"),
                 QStringList{condition(1)});
        net.last->finish(200, page({market(1)}));
        QTRY_COMPARE(net.calls, 2);
        // A spread just above 12.50% still displays as 12.50%. Only the exact limit qualifies.
        const QJsonArray books{book("2", "0.50", "0.562501"), book("3", "0.50", "0.5625")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(scanner.rows().size(), 1);
        const auto row = scanner.rows().first().toMap();
        QCOMPARE(row["asset"].toString(), "3");
        QCOMPARE(row["tradeCount"].toInt(), 2);
        QCOMPARE(row["spreadPercent"].toDouble(), 12.50);
    }

    void zeroMinimumRestartsDirectlyFromCatalog()
    {
        Network net;
        SpreadScanner scanner(net);
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 1);
        QPointer<TestReply> pending = net.last;
        QVERIFY(scanner.startWithFilters(50, 0));
        QVERIFY(!pending || pending->cancelled);
        if (pending) pending->finish(200, "bad response");
        QVERIFY(scanner.running() && !scanner.countingTrades());
        QVERIFY(scanner.error().isEmpty());
        for (int id = 1; id <= 2; ++id) {
            QTRY_COMPARE(net.calls, 2 * id - 1);
            QCOMPARE(net.last->url().path(), "/markets/keyset");
            const QUrlQuery query(net.last->url());
            QVERIFY(!query.hasQueryItem("condition_ids"));
            QCOMPARE(query.queryItemValue("after_cursor"), id == 1 ? QString{} : QString("next"));
            net.last->finish(200, page({market(id)}, id == 1 ? QString("next") : QString{}));
            QTRY_COMPARE(net.calls, 2 * id);
            const QJsonArray books{
                book(QString::number(2 * id), "0.40", id == 1 ? "0.56" : "0.60"),
                book(QString::number(2 * id + 1), "0.25", "0.50")};
            net.last->finish(200, QJsonDocument(books).toJson());
        }
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(net.tradeCalls, 1);
        QCOMPARE(scanner.scanned(), 2);
        QCOMPARE(scanner.rows().size(), 2);
        QCOMPARE(scanner.rows().first().toMap()["spreadPercent"].toDouble(), 50.);
        for (const auto &row : scanner.rows())
            QCOMPARE(row.toMap()["tradeCount"].toInt(), -1);

        scanner.start();
        QTRY_COMPARE(net.calls, 5);
        QCOMPARE(net.tradeCalls, 1);
        QCOMPARE(scanner.maxSpreadPercent(), 50.);
        QCOMPARE(scanner.minTrades(), 0);
        QVERIFY(scanner.rows().isEmpty());
        QVERIFY(!QUrlQuery(net.last->url()).hasQueryItem("after_cursor"));
        QVERIFY(scanner.startWithFilters(30, 5));
        QTRY_COMPARE(net.tradeCalls, 2);
        QVERIFY(scanner.countingTrades());
        net.last->finish(200, tradesPage({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty() && scanner.rows().isEmpty());
    }

    void invalidFiltersLeaveCurrentScanIntact()
    {
        Network net;
        SpreadScanner scanner(net);
        QVERIFY(scanner.startWithFilters(1, 1));
        QTRY_COMPARE(net.tradeCalls, 1);
        QPointer<TestReply> pending = net.last;
        QVERIFY(!scanner.startWithFilters(0, 0));
        QVERIFY(!scanner.startWithFilters(0.001, 2));
        QVERIFY(!scanner.startWithFilters(12.501, 2));
        QVERIFY(!scanner.startWithFilters(std::numeric_limits<double>::quiet_NaN(), 2));
        QVERIFY(!scanner.startWithFilters(30, -1));
        QVERIFY(!scanner.startWithFilters(1000001, 5));
        QVERIFY(!scanner.startWithFilters(30, 1000001));
        QVERIFY(pending && !pending->cancelled && pending == net.last);
        QVERIFY(scanner.running() && scanner.countingTrades());
        QCOMPARE(scanner.maxSpreadPercent(), 1.);
        QCOMPARE(scanner.minTrades(), 1);
        pending->finish(200, tradesPage({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
    }

    void acceptsMixedTradeFormatsAndSkipsOnlyMalformedFills()
    {
        Network net;
        SpreadScanner scanner(net);
        QVERIFY(scanner.startWithFilters(30, 2));
        QTRY_COMPARE(net.tradeCalls, 1);
        const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
        const QJsonArray first{
            QJsonObject{{"conditionId", condition(1)}, {"timestamp", QString::number(now)}},
            trade(2, now, 0),
            QJsonObject{{"condition_id", condition(2)}, {"timestamp", "broken"}}};
        const QJsonObject pagination{{"next_cursor", "second"}};
        net.last->finish(200, QJsonDocument(QJsonObject{
            {"data", first}, {"pagination", pagination}}).toJson());
        QTRY_COMPARE(net.tradeCalls, 2);
        QCOMPARE(QUrlQuery(net.last->url()).queryItemValue("cursor"), "second");
        QCOMPARE(scanner.skippedTrades(), 1);
        const QJsonArray second{
            QJsonObject{{"condition_id", "invalid"}, {"timestamp", now - 1}},
            trade(1, (now - 1200) * 1000, 1),
            QJsonObject{{"conditionId", condition(2)}, {"timestamp", QString::number((now - 1201) * 1000)}}};
        net.last->finish(200, tradesPage(second));
        QTRY_COMPARE(net.calls, 1);
        QCOMPARE(QUrlQuery(net.last->url()).allQueryItemValues("condition_ids"),
                 QStringList{condition(1)});
        net.last->finish(200, page({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(!scanner.tradeFeedFailed());
        QCOMPARE(scanner.fills(), 3);
        QCOMPARE(scanner.skippedTrades(), 2);
    }

    void brokenFeedRequiresExplicitBypass()
    {
        Network net;
        SpreadScanner scanner(net);
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 1);
        net.last->finish(200, tradesPage({QJsonObject{}, QJsonObject{{"timestamp", "bad"}}}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.tradeFeedFailed() && !scanner.error().isEmpty());
        QCOMPARE(scanner.skippedTrades(), 2);
        QCOMPARE(net.calls, 0);
        QVERIFY(scanner.startWithFilters(scanner.maxSpreadPercent(), 0));
        QTRY_COMPARE(net.calls, 1);
        QCOMPARE(net.tradeCalls, 1);
        QCOMPARE(net.last->url().path(), "/markets/keyset");
        QCOMPARE(scanner.skippedTrades(), 0);
        QVERIFY(!scanner.tradeFeedFailed() && scanner.error().isEmpty());
        net.last->finish(200, page({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
    }

    void countsRecentFillsAcrossPages()
    {
        Network net;
        SpreadScanner scanner(net);
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 1);
        QCOMPARE(net.calls, 0);
        QCOMPARE(net.operation, QNetworkAccessManager::GetOperation);
        QCOMPARE(net.last->url().scheme(), "https");
        QCOMPARE(net.last->url().host(), "data-api.polymarket.com");
        const QUrlQuery first(net.last->url());
        QCOMPARE(first.queryItemValue("limit"), "1000");
        QCOMPARE(first.queryItemValue("taker_only"), "true");
        QVERIFY(!first.hasQueryItem("user") && !first.hasQueryItem("cursor"));
        QVERIFY(scanner.scanStartedAt().isValid());
        const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
        const QString cursor = "page+/=?&";
        // Distinct fills in one transaction count separately. The public
        // taker-only feed already reports each fill on just one side.
        auto secondFill = trade(1, now, 1);
        secondFill["transaction_hash"] = trade(1, now, 0)["transaction_hash"].toString();
        const QJsonArray initial{trade(4, now + 1, 4), trade(1, now, 0), secondFill,
                                 trade(2, now - 1, 0), trade(3, now - 1, 0), trade(4, now - 1, 0),
                                 trade(2, now - 2, 1), trade(3, now - 2, 1), trade(4, now - 2, 1)};
        net.last->finish(200, tradesPage(initial, cursor));
        QTRY_COMPARE(net.tradeCalls, 2);
        QCOMPARE(net.calls, 0);
        const QUrlQuery next(net.last->url());
        QCOMPARE(next.queryItemValue("cursor", QUrl::FullyDecoded), cursor);
        QCOMPARE(next.queryItemValue("taker_only"), "true");
        const QJsonArray rest{trade(1, now - 3, 2), trade(2, now - 3, 2),
                              trade(3, now - 3, 2), trade(4, now - 3, 2),
                              trade(1, now - 4, 3), trade(2, now - 4, 3),
                              trade(3, now - 4, 3), trade(4, now - 4, 3),
                              trade(3, now - 900, 4), trade(3, now - 1199, 5),
                              trade(1, now - 1200, 4), trade(2, now - 1201, 4)};
        net.last->finish(200, tradesPage(rest, "older-trades"));
        QTRY_COMPARE(net.calls, 1);
        QCOMPARE(net.tradeCalls, 2);
        auto ids = QUrlQuery(net.last->url()).allQueryItemValues("condition_ids");
        ids.sort();
        QCOMPARE(ids, QStringList({condition(1), condition(3)}));

        // Neither the four-fill markets nor an unexpected condition in
        // Gamma's response may enter the order-book request or ranking.
        net.last->finish(200, page({market(2), market(1), market(3), market(4), market(99)}));
        QTRY_COMPARE(net.calls, 2);
        QCOMPARE(net.requestedAssets(), QStringList({"2", "3", "6", "7"}));
        const QJsonArray books{book("2", "0.40", "0.52"), book("3", "0.48", "0.60"),
                               book("6", "0.45", "0.55"), book("7", "0.45", "0.55")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QCOMPARE(scanner.eligible(), 2);
        QCOMPARE(scanner.rows().size(), 2);
        QCOMPARE(scanner.rows().first().toMap()["tradeCount"].toInt(), 5);
        QCOMPARE(scanner.rows().last().toMap()["tradeCount"].toInt(), 6);
    }

    void batchesActiveConditions()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 51);
        auto ids = QUrlQuery(net.last->url()).allQueryItemValues("condition_ids");
        QCOMPARE(ids.size(), 50);
        net.last->finish(200, page({}));
        QTRY_COMPARE(net.calls, 2);
        const auto lastIds = QUrlQuery(net.last->url()).allQueryItemValues("condition_ids");
        QCOMPARE(lastIds.size(), 1);
        ids.append(lastIds);
        ids.sort();
        for (int id = 1; id <= 51; ++id) QCOMPARE(ids.at(id - 1), condition(id));
        net.last->finish(200, page({market(51)}));
        QTRY_COMPARE(net.calls, 3);
        QCOMPARE(net.requestedAssets(), QStringList({"102", "103"}));
        const QJsonArray books{book("102", "0.40", "0.52"), book("103", "0.48", "0.60")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QCOMPARE(scanner.rows().size(), 1);
        QCOMPARE(scanner.rows().first().toMap()["tradeCount"].toInt(), 5);
    }

    void stoppedFeedCannotPopulateRestartedScan()
    {
        Network net;
        SpreadScanner scanner(net);
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 1);
        QPointer<TestReply> old = net.last;
        scanner.stop();
        QVERIFY(!scanner.running() && (!old || old->cancelled));
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 2);
        const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
        if (old) old->finish(200, tradesPage({trade(1, now, 4)}));
        QVERIFY(scanner.running());
        net.last->finish(200, tradesPage({trade(1, now, 0), trade(1, now, 1),
                                         trade(1, now, 2), trade(1, now, 3)}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(net.calls, 0);
        QVERIFY(scanner.rows().isEmpty());

        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 3);
        net.last->finish(200, tradesPage({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.rows().isEmpty() && scanner.error().isEmpty());
        QCOMPARE(net.calls, 0);
    }

    void failedOrInvalidTradeFeed()
    {
        Network net;
        SpreadScanner scanner(net);
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 1);
        net.last->finish(400);
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.tradeFeedFailed());
        QVERIFY(!scanner.error().isEmpty() && scanner.rows().isEmpty());
        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 2);
        net.last->finish(200, R"({"data":"invalid","pagination":{"has_more":false}})");
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.tradeFeedFailed());
        QVERIFY(!scanner.error().isEmpty() && scanner.rows().isEmpty());

        scanner.start();
        QTRY_COMPARE(net.tradeCalls, 3);
        const auto now = scanner.scanStartedAt().toSecsSinceEpoch();
        net.last->finish(200, tradesPage({trade(1, now, 0)}, "same"));
        QTRY_COMPARE(net.tradeCalls, 4);
        net.last->finish(200, tradesPage({trade(1, now - 1, 1)}, "same"));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.tradeFeedFailed());
        QVERIFY(!scanner.error().isEmpty() && scanner.rows().isEmpty());
        QCOMPARE(net.calls, 0);
    }

    void filtersMarketsAndMatchesByAsset()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 7);
        QVERIFY(scanner.running());
        QTRY_COMPARE(net.calls, 1);
        QCOMPARE(net.operation, QNetworkAccessManager::GetOperation);
        QCOMPARE(net.last->url().scheme(), "https");
        QCOMPARE(net.last->url().host(), "gamma-api.polymarket.com");
        QCOMPARE(net.last->url().path(), "/markets/keyset");
        const QUrlQuery query(net.last->url());
        QCOMPARE(query.queryItemValue("closed"), "false");
        QCOMPARE(query.queryItemValue("limit"), "100");
        QCOMPARE(query.allQueryItemValues("condition_ids").size(), 7);
        QVERIFY(!query.hasQueryItem("after_cursor"));

        auto legacy = market(1);
        legacy["events"] = QJsonArray{QJsonObject{{"slug", "weekly-event"}}};
        legacy["outcomes"] = R"(["Up","Down"])";
        legacy["clobTokenIds"] = R"(["2","3"])";
        const QString token = "107505882767731489358349912513945399560393482969656700824895970500493757150417";
        auto modern = market(2);
        modern["version"] = "v2";
        modern["positionIds"] = QJsonArray{token, "91"};
        QJsonArray markets{legacy, modern};
        for (const auto field : {"active", "closed", "archived", "acceptingOrders", "enableOrderBook"}) {
            auto hidden = market(markets.size() + 1);
            hidden[field] = !hidden.value(field).toBool();
            markets.append(hidden);
        }
        net.last->finish(200, page(markets));
        QTRY_COMPARE(net.calls, 2);
        QCOMPARE(net.operation, QNetworkAccessManager::PostOperation);
        QCOMPARE(net.last->url(), QUrl("https://clob.polymarket.com/books"));
        QCOMPARE(net.requestedAssets(), QStringList({token, "2", "3", "91"}));

        // The best bid and ask need not occur at either end of the arrays.
        auto down = book("3", {}, {});
        down["bids"] = QJsonArray{level("0.01"), level("0.251", "4.5"), level("0.10")};
        down["asks"] = QJsonArray{level("0.88"), level("0.321", "20.25"), level("0.99")};
        const QJsonArray books{book("91", "0.66", "0.77"), down, book("2", "0.50", "0.51"),
                               book(token, "0.33", "0.385"), book("9999", "0.50", "0.65")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QVERIFY(scanner.updatedAt().isValid());
        QCOMPARE(scanner.discovered(), 2);
        QCOMPARE(scanner.scanned(), 2);
        QCOMPARE(scanner.eligible(), 2);
        QCOMPARE(scanner.skipped(), 0);
        QCOMPARE(scanner.rows().size(), 2);
        const auto first = scanner.rows().first().toMap();
        QCOMPARE(first["tradeCount"].toInt(), 5);
        QCOMPARE(first["question"].toString(), "Question 1?");
        QCOMPARE(first["outcome"].toString(), "Down");
        QCOMPARE(first["asset"].toString(), "3");
        QCOMPARE(first["link"].toString(), "https://polymarket.com/event/weekly-event/market-1");
        QCOMPARE(first["bid"].toDouble(), 25.1);
        QCOMPARE(first["ask"].toDouble(), 32.1);
        QCOMPARE(first["spread"].toDouble(), 7.);
        QCOMPARE(first["spreadPercent"].toDouble(), 7000. / 251.);
        QCOMPARE(first["bidSize"].toDouble(), 4.5);
        QCOMPARE(first["askSize"].toDouble(), 20.25);
        const auto second = scanner.rows().last().toMap();
        QCOMPARE(second["asset"].toString(), token); // Equal percentage, prefer first outcome.
        QCOMPARE(second["spreadPercent"].toDouble(), 100. / 6.);
        QCOMPARE(second["link"].toString(), "https://polymarket.com/market/market-2");

        // A multi-market event and a non-default outcome must both survive
        // opening a scanner row. A stale selection must not replace the book.
        MarketResolver resolver(net);
        Session session(resolver);
        session.openAsset(first["link"].toString(), first["asset"].toString());
        QCOMPARE(net.last->url().path(), "/events/slug/weekly-event");
        net.last->finish(200, page({modern, legacy}));
        QVERIFY(session.error().isEmpty());
        QCOMPARE(session.marketIndex(), 1);
        QCOMPARE(session.outcomeIndex(), 1);
        QCOMPARE(session.asset(), "3");
        session.openAsset(second["link"].toString(), second["asset"].toString());
        QCOMPARE(net.last->url().path(), "/markets/slug/market-2");
        modern["positionIds"] = QJsonArray{"90", "91"};
        net.last->finish(200, QJsonDocument(modern).toJson());
        QVERIFY(!session.loading() && !session.error().isEmpty());
        QCOMPARE(session.activeLink(), first["link"].toString());
        QCOMPARE(session.asset(), "3");
    }

    void appliesLimitPerOutcomeBeforeRounding()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 5);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, page({market(1), market(2), market(3), market(4), market(5)}));
        QTRY_COMPARE(net.calls, 2);
        // All three prices near 52 cents display as a 30.00% spread at two decimals.
        const QJsonArray books{
            book("2", "0.40", "0.52"), book("3", "0.48", "0.60"),
            book("4", "0.40", "0.519999"), book("5", "0.48", "0.60"),
            book("6", "0.40", "0.520001"), book("7", "0.10", "0.14"),
            // The first outcome exceeds the limit, the second is eligible at 25%.
            book("8", "0.35", "0.48"), book("9", "0.52", "0.65"),
            // 2.9 cents at 29% outranks 13 cents at 25%, within and across markets.
            book("10", "0.52", "0.65"), book("11", "0.10", "0.129")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(scanner.scanned(), 5);
        QCOMPARE(scanner.skipped(), 0);
        QCOMPARE(scanner.eligible(), 4);
        const auto rows = scanner.rows();
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows.at(0).toMap()["asset"].toString(), "2");
        QCOMPARE(rows.at(0).toMap()["spreadPercent"].toDouble(), 30.);
        QCOMPARE(rows.at(1).toMap()["asset"].toString(), "4");
        QCOMPARE(rows.at(1).toMap()["spreadPercent"].toDouble(), 29.99975);
        QCOMPARE(rows.at(2).toMap()["asset"].toString(), "11");
        QCOMPARE(rows.at(2).toMap()["spreadPercent"].toDouble(), 29.);
        QCOMPARE(rows.at(2).toMap()["spread"].toDouble(), 2.9);
        QCOMPARE(rows.at(3).toMap()["asset"].toString(), "9");
        QCOMPARE(rows.at(3).toMap()["spreadPercent"].toDouble(), 25.);
        QCOMPARE(rows.at(3).toMap()["spread"].toDouble(), 13.);
    }

    void ranksAcrossPages()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 16);
        const QString cursor = "abc+/=?&";
        for (int batch = 0; batch < 2; ++batch) {
            QTRY_COMPARE(net.calls, 2 * batch + 1);
            if (batch)
                QCOMPARE(QUrlQuery(net.last->url()).queryItemValue("after_cursor", QUrl::FullyDecoded), cursor);
            QJsonArray markets, books;
            for (int i = 1 + 7 * batch; i <= 7 + 7 * batch; ++i) {
                markets.append(market(i));
                const auto ask = QString::number((50 + i) / 100., 'f', 2);
                books.append(book(QString::number(2 * i), "0.50", ask));
                books.append(book(QString::number(2 * i + 1), "0.49", "0.495"));
            }
            // Above-limit markets must never consume a slot in the rolling top ten.
            markets.append(market(15 + batch));
            books.append(book(QString::number(30 + 2 * batch), "0.25", "0.75"));
            books.append(book(QString::number(31 + 2 * batch), "0.25", "0.75"));
            net.last->finish(200, page(markets, batch ? QString{} : cursor));
            QTRY_COMPARE(net.calls, 2 * batch + 2);
            QCOMPARE(net.requestedAssets().size(), 16);
            net.last->finish(200, QJsonDocument(books).toJson());
        }
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(scanner.scanned(), 16);
        QCOMPARE(scanner.eligible(), 14);
        QCOMPARE(scanner.rows().size(), 10);
        for (int rank = 0; rank < 10; ++rank) {
            const auto row = scanner.rows().at(rank).toMap();
            QCOMPARE(row["spread"].toDouble(), double(14 - rank));
            QCOMPARE(row["spreadPercent"].toDouble(), double(2 * (14 - rank)));
            QCOMPARE(row["question"].toString(), QString("Question %1?").arg(14 - rank));
        }
    }

    void excludesEmptyOneSidedAndCrossedBooks()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 4);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, page({market(1), market(2), market(3), market(4)}));
        QTRY_COMPARE(net.calls, 2);
        const QJsonArray books{
            book("2", {}, {}), book("3", {}, {}),
            book("4", "0.01", {}), book("5", {}, "0.99"),
            book("6", "0.90", "0.10"), book("7", "0.50", "0.50"),
            book("8", "0.40", "0.41"), book("9", "0.59", "0.60")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QCOMPARE(scanner.eligible(), 1);
        QCOMPARE(scanner.rows().size(), 1);
        QCOMPARE(scanner.rows().first().toMap()["asset"].toString(), "8");
    }

    void preservesPartialResultsOnFailure()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 2);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, page({market(1), market(2)}, "next-page"));
        QTRY_COMPARE(net.calls, 2);
        // Missing both assets of market 2 must not produce a fake spread.
        const QJsonArray books{book("2", "0.33", "0.47"), book("3", "0.53", "0.67")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_COMPARE(net.calls, 3);
        QCOMPARE(net.operation, QNetworkAccessManager::GetOperation);
        net.last->finish(400);
        QTRY_VERIFY(!scanner.running());
        QVERIFY(!scanner.error().isEmpty());
        QCOMPARE(scanner.skipped(), 1);
        QCOMPARE(scanner.rows().size(), 1);
        QCOMPARE(scanner.rows().first().toMap()["asset"].toString(), "3");
        QCOMPARE(scanner.rows().first().toMap()["spread"].toDouble(), 14.);
    }

    void isolatesRejectedMarket()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 2);
        net.last->finish(200, page({market(1), market(2)}));
        QCOMPARE(net.requestedAssets().size(), 4);
        net.last->finish(400);
        QTRY_COMPARE(net.calls, 3);
        QCOMPARE(net.requestedAssets(), QStringList({"2","3"}));
        net.last->finish(404);
        QTRY_COMPARE(net.calls, 4);
        QCOMPARE(net.requestedAssets(), QStringList({"4","5"}));
        net.last->finish(200, QJsonDocument(QJsonArray{
            book("4","0.40","0.51"), book("5","0.49","0.60")}).toJson());
        QVERIFY(!scanner.running());
        QCOMPARE(scanner.scanned(), 1);
        QCOMPARE(scanner.skipped(), 1);
        QVERIFY(!scanner.error().isEmpty());
        QCOMPARE(scanner.rows().first().toMap()["asset"].toString(), "4");
    }

    void rejectsRepeatedCursor()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 1);
        net.last->finish(200, page({}, "same"));
        QTRY_COMPARE(net.calls, 2);
        net.last->finish(200, page({}, "same"));
        QVERIFY(!scanner.running() && !scanner.error().isEmpty());
    }

    void retriesWithoutDoubleCounting()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 1);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, page({market(1)}));
        QTRY_COMPARE(net.calls, 2);
        const auto assets = net.requestedAssets();
        net.last->finish(429);
        QTRY_COMPARE_WITH_TIMEOUT(net.calls, 3, 10000);
        QCOMPARE(net.operation, QNetworkAccessManager::PostOperation);
        QCOMPARE(net.requestedAssets(), assets);
        const QJsonArray books{book("2", "0.50", "0.53"), book("3", "0.47", "0.50")};
        net.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.error().isEmpty());
        QCOMPARE(scanner.discovered(), 1);
        QCOMPARE(scanner.scanned(), 1);
        QCOMPARE(scanner.eligible(), 1);
        QCOMPARE(scanner.skipped(), 0);
    }

    void stopAndRestartIgnoreLateBooks()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 1);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, page({market(1)}, "another"));
        QTRY_COMPARE(net.calls, 2);
        QPointer<TestReply> old = net.last;
        scanner.stop();
        QVERIFY(!scanner.running());
        QVERIFY(!old || old->cancelled);
        startWithActiveMarkets(net, scanner, 1);
        QTRY_COMPARE(net.calls, 3);
        if (old) {
            const QJsonArray books{book("2", "0.40", "0.52"), book("3", "0.48", "0.60")};
            old->finish(200, QJsonDocument(books).toJson());
        }
        QVERIFY(scanner.running());
        QVERIFY(scanner.rows().isEmpty());
        net.last->finish(200, page({}));
        QTRY_VERIFY(!scanner.running());
        QVERIFY(scanner.rows().isEmpty() && scanner.error().isEmpty());
        QCOMPARE(scanner.discovered(), 0);
    }

    void malformedCatalog()
    {
        Network net;
        SpreadScanner scanner(net);
        startWithActiveMarkets(net, scanner, 1);
        QTRY_COMPARE(net.calls, 1);
        net.last->finish(200, R"({"markets":"invalid"})");
        QTRY_VERIFY(!scanner.running());
        QVERIFY(!scanner.error().isEmpty());
        QVERIFY(scanner.rows().isEmpty());
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir isolated;
    if (!isolated.isValid()) return 1;
    qputenv("XDG_CONFIG_HOME", isolated.path().toUtf8());
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("PMArbitrageScannerTest");
    SpreadScannerTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "spreadscanner_test.moc"
