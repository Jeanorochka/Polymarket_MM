#include "trading.h"
#include "orderbook.h"
#include "session.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <utility>

namespace {
QString source(const QString &resource)
{
    QFile file(resource);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString{};
}

QString sdkDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + "/polybook/sdk-0.24.0";
}

QString bundledPath()
{
#if defined(Q_OS_WIN)
    return QCoreApplication::applicationDirPath() + "/worker/polybook-worker.exe";
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../Helpers/worker/polybook-worker");
#else
    return {};
#endif
}

bool addressValid(const QString &address)
{
    static const QRegularExpression wallet("^0x[0-9a-fA-F]{40}$");
    return wallet.match(address).hasMatch() && address != "0x" + QString(40, '0');
}

bool mutating(const QString &op)
{
    return op == "place" || op == "cancel" || op == "replace";
}
}

Trading::Trading(Session &session, OrderBook &book, QObject *parent)
    : QObject(parent), m_extraBook(new OrderBook(this)), m_python(sdkDir() + "/bin/python"),
      m_program(source(":/signer.py"))
{
    QSettings settings;
    m_firstRun = !settings.value("welcomeSeen", false).toBool();
    m_uncertain = settings.value("pendingCheck", false).toBool();
    m_saved = settings.value("wallet").toString();
    if (!addressValid(m_saved))
        m_saved.clear();
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &Trading::failed);
    m_ordersPoll.setSingleShot(true);
    m_ordersExpiry.setSingleShot(true);
    m_balanceExpiry.setSingleShot(true);
    connect(&m_balanceExpiry, &QTimer::timeout, this, [this] { setBalance({}); });
    connect(&m_ordersPoll, &QTimer::timeout, this, &Trading::refresh);
    connect(this, &Trading::ordersChanged, this, &Trading::instrumentOrdersChanged);
    connect(&m_ordersExpiry, &QTimer::timeout, this, [this] {
        m_ordersError = tr("Нет свежих данных о заявках. Повторяем запрос…");
        emit ordersStatusChanged();
    });
    connect(this, &Trading::watchExtraBook, m_extraBook, [this](const QString &asset) {
        m_extraBook->subscribe(asset);
    });
    attach(0, session, book);
}

void Trading::setSecondMarket(Session &session, OrderBook &book)
{
    if (!m_legs[1].session)
        attach(1, session, book);
}

bool Trading::attachWindow(int index, Session &session, OrderBook &book)
{
    if (index < 2 || index >= legCount || m_legs[index].session) return false;
    attach(index, session, book);
    // Also cover destruction without an explicit close, e.g. GUI teardown.
    auto &leg = m_legs[index];
    const auto release = [this, index] { releaseWindow(index); };
    leg.sessionDestroyed = connect(&session, &QObject::destroyed, this, release);
    leg.bookDestroyed = connect(&book, &QObject::destroyed, this, release);
    return true;
}

bool Trading::detachWindow(int index)
{
    if (index < 2 || index >= legCount || !m_legs[index].session) return false;
    if (index == m_activeLeg && mutating(m_op)) return false;
    releaseWindow(index);
    return true;
}

void Trading::releaseWindow(int index)
{
    // A reused slot must not receive signals from its previous window.
    const auto old = std::exchange(m_legs[index], {});
    disconnect(old.selection);
    disconnect(old.token);
    disconnect(old.sessionDestroyed);
    disconnect(old.bookDestroyed);
    const bool active = index == m_activeLeg;
    if (active) m_activeLeg = 0;
    if (old.book && m_editBook == old.book) useExtraBook();
    if (active) activeMarketChanged();
}

void Trading::attach(int index, Session &session, OrderBook &book)
{
    auto &leg = m_legs[index];
    leg.session = &session;
    leg.book = &book;
    leg.selection = connect(&session, &Session::selectionChanged, this, [this, index] {
        if (index == m_activeLeg)
            activeMarketChanged();
    });
    leg.token = connect(&book, &OrderBook::tokenIdChanged, this, [this, index] {
        // A detached editor may have borrowed this book before the user
        // changed its outcome. Keep the editor pinned to the original token.
        if (m_editBook == m_legs[index].book && m_editBook->tokenId() != m_editAsset)
            useExtraBook();
        if (!m_editBook && index == m_activeLeg)
            m_draft = {};
    });
}

