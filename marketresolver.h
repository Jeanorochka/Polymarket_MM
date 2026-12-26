#pragma once

#include <QObject>
#include <QStringList>

class QNetworkAccessManager;
class QNetworkReply;
class QJsonObject;

struct MarketInfo {
    QString question;
    QString slug;
    QStringList outcomes;
    QStringList tokenIds; // Tradable asset IDs, indexed exactly like outcomes.
    QString tickSize;
    QString conditionId;
    double minimum = 0;
};
Q_DECLARE_METATYPE(MarketInfo)

class MarketResolver : public QObject
{
    Q_OBJECT

public:
    explicit MarketResolver(QObject *parent = nullptr);
    // The injected manager must outlive the resolver.
    explicit MarketResolver(QNetworkAccessManager &network, QObject *parent = nullptr);
    ~MarketResolver() override;

    void resolve(const QString &link);
    void cancel();
    static MarketInfo readMarket(const QJsonObject &obj);

signals:
    void resolved(const QString &title, const QList<MarketInfo> &markets, int selectedIndex);
    void failed(const QString &message);

private:
    void fetch(const QString &slug, const QString &selection, bool event, bool allowFallback);

    QNetworkAccessManager *const m_network;
    QNetworkReply *m_pending = nullptr;
};
