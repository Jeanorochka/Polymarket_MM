#include "holdings.h"
#include "orderbook.h"
#include "session.h"
#include "testnetwork.h"
#include "trading.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>
#include <memory>
#include <vector>

namespace {
const QString wallet = "0x" + QString(40, 'a');
const QString otherWallet = "0x" + QString(40, 'b');
const QString conditionA = "0x" + QString(64, 'c');
const QString conditionB = "0x" + QString(64, 'd');
const QString yes = QString(76, '1') + "1";
const QString no = QString(76, '1') + "2";

QJsonObject row(const QString &token, double size, const QString &condition = conditionA)
{
    return {{"proxy_wallet", wallet}, {"condition_id", condition}, {"token_id", token},
            {"current_size", size}, {"total_size", 999.}, {"current_value", 17.}};
}

QByteArray page(const QJsonArray &rows, const QString &cursor = {})
{
    const QJsonObject pagination{{"has_more", !cursor.isEmpty()},
                                 {"next_cursor", cursor.isEmpty() ? QJsonValue::Null : QJsonValue(cursor)}};
    return QJsonDocument(QJsonObject{{"data", rows}, {"pagination", pagination}}).toJson();
}

struct Fixture
{
    TestNetwork marketNet, net;
    MarketResolver first{marketNet}, second{marketNet};
    Session a{first}, b{second};
    OrderBook left;
    Trading trading{a, left};
    Holdings holdings{a, b, trading, &net};

    void load(Session &session, const QString &condition = conditionA, QJsonArray tokens = {})
    {
        if (tokens.isEmpty()) tokens = condition == conditionB ? QJsonArray{"21", "22"} : QJsonArray{yes, no};
        const QJsonObject market{{"conditionId", condition}, {"slug", "test"},
                                 {"outcomes", QJsonArray{"Yes", "No"}}, {"clobTokenIds", tokens}};
        session.open("https://polymarket.com/market/test");
        marketNet.last->finish(200, QJsonDocument(market).toJson());
    }
};
}

