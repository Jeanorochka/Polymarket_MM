#pragma once

#include <QObject>
#include <QDateTime>
#include <QJsonObject>
#include <QTimer>
#include <QVariantList>

class Session;
class OrderBook;
class QProcess;

// The signer lives in a separate process. Only one request may be in flight.
// The wallet key is never part of a draft, application settings or a command line.
class Trading final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool firstRun READ firstRun CONSTANT)
    Q_PROPERTY(bool installed READ installed NOTIFY changed)
    Q_PROPERTY(bool bundledWorker READ bundledWorker CONSTANT)
    Q_PROPERTY(QString wallet READ wallet NOTIFY changed)
    Q_PROPERTY(QString balance READ balance NOTIFY balanceChanged)
    Q_PROPERTY(QString savedWallet READ savedWallet NOTIFY changed)
    Q_PROPERTY(QString task READ task NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString receipt READ receipt NOTIFY changed)
    Q_PROPERTY(bool success READ success NOTIFY changed)
    Q_PROPERTY(bool uncertain READ uncertain NOTIFY changed)
    Q_PROPERTY(bool sessionOnly READ sessionOnly NOTIFY changed)
    Q_PROPERTY(int activeLeg READ activeLeg NOTIFY changed)
    Q_PROPERTY(bool allOrders READ allOrders WRITE setAllOrders NOTIFY changed)
    Q_PROPERTY(QObject *editBook READ editBook NOTIFY editBookChanged)
    Q_PROPERTY(QVariantList orders READ orders NOTIFY ordersChanged)
    Q_PROPERTY(QVariantList instrumentOrders READ instrumentOrders NOTIFY instrumentOrdersChanged)
    Q_PROPERTY(bool ordersReady READ ordersReady NOTIFY ordersStatusChanged)
    Q_PROPERTY(QString ordersError READ ordersError NOTIFY ordersStatusChanged)
    Q_PROPERTY(QDateTime ordersUpdatedAt READ ordersUpdatedAt NOTIFY ordersStatusChanged)
public:
    Trading(Session &session, OrderBook &book, QObject *parent = nullptr);
    ~Trading() override;

    // The two main session/book pairs must outlive the shared signer.
    void setSecondMarket(Session &session, OrderBook &book);
    static constexpr int windowCountLimit = 30;
    // Window slots 2..31 are reusable. Detach before destroying a window.
    bool attachWindow(int index, Session &session, OrderBook &book);
    bool detachWindow(int index);
    int activeLeg() const { return m_activeLeg; }
    Q_INVOKABLE bool selectLeg(int index);
    bool allOrders() const { return m_allOrders; }
    void setAllOrders(bool all);
    QObject *editBook() const;
    Q_INVOKABLE bool beginOrderEdit(const QString &asset, const QString &id);
    Q_INVOKABLE void endOrderEdit();

    bool firstRun() const { return m_firstRun; }
    bool installed() const;
    bool bundledWorker() const;
    bool testWorker() const;
    QString wallet() const { return m_wallet; }
    QString balance() const { return m_balance; }
    QString savedWallet() const { return m_saved; }
    QString task() const { return m_op; }
    QString message() const { return m_message; }
    QString receipt() const { return m_receipt; }
    bool success() const { return m_success; }
    bool uncertain() const { return m_uncertain; }
    bool sessionOnly() const { return m_sessionOnly; }
    const QVariantList &orders() const { return m_orders; }
    QVariantList instrumentOrders() const;
    bool ordersReady() const { return m_ordersUpdatedAt.isValid() && m_ordersError.isEmpty(); }
    QString ordersError() const { return m_ordersError; }
    QDateTime ordersUpdatedAt() const { return m_ordersUpdatedAt; }
    void startup();

    Q_INVOKABLE void setup();
    Q_INVOKABLE void login(const QString &address, const QString &key, bool sessionKey = false);
    Q_INVOKABLE void logout();
    Q_INVOKABLE void forget();
    Q_INVOKABLE void skip();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void place(const QString &asset, const QString &side,
                           const QString &cents, const QString &size, bool postOnly);
    bool prepare(const QString &asset, const QString &side,
                 const QString &cents, const QString &size, bool postOnly);
    Q_INVOKABLE bool prepareChange(const QString &asset, const QVariantMap &original,
                                   const QString &cents, const QString &size, bool postOnly);
    Q_INVOKABLE void submit();
    Q_INVOKABLE void cancelOrder(const QString &asset, const QString &id);
    Q_INVOKABLE void reset();
    Q_INVOKABLE void acknowledge();
signals:
    void editBookChanged();
    void watchExtraBook(const QString &asset);
    void changed();
    void balanceChanged();
    void ordersChanged();
    void instrumentOrdersChanged();
    void ordersStatusChanged();
    void finished(const QString &op, bool success);
private:
    friend class OrderBookTest;
    void send(const QString &op, QJsonObject data);
    void receive();
    void stop();
    void failed();
    void done(bool ok, const QString &message);
    void setBalance(const QString &amount);
    void clearOrders();
    void scheduleRefresh(int delay = 0);
    bool makeDraft(const QString &asset, const QString &side, const QString &cents,
                   const QString &size, bool postOnly, const QVariantMap *original);
    bool valid(const QJsonObject &ticket);
    bool error(const QString &reason);
    struct Leg {
        Session *session = nullptr;
        OrderBook *book = nullptr;
        QMetaObject::Connection selection, token, sessionDestroyed, bookDestroyed;
    };
    void attach(int index, Session &session, OrderBook &book);
    void releaseWindow(int index);
    void activeMarketChanged();
    void invalidateSelection();
    void useExtraBook();
    Session &session() const { return *m_legs[m_activeLeg].session; }
    OrderBook &book() const { return *m_legs[m_activeLeg].book; }
    static constexpr int legCount = 2 + windowCountLimit;
    Leg m_legs[legCount];
    int m_activeLeg = 0;
    bool m_allOrders = false;
    OrderBook *m_extraBook;
    OrderBook *m_editBook = nullptr;
    QString m_editId, m_editAsset;
    QProcess *m_process = nullptr;
    QTimer m_timeout, m_ordersPoll, m_ordersExpiry, m_balanceExpiry;
    QDateTime m_ordersUpdatedAt;
    QString m_ordersError, m_balance;
    quint64 m_selection = 0, m_requestSelection = 0;
    QString m_python, m_program, m_saved, m_wallet, m_op, m_message, m_receipt;
    QString m_requestId, m_requestedAddress, m_requestedAsset;
    QVariantList m_orders;
    QJsonObject m_draft;
    bool m_success = false, m_firstRun = true, m_uncertain = false, m_sessionOnly = false;
};
