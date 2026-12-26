#include "tradehistory.h"
#include "testnetwork.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QUrlQuery>
#include <cmath>

namespace {
const QString wallet = "0x" + QString(40, '1');
const QString other = "0x" + QString(40, '2');

class Network : public TestNetwork
{
public:
    TestReply *activity = nullptr, *stats = nullptr;
    int calls = 0;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *body) override
    {
        TestNetwork::createRequest(op, req, body);
        ++calls;
        if (req.url().path() == "/v2/activity") activity = last;
        if (req.url().path() == "/v2/user-stats") stats = last;
        return last;
    }
};

QJsonObject trade(const QString &address, int timestamp = 1700000000)
{
    return {{"type", "TRADE"}, {"proxy_wallet", address}, {"side", "BUY"}, {"timestamp", timestamp},
            {"size", 10}, {"price", 0.42}, {"usdc_size", 4.2}, {"title", "Question"}, {"outcome", "Yes"},
            {"token_id", "123"}, {"transaction_hash", "0x" + QString(64, 'a')}};
}

QByteArray page(const QJsonArray &rows, const QString &cursor = {})
{
    const QJsonObject pagination{{"has_more", !cursor.isEmpty()},
                                 {"next_cursor", cursor.isEmpty() ? QJsonValue::Null : QJsonValue(cursor)}};
    return QJsonDocument(QJsonObject{{"data", rows}, {"pagination", pagination}}).toJson();
}

QByteArray fees(const QString &address, QJsonValue charged = -1.35,
                QJsonValue refunded = 0.1, QJsonValue paid = -1.25)
{
    const QJsonObject point{{"timestamp", 1700000000}, {"fees", charged},
                            {"fees_refunded", refunded}, {"fees_paid", paid}};
    const QJsonObject stats{{"proxy_wallet", address}, {"all_time_pnl", point}};
    return QJsonDocument(QJsonObject{{"data", stats}}).toJson();
}
} // namespace

class TradeHistoryTest : public QObject
{
    Q_OBJECT

private slots:
    void activityAndFees()
    {
        Network net;
        TradeHistory history(nullptr, &net);
        history.setAddress(wallet);
        QVERIFY(net.activity && net.stats && history.loading());
        QCOMPARE(net.calls, 2);
        for (auto *reply : {net.activity, net.stats}) {
            QCOMPARE(reply->url().scheme(), "https");
            QCOMPARE(reply->url().host(), "data-api.polymarket.com");
            QCOMPARE(QUrlQuery(reply->url()).queryItemValue("user"), wallet);
        }
        const QUrlQuery query(net.activity->url());
        QCOMPARE(query.queryItemValue("start"), "1");
        QCOMPARE(query.queryItemValue("type"), "TRADE");
        QCOMPARE(query.queryItemValue("limit"), "100");
        net.stats->finish(200, fees(wallet));
        const QString cursor = "abc+/=?&";
        net.activity->finish(200, page({trade(wallet)}, cursor));
        QVERIFY(history.error().isEmpty() && history.feeError().isEmpty());
        QCOMPARE(history.charged(), 1.35);
        QCOMPARE(history.refunded(), 0.1);
        QCOMPARE(history.paid(), 1.25);
        QCOMPARE(history.asOf().toSecsSinceEpoch(), 1700000000);
        QCOMPARE(history.rows().size(), 1);
        QVERIFY(!history.loading() && history.more());

        history.loadMore();
        QCOMPARE(net.calls, 3);
        const QUrlQuery next(net.activity->url());
        QCOMPARE(next.queryItemValue("cursor", QUrl::FullyDecoded), cursor);
        for (const auto key : {"user", "type", "start"})
            QCOMPARE(next.queryItemValue(key), query.queryItemValue(key));
        net.activity->finish(200, page({trade(wallet, 1699999999)}));
        QCOMPARE(history.rows().size(), 2);
        QVERIFY(!history.more() && !history.loading());
        QCOMPARE(history.paid(), 1.25);
        history.loadMore();
        QCOMPARE(net.calls, 3);
    }

    void nullAndZeroAreDifferent()
    {
        Network net;
        TradeHistory history(nullptr, &net);
        history.setAddress(wallet);
        QVERIFY(net.activity && net.stats);
        net.activity->finish(200, page({}));
        net.stats->finish(200, fees(wallet, QJsonValue::Null, QJsonValue::Null, QJsonValue::Null));
        QVERIFY(std::isnan(history.charged()));
        QVERIFY(std::isnan(history.refunded()));
        QVERIFY(std::isnan(history.paid()));
        QVERIFY(history.rows().isEmpty() && history.error().isEmpty());
        history.refresh();
        QCOMPARE(net.calls, 4);
        net.activity->finish(200, page({}));
        net.stats->finish(200, fees(wallet, 0., 0., 0.));
        QCOMPARE(history.charged(), 0.);
        QCOMPARE(history.refunded(), 0.);
        QCOMPARE(history.paid(), 0.);
    }

    void walletSwitchDropsOldReplies()
    {
        Network net;
        TradeHistory history(nullptr, &net);
        history.setAddress(wallet);
        auto *oldActivity = net.activity, *oldStats = net.stats;
        QVERIFY(oldActivity && oldStats);
        history.setAddress(other);
        QCOMPARE(net.calls, 4);
        QVERIFY(oldActivity->cancelled && oldStats->cancelled);
        net.stats->finish(200, fees(other, -3., 1., -2.));
        net.activity->finish(200, page({}));
        oldActivity->finish(200, page({trade(wallet)}, "old"));
        oldStats->finish(200, fees(wallet));
        QCOMPARE(history.address(), other);
        QVERIFY(history.rows().isEmpty() && !history.more());
        QCOMPARE(history.paid(), 2.);
        history.setAddress({});
        QVERIFY(history.address().isEmpty() && std::isnan(history.paid()));
        QCOMPARE(net.calls, 4);
    }

    void independentFailures()
    {
        Network net;
        TradeHistory history(nullptr, &net);
        history.setAddress(wallet);
        QVERIFY(net.activity && net.stats);
        net.stats->finish(503);
        net.activity->finish(200, page({trade(wallet)}));
        QCOMPARE(history.rows().size(), 1);
        QVERIFY(history.error().isEmpty() && !history.feeError().isEmpty());
        QVERIFY(std::isnan(history.paid()));
        history.refresh();
        QCOMPARE(net.calls, 4);
        net.activity->finish(429);
        net.stats->finish(200, fees(wallet));
        QVERIFY(!history.error().isEmpty() && history.feeError().isEmpty());
        QCOMPARE(history.paid(), 1.25);
        QVERIFY(!history.loading());
    }
};

QTEST_GUILESS_MAIN(TradeHistoryTest)
#include "tradehistory_test.moc"
