#include "marketresolver.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUrlQuery>
#include <utility>

namespace {
struct Link {
    QString slug;
    QString selection;
    bool event = true;
};

Link parseLink(QString input)
{
    input = input.trimmed();
    if (!input.contains("://"))
        input.prepend("https://");
    const QUrl url(input, QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
        || !url.userInfo().isEmpty() || url.port() != -1
        || (url.host() != "polymarket.com" && url.host() != "www.polymarket.com"))
        return {};

    auto parts = url.path(QUrl::FullyEncoded).split('/', Qt::SkipEmptyParts);
    static const QRegularExpression locale("^[a-zA-Z]{2}(-[a-zA-Z]{2,4})?$");
    if (locale.match(parts.value(0)).hasMatch())
        parts.removeFirst();

    Link link;
    if (parts.value(0) == "event" && (parts.size() == 2 || parts.size() == 3)) {
        link.slug = parts[1];
        link.selection = parts.value(2);
    } else if (parts.value(0) == "market" && parts.size() == 2) {
        link.slug = parts[1];
        link.event = false;
    } else if (parts.value(0) == "sports" && parts.size() == 3 && parts[2] != "games") {
        link.slug = parts[2];
    } else {
        return {};
    }

    if (link.event && link.selection.isEmpty()) {
        const QUrlQuery query(url);
        for (const auto key : {"marketSlug", "marketId", "market"}) {
            if (query.hasQueryItem(key)) {
                link.selection = query.queryItemValue(key);
                break;
            }
        }
    }
    static const QRegularExpression slug("^[a-zA-Z0-9][a-zA-Z0-9._-]*$");
    if (!slug.match(link.slug).hasMatch()
        || (!link.selection.isEmpty() && !slug.match(link.selection).hasMatch()))
        return {};
    return link;
}

// Gamma returns some arrays as JSON encoded strings. Never convert token IDs
// to numbers or drop a malformed element, which would shift outcome indices.
QStringList strings(const QJsonValue &value)
{
    const auto array = value.isString()
        ? QJsonDocument::fromJson(value.toString().toUtf8()).array()
        : value.toArray();
    QStringList result;
    for (const auto &item : array) {
        const auto text = item.toString().trimmed();
        if (text.isEmpty())
            return {};
        result.append(text);
    }
    return result;
}

bool isClosed(const QJsonObject &obj)
{
    return obj["closed"].toBool() || obj["archived"].toBool() || !obj["active"].toBool(true);
}

} // namespace

MarketInfo MarketResolver::readMarket(const QJsonObject &obj)
{
    if (isClosed(obj) || !obj["enableOrderBook"].toBool(true))
        return {};
    MarketInfo market;
    market.conditionId = obj["conditionId"].toString();
    market.minimum = obj["orderMinSize"].toVariant().toDouble();
    market.slug = obj["slug"].toString();
    market.question = obj["question"].toString();
    if (market.question.isEmpty())
        market.question = obj["groupItemTitle"].toString(market.slug);
    market.outcomes = strings(obj["outcomes"]);
    // Both fields can be present. The protocol version determines the asset.
    const auto version = obj["version"].toString();
    if (!version.isEmpty() && version != "v1" && version != "v2")
        return {};
    market.tokenIds = strings(version == "v2" ? obj["positionIds"] : obj["clobTokenIds"]);
    if (market.tokenIds.size() < 2 || market.tokenIds.size() != market.outcomes.size())
        return {};
    static const QRegularExpression decimalId("^[0-9]{1,78}$");
    for (const auto &id : std::as_const(market.tokenIds)) {
        if (!decimalId.match(id).hasMatch())
            return {};
    }
    const auto tick = obj["orderPriceMinTickSize"].toVariant().toDouble();
    if (tick > 0 && tick < 1)
        market.tickSize = QString::number(tick, 'g', 12);
    return market;
}

MarketResolver::MarketResolver(QObject *parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this))
{
}

MarketResolver::MarketResolver(QNetworkAccessManager &network, QObject *parent)
    : QObject(parent), m_network(&network)
{
}

MarketResolver::~MarketResolver()
{
    cancel();
}

void MarketResolver::cancel()
{
    // abort() may emit finished() synchronously.
    if (auto *reply = std::exchange(m_pending, nullptr))
        reply->abort();
}

void MarketResolver::resolve(const QString &input)
{
    cancel();
    const auto link = parseLink(input);
    if (link.slug.isEmpty()) {
        emit failed(tr("Вставьте ссылку на событие или рынок с polymarket.com."));
        return;
    }
    fetch(link.slug, link.selection, link.event, link.selection.isEmpty());
}

void MarketResolver::fetch(const QString &slug, const QString &selection,
                           bool event, bool allowFallback)
{
    const auto endpoint = event ? "events" : "markets";
    QNetworkRequest request(QUrl(QStringLiteral("https://gamma-api.polymarket.com/%1/slug/%2")
                                     .arg(endpoint, slug)));
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::SameOriginRedirectPolicy);
    request.setTransferTimeout(15000);
    auto *reply = m_pending = m_network->get(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, slug, selection, event, allowFallback] {
        if (m_pending != reply)
            return;
        m_pending = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) {
            // Some shared single-slug links use /event/ for a market slug.
            if (allowFallback)
                fetch(slug, {}, !event, false);
            else
                emit failed(tr("Рынок не найден. Проверьте ссылку."));
            return;
        }
        if (status == 429) {
            emit failed(tr("Polymarket временно ограничил запросы. Повторите позже."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError || status != 200) {
            emit failed(status >= 300
                ? tr("Polymarket не вернул данные рынка (HTTP %1).").arg(status)
                : tr("Не удалось подключиться к Polymarket. Проверьте соединение."));
            return;
        }
        const auto root = QJsonDocument::fromJson(reply->readAll()).object();
        if (root.isEmpty() || (event && !root["markets"].isArray())) {
            emit failed(tr("Polymarket вернул некорректные данные рынка."));
            return;
        }
        if (isClosed(root)) {
            emit failed(tr("Этот рынок закрыт или ещё не активен."));
            return;
        }

        const auto items = event ? root["markets"].toArray() : QJsonArray{root};
        QList<MarketInfo> markets;
        int selected = selection.isEmpty() ? 0 : -1;
        for (const auto &item : items) {
            const auto obj = item.toObject();
            const auto market = readMarket(obj);
            if (market.tokenIds.isEmpty())
                continue;
            if (!selection.isEmpty() && (selection == market.slug
                    || selection == obj["id"].toVariant().toString()
                    || selection == obj["conditionId"].toString()))
                selected = int(markets.size());
            markets.append(market);
        }
        if (selected < 0) {
            emit failed(tr("Выбранный рынок закрыт, недоступен или отсутствует в событии."));
            return;
        }
        if (markets.isEmpty()) {
            emit failed(tr("По этой ссылке нет активных рынков с доступным стаканом."));
            return;
        }
        QString title = root["title"].toString();
        if (title.isEmpty())
            title = markets[selected].question;
        emit resolved(title, markets, selected);
    });
}
