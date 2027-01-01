#include "orderbook.h"
#include "testnetwork.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>
#include <QUrlQuery>

namespace {
const QString condition = "0x" + QString(64, 'a');
constexpr qint64 now = 1'780'000'000'123LL;

QJsonObject snapshot()
{
    return {{"event_type", "book"}, {"asset_id", "11"}, {"market", condition},
            {"bids", QJsonArray{}}, {"asks", QJsonArray{}}, {"last_trade_price", "0.61"}};
}

QJsonObject trade(qint64 timestamp, const QString &hash = "0x1")
{
    return {{"event_type", "last_trade_price"}, {"asset_id", "11"}, {"market", condition},
            {"price", "0.456"}, {"size", "219.217767"}, {"side", "BUY"},
            {"timestamp", QString::number(timestamp)}, {"transaction_hash", hash}};
}

QJsonObject past(qint64 timestamp, const QString &hash = "0x1")
{
    return {{"token_id", "11"}, {"condition_id", condition}, {"price", 0.456},
            {"size", 219.217767}, {"side", "BUY"}, {"timestamp", timestamp / 1000},
            {"transaction_hash", hash}};
}

QByteArray page(const QJsonArray &rows)
{
    return QJsonDocument(QJsonObject{{"data", rows}}).toJson();
}
} // namespace

class TapeTest : public QObject
{
    Q_OBJECT

private slots:
    void streamOnlyActualFills()
    {
        TestNetwork net;
        OrderBook book(nullptr, &net);
        book.m_tokenId = "11";
        QVERIFY(book.handleEvent(snapshot()));
        QVERIFY(book.tape().isEmpty());
        QVERIFY(book.tapeLoading());
        QVERIFY(net.last);
        QCOMPARE(net.last->url().host(), "data-api.polymarket.com");
        QCOMPARE(net.last->url().path(), "/v2/trades");
        const QUrlQuery query(net.last->url());
        QCOMPARE(query.queryItemValue("condition"), condition);
        QCOMPARE(query.queryItemValue("taker_only"), "true");
        net.last->finish(200, page({}));
        QVERIFY(!book.tapeLoading());
        QVERIFY(!book.tapeHistoryFailed());
        for (auto key : {"asset_id", "side", "size", "timestamp", "price"}) {
            auto bad = trade(now);
            bad.remove(key);
            QVERIFY(book.handleEvent(bad));
        }
        auto bad = trade(now);
        bad["asset_id"] = "22";
        QVERIFY(book.handleEvent(bad));
        bad = trade(now);
        bad["side"] = "BID";
        QVERIFY(book.handleEvent(bad));
        bad = trade(now);
        bad["size"] = -1;
        QVERIFY(book.handleEvent(bad));
        bad = trade(now);
        bad["timestamp"] = "bad";
        QVERIFY(book.handleEvent(bad));
        bad = trade(now);
        bad["price"] = 1.5;
        QVERIFY(book.handleEvent(bad));
        QVERIFY(book.handleEvent({{"event_type", "price_change"}, {"price_changes", QJsonArray{trade(now)}}}));
        QVERIFY(book.tape().isEmpty());

        QSignalSpy updates(&book, &OrderBook::tapeChanged);
        auto sell = trade(now + 100);
        sell["side"] = "SELL";
        sell["price"] = "0.001";
        sell["size"] = "0.000005";
        book.handleMessage(QString::fromUtf8(QJsonDocument(QJsonArray{
            trade(now), sell, sell, trade(now-100, "0x2")}).toJson()));
        QCOMPARE(updates.size(), 0);
        QTRY_COMPARE(updates.size(), 1);
        QCOMPARE(book.tape().size(), 3);
        const auto first = book.tape().first().toMap();
        QCOMPARE(first["timestamp"].toLongLong(), now + 100);
        QCOMPARE(first["side"].toString(), "SELL");
        QCOMPARE(first["price"].toDouble(), 0.001);
        QCOMPARE(first["size"].toDouble(), 0.000005);
        QCOMPARE(book.tape().at(1).toMap()["size"].toDouble(), 219.217767);
        QVERIFY(book.handleEvent(snapshot()));
        QVERIFY(!book.tapeLoading());
        QCOMPARE(book.tape().size(), 3);
    }

