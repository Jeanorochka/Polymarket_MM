#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <map>

class QJsonObject;
class QWebSocket;

class OrderBook : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString tokenId READ tokenId NOTIFY tokenIdChanged)
    Q_PROPERTY(QString state READ state NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged)
    Q_PROPERTY(bool stale READ stale NOTIFY statusChanged)
    Q_PROPERTY(bool hasSnapshot READ hasSnapshot NOTIFY bookChanged)
    Q_PROPERTY(QVariantList bids READ bids NOTIFY bookChanged)
    Q_PROPERTY(QVariantList asks READ asks NOTIFY bookChanged)
    Q_PROPERTY(QVariantList tape READ tape NOTIFY tapeChanged)
    Q_PROPERTY(bool tapeLoading READ tapeLoading NOTIFY tapeChanged)
    Q_PROPERTY(bool tapeHistoryFailed READ tapeHistoryFailed NOTIFY tapeChanged)
    Q_PROPERTY(double bestBid READ bestBid NOTIFY bookChanged)
    Q_PROPERTY(double bestAsk READ bestAsk NOTIFY bookChanged)
    Q_PROPERTY(double tickCents READ tickCents NOTIFY bookChanged)
    Q_PROPERTY(double minimum READ minimum NOTIFY bookChanged)
    Q_PROPERTY(double spread READ spread NOTIFY bookChanged)
    Q_PROPERTY(double lastPrice READ lastPrice NOTIFY bookChanged)
    Q_PROPERTY(int priceDecimals READ priceDecimals NOTIFY bookChanged)
    Q_PROPERTY(QDateTime updatedAt READ updatedAt NOTIFY bookChanged)

public:
    // An optional injected transport must outlive the book.
    explicit OrderBook(QObject *parent = nullptr, QNetworkAccessManager *network = nullptr);
    ~OrderBook() override;

    Q_INVOKABLE void subscribe(const QString &tokenId, const QString &tickSize = QString());
    Q_INVOKABLE void clear();
    Q_INVOKABLE double suggestedCents(bool buy) const;

    QString tokenId() const { return m_tokenId; }
    QString state() const { return m_state; }
    QString message() const { return m_message; }
    bool stale() const { return hasSnapshot() && m_state != "live" && m_state != "polling"; }
    bool hasSnapshot() const { return m_updatedAt.isValid(); }
    const QVariantList &bids() const { return m_bids; }
    const QVariantList &asks() const { return m_asks; }
    const QVariantList &tape() const { return m_tape; }
    bool tapeLoading() const { return m_tapeReply != nullptr; }
    bool tapeHistoryFailed() const { return m_tapeHistoryFailed; }
    double bestBid() const { return m_bestBid; }
    double bestAsk() const { return m_bestAsk; }
    double tickCents() const { return qMax(0, m_tick) / 100.; }
    double minimum() const { return m_minimum; }
    double spread() const;
    double lastPrice() const { return m_lastPrice; }
    int priceDecimals() const { return m_priceDecimals; } // Decimal places in cents.
    QDateTime updatedAt() const { return m_updatedAt; }

signals:
    void tokenIdChanged();
    void statusChanged();
    void bookChanged();
    void tapeChanged();

private:
    friend class OrderBookTest;
    friend class TapeTest;
    void setStatus(const QString &state, const QString &message);
    void openStream();
    void closeStream();
    void reconnect();
    void requestSnapshot();
    void cancelRequest();
    void handleMessage(const QString &text);
    bool handleEvent(const QJsonObject &event);
    bool applySnapshot(const QJsonObject &book, bool stream);
    bool applyChanges(const QJsonArray &changes);
    void publish();

    struct Print {
        qint64 time;
        double price, size;
        QString side, hash;
        bool live;
        bool matches(const Print &other) const;
    };
    void requestTape(const QString &market);
    void cancelTape();
    void insertPrint(const QJsonObject &row, QList<Print> *overlap = nullptr);

    QString m_tokenId;
    QString m_state = QStringLiteral("idle");
    QString m_message;
    QNetworkAccessManager *m_http;
    QNetworkReply *m_reply = nullptr;
    QWebSocket *m_socket = nullptr;
    QTimer m_heartbeat, m_watchdog, m_retry, m_poll, m_render;
    int m_retryMs = 1000;
    bool m_streamReady = false;

    // A snapshot can seed the public history, but never counts as a fill.
    QNetworkReply *m_tapeReply = nullptr;
    bool m_needTape = true, m_tapeHistoryFailed = false;
    QTimer m_tapeRender;
    QList<Print> m_prints;
    QVariantList m_tape;

    // The stream and the UI update at different rates. Apply every event to
    // the maps, then publish both ladders together, best price first.
    std::map<int, double, std::greater<int>> m_buy;
    std::map<int, double> m_sell;
    QString m_epoch;
    qint64 m_sequence = -1;
    double m_minimum = 0;
    int m_tick = 0;
    int m_trade = -1;
    QVariantList m_bids, m_asks;
    double m_bestBid = -1, m_bestAsk = -1, m_lastPrice = -1;
    int m_priceDecimals = 0;
    QDateTime m_updatedAt;
};
