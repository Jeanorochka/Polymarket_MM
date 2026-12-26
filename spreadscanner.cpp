#include "spreadscanner.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int batchLimit = 200;
constexpr int pageInterval = 110;
constexpr int maxRetries = 2;
constexpr int conditionBatch = 50;
constexpr int maxSpreadBps = 100000000;
constexpr int maxTradeCount = 1000000;

qint64 tradeTime(const QJsonValue &value)
{
    const auto raw = value.isString() ? value.toString().toLongLong() : value.toInteger();
    if (raw >= 1000000000000LL && raw < 10000000000000LL) return raw / 1000;
    return raw >= 1000000000 && raw < 10000000000LL ? raw : 0;
}

QString tradeCondition(const QJsonObject &row)
{
    static const QRegularExpression pattern("^0x[0-9a-f]{64}$");
    const auto id = row["condition_id"].toString(row["conditionId"].toString()).trimmed().toLower();
    return pattern.match(id).hasMatch() ? id : QString{};
}

QString marketLink(const QJsonObject &obj, const QString &slug)
{
    static const QRegularExpression valid("^[A-Za-z0-9][A-Za-z0-9._-]{0,1023}$");
    if (!valid.match(slug).hasMatch()) return {};
    for (const auto &event : obj["events"].toArray()) {
        const auto parent = event.toObject()["slug"].toString();
        if (valid.match(parent).hasMatch())
            return "https://polymarket.com/event/" + parent + "/" + slug;
    }
    return "https://polymarket.com/market/" + slug;
}

struct Top {
    int price = 0; // Millionths of a dollar. Compare differences as integers.
    double size = 0;
};

Top top(const QJsonArray &levels, bool buy)
{
    Top best;
    for (const auto &entry : levels) {
        const auto level = entry.toObject();
        const auto p = level["price"].toVariant().toDouble();
        const auto size = level["size"].toVariant().toDouble();
        if (!(p > 0 && p < 1 && size > 0 && std::isfinite(size))) continue;
        const int price = qRound(p * 1000000);
        if (!price || price >= 1000000) continue;
        if (!best.price || (buy ? price > best.price : price < best.price))
            best = {price, size};
        else if (price == best.price)
            best.size += size;
    }
    return best;
}

bool better(const QVariant &a, const QVariant &b)
{
    const auto left = a.toMap(), right = b.toMap();
    const auto spread = left.value("spreadPercent").toDouble();
    const auto other = right.value("spreadPercent").toDouble();
    if (spread != other) return spread > other;
    auto depth = [](const QVariantMap &row) {
        return std::min(row.value("bidSize").toDouble(), row.value("askSize").toDouble());
    };
    if (depth(left) != depth(right)) return depth(left) > depth(right);
    return left.value("link").toString() < right.value("link").toString();
}
} // namespace

SpreadScanner::SpreadScanner(QObject *parent)
    : SpreadScanner(*new QNetworkAccessManager, parent)
{
    m_network->setParent(this);
    // Keep scanners created with an injected network independent of user settings.
    QSettings settings;
    const int cap = settings.value("scanner/maxSpreadBps", m_maxSpreadBps).toInt();
    bool ok = false;
    const int minimum = settings.value("scanner/minTrades", m_minTrades).toInt(&ok);
    if (cap > 0 && cap <= maxSpreadBps) m_maxSpreadBps = cap;
    if (ok && minimum >= 0 && minimum <= maxTradeCount) m_minTrades = minimum;
    connect(this, &SpreadScanner::filtersChanged, this, [this] {
        QSettings prefs;
        prefs.setValue("scanner/maxSpreadBps", m_maxSpreadBps);
        prefs.setValue("scanner/minTrades", m_minTrades);
    });
}

SpreadScanner::SpreadScanner(QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), m_network(&network)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SpreadScanner::request);
}

SpreadScanner::~SpreadScanner() { cancel(); }

bool SpreadScanner::copyLink(const QString &url) const
{
    for (const auto &item : m_rows) {
        if (item.toMap().value("link").toString() == url) {
            if (auto *clipboard = QGuiApplication::clipboard()) {
                clipboard->setText(url);
                return true;
            }
        }
    }
    return false;
}

bool SpreadScanner::copyLinks() const
{
    if (m_rows.isEmpty()) return false;
    auto *clipboard = QGuiApplication::clipboard();
    if (!clipboard) return false;
    QStringList links;
    for (const auto &item : m_rows)
        links.append(item.toMap().value("link").toString());
    clipboard->setText(links.join('\n'));
    return true;
}

