#pragma once

#include <QHash>
#include <QTranslator>

// The app uses Russian source strings. Translate only at display time so
// switching languages never has to recreate a session or resubmit a request.
class AppLanguage final : public QTranslator
{
    Q_OBJECT
    Q_PROPERTY(QString code READ code NOTIFY changed)
    Q_PROPERTY(bool chosen READ chosen NOTIFY changed)
public:
    AppLanguage();
    ~AppLanguage() override;
    QString code() const { return m_code; }
    bool chosen() const { return !m_code.isEmpty(); }
    Q_INVOKABLE void select(const QString &code);
    bool isEmpty() const override { return m_catalogs.isEmpty(); }
    QString translate(const char *context, const char *source, const char *disambiguation = nullptr,
                      int n = -1) const override;
signals:
    void changed();
private:
    QString m_code;
    QHash<QString, QHash<QString, QString>> m_catalogs;
};
