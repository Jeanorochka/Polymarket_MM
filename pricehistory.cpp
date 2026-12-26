#include "pricehistory.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUrlQuery>
#include <utility>

PriceHistory::PriceHistory(QObject *parent, QNetworkAccessManager *network)
    : QObject(parent), m_network(network ? network : new QNetworkAccessManager(this))
{
}

PriceHistory::~PriceHistory()
{
    reset();
}

void PriceHistory::reset()
{
    // Drop all reply identities first: abort() can emit finished() immediately.
    const auto pending = std::exchange(m_pending, {});
    for (auto *reply : pending)
        reply->abort();
    m_prices = {};
    m_staging = {};
    m_error.clear();
}

void PriceHistory::clear()
{
    reset();
    emit changed();
}

void PriceHistory::fail(const QString &message)
{
    reset();
    m_error = message;
    emit changed();
}

void PriceHistory::load(const QString &tokenA, const QString &tokenB, int days, int fidelityMinutes)
{
    reset();
    if (tokenA.isEmpty() || tokenB.isEmpty()) {
        emit changed();
        return;
    }
    if (days < 1 || days > 30 || fidelityMinutes < 1 || fidelityMinutes > 1440)
        return fail(tr("Некорректный период истории."));

    // Data API v2 accepts at most 15 days per explicit [start, end) request.
    // Fix both legs to the same completed time window, even across a clock tick.
    constexpr int day = 86400;
    const int step = fidelityMinutes * 60;
    const qint64 end = QDateTime::currentSecsSinceEpoch() / step * step;
    m_sameToken = tokenA == tokenB;
    for (qint64 start = end - days * day; start < end; start += 15 * day) {
        const qint64 until = qMin(start + 15 * day, end);
        fetch({0, tokenA, start, until, step});
        if (!m_sameToken)
            fetch({1, tokenB, start, until, step});
    }
    emit changed();
}

void PriceHistory::fetch(const Range &range, const QString &cursor, int page)
{
    QUrl url("https://data-api.polymarket.com/v2/prices-history");
    QUrlQuery query;
    query.addQueryItem("token_id", range.token);
    query.addQueryItem("start", QString::number(range.start));
    query.addQueryItem("end", QString::number(range.end));
    query.addQueryItem("bucket_seconds", QString::number(range.step));
    if (!cursor.isEmpty())
        query.addQueryItem("cursor", QUrl::toPercentEncoding(cursor));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setTransferTimeout(15000);
    auto *reply = m_network->get(request);
    m_pending.insert(reply);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, range, page, cursor] {
        if (!m_pending.remove(reply))
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429)
            return fail(tr("Polymarket временно ограничил запросы. Повторите позже."));
        if (status != 200 || reply->error() != QNetworkReply::NoError)
            return fail(status >= 300
                ? tr("Не удалось загрузить историю (HTTP %1).").arg(status)
                : tr("Не удалось подключиться к Polymarket. Проверьте соединение."));

        const auto root = QJsonDocument::fromJson(reply->readAll()).object();
        const auto pagination = root["pagination"].toObject();
        const auto next = pagination["next_cursor"].toString();
        const auto invalid = tr("Polymarket вернул некорректную историю цен.");
        if (!root["data"].isArray() || !pagination["has_more"].isBool()
            || pagination["has_more"].toBool() != !next.isEmpty())
            return fail(invalid);
        const auto points = root["data"].toArray();
        for (const auto &item : points) {
            const auto point = item.toObject();
            const auto time = point["timestamp"].toInteger(-1);
            const auto price = point["price"].toDouble(-1);
            const auto width = point["resolution_seconds"].toInteger(-1);
            // The final point can be an exact tick inside a grid interval.
            if (time < 0 || price < 0 || price > 1 || (width != 0 && width != range.step))
                return fail(invalid);
            if (time >= range.start && time < range.end && price > 0)
                m_staging[range.side].insert(time, price);
        }
        if (!next.isEmpty()) {
            // The default page holds 10,000 points. Even 15 days of minutes fit in three.
            if (page >= 3 || next == cursor)
                return fail(invalid);
            fetch(range, next, page + 1);
        }
        if (!loading()) {
            m_prices.swap(m_staging);
            if (m_sameToken)
                m_prices[1] = m_prices[0];
            emit changed();
        }
    });
}
