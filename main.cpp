#include "applanguage.h"
#include "holdings.h"
#include "spreadscanner.h"
#include "windowbooks.h"
#include "orderbook.h"
#include "session.h"
#include "pairanalytics.h"
#include "pricehistory.h"
#include "tradehistory.h"
#include "trading.h"

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSslSocket>
#include <QSettings>
#include <QTemporaryDir>
#include <memory>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName("PMArbitrage");
    QCoreApplication::setOrganizationName("PMArbitrage");
    const bool selfTest = app.arguments().value(1) == "--self-test";
    std::unique_ptr<QTemporaryDir> temporary;
    if (selfTest) {
        temporary = std::make_unique<QTemporaryDir>();
        if (!temporary->isValid()) return 2;
        QCoreApplication::setApplicationName("PMArbitrageSelfTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temporary->path());
    }
    QCoreApplication::setApplicationVersion(POLYBOOK_VERSION);
    QGuiApplication::setDesktopFileName("pmarbitrage");
    QGuiApplication::setWindowIcon(QIcon(":/ui/icon.png"));
    QQuickStyle::setStyle("Basic");

    MarketResolver resolver, otherResolver;
    Session session(resolver), other(otherResolver);
    OrderBook book, otherBook;
    QObject::connect(&session, &Session::watch, &book, &OrderBook::subscribe);

    QObject::connect(&other, &Session::watch, &otherBook, &OrderBook::subscribe);
    PriceHistory history;
    TradeHistory trades;
    PairAnalytics pair(book, otherBook, history);
    Trading trading(session, book);
    trading.setSecondMarket(other, otherBook);
    Holdings holdings(session, other, trading);
    WindowBooks windows(session, trading, holdings);
    SpreadScanner scanner;
    AppLanguage language;
    if (!language.chosen()) language.select("ru");
    QQmlApplicationEngine engine;
    QObject::connect(&language, &AppLanguage::changed, &engine, &QQmlEngine::retranslate);
    engine.setInitialProperties({
        {"languagePrefs", QVariant::fromValue(&language)},
        {"session", QVariant::fromValue(&session)},
        {"trading", QVariant::fromValue(&trading)},
        {"book", QVariant::fromValue(&book)},
        {"other", QVariant::fromValue(&other)},
        {"otherBook", QVariant::fromValue(&otherBook)},
        {"analytics", QVariant::fromValue(&pair)},
        {"historyModel", QVariant::fromValue(&trades)},
        {"holdingsModel", QVariant::fromValue(&holdings)},
        {"scannerModel", QVariant::fromValue(&scanner)},
        {"windowBooks", QVariant::fromValue(&windows)},
        {"otherLink", selfTest ? QString{} : app.arguments().value(2)},
        {"initialLink", selfTest ? QString{} : app.arguments().value(1)}
    });
    engine.load(QUrl(QStringLiteral("qrc:/ui/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (selfTest) {
        app.processEvents();
        if (!QSslSocket::supportsSsl() || QGuiApplication::windowIcon().pixmap(32).isNull()) return 3;
        language.select("zh-CN");
        if (QCoreApplication::translate("Main", "Стакан заявок") != "订单簿") return 5;
        language.select("en");
        if (QCoreApplication::translate("Main", "Стакан заявок") != "Order book") return 6;
        return trading.testWorker() ? 0 : 7;
    }
    trading.startup();
    return app.exec();
}
