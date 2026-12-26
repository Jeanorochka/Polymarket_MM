#pragma once

#include <QObject>
#include <QHash>
#include <QVariantMap>
#include <functional>

class Holdings;
class Trading;
class OrderBook;
class Session;
class QNetworkAccessManager;

// Only the market selection and depth feed belong to each window. Trading
// and portfolio reads are shared with the main window.
class WindowBooks final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int limit READ limit CONSTANT)
public:
    using Subscriber = std::function<void(OrderBook &, const QString &, const QString &)>;
    WindowBooks(Session &source, Trading &trading, Holdings &holdings,
                QNetworkAccessManager *network = nullptr, Subscriber subscriber = {});
    int count() const { return int(m_entries.size()); }
    int limit() const;
    Q_INVOKABLE QVariantMap create(const QString &url, const QString &asset);
    Q_INVOKABLE bool release(int leg, QObject *host);
signals:
    void countChanged();
private:
    struct Entry {
        QObject *owner;
        Session *session;
        OrderBook *book;
    };
    Session &m_source;
    Trading &m_trading;
    Holdings &m_holdings;
    QNetworkAccessManager *m_network;
    Subscriber m_subscribe;
    QHash<int, Entry> m_entries;
};
