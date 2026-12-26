#include "orderbook.h"
#include "session.h"
#include "testnetwork.h"
#include "trading.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <array>
#include <memory>

// Separate test binary using the same offline book/worker fixture access as book_test.
class OrderBookTest : public QObject
{
    Q_OBJECT

    QTemporaryDir settings;

    static void load(TestNetwork &net, Session &session, OrderBook &book, bool second)
    {
        connect(&session, &Session::watch, &book, [&book, second](const QString &token) {
            book.clear();
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.applySnapshot({{"bids", QJsonArray{}},
                                {"asks", QJsonArray{QJsonObject{{"price", second ? 0.4 : 0.6}, {"size", 10}}}},
                                {"tick_size", "0.01"}}, true);
        });
        session.open("https://polymarket.com/market/test");
        net.last->finish(200, second
            ? R"({"conditionId":"b","outcomes":["Yes","No"],"clobTokenIds":["21","22"]})"
            : R"({"conditionId":"a","outcomes":["Yes","No"],"clobTokenIds":["11","12"]})");
    }

private slots:
    void initTestCase()
    {
        QVERIFY(settings.isValid());
        QCoreApplication::setOrganizationName("Test");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    }

    void suggestedCents()
    {
        OrderBook book;
        book.m_tokenId = "11";
        const auto levels = [](double price) {
            return price > 0 ? QJsonArray{QJsonObject{{"price", price}, {"size", 10}}} : QJsonArray{};
        };
        const auto snapshot = [&](double bid, double ask, double tick) {
            return book.applySnapshot({{"bids", levels(bid)}, {"asks", levels(ask)},
                                       {"tick_size", tick}}, true);
        };

        QCOMPARE(book.suggestedCents(true), 0.);
        QVERIFY(snapshot(0.41, 0.43, 0)); // No known tick.
        QCOMPARE(book.suggestedCents(false), 0.);
        QVERIFY(snapshot(0.41, 0.42, 0.01)); // A one-tick spread reaches the opposite side.
        QCOMPARE(book.suggestedCents(true), 42.);
        QCOMPARE(book.suggestedCents(false), 41.);
        QVERIFY(snapshot(0.5123, 0.5189, 0.0001));
        QCOMPARE(book.suggestedCents(true), 51.24);
        QCOMPARE(book.suggestedCents(false), 51.88);
        book.m_buy[5125] = 10;
        QCOMPARE(book.suggestedCents(true), 51.24); // Until the new level is displayed.
        book.publish();
        QCOMPARE(book.suggestedCents(true), 51.26);
        book.handleMessage(R"({"event_type":"tick_size_change","asset_id":"11","new_tick_size":"0.001"})");
        QCOMPARE(book.suggestedCents(true), 0.); // Existing levels are off the new grid.
        QCOMPARE(book.suggestedCents(false), 0.);

        QVERIFY(snapshot(0, 0.751, 0.001));
        QCOMPARE(book.suggestedCents(true), 0.);
        QCOMPARE(book.suggestedCents(false), 75.);
        QVERIFY(snapshot(0.249, 0, 0.001));
        QCOMPARE(book.suggestedCents(true), 25.);
        QCOMPARE(book.suggestedCents(false), 0.);
        book.setStatus("reconnecting", {});
        QCOMPARE(book.suggestedCents(true), 0.);
        QVERIFY(snapshot(0.99, 0, 0.01));
        QCOMPARE(book.suggestedCents(true), 0.);
        QVERIFY(snapshot(0, 0.01, 0.01));
        QCOMPARE(book.suggestedCents(false), 0.);
    }

