#pragma once

#include "marketresolver.h"
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantList>

// One paginated sweep. Keep only the current page and the ten best markets,
// apart from small identity sets for pagination and duplicate detection.
class SpreadScanner final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double maxSpreadPercent READ maxSpreadPercent NOTIFY filtersChanged)
    Q_PROPERTY(int minTrades READ minTrades NOTIFY filtersChanged)
    Q_PROPERTY(int windowMinutes READ windowMinutes CONSTANT)
    Q_PROPERTY(QDateTime scanStartedAt READ scanStartedAt NOTIFY progressChanged)
    Q_PROPERTY(bool countingTrades READ countingTrades NOTIFY progressChanged)
    Q_PROPERTY(int fills READ fills NOTIFY progressChanged)
    Q_PROPERTY(int skippedTrades READ skippedTrades NOTIFY progressChanged)
    Q_PROPERTY(bool tradeFeedFailed READ tradeFeedFailed NOTIFY progressChanged)
    Q_PROPERTY(bool running READ running NOTIFY progressChanged)
    Q_PROPERTY(int discovered READ discovered NOTIFY progressChanged)
    Q_PROPERTY(int scanned READ scanned NOTIFY progressChanged)
    Q_PROPERTY(int eligible READ eligible NOTIFY progressChanged)
    Q_PROPERTY(int skipped READ skipped NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY progressChanged)
    Q_PROPERTY(QDateTime updatedAt READ updatedAt NOTIFY progressChanged)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
public:
    explicit SpreadScanner(QObject *parent = nullptr);
    explicit SpreadScanner(QNetworkAccessManager &network, QObject *parent = nullptr);
    ~SpreadScanner() override;

    double maxSpreadPercent() const { return m_maxSpreadBps / 100.; }
    int minTrades() const { return m_minTrades; }
    int windowMinutes() const { return 20; }
    QDateTime scanStartedAt() const { return m_startedAt; }
    bool countingTrades() const { return m_running && m_countingTrades; }
    int fills() const { return m_fills; }
    int skippedTrades() const { return m_skippedTrades; }
    bool tradeFeedFailed() const { return m_tradeFeedFailed; }
    bool running() const { return m_running; }
    int discovered() const { return m_discovered; }
    int scanned() const { return m_scanned; }
    int eligible() const { return m_eligible; }
    int skipped() const { return m_skipped; }
    QString error() const { return m_error; }
    QDateTime updatedAt() const { return m_updatedAt; }
    QVariantList rows() const { return m_rows; }

    Q_INVOKABLE void start();
    Q_INVOKABLE bool startWithFilters(double maxSpreadPercent, int minTrades);
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool copyLink(const QString &url) const;
    Q_INVOKABLE bool copyLinks() const;

signals:
    void filtersChanged();
    void progressChanged();
    void rowsChanged();

private:
    struct Market {
        MarketInfo info;
        QString link;
    };
    void cancel();
    void finish(const QString &error = {});
    void failFeed(const QString &error);
    void request();
    void readTrades(const QJsonObject &page);
    void nextConditions();
    void readPage(const QJsonObject &page);
    void readBooks(const QJsonArray &books);
    void nextPage();
    void updateRows(const QVariantList &rows);

    QNetworkAccessManager *m_network;
    QNetworkReply *m_pending = nullptr;
    QTimer m_timer;
    bool m_running = false;
    int m_maxSpreadBps = 3000;
    int m_minTrades = 5;
    bool m_countingTrades = false;
    bool m_tradeFeedFailed = false;
    int m_skippedTrades = 0;
    int m_fills = 0;
    QDateTime m_startedAt;
    QHash<QString, int> m_activity;
    QStringList m_candidates, m_conditions;
    int m_discovered = 0, m_scanned = 0, m_eligible = 0, m_skipped = 0;
    int m_retries = 0, m_batchEnd = 0;
    int m_groupLimit = 0, m_rejected = 0;
    QString m_cursor, m_error;
    QSet<QString> m_cursors, m_seen;
    QList<Market> m_batch;
    QVariantList m_rows;
    QDateTime m_updatedAt;
};
