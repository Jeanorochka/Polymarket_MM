#pragma once

#include <QDateTime>
#include <QDeadlineTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantMap>

class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;
class Session;
class Trading;

// One public, read-only snapshot shared by the main and detached books.
// The two primary sessions, trading object and any injected network manager outlive us.
class Holdings final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap positions READ positions NOTIFY changed)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)
    Q_PROPERTY(QDateTime updatedAt READ updatedAt NOTIFY changed)

public:
    Holdings(Session &first, Session &second, Trading &trading,
             QNetworkAccessManager *network = nullptr, QObject *parent = nullptr);
    ~Holdings() override;
    const QVariantMap &positions() const { return m_positions; }
    bool failed() const { return m_failed; }
    QDateTime updatedAt() const { return m_updatedAt; }
    void addWindow(Session &session);
    void removeWindow(Session &session);
    void refresh();

signals:
    void changed();

private:
    void sync();
    void cancel();
    void request(const QString &cursor);
    bool parse(const QJsonObject &root, QString &next);
    void finish(bool success);

    Session &m_first, &m_second;
    QList<QPointer<Session>> m_windows;
    Trading &m_trading;
    QNetworkAccessManager *const m_network;
    QNetworkReply *m_reply = nullptr;
    QTimer m_poll, m_timeout;
    QDeadlineTimer m_retryAfter;
    QString m_wallet;
    QMap<QString, QString> m_selected; // token -> condition
    QSet<QString> m_cursors;
    QVariantMap m_positions, m_pending;
    QDateTime m_updatedAt;
    bool m_failed = false;
};
