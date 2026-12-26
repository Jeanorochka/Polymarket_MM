#include "pricehistory.h"
#include "testnetwork.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>
#include <QUrlQuery>

namespace {
class HistoryNetwork : public TestNetwork
{
public:
    QList<TestReply *> replies;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *body) override
    {
        TestNetwork::createRequest(op, req, body);
        replies.append(last);
        return last;
    }
};

QString param(TestReply *reply, const QString &name)
{
    return QUrlQuery(reply->url()).queryItemValue(name, QUrl::FullyDecoded);
}

QJsonObject point(qint64 timestamp, double price, int width = 60)
{
    return {{"timestamp", timestamp}, {"price", price}, {"resolution_seconds", width}};
}

QByteArray page(const QJsonArray &points = {}, const QString &cursor = {})
{
    const QJsonObject pagination{{"has_more", !cursor.isEmpty()}, {"next_cursor", cursor}};
    return QJsonDocument(QJsonObject{{"data", points}, {"pagination", pagination}}).toJson();
}
} // namespace

class PriceHistoryTest : public QObject
{
    Q_OBJECT

private slots:
    void pairedWindowAndCursor()
    {
        HistoryNetwork network;
        PriceHistory history(nullptr, &network);
        QSignalSpy updates(&history, &PriceHistory::changed);
        const QString token = "107505882767731489358349912513945399560393482969656700824895970500493757150417";
        history.load(token, "2", 1, 1);
        QVERIFY(history.loading());
        QCOMPARE(network.replies.size(), 2);
        auto *a = network.replies[0], *b = network.replies[1];
        QCOMPARE(a->url().host(), "data-api.polymarket.com");
        QCOMPARE(a->url().path(), "/v2/prices-history");
        QCOMPARE(param(a, "token_id"), token);
        QCOMPARE(param(b, "token_id"), "2");
        QCOMPARE(param(a, "bucket_seconds"), "60");
        const auto start = param(a, "start").toLongLong();
        QCOMPARE(start % 60, 0);
        QCOMPARE(start, param(b, "start").toLongLong());
        QCOMPARE(start + 86400, param(b, "end").toLongLong());
        QCOMPARE(param(a, "end"), param(b, "end"));
        b->finish(200, page({point(start, 0.3)}));
        QVERIFY(history.pricesB().isEmpty());
        a->finish(200, page({point(start - 60, 0.5), point(start, 0.2)}, "abc+/=?&"));
        QVERIFY(history.loading());
        QCOMPARE(network.replies.size(), 3);
        QCOMPARE(param(network.last, "token_id"), token);
        QCOMPARE(param(network.last, "cursor"), "abc+/=?&");
        QCOMPARE(param(network.last, "start"), param(a, "start"));
        network.last->finish(200, page({point(start + 60, 0), point(start + 91, 0.6, 0),
                                        point(start + 86400, 0.99)}));
        QCOMPARE(updates.size(), 2);
        QVERIFY(!history.loading());
        QVERIFY(history.error().isEmpty());
        QCOMPARE(history.pricesA().size(), 2);
        QCOMPARE(history.pricesA().value(start), 0.2);
        QCOMPARE(history.pricesA().value(start + 91), 0.6);
        QCOMPARE(history.pricesB().size(), 1);
        QCOMPARE(history.pricesB().value(start), 0.3);
    }

    void monthUsesAdjacentWindows()
    {
        HistoryNetwork network;
        PriceHistory history(nullptr, &network);
        history.load("1", "2", 30, 30);
        QCOMPARE(network.replies.size(), 4);
        const auto start = param(network.replies[0], "start").toLongLong();
        const int half = 15 * 86400;
        for (int i = 3; i >= 0; --i) {
            auto *reply = network.replies[i];
            const auto time = start + i / 2 * half;
            QCOMPARE(param(reply, "start").toLongLong(), time);
            QCOMPARE(param(reply, "end").toLongLong(), time + half);
            QCOMPARE(param(reply, "bucket_seconds"), "1800");
            reply->finish(200, page({point(time, (i + 1) / 10., 1800)}));
        }
        QVERIFY(history.error().isEmpty());
        QCOMPARE(history.pricesA().value(start), 0.1);
        QCOMPARE(history.pricesA().value(start + half), 0.3);
        QCOMPARE(history.pricesB().value(start), 0.2);
        QCOMPARE(history.pricesB().value(start + half), 0.4);
    }

    void resetOnSwitchAndRetry()
    {
        HistoryNetwork network;
        PriceHistory history(nullptr, &network);
        history.load("1", "2", 1, 1);
        history.load("3", "4", 7, 5);
        QVERIFY(network.replies[0]->cancelled && network.replies[1]->cancelled);
        network.replies[0]->finish(429);
        QVERIFY(history.error().isEmpty() && history.loading());
        QCOMPARE(param(network.last, "bucket_seconds"), "300");
        network.last->finish(503);
        QVERIFY(network.replies[2]->cancelled);
        QVERIFY(history.error().contains("503"));
        QVERIFY(!history.loading());
        history.load("3", "3", 7, 5);
        QCOMPARE(network.replies.size(), 5);
        QVERIFY(history.error().isEmpty());
        const auto start = param(network.last, "start").toLongLong();
        network.last->finish(200, page({point(start, 0.8, 300)}));
        QCOMPARE(history.pricesA().value(start), 0.8);
        QCOMPARE(history.pricesA(), history.pricesB());
        history.load("1", "2", 7, 10);
        QVERIFY(history.pricesA().isEmpty() && history.pricesB().isEmpty());
        history.clear();
        QVERIFY(network.last->cancelled);
        network.last->finish(429);
        QVERIFY(!history.loading() && history.error().isEmpty());
    }

    void emptyAndMalformedPages()
    {
        HistoryNetwork network;
        PriceHistory history(nullptr, &network);
        history.load("1", "1", 1, 1);
        network.last->finish(200, page());
        QVERIFY(history.error().isEmpty() && history.pricesA().isEmpty());
        for (const auto &body : {QByteArray("{}"), page({point(100, 1.1)}),
                                 page({point(100, 0.1, 300)}),
                                 QByteArray(R"({"data":[],"pagination":{"has_more":true}})")}) {
            history.load("1", "2", 1, 1);
            network.last->finish(200, body);
            QVERIFY(!history.error().isEmpty() && !history.loading());
        }
        history.load("1", "2", 1, 1);
        network.last->finish(200, page({}, "same"));
        network.last->finish(200, page({}, "same"));
        QVERIFY(!history.error().isEmpty() && !history.loading());
    }
};

QTEST_GUILESS_MAIN(PriceHistoryTest)
#include "pricehistory_test.moc"
