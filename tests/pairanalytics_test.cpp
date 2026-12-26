#include "orderbook.h"
#include "pairanalytics.h"
#include "pricehistory.h"
#include "testnetwork.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointF>
#include <QTest>
#include <QUrlQuery>
#include <cmath>

class OrderBookTest : public QObject
{
    Q_OBJECT

    struct Network : TestNetwork {
        QList<TestReply *> replies;
        QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *body) override
        {
            TestNetwork::createRequest(op, req, body);
            replies.append(last);
            return last;
        }
    };

    static void selectToken(OrderBook &book, const QString &token)
    {
        book.clear();
        book.m_tokenId = token;
        emit book.tokenIdChanged();
    }

    static void quote(OrderBook &book, double bid, double ask)
    {
        const auto side = [](double price) {
            return price > 0 ? QJsonArray{QJsonObject{{"price", price}, {"size", 10}}} : QJsonArray{};
        };
        QVERIFY(book.applySnapshot({{"bids", side(bid)}, {"asks", side(ask)}}, true));
    }

    struct Fixture {
        Network network;
        PriceHistory history{nullptr, &network};
        OrderBook a, b;
        PairAnalytics pair{a, b, history};

        Fixture()
        {
            selectToken(a, "11");
            selectToken(b, "22");
        }
    };