    void historyOverlapsAndResync()
    {
        TestNetwork net;
        OrderBook book(nullptr, &net);
        book.m_tokenId = "11";
        QVERIFY(book.handleEvent(snapshot()));
        QVERIFY(book.handleEvent(trade(now)));
        auto otherToken = past(now);
        otherToken["token_id"] = "22";
        auto otherMarket = past(now);
        otherMarket["condition_id"] = "0x" + QString(64, 'b');
        auto secondFill = past(now);
        secondFill["size"] = 100;
        // API block time and the more precise WS timestamp can differ.
        auto rows = page({otherToken, otherMarket, past(now+2000), secondFill, past(now-8000,"0x3")});
        net.last->finish(200, rows);
        QCOMPARE(book.tape().size(), 3);
        QCOMPARE(book.tape().at(0).toMap()["timestamp"].toLongLong(), now);
        QCOMPARE(book.tape().at(1).toMap()["size"].toDouble(), 100.);
        QCOMPARE(book.tape().last().toMap()["timestamp"].toLongLong(), (now-8000)/1000*1000);
        // A late stream message replaces only the matching historical fill.
        QVERIFY(book.handleEvent(trade(now-8500, "0x3")));
        QCOMPARE(book.tape().size(), 3);
        QCOMPARE(book.tape().last().toMap()["timestamp"].toLongLong(), now-8500);
        book.reconnect();
        QVERIFY(book.handleEvent(snapshot()));
        QVERIFY(book.tapeLoading());
        QVERIFY(book.handleEvent(trade(now+4000, "0x4")));
        net.last->finish(200, rows);
        QCOMPARE(book.tape().size(), 4);
        QCOMPARE(book.tape().first().toMap()["timestamp"].toLongLong(), now+4000);
    }

    void lateHistoryAndFailure()
    {
        TestNetwork net;
        OrderBook book(nullptr, &net);
        book.m_tokenId = "11";
        QVERIFY(book.handleEvent(snapshot()));
        auto *old = net.last;
        QVERIFY(book.handleEvent(trade(now)));
        book.clear();
        QVERIFY(old->cancelled);
        QVERIFY(!book.tapeLoading());
        QVERIFY(book.tape().isEmpty());
        book.m_tokenId = "11";
        QVERIFY(book.handleEvent(snapshot()));
        old->finish(200, page({past(now)}));
        QVERIFY(book.tape().isEmpty());
        QVERIFY(book.tapeLoading());
        net.last->finish(429);
        QVERIFY(book.tapeHistoryFailed());
        QCOMPARE(book.state(), "live");
        QVERIFY(book.handleEvent(trade(now)));
        QCOMPARE(book.tape().size(), 1);
        QVERIFY(book.handleEvent({{"event_type", "market_resolved"}, {"assets_ids", QJsonArray{"11"}}}));
        QVERIFY(book.tape().isEmpty());
        QVERIFY(!book.tapeHistoryFailed());
        QCOMPARE(book.state(), "error");
    }

    void boundedAndOrdered()
    {
        TestNetwork net;
        OrderBook book(nullptr, &net);
        book.m_tokenId = "11";
        for (int i = 0; i < 250; ++i)
            QVERIFY(book.handleEvent(trade(now+i, "")));
        QVERIFY(book.handleEvent(trade(now-1, "0x0")));
        QCOMPARE(book.tape().size(), 200);
        for (int i = 0; i < 200; ++i)
            QCOMPARE(book.tape().at(i).toMap()["timestamp"].toLongLong(), now + 249 - i);
        QVERIFY(book.handleEvent(trade(now+249, "")));
        QCOMPARE(book.tape().size(), 200);
        QCOMPARE(book.tape().at(1).toMap()["timestamp"].toLongLong(), now+249);
    }
};
QTEST_GUILESS_MAIN(TapeTest)
#include "tape_test.moc"
