#include "applanguage.h"
#include "spreadscanner.h"
#include "windowbooks.h"
#include "holdings.h"
#include "orderbook.h"
#include "session.h"
#include "pricehistory.h"
#include "tradehistory.h"
#include "pairanalytics.h"
#include <QUrlQuery>
#include <cmath>
#include "trading.h"
#include "testnetwork.h"

#include <QClipboard>
#include <QColor>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QTemporaryDir>
#include <QSettings>
#include <QFile>
#include <QDir>

namespace {
const QByteArray eventData = R"({
    "title":"Bitcoin price at the end of the month",
    "markets":[
        {"slug":"higher","question":"Will the Bitcoin price be above $100,000?",
        "outcomes":["Yes","No"],"clobTokenIds":["11","12"]},
        {"slug":"lower","question":"Will Bitcoin close below $90,000?",
        "outcomes":["Yes","No"],"clobTokenIds":["21","22"]}
    ]
})";

const QByteArray marketData = R"({
    "slug":"price","question":"Bitcoin Up or Down — December 26",
    "outcomes":["Up","Down"],"clobTokenIds":["31","32"]
})";

QString snapshot(const QString &token, int middle = 523)
{
    QJsonArray sell, buy;
    for (int i = 0; i < 29; ++i) {
        sell.append(QJsonObject{{"price", (middle + 1 + i) / 1000.0}, {"size", 80.75 + (i*(middle < 480 ? 237 : 313)) % 789}});
        buy.append(QJsonObject{{"price", (middle - 1 - i) / 1000.0}, {"size", 200.56 + (i*(middle < 480 ? 311 : 107)) % 456}});
    }
    const QJsonObject book{{"event_type", "book"}, {"asset_id", token}, {"bids", buy}, {"min_order_size", "5"},
                           {"asks", sell}, {"last_trade_price", middle / 1000.}, {"tick_size", "0.001"}};
    return QString::fromUtf8(QJsonDocument(QJsonArray{book}).toJson(QJsonDocument::Compact));
}

// Exercise the real market-channel parser and QML bindings, including batches
// containing several executions in the same second.
QString tapePrints(const QString &token, int middle, int count, qint64 latest, bool lastBuy)
{
    QJsonArray events;
    for (int i = count - 1; i >= 0; --i) {
        const bool buy = ((i * 3) % 13 < 7) == lastBuy;
        const int price = middle + (buy ? 1 : -1) - (i / 6) % 3;
        const double size = 10 + (i * 127 + middle) % 475 + (i % 3 ? 0. : .25);
        events.append(QJsonObject{{"event_type", "last_trade_price"}, {"asset_id", token},
            {"price", QString::number(price / 1000., 'f', 3)}, {"size", QString::number(size)},
            {"side", buy ? "BUY" : "SELL"}, {"timestamp", QString::number(latest - i * 780)}});
    }
    return QString::fromUtf8(QJsonDocument(events).toJson(QJsonDocument::Compact));
}

QQuickItem *itemByName(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *match = itemByName(child, name))
            return match;
    }
    return nullptr;
}

void capture(QQuickWindow *window, const QString &name)
{
    const auto dir = qEnvironmentVariable("POLYBOOK_TEST_IMAGES");
    if (dir.isEmpty())
        return;
    QTest::qWait(100);
    QVERIFY(window->grabWindow().save(dir + '/' + name + ".png"));
}
} // namespace

class OrderBookTest : public QObject
{
    Q_OBJECT
    struct HistoryNetwork : TestNetwork {
        QList<TestReply *> replies;
        QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *body) override
        {
            TestNetwork::createRequest(op, req, body);
            replies.append(last);
            return last;
        }
    };

    struct SecondMarket {
        TestNetwork net;
        MarketResolver resolver{net};
        Session session{resolver};
        OrderBook book;
        HistoryNetwork network;
        PriceHistory history{nullptr, &network};
        PairAnalytics analytics;
        HistoryNetwork accountNet;
        TradeHistory trades{nullptr, &accountNet};

        explicit SecondMarket(OrderBook &left) : analytics(left, book, history)
        {
            connect(&session, &Session::watch, &book, [this](const QString &token) {
                book.clear();
                if (token.isEmpty()) return;
                book.m_tokenId = token;
                emit book.tokenIdChanged();
                book.handleMessage(snapshot(token, 386));
            });
        }
    };

