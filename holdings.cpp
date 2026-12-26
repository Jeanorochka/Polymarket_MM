#include "holdings.h"
#include "session.h"
#include "trading.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUrlQuery>
#include <cmath>
#include <utility>

Holdings::Holdings(Session &first, Session &second, Trading &trading,
                   QNetworkAccessManager *network, QObject *parent)
    : QObject(parent), m_first(first), m_second(second), m_trading(trading),
      m_network(network ? network : new QNetworkAccessManager(this))
{
    m_poll.setSingleShot(true);
    m_timeout.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &Holdings::refresh);
    connect(&m_timeout, &QTimer::timeout, this, [this] { finish(false); });
    connect(&first, &Session::selectionChanged, this, &Holdings::sync);
    connect(&second, &Session::selectionChanged, this, &Holdings::sync);
    connect(&trading, &Trading::changed, this, &Holdings::sync);
    connect(&trading, &Trading::finished, this, [this](const QString &op, bool ok) {
        if (ok && (op == "place" || op == "replace" || op == "cancel")) refresh();
    });
    sync();
}

Holdings::~Holdings() { cancel(); }

void Holdings::addWindow(Session &session)
{
    if (&session == &m_first || &session == &m_second || m_windows.contains(&session)) return;
    m_windows.append(&session);
    connect(&session, &Session::selectionChanged, this, &Holdings::sync);
    connect(&session, &QObject::destroyed, this, [this] {
        m_windows.removeAll(nullptr);
        sync();
    });
    sync();
}

void Holdings::removeWindow(Session &session)
{
    if (!m_windows.removeOne(&session)) return;
    disconnect(&session, nullptr, this, nullptr);
    sync();
}

void Holdings::cancel()
{
    m_poll.stop();
    m_timeout.stop();
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_pending.clear();
    m_cursors.clear();
}

void Holdings::sync()
{
    static const QRegularExpression address("^0x[0-9a-f]{40}$");
    static const QRegularExpression condition("^0x[0-9a-f]{64}$");
    auto wallet = m_trading.wallet().toLower();
    if (!address.match(wallet).hasMatch() || wallet == "0x" + QString(40, '0')) wallet.clear();
    QMap<QString, QString> selected;
    if (!wallet.isEmpty()) {
        const auto collect = [&selected](const Session &session) {
            const auto token = session.asset();
            if (token.isEmpty() || !selected.value(token).isEmpty()) return;
            const auto id = session.condition().toLower();
            selected.insert(token, condition.match(id).hasMatch() ? id : QString{});
        };
        collect(m_first);
        collect(m_second);
        for (const auto &window : std::as_const(m_windows))
            if (window) collect(*window);
    }
    if (m_wallet == wallet && m_selected == selected) return;
    cancel();
    m_wallet = wallet;
    m_selected = selected;
    m_positions.clear();
    m_updatedAt = {};
    m_failed = false;
    emit changed();
    refresh();
}

void Holdings::refresh()
{
    if (m_reply || m_selected.isEmpty()) return;
    if (!m_retryAfter.hasExpired()) {
        m_poll.start(int(m_retryAfter.remainingTime()));
        return;
    }
    m_poll.stop();
    // Bound the entire read, including pagination, so old holdings expire.
    m_timeout.start(10000);
    request({});
}

void Holdings::request(const QString &cursor)
{
    QUrl url("https://data-api.polymarket.com/v2/positions");
    QUrlQuery query;
    query.addQueryItem("user", m_wallet);
    query.addQueryItem("status", "OPEN");
    query.addQueryItem("filter_type", "TOKENS");
    query.addQueryItem("filter_amount", "0"); // Include holdings below the default 0.1 shares.
    QStringList conditions = m_selected.values();
    conditions.removeDuplicates();
    // Data API accepts up to 20 distinct conditions. Above that limit, or
    // for a missing ID, page the wallet once and filter by token locally.
    if (conditions.size() <= 20 && !conditions.contains(QString{}))
        query.addQueryItem("condition", conditions.join(','));
    if (cursor.isEmpty()) query.addQueryItem("limit", "500");
    else query.addQueryItem("cursor", QUrl::toPercentEncoding(cursor));
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    req.setRawHeader("Accept", "application/json");
    auto *reply = m_reply = m_network->get(req);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (reply != m_reply) return;
        m_reply = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429) {
            const int delay = reply->rawHeader("Retry-After").toInt();
            m_retryAfter.setRemainingTime(1000 * (delay > 0 ? qMin(delay, 3600) : 30));
        }
        QString next;
        if (status != 200 || reply->error() != QNetworkReply::NoError
            || !parse(QJsonDocument::fromJson(reply->readAll()).object(), next)) {
            finish(false);
        } else if (!next.isEmpty()) {
            request(next);
        } else {
            finish(true);
        }
    });
}

bool Holdings::parse(const QJsonObject &root, QString &next)
{
    static const QRegularExpression token("^[0-9]{1,78}$");
    const auto page = root["pagination"].toObject();
    const auto cursor = page["next_cursor"];
    next = cursor.toString();
    if (!root["data"].isArray() || !page["has_more"].isBool()
        || page["has_more"].toBool() != !next.isEmpty()
        || (next.isEmpty() && !cursor.isUndefined() && !cursor.isNull())
        || m_cursors.contains(next) || m_cursors.size() >= 64)
        return false;
    if (!next.isEmpty()) m_cursors.insert(next);
    for (const auto &item : root["data"].toArray()) {
        const auto row = item.toObject();
        const auto id = row["token_id"].toString();
        if (row["proxy_wallet"].toString().toLower() != m_wallet || !token.match(id).hasMatch())
            return false;
        if (!m_selected.contains(id)) continue;
        const auto condition = m_selected.value(id);
        if (!condition.isEmpty() && row["condition_id"].toString().toLower() != condition) return false;
        const double size = row["current_size"].toDouble(-1);
        if (!std::isfinite(size) || size < 0 || m_pending.contains(id)) return false;
        m_pending.insert(id, size);
    }
    return true;
}

void Holdings::finish(bool success)
{
    m_positions.clear();
    if (success) {
        // Only a complete, validated snapshot can establish a zero balance.
        for (auto it = m_selected.cbegin(); it != m_selected.cend(); ++it)
            m_positions.insert(it.key(), m_pending.value(it.key(), 0.0));
    }
    cancel();
    m_updatedAt = success ? QDateTime::currentDateTime() : QDateTime{};
    m_failed = !success;
    m_poll.start(qMax(5000, int(m_retryAfter.remainingTime())));
    emit changed();
}
