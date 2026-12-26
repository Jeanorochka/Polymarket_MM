#include "tradehistory.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUrlQuery>
#include <cmath>

TradeHistory::TradeHistory(QObject *parent, QNetworkAccessManager *network)
    : QObject(parent), m_network(network ? network : new QNetworkAccessManager(this))
{
}

TradeHistory::~TradeHistory() { cancel(); }

void TradeHistory::cancel()
{
    for (auto *reply : {m_activity, m_stats}) {
        if (!reply) continue;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_activity = m_stats = nullptr;
}

void TradeHistory::resetFees()
{
    m_charged = m_refunded = m_paid = absent;
    m_asOf = {};
}

void TradeHistory::setAddress(const QString &input)
{
    static const QRegularExpression wallet("^0x[0-9a-f]{40}$");
    const auto address = input.trimmed().toLower();
    const bool valid = wallet.match(address).hasMatch() && address != "0x" + QString(40, '0');
    if (valid && address == m_address) {
        refresh();
        return;
    }
    cancel();
    m_cursor.clear();
    m_rows.clear();
    m_updatedAt = {};
    resetFees();
    m_feeError.clear();
    m_error.clear();
    m_address = valid ? address : QString{};
    if (!valid && !address.isEmpty())
        m_error = tr("Проверьте публичный адрес кошелька Polymarket.");
    emit addressChanged();
    emit rowsChanged();
    if (valid) refresh();
    else emit stateChanged();
}

void TradeHistory::refresh()
{
    if (m_address.isEmpty() || loading()) return;
    m_error.clear();
    m_feeError.clear();
    request(false);
    request(true);
    emit stateChanged();
}

void TradeHistory::loadMore()
{
    if (loading() || !more()) return;
    m_error.clear();
    request(false, m_cursor);
    emit stateChanged();
}

void TradeHistory::request(bool fees, const QString &cursor)
{
    QUrl url(fees ? "https://data-api.polymarket.com/v2/user-stats"
                  : "https://data-api.polymarket.com/v2/activity");
    QUrlQuery query;
    query.addQueryItem("user", m_address);
    if (!fees) {
        // Cursors do not carry the user, type or time window.
        query.addQueryItem("type", "TRADE");
        query.addQueryItem("start", "1");
        query.addQueryItem("limit", "100");
        if (!cursor.isEmpty()) query.addQueryItem("cursor", QUrl::toPercentEncoding(cursor));
    }
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    req.setRawHeader("Accept", "application/json");
    auto *reply = m_network->get(req);
    (fees ? m_stats : m_activity) = reply;
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, fees, cursor] {
        auto &pending = fees ? m_stats : m_activity;
        if (pending != reply) return;
        pending = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto &message = fees ? m_feeError : m_error;
        if (status == 429) {
            message = tr("Polymarket временно ограничил запросы. Повторите позже.");
        } else if (status != 200 || reply->error() != QNetworkReply::NoError) {
            message = status >= 300 ? tr("Ошибка Polymarket (HTTP %1).").arg(status)
                                    : tr("Не удалось подключиться к Polymarket. Проверьте соединение.");
        } else {
            const auto body = QJsonDocument::fromJson(reply->readAll()).object();
            if (!(fees ? parseFees(body) : parseActivity(body, cursor)))
                message = tr("Polymarket вернул некорректные данные аккаунта.");
        }
        if (fees && !message.isEmpty()) resetFees();
        emit stateChanged();
    });
}

bool TradeHistory::parseActivity(const QJsonObject &root, const QString &cursor)
{
    const auto page = root["pagination"].toObject();
    const auto next = page["next_cursor"].toString();
    if (!root["data"].isArray() || !page["has_more"].isBool()
        || page["has_more"].toBool() != !next.isEmpty() || (!next.isEmpty() && next == cursor))
        return false;
    QVariantList rows;
    for (const auto &item : root["data"].toArray()) {
        const auto row = item.toObject();
        const auto side = row["side"].toString();
        const auto timestamp = row["timestamp"].toInteger();
        const double size = row["size"].toDouble(-1);
        const double price = row["price"].toDouble(-1);
        const double cash = row["usdc_size"].toDouble(-1);
        if (row["type"].toString() != "TRADE" || (side != "BUY" && side != "SELL")
            || timestamp <= 0 || size <= 0 || price < 0 || price > 1 || cash < 0)
            return false;
        QString title = row["title"].toString();
        if (title.isEmpty()) title = row["slug"].toString();
        if (title.isEmpty()) title = row["condition_id"].toString();
        rows.append(QVariantMap{
            {"time", QDateTime::fromSecsSinceEpoch(timestamp)}, {"side", side},
            {"title", title}, {"outcome", row["outcome"].toString()},
            {"size", size}, {"price", price}, {"amount", cash},
            {"hash", row["transaction_hash"].toString()}, {"wallet", row["proxy_wallet"].toString()}
        });
    }
    // One transaction can settle several distinct fills. Never deduplicate on hash.
    if (cursor.isEmpty()) {
        m_updatedAt = QDateTime::currentDateTime();
        m_rows.swap(rows);
    } else {
        m_rows.append(rows);
    }
    m_cursor = next;
    emit rowsChanged();
    return true;
}

bool TradeHistory::parseFees(const QJsonObject &root)
{
    resetFees();
    if (root["data"].isNull()) return true;
    const auto data = root["data"].toObject();
    if (data["proxy_wallet"].toString().compare(m_address, Qt::CaseInsensitive) != 0)
        return false;
    if (data["all_time_pnl"].isNull() || data["all_time_pnl"].isUndefined()) return true;
    const auto point = data["all_time_pnl"].toObject();
    const auto timestamp = point["timestamp"].toInteger();
    if (timestamp <= 0) return false;
    m_asOf = QDateTime::fromSecsSinceEpoch(timestamp);
    // Data API v2 uses signed cash flows: fees <= 0, fees_paid = refunds - charges.
    // Unknown coverage is null. Do not infer a rate or spread the total across fills.
    m_charged = -point["fees"].toDouble(absent);
    m_refunded = point["fees_refunded"].toDouble(absent);
    m_paid = -point["fees_paid"].toDouble(absent);
    if (m_charged < 0 || m_refunded < 0) return false;
    if (!std::isfinite(m_paid) && std::isfinite(m_charged) && std::isfinite(m_refunded))
        m_paid = m_charged - m_refunded;
    return true;
}