bool Trading::selectLeg(int index)
{
    if (m_editBook || index < 0 || index >= legCount || !m_legs[index].session)
        return false;
    if (index == m_activeLeg)
        return true;
    if (!m_op.isEmpty() && m_op != "list")
        return false;
    m_activeLeg = index;
    activeMarketChanged();
    return true;
}

QVariantList Trading::instrumentOrders() const
{
    if (!m_allOrders) return m_orders;
    const auto asset = session().asset();
    if (asset.isEmpty()) return {};
    QVariantList result;
    for (const auto &row : m_orders)
        if (row.toMap().value("asset").toString() == asset)
            result.append(row);
    return result;
}

void Trading::activeMarketChanged()
{
    if (!m_allOrders) {
        invalidateSelection();
        return;
    }
    // The full list, including any in-flight refresh, is independent of the selected book.
    if (!m_editBook) m_draft = {};
    emit instrumentOrdersChanged();
    emit changed();
}

void Trading::setAllOrders(bool all)
{
    if (all == m_allOrders) return;
    endOrderEdit();
    m_allOrders = all;
    invalidateSelection();
}

// Expose the borrowed book as a property. Returning a QObject from an
// invokable would give QML ownership of the application's books.
QObject *Trading::editBook() const { return m_editBook; }

bool Trading::beginOrderEdit(const QString &asset, const QString &id)
{
    static const QRegularExpression token("^[0-9]{1,78}$");
    if (!m_allOrders || m_editBook || m_wallet.isEmpty() || m_uncertain || !ordersReady() ||
        (!m_op.isEmpty() && m_op != "list") || id.isEmpty() || !token.match(asset).hasMatch())
        return false;
    for (const auto &row : std::as_const(m_orders)) {
        const auto order = row.toMap();
        if (order.value("asset").toString() != asset || order.value("orderId").toString() != id
                || !order.value("editable").toBool()) continue;
        m_draft = {};
        m_editId = id;
        m_editAsset = asset;
        for (const auto &leg : m_legs) {
            if (leg.book && leg.book->tokenId() == asset && leg.session->asset() == asset) {
                m_editBook = leg.book;
                emit editBookChanged();
                return true;
            }
        }
        useExtraBook();
        return true;
    }
    return false;
}

void Trading::useExtraBook()
{
    m_editBook = m_extraBook;
    emit watchExtraBook(m_editAsset);
    emit editBookChanged();
}

void Trading::endOrderEdit()
{
    if (!m_editBook) return;
    const bool release = std::exchange(m_editBook, nullptr) == m_extraBook;
    m_draft = {};
    m_editId.clear();
    m_editAsset.clear();
    emit editBookChanged();
    if (release) m_extraBook->clear();
}

void Trading::invalidateSelection()
{
    // Invalidate outstanding lists even when both legs point at the same token.
    ++m_selection;
    m_draft = {};
    clearOrders();
    scheduleRefresh();
    emit changed();
}

Trading::~Trading() { stop(); }

bool Trading::installed() const
{
    if (bundledWorker()) {
        const QFileInfo worker(bundledPath());
        return worker.isFile() && worker.isExecutable();
    }
    return QFileInfo(m_python).isExecutable() && QFileInfo::exists(sdkDir() + "/.polybook-ready");
}

bool Trading::bundledWorker() const
{
    return !bundledPath().isEmpty();
}

bool Trading::testWorker() const
{
    if (!bundledWorker()) return !m_program.isEmpty();
    if (!installed()) return false;
    QProcess check;
    check.setWorkingDirectory(QFileInfo(bundledPath()).absolutePath());
    check.start(bundledPath(), {"--self-test"});
    return check.waitForFinished(90000) && check.exitStatus() == QProcess::NormalExit && check.exitCode() == 0;
}

void Trading::startup()
{
    if (!m_saved.isEmpty() && installed() && QSettings().value("resume", false).toBool())
        login(m_saved, {});
}

