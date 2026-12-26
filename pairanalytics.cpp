#include "pairanalytics.h"
#include "orderbook.h"
#include "pricehistory.h"

#include <QPointF>
#include <algorithm>
#include <cmath>

namespace {
double midpoint(const OrderBook &book)
{
    if (!book.hasSnapshot() || book.stale() || book.tokenId().isEmpty()
        || book.bestBid() <= 0 || book.bestAsk() < book.bestBid())
        return qQNaN();
    // Two quotes with the same sum in ticks must give exactly the same mid.
    return (qRound(book.bestBid() * 10000) + qRound(book.bestAsk() * 10000)) / 20000.;
}
}

PairAnalytics::PairAnalytics(OrderBook &a, OrderBook &b, PriceHistory &history, QObject *parent)
    : QObject(parent), m_a(a), m_b(b), m_history(history)
{
    for (auto *book : {&a, &b}) {
        connect(book, &OrderBook::tokenIdChanged, this, &PairAnalytics::selectionChanged);
        connect(book, &OrderBook::bookChanged, this, &PairAnalytics::updateQuotes);
        connect(book, &OrderBook::statusChanged, this, &PairAnalytics::updateQuotes);
    }
    m_clock.setTimerType(Qt::PreciseTimer);
    connect(&m_clock, &QTimer::timeout, this, [this] { sample(QDateTime::currentSecsSinceEpoch()); });
    m_download.setSingleShot(true);
    m_refresh.setSingleShot(true);
    connect(&m_download, &QTimer::timeout, this, &PairAnalytics::refresh);
    connect(&m_refresh, &QTimer::timeout, this, &PairAnalytics::refresh);
    connect(&m_history, &PriceHistory::changed, this, &PairAnalytics::receivedHistory);
    selectionChanged();
}

bool PairAnalytics::paired() const
{
    return !m_a.tokenId().isEmpty() && !m_b.tokenId().isEmpty() && !duplicate();
}

bool PairAnalytics::duplicate() const
{
    return !m_a.tokenId().isEmpty() && m_a.tokenId() == m_b.tokenId();
}

double PairAnalytics::spread() const
{
    return paired() ? std::log(m_midA / m_midB) : missing;
}

void PairAnalytics::selectionChanged()
{
    m_clock.stop();
    m_ticks.clear();
    calculateLive();
    updateQuotes();
    emit quotesChanged();
    resetHistory();
    if (paired())
        m_clock.start(1000);
}

void PairAnalytics::updateQuotes()
{
    const double a = midpoint(m_a), b = midpoint(m_b);
    const auto same = [](double x, double y) {
        return x == y || (std::isnan(x) && std::isnan(y));
    };
    if (same(a, m_midA) && same(b, m_midB)) return;
    m_midA = a;
    m_midB = b;
    if (!m_ticks.empty() && !std::isfinite(spread())) {
        m_ticks.clear();
        calculateLive();
    }
    emit quotesChanged();
}

void PairAnalytics::sample(qint64 second)
{
    if (!std::isfinite(spread())) return;
    if (!m_ticks.empty() && second == m_ticks.back().time) return;
    if (!m_ticks.empty() && second < m_ticks.back().time) m_ticks.clear();
    // Keep an extra endpoint for the first return in the longest window.
    while (!m_ticks.empty() && m_ticks.front().time < second - 3600)
        m_ticks.pop_front();
    m_ticks.push_back({second, m_midA, m_midB});
    calculateLive();
}

PairAnalytics::Correlation PairAnalytics::correlate(const Samples &data, int step, qint64 start) const
{
    // Welford's centered sums avoid cancellation on nearly constant prices.
    double mx = 0, my = 0, xx = 0, yy = 0, xy = 0;
    Correlation result;
    const Sample *previous = nullptr;
    for (const auto &point : data) {
        const auto *prior = previous;
        previous = &point;
        if (point.time < start) continue;
        double x = point.a, y = point.b;
        if (m_returns) {
            if (!prior || point.time - prior->time != step) continue;
            x = std::log(point.a / prior->a);
            y = std::log(point.b / prior->b);
        }
        const double dx = x - mx, dy = y - my;
        ++result.count;
        mx += dx / result.count;
        my += dy / result.count;
        xx += dx * (x - mx);
        yy += dy * (y - my);
        xy += dx * (y - my);
    }
    if (result.count >= minimumCount() && xx > 0 && yy > 0)
        result.value = std::clamp(xy / std::sqrt(xx * yy), -1., 1.);
    return result;
}

void PairAnalytics::calculateLive()
{
    m_live = m_ticks.empty() ? Correlation{} :
        correlate(m_ticks, 1, m_ticks.back().time - 60 * m_minutes + 1);
    emit liveChanged();
}

void PairAnalytics::setMinutes(int minutes)
{
    if (minutes == m_minutes || (minutes != 5 && minutes != 15 && minutes != 60)) return;
    m_minutes = minutes;
    emit optionsChanged();
    calculateLive();
}

void PairAnalytics::setReturns(bool useReturns)
{
    if (m_returns == useReturns) return;
    m_returns = useReturns;
    emit optionsChanged();
    calculateLive();
    calculateHistory();
}

void PairAnalytics::setDays(int days)
{
    if (days == m_days || (days != 1 && days != 7 && days != 30)) return;
    m_days = days;
    emit optionsChanged();
    resetHistory();
}

bool PairAnalytics::loading() const { return m_download.isActive() || m_history.loading(); }
QString PairAnalytics::error() const { return m_history.error(); }

void PairAnalytics::resetHistory()
{
    m_download.stop();
    m_refresh.stop();
    if (paired()) m_download.start(250);
    m_history.clear();
}

void PairAnalytics::refresh()
{
    if (!paired() || m_history.loading()) return;
    m_refresh.stop();
    m_download.stop();
    m_history.load(m_a.tokenId(), m_b.tokenId(), m_days, stepMinutes());
}

void PairAnalytics::receivedHistory()
{
    if (m_history.loading()) {
        emit historyChanged();
        return;
    }
    m_past.clear();
    m_series.clear();
    const auto &a = m_history.pricesA();
    const auto &b = m_history.pricesB();
    const int step = stepMinutes() * 60;
    // Match completed, simultaneous grid observations. A final irregular
    // print is not a substitute for the price at the bucket boundary.
    for (auto it = a.cbegin(); it != a.cend(); ++it) {
        if (it.key() % step) continue;
        const auto other = b.constFind(it.key());
        if (other == b.cend()) continue;
        m_past.push_back({it.key(), it.value(), other.value()});
        m_series.append(QPointF(it.key(), std::log(it.value() / other.value())));
    }
    emit seriesChanged();
    calculateHistory();
    if (paired() && !m_download.isActive())
        m_refresh.start(step * 1000);
}

void PairAnalytics::calculateHistory()
{
    m_historical = correlate(m_past, stepMinutes() * 60, 0);
    emit historyChanged();
}
