#include "windowbooks.h"
#include "holdings.h"
#include "orderbook.h"
#include "session.h"
#include "trading.h"
#include <QNetworkAccessManager>
#include <utility>

WindowBooks::WindowBooks(Session &source, Trading &trading, Holdings &holdings,
                         QNetworkAccessManager *network, Subscriber subscriber)
    : m_source(source), m_trading(trading), m_holdings(holdings),
      m_network(network ? network : new QNetworkAccessManager(this)),
      m_subscribe(std::move(subscriber))
{
}

int WindowBooks::limit() const { return Trading::windowCountLimit; }

QVariantMap WindowBooks::create(const QString &url, const QString &asset)
{
    if (count() >= limit() || url.isEmpty() != asset.isEmpty()) return {};
    int leg = 2;
    while (m_entries.contains(leg)) ++leg;
    auto *owner = new QObject(this);
    auto *resolver = new MarketResolver(*m_network, owner);
    auto *session = new Session(*resolver, owner);
    auto *book = new OrderBook(owner, m_network);
    if (!m_trading.attachWindow(leg, *session, *book)) {
        delete owner;
        return {};
    }
    m_entries.insert(leg, {owner, session, book});
    connect(session, &Session::watch, book, [this, book](const QString &token, const QString &tick) {
        if (m_subscribe) m_subscribe(*book, token, tick);
        else book->subscribe(token, tick);
    });
    if (url.isEmpty()) session->copySelection(m_source);
    else session->openAsset(url, asset);
    m_holdings.addWindow(*session);
    emit countChanged();
    return {{"leg", leg}, {"session", QVariant::fromValue(session)}, {"book", QVariant::fromValue(book)}};
}

bool WindowBooks::release(int leg, QObject *host)
{
    if (!m_entries.contains(leg) || !m_trading.detachWindow(leg)) return false;
    const auto entry = m_entries.take(leg);
    m_holdings.removeWindow(*entry.session);
    entry.session->cancel();
    entry.book->clear();
    // Keep objects alive until QML has removed every binding to this window.
    if (host) connect(host, &QObject::destroyed, entry.owner, &QObject::deleteLater);
    else entry.owner->deleteLater();
    emit countChanged();
    return true;
}