void Trading::skip()
{
    QSettings().setValue("welcomeSeen", true);
}

void Trading::reset()
{
    m_draft = {};
    if ((m_op.isEmpty() || m_op == "list") && !m_uncertain) {
        m_message.clear();
        m_receipt.clear();
        m_success = false;
        emit changed();
    }
}

void Trading::acknowledge()
{
    if (!m_op.isEmpty() && m_op != "list") return;
    QSettings().remove("pendingCheck");
    m_uncertain = false;
    reset();
}

bool Trading::error(const QString &reason)
{
    m_message = reason;
    m_success = false;
    emit changed();
    return false;
}

void Trading::setup()
{
    if (bundledWorker() || !m_op.isEmpty() || !m_wallet.isEmpty() || installed())
        return;
    stop();
    m_process = new QProcess(this);
    m_op = "setup";
    m_message.clear();
    emit changed();
    m_process->setStandardOutputFile(QProcess::nullDevice());
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process, &QProcess::errorOccurred, this, &Trading::failed);
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        const bool ok = code == 0 && exit == QProcess::NormalExit && installed();
        stop();
        done(ok, ok ? tr("Модуль установлен. Введите данные кошелька.")
                    : tr("Не удалось установить SDK. Запустите bash setup-trading.sh из папки проекта для диагностики."));
    });
    m_timeout.start(360000);
    m_process->start("/usr/bin/bash", {"-c", source(":/setup-trading.sh")});
}

void Trading::login(const QString &address, const QString &key, bool sessionKey)
{
    if (!m_op.isEmpty() || !m_wallet.isEmpty())
        return;
    const auto wallet = address.trimmed();
    if (!installed()) {
        error(tr("Сначала установите торговый модуль."));
        return;
    }
    if (!addressValid(wallet)) {
        error(tr("Введите адрес кошелька Polymarket из профиля, начиная с 0x."));
        return;
    }
    if (!m_saved.isEmpty() && wallet.compare(m_saved, Qt::CaseInsensitive) != 0) {
        error(tr("Чтобы сменить кошелёк, сначала удалите прежний ключ в настройках."));
        return;
    }
    static const QRegularExpression keyPattern("^(0x)?[0-9A-Fa-f]{64}$");
    if (key.trimmed().isEmpty() ? m_saved.isEmpty() : !keyPattern.match(key.trimmed()).hasMatch()) {
        error(tr("Для подписи нужен EVM-ключ из 64 шестнадцатеричных цифр. Не вводите seed-фразу."));
        return;
    }
    m_requestedAddress = wallet;
    send("connect", {{"wallet",wallet},{"key",key.trimmed()},{"sessionKey",sessionKey}});
}

void Trading::logout()
{
    if (!m_op.isEmpty() && m_op != "list") return;
    stop();
    m_op.clear();
    QSettings().setValue("resume", false);
    reset();
    emit changed();
}

void Trading::forget()
{
    if (m_saved.isEmpty()) return;
    if (m_op == "list") {
        stop();
        m_op.clear();
    }
    if (!m_op.isEmpty()) return;
    QSettings().setValue("resume", false);
    send("forget", {{"wallet",m_saved}});
}

void Trading::setBalance(const QString &amount)
{
    static const QRegularExpression decimal(R"(^[0-9]{1,78}(?:\.[0-9]{1,6})?\z)");
    const QString next = decimal.match(amount).hasMatch() ? amount : QString{};
    if (next.isEmpty())
        m_balanceExpiry.stop();
    else
        m_balanceExpiry.start(35000);
    if (next == m_balance) return;
    m_balance = next;
    emit balanceChanged();
}

void Trading::clearOrders()
{
    m_ordersPoll.stop();
    m_ordersExpiry.stop();
    m_ordersUpdatedAt = {};
    m_ordersError.clear();
    if (!m_orders.isEmpty()) {
        m_orders.clear();
        emit ordersChanged();
    }
    emit ordersStatusChanged();
}

void Trading::scheduleRefresh(int delay)
{
    if (m_op.isEmpty() && !m_wallet.isEmpty())
        m_ordersPoll.start(!m_allOrders && session().asset().isEmpty() ? 15000 : delay);
}

