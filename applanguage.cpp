#include "applanguage.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>

AppLanguage::AppLanguage()
{
    const QString code = QSettings().value("uiLanguage").toString();
    for (const QString &locale : {QStringLiteral("en"), QStringLiteral("zh-CN")}) {
        QFile catalog(":/ui/" + locale + ".json");
        if (!catalog.open(QIODevice::ReadOnly)) continue;
        const auto entries = QJsonDocument::fromJson(catalog.readAll()).object();
        for (auto it = entries.begin(); it != entries.end(); ++it)
            m_catalogs[locale].insert(it.key(), it.value().toString());
    }
    if (code == "ru" || m_catalogs.contains(code)) m_code = code;
    QCoreApplication::installTranslator(this);
}

AppLanguage::~AppLanguage()
{
    QCoreApplication::removeTranslator(this);
}

void AppLanguage::select(const QString &code)
{
    if ((code != "ru" && !m_catalogs.contains(code)) || code == m_code) return;
    m_code = code;
    QSettings().setValue("uiLanguage", code);
    emit changed();
}

QString AppLanguage::translate(const char *context, const char *source, const char *, int) const
{
    const auto catalog = m_catalogs.constFind(m_code);
    if (catalog == m_catalogs.constEnd() || !source) return {};
    const QByteArrayView scope(context ? context : "");
    if (scope == "Trading" || scope == "OrderBook" || scope == "MarketResolver" || scope == "Session" || scope == "PriceHistory" || scope == "TradeHistory")
        return {};
    const auto key = QString::fromUtf8(source);
    const auto text = catalog->value(key);
    if (!text.isEmpty() || scope != "Backend") return text;

    // Backend diagnostics interpolate an HTTP status or minimum order size
    // before they reach QML. Translate these without touching external titles.
    static const QRegularExpression number(QStringLiteral(R"([0-9]+(?:[.,][0-9]+)?)"));
    const auto match = number.match(key);
    if (match.hasMatch()) {
        auto format = key;
        format.replace(match.capturedStart(), match.capturedLength(), "%1");
        const auto translated = catalog->value(format);
        if (!translated.isEmpty()) return translated.arg(match.captured().replace(',', '.'));
    }
    return {};
}