private slots:
    void quoteValidityAndReset()
    {
        Fixture f;
        auto &pair = f.pair;
        QVERIFY(pair.paired());
        quote(f.a, 0.39, 0.41);
        QVERIFY(std::isnan(pair.spread()));
        quote(f.b, 0.19, 0.21);
        QCOMPARE(pair.midA(), 0.4);
        QCOMPARE(pair.midB(), 0.2);
        QCOMPARE(pair.spread(), std::log(2.));
        pair.sample(100);
        pair.sample(100);
        QCOMPARE(pair.liveCount(), 1);
        quote(f.b, 0.79, 0.81);
        QCOMPARE(pair.spread(), -std::log(2.));
        f.b.setStatus("reconnecting", {});
        QVERIFY(std::isnan(pair.spread()));
        QCOMPARE(pair.liveCount(), 0);
        f.b.setStatus("polling", {});
        pair.sample(101);
        QCOMPARE(pair.liveCount(), 1);
        for (const auto sides : {QPointF(0, .4), QPointF(.4, 0), QPointF(.5, .4)}) {
            quote(f.a, sides.x(), sides.y());
            pair.sample(102);
            QVERIFY(std::isnan(pair.spread()));
            QCOMPARE(pair.liveCount(), 0);
        }
        quote(f.a, .79, .81);
        QCOMPARE(pair.spread(), 0.);
        pair.sample(103);
        QCOMPARE(pair.liveCount(), 1);
        selectToken(f.a, "22");
        quote(f.a, .39, .41);
        QVERIFY(pair.duplicate() && !pair.paired() && !pair.loading());
        QVERIFY(std::isnan(pair.spread()));
        QCOMPARE(pair.liveCount(), 0);
        pair.refresh();
        QVERIFY(f.network.replies.isEmpty());
        f.a.clear();
        QVERIFY(!pair.duplicate() && !pair.paired());
    }

    void pearsonAndConstantPrices()
    {
        Fixture f;
        auto &pair = f.pair;
        // Each side is balanced. 16 matching signs, 4 opposite, r = (16 - 4) / 20.
        for (int i = 0; i < 20; ++i) {
            const double x = i < 10 ? .6 : .4;
            const double y = i < 8 || i >= 18 ? .7 : .3;
            quote(f.a, x - .01, x + .01);
            quote(f.b, y - .01, y + .01);
            pair.sample(i);
            if (i == 18) QVERIFY(std::isnan(pair.live()));
        }
        QCOMPARE(pair.liveCount(), 20);
        QCOMPARE(pair.live(), .6);
        pair.setReturns(true);
        QCOMPARE(pair.liveCount(), 19);
        QVERIFY(std::isnan(pair.live()));
        pair.setReturns(false);
        QCOMPARE(pair.live(), .6);

        selectToken(f.b, "23");
        for (int i = 0; i < 25; ++i) {
            const double w = i % 2 ? .01 : .02;
            quote(f.a, .39 + w, .42 + w);
            quote(f.b, .2 - w, .2 + w);
            pair.sample(i);
        }
        QCOMPARE(pair.liveCount(), 25);
        QVERIFY(std::isnan(pair.live()));
        pair.setReturns(true);
        QVERIFY(std::isnan(pair.live()));
    }

    void windowsAndGaps()
    {
        Fixture f;
        auto &pair = f.pair;
        // A single tick of variation is sufficient, despite nearly equal levels.
        for (int i = 0; i <= 900; ++i) {
            const double d = i % 2 ? .0001 : 0.;
            quote(f.a, .4999 + d, .5001 + d);
            quote(f.b, .4999 - d, .5001 - d);
            pair.sample(i);
        }
        QCOMPARE(pair.liveCount(), 300);
        QVERIFY(std::abs(pair.live() + 1.) < 1e-10);
        pair.setMinutes(15);
        QCOMPARE(pair.liveCount(), 900);
        pair.setReturns(true);
        QCOMPARE(pair.liveCount(), 900); // Endpoint before the window supplies the first return.
        pair.setMinutes(60);
        QCOMPARE(pair.liveCount(), 900);
        pair.sample(902); // No observation at 901, so no return ending at 902.
        QCOMPARE(pair.liveCount(), 900);
        pair.sample(903);
        QCOMPARE(pair.liveCount(), 901);
        pair.sample(3602);
        QCOMPARE(pair.liveCount(), 899); // 3..900, plus 903.
        pair.setReturns(false);
        QCOMPARE(pair.liveCount(), 901);
        pair.setMinutes(2);
        QCOMPARE(pair.minutes(), 60);
        pair.sample(50); // A backwards clock jump starts a new sample set.
        QCOMPARE(pair.liveCount(), 1);
        QVERIFY(std::isnan(pair.live()));
    }

    void logReturns()
    {
        Fixture f;
        // A * B is constant. The log returns are exact opposites, but neither
        // the prices nor their arithmetic percentage changes are collinear.
        constexpr double levels[] = {.1, .2, .8, .4};
        for (int i = 0; i < 21; ++i) {
            const double x = levels[i % 4], y = .08 / x;
            quote(f.a, x - .01, x + .01);
            quote(f.b, y - .01, y + .01);
            f.pair.sample(i);
        }
        QVERIFY(f.pair.live() > -.99);
        f.pair.setReturns(true);
        QCOMPARE(f.pair.liveCount(), 20);
        QCOMPARE(f.pair.live(), -1.);
    }

    void alignedHistory()
    {
        Fixture f;
        auto &pair = f.pair;
        pair.refresh();
        QCOMPARE(f.network.replies.size(), 2);
        const auto start = QUrlQuery(f.network.last->url()).queryItemValue("start").toLongLong();
        const int step = pair.stepMinutes() * 60;
        for (int side : {1, 0}) {
            QJsonArray data;
            for (int i = 0; i < 27; ++i) {
                if (i == (side ? 5 : 9)) continue;
                const double price = (i == 13 && side) ? 0. : (.2 + .02 * (i % 3)) * (side + 1);
                data.append(QJsonObject{{"timestamp", start + i * step},
                                        {"price", price}, {"resolution_seconds", step}});
            }
            // Even if both tokens have a final off-grid tick, it is not a shared grid price.
            data.append(QJsonObject{{"timestamp", start + 26 * step + 1},
                                    {"price", .9}, {"resolution_seconds", 0}});
            f.network.replies[side]->finish(200, QJsonDocument(QJsonObject{
                {"data", data}, {"pagination", QJsonObject{{"has_more", false}}}}).toJson());
            if (side == 1) QVERIFY(pair.loading() && pair.series().isEmpty());
        }
        QVERIFY(!pair.loading() && pair.error().isEmpty());
        QCOMPARE(pair.historyCount(), 24);
        QCOMPARE(pair.historical(), 1.);
        QCOMPARE(pair.series().size(), 24);
        QCOMPARE(pair.series().at(5).toPointF().x(), double(start + 6 * step));
        for (const auto &point : pair.series())
            QCOMPARE(point.toPointF().y(), std::log(.5));
        pair.setReturns(true);
        QCOMPARE(pair.historyCount(), 20); // 23 differences, minus three noncontiguous intervals.
        QCOMPARE(pair.historical(), 1.);
        QCOMPARE(pair.series().size(), 24);
        QCOMPARE(f.network.replies.size(), 2);
        pair.setDays(3);
        QCOMPARE(pair.days(), 7);
        pair.setDays(1);
        QCOMPARE(pair.stepMinutes(), 1);
        QVERIFY(pair.loading() && pair.series().isEmpty());
        QCOMPARE(pair.historyCount(), 0);
        QVERIFY(std::isnan(pair.historical()));
        pair.refresh();
        f.network.last->finish(503);
        QVERIFY(!pair.loading() && !pair.error().isEmpty());
        pair.setDays(30);
        QCOMPARE(pair.stepMinutes(), 30);
        QVERIFY(pair.loading() && pair.error().isEmpty());
        pair.refresh();
        auto *old = f.network.last;
        selectToken(f.a, "12");
        QVERIFY(old->cancelled);
        old->finish(503);
        QVERIFY(pair.error().isEmpty() && pair.series().isEmpty());
    }
};

QTEST_GUILESS_MAIN(OrderBookTest)
#include "pairanalytics_test.moc"