void Trading::refresh()
{
    if (!m_op.isEmpty() || m_wallet.isEmpty()) return;
    m_ordersPoll.stop();
    m_requestSelection = m_selection;
    if (m_allOrders) {
        send("list", {{"allOrders", true}});
        return;
    }
    send("list", {{"asset",session().asset()},{"condition",session().condition()},
                  {"balanceOnly",session().asset().isEmpty()}});
}

bool Trading::valid(const QJsonObject &ticket)
{
    const QString asset = ticket.value("asset").toString();
    if (m_uncertain)
        return error(tr("Сначала сверьте предыдущую операцию с Polymarket."));
    const OrderBook *quotes = m_editBook ? m_editBook : &book();
    const bool wrongContext = m_editBook
        ? asset != m_editAsset || ticket.value("orderId").toString() != m_editId
        : asset != session().asset() || session().loading() || !session().error().isEmpty();
    if (m_wallet.isEmpty() || (!m_op.isEmpty() && m_op != "list") || asset.isEmpty() ||
        wrongContext || !quotes || asset != quotes->tokenId() || !quotes->hasSnapshot() || quotes->stale())
        return error(tr("Проверьте выбранный исход, подключение и актуальность стакана."));
    const auto price = qRound(ticket.value("price").toString().toDouble() * 10000);
    const auto tick = qRound(quotes->tickCents() * 100);
    const auto size = ticket.value("size").toString().toDouble();
    const auto minimum = (quotes->minimum() > 0 || m_editBook) ? quotes->minimum() : session().minimum();
    if (price <= 0 || price >= 10000 || (tick > 0 && price % tick))
        return error(tr("Проверьте шаг цены. Цена должна быть строго между 0 и 100 ¢."));
    if (size <= 0 || size < minimum)
        return error(minimum > 0 ? tr("Минимальный объём — %1 долей.").arg(minimum) : tr("Укажите положительный объём."));
    const bool buy = ticket.value("side").toString() == "BUY";
    const auto opposite = qRound((buy ? quotes->bestAsk() : quotes->bestBid()) * 10000);
    if (ticket.value("postOnly").toBool() && opposite > 0 && (buy ? price >= opposite : price <= opposite))
        return error(tr("Цена пересекает встречную заявку. Измените цену или отключите Post-only."));
    if (ticket.contains("orderId")) {
        if (!ordersReady())
            return error(tr("Дождитесь обновления заявок."));
        const auto id = ticket.value("orderId").toString();
        for (const auto &row : m_orders) {
            const auto o = row.toMap();
            if (id.isEmpty() || o.value("orderId").toString() != id) continue;
            if (m_allOrders && o.value("asset").toString() != asset) continue;
            if (!o.value("editable").toBool() ||
                o.value("side").toString() != ticket.value("side").toString() ||
                o.value("price").toString() != ticket.value("oldPrice").toString() ||
                o.value("size").toString() != ticket.value("oldSize").toString() ||
                o.value("matched").toString() != ticket.value("oldMatched").toString())
                break;
            const auto remaining = o.value("size").toDouble() - o.value("matched").toDouble();
            if (qRound(o.value("price").toDouble() * 10000) == price && qAbs(remaining - size) < 1e-8)
                return error(tr("Измените цену или остаток заявки."));
            return true;
        }
        return error(tr("Заявка изменилась или уже закрыта. Откройте её заново."));
    }
    return true;
}

void Trading::place(const QString &asset, const QString &side, const QString &cents,
                    const QString &size, bool postOnly)
{
    // The signer handles one request at a time. Never queue a new order behind
    // a background read or leave it armed for a later click.
    if (!m_op.isEmpty()) return;
    if (prepare(asset, side, cents, size, postOnly))
        submit();
}

bool Trading::prepare(const QString &asset, const QString &side, const QString &cents,
                      const QString &size, bool postOnly)
{
    return makeDraft(asset, side, cents, size, postOnly, nullptr);
}

