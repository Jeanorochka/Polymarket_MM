#include "orderbook.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QWebSocket>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
// The smallest supported CLOB tick is $0.0001. Integer keys let a change
// at "0.4100" update exactly the same price level as a snapshot at "0.41".
constexpr int scale = 10'000;

double number(const QJsonValue &value)
{
    if (value.isDouble())
        return value.toDouble();
    bool ok = false;
    const double result = value.toString().toDouble(&ok);
    return ok && std::isfinite(result) ? result : -1;
}

int units(const QJsonValue &value)
{
    const double price = number(value);
    if (price <= 0 || price > 1)
        return -1;
    const int rounded = qRound(price * scale);
    return rounded > 0 && std::abs(price * scale - rounded) < 1e-7 ? rounded : -1;
}

int decimals(int price)
{
    if (price <= 0 || price % 100 == 0)
        return 0;
    return price % 10 == 0 ? 1 : 2;
}

qint64 sequence(const QJsonObject &item)
{
    const auto seq = item.value("seq");
    if (seq.isDouble())
        return seq.toInteger(-1);
    bool ok = false;
    const auto n = seq.toString().toLongLong(&ok);
    return ok ? n : -1;
}

template<class Side>
bool setLevel(Side &levels, const QJsonObject &row)
{
    const int price = units(row.value("price"));
    const double size = number(row.value("size"));
    if (price < 0 || size < 0)
        return false;
    if (size == 0)
        levels.erase(price);
    else
        levels[price] = size;
    return true;
}

template<class Side>
bool readLevels(Side &levels, const QJsonValue &rows)
{
    if (!rows.isArray())
        return false;
    for (const auto &row : rows.toArray())
        if (!setLevel(levels, row.toObject()))
            return false;
    return true;
}
} // namespace

OrderBook::OrderBook(QObject *parent, QNetworkAccessManager *network)
    : QObject(parent), m_http(network ? network : new QNetworkAccessManager(this))
{
    m_retry.setSingleShot(true);
    m_watchdog.setSingleShot(true);
    m_render.setSingleShot(true);
    m_render.setInterval(60);
    connect(&m_retry, &QTimer::timeout, this, &OrderBook::openStream);
    connect(&m_watchdog, &QTimer::timeout, this, &OrderBook::reconnect);
    connect(&m_render, &QTimer::timeout, this, &OrderBook::publish);
    connect(&m_poll, &QTimer::timeout, this, &OrderBook::requestSnapshot);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        if (m_socket)
            m_socket->sendTextMessage(QStringLiteral("PING"));
    });
}

OrderBook::~OrderBook()
{
    closeStream();
    cancelRequest();
}

void OrderBook::setStatus(const QString &state, const QString &message)
{
    if (m_state == state && m_message == message)
        return;
    m_state = state;
    m_message = message;
    emit statusChanged();
}

void OrderBook::clear()
{
    closeStream();
    cancelRequest();
    m_poll.stop();
    m_retry.stop();
    m_retryMs = 1000;
    m_tokenId.clear();
    m_buy.clear();
    m_sell.clear();
    m_bids.clear();
    m_asks.clear();
    m_updatedAt = {};
    m_bestBid = m_bestAsk = m_lastPrice = -1;
    m_priceDecimals = m_tick = 0;
    m_minimum = 0;
    m_trade = -1;
    setStatus("idle", {});
    emit tokenIdChanged();
    emit bookChanged();
}

void OrderBook::subscribe(const QString &tokenId, const QString &tickSize)
{
    const auto token = tokenId.trimmed();
    clear();
    if (token.isEmpty())
        return;
    m_tokenId = token;
    m_tick = units(tickSize);
    m_priceDecimals = decimals(m_tick);
    emit tokenIdChanged();
    emit bookChanged();
    setStatus("connecting", tr("Подключаемся к Polymarket…"));
    openStream();
    m_poll.start(2000);
    requestSnapshot();
}

void OrderBook::openStream()
{
    if (m_tokenId.isEmpty() || m_socket)
        return;

    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::connected, this, [this] {
        const QJsonObject request{{"assets_ids", QJsonArray{m_tokenId}},
                                  {"type", "market"}, {"custom_feature_enabled", true}};
        m_heartbeat.start(10'000);
        m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact)));
    });
    connect(m_socket, &QWebSocket::textMessageReceived, this, &OrderBook::handleMessage);
    connect(m_socket, &QWebSocket::disconnected, this, &OrderBook::reconnect);
    connect(m_socket, &QWebSocket::errorOccurred, this, &OrderBook::reconnect);
    m_watchdog.start(15'000); // A subscription must produce its own initial book.
    m_socket->open(QUrl(QStringLiteral("wss://ws-subscriptions-clob.polymarket.com/ws/market")));
}

