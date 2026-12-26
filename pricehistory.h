#pragma once

#include <QMap>
#include <QObject>
#include <QSet>
#include <array>

class QNetworkAccessManager;
class QNetworkReply;

class PriceHistory final : public QObject
{
    Q_OBJECT

public:
    // An injected manager must outlive the history loader.
    explicit PriceHistory(QObject *parent = nullptr, QNetworkAccessManager *network = nullptr);
    ~PriceHistory() override;

    void load(const QString &tokenA, const QString &tokenB, int days, int fidelityMinutes);
    void clear();
    bool loading() const { return !m_pending.isEmpty(); }
    QString error() const { return m_error; }
    // Both series are published at once. Keys are Unix seconds, values are dollars.
    const QMap<qint64, double> &pricesA() const { return m_prices[0]; }
    const QMap<qint64, double> &pricesB() const { return m_prices[1]; }

signals:
    void changed();

private:
    struct Range {
        int side;
        QString token;
        qint64 start, end;
        int step;
    };
    void reset();
    void fail(const QString &message);
    void fetch(const Range &range, const QString &cursor = {}, int page = 1);

    QNetworkAccessManager *const m_network;
    QSet<QNetworkReply *> m_pending;
    std::array<QMap<qint64, double>, 2> m_prices, m_staging;
    QString m_error;
    bool m_sameToken = false;
};