bool SpreadScanner::startWithFilters(double percent, int minimum)
{
    if (!std::isfinite(percent) || percent < 0.01 || percent > maxSpreadBps / 100.
        || minimum < 0 || minimum > maxTradeCount)
        return false;
    const int cap = qRound(percent * 100);
    if (std::abs(percent * 100 - cap) > 1e-7) return false;
    if (m_running) cancel();
    if (m_maxSpreadBps != cap || m_minTrades != minimum) {
        m_maxSpreadBps = cap;
        m_minTrades = minimum;
        emit filtersChanged();
    }
    start();
    return true;
}

void SpreadScanner::start()
{
    if (m_running) return;
    m_discovered = m_scanned = m_eligible = m_skipped = m_retries = 0;
    m_groupLimit = m_rejected = 0;
    m_startedAt = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
    m_fills = m_skippedTrades = 0;
    m_tradeFeedFailed = false;
    m_countingTrades = minTrades() > 0;
    m_cursor.clear();
    m_error.clear();
    m_updatedAt = {};
    m_running = true;
    updateRows({});
    emit progressChanged();
    request();
}

void SpreadScanner::cancel()
{
    m_running = false;
    m_timer.stop();
    if (auto *reply = std::exchange(m_pending, nullptr)) reply->abort();
    m_batch.clear();
    m_activity.clear();
    m_candidates.clear();
    m_conditions.clear();
    m_seen.clear();
    m_cursors.clear();
}

void SpreadScanner::stop()
{
    if (m_running) finish(QStringLiteral("Сканирование остановлено. Показаны проверенные рынки."));
}

void SpreadScanner::finish(const QString &error)
{
    cancel();
    m_error = error;
    m_updatedAt = QDateTime::currentDateTime();
    emit progressChanged();
}

void SpreadScanner::failFeed(const QString &error)
{
    m_tradeFeedFailed = true;
    finish(error);
}

void SpreadScanner::updateRows(const QVariantList &rows)
{
    if (m_rows == rows) return;
    m_rows = rows;
    emit rowsChanged();
}

void SpreadScanner::request()
{
    if (!m_running || m_pending) return;
    QNetworkRequest req;
    req.setTransferTimeout(15000);
    req.setRawHeader("Accept", "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    const bool books = !m_batch.isEmpty();
    if (m_countingTrades) {
        QUrl url("https://data-api.polymarket.com/v2/trades");
        QUrlQuery query;
        // The global feed ignores start/end. Walk newest-first with the
        // same filters on every page, counting only the taker side of fills.
        query.addQueryItem("taker_only", "true");
        query.addQueryItem("filter_type", "TOKENS");
        query.addQueryItem("filter_amount", "0.000001");
        if (m_cursor.isEmpty()) query.addQueryItem("limit", "1000");
        else query.addQueryItem("cursor", QUrl::toPercentEncoding(m_cursor));
        url.setQuery(query);
        req.setUrl(url);
        m_pending = m_network->get(req);
    } else if (!books) {
        QUrl url("https://gamma-api.polymarket.com/markets/keyset");
        QUrlQuery query;
        query.addQueryItem("closed", "false");
        query.addQueryItem("limit", "100");
        for (const auto &condition : std::as_const(m_conditions))
            query.addQueryItem("condition_ids", condition);
        if (!m_cursor.isEmpty())
            query.addQueryItem("after_cursor", QString::fromLatin1(QUrl::toPercentEncoding(m_cursor)));
        url.setQuery(query);
        req.setUrl(url);
        m_pending = m_network->get(req);
    } else {
        req.setUrl(QUrl("https://clob.polymarket.com/books"));
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QJsonArray payload;
        m_batchEnd = 0;
        for (const auto &market : std::as_const(m_batch)) {
            if (m_groupLimit && m_batchEnd >= m_groupLimit) break;
            if (payload.size() + market.info.tokenIds.size() > batchLimit) break;
            for (const auto &token : market.info.tokenIds)
                payload.append(QJsonObject{{"token_id", token}});
            ++m_batchEnd;
        }
        m_pending = m_network->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    }

    auto *reply = m_pending;
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, books] {
        if (reply != m_pending) return;
        m_pending = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 || reply->error() != QNetworkReply::NoError) {
            const bool limited = status == 429;
            if ((limited || status >= 500 || !status || status == 408) && m_retries < maxRetries) {
                int delay = (limited ? 2000 : 650) << m_retries++;
                const int retry = qBound(0, reply->rawHeader("Retry-After").toInt(), 120);
                m_timer.start(qMax(delay, 1000 * retry));
                return;
            }
            if (m_countingTrades) {
                if (limited) failFeed(QStringLiteral("Polymarket временно ограничил запросы. Повторите позже."));
                else if (status) failFeed(QStringLiteral("Лента сделок недоступна (HTTP %1).").arg(status));
                else failFeed(QStringLiteral("Нет соединения с лентой сделок Polymarket."));
            } else if (limited) {
                finish(QStringLiteral("Polymarket временно ограничил запросы. Повторите позже."));
            } else if (books && (status == 400 || status == 404 || status == 413)) {
                // Isolate expired markets instead of dropping a whole page.
                // Do not turn a persistent endpoint error into thousands of calls.
                m_retries = 0;
                if (m_batchEnd > 1) {
                    m_groupLimit = m_batchEnd / 2;
                    m_timer.start(pageInterval);
                } else if (++m_rejected >= 3) {
                    finish(QStringLiteral("Не удалось загрузить стаканы. Повторите сканирование."));
                } else {
                    readBooks({});
                }
            } else {
                finish(books ? QStringLiteral("Не удалось загрузить стаканы. Повторите сканирование.")
                             : QStringLiteral("Не удалось загрузить список рынков. Проверьте соединение."));
            }
            return;
        }
        m_retries = 0;
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        if (m_countingTrades) {
            if (doc.isObject()) readTrades(doc.object());
            else failFeed(QStringLiteral("Вместо ленты сделок получен ответ неизвестного формата."));
        } else if (books && doc.isArray()) {
            m_rejected = 0;
            readBooks(doc.array());
        } else if (!books && doc.isObject() && doc.object()["markets"].isArray())
            readPage(doc.object());
        else
            finish(QStringLiteral("Polymarket вернул некорректные данные. Сканирование прервано."));
    });
}