// Reuse the same isolated signer fixture access as trading_pair_test.
class OrderBookTest : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;
    static void setWallet(Fixture &f, const QString &address)
    {
        f.trading.m_op = "list"; // No worker should run while switching outcomes.
        f.trading.m_wallet = address;
        emit f.trading.changed();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(settings.isValid());
        QCoreApplication::setOrganizationName("Test");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    }

    void twoOutcomes()
    {
        Fixture f;
        f.load(f.a);
        f.load(f.b, conditionB);
        QVERIFY(!f.net.last);
        setWallet(f, wallet);
        QVERIFY(f.net.last);
        const auto url = f.net.last->url();
        QCOMPARE(url.host(), "data-api.polymarket.com");
        QCOMPARE(url.path(), "/v2/positions");
        QUrlQuery query(url);
        QCOMPARE(query.queryItemValue("user"), wallet);
        QCOMPARE(query.queryItemValue("status"), "OPEN");
        QCOMPARE(query.queryItemValue("filter_amount"), "0");
        QCOMPARE(query.queryItemValue("condition"), conditionA + "," + conditionB);
        f.net.last->finish(200, page({row(no, 84.), row(yes, .000001), row("21", 8.31, conditionB)}));
        QVERIFY(!f.holdings.failed());
        QVERIFY(f.holdings.updatedAt().isValid());
        QCOMPARE(f.holdings.positions().size(), 2);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), .000001);
        QCOMPARE(f.holdings.positions().value("21").toDouble(), 8.31);
        f.b.selectOutcome(1);
        QVERIFY(f.holdings.positions().isEmpty());
        f.net.last->finish(200, page({row(yes, 6), row("21", 8.31, conditionB)}));
        QVERIFY(f.holdings.positions().contains("22"));
        QCOMPARE(f.holdings.positions().value("22").toDouble(), 0.);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 6.);
    }

    void sharedMarketAndPagination()
    {
        Fixture f;
        setWallet(f, wallet);
        QVERIFY(!f.net.last);
        f.load(f.a);
        auto *first = f.net.last;
        f.load(f.b);
        QCOMPARE(f.net.last, first);
        f.b.selectOutcome(1);
        QCOMPARE(QUrlQuery(f.net.last->url()).queryItemValue("condition"), conditionA);
        const QString cursor = "a%+b/c&d=";
        f.net.last->finish(200, page({row(yes, 3.25)}, cursor));
        QVERIFY(f.holdings.positions().isEmpty());
        QUrlQuery query(f.net.last->url());
        QCOMPARE(query.queryItemValue("user"), wallet);
        QCOMPARE(query.queryItemValue("condition"), conditionA);
        QCOMPARE(query.queryItemValue("cursor", QUrl::FullyDecoded), cursor);
        f.net.last->finish(200, page({row(no, 2.)}));
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 3.25);
        QCOMPARE(f.holdings.positions().value(no).toDouble(), 2.);
        emit f.trading.finished("place", true);
        f.net.last->finish(200, page({}));
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 0.);
        QCOMPARE(f.holdings.positions().value(no).toDouble(), 0.);
    }

    void ignoresLateReplies()
    {
        Fixture f;
        setWallet(f, wallet);
        f.load(f.a);
        auto *old = f.net.last;
        f.a.selectOutcome(1);
        QVERIFY(old->cancelled);
        f.net.last->finish(200, page({row(no, 42.)}));
        old->finish(200, page({row(yes, 17.)}));
        QCOMPARE(f.holdings.positions().value(no).toDouble(), 42.);
        f.holdings.refresh();
        old = f.net.last;
        setWallet(f, otherWallet);
        QVERIFY(f.holdings.positions().isEmpty());
        QVERIFY(old->cancelled);
        old->finish(200, page({row(no, 14.)}));
        QVERIFY(f.holdings.positions().isEmpty());
        f.net.last->finish(200, page({row(no, 14.)})); // Wrong wallet in current response.
        QVERIFY(f.holdings.failed());
        QVERIFY(f.holdings.positions().isEmpty());
        f.holdings.refresh();
        old = f.net.last;
        setWallet(f, {});
        QVERIFY(old->cancelled);
        QVERIFY(f.holdings.positions().isEmpty());
        QVERIFY(!f.holdings.failed());
    }

    void invalidResponsesAreNotZero()
    {
        Fixture f;
        f.load(f.a);
        setWallet(f, wallet);
        f.net.last->finish(200, page({row(yes, 1.)}));
        for (const auto &response : {page({row(yes, -1.)}), page({row(yes, 3., conditionB)}),
                                     page({row(yes, 2.), row(yes, 2.)}), QByteArray(R"({"data":[]})"),
                                     QByteArray(R"({"data":[],"pagination":{"has_more":true}})")}) {
            f.holdings.refresh();
            f.net.last->finish(200, response);
            QVERIFY(f.holdings.failed());
            QVERIFY(!f.holdings.updatedAt().isValid());
            QVERIFY(f.holdings.positions().isEmpty());
        }
        f.holdings.refresh();
        f.net.last->finish(200, page({row(yes, 3.)}, "a"));
        f.net.last->finish(200, page({}, "b"));
        f.net.last->finish(200, page({}, "a"));
        QVERIFY(f.holdings.failed());
        QVERIFY(f.holdings.positions().isEmpty());
        f.holdings.refresh();
        f.net.last->finish(200, page({row(yes, 1.)}, "cursor"));
        f.net.last->finish(503);
        QVERIFY(f.holdings.failed());
        QVERIFY(f.holdings.positions().isEmpty());
        f.holdings.refresh();
        f.net.last->finish(200, page({}));
        QVERIFY(!f.holdings.failed());
        QVERIFY(f.holdings.positions().contains(yes));
    }

    void missingCondition()
    {
        Fixture f;
        f.load(f.a, {});
        f.load(f.b, conditionB);
        setWallet(f, wallet);
        QVERIFY(!QUrlQuery(f.net.last->url()).hasQueryItem("condition"));
        f.net.last->finish(200, page({row(yes, .02), row("21", .03, conditionB)}));
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), .02);
        QCOMPARE(f.holdings.positions().value("21").toDouble(), .03);
        f.b.close();
        auto *pending = f.net.last;
        f.a.close();
        QVERIFY(pending->cancelled);
        QVERIFY(f.holdings.positions().isEmpty());
    }

    void sharedWindowAndDisconnection()
    {
        Fixture f;
        MarketResolver resolver(f.marketNet);
        Session window(resolver);
        f.load(f.a);
        setWallet(f, wallet);
        auto *first = f.net.last;
        f.load(window);
        f.holdings.addWindow(window);
        f.holdings.addWindow(window);
        QCOMPARE(f.net.last, first);
        first->finish(200, page({row(yes, 3.25)}));
        QCOMPARE(f.holdings.positions().size(), 1);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 3.25);
        window.selectOutcome(1);
        QCOMPARE(QUrlQuery(f.net.last->url()).queryItemValue("condition"), conditionA);
        f.net.last->finish(200, page({row(yes, 3.25), row(no, 4.)}));
        QCOMPARE(f.holdings.positions().size(), 2);
        QCOMPARE(f.holdings.positions().value(no).toDouble(), 4.);
        f.holdings.removeWindow(window);
        auto *mainOnly = f.net.last;
        f.holdings.removeWindow(window);
        f.load(window, conditionB);
        QCOMPARE(f.net.last, mainOnly);
        mainOnly->finish(200, page({row(yes, 1.)}));
        QCOMPARE(f.holdings.positions().size(), 1);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 1.);
        {
            Session temporary(resolver);
            f.holdings.addWindow(temporary);
            f.load(temporary, conditionB);
            first = f.net.last;
            QVERIFY(QUrlQuery(first->url()).queryItemValue("condition").contains(conditionB));
        }
        QVERIFY(first->cancelled);
        f.net.last->finish(200, page({row(yes, 5.)}));
        first->finish(200, page({row("21", 42., conditionB)}));
        QCOMPARE(f.holdings.positions().size(), 1);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 5.);
    }

    void thirtyWindowsAndTwoMainBooks()
    {
        Fixture f;
        f.load(f.a);
        f.load(f.b, conditionB);
        MarketResolver resolver(f.marketNet);
        std::vector<std::unique_ptr<Session>> windows;
        const auto condition = [](int i) {
            return QString("0x%1").arg(i + 1, 64, 16, QLatin1Char('0'));
        };
        for (int i = 0; i < 30; ++i) {
            auto &window = *windows.emplace_back(std::make_unique<Session>(resolver));
            f.load(window, condition(i), {QString::number(100 + i * 2), QString::number(101 + i * 2)});
            f.holdings.addWindow(window);
        }
        QVERIFY(!f.net.last);
        setWallet(f, wallet);
        QVERIFY(!QUrlQuery(f.net.last->url()).hasQueryItem("condition"));
        f.net.last->finish(200, page({row(yes, 4.), row("100", 6.5, condition(0)), row("999", 7.)}, "next"));
        QVERIFY(f.holdings.positions().isEmpty());
        QVERIFY(!QUrlQuery(f.net.last->url()).hasQueryItem("condition"));
        f.net.last->finish(200, page({row("158", 8.25, condition(29))}));
        QCOMPARE(f.holdings.positions().size(), 32);
        QCOMPARE(f.holdings.positions().value(yes).toDouble(), 4.);
        QCOMPARE(f.holdings.positions().value("100").toDouble(), 6.5);
        QCOMPARE(f.holdings.positions().value("158").toDouble(), 8.25);
        QVERIFY(!f.holdings.positions().contains("999"));
        windows.resize(19);
        QVERIFY(!QUrlQuery(f.net.last->url()).hasQueryItem("condition")); // 21 markets
        windows.pop_back();
        QCOMPARE(QUrlQuery(f.net.last->url()).queryItemValue("condition").split(',').size(), 20);
        setWallet(f, {});
        QVERIFY(f.net.last->cancelled);
        QVERIFY(f.holdings.positions().isEmpty());
    }
};

QTEST_GUILESS_MAIN(OrderBookTest)
#include "holdings_test.moc"

