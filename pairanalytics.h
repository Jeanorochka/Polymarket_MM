#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <deque>
#include <limits>

class OrderBook;
class PriceHistory;

class PairAnalytics final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool paired READ paired NOTIFY quotesChanged)
    Q_PROPERTY(bool duplicate READ duplicate NOTIFY quotesChanged)
    Q_PROPERTY(double midA READ midA NOTIFY quotesChanged)
    Q_PROPERTY(double midB READ midB NOTIFY quotesChanged)
    Q_PROPERTY(double spread READ spread NOTIFY quotesChanged)
    Q_PROPERTY(bool returns READ returns WRITE setReturns NOTIFY optionsChanged)
    Q_PROPERTY(int minutes READ minutes WRITE setMinutes NOTIFY optionsChanged)
    Q_PROPERTY(int days READ days WRITE setDays NOTIFY optionsChanged)
    Q_PROPERTY(int stepMinutes READ stepMinutes NOTIFY optionsChanged)
    Q_PROPERTY(int minimumCount READ minimumCount CONSTANT)
    Q_PROPERTY(double live READ live NOTIFY liveChanged)
    Q_PROPERTY(int liveCount READ liveCount NOTIFY liveChanged)
    Q_PROPERTY(double historical READ historical NOTIFY historyChanged)
    Q_PROPERTY(int historyCount READ historyCount NOTIFY historyChanged)
    Q_PROPERTY(QString error READ error NOTIFY historyChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY historyChanged)
    Q_PROPERTY(QVariantList series READ series NOTIFY seriesChanged)

public:
    PairAnalytics(OrderBook &a, OrderBook &b, PriceHistory &history, QObject *parent = nullptr);
    bool paired() const;
    bool duplicate() const;
    double midA() const { return m_midA; }
    double midB() const { return m_midB; }
    double spread() const;
    bool returns() const { return m_returns; }
    int minutes() const { return m_minutes; }
    int days() const { return m_days; }
    int stepMinutes() const { return m_days == 1 ? 1 : m_days == 7 ? 5 : 30; }
    int minimumCount() const { return 20; }
    double live() const { return m_live.value; }
    int liveCount() const { return m_live.count; }
    double historical() const { return m_historical.value; }
    int historyCount() const { return m_historical.count; }
    bool loading() const;
    QString error() const;
    const QVariantList &series() const { return m_series; }

    void setReturns(bool useReturns);
    void setMinutes(int minutes);
    void setDays(int days);
    Q_INVOKABLE void refresh();

signals:
    void quotesChanged();
    void liveChanged();
    void optionsChanged();
    void historyChanged();
    void seriesChanged();

private:
    friend class OrderBookTest;
    static constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    struct Sample { qint64 time; double a, b; };
    struct Correlation { int count = 0; double value = missing; };
    using Samples = std::deque<Sample>;

    Correlation correlate(const Samples &data, int step, qint64 start) const;
    void selectionChanged();
    void updateQuotes();
    void sample(qint64 second);
    void calculateLive();
    void resetHistory();
    void receivedHistory();
    void calculateHistory();

    OrderBook &m_a, &m_b;
    PriceHistory &m_history;
    QTimer m_clock, m_download, m_refresh;
    int m_minutes = 5, m_days = 7;
    bool m_returns = false;
    double m_midA = missing, m_midB = missing;
    Samples m_ticks, m_past;
    Correlation m_live, m_historical;
    QVariantList m_series;
};