void SpreadScanner::readTrades(const QJsonObject &page)
{
    if (!page["data"].isArray()) {
        failFeed(QStringLiteral("В ответе Polymarket нет списка сделок."));
        return;
    }
    const auto trades = page["data"].toArray();
    const auto pagination = page["pagination"].toObject();
    const auto cursor = pagination.contains("next_cursor") ? pagination["next_cursor"] : pagination["nextCursor"];
    const auto next = cursor.toString();
    const auto more = pagination.contains("has_more") ? pagination["has_more"] : pagination["hasMore"];
    if ((!more.isBool() && cursor.isUndefined())
        || (!cursor.isString() && !cursor.isNull() && !cursor.isUndefined())
        || (more.isBool() && more.toBool() != !next.isEmpty()) || (!next.isEmpty() && trades.isEmpty())) {
        failFeed(QStringLiteral("Не удалось определить следующую страницу ленты сделок."));
        return;
    }
    if (m_cursors.contains(next)) {
        failFeed(QStringLiteral("Polymarket повторил страницу сделок. Проверьте ленту позже."));
        return;
    }
    const auto end = m_startedAt.toSecsSinceEpoch();
    const auto start = end - windowMinutes() * 60;
    bool reachedStart = false;
    int invalid = 0;
    for (const auto &item : trades) {
        const auto row = item.toObject();
        const auto time = tradeTime(row["timestamp"]);
        if (time <= 0) {
            ++invalid;
            continue;
        }
        if (time < start) {
            reachedStart = true;
            continue;
        }
        if (time > end) continue;
        const auto condition = tradeCondition(row);
        if (condition.isEmpty()) {
            ++invalid;
            continue;
        }
        // One transaction can contain multiple different executions.
        // Taker-only keyset rows count once across both outcomes.
        ++m_fills;
        if (++m_activity[condition] == minTrades()) m_candidates.append(condition);
    }
    m_skippedTrades += invalid;
    if (invalid && invalid == trades.size()) {
        failFeed(QStringLiteral("Не удалось прочитать время или рынок ни у одной сделки на странице."));
        return;
    }
    if (!reachedStart && !next.isEmpty()) {
        m_cursor = next;
        m_cursors.insert(next);
        m_timer.start(pageInterval);
        emit progressChanged();
        return;
    }
    m_countingTrades = false;
    nextConditions();
}

