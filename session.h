#pragma once

#include "marketresolver.h"

// Keep a live subscription intact until a replacement URL resolves successfully.
class Session final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString asset READ asset NOTIFY selectionChanged)
    Q_PROPERTY(double minimum READ minimum NOTIFY selectionChanged)
    Q_PROPERTY(QString title READ title NOTIFY selectionChanged)
    Q_PROPERTY(QStringList markets READ markets NOTIFY selectionChanged)
    Q_PROPERTY(QStringList outcomes READ outcomes NOTIFY selectionChanged)
    Q_PROPERTY(int marketIndex READ marketIndex NOTIFY selectionChanged)
    Q_PROPERTY(int outcomeIndex READ outcomeIndex NOTIFY selectionChanged)
    Q_PROPERTY(QString activeLink READ activeLink NOTIFY selectionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY requestChanged)
    Q_PROPERTY(QString error READ error NOTIFY requestChanged)

public:
    explicit Session(MarketResolver &resolver, QObject *parent = nullptr);
    QString asset() const { return m_market < 0 ? QString{} : m_markets.at(m_market).tokenIds.at(m_outcome); }
    QString condition() const { return m_market < 0 ? QString{} : m_markets.at(m_market).conditionId; }
    double minimum() const { return m_market < 0 ? 0 : m_markets.at(m_market).minimum; }
    QString title() const { return m_title; }
    QStringList markets() const { return m_questions; }
    QStringList outcomes() const;
    int marketIndex() const { return m_market; }
    int outcomeIndex() const { return m_outcome; }
    QString activeLink() const { return m_link; }
    bool loading() const { return !m_pending.isEmpty(); }
    QString error() const { return m_error; }

    void copySelection(const Session &source);
    Q_INVOKABLE void open(const QString &url);
    Q_INVOKABLE void openAsset(const QString &url, const QString &asset);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void close();
    Q_INVOKABLE void selectMarket(int index);
    Q_INVOKABLE void selectOutcome(int index);
    Q_INVOKABLE void reconnect();

signals:
    void selectionChanged();
    void requestChanged();
    void watch(const QString &token, const QString &tickSize);

private:
    void activate(int market, int outcome);
    MarketResolver &m_resolver;
    QList<MarketInfo> m_markets;
    QStringList m_questions;
    QString m_title, m_link, m_pending, m_requestedAsset, m_error;
    int m_market = -1;
    int m_outcome = -1;
};