bool Trading::prepareChange(const QString &asset, const QVariantMap &original, const QString &cents,
                            const QString &size, bool postOnly)
{
    return makeDraft(asset, original.value("side").toString(), cents, size, postOnly, &original);
}

bool Trading::makeDraft(const QString &asset, const QString &side, const QString &cents,
                        const QString &size, bool postOnly, const QVariantMap *original)
{
    if (m_editBook && (!original || asset != m_editAsset ||
            original->value("orderId").toString() != m_editId)) return false;
    m_draft = {};
    if (original && !original->value("asset").toString().isEmpty() &&
            original->value("asset").toString() != asset)
        return error(tr("Заявка изменилась или уже закрыта. Откройте её заново."));
    static const QRegularExpression priceRe("^[0-9]{1,2}([.,][0-9]{1,2})?$");
    static const QRegularExpression sizeRe("^[0-9]{1,10}([.,][0-9]{1,2})?$");
    if (!priceRe.match(cents.trimmed()).hasMatch() || !sizeRe.match(size.trimmed()).hasMatch()
            || (side != "BUY" && side != "SELL"))
        return error(tr("Укажите цену в центах и объём с точностью до двух знаков."));
    const double price = cents.trimmed().replace(',', '.').toDouble() / 100;
    QJsonObject draft{{"asset",asset},{"side",side},{"postOnly",postOnly},
                      {"price",QString::number(price,'f',4)},{"size",size.trimmed().replace(',', '.')}};
    if (original) {
        draft["orderId"] = original->value("orderId").toString();
        draft["oldPrice"] = original->value("price").toString();
        draft["oldSize"] = original->value("size").toString();
        draft["oldMatched"] = original->value("matched").toString();
    }
    if (!valid(draft)) return false;
    m_message.clear();
    m_draft = draft;
    emit changed();
    return true;
}

void Trading::submit()
{
    if (!m_op.isEmpty()) return;
    auto draft = std::exchange(m_draft, {});
    if (valid(draft))
        send(draft.contains("orderId") ? "replace" : "place", draft);
}

void Trading::cancelOrder(const QString &asset, const QString &id)
{
    if (m_editBook || !m_op.isEmpty() || m_wallet.isEmpty() || asset.isEmpty() || id.isEmpty()
            || (!m_allOrders && asset != session().asset())) return;
    if (!ordersReady()) {
        error(tr("Для снятия дождитесь обновления заявок."));
        return;
    }
    for (const auto &row : std::as_const(m_orders)) {
        const auto order = row.toMap();
        if (order.value("orderId").toString() == id &&
                (!m_allOrders || order.value("asset").toString() == asset)) {
            send("cancel", {{"asset",asset},{"orderId",id}});
            return;
        }
    }
    error(tr("Список изменился. Обновите заявки."));
}

void Trading::send(const QString &op, QJsonObject data)
{
    if (!m_op.isEmpty()) return;
    if (mutating(op)) {
        // A crash between writing to the pipe and receiving a definite reply
        // must not silently enable duplicate submissions on the next launch.
        QSettings settings;
        settings.setValue("pendingCheck", true);
        settings.sync();
    }
    m_requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_requestedAsset = data.value("asset").toString();
    m_op = op;
    m_ordersPoll.stop();
    if (op != "list") {
        m_message.clear();
        m_receipt.clear();
        m_success = false;
    }
    emit changed();
    if (!m_process) {
        m_process = new QProcess(this);
        m_process->setStandardErrorFile(QProcess::nullDevice());
        connect(m_process, &QProcess::readyReadStandardOutput, this, &Trading::receive);
        connect(m_process, &QProcess::errorOccurred, this, &Trading::failed);
        connect(m_process, &QProcess::finished, this, &Trading::failed);
        if (bundledWorker()) {
            m_process->setWorkingDirectory(QFileInfo(bundledPath()).absolutePath());
            m_process->start(bundledPath(), QStringList{});
        } else {
            const auto python = op == "forget" ? QStringLiteral("/usr/bin/python3") : m_python;
            m_process->start(python, {"-I", "-B", "-u", "-c", m_program});
        }
        if (!m_process) return;
    }
    data["id"] = m_requestId;
    data["op"] = op;
    auto bytes = QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
    const bool queued = m_process->write(bytes) == bytes.size();
    bytes.fill(0);
    if (!queued) { failed(); return; }
    m_timeout.start(op == "connect" || op == "forget" ? 120000 : 60000);
}

