#include "session.h"

Session::Session(MarketResolver &resolver, QObject *parent)
    : QObject(parent), m_resolver(resolver)
{
    connect(&resolver, &MarketResolver::failed, this, [this](const QString &message) {
        m_pending.clear();
        m_error = message;
        emit requestChanged();
    });
    connect(&resolver, &MarketResolver::resolved, this,
            [this](const QString &title, const QList<MarketInfo> &markets, int selected) {
        if (!loading())
            return;
        if (selected < 0 || selected >= markets.size()) {
            m_pending.clear();
            m_error = tr("Для этого события нет открытых рынков.");
            emit requestChanged();
            return;
        }
        // A scanner result refers to a particular outcome, even if the order
        // of outcomes has changed since the scan. Never fall back to index 0.
        const auto outcome = m_requestedAsset.isEmpty() ? 0
            : markets.at(selected).tokenIds.indexOf(m_requestedAsset);
        if (outcome < 0) {
            m_pending.clear();
            m_error = tr("Этот исход больше недоступен. Обновите сканер.");
            emit requestChanged();
            return;
        }
        m_title = title;
        m_markets = markets;
        m_questions.clear();
        for (const MarketInfo &market : markets)
            m_questions << market.question;
        m_link = m_pending;
        m_pending.clear();
        m_error.clear();
        activate(selected, int(outcome));
        emit requestChanged();
    });
}

QStringList Session::outcomes() const
{
    return m_market < 0 ? QStringList{} : m_markets.at(m_market).outcomes;
}

void Session::copySelection(const Session &source)
{
    if (source.m_market < 0 || &source == this) return;
    cancel();
    m_title = source.m_title;
    m_questions = source.m_questions;
    m_link = source.m_link;
    m_markets = source.m_markets;
    activate(source.m_market, source.m_outcome);
}

void Session::open(const QString &url)
{
    openAsset(url, {});
}

void Session::openAsset(const QString &url, const QString &asset)
{
    const QString link = url.trimmed();
    if (link.isEmpty() || (link == m_pending && asset == m_requestedAsset))
        return;
    m_requestedAsset = asset;
    m_pending = link;
    m_error.clear();
    emit requestChanged();
    m_resolver.resolve(link);
}

void Session::cancel()
{
    m_resolver.cancel();
    m_pending.clear();
    m_error.clear();
    emit requestChanged();
}

void Session::close()
{
    cancel();
    if (m_market < 0) return;
    m_market = m_outcome = -1;
    m_markets.clear();
    m_questions.clear();
    m_title.clear();
    m_link.clear();
    emit watch({}, {});
    emit selectionChanged();
}

void Session::selectMarket(int index)
{
    if (index >= 0 && index < m_markets.size() && index != m_market)
        activate(index, 0);
}

void Session::selectOutcome(int index)
{
    if (m_market >= 0 && index >= 0 && index < outcomes().size() && index != m_outcome)
        activate(m_market, index);
}

void Session::reconnect()
{
    if (m_market >= 0)
        activate(m_market, m_outcome);
}

void Session::activate(int market, int outcome)
{
    const auto &info = m_markets.at(market);
    m_market = market;
    m_outcome = outcome;
    emit watch(info.tokenIds.at(outcome), info.tickSize);
    emit selectionChanged();
}