void SpreadScanner::nextConditions()
{
    if (m_candidates.isEmpty()) {
        finish(m_skipped ? QStringLiteral("Часть стаканов недоступна. Рейтинг неполный.") : QString{});
        return;
    }
    m_conditions = m_candidates.mid(0, conditionBatch);
    m_candidates.remove(0, m_conditions.size());
    m_cursors.clear();
    m_cursor.clear();
    emit progressChanged();
    request();
}

void SpreadScanner::readPage(const QJsonObject &page)
{
    const auto cursor = page["next_cursor"];
    m_cursor = cursor.toString();
    if ((!cursor.isString() && !cursor.isNull() && !cursor.isUndefined())
            || (!m_cursor.isEmpty() && m_cursors.contains(m_cursor))) {
        finish(QStringLiteral("Не удалось получить следующую страницу рынков."));
        return;
    }
    if (!m_cursor.isEmpty()) m_cursors.insert(m_cursor);
    for (const auto &value : page["markets"].toArray()) {
        const auto obj = value.toObject();
        if (obj["closed"].toBool() || obj["archived"].toBool() || !obj["active"].toBool(true)
            || !obj["enableOrderBook"].toBool(true) || !obj["acceptingOrders"].toBool(true))
            continue;
        auto info = MarketResolver::readMarket(obj);
        info.conditionId = info.conditionId.toLower();
        if (info.conditionId.isEmpty() || (minTrades() > 0 && !m_conditions.contains(info.conditionId))) {
            ++m_skipped;
            continue;
        }
        const auto link = marketLink(obj, info.slug);
        if (info.tokenIds.isEmpty() || info.tokenIds.size() > batchLimit || link.isEmpty()) {
            ++m_skipped;
            continue;
        }
        if (m_seen.contains(info.conditionId)) continue;
        m_seen.insert(info.conditionId);
        ++m_discovered;
        m_batch.append({std::move(info), link});
    }
    if (m_batch.isEmpty()) {
        nextPage();
    } else {
        emit progressChanged();
        request();
    }
}

void SpreadScanner::readBooks(const QJsonArray &books)
{
    QHash<QString, QJsonObject> byToken;
    for (const auto &v : books) {
        const auto item = v.toObject();
        if (item["bids"].isArray() && item["asks"].isArray())
            byToken.insert(item["asset_id"].toString(), item);
    }
    QVariantList results = m_rows;
    for (int i = 0; i < m_batchEnd; ++i) {
        const auto &market = m_batch.at(i);
        const auto &info = market.info;
        bool incomplete = false, answered = false;
        double widestPercent = 0;
        QVariantMap pick;
        for (qsizetype j = 0; j < info.tokenIds.size(); ++j) {
            const auto &asset = info.tokenIds.at(j);
            const auto orderBook = byToken.value(asset);
            if (orderBook.isEmpty()) {
                incomplete = true;
                continue;
            }
            answered = true;
            const auto bid = top(orderBook["bids"].toArray(), true);
            const auto ask = top(orderBook["asks"].toArray(), false);
            const int spread = ask.price - bid.price;
            // Same denominator as the book. Apply the cap in integer units
            // before rounding or picking an outcome for this market.
            if (!bid.price || spread <= 0 || 10000LL * spread > qint64(m_maxSpreadBps) * bid.price)
                continue;
            const double percent = 100.0 * spread / bid.price;
            if (percent <= widestPercent) continue;
            widestPercent = percent;
            pick = {{"question", info.question}, {"outcome", info.outcomes.at(j)},
                    {"tradeCount", minTrades() ? m_activity.value(info.conditionId) : -1},
                    {"link", market.link}, {"asset", asset},
                    {"bid", bid.price / 10000.}, {"ask", ask.price / 10000.},
                    {"spread", spread / 10000.}, {"spreadPercent", percent},
                    {"bidSize", bid.size}, {"askSize", ask.size}};
        }
        if (incomplete) ++m_skipped;
        if (answered) ++m_scanned;
        if (!pick.isEmpty()) {
            ++m_eligible;
            results.append(pick);
        }
    }
    std::sort(results.begin(), results.end(), better);
    if (results.size() > 10) results.resize(10);
    m_batch.remove(0, m_batchEnd);
    if (m_groupLimit && !m_rejected) m_groupLimit = qMin(batchLimit, m_groupLimit * 2);
    updateRows(results);
    if (!m_running) return;
    nextPage();
}

void SpreadScanner::nextPage()
{
    if (m_cursor.isEmpty() && m_batch.isEmpty()) {
        nextConditions();
        return;
    }
    m_timer.start(pageInterval);
    emit progressChanged();
}