private slots:
    void streamingLevels()
    {
        OrderBook book;
        book.m_tokenId = "11";
        book.handleMessage(R"([{"event_type":"book","asset_id":"11",
            "bids":[{"price":"0.4","size":"50"},{"price":"0.42","size":"100"}],
            "asks":[{"price":"0.460","size":"25"},{"price":"0.44","size":"75"}]}])");
        QCOMPARE(book.bestBid(), 0.42);
        QCOMPARE(book.bestAsk(), 0.44);
        QCOMPARE(book.spread(), 0.02);
        QCOMPARE(book.bids().last().toMap()["total"].toDouble(), 150.0);
        QCOMPARE(book.bids().last().toMap()["cost"].toDouble(), 62.0);
        QCOMPARE(book.asks().last().toMap()["cost"].toDouble(), 44.5);
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"11","price":"0.4200","size":"45","side":"BUY"},
            {"asset_id":"22","price":"0.43","size":"9","side":"BUY"},
            {"asset_id":"11","price":"0.440","size":"0","side":"SELL"}]})");
        book.handleMessage(R"({"event_type":"last_trade_price","asset_id":"11","price":"0.43"})");
        book.handleMessage(R"({"event_type":"tick_size_change","asset_id":"11","new_tick_size":"0.001"})");
        book.publish();
        QCOMPARE(book.lastPrice(), 0.43);
        QCOMPARE(book.priceDecimals(), 1);
        QCOMPARE(book.bids().size(), 2);
        QCOMPARE(book.bids().first().toMap()["size"].toDouble(), 45.0);
        QCOMPARE(book.asks().size(), 1);
        QCOMPARE(book.spread(), 0.04);
        book.handleMessage(R"({"event_type":"market_resolved","assets_ids":["11","22"]})");
        QCOMPARE(book.state(), "error");
        QVERIFY(!book.hasSnapshot());
        QVERIFY(book.bids().isEmpty() && book.asks().isEmpty());
    }

    void sequenceRecovery()
    {
        OrderBook book;
        book.m_tokenId = "11";
        const auto first = QStringLiteral(R"({"event_type":"book","asset_id":"11","epoch":"a","seq":0,
            "bids":[{"price":"0.2","size":"10"}],"asks":[]})");
        const auto changes = QStringLiteral(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"11","side":"BUY","price":"0.21","size":"2","epoch":"a","seq":1},
            {"asset_id":"11","side":"BUY","price":"0.21","size":"0","epoch":"a","seq":1}]})");
        book.handleMessage(first);
        book.handleMessage(changes);
        book.handleMessage(first);  // Older snapshot and duplicate delta are ignored.
        book.publish();
        QCOMPARE(book.bestBid(), 0.21);
        QCOMPARE(book.spread(), -1.0);
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"11","side":"BUY","price":"0.23","size":"2","epoch":"a","seq":2},
            {"asset_id":"11","side":"BUY","price":"0.24","size":"2","epoch":"a","seq":4}]})");
        book.publish();
        QVERIFY(book.stale());
        QCOMPARE(book.bestBid(), 0.21);
        book.handleMessage(changes);
        book.publish();
        QVERIFY(book.stale());
        book.handleMessage(first);
        QVERIFY(!book.stale());
        QCOMPARE(book.bestBid(), 0.2);
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"11","side":"BUY","price":"0.25","size":"2","epoch":"b","seq":1}]})");
        QVERIFY(book.stale());
        book.handleMessage(snapshot("11"));
        book.handleMessage(R"({"event_type":"book","asset_id":"11","bids":[{"size":"5"}],"asks":[]})");
        QVERIFY(book.stale());
        QCOMPARE(book.bestBid(), 0.522);
    }

    void restFallback()
    {
        TestNetwork net;
        OrderBook book(nullptr, &net);
        book.m_tokenId = "11";
        book.requestSnapshot();
        QVERIFY(net.last);
        QCOMPARE(net.last->url(), QUrl("https://clob.polymarket.com/book?token_id=11"));
        net.last->finish(200, R"({"asset_id":"11","bids":[{"price":"0.12","size":"40"}],"asks":[]})");
        QCOMPARE(book.state(), "polling");
        QCOMPARE(book.bestBid(), 0.12);
        QVERIFY(!book.stale());

        book.requestSnapshot();
        net.last->finish(429);
        QVERIFY(book.stale());
        QCOMPARE(book.bestBid(), 0.12);
        QCOMPARE(book.m_poll.interval(), 15000);
        book.requestSnapshot();
        auto *late = net.last;
        book.handleMessage(snapshot("11"));
        QVERIFY(late->cancelled);
        late->finish(200, R"({"asset_id":"11","bids":[],"asks":[]})");
        QCOMPARE(book.state(), "live");
        QCOMPARE(book.bestBid(), 0.522);
        QCOMPARE(book.lastPrice(), 0.523);
        QVERIFY(!book.stale());

        book.clear();
        book.m_tokenId = "12";
        book.requestSnapshot();
        auto *old = net.last;
        book.clear();
        book.m_tokenId = "21";
        book.requestSnapshot();
        old->finish(200, R"({"asset_id":"12","bids":[],"asks":[]})");
        QVERIFY(!book.hasSnapshot());
        // A late REST response can fill a missing trade, but never revert WS levels.
        book.handleMessage(R"({"event_type":"book","asset_id":"21","bids":[{"price":"0.3","size":"1"}],"asks":[]})");
        net.last->finish(200, R"({"asset_id":"21","bids":[],"asks":[],"last_trade_price":"0.32"})");
        book.publish();
        QCOMPARE(book.bestBid(), 0.3);
        QCOMPARE(book.lastPrice(), 0.32);
        QCOMPARE(book.state(), "live");
    }

    void tradingUi()
    {
        // This first-launch scenario may run after a window that already
        // dismissed the welcome screen. main() isolates settings in a temp dir.
        QSettings().clear();
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        SecondMarket second(book);
        Trading trading(session, book);
        trading.setSecondMarket(second.session, second.book);
        QVERIFY(trading.firstRun());
        QVERIFY(!trading.installed());
        // Local process only, no SDK, no real keys, no system keyring and no sockets.
        trading.m_program = QStringLiteral(R"PY(
import sys,json
placed=False
for line in sys.stdin:
    r=json.loads(line)
    response=dict(id=r["id"],ok=True,message="Готово",unknown=False)
    if r["op"]=="connect":
        assert r["key"] in ("0"*64,"")
        response.update(wallet=r["wallet"],saved=True,balance="0.00")
    elif r["op"]=="place":
        assert not placed and r["asset"]=="21" and r["price"]=="0.5230"
        assert r["size"]=="10" and r["side"]=="SELL" and r["postOnly"]
        placed=True
        response.update(orderId="test-id",message="Заявка выставлена.",status="live")
    elif r["op"]=="list":
        orders=[]
        if placed and r["asset"]=="21":
            orders.append(dict(orderId="test-id",price="0.523",side="SELL",size="10",matched="1",editable=True))
        response.update(orders=orders)
    elif r["op"]=="cancel":
        assert placed and r["orderId"]=="test-id" and r["asset"]=="21"
        placed=False
        response.update(orderId="test-id",message="Заявка отменена.")
    elif r["op"]!="forget":
        raise RuntimeError()
    print(json.dumps(response),flush=True)
)PY");
        connect(&session, &Session::watch, &book, [&book](const QString &token, const QString &) {
            book.clear();
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.handleMessage(snapshot(token));
        });
        AppLanguage language;
        QVERIFY(!language.chosen());
        QQmlApplicationEngine engine;
        connect(&language, &AppLanguage::changed, &engine, &QQmlEngine::retranslate);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        engine.setInitialProperties({{"languagePrefs",QVariant::fromValue(&language)},
                                     {"session", QVariant::fromValue(&session)},
                                     {"other", QVariant::fromValue(&second.session)},
                                     {"otherBook", QVariant::fromValue(&second.book)},
                                     {"historyModel", QVariant::fromValue(&second.trades)},
                                     {"analytics", QVariant::fromValue(&second.analytics)},
                                     {"trading", QVariant::fromValue(&trading)},
                                     {"book", QVariant::fromValue(&book)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->showNormal();
        window->resize(520,748);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto get = [window](const QString &name) { return itemByName(window->contentItem(), name); };
        auto click = [&](const QString &name) {
            QTest::qWait(55);
            auto *item = get(name);
            QVERIFY2(item && item->isVisible() && item->isEnabled(),qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QVERIFY(get("marketUrl") && get("marketUrl")->isVisible());
        click("settingsButton");
        click("settingsLanguageZh");
        QTRY_COMPARE(language.code(), "zh-CN");
        QTRY_VERIFY(get("skipLogin") && get("skipLogin")->isVisible());
        QCOMPARE(get("skipLogin")->property("text").toString(), "仅查看行情");
        capture(window,"welcomeZh");
        click("settingsLanguageEn");
        QTRY_COMPARE(language.code(), "en");
        QTRY_VERIFY(get("installSdk") && get("installSdk")->isVisible());
        QCOMPARE(get("skipLogin")->property("text").toString(), "View only");
        capture(window,"welcomeEn");
        QCOMPARE(QSettings().value("uiLanguage").toString(),"en");
        click("settingsLanguageRu");
        QTRY_COMPARE(get("skipLogin")->property("text").toString(), "Только просмотр");
        QTRY_VERIFY(get("installSdk") && get("installSdk")->isVisible());
        capture(window, "welcome");
        const QString dir = QFileInfo(trading.m_python).absolutePath();
        QVERIFY(QDir().mkpath(dir));
        QVERIFY(QFile::link("/usr/bin/python3", trading.m_python));
        QFile marker(dir + "/../.polybook-ready");
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();
        emit trading.changed();
        QVERIFY(trading.installed());
        auto *input = get("signingKey");
        QVERIFY(input);
        QCOMPARE(input->property("echoMode").toInt(), 2);
        const QString address = "0x" + QString(40, '1');
        get("walletAddress")->setProperty("text", address);
        input->forceActiveFocus();
        QGuiApplication::clipboard()->setText(QString(64, '0'));
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(input->property("text").toString().size(), 64);
        QVERIFY(get("marketUrl")->property("text").toString().isEmpty());
        capture(window, "credentials");
        click("loginButton");
        QTRY_COMPARE_WITH_TIMEOUT(trading.wallet(), address, 2500);
        QVERIFY(input->property("text").toString().isEmpty());
        QCOMPARE(trading.savedWallet(), address);
        QCOMPARE(trading.balance(), "0.00");
        QCOMPARE(get("balanceLabel")->property("funds").toString(),"0,00");
        click("settingsLanguageEn");
        QTRY_COMPARE(get("balanceLabel")->property("funds").toString(),"0.00");
        QCOMPARE(trading.savedWallet(), address);
        QCOMPARE(trading.wallet(), address);
        QVERIFY(QSettings().value("resume").toBool());
        click("settingsLanguageRu");
        QTRY_COMPARE(get("balanceLabel")->property("funds").toString(),"0,00");
        QSettings settings;
        settings.sync();
        QFile config(settings.fileName());
        QVERIFY(config.open(QIODevice::ReadOnly));
        QVERIFY(!config.readAll().contains(QByteArray(64,'0')));
        click("closePanel");
        QCOMPARE(second.accountNet.replies.size(), 0);
        click("section1");
        QCOMPARE(second.trades.address(), address);
        QCOMPARE(second.accountNet.replies.size(), 2);
        QVERIFY(!get("historyAddress")->isVisible());
        for (auto *reply : second.accountNet.replies) reply->finish(503);
        auto *timer = window->findChild<QObject *>("historyTimer");
        QVERIFY(timer);
        QTRY_VERIFY(timer->property("running").toBool());
        QCOMPARE(timer->property("interval").toInt(), 60000);
        timer->setProperty("interval", 100);
        QTRY_COMPARE(second.accountNet.replies.size(), 4);
        click("section0");
        QVERIFY(!timer->property("running").toBool());
        QTest::qWait(60);
        get("marketUrl")->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QVERIFY(get("marketUrl")->property("text").toString().isEmpty());
        QVERIFY(!session.loading());
        session.open("https://polymarket.com/event/test/lower");
        net.last->finish(200,eventData);
        QTRY_VERIFY(get("bid0"));
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(trading.orders().isEmpty());
        QVERIFY(!trading.prepare("22","SELL","52,4","10",true));
        QVERIFY(!trading.prepare("21","SELL","52,41","10",true));
        QVERIFY(!trading.prepare("21","SELL","52,2","10",true));
        QVERIFY(!trading.prepare("21","BUY","52,2","0",true));
        QVERIFY(trading.prepare("21","SELL","52,4","10",true));
        session.selectOutcome(1);
        QVERIFY(trading.m_draft.isEmpty());
        trading.submit();
        QVERIFY(trading.task().isEmpty() || trading.task() == "list");
        session.selectOutcome(0);
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        // A spread wider than two ticks makes the buy and sell defaults distinct.
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"21","price":"0.524","size":"0","side":"SELL"},
            {"asset_id":"21","price":"0.525","size":"0","side":"SELL"}]})");
        QTRY_COMPARE(book.bestAsk(), 0.526);
        click("orderButton");
        QTRY_VERIFY(get("priceField") && get("priceField")->isVisible());
        const auto priceText = [&] { return get("priceField")->property("text").toString(); };
        QCOMPARE(priceText(), "52,3");
        QCOMPARE(get("placeButton")->property("text").toString(), "Подтвердить покупку");
        get("sizeField")->setProperty("text","10");
        click("sideSELL");
        QCOMPARE(priceText(), "52,5");
        QCOMPARE(get("sizeField")->property("text").toString(), "10");
        get("priceField")->setProperty("text","52,7");
        click("sideSELL");
        QCOMPARE(priceText(), "52,7");
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"21","price":"0.525","size":"8","side":"BUY"}]})");
        QTRY_COMPARE(book.bestBid(), 0.525);
        QCOMPARE(priceText(), "52,7"); // Never reprice a draft as quotes move.
        click("sideBUY");
        QCOMPARE(priceText(), "52,6");
        QVERIFY(get("postOnly")->property("checked").toBool());
        QVERIFY(!get("placeButton")->isEnabled());
        QVERIFY(get("orderPolicy")->property("text").toString().contains("пересекает"));
        click("sideSELL");
        QCOMPARE(priceText(), "52,5");
        QVERIFY(!get("placeButton")->isEnabled());
        click("postOnly");
        QTRY_VERIFY(get("placeButton")->isEnabled());
        click("postOnly");
        QVERIFY(!get("placeButton")->isEnabled());
        book.handleMessage(snapshot("21"));
        QCOMPARE(priceText(), "52,5");
        click("closePanel");
        click("bid2"); // A deliberate click below the best quote keeps its own price.
        QTRY_COMPARE(priceText(), "52");
        click("closePanel");
        click("ask0");
        QTRY_VERIFY(get("priceField")->isVisible());
        QCOMPARE(priceText(), "52,3");
        QVERIFY(get("postOnly")->property("checked").toBool());
        QVERIFY(!get("reviewButton")->isVisible());
        QVERIFY(!get("confirmButton")->isVisible());
        get("sizeField")->setProperty("text","10");
        QTRY_VERIFY(trading.task().isEmpty());
        trading.refresh();
        QCOMPARE(trading.task(), "list");
        QVERIFY(!get("placeButton")->isEnabled());
        trading.place("21","SELL","52,3","10",true);
        QVERIFY(trading.m_draft.isEmpty());
        QTRY_VERIFY(get("placeButton")->isEnabled());
        QVERIFY(trading.receipt().isEmpty());
        QCOMPARE(get("placeButton")->property("text").toString(), "Подтвердить продажу");
        capture(window,"ticket");
        get("sizeField")->setProperty("text","1");
        click("placeButton");
        QVERIFY(trading.receipt().isEmpty());
        QVERIFY(trading.message().contains("Минимальный объём"));
        get("sizeField")->setProperty("text","10");
        QTRY_VERIFY(get("placeButton")->isEnabled());
        click("placeButton");
        QVERIFY(!get("confirmButton")->isVisible());
        QVERIFY(!get("placeButton")->isEnabled() || !get("placeButton")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(trading.receipt(), "test-id", 2500);
        QTRY_COMPARE_WITH_TIMEOUT(trading.orders().size(),1,2500);
        QCOMPARE(trading.receipt(), "test-id"); // Background reads must not replace the receipt.
        QVERIFY(trading.success());
        capture(window,"receipt");
        click("closePanel");
        click("settingsButton");
        click("openOrders");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        capture(window, "orders");
        click("withdraw");
        capture(window, "cancel");
        click("confirmButton");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().isEmpty() && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.message(), "Заявка отменена.");
        QVERIFY(!QSettings().value("pendingCheck").toBool());
        QVERIFY(trading.orders().isEmpty());
        QCOMPARE(warnings.count(),0);
        Trading restored(session,book);
        restored.m_program=trading.m_program;
        QVERIFY(!restored.firstRun());
        restored.startup();
        QTRY_COMPARE_WITH_TIMEOUT(restored.wallet(),address,2500);
        QTRY_VERIFY_WITH_TIMEOUT(restored.ordersReady() && restored.task().isEmpty(), 2500);
        QCOMPARE(restored.savedWallet(), address);
        restored.forget();
        QTRY_VERIFY_WITH_TIMEOUT(restored.savedWallet().isEmpty(),2500);
        QVERIFY(restored.wallet().isEmpty());
        QVERIFY(restored.balance().isEmpty());
        trading.logout();
        QVERIFY(second.trades.address().isEmpty());
        QVERIFY(!second.trades.loading());
        QCOMPARE(warnings.count(),0);
    }

    void desktopOrders()
    {
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        SecondMarket second(book);
        Trading trading(session, book);
        trading.setSecondMarket(second.session, second.book);
        trading.m_firstRun = false;
        trading.m_wallet = "0x" + QString(40, '1');
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys
def row(i, price, side, size, matched):
    return dict(orderId=i, price=price, side=side, size=size, matched=matched, editable=True)
orders=[row("first","0.524","SELL","10","1"), row("second","0.520","BUY","25","3.50"),
        row("third","0.52","BUY","10","0"), row("fourth","0.530","SELL","80","20")]
def live(token,key,title,side,price,quantity,filled,outcome="Yes"):
    return dict(row(key,price,side,quantity,filled),asset=token,condition="c"+token,title=title,
                orderType="GTC",createdAt=1798290120-int(token)*61,outcome=outcome)
extra=[live("91","other","Will Ethereum close above $4,000?","BUY","0.38","100","22.5","No"),
       live("21","primary","Will Bitcoin close below $90,000?","SELL","0.524","10","1"),
       live("31","third","Will gold close the week above $4,000?","SELL","0.73","62","0"),
       live("40","fourth","Will the Fed change rates in December?","BUY","0.48","15","2.7"),
       live("51","fifth","Will Bitcoin close above $95,000?","BUY","0.319","32.5","0","No"),
       live("62","sixth","Will silver close the week above $50?","SELL","0.64","250","125")]
extra[3].update(orderType="GTD",editable=False)
for line in sys.stdin:
    r=json.loads(line)
    response=dict(id=r["id"],ok=True,message="Готово",unknown=False)
    if r["op"]=="list" and r.get("allOrders"):
        assert not r.get("asset")
        response.update(orders=extra,balance="1234.56")
    elif r["op"]=="replace" and r["asset"]=="91":
        assert r["orderId"]=="other" and r["side"]=="BUY" and r["postOnly"]
        assert (r["oldPrice"],r["oldSize"],r["oldMatched"]) == ("0.38","100","22.5")
        assert r["price"]=="0.3810" and r["size"]=="80"
        extra[0].update(price="0.381",size="80",matched="0",orderId="new-b")
        response.update(orderId="new-b",oldOrderId="other",message="Заявка заменена.",status="live")
    elif r["op"]=="cancel" and r["asset"]=="31":
        assert r["orderId"]=="third"
        extra.pop(2)
        response.update(orderId="third",message="Заявка отменена.")
    elif r["op"]=="list":
        response.update(orders=orders if r["asset"]=="21" else [],balance="1234.56")
    elif r["op"]=="replace":
        assert r["asset"]=="21" and orders[0]["orderId"]==r["orderId"]=="first"
        assert (r["oldPrice"],r["oldSize"],r["oldMatched"]) == ("0.524","10","1")
        assert r["price"]=="0.5280" and r["size"]=="12" and r["side"]=="SELL" and r["postOnly"]
        orders[0]=row("new","0.528","SELL","12","0")
        response.update(orderId="new",oldOrderId="first",message="Заявка заменена.",status="live")
    elif r["op"]=="cancel":
        assert r["asset"]=="21" and orders[0]["orderId"]==r["orderId"]=="new"
        orders.pop(0)
        response.update(orderId="new",message="Заявка отменена.")
    else:
        raise RuntimeError("Unexpected action")
    print(json.dumps(response),flush=True)
)PY");
        connect(&session, &Session::watch, &book, [&book](const QString &token, const QString &) {
            book.clear();
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.handleMessage(snapshot(token));
        });
        TestNetwork balanceNet;
        Holdings holdings(session, second.session, trading, &balanceNet);
        AppLanguage language;
        language.select("ru");
        QQmlApplicationEngine engine;
        connect(&language, &AppLanguage::changed, &engine, &QQmlEngine::retranslate);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        engine.setInitialProperties({{"languagePrefs",QVariant::fromValue(&language)},
                                     {"session", QVariant::fromValue(&session)},
                                     {"other", QVariant::fromValue(&second.session)},
                                     {"otherBook", QVariant::fromValue(&second.book)},
                                     {"historyModel", QVariant::fromValue(&second.trades)},
                                     {"holdingsModel", QVariant::fromValue(&holdings)},
                                     {"analytics", QVariant::fromValue(&second.analytics)},
                                     {"trading", QVariant::fromValue(&trading)},
                                     {"book", QVariant::fromValue(&book)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_COMPARE(window->visibility(), QWindow::Maximized);
        window->showNormal();
        window->resize(1280,820);
        auto *host = window;
        auto get = [&host](const QString &name) { return itemByName(host->contentItem(), name); };
        auto click = [&](const QString &name) {
            QTest::qWait(55);
            auto *item = get(name);
            QVERIFY2(item && item->isVisible() && item->isEnabled(),qPrintable(name));
            QTest::mouseClick(host, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto own = [&](const QString &name) {
            auto *item = itemByName(get("leftMarket"), name);
            return item && item->property("ownSize").isValid() ? item->property("ownSize").toDouble() : -1.;
        };
        QGuiApplication::clipboard()->setText("https://polymarket.com/event/test/lower");
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QTRY_VERIFY(session.loading() && net.last);
        net.last->finish(200,eventData);
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().size() == 4,2500);
        second.session.open("https://polymarket.com/market/ethereum");
        second.net.last->finish(200,R"({"slug":"ethereum","question":"Will Ethereum close above $4,000?",
                                      "outcomes":["No","Yes"],"clobTokenIds":["91","92"]})");
        QTRY_COMPARE(second.book.tokenId(), "91");
        QTRY_VERIFY(balanceNet.last && get("holding0") && get("holding1"));
        balanceNet.last->finish(200, R"({"data":[
            {"proxy_wallet":"0x1111111111111111111111111111111111111111","token_id":"21","current_size":32.125},
            {"proxy_wallet":"0x1111111111111111111111111111111111111111","token_id":"92","current_size":999}
        ],"pagination":{"has_more":false,"next_cursor":null}})");
        QTRY_VERIFY(get("holding0")->isVisible() && get("holding1")->isVisible());
        QCOMPARE(get("holding0")->property("text").toString(),"В портфеле  32,125 шт.");
        QCOMPARE(get("holding1")->property("text").toString(),"В портфеле  0 шт.");
        capture(window, "holdings");
        click("myOrders0");
        auto *handle = get("myOrdersGrip");
        QTRY_VERIFY(handle && handle->isVisible() && handle->width() > 100);
        auto center = [handle] { return handle->mapToScene(handle->boundingRect().center()).toPoint(); };
        const auto initial = center();
        const auto moved = initial + QPoint(210,65);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, initial);
        QTest::mouseMove(window, moved, 20);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, moved);
        QTRY_VERIFY((center()-moved).manhattanLength() <= 2);
        capture(window,"miniMoved");
        click("closeOrders");
        click("myOrders0");
        QTRY_VERIFY((center()-moved).manhattanLength() <= 2);
        window->resize(380,520);
        QTest::qWait(100);
        QVERIFY(center().y() < 60 && center().x() >= 0);
        QVERIFY(get("closeOrders")->mapToScene(get("closeOrders")->boundingRect().center()).x()<380);
        capture(window,"miniNarrow");
        window->resize(1280,820);
        QTRY_VERIFY((center()-moved).manhattanLength() <= 2);
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, center());
        QTRY_VERIFY((center()-initial).manhattanLength() <= 2);
        click("popoutOrdersButton");
        QTRY_VERIFY(trading.allOrders() && trading.ordersReady() && trading.orders().size() == 6);
        QVERIFY(get("leftMarket")->isVisible() && get("rightMarket")->isVisible());
        QQuickWindow *separate = nullptr;
        for (auto *w : QGuiApplication::topLevelWindows())
            if (w->objectName() == "ordersWindow") separate = qobject_cast<QQuickWindow *>(w);
        QVERIFY(separate && separate != window && separate->isVisible());
        separate->resize(1220,680);
        // Local actions must remain scoped to A while the full list is visible.
        click("myOrders0");
        QTRY_COMPARE(get("ordersList")->property("count").toInt(), 1);
        click("editOrder0");
        QTRY_VERIFY(get("priceField") && get("priceField")->isVisible());
        QVERIFY(!trading.editBook());
        QCOMPARE(get("priceField")->property("text").toString(),"52,4");
        click("closePanel");
        click("orderButton");
        QTRY_VERIFY(get("placeButton") && get("placeButton")->isVisible());
        QTRY_VERIFY(get("placeButton")->isEnabled());
        click("closePanel");
        QVERIFY(trading.allOrders());
        host = separate;
        QTRY_VERIFY(get("currentEdit0") && get("currentEdit0")->isVisible());
        QCOMPARE(get("currentRemaining0")->property("text").toString(),"77,5");
        QCOMPARE(get("currentOutcome0")->property("text").toString(),"No");
        QVERIFY(!get("currentEdit3")->isEnabled());
        QVERIFY(get("currentCancel3")->isEnabled());
        capture(host,"current");
        host->resize(380,620);
        QTest::qWait(100);
        capture(host,"currentNarrow");
        host->resize(1280,820);
        QTest::qWait(100);
        click("currentEdit0");
        QTRY_VERIFY(get("priceField") && get("priceField")->isVisible());
        QCOMPARE(trading.activeLeg(), 0);
        QCOMPARE(trading.m_editBook, &second.book);
        QCOMPARE(QJSEngine::objectOwnership(&second.book), QJSEngine::CppOwnership);
        QCOMPARE(get("ticketMarket")->property("text").toString(), "Will Ethereum close above $4,000?");
        QCOMPARE(get("priceField")->property("text").toString(), "38");
        QCOMPARE(get("sizeField")->property("text").toString(), "77,5");
        get("priceField")->setProperty("text","38,1");
        get("sizeField")->setProperty("text","80");
        capture(host,"currentEdit");
        click("reviewButton");
        QTRY_VERIFY(get("confirmButton")->isVisible() && get("confirmButton")->isEnabled());
        click("confirmButton");
        QTRY_COMPARE_WITH_TIMEOUT(trading.receipt(),"new-b",2500);
        QTRY_VERIFY(trading.ordersReady() && trading.orders().first().toMap()["orderId"]=="new-b");
        click("closePanel");
        QTRY_VERIFY(!trading.m_editBook);
        QTRY_COMPARE(get("currentRemaining0")->property("text").toString(),"80");
        // Exercise the standalone market subscription without any real sockets.
        disconnect(&trading, &Trading::watchExtraBook, trading.m_extraBook, nullptr);
        connect(&trading, &Trading::watchExtraBook, &trading, [&](const QString &asset) {
            trading.m_extraBook->m_tokenId = asset;
            emit trading.m_extraBook->tokenIdChanged();
            trading.m_extraBook->handleMessage(snapshot(asset, 705));
        });
        click("currentEdit2");
        QTRY_COMPARE(trading.editBook(), static_cast<QObject *>(trading.m_extraBook));
        QCOMPARE(trading.m_extraBook->tokenId(),"31");
        QCOMPARE(get("priceField")->property("text").toString(),"73");
        get("priceField")->setProperty("text","71");
        click("reviewButton");
        QTRY_VERIFY(get("confirmButton")->isVisible());
        click("closePanel");
        QTRY_VERIFY(!trading.editBook() && trading.m_extraBook->tokenId().isEmpty());
        QVERIFY(trading.m_draft.isEmpty());
        QCOMPARE(book.tokenId(),"21");
        QCOMPARE(second.book.tokenId(),"91");
        click("currentCancel2");
        QTRY_VERIFY(get("confirmButton")->isVisible() && get("confirmButton")->isEnabled());
        QCOMPARE(get("ticketMarket")->property("text").toString(), "Will gold close the week above $4,000?");
        click("confirmButton");
        QTRY_COMPARE_WITH_TIMEOUT(trading.receipt(),"third",2500);
        QTRY_VERIFY(trading.ordersReady() && trading.orders().size() == 5);
        click("closePanel");
        click("toggleOrdersWindow");
        host = window;
        QTRY_VERIFY(!separate->isVisible());
        QTRY_VERIFY(get("ordersPanel") && get("ordersPanel")->isVisible());
        click("closeOrders");
        QTRY_VERIFY(!trading.allOrders() && trading.ordersReady() && trading.orders().size() == 4);
        QCOMPARE(book.tokenId(),"21");
        QCOMPARE(second.book.tokenId(),"91");
        click("myOrders0");
        QTRY_VERIFY(get("ordersPanel") && get("ordersPanel")->isVisible() && get("editOrder0"));
        QVERIFY(get("depthList"));
        QVERIFY(get("ordersPanel")->width() > 350);
        QTRY_COMPARE(own("ask0"), 9.);
        QCOMPARE(own("bid0"), 0.);
        QCOMPARE(own("bid2"), 31.5); // Different price strings, same tick, two open remainders.
        QCOMPARE(own("ask2"), 0.);
        QCOMPARE(own("ask6"), 60.);
        QTRY_COMPARE(get("balanceLabel")->property("funds").toString(),QString::fromUtf8("1 234,56"));
        auto checkOutcomeColors = [&](bool yes) {
            auto *yesButton = get("outcome0");
            auto *noButton = get("outcome1");
            auto *label = get("ordersOutcome");
            QVERIFY(yesButton && noButton && label);
            auto *yesText = yesButton->property("contentItem").value<QQuickItem *>();
            auto *noText = noButton->property("contentItem").value<QQuickItem *>();
            auto *selected = (yes ? yesButton : noButton)->property("background").value<QQuickItem *>();
            QVERIFY(yesText && noText && selected);
            QCOMPARE(yesText->property("color").value<QColor>(), QColor("#53dfb7"));
            QCOMPARE(noText->property("color").value<QColor>(), QColor("#ff8899"));
            QCOMPARE(selected->property("color").value<QColor>(), QColor(yes ? "#184f43" : "#61313e"));
            QCOMPARE(label->property("color").value<QColor>(), QColor(yes ? "#53dfb7" : "#ff8899"));
        };
        checkOutcomeColors(true);
        auto visibleValue = [&](const QString &name) {
            auto *item = get(name);
            return item && item->isVisible() ? item->property("text").toString() : QString{};
        };
        auto checkOrderValues = [&](bool comma) {
            QTRY_COMPARE(visibleValue("orderValue0"), comma ? "5,24 pUSD" : "5.24 pUSD");
            QCOMPARE(visibleValue("openValue0"), comma ? "4,716 pUSD" : "4.716 pUSD");
            // Qt creates visible delegates over multiple frames after a resize.
            QTRY_COMPARE(visibleValue("orderValue1"), comma ? "13,00 pUSD" : "13.00 pUSD");
            QTRY_COMPARE(visibleValue("openValue1"), comma ? "11,18 pUSD" : "11.18 pUSD");
            QTRY_COMPARE(visibleValue("orderValue2"), comma ? "5,20 pUSD" : "5.20 pUSD");
            QVERIFY(!get("openValue2") || !get("openValue2")->isVisible());
        };
        checkOrderValues(true);
        capture(window,"desktop");
        click("closeOrders");
        click("settingsButton");
        click("settingsLanguageEn");
        QTRY_COMPARE(get("orderButton")->property("text").toString(),"Order");
        QCOMPARE(get("balanceLabel")->property("funds").toString(),QString::fromUtf8("1 234.56"));
        QVERIFY(!trading.wallet().isEmpty());
        QCOMPARE(own("ask0"),9.);
        click("closePanel");
        click("myOrders0");
        checkOrderValues(false);
        capture(window,"desktopEn");
        click("closeOrders");
        click("settingsButton");
        click("settingsLanguageZh");
        QTRY_COMPARE(get("orderButton")->property("text").toString(), "下单");
        QCOMPARE(get("balanceLabel")->property("funds").toString(),QString::fromUtf8("1 234.56"));
        QVERIFY(!trading.wallet().isEmpty());
        QCOMPARE(own("ask0"),9.);
        click("closePanel");
        click("myOrders0");
        checkOrderValues(false);
        capture(window,"desktopZh");
        click("closeOrders");
        click("settingsButton");
        click("settingsLanguageRu");
        click("closePanel");
        click("myOrders0");
        click("editOrder0");
        QTRY_VERIFY(get("priceField") && get("priceField")->isVisible());
        QCOMPARE(get("priceField")->property("text").toString(), "52,4");
        QCOMPARE(get("sizeField")->property("text").toString(), "9");
        QVERIFY(!get("sideBUY") || !get("sideBUY")->isVisible() || !get("sideBUY")->isEnabled());
        QVERIFY(get("postOnly")->property("checked").toBool());
        get("priceField")->setProperty("text","52,8");
        get("sizeField")->setProperty("text","12");
        capture(window,"amend");
        click("reviewButton");
        QTRY_VERIFY(get("confirmButton") && get("confirmButton")->isVisible());
        QCOMPARE(own("ask0"), 9.);
        QVERIFY(trading.receipt().isEmpty());
        capture(window,"amendConfirm");
        click("confirmButton");
        QTRY_COMPARE_WITH_TIMEOUT(trading.receipt(),"new",2500);
        QTRY_COMPARE_WITH_TIMEOUT(own("ask4"), 12.,2500);
        QCOMPARE(own("ask0"), 0.);
        QCOMPARE(own("bid2"), 31.5);
        QCOMPARE(trading.message(), "Заявка заменена.");
        QVERIFY(!trading.uncertain());
        click("closePanel");
        click("myOrders0");
        QTRY_COMPARE(visibleValue("orderValue0"), "6,336 pUSD");
        QVERIFY(!get("openValue0") || !get("openValue0")->isVisible());
        click("cancelOrder0");
        QTRY_VERIFY(get("confirmButton") && get("confirmButton")->isVisible());
        click("confirmButton");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().size()==3,2500);
        QCOMPARE(own("ask4"), 0.);
        QCOMPARE(own("ask6"), 60.);
        click("closePanel");
        click("outcome1");
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.orders().isEmpty(),2500);
        QTRY_COMPARE(own("bid2"), 0.);
        QCOMPARE(own("ask6"), 0.);
        click("myOrders0");
        checkOutcomeColors(false);
        capture(window,"desktopNo");
        click("closeOrders");
        window->resize(520,748);
        QTRY_VERIFY(!get("ordersPanel") || !get("ordersPanel")->isVisible());
        QCOMPARE(warnings.count(),0);
    }

    void orderRefreshAndFillRace()
    {
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        bool leakedOldOrder = false;
        Trading trading(session, book);
        trading.m_wallet = "0x" + QString(40, '1');
        trading.m_python = "/usr/bin/python3";
        trading.m_program = QStringLiteral(R"PY(
import json,sys,time
count=0
for line in sys.stdin:
    r=json.loads(line)
    assert r["op"]=="list"  # A fill after review must stop submission before the worker.
    if r["asset"]=="21":
        time.sleep(0.1)
    else:
        count+=1
    order=dict(orderId="old" if r["asset"]=="21" else "current", price="0.524",
               side="SELL",size="10",matched="1" if count<2 else "3",editable=True)
    response=dict(id=r["id"],ok=True,message="",unknown=False,orders=[order])
    if count==3:
        response.update(ok=False,message="Нет связи")
    print(json.dumps(response),flush=True)
)PY");
        connect(&session, &Session::watch, &book, [&book](const QString &token, const QString &) {
            book.clear();
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.handleMessage(snapshot(token));
        });
        session.open("https://polymarket.com/event/test/lower");
        net.last->finish(200,eventData);
        trading.refresh();
        QCOMPARE(trading.task(), "list");
        connect(&trading, &Trading::ordersChanged, this, [&] {
            for (const auto &row : trading.orders())
                if (row.toMap().value("orderId") == "old") leakedOldOrder = true;
        });
        session.selectOutcome(1);
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QVERIFY(!leakedOldOrder);
        QCOMPARE(trading.orders().size(), 1);
        const auto original = trading.orders().first().toMap();
        QCOMPARE(original.value("orderId").toString(), "current");
        QVERIFY(!trading.prepareChange("22",original,"52,4","9",true)); // Unchanged.
        QVERIFY(!trading.prepareChange("22",original,"52,2","9",true)); // Would cross.
        QVERIFY(!trading.prepareChange("21",original,"52,8","9",true)); // Wrong token.
        QVERIFY(trading.prepareChange("22",original,"52,8","9",true));
        trading.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.task().isEmpty(), 2500);
        QCOMPARE(trading.orders().first().toMap().value("matched").toString(), "3");
        trading.submit();
        QVERIFY(trading.task().isEmpty());
        QVERIFY(!trading.uncertain());
        QVERIFY(!trading.prepareChange("22",original,"52,8","9",true));
        trading.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!trading.ordersReady() && !trading.ordersError().isEmpty(), 2500);
        trading.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersReady() && trading.ordersError().isEmpty(), 2500);
        const auto lastRead = trading.ordersUpdatedAt();
        QVERIFY(lastRead.isValid());
        QTRY_VERIFY_WITH_TIMEOUT(trading.ordersUpdatedAt() > lastRead, 5000); // periodic poll
    }

    void uncertainAfterRestart()
    {
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        Trading original(session,book);
        original.m_program = QStringLiteral("import sys; sys.stdin.readline()");
        original.m_python = QStringLiteral("/usr/bin/python3");
        original.send("place", {});
        QVERIFY(QSettings().value("pendingCheck").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(original.uncertain(), 2500);
        Trading restarted(session,book);
        QVERIFY(restarted.uncertain());
        restarted.acknowledge();
        Trading checked(session,book);
        QVERIFY(!checked.uncertain());
    }

    void bundledIcon()
    {
        const QIcon icon(":/ui/icon.png");
        for (const int size : {16, 32, 64, 128}) {
            const auto pixmap = icon.pixmap(size, size);
            QVERIFY(!pixmap.isNull());
            QCOMPARE(pixmap.size(), QSize(size, size));
        }
    }

    void languagePersistence()
    {
        {
            AppLanguage language;
            language.select("en");
            QCOMPARE(QCoreApplication::translate("Backend", "Polymarket не вернул данные рынка (HTTP 429)."),
                     "Polymarket returned no market data (HTTP 429).");
            QCOMPARE(QCoreApplication::translate("Trading","Не удалось подключиться к Polymarket. Проверьте соединение."),
                     "Не удалось подключиться к Polymarket. Проверьте соединение.");
        }
        AppLanguage restored;
        QCOMPARE(restored.code(), "en");
        restored.select("invalid");
        QCOMPARE(restored.code(), "en");
        restored.select("ru");
        QCOMPARE(restored.code(), "ru");
        restored.select("zh-CN");
        QCOMPARE(QCoreApplication::translate("Backend", "Polymarket не вернул данные рынка (HTTP 429)."),
                 "Polymarket 未返回市场数据（HTTP 429）。");
        QCOMPARE(QSettings().value("uiLanguage").toString(),"zh-CN");
        restored.select("ru");
    }

    void dualInterface()
    {
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        SecondMarket second(book);
        Trading trading(session, book);
        trading.setSecondMarket(second.session, second.book);
        connect(&session, &Session::watch, &book, [&book](const QString &token) {
            book.clear();
            if (token.isEmpty()) return;
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.handleMessage(snapshot(token));
        });
        auto &pair = second.analytics;
        TestNetwork scanNet;
        SpreadScanner scanner(scanNet);
        TestNetwork windowsNet, positionsNet;
        Holdings holdings(session, second.session, trading, &positionsNet);
        WindowBooks windows(session, trading, holdings, &windowsNet,
            [](OrderBook &target, const QString &token, const QString &) {
                target.clear();
                if (token.isEmpty()) return;
                target.m_tokenId = token;
                emit target.tokenIdChanged();
                target.handleMessage(snapshot(token));
            });
        AppLanguage language;
        language.select("ru");
        QQmlApplicationEngine engine;
        connect(&language, &AppLanguage::changed, &engine, &QQmlEngine::retranslate);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        engine.setInitialProperties({{"languagePrefs",QVariant::fromValue(&language)},
                                     {"session", QVariant::fromValue(&session)},
                                     {"other", QVariant::fromValue(&second.session)},
                                     {"otherBook", QVariant::fromValue(&second.book)},
                                     {"historyModel", QVariant::fromValue(&second.trades)},
                                     {"scannerModel", QVariant::fromValue(&scanner)},
                                     {"windowBooks", QVariant::fromValue(&windows)},
                                     {"holdingsModel", QVariant::fromValue(&holdings)},
                                     {"analytics", QVariant::fromValue(&pair)},
                                     {"trading", QVariant::fromValue(&trading)},
                                     {"book", QVariant::fromValue(&book)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->showNormal();
        window->resize(1440,840);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto get = [window](const QString &name) { return itemByName(window->contentItem(), name); };
        auto click = [&](QQuickItem *item) {
            QTest::qWait(70);
            QVERIFY(item && item->isVisible() && item->isEnabled());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto paste = [&](const QString &link) {
            QGuiApplication::clipboard()->setText(link);
            QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        };
        capture(window, "empty");
        paste("https://polymarket.com/event/bitcoin/lower");
        QTRY_VERIFY(session.loading());
        QTest::keyClick(window, Qt::Key_2, Qt::ControlModifier);
        paste("https://polymarket.com/event/ethereum/above");
        QTRY_VERIFY(second.session.loading());
        second.net.last->finish(200, R"({"title":"Ethereum price at the end of the month",
            "markets":[{"slug":"above","question":"Will Ethereum close above $4,000?",
                        "outcomes":["Yes","No"],"clobTokenIds":["91","92"]},
                       {"slug":"below","question":"Will Ethereum close below $3,000?",
                        "outcomes":["Yes","No"],"clobTokenIds":["93","94"]}]})");
        QVERIFY(!pair.paired());
        net.last->finish(200,eventData);
        QVERIFY(pair.paired());
        QCOMPARE(pair.spread(), std::log(.523 / .386));
        auto *right = get("rightMarket");
        QVERIFY(right && get("leftMarket"));
        QTRY_VERIFY(itemByName(right, "outcome1"));
        click(itemByName(right, "outcome1"));
        QCOMPARE(second.book.tokenId(), "92");
        QCOMPARE(book.tokenId(), "21");
        pair.m_clock.stop();
        pair.refresh();
        auto &replies = second.network.replies;
        QVERIFY(replies.size() >= 2);
        for (auto *reply : replies.sliced(replies.size() - 2)) {
            const QUrlQuery q(reply->url());
            const bool left = q.queryItemValue("token_id") == "21";
            const qint64 start = q.queryItemValue("start").toLongLong();
            const int step = q.queryItemValue("bucket_seconds").toInt();
            QJsonArray rows;
            for (int i=0; i<2016; ++i) {
                const double base = .018*std::sin(i*.019)+.009*std::cos(i*.051);
                const double price = left ? .52+base+.000019*i : .36+base+.014*std::sin(i*.008)+.000014*i;
                rows.append(QJsonObject{{"timestamp", start+i*step}, {"price", price},
                                        {"resolution_seconds", step}});
            }
            reply->finish(200, QJsonDocument(QJsonObject{{"data", rows},
                         {"pagination", QJsonObject{{"has_more", false}}}}).toJson());
        }
        QCOMPARE(pair.historyCount(), 2016);
        for (int i = 0; i < 80; ++i) {
            book.handleMessage(snapshot("21", 523 + (79-i)%7));
            second.book.handleMessage(snapshot("92", 386 + (79-i)%7 - (79-i)%4));
            pair.sample(1000+i);
        }
        QTRY_VERIFY(get("spreadChart") && get("spreadChart")->isVisible());
        QCOMPARE(get("logSpread")->property("text").toString(),
                 "+" + QString::number(std::log(.523/.386),'f',5).replace('.',','));
        QVERIFY(get("liveValue")->property("text").toString().startsWith('+'));
        QVERIFY(get("historyValue")->property("text").toString().startsWith('+'));
        QVERIFY(itemByName(right, "depthList")->isVisible());
        QVERIFY(itemByName(get("leftMarket"), "depthList")->isVisible());
        capture(window, "pair");

        auto *left = get("leftMarket");
        auto *tapeA = itemByName(left, "tradeTape");
        auto *tapeB = itemByName(right, "tradeTape");
        QVERIFY(tapeA && tapeB && tapeA != tapeB);
        auto dockedRight = [](QQuickItem *pane, QQuickItem *tape) {
            auto *ladder = itemByName(pane, "depthList");
            if (!ladder || !ladder->isVisible() || !tape->isVisible() || !tape->property("sideDock").toBool())
                return false;
            const auto depth = ladder->mapRectToItem(pane, ladder->boundingRect());
            const auto trades = tape->mapRectToItem(pane, tape->boundingRect());
            return depth.width() > 0 && trades.width() > 0 && trades.left() >= depth.right()
                && trades.right() <= pane->width() + 1 && trades.height() >= depth.height();
        };
        auto tapeCount = [](QQuickItem *tape) {
            auto *list = itemByName(tape, "tapeList");
            return list ? list->property("count").toInt() : -1;
        };
        QTRY_VERIFY(dockedRight(left, tapeA) && dockedRight(right, tapeB));
        const auto latest = QDateTime::currentMSecsSinceEpoch();
        book.handleMessage(tapePrints("21", 523, 32, latest - 1500, false));
        second.book.handleMessage(tapePrints("92", 386, 30, latest - 700, false));
        QTRY_COMPARE(tapeCount(tapeA), 32);
        QTRY_COMPARE(tapeCount(tapeB), 30);
        click(itemByName(tapeA, "tapePause"));
        QTRY_VERIFY(tapeA->property("paused").toBool());
        book.handleMessage(tapePrints("21", 523, 1, latest, true));
        QTRY_COMPARE(book.lastPrice(), 0.524);
        QTRY_COMPARE(book.tape().size(), 33);
        QCOMPARE(tapeCount(tapeA), 32);
        QVERIFY(!tapeB->property("paused").toBool());
        click(itemByName(tapeA, "tapePause"));
        QTRY_COMPARE(tapeCount(tapeA), 33);
        QCOMPARE(tapeCount(tapeB), 30);
        click(itemByName(tapeB, "tapeToggle"));
        QTRY_VERIFY(tapeB->property("collapsed").toBool());
        QVERIFY(!tapeA->property("collapsed").toBool());
        click(itemByName(tapeB, "tapeToggle"));
        QTRY_VERIFY(!tapeB->property("collapsed").toBool());
        window->resize(1720, 900);
        QTRY_VERIFY(dockedRight(left, tapeA) && dockedRight(right, tapeB));
        capture(window, "tapePair");
        QCOMPARE(get("section1")->property("text").toString(), "Мои сделки");
        QCOMPARE(get("section2")->property("text").toString(), "Сканер");
        click(get("pairVisibility"));
        QTRY_VERIFY(!right->isVisible() && !get("spreadChart")->isVisible());
        QTRY_VERIFY(get("leftMarket")->width() > window->width() - 50);
        QVERIFY(!get("summary")->isVisible());
        QCOMPARE(book.tokenId(),"21");
        QCOMPARE(second.book.tokenId(),"92");
        QCOMPARE(pair.historyCount(), 2016);
        QCOMPARE(pair.liveCount(), 80);
        window->resize(1050, 800);
        QTRY_VERIFY(dockedRight(left, tapeA) && !tapeB->isVisible());
        QCOMPARE(tapeCount(tapeA), 33);
        capture(window, "tapeSingle");
        window->resize(1440, 840);
        capture(window,"single");
        click(get("pairVisibility"));
        QTRY_VERIFY(right->isVisible() && get("spreadChart")->isVisible());
        QTRY_COMPARE(tapeCount(tapeB), 30);
        QCOMPARE(pair.historyCount(),2016);
        click(get("section1"));
        QTRY_VERIFY(window->property("historyActive").toBool() && !trading.allOrders());
        QVERIFY(!get("leftMarket")->isVisible());
        QCOMPARE(second.accountNet.replies.size(), 0);
        auto *input = get("historyAddress");
        QVERIFY(input && input->isVisible());
        input->forceActiveFocus();
        paste(QString(64, 'b'));
        QVERIFY(input->property("text").toString().isEmpty());
        const auto address = "0x" + QString(40, '1');
        paste(address);
        click(get("historyShow"));
        QCOMPARE(second.accountNet.replies.size(), 2);
        const auto now = QDateTime::currentSecsSinceEpoch();
        QJsonArray rows;
        const QStringList topics{"Will Bitcoin close below $90,000?", "Will Ethereum close above $4,000?",
                                 "Will the Fed change rates in December?", "Will gold close the week above $4,000?"};
        for (int i = 0; i < 16; ++i) {
            const double shares = 10 + i * 1.25;
            const double price = .28 + ((i*11) % 57) * .01;
            rows.append(QJsonObject{{"proxy_wallet", address}, {"timestamp", now - i*2570},
                                    {"side", i % 3 ? "BUY" : "SELL"}, {"type", "TRADE"},
                                    {"size", shares}, {"usdc_size", shares*price}, {"price", price},
                                    {"title", topics[i%4]}, {"outcome", (i/2)%2 ? "No" : "Yes"}});
        }
        for (auto *reply : second.accountNet.replies) {
            const QJsonObject data = reply->url().path().endsWith("activity")
                ? QJsonObject{{"data", rows}, {"pagination", QJsonObject{{"has_more", true}, {"next_cursor", "next"}}}}
                : QJsonObject{{"data", QJsonObject{{"proxy_wallet", address},
                    {"all_time_pnl", QJsonObject{{"timestamp", now-60}, {"fees", -3.48}, {"fees_refunded", .17}, {"fees_paid", -3.31}}}}}};
            reply->finish(200, QJsonDocument(data).toJson());
        }
        QCOMPARE(second.trades.paid(), 3.31);
        auto *list = get("fillList");
        QTRY_COMPARE(list->property("count").toInt(), 16);
        capture(window, "trades");
        click(get("toggleHistoryWindow"));
        QTRY_VERIFY(window->property("detached").toBool());
        QTRY_VERIFY(get("leftMarket")->isVisible() && get("rightMarket")->isVisible());
        auto *floating = list->window();
        QVERIFY(floating && floating != window);
        QTRY_VERIFY(floating->isVisible());
        floating->resize(1024, 630);
        QTest::qWait(100);
        capture(floating, "floating");
        floating->resize(425, 520);
        QTest::qWait(100);
        capture(floating, "compactHistory");
        auto *dock = itemByName(floating->contentItem(), "toggleHistoryWindow");
        QVERIFY(dock && dock->isVisible());
        window->showMinimized();
        QTRY_COMPARE(window->visibility(), QWindow::Minimized);
        QTest::mouseClick(floating, Qt::LeftButton, Qt::NoModifier,
                          dock->mapToScene(dock->boundingRect().center()).toPoint());
        QTRY_VERIFY(!floating->isVisible());
        QTRY_VERIFY(window->visibility() != QWindow::Minimized);
        QTRY_COMPARE(list->window(), window);
        QCOMPARE(list->property("count").toInt(), 16);
        QCOMPARE(second.accountNet.replies.size(), 2);
        click(get("loadMoreFills"));
        QCOMPARE(second.accountNet.replies.size(), 3);
        second.accountNet.last->finish(200, QJsonDocument(QJsonObject{
            {"data", rows}, {"pagination", QJsonObject{{"has_more", false}}}}).toJson());
        QTRY_COMPARE(list->property("count").toInt(), 32);
        QTRY_VERIFY(list->property("contentY").toDouble() > 0);
        QVERIFY(!get("loadMoreFills")->isVisible());
        click(get("popoutButton"));
        QTRY_VERIFY(floating->isVisible());
        floating->close();
        QTRY_VERIFY(!window->property("detached").toBool());
        QVERIFY(get("leftMarket")->isVisible());
        QCOMPARE(book.tokenId(), "21");
        QCOMPARE(second.book.tokenId(), "92");
        QCOMPARE(pair.historyCount(), 2016);
        click(get("basis1"));
        QVERIFY(pair.returns());
        QCOMPARE(pair.historyCount(), 2015);
        QCOMPARE(pair.liveCount(), 79);
        click(get("liveWindow1"));
        QCOMPARE(pair.minutes(), 15);
        window->resize(1050,590);
        QTest::qWait(60);
        capture(window, "pairSmall");
        window->resize(1280,720);
        QTest::qWait(60);
        capture(window, "pairMedium");
        click(itemByName(right, "ask0"));
        QTRY_COMPARE(trading.activeLeg(), 1);
        QTRY_VERIFY(get("priceField") && get("priceField")->isVisible());
        QCOMPARE(get("priceField")->property("text").toString(), "38,6");
        auto *grip = get("ticketGrip");
        QVERIFY(grip && grip->isVisible());
        QTRY_VERIFY(grip->width() > 100 && grip->height() > 20);
        const auto gripCenter = [grip] {
            return grip->mapToScene(grip->boundingRect().center()).toPoint();
        };
        const auto start = gripCenter();
        const auto end = start + QPoint(180, 32);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(window, end, 20);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
        QTRY_VERIFY((gripCenter() - end).manhattanLength() <= 2);
        QCOMPARE(get("priceField")->property("text").toString(), "38,6");
        QCOMPARE(trading.activeLeg(), 1);
        capture(window, "ticketB");
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, gripCenter());
        QTRY_VERIFY((gripCenter() - start).manhattanLength() <= 2);
        QCOMPARE(get("priceField")->property("text").toString(), "38,6");
        click(get("closePanel"));
        auto *chart = get("spreadChart");
        QTest::mouseMove(window, chart->mapToScene(chart->boundingRect().center()).toPoint());
        QTest::qWait(70);
        QVERIFY(!chart->property("selected").isNull());
        click(get("historyWindow0"));
        QCOMPARE(pair.days(), 1);
        QCOMPARE(pair.historyCount(), 0);
        QVERIFY(pair.series().isEmpty());
        pair.refresh();
        replies.back()->finish(503);
        QVERIFY(!pair.error().isEmpty());
        QCOMPARE(pair.liveCount(), 79);
        capture(window, "historyError");
        window->resize(510,740);
        QTest::qWait(120);
        click(get("summary"));
        capture(window,"detail");
        QTest::keyClick(window, Qt::Key_Escape);
        click(get("legTab0"));
        QTRY_VERIFY(get("marketUrl")->isVisible());
        click(get("legTab1"));
        QTRY_VERIFY(get("marketUrlB")->isVisible());
        click(get("pairVisibility"));
        QTRY_VERIFY(get("marketUrl")->isVisible() && !get("marketUrlB")->isVisible());
        QVERIFY(!get("summary")->isVisible() && !get("legTab1")->isVisible());
        click(get("pairVisibility"));
        QTRY_VERIFY(get("summary")->isVisible() && get("legTab1")->isVisible());
        click(get("legTab1"));
        click(get("clearB"));
        QTRY_VERIFY(!pair.paired());
        QCOMPARE(book.tokenId(), "21");
        QVERIFY(second.book.tokenId().isEmpty());
        QCOMPARE(pair.liveCount(), 0);
        paste("https://polymarket.com/market/price\nhttps://polymarket.com/event/test/lower");
        QTRY_VERIFY(session.loading() && second.session.loading());
        QCOMPARE(net.last->url().path(), "/markets/slug/price");
        QCOMPARE(second.net.last->url().path(), "/events/slug/test");
        net.last->finish(200, marketData);
        second.net.last->finish(200, eventData);
        QCOMPARE(book.tokenId(), "31");
        QCOMPARE(second.book.tokenId(), "21");
        QCOMPARE(get("marketUrl")->property("text").toString(), session.activeLink());
        QCOMPARE(get("marketUrlB")->property("text").toString(), second.session.activeLink());
        click(get("pairVisibility"));
        QTRY_VERIFY(!right->isVisible());
        QTRY_COMPARE(tapeCount(tapeA), 0);
        auto hostByLeg = [](int leg) -> QQuickWindow * {
            for (auto *w : QGuiApplication::topLevelWindows())
                if (w->isVisible() && w->objectName() == "bookWindow" + QString::number(leg))
                    return qobject_cast<QQuickWindow *>(w);
            return nullptr;
        };
        auto pressIn = [](QQuickWindow *host, const QString &name) {
            QTest::qWait(50);
            auto *item = itemByName(host->contentItem(), name);
            QVERIFY2(item && item->isVisible() && item->isEnabled(),qPrintable(name));
            QTest::mouseClick(host, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QTRY_VERIFY(get("newBookWindow") && get("newBookWindow")->isVisible());
        session.selectOutcome(1);
        click(get("newBookWindow"));
        QTRY_COMPARE(windows.count(), 1);
        QTRY_VERIFY(hostByLeg(2));
        auto *firstHost = hostByLeg(2);
        QVERIFY(trading.allOrders());
        auto child = [firstHost](const QString &name) {return itemByName(firstHost->contentItem(),name);};
        QTRY_VERIFY(child("windowMarket2"));
        auto *firstSession = qobject_cast<Session *>(child("windowMarket2")->property("session").value<QObject *>());
        QVERIFY(firstSession);
        QCOMPARE(firstSession->asset(), "32");
        QCOMPARE(firstSession->activeLink(),session.activeLink());
        session.selectOutcome(0);
        QCOMPARE(firstSession->asset(),"32");
        QCOMPARE(book.tokenId(),"31");
        auto *childBook = qobject_cast<OrderBook *>(child("windowMarket2")->property("book").value<QObject *>());
        auto *childTape = child("tradeTape");
        QVERIFY(childBook && childTape && childTape->isVisible());
        childBook->handleMessage(tapePrints("32", 523, 7, latest, true));
        QTRY_COMPARE(tapeCount(childTape), 7);
        QCOMPARE(tapeCount(tapeA), 0);
        capture(firstHost,"standalone");
        pressIn(firstHost, "orderButton");
        QTRY_COMPARE(trading.activeLeg(), 2);
        QTRY_VERIFY(child("priceField") && child("priceField")->isVisible());
        QVERIFY(!get("priceField") || !get("priceField")->isVisible());
        capture(firstHost,"standaloneTicket");
        pressIn(firstHost,"closePanel");
        QTRY_VERIFY(!window->property("dialogVisible").toBool());
        pressIn(firstHost,"outcome0");
        QCOMPARE(firstSession->asset(),"31");
        QTRY_COMPARE(tapeCount(childTape), 0);
        pressIn(firstHost,"outcome1");
        QCOMPARE(firstSession->asset(),"32");
        for (int i = 1; i < 30; ++i) {
            auto *button = get("newBookWindow");
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
            QCOMPARE(windows.count(),i+1);
        }
        QTRY_VERIFY(!get("newBookWindow")->isEnabled());
        QVERIFY(windows.create({},{}).isEmpty());
        QVERIFY(hostByLeg(31));
        window->requestActivate();
        click(get("section2"));
        QTRY_VERIFY(scanner.running() && scanNet.last && get("scannerPage")->isVisible());
        auto *cap = get("scannerMaxSpread");
        auto *minimum = get("scannerMinTrades");
        QVERIFY(cap && minimum);
        auto checkFilters = [&] {
            // A visible QML item may still have collapsed, moved off screen
            // or become covered by the results. Exercise the actual hit areas.
            window->requestActivate();
            QTest::qWait(60);
            // TextInput::boundingRect describes the rendered text, not the editor.
            const auto bounds = [](QQuickItem *item) {
                return item->mapRectToScene(QRectF(QPointF(), item->size()));
            };
            const auto page = bounds(get("scannerPage"));
            const auto title = bounds(get("scannerTitle"));
            const auto list = bounds(get("scannerList"));
            QVERIFY(!bounds(cap).intersects(bounds(minimum)));
            for (auto *field : {cap, minimum}) {
                QVERIFY(field == get(field->objectName()));
                QVERIFY(field->isVisible() && field->isEnabled());
                const auto rect = bounds(field);
                QVERIFY2(rect.width() >= 75 && rect.height() >= 30, qPrintable(field->objectName()));
                QVERIFY(page.contains(rect) && rect.top() >= title.bottom() && rect.bottom() <= list.top());
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, rect.center().toPoint());
                QTRY_VERIFY_WITH_TIMEOUT(field->hasActiveFocus(), 800);
            }
        };
        checkFilters();
        for (int i = 2; i < 32; ++i) {
            auto *host = hostByLeg(i);
            QVERIFY(host);
            QVERIFY(host->close());
        }
        QTRY_COMPARE(windows.count(),0);
        QCOMPARE(trading.activeLeg(),0);
        QVERIFY(!trading.allOrders());
        checkFilters();
        click(get("section0"));
        QTRY_VERIFY(get("newBookWindow")->isEnabled());
        window->resize(1440,840);
        click(get("section2"));
        checkFilters();
        capture(window, "scannerRunning");
        click(get("scannerStop"));
        QTRY_VERIFY(!scanner.running() && !scanner.error().isEmpty());
        checkFilters();
        click(get("scannerStart"));
        QTRY_VERIFY(scanner.running());
        const QStringList questions{
            "Will Bitcoin close below $90,000?", "Will Ethereum close above $4,000?",
            "Will gold reach a new high in December?", "Will the Fed change rates in December?",
            "Will silver close above $50?", "Will oil end the year above $80?",
            "Will it snow in London on New Year’s Day?", "Will the S&P 500 rise by 2% this week?",
            "Will Bitcoin close above $95,000?", "Will euro trade above $1.20?",
            "Will it rain tomorrow in Paris?"};
        QJsonArray markets, books, publicFills;
        for (int i = 0; i < questions.size(); ++i) {
            const QString slug = i ? "test-market-" + QString::number(i) : "lower";
            const QString event = i ? "test-event-" + QString::number(i) : "test";
            const auto one = QString::number(21+i*2), two = QString::number(22+i*2);
            const auto condition = QString("0x%1").arg(i+1, 64, 16, QChar('0'));
            for (int n = 0; n < 5 + (i*13)%49; ++n)
                publicFills.append(QJsonObject{{"condition_id",condition}, {"timestamp",scanner.scanStartedAt().toSecsSinceEpoch()-i},
                                  {"side","BUY"}, {"token_id",one}, {"size",14}, {"price",0.30}});
            markets.append(QJsonObject{{"conditionId",condition},{"slug", slug}, {"question",questions.at(i)},
                {"events",QJsonArray{QJsonObject{{"slug", event}}}}, {"clobTokenIds",QJsonArray{one,two}},
                {"outcomes",QJsonArray{"Yes","No"}}});
            // The final market is over the cap for both outcomes.
            const double bid = i == 10 ? .10 : .40 + i*.017;
            const double ask = i == 10 ? .25 : .52 + i*.009;
            auto addBook = [&](QString token, double price) {
                books.append(QJsonObject{{"asset_id", token},
                    {"bids", QJsonArray{QJsonObject{{"price",bid},{"size",16.5+12*i}}}},
                    {"asks", QJsonArray{QJsonObject{{"price",price},{"size",170.25-9*i}}}}});
            };
            addBook(one, ask - (i%2 == 0 ? .01 : 0));
            addBook(two, ask - (i%2 ? .01 : 0));
        }
        QCOMPARE(scanNet.last->url().path(),"/v2/trades");
        scanNet.last->finish(200, QJsonDocument(QJsonObject{{"data",publicFills},
                   {"pagination",QJsonObject{{"has_more",false}}}}).toJson());
        QTRY_COMPARE(scanNet.last->url().path(),"/markets/keyset");
        checkFilters();
        scanNet.last->finish(200, QJsonDocument(QJsonObject{{"markets",markets}}).toJson());
        QTRY_COMPARE(scanNet.last->url().path(), "/books");
        checkFilters();
        scanNet.last->finish(200,QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running() && scanner.error().isEmpty());
        QTRY_COMPARE(get("scannerList")->property("count").toInt(), 10);
        window->resize(1440,840);
        QTRY_VERIFY(get("scannerLink0") && get("scannerLink0")->isVisible());
        QCOMPARE(scanner.eligible(), 10);
        QCOMPARE(get("scannerSpread0")->property("text").toString(), "30%");
        QCOMPARE(get("scannerCents0")->property("text").toString(), "12¢");
        QVERIFY(get("scannerTitle")->property("text").toString().contains("30%"));
        QCOMPARE(get("scannerTrades0")->property("text").toString(),"5");
        capture(window, "scanner");
        checkFilters();
        click(get("scannerWindow0"));
        QTRY_VERIFY(hostByLeg(2) && windowsNet.last);
        QCOMPARE(windowsNet.last->url().path(),"/events/slug/test");
        windowsNet.last->finish(200,eventData);
        auto *fromList = itemByName(hostByLeg(2)->contentItem(),"windowMarket2");
        QVERIFY(fromList);
        auto *listSession = qobject_cast<Session *>(fromList->property("session").value<QObject *>());
        QVERIFY(listSession);
        QCOMPARE(listSession->asset(),"22");
        QCOMPARE(book.tokenId(),"31");
        QVERIFY(get("scannerPage")->isVisible());
        window->showMinimized();
        QTRY_COMPARE(window->visibility(), QWindow::Minimized);
        window->showNormal();
        QTRY_VERIFY(window->visibility() != QWindow::Minimized);
        checkFilters();
        QVERIFY(hostByLeg(2)->close());
        QTRY_COMPARE(windows.count(),0);
        checkFilters();
        click(get("scannerCopyAll"));
        const auto links = QGuiApplication::clipboard()->text().split('\n');
        QCOMPARE(links.size(), 10);
        for (int i = 0; i < links.size(); ++i)
            QCOMPARE(links.at(i), scanner.rows().at(i).toMap()["link"].toString());
        click(get("scannerCopy0"));
        QCOMPARE(QGuiApplication::clipboard()->text(), "https://polymarket.com/event/test/lower");
        window->resize(380,520);
        QTest::qWait(100);
        capture(window, "scannerSmall");
        checkFilters();
        click(get("scannerB0"));
        QTRY_VERIFY(second.session.loading() && right->isVisible());
        QCOMPARE(second.net.last->url().path(),"/events/slug/test");
        second.net.last->finish(200,eventData);
        QCOMPARE(second.book.tokenId(), "22");
        QCOMPARE(book.tokenId(), "31");
        click(get("section2"));
        QVERIFY(!scanner.running());
        QTRY_VERIFY(get("scannerA0") && get("scannerA0")->isVisible());
        click(get("scannerA0"));
        QTRY_VERIFY(session.loading());
        net.last->finish(200,eventData);
        QCOMPARE(book.tokenId(), "22");
        QCOMPARE(second.book.tokenId(), "22");

        click(get("section2"));
        QTRY_VERIFY(get("scannerMaxSpread") && get("scannerMinTrades"));
        checkFilters();
        QCOMPARE(cap->property("text").toString(), "30");
        QCOMPARE(minimum->property("text").toString(), "5");
        click(cap);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        paste("12,5");
        click(minimum);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Backspace);
        QVERIFY(!get("scannerStart")->isEnabled());
        QTest::keyClick(window, Qt::Key_3);
        QTRY_VERIFY(get("scannerStart")->isEnabled());
        click(get("section1"));
        window->resize(860,590);
        click(get("section2"));
        for (const int width : {860, 690, 689, 592, 589, 1440, 380}) {
            window->resize(width, 520);
            checkFilters();
            QCOMPARE(cap->property("text").toString(), "12,5");
            QCOMPARE(minimum->property("text").toString(), "3");
        }
        QCOMPARE(scanner.minTrades(), 5);
        QCOMPARE(scanner.maxSpreadPercent(), 30.);
        click(get("scannerStart"));
        QTRY_VERIFY(scanner.countingTrades());
        QCOMPARE(scanner.minTrades(), 3);
        QCOMPARE(scanner.maxSpreadPercent(), 12.5);
        QCOMPARE(scanNet.last->url().path(), "/v2/trades");
        scanNet.last->finish(200, R"({"data":[{}],"pagination":{"has_more":false}})");
        QTRY_VERIFY(get("scannerSkipTrades")->isVisible());
        capture(window, "scannerError");
        checkFilters();
        click(get("scannerSkipTrades"));
        QCOMPARE(minimum->property("text").toString(), "0");
        QCOMPARE(scanner.minTrades(), 0);
        QCOMPARE(scanner.maxSpreadPercent(), 12.5);
        QTRY_COMPARE(scanNet.last->url().path(), "/markets/keyset");
        QVERIFY(!QUrlQuery(scanNet.last->url()).hasQueryItem("condition_ids"));
        scanNet.last->finish(200, QJsonDocument(QJsonObject{{"markets",markets}}).toJson());
        QTRY_COMPARE(scanNet.last->url().path(), "/books");
        scanNet.last->finish(200, QJsonDocument(books).toJson());
        QTRY_VERIFY(!scanner.running() && scanner.error().isEmpty());
        QTRY_VERIFY(get("scannerTrades0") && get("scannerTrades0")->isVisible());
        QCOMPARE(get("scannerTrades0")->property("text").toString(), "—");
        QVERIFY(get("scannerTitle")->property("text").toString().contains("12,5%"));
        capture(window, "scannerBypass");
        checkFilters();
        click(minimum);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_5);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(scanner.countingTrades());
        QCOMPARE(scanner.minTrades(), 5);
        scanner.stop();
        QCOMPARE(warnings.count(),0);
    }

    void interaction()
    {
        TestNetwork net;
        MarketResolver resolver(net);
        Session session(resolver);
        OrderBook book;
        SecondMarket second(book);
        Trading trading(session, book);
        trading.setSecondMarket(second.session, second.book);
        trading.m_firstRun = false;
        connect(&session, &Session::watch, &book, [&book](const QString &token, const QString &) {
            book.clear();
            book.m_tokenId = token;
            emit book.tokenIdChanged();
            book.handleMessage(snapshot(token));
        });

        AppLanguage language;
        language.select("ru");
        QQmlApplicationEngine engine;
        connect(&language, &AppLanguage::changed, &engine, &QQmlEngine::retranslate);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        engine.setInitialProperties({{"languagePrefs",QVariant::fromValue(&language)},
                                     {"session", QVariant::fromValue(&session)},
                                     {"other", QVariant::fromValue(&second.session)},
                                     {"otherBook", QVariant::fromValue(&second.book)},
                                     {"historyModel", QVariant::fromValue(&second.trades)},
                                     {"analytics", QVariant::fromValue(&second.analytics)},
                                     {"trading", QVariant::fromValue(&trading)},
                                     {"book", QVariant::fromValue(&book)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->showNormal();
        window->resize(832, 848);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto get = [window](const QString &name) { return itemByName(window->contentItem(), name); };
        auto click = [window](QQuickItem *item) {
            QVERIFY(item && item->isVisible());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(item->boundingRect().center()).toPoint());
        };
        auto paste = [window](const QString &link) {
            QGuiApplication::clipboard()->setText(link);
            QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        };

        QVERIFY(get("marketUrl"));
        capture(window, "start");
        const QString url = "https://polymarket.com/event/test/lower";
        paste(url);
        QTRY_VERIFY(session.loading());
        QVERIFY(net.last);
        QCOMPARE(net.last->url().path(), "/events/slug/test");
        net.last->finish(200, eventData);
        QCOMPARE(session.activeLink(), url);
        QCOMPARE(session.marketIndex(), 1);
        QCOMPARE(book.tokenId(), "21");
        QCOMPARE(book.bestAsk(), 0.524);
        QTRY_COMPARE(get("streamStatus")->property("color").value<QColor>(),QColor("#44dea6"));
        QCOMPARE(get("balanceLabel")->property("funds").toString(),"—");
        QVERIFY(!get("centerButton"));
        QCOMPARE(get("appVersion")->property("text").toString(), "v" POLYBOOK_VERSION);
        QTest::qWait(75);
        capture(window, "book");
        auto *ladder = get("depthList");
        auto *chart = get("depthChart");
        QVERIFY(ladder && chart && chart->isVisible());
        QCOMPARE(chart->property("bidTotal").toDouble(), book.bids().last().toMap()["total"].toDouble());
        QCOMPARE(chart->property("askTotal").toDouble(), book.asks().last().toMap()["total"].toDouble());
        // The best bid and ask share the top row, on opposite sides of its midpoint.
        auto centered = [&] {
            auto *offer = get("ask0");
            auto *buy = get("bid0");
            if (!offer || !buy)
                return false;
            const auto left = buy->mapToItem(ladder, QPointF());
            const auto right = offer->mapToItem(ladder, QPointF());
            return qAbs(left.y()) < 1 && qAbs(right.y()) < 1 &&
                   qAbs(left.x()) < 1 && qAbs(right.x() - ladder->width() / 2) <= 1;
        };
        QTRY_COMPARE(ladder->property("count").toInt(), 29);
        QTRY_VERIFY_WITH_TIMEOUT(centered(), 1500);

        click(get("outcome1"));
        QCOMPARE(book.tokenId(), "22");
        click(get("markets"));
        QTest::qWait(80);
        capture(window, "popup");
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(session.marketIndex(), 0);
        QCOMPARE(book.tokenId(), "11");
        QCOMPARE(session.outcomeIndex(), 0);

        QTest::qWait(50); // Allow the token change to reset the viewport first.
        ladder->setProperty("contentY", 144.0);
        book.handleMessage(R"({"event_type":"price_change","price_changes":[
            {"asset_id":"11","price":"0.522","size":"139.72","side":"BUY"}]})");
        QTRY_COMPARE(book.bids().first().toMap()["size"].toDouble(), 139.72);
        QCOMPARE(ladder->property("contentY").toDouble(), 144.0);
        ladder->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_VERIFY_WITH_TIMEOUT(centered(), 1500);

        paste("https://example.org/market/not-real");
        QTRY_VERIFY(!session.error().isEmpty());
        QCOMPARE(book.tokenId(), "11");
        QCOMPARE(session.activeLink(), url);
        capture(window, "error");

        paste("https://polymarket.com/market/price");
        QTRY_VERIFY(session.loading());
        net.last->finish(200, marketData);
        QCOMPARE(session.markets().size(), 1);
        QCOMPARE(book.tokenId(), "31");
        window->resize(536, 520);
        QTest::qWait(100);
        QTRY_VERIFY_WITH_TIMEOUT(centered(), 1500);
        capture(window, "compact");
        window->resize(380, 520);
        QTest::qWait(100);
        QTRY_VERIFY_WITH_TIMEOUT(centered(), 1500);
        QVERIFY(chart->isVisible());
        capture(window, "narrow");
        book.reconnect();
        QVERIFY(book.stale());
        QVERIFY(get("orderButton") && !get("orderButton")->isEnabled());
        QVERIFY(get("bid0") && !get("bid0")->isEnabled());
        capture(window, "stale");
        QCOMPARE(warnings.count(), 0);
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir isolated;
    if (!isolated.isValid()) return 1;
    qputenv("XDG_DATA_HOME", isolated.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", isolated.path().toUtf8());
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName("PolybookTest");
    QCoreApplication::setApplicationName("PolybookTest");
    QCoreApplication::setApplicationVersion(POLYBOOK_VERSION);
    QQuickStyle::setStyle("Basic");
    OrderBookTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "book_test.moc"