void Trading::receive()
{
    if (!m_process || !m_process->canReadLine()) return;
    const auto response = QJsonDocument::fromJson(m_process->readLine()).object();
    if (m_op.isEmpty() || response["id"].toString() != m_requestId ||
        !response["ok"].isBool()) {
        failed();
        return;
    }
    bool ok = response["ok"].toBool();
    QString msg = response["message"].toString();
    if (m_op == "connect") {
        if (!ok || response["wallet"].toString().compare(m_requestedAddress, Qt::CaseInsensitive) != 0) {
            stop();
            if (ok) { ok = false; msg = tr("Адрес кошелька не совпал."); }
        } else {
            m_wallet = m_requestedAddress;
            setBalance(response["balance"].toString());
            skip();
            const bool saved = response["saved"].toBool();
            m_sessionOnly = !saved;
            QSettings().setValue("resume", saved);
            if (saved) {
                m_saved = m_wallet;
                QSettings().setValue("wallet", m_saved);
            }
        }
    } else if (m_op == "forget") {
        stop();
        if (ok) {
            m_saved.clear();
            QSettings().remove("wallet");
        }
    } else if (m_op == "list") {
        // A wallet balance remains relevant across market changes and is
        // independent of whether the order query succeeded.
        setBalance(response["balance"].toString());
        if (m_requestSelection == m_selection &&
            (m_allOrders || (!m_requestedAsset.isEmpty() && m_requestedAsset == session().asset()))) {
            if (ok && response["orders"].isArray()) {
                const auto next = response["orders"].toArray().toVariantList();
                m_ordersUpdatedAt = QDateTime::currentDateTime();
                m_ordersError.clear();
                m_ordersExpiry.start(12000);
                if (m_orders != next) {
                    m_orders = next;
                    emit ordersChanged();
                }
            } else {
                ok = false;
                m_ordersExpiry.stop();
                m_ordersError = msg.isEmpty() ? tr("Нет ответа со списком заявок.") : msg;
            }
            emit ordersStatusChanged();
        }
    } else if (mutating(m_op)) {
        clearOrders();
        m_uncertain |= !response["unknown"].isBool() || response["unknown"].toBool();
        m_receipt = response["orderId"].toString();
        if (ok && m_receipt.isEmpty()) { failed(); return; }
        if (!m_uncertain) QSettings().remove("pendingCheck");
    }
    done(ok, msg);
}

void Trading::done(bool ok, const QString &message)
{
    m_timeout.stop();
    const QString op = std::exchange(m_op, {});
    if (op != "list") {
        m_success = ok;
        m_message = message;
    }
    // Never let an old request populate a new selection, even after A → B → A.
    if (mutating(op) && !m_wallet.isEmpty())
        m_ordersPoll.start(0); // Refresh cash even if the market was closed during a write.
    else
        scheduleRefresh(op == "list" && m_selection == m_requestSelection ? (ok ? 3000 : 8000) : 0);
    emit changed();
    emit finished(op,ok);
}

void Trading::failed()
{
    const bool mutation = mutating(m_op);
    m_uncertain |= mutation;
    stop();
    done(false, mutation ? tr("Ответ не получен. Не повторяйте операцию до сверки с Polymarket.")
                         : tr("Процесс подключения остановлен. Проверьте SDK и соединение."));
}

void Trading::stop()
{
    m_timeout.stop();
    endOrderEdit();
    m_sessionOnly = false;
    m_wallet.clear();
    setBalance({});
    clearOrders();
    m_draft = {};
    if (auto *process = std::exchange(m_process,nullptr)) {
        process->disconnect(this);
        process->closeWriteChannel();
        if (process->state() != QProcess::NotRunning && !process->waitForFinished(180)) {
            process->kill();
            process->waitForFinished(500);
        }
        process->deleteLater();
    }
}