    void allOrdersScope()
    {
        TestNetwork net;
        MarketResolver ra(net), rb(net);
        Session a(ra), b(rb);
        OrderBook left, right;
        bool leaked = false;
        Trading trading(a, left);
        trading.setSecondMarket(b, right);
        load(net, a, left, false);
        load(net, b, right, true);
        trading.m_wallet = "mock";
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys
reads=0
for line in sys.stdin:
    r=json.loads(line)
    assert r["op"]=="list"  # No cancel or replacement should reach the worker.
    if r.get("allOrders"):
        assert not r.get("asset") and not r.get("condition")
        reads+=1
        rows=[dict(asset=asset,orderId=key,title=key,outcome="Yes",side="BUY",
                   price="0.35",size="10",matched="1" if reads==1 else "3",editable=True)
              for asset,key in [("11","order-a"),("21","order-b")]]
    else:
        assert (r["asset"],r["condition"])==("11","a")
        rows=[dict(orderId="local-a")]
    print(json.dumps(dict(id=r["id"],ok=True,orders=rows)),flush=True)
)PY");
        connect(&trading, &Trading::ordersChanged, &trading, [&] {
            for (const auto &row : trading.orders())
                if (row.toMap().contains("asset") != trading.allOrders()) leaked = true;
        });
        trading.refresh();
        QCOMPARE(trading.task(), "list");
        trading.setAllOrders(true); // A's reply is still pending.
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(!leaked);
        QCOMPARE(trading.orders().size(), 2);
        const auto row = trading.orders().at(1).toMap();
        QCOMPARE(row.value("orderId").toString(), "order-b");
        QVERIFY(!trading.beginOrderEdit("11", "order-b"));
        trading.cancelOrder("11", "order-b");
        QVERIFY(trading.task().isEmpty());
        QVERIFY(trading.beginOrderEdit("21", "order-b"));
        QCOMPARE(trading.editBook(), static_cast<QObject *>(&right));
        QCOMPARE(trading.activeLeg(), 0);
        QVERIFY(!trading.prepareChange("11", row, "39", "9", true));
        QVERIFY(!trading.prepareChange("21", row, "40", "9", true)); // Crosses B, not A.
        QVERIFY(trading.prepareChange("21", row, "39", "9", true));
        trading.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.orders().at(1).toMap().value("matched").toString(), "3");
        trading.submit(); // A partial fill invalidated the reviewed remainder.
        QVERIFY(trading.task().isEmpty());
        QVERIFY(trading.m_draft.isEmpty());
        QVERIFY(!trading.prepareChange("21", row, "39", "9", true));
        QVERIFY(trading.prepareChange("21", trading.orders().at(1).toMap(), "39", "7", true));

        trading.refresh();
        QCOMPARE(trading.task(), "list");
        trading.setAllOrders(false); // The pending account-wide reply must be discarded too.
        QVERIFY(trading.m_draft.isEmpty());
        QVERIFY(trading.orders().isEmpty());
        QVERIFY(!trading.ordersReady());
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(!leaked);
        QCOMPARE(trading.activeLeg(), 0);
        QCOMPARE(trading.orders().size(), 1);
        QCOMPARE(trading.orders().first().toMap().value("orderId").toString(), "local-a");
        QCOMPARE(trading.instrumentOrders(), trading.orders());
    }

    void detachedOrders()
    {
        TestNetwork net;
        MarketResolver ra(net), rb(net);
        Session a(ra), b(rb);
        OrderBook left, right;
        Trading trading(a, left);
        trading.setSecondMarket(b, right);
        load(net, a, left, false);
        load(net, b, right, true);
        trading.m_wallet = "mock";
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys
def row(asset,key,price):
    return dict(asset=asset,orderId=key,title=key,outcome="Yes",side="BUY",
                price=price,size="10",matched="0",editable=True)
orders=[row("11","a","0.51"),row("21","b","0.34")]
for line in sys.stdin:
    r=json.loads(line)
    reply=dict(id=r["id"],ok=True,message="",unknown=False)
    if r["op"]=="list":
        assert r["allOrders"] and not r.get("asset")
        reply.update(orders=orders)
    elif r["op"]=="place":
        assert (r["asset"],r["price"],r["size"])==("21","0.3900","10")
        orders.append(row("21","new-b","0.39"))
        reply.update(orderId="new-b")
    elif r["op"]=="replace":
        assert (r["asset"],r["orderId"],r["price"])==("11","a","0.5500")
        orders[0]=row("11","new-a","0.55")
        reply.update(orderId="new-a")
    else:
        assert (r["op"],r["asset"],r["orderId"])==("cancel","21","b")
        orders.pop(1)
        reply.update(orderId="b")
    print(json.dumps(reply),flush=True)
)PY");
        trading.setAllOrders(true);
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        const auto all = trading.orders();
        QCOMPARE(all.size(), 2);
        QCOMPARE(trading.instrumentOrders(), QVariantList{all[0]});
        QSignalSpy localChanges(&trading, &Trading::instrumentOrdersChanged);
        QSignalSpy fullChanges(&trading, &Trading::ordersChanged);
        QVERIFY(trading.prepare("11", "BUY", "55", "5", true));
        trading.refresh();
        QCOMPARE(trading.task(), "list");
        QVERIFY(trading.selectLeg(1));
        QVERIFY(trading.m_draft.isEmpty());
        QCOMPARE(trading.instrumentOrders(), QVariantList{all[1]});
        QCOMPARE(localChanges.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(trading.task().isEmpty(), 2500);
        QVERIFY(trading.prepareChange("21", all[1].toMap(), "39", "10", true));
        b.selectOutcome(1);
        QVERIFY(trading.m_draft.isEmpty());
        QVERIFY(trading.instrumentOrders().isEmpty());
        QVERIFY(trading.ordersReady());
        b.selectOutcome(0);
        QCOMPARE(trading.instrumentOrders(), QVariantList{all[1]});
        QCOMPARE(trading.orders(), all);
        QCOMPARE(fullChanges.count(), 0);

        // The detached account list stays available for local operations.
        trading.place("21", "BUY", "39", "10", true);
        QCOMPARE(trading.task(), "place");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().size() == 3 && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.instrumentOrders().size(), 2);
        QVERIFY(trading.selectLeg(0));
        QVERIFY(!trading.prepareChange("21", all[1].toMap(), "39", "10", true));
        QVERIFY(trading.prepareChange("11", all[0].toMap(), "55", "10", true));
        trading.submit();
        QCOMPARE(trading.task(), "replace");
        QTRY_VERIFY_WITH_TIMEOUT(trading.receipt() == "new-a" && trading.ordersReady() && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.instrumentOrders().first().toMap().value("orderId").toString(), "new-a");
        QVERIFY(trading.selectLeg(1));
        trading.cancelOrder("21", "b");
        QCOMPARE(trading.task(), "cancel");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().size() == 2 && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.instrumentOrders().size(), 1);
        QCOMPARE(trading.instrumentOrders().first().toMap().value("orderId").toString(), "new-b");

        // A borrowed book switches to an offline stand-in if its market changes.
        disconnect(&trading, &Trading::watchExtraBook, trading.m_extraBook, nullptr);
        connect(&trading, &Trading::watchExtraBook, &trading, [&](const QString &asset) {
            trading.m_extraBook->m_tokenId = asset;
            trading.m_extraBook->applySnapshot({{"bids", QJsonArray{}}, {"asks", QJsonArray{}},
                                                {"tick_size", "0.01"}}, true);
        });
        QVERIFY(trading.beginOrderEdit("11", "new-a"));
        QCOMPARE(trading.editBook(), static_cast<QObject *>(&left));
        QVERIFY(trading.prepareChange("11", trading.orders().first().toMap(), "56", "10", true));
        const auto reviewed = trading.m_draft;
        QVERIFY(!trading.selectLeg(0));
        QVERIFY(!trading.beginOrderEdit("21", "new-b"));
        QVERIFY(!trading.prepare("21", "BUY", "38", "10", true));
        b.selectOutcome(1);
        a.selectOutcome(1);
        QCOMPARE(trading.editBook(), static_cast<QObject *>(trading.m_extraBook));
        QCOMPARE(trading.m_extraBook->tokenId(), "11");
        QCOMPARE(trading.m_draft, reviewed);
        QVERIFY(trading.valid(reviewed));
        trading.endOrderEdit();
        QVERIFY(trading.m_draft.isEmpty());
        QVERIFY(trading.m_extraBook->tokenId().isEmpty());
        QVERIFY(trading.selectLeg(0));
    }

    void windowSlots()
    {
        TestNetwork net;
        MarketResolver ra(net), rb(net);
        Session a(ra), b(rb);
        OrderBook left, right;
        Trading trading(a, left);
        trading.setSecondMarket(b, right);
        load(net, a, left, false);
        struct Window {
            MarketResolver resolver;
            Session session{resolver};
            OrderBook book;
            explicit Window(TestNetwork &net) : resolver(net) {}
        };
        std::array<std::unique_ptr<Window>, 30> windows;
        for (int i = 0; i < 30; ++i) {
            auto &w = windows[i];
            w = std::make_unique<Window>(net);
            QVERIFY(trading.attachWindow(i + 2, w->session, w->book));
            QVERIFY(trading.selectLeg(i + 2));
            QCOMPARE(trading.activeLeg(), i + 2);
            QVERIFY(&trading.session() == &w->session);
            QVERIFY(&trading.book() == &w->book);
        }
        Window another(net);
        for (const int index : {-1, 0, 1, 2, 31, 32})
            QVERIFY(!trading.attachWindow(index, another.session, another.book));
        for (const int index : {-1, 0, 1, 32})
            QVERIFY(!trading.detachWindow(index));
        QVERIFY(!trading.selectLeg(32));

        auto &old = *windows[29];
        load(net, old.session, old.book, true);
        load(net, another.session, another.book, true);
        trading.m_wallet = "mock";
        QVERIFY(!trading.prepare("11", "BUY", "35", "10", true));
        QVERIFY(trading.prepare("21", "BUY", "35", "10", true));
        QVERIFY(trading.detachWindow(31));
        QCOMPARE(trading.activeLeg(), 0);
        QVERIFY(trading.m_draft.isEmpty());
        QVERIFY(!trading.selectLeg(31));
        QVERIFY(!trading.detachWindow(31));
        QVERIFY(trading.attachWindow(31, another.session, another.book));
        QVERIFY(trading.selectLeg(31));
        QVERIFY(trading.prepare("21", "BUY", "35", "10", true));
        const auto reviewed = trading.m_draft;
        old.session.selectOutcome(1);
        windows[29].reset();
        QCOMPARE(trading.activeLeg(), 31);
        QCOMPARE(trading.m_draft, reviewed);
        QVERIFY(trading.detachWindow(31));
        QVERIFY(trading.selectLeg(2));
        windows[0].reset(); // Unexpected destruction must not leave the signer pointing to freed storage.
        QCOMPARE(trading.activeLeg(), 0);
        QVERIFY(!trading.selectLeg(2));
        QVERIFY(trading.prepare("11", "BUY", "55", "5", true));
    }

    void windowOrders()
    {
        TestNetwork net;
        MarketResolver ra(net), rw(net);
        Session a(ra), window(rw);
        OrderBook left, other;
        Trading trading(a, left);
        load(net, a, left, false);
        load(net, window, other, true);
        QVERIFY(trading.attachWindow(31, window, other));
        trading.m_wallet = "mock";
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys
for line in sys.stdin:
    r=json.loads(line)
    reply=dict(id=r["id"],ok=True,message="",unknown=False)
    if r["op"]=="list":
        assert r.get("allOrders")
        reply.update(orders=[dict(asset=asset,orderId=asset,side="BUY",price="0.35",size="10",
                                  matched="0",editable=True) for asset in ["11","21"]])
    else:
        assert (r["op"],r["asset"],r["price"])==("place","21","0.3900")
        reply.update(orderId="mock-window")
    print(json.dumps(reply),flush=True)
)PY");
        trading.setAllOrders(true);
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(trading.selectLeg(31));
        const auto rows = trading.instrumentOrders();
        QCOMPARE(rows.size(), 1);
        const auto row = rows.first().toMap();
        QCOMPARE(row.value("asset").toString(), "21");
        trading.place("21", "BUY", "39", "10", true);
        QCOMPARE(trading.task(), "place");
        QVERIFY(!trading.selectLeg(0));
        QVERIFY(!trading.detachWindow(31));
        QCOMPARE(trading.activeLeg(), 31);
        QTRY_VERIFY_WITH_TIMEOUT(trading.receipt() == "mock-window" && trading.ordersReady()
                                 && trading.task().isEmpty(), 2500);

        disconnect(&trading, &Trading::watchExtraBook, trading.m_extraBook, nullptr);
        QSignalSpy borrowed(&trading, &Trading::watchExtraBook);
        QVERIFY(trading.beginOrderEdit("21", "21"));
        QCOMPARE(trading.editBook(), static_cast<QObject *>(&other));
        QVERIFY(trading.prepareChange("21", row, "38", "10", true));
        const auto reviewed = trading.m_draft;
        QVERIFY(trading.detachWindow(31));
        QCOMPARE(trading.activeLeg(), 0);
        QCOMPARE(trading.instrumentOrders().first().toMap()["asset"].toString(), "11");
        QCOMPARE(trading.editBook(), static_cast<QObject *>(trading.m_extraBook));
        QCOMPARE(borrowed.count(), 1);
        QCOMPARE(borrowed.first().first().toString(), "21");
        QCOMPARE(trading.m_draft, reviewed);
        QVERIFY(!trading.valid(reviewed)); // The borrowed asset has no new snapshot yet.
        trading.endOrderEdit();
        QVERIFY(!trading.selectLeg(31));
    }

    void switching()
    {
        TestNetwork net;
        MarketResolver ra(net), rb(net);
        Session a(ra), b(rb);
        OrderBook left, right;
        bool oldOrders = false;
        Trading trading(a, left);
        QCOMPARE(trading.activeLeg(), 0);
        QVERIFY(!trading.selectLeg(1));
        trading.setSecondMarket(b, right);
        QVERIFY(!trading.selectLeg(-1));
        QVERIFY(!trading.selectLeg(2));
        load(net, a, left, false);
        load(net, b, right, true);
        trading.m_wallet = "mock";
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys
for line in sys.stdin:
    r=json.loads(line)
    response=dict(id=r["id"],ok=True,message="",unknown=False)
    if r["op"]=="list":
        assert (r["asset"],r["condition"]) in [("11","a"),("22","b")]
        response.update(orders=[dict(orderId=r["asset"])], balance="12.34")
    else:
        assert r["op"]=="place" and r["asset"]=="22" and r["price"]=="0.3900"
        response.update(orderId="mock-22")
    print(json.dumps(response),flush=True)
)PY");
        QVERIFY(trading.prepare("11", "BUY", "55", "5", true));
        b.selectOutcome(1);
        QVERIFY(!trading.m_draft.isEmpty()); // The inactive book changed.
        QVERIFY(trading.selectLeg(0));
        QVERIFY(!trading.m_draft.isEmpty());
        QVERIFY(trading.selectLeg(1));
        QVERIFY(trading.m_draft.isEmpty());
        QCOMPARE(trading.activeLeg(), 1);
        QVERIFY(!trading.prepare("11", "BUY", "55", "5", true));
        QVERIFY(!trading.prepare("22", "BUY", "55", "5", true)); // Crosses B.
        QVERIFY(trading.prepare("22", "BUY", "39", "5", true));
        b.selectOutcome(0);
        QVERIFY(trading.m_draft.isEmpty());
        b.selectOutcome(1);

        QVERIFY(trading.selectLeg(0));
        trading.refresh();
        QCOMPARE(trading.task(), "list");
        connect(&trading, &Trading::ordersChanged, this, [&] {
            for (const auto &row : trading.orders())
                if (row.toMap().value("orderId") == "11") oldOrders = true;
        });
        QVERIFY(trading.selectLeg(1)); // A's list reply is still queued.
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(!oldOrders);
        QCOMPARE(trading.orders().first().toMap().value("orderId").toString(), "22");
        QCOMPARE(trading.balance(), "12.34");
        trading.cancelOrder("11", "11");
        QVERIFY(trading.task().isEmpty());
        QVERIFY(trading.prepare("22", "BUY", "39", "5", true));
        a.selectOutcome(1);
        QVERIFY(trading.ordersReady());
        trading.submit();
        QCOMPARE(trading.task(), "place");
        QVERIFY(!trading.selectLeg(0));
        QCOMPARE(trading.activeLeg(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(trading.receipt(), "mock-22", 2500);
        QVERIFY(trading.selectLeg(0));
        QVERIFY(trading.orders().isEmpty());
        QVERIFY(!trading.ordersReady());
        QCOMPARE(trading.balance(), "12.34");
    }
};

QTEST_GUILESS_MAIN(OrderBookTest)
#include "trading_pair_test.moc"