void OrderBook::closeStream()
{
    m_heartbeat.stop();
    m_watchdog.stop();
    m_render.stop();
    m_streamReady = false;
    m_sequence = -1;
    m_epoch.clear();
    if (auto *socket = std::exchange(m_socket, nullptr)) {
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
}

void OrderBook::reconnect()
{
    // Do not publish any partially applied batch. Keep the last consistent
    // display while obtaining a replacement snapshot on a new subscription.
    const bool wasOpen = m_socket != nullptr;
    if (m_streamReady)
        cancelRequest();
    closeStream();
    if (wasOpen && !m_tokenId.isEmpty()) {
        m_retry.start(m_retryMs);
        m_retryMs = std::min(m_retryMs * 2, 30'000);
        if (!m_poll.isActive())
            m_poll.start(2000);
    }
    if (m_state != "polling")
        setStatus("reconnecting", tr("Поток прерван. Переподключаемся…"));
}

void OrderBook::cancelRequest()
{
    if (auto *reply = std::exchange(m_reply, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void OrderBook::requestSnapshot()
{
    // REST snapshots are a fallback only. Never apply stream deltas to an
    // HTTP snapshot, or let a late HTTP reply overwrite an active stream.
    if (m_reply || m_streamReady || m_tokenId.isEmpty())
        return;
    QUrl url(QStringLiteral("https://clob.polymarket.com/book"));
    url.setQuery(QUrlQuery{{"token_id", m_tokenId}});
    QNetworkRequest request(url);
    request.setTransferTimeout(8000);
    request.setRawHeader("Accept", "application/json");
    m_reply = m_http->get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this, reply = m_reply] {
        reply->deleteLater();
        if (reply != m_reply)
            return;
        m_reply = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (m_streamReady) {
            // Some opening WS snapshots omit the most recent trade. Only
            // fill in a missing trade, never replace newer stream data.
            if (reply->error() == QNetworkReply::NoError) {
                const auto book = QJsonDocument::fromJson(reply->readAll()).object();
                if (book.value("asset_id").toString() == m_tokenId) {
                    if (m_trade < 0)
                        m_trade = units(book.value("last_trade_price"));
                    if (m_tick <= 0)
                        m_tick = units(book.value("tick_size"));
                    if (m_minimum <= 0)
                        m_minimum = qMax(0., number(book.value("min_order_size")));
                    if (!m_render.isActive())
                        m_render.start();
                }
            }
            return;
        }
        if (reply->error() == QNetworkReply::NoError) {
            const auto book = QJsonDocument::fromJson(reply->readAll()).object();
            if (book.value("asset_id").toString() == m_tokenId && applySnapshot(book, false)) {
                m_poll.setInterval(2000);
                return;
            }
        }
        m_poll.setInterval(status == 429 || status == 404 ? 15'000 : 5000);
        setStatus("reconnecting", status == 404
                    ? tr("Для этого исхода стакан пока недоступен. Повторяем запрос…")
                    : tr("Не удалось обновить стакан. Повторяем запрос…"));
    });
}

void OrderBook::handleMessage(const QString &text)
{
    if (m_tokenId.isEmpty())
        return;
    if (text == "PONG") {
        if (m_streamReady && m_socket)
            m_watchdog.start(25'000);
        return;
    }
    const auto document = QJsonDocument::fromJson(text.toUtf8());
    if (document.isNull()) {
        reconnect();
        return;
    }
    const auto events = document.isArray() ? document.array() : QJsonArray{document.object()};
    for (const auto &item : events) {
        if (!handleEvent(item.toObject())) {
            reconnect();
            return;
        }
        if (m_tokenId.isEmpty())
            return;
    }
    if (m_streamReady && m_socket)
        m_watchdog.start(25'000);
}

bool OrderBook::handleEvent(const QJsonObject &event)
{
    const QString type = event.value("event_type").toString();
    if (type == "market_resolved" && event.value("assets_ids").toArray().contains(m_tokenId)) {
        clear();
        setStatus("error", tr("Рынок закрыт. Выберите другой рынок."));
        return true;
    }
    if (type == "price_change") {
        if (!m_streamReady)
            return true;
        const auto changes = event.value("price_changes");
        return changes.isArray() && applyChanges(changes.toArray());
    }
    if (event.value("asset_id").toString() != m_tokenId)
        return true;
    if (type == "book")
        return applySnapshot(event, true);
    if (type == "last_trade_price") {
        const int price = units(event.value("price"));
        if (price > 0)
            m_trade = price;
    } else if (type == "tick_size_change") {
        const int tick = units(event.value("new_tick_size"));
        if (tick > 0)
            m_tick = tick;
    } else {
        return true;
    }
    if (m_streamReady && !m_render.isActive())
        m_render.start();
    return true;
}

bool OrderBook::applySnapshot(const QJsonObject &book, bool stream)
{
    const QString epoch = book.value("epoch").toString();
    const auto seq = sequence(book);
    if (stream && m_streamReady && m_epoch == epoch && seq >= 0 && seq < m_sequence)
        return true;

    decltype(m_buy) buy;
    decltype(m_sell) sell;
    if (!readLevels(buy, book.value("bids")) || !readLevels(sell, book.value("asks")))
        return false;

    m_buy.swap(buy);
    m_sell.swap(sell);
    const double minimum = number(book.value("min_order_size"));
    if (minimum > 0)
        m_minimum = minimum;
    const int tick = units(book.value("tick_size"));
    const int trade = units(book.value("last_trade_price"));
    if (tick > 0)
        m_tick = tick;
    if (trade > 0)
        m_trade = trade;

    if (stream) {
        m_epoch = epoch;
        m_sequence = seq;
        m_streamReady = true;
        m_retryMs = 1000;
        m_poll.stop();
        if (m_trade > 0)
            cancelRequest();
        setStatus("live", tr("Поток подключён"));
    } else {
        setStatus("polling", tr("Обновление по HTTP каждые 2 секунды"));
    }
    publish();
    return true;
}

bool OrderBook::applyChanges(const QJsonArray &changes)
{
    // https://docs.polymarket.com/market-data/realtime-data
    // Sequence numbers are optional on the initial snapshot and restart
    // on a new epoch. An unnumbered change after a numbered one is a gap.
    for (const auto &entry : changes) {
        const auto row = entry.toObject();
        if (row.value("asset_id").toString() != m_tokenId)
            continue;
        const auto seq = sequence(row);
        const auto epoch = row.value("epoch").toString();
        if (m_sequence >= 0) {
            if (m_epoch != epoch || seq < 0)
                return false;
            if (seq <= m_sequence)
                continue;
            if (seq - m_sequence != 1)
                return false;
        }
        const auto side = row.value("side").toString();
        if (side == "BUY") {
            if (!setLevel(m_buy, row))
                return false;
        } else if (side == "SELL") {
            if (!setLevel(m_sell, row))
                return false;
        } else {
            return false;
        }
        m_sequence = seq;
        m_epoch = epoch;
        if (!m_render.isActive())
            m_render.start();
    }
    return true;
}

double OrderBook::suggestedCents(bool buy) const
{
    const double best = buy ? bestBid() : bestAsk();
    if (!hasSnapshot() || stale() || best <= 0 || m_tick <= 0)
        return 0;
    const int price = qRound(best * scale) + (buy ? m_tick : -m_tick);
    if (price <= 0 || price >= scale || price % m_tick != 0)
        return 0;
    return price / 100.;
}

double OrderBook::spread() const
{
    if (m_bestAsk < 0 || m_bestBid < 0)
        return -1;
    return qRound((m_bestAsk - m_bestBid) * scale) / double(scale);
}

void OrderBook::publish()
{
    m_render.stop();
    if (!m_streamReady && m_state != "polling")
        return;
    m_priceDecimals = std::max(decimals(m_tick), decimals(m_trade));
    const auto volume = [](const auto &levels) {
        double amount = 0;
        for (const auto &entry : levels)
            amount += entry.second;
        return amount;
    };
    const double maxVolume = std::max(volume(m_buy), volume(m_sell));
    const auto ladder = [this, maxVolume](const auto &levels) {
        QVariantList rows;
        rows.reserve(levels.size());
        double total = 0, cost = 0;
        for (const auto &[key, size] : levels) {
            const double price = key / double(scale);
            m_priceDecimals = std::max(m_priceDecimals, decimals(key));
            total += size;
            cost += price * size;
            rows.append(QVariantMap{{"price", price}, {"size", size}, {"total", total},
                                    {"cost", cost}, {"depth", total / maxVolume}});
        }
        return rows;
    };
    m_bids = ladder(m_buy);
    m_asks = ladder(m_sell);
    m_bestBid = m_buy.empty() ? -1 : m_buy.begin()->first / double(scale);
    m_bestAsk = m_sell.empty() ? -1 : m_sell.begin()->first / double(scale);
    m_lastPrice = m_trade < 0 ? -1 : m_trade / double(scale);
    m_updatedAt = QDateTime::currentDateTime();
    emit bookChanged();
}
