#pragma once

#include <QDateTime>
#include <QObject>
#include <QVariantList>
#include <limits>

class QNetworkAccessManager;
class QNetworkReply;
class QJsonObject;

// Wallet data is public. It does not go through the trading worker or require a signer.
class TradeHistory final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString address READ address NOTIFY addressChanged)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool more READ more NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString feeError READ feeError NOTIFY stateChanged)
    Q_PROPERTY(QDateTime updatedAt READ updatedAt NOTIFY stateChanged)
    Q_PROPERTY(QDateTime asOf READ asOf NOTIFY stateChanged)
    Q_PROPERTY(double charged READ charged NOTIFY stateChanged)
    Q_PROPERTY(double refunded READ refunded NOTIFY stateChanged)
    Q_PROPERTY(double paid READ paid NOTIFY stateChanged)
public:
    explicit TradeHistory(QObject *parent = nullptr, QNetworkAccessManager *network = nullptr);
    ~TradeHistory() override;
    QString address() const { return m_address; }
    const QVariantList &rows() const { return m_rows; }
    bool loading() const { return m_activity || m_stats; }
    bool more() const { return !m_cursor.isEmpty(); }
    QString error() const { return m_error; }
    QString feeError() const { return m_feeError; }
    QDateTime asOf() const { return m_asOf; }
    QDateTime updatedAt() const { return m_updatedAt; }
    double charged() const { return m_charged; }
    double refunded() const { return m_refunded; }
    double paid() const { return m_paid; }
    Q_INVOKABLE void setAddress(const QString &address);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadMore();

signals:
    void addressChanged();
    void rowsChanged();
    void stateChanged();

private:
    static constexpr double absent = std::numeric_limits<double>::quiet_NaN();
    void cancel();
    void resetFees();
    void request(bool fees, const QString &cursor = {});
    bool parseActivity(const QJsonObject &root, const QString &cursor);
    bool parseFees(const QJsonObject &root);

    QNetworkAccessManager *const m_network;
    QNetworkReply *m_activity = nullptr, *m_stats = nullptr;
    QString m_address, m_cursor, m_error, m_feeError;
    QVariantList m_rows;
    QDateTime m_updatedAt, m_asOf;
    double m_charged = absent, m_refunded = absent, m_paid = absent;
};
