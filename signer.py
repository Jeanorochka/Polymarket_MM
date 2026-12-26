"""PM Arbitrage SDK worker. Only connect accepts a key, via the private stdin pipe."""
import ctypes
import json
import logging
import os
import re
import subprocess
import sys
from contextlib import ExitStack, redirect_stderr, redirect_stdout, suppress
from decimal import Decimal
from threading import Thread
from time import monotonic
from urllib.request import Request, urlopen

_KEYRING_PLATFORM = sys.platform


class Refused(Exception):
    """Only locally defined messages are safe for the GUI."""


def require(condition, message):
    if not condition:
        raise Refused(message)


def _bind(function, result, *arguments):
    function.restype = result
    function.argtypes = arguments


class _CredentialW(ctypes.Structure):
    """CREDENTIALW from wincred.h. FILETIME consists of two DWORDs."""
    _fields_ = [
        ("Flags", ctypes.c_uint32), ("Type", ctypes.c_uint32),
        ("TargetName", ctypes.c_wchar_p), ("Comment", ctypes.c_wchar_p),
        ("LastWritten", ctypes.c_uint32 * 2), ("CredentialBlobSize", ctypes.c_uint32),
        ("CredentialBlob", ctypes.c_void_p), ("Persist", ctypes.c_uint32),
        ("AttributeCount", ctypes.c_uint32), ("Attributes", ctypes.c_void_p),
        ("TargetAlias", ctypes.c_wchar_p), ("UserName", ctypes.c_wchar_p),
    ]


def _windows_keyring(action, wallet, key):
    # LOAD_LIBRARY_SEARCH_SYSTEM32 keeps the DLL search out of the working directory.
    api = ctypes.WinDLL("advapi32.dll", winmode=0x800, use_last_error=True)
    ptr = ctypes.POINTER(_CredentialW)
    dword, text = ctypes.c_uint32, ctypes.c_wchar_p
    _bind(api.CredReadW, ctypes.c_int, text, dword, dword, ctypes.POINTER(ptr))
    _bind(api.CredWriteW, ctypes.c_int, ptr, dword)
    _bind(api.CredDeleteW, ctypes.c_int, text, dword, dword)
    _bind(api.CredFree, None, ctypes.c_void_p)
    generic, local_machine = 1, 2  # Current user only, no roaming.
    target = "PM Arbitrage/Polymarket/" + wallet
    if action == "clear":
        return bool(api.CredDeleteW(target, generic, 0)) or ctypes.get_last_error() == 1168
    if action == "store":
        blob = ctypes.create_string_buffer(key.encode("ascii"))
        try:
            item = _CredentialW(Type=generic, TargetName=target, UserName=wallet,
                                CredentialBlob=ctypes.addressof(blob), CredentialBlobSize=len(key),
                                Persist=local_machine)
            return bool(api.CredWriteW(ctypes.byref(item), 0))
        finally:
            ctypes.memset(blob, 0, ctypes.sizeof(blob))
    entry = ptr()
    if not api.CredReadW(target, generic, 0, ctypes.byref(entry)) or not entry:
        return None
    try:
        item = entry.contents
        if not item.CredentialBlob or item.CredentialBlobSize != 66:
            return None
        try:
            return ctypes.string_at(item.CredentialBlob, 66).decode("ascii")
        finally:
            ctypes.memset(item.CredentialBlob, 0, 66)
    finally:
        api.CredFree(entry)


def _cf_constant(library, name):
    return ctypes.c_void_p.in_dll(library, name).value


def _cf_callbacks(library, name):
    # Callback tables are exported structures, not pointer constants.
    return ctypes.addressof(ctypes.c_byte.in_dll(library, name))


def _mac_keyring(action, wallet, key):
    cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
    sec = ctypes.CDLL("/System/Library/Frameworks/Security.framework/Security")
    ptr, index = ctypes.c_void_p, ctypes.c_ssize_t
    _bind(cf.CFDictionaryCreateMutable, ptr, ptr, index, ptr, ptr)
    _bind(cf.CFDictionarySetValue, None, ptr, ptr, ptr)
    _bind(cf.CFStringCreateWithCString, ptr, ptr, ctypes.c_char_p, ctypes.c_uint32)
    _bind(cf.CFDataCreate, ptr, ptr, ctypes.c_char_p, index)
    _bind(cf.CFGetTypeID, ctypes.c_size_t, ptr)
    _bind(cf.CFDataGetTypeID, ctypes.c_size_t)
    _bind(cf.CFDataGetLength, index, ptr)
    _bind(cf.CFDataGetBytePtr, ptr, ptr)
    _bind(cf.CFRelease, None, ptr)
    _bind(sec.SecItemCopyMatching, ctypes.c_int32, ptr, ctypes.POINTER(ptr))
    _bind(sec.SecItemAdd, ctypes.c_int32, ptr, ctypes.POINTER(ptr))
    _bind(sec.SecItemUpdate, ctypes.c_int32, ptr, ptr)
    _bind(sec.SecItemDelete, ctypes.c_int32, ptr)
    not_found = -25300  # errSecItemNotFound
    with ExitStack() as pool:
        def own(ref):
            if not ref:
                raise MemoryError()
            pool.callback(cf.CFRelease, ref)
            return ref

        def dictionary():
            return own(cf.CFDictionaryCreateMutable(
                None, 0, _cf_callbacks(cf, "kCFTypeDictionaryKeyCallBacks"),
                _cf_callbacks(cf, "kCFTypeDictionaryValueCallBacks")))

        def put(target, name, value):
            cf.CFDictionarySetValue(target, _cf_constant(sec, name), value)

        # Local generic-password items in the user's default Keychain. An
        # account attribute is required on every operation, including delete.
        query = dictionary()
        put(query, "kSecClass", _cf_constant(sec, "kSecClassGenericPassword"))
        for name, value in (("kSecAttrService", "PM Arbitrage · Polymarket"), ("kSecAttrAccount", wallet)):
            put(query, name, own(cf.CFStringCreateWithCString(None, value.encode(), 0x08000100)))
        if action == "clear":
            return sec.SecItemDelete(query) in (0, not_found)
        if action == "store":
            data = own(cf.CFDataCreate(None, key.encode("ascii"), len(key)))
            changes = dictionary()
            put(changes, "kSecValueData", data)
            status = sec.SecItemUpdate(query, changes)
            if status == not_found:
                put(query, "kSecValueData", data)
                status = sec.SecItemAdd(query, None)
            return status == 0
        put(query, "kSecReturnData", _cf_constant(cf, "kCFBooleanTrue"))
        put(query, "kSecMatchLimit", _cf_constant(sec, "kSecMatchLimitOne"))
        result = ptr()
        if sec.SecItemCopyMatching(query, ctypes.byref(result)) != 0:
            return None
        data = own(result.value)
        if cf.CFGetTypeID(data) != cf.CFDataGetTypeID() or cf.CFDataGetLength(data) != 66:
            return None
        blob = cf.CFDataGetBytePtr(data)
        return ctypes.string_at(blob, 66).decode("ascii") if blob else None


def keyring(action, wallet, key=None):
    try:
        if _KEYRING_PLATFORM == "win32":
            return _windows_keyring(action, wallet.lower(), key)
        if _KEYRING_PLATFORM == "darwin":
            return _mac_keyring(action, wallet.lower(), key)
    except Exception:
        # Refusal, locked keychain or missing API: keep an authenticated
        # session in memory only. Never fall back to another credential store.
        return None
    cmd = ["/usr/bin/secret-tool", action]
    if action == "store":
        cmd.append("--label=PM Arbitrage · Polymarket")
    cmd.extend(["application", "pmarbitrage", "wallet", wallet.lower()])
    try:
        # Never put key material in process arguments or environment variables.
        result = subprocess.run(
            cmd, input=key.encode("ascii") if key is not None else None,
            stdin=None if key is not None else subprocess.DEVNULL,
            stdout=subprocess.PIPE if action == "lookup" else subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, timeout=40, check=False,
        )
        if result.returncode == 0:
            return result.stdout.strip().decode("ascii") if action == "lookup" else True
    except (OSError, UnicodeError, subprocess.TimeoutExpired):
        pass
    return None


def connect_existing(wallet, key):
    try:
        from polymarket import SecureClient
    except ImportError:
        raise Refused("Не установлен SDK polymarket-client. Проверьте торговое окружение.") from None

    # In polymarket-client 0.24.0, create() may try to deploy a deposit wallet.
    # This application only uses an existing account, without relayer credentials.
    class ExistingWalletClient(SecureClient):
        def _deploy_default_deposit_wallet(self):
            raise Refused("Этот кошелёк ещё не активирован. Используйте существующий адрес Polymarket.")

    return ExistingWalletClient.create(wallet=wallet, private_key=key)


def _packaged_tls_context():
    # A frozen Python may not have a system OpenSSL CA path. Use the same
    # bundled CA certificates as the SDK and retain hostname verification.
    import certifi
    import ssl
    return ssl.create_default_context(cafile=certifi.where())


def check_region():
    request = Request("https://polymarket.com/api/geoblock",
                      headers={"Accept": "application/json", "User-Agent": "PMArbitrage/1"})
    try:
        context = _packaged_tls_context() if getattr(sys, "frozen", False) else None
        with urlopen(request, timeout=8, context=context) as response:
            blocked = json.loads(response.read(8192))["blocked"]
        if type(blocked) is not bool:
            raise ValueError()
    except Exception:
        raise Refused("Не удалось проверить доступность торгов в регионе. Заявка не отправлена.") from None
    require(not blocked, "Polymarket ограничил размещение заявок в этом регионе.")


def quantity(value):
    require(isinstance(value, str) and re.fullmatch(r"[0-9]{1,16}(?:\.[0-9]{1,8})?", value),
            "Проверьте цену и количество.")
    return Decimal(value)


def reply(ok, message, **fields):
    return {"ok": ok, "unknown": False, "message": message, **fields}


def rejected_request(error):
    # The SDK raises on non-2xx HTTP status before it parses OrderResponse.
    # Treat a timeout or server failure as uncertain even if it has a status.
    try:
        from polymarket.errors import RateLimitError, RequestRejectedError
    except ImportError:
        return None
    if isinstance(error, RateLimitError):
        return reply(False, "Polymarket временно ограничил запросы. Повторите позже.")
    if isinstance(error, RequestRejectedError):
        if error.status in (401, 403):
            return reply(False, "Доступ отклонён. Проверьте кошелёк и полномочия подписанта.")
        if error.status in (400, 404, 405, 422):
            return reply(False, f"Polymarket отклонил запрос (HTTP {error.status}). Сверьте заявки и баланс.")
    return None


class MarketTitles:
    """Best-effort Gamma lookups, isolated from the signer's order state."""

    def __init__(self):
        self.titles = {}
        self.retry_after = {}
        self.job = None

    def _fetch(self, client, conditions):
        for start in range(0, len(conditions), 50):
            batch = conditions[start:start + 50]
            try:
                pages = client.list_markets(condition_ids=batch, version=["v1", "v2"], page_size=50)
                for page in pages:
                    for market in page.items:
                        key = str(market.condition_id or "").lower()
                        if key in batch and isinstance(market.question, str) and market.question.strip():
                            self.titles[key] = market.question.strip()
            except Exception:
                # Missing metadata must not make live orders inaccessible.
                continue

    def annotate(self, client, orders):
        if self.job is None or not self.job.is_alive():
            now = monotonic()
            keys = dict.fromkeys(row["condition"].lower() for row in orders)
            missing = [key for key in keys if key and key not in self.titles
                       and self.retry_after.get(key, 0) <= now]
            if missing:
                # Avoid repeating failed lookups on every three-second refresh.
                self.retry_after.update(dict.fromkeys(missing, now + 60))
                self.job = Thread(target=self._fetch, args=(client, missing), daemon=True)
                # Never hold up cancellation for a full Gamma timeout. Slow
                # results will appear on the next open-order refresh.
                with suppress(RuntimeError):
                    self.job.start()
                    self.job.join(0.15)
        titles = self.titles.copy()
        for row in orders:
            row["title"] = titles.get(row["condition"].lower(), "")


class Worker:
    def __init__(self):
        self.client = None
        self.listed = {}
        self.market_titles = MarketTitles()

    def close(self):
        self.listed.clear()
        self.market_titles = MarketTitles()
        if self.client is not None:
            with suppress(Exception):
                self.client.close()
            self.client = None

    def dispatch(self, req):
        op = req.get("op")
        if op in ("connect", "forget"):
            self.close()
            wallet = req.get("wallet")
            require(isinstance(wallet, str) and re.fullmatch(r"0x[0-9a-fA-F]{40}", wallet)
                    and int(wallet, 16), "Проверьте адрес кошелька Polymarket.")
            if op == "forget":
                require(keyring("clear", wallet),
                        "Не удалось удалить ключ. Проверьте системное хранилище паролей.")
                return reply(True, "Сохранённый ключ удалён.", wallet=wallet)
            supplied = req.pop("key", "")
            require(isinstance(supplied, str), "Проверьте формат ключа.")
            key = supplied or keyring("lookup", wallet)
            require(key, "Сохранённый ключ недоступен. Разблокируйте хранилище или введите ключ.")
            key = key.strip().removeprefix("0x")
            require(re.fullmatch(r"[a-fA-F0-9]{64}", key),
                    "Нужен приватный ключ подписанта EVM из 64 шестнадцатеричных цифр.")
            key = "0x" + key
            client = connect_existing(wallet, key)
            try:
                require(str(client.wallet).lower() == wallet.lower(),
                        "Адрес подключённого кошелька не совпал.")
                # The SDK treats an unrelated signer as a potential session key.
                # Require explicit consent for that path before replacing a stored key.
                session_key = client._ctx.signer_type == "SESSION_KEY"
                if supplied:
                    require(session_key == (req.get("sessionKey") is True),
                            "Проверьте адрес кошелька и тип ключа. Для сессионного ключа нужно заранее разрешить торговлю и отметить поле в настройках.")
                closed_only = client.get_closed_only_mode()
                if session_key:
                    # Force a wallet-level authenticated read, including for an empty book.
                    next(iter(client.list_wallet_open_orders(signer_addresses=[str(client.signer)])), None)
            except Exception:
                client.close()
                raise
            self.client = client
            saved = not supplied or bool(keyring("store", wallet, key))
            message = ("Кошелёк подключён. Ключ в системном хранилище." if saved else
                       "Кошелёк подключён. Ключ в памяти до выхода. Сохранить его в системе не удалось.")
            if closed_only:
                message += " На счёте действует режим «только закрытие»."
            return reply(True, message, wallet=str(client.wallet), saved=saved)

        require(self.client is not None, "Сначала подключите кошелёк.")
        asset = req.get("asset")
        if op == "list" and req.get("balanceOnly") is True and not asset:
            # Poll the wallet before a market is selected, without listing
            # orders across all markets or updating the last selected row.
            return reply(True, "", orders=[])
        if op == "list" and req.get("allOrders") is True and asset in (None, ""):
            return self.open_orders()
        require(isinstance(asset, str) and re.fullmatch(r"[0-9]{1,78}", asset),
                "Не удалось определить исход.")
        if op == "list":
            return self.open_orders(asset, req.get("condition"))
        if op == "cancel":
            return self.cancel(asset, req.get("orderId"))
        if op == "place":
            return self.post(self.prepare(asset, req))
        if op == "replace":
            return self.replace(asset, req)
        raise Refused("Неизвестная команда.")

    def collateral_balance(self):
        # A read-only CLOB query. The balance is pUSD in millionths, not
        # spending allowances, total equity or uncommitted buying power.
        try:
            raw = self.client.get_balance_allowance(asset_type="COLLATERAL").balance
            if type(raw) is not int or not 0 <= raw < 1 << 256:
                return ""
            whole, fraction = divmod(raw, 1_000_000)
            digits = f"{fraction:06d}".rstrip("0").ljust(2, "0")
            return f"{whole}.{digits}"
        except Exception:
            # A missing balance must not invalidate authentication or orders.
            return ""

    @staticmethod
    def editable(order):
        return (order.order_type.upper() == "GTC" and order.expires_at is None
                and order.status.upper() == "LIVE" and order.side in ("BUY", "SELL")
                and bool(order.owner) and 0 <= order.size_matched < order.original_size)

    def open_orders(self, asset=None, condition=None):
        self.listed.clear()
        # SDK list_open_orders is scoped to this signer. It requires the
        # condition ID for server-side asset filtering. Always check locally too.
        filters = {"asset_id": asset, "market": condition} if condition else {}
        orders = []
        listed = {}
        for page in self.client.list_open_orders(**filters):
            for o in page.items:
                token = str(o.asset_id)
                if ((asset is not None and token != asset) or
                        str(o.maker_address).lower() != str(self.client.wallet).lower()):
                    continue
                listed[(token, str(o.id))] = o
                row = {"orderId": str(o.id), "side": str(o.side),
                       "editable": self.editable(o),
                       "price": format(o.price, "f"),
                       "size": format(o.original_size, "f"),
                       "matched": format(o.size_matched, "f")}
                if asset is None:
                    row.update(asset=token, condition=str(o.condition_id), outcome=str(o.outcome),
                               orderType=str(o.order_type), createdAt=int(o.created_at.timestamp()))
                orders.append(row)
        if asset is None:
            self.market_titles.annotate(self.client, orders)
        self.listed = listed
        return reply(True, "Список заявок обновлён.", orders=orders)

    def cancel(self, asset, order_id):
        require(isinstance(order_id, str) and (asset, order_id) in self.listed,
                "Обновите список заявок и выберите нужную заявку.")
        del self.listed[asset, order_id]
        try:
            result = self.client.cancel_order(order_id=order_id)
            if order_id in result.canceled and order_id not in result.not_canceled:
                return reply(True, "Заявка отменена.", orderId=order_id)
            if order_id in result.not_canceled and order_id not in result.canceled:
                return reply(False, "Заявка не отменена. Проверьте её состояние на Polymarket.")
        except Exception as error:
            rejection = rejected_request(error)
            if rejection:
                return rejection
        return reply(False, "Результат отмены неизвестен. Сверьте заявки на Polymarket.", unknown=True)

    def prepare(self, asset, req):
        side, post_only = req.get("side"), req.get("postOnly")
        require(side in ("BUY", "SELL") and type(post_only) is bool,
                "Проверьте направление и тип заявки.")
        price, size = quantity(req.get("price")), quantity(req.get("size"))
        require(0 < price < 1 and size > 0 and size % Decimal("0.01") == 0,
                "Цена должна быть между 0 и 100 ¢, количество — с точностью до 0,01 доли.")
        check_region()
        book = self.client.get_order_book(asset_id=asset)
        require(str(book.asset_id) == asset, "Исход в стакане изменился. Откройте его заново.")
        tick, minimum = book.tick_size, book.min_order_size
        require(0 < tick < 1 and tick <= price <= 1 - tick and price % tick == 0,
                "Цена не соответствует текущему шагу стакана.")
        require(size >= minimum, f"Минимальное количество для этого рынка — {minimum:f}.")
        if post_only:
            crosses = (any(price >= x.price for x in book.asks) if side == "BUY"
                       else any(price <= x.price for x in book.bids))
            require(not crosses, "Цена пересекает встречную заявку. Измените цену для Post-only.")

        # Unlike place_limit_order, this pair does not try to grant allowances
        # or re-post when the exchange rejects an order.
        return self.client.create_limit_order(
            asset_id=asset, side=side, price=price, size=size, post_only=post_only)

    def post(self, signed):
        self.listed.clear()
        try:
            result = self.client.post_order(signed)
            if result.ok is False:
                return reply(False, "Polymarket отклонил заявку. Проверьте цену, остаток и разрешения.")
            if result.ok is True and result.order_id:
                status = str(result.status)
                message = {"live": "Заявка выставлена.",
                           "matched": "Заявка исполнена полностью или частично.",
                           "delayed": "Заявка принята с задержкой исполнения."}
                return reply(True, message.get(status, "Заявка принята."),
                             orderId=str(result.order_id), status=status)
        except Exception as error:
            rejection = rejected_request(error)
            if rejection:
                return rejection
        return reply(False, "Результат отправки неизвестен. Проверьте заявки и сделки на Polymarket перед повтором.",
                     unknown=True)

    def same_order(self, current, previous):
        # Both endpoints are scoped to this signer. The owner ID must also
        # match the one on the row shown to the user, including on partial fills.
        return (current.id == previous.id and current.asset_id == previous.asset_id
                and current.owner == previous.owner
                and current.maker_address.lower() == previous.maker_address.lower() == self.client.wallet.lower()
                and current.condition_id == previous.condition_id and current.side == previous.side
                and current.order_type.upper() == "GTC" and current.expires_at is None
                and current.price == previous.price and current.original_size == previous.original_size)

    def prepare_replacement(self, asset, order_id, req):
        previous = self.listed.get((asset, order_id)) if isinstance(order_id, str) else None
        require(previous is not None and self.editable(previous),
                "Обновите список и выберите активную заявку GTC.")
        require(previous.side == req.get("side") and previous.price == quantity(req.get("oldPrice"))
                and previous.original_size == quantity(req.get("oldSize"))
                and previous.size_matched == quantity(req.get("oldMatched")),
                "Параметры исходной заявки изменились. Обновите список.")
        require(self.client.get_closed_only_mode() is False,
                "В режиме «только закрытие» замена недоступна.")
        signed = self.prepare(asset, req)
        # SDK 0.24.0 stores both quantities in millionths. Verify the signed
        # ticket before relinquishing the old queue position.
        shares = quantity(req["size"]) * 1_000_000
        cash = shares * quantity(req["price"])
        expected = (cash, shares) if previous.side == "BUY" else (shares, cash)
        require(signed.token_id == asset and signed.side == previous.side
                and signed.maker.lower() == self.client.wallet.lower()
                and signed.order_type == "GTC" and signed.expiration == 0
                and signed.post_only == req["postOnly"]
                and (signed.maker_amount, signed.taker_amount) == expected,
                "Подписанная заявка отличается от подтверждённой.")
        # Last read before cancel. The order can still fill during cancellation.
        current = self.client.get_order(order_id=order_id)
        require(self.same_order(current, previous) and self.editable(current)
                and current.size_matched == previous.size_matched,
                "Исходная заявка изменилась или уже исполнилась. Обновите список.")
        return previous, signed

    def replace(self, asset, req):
        # There is no atomic edit on the CLOB. Never repost the original or
        # retry any write, even if a response was lost.
        order_id = req.get("orderId")
        try:
            previous, signed = self.prepare_replacement(asset, order_id, req)
        except Refused as exc:
            return reply(False, f"{exc} Отмена не запрошена. Новая заявка не отправлена.")
        except Exception:
            return reply(False, "Проверка или подпись не удалась. Отмена не запрошена. Новая заявка не отправлена.")

        try:
            result = self.cancel(asset, order_id)
        except Exception:
            return reply(False, "Результат отмены неизвестен. Новая заявка не отправлена.",
                         oldOrderId=order_id, unknown=True)
        if not result["ok"]:
            return reply(False, f"Отмена не подтверждена. {result['message']} Новая заявка не отправлена.",
                         oldOrderId=order_id, unknown=result["unknown"])

        try:
            final = self.client.get_order(order_id=order_id)
            if self.same_order(final, previous) and final.status.upper() == "CANCELED":
                if final.size_matched != previous.size_matched:
                    return reply(False, "Остаток прежней заявки отменён. Объём исполнения изменился. "
                                 "Новая заявка не отправлена. Сверьте сделки.", oldOrderId=order_id)
            else:
                raise Refused("Не удалось сверить отмену.")
        except Exception:
            return reply(False, "Получен ответ об отмене, но итоговый статус или исполнения не подтверждены. "
                         "Новая заявка не отправлена. Сверьте сделки.", oldOrderId=order_id, unknown=True)

        try:
            result = self.post(signed)
            if result.get("orderId") == order_id:
                raise Refused("Некорректный номер новой заявки.")
        except Exception:
            result = reply(False, "Результат отправки неизвестен. Сверьте заявки и сделки.", unknown=True)
        result["oldOrderId"] = order_id
        result["message"] = "Прежняя заявка отменена. " + result["message"]
        return result

    def handle(self, line):
        req_id, op = "", None
        try:
            req = json.loads(line)
            require(isinstance(req, dict) and isinstance(req.get("id"), str), "Некорректный запрос.")
            req_id, op = req["id"], req.get("op")
            response = self.dispatch(req)
        except Refused as exc:
            response = reply(False, str(exc))
        except Exception:
            # SDK and OS errors may contain private credentials.
            if op == "connect":
                response = reply(False, "Не удалось подключиться. Проверьте ключ, адрес и соединение.")
            elif op == "place":
                response = reply(False, "Не удалось проверить или подписать заявку. Заявка не отправлена.")
            else:
                response = reply(False, "Не удалось обработать запрос. Проверьте подключение.")
        if self.client is not None and (op == "list" or (op == "connect" and response["ok"])):
            response["balance"] = self.collateral_balance()
        return {"id": req_id, **response}


def _self_test():
    """Offline packaging smoke test. Never opens a keychain or creates a client."""
    try:
        from importlib.metadata import version
        from eth_hash.auto import keccak
        from eth_keys.backends import get_backend
        from polymarket import SecureClient
        methods = ("create", "get_balance_allowance", "get_closed_only_mode", "list_wallet_open_orders",
                   "get_order_book", "list_open_orders", "list_markets", "get_order", "create_limit_order",
                   "post_order", "cancel_order", "close")
        _packaged_tls_context()
        return (version("polymarket-client") == "0.24.0"
                and all(callable(getattr(SecureClient, method, None)) for method in methods)
                and get_backend() is not None and len(keccak(b"")) == 32)
    except Exception:
        return False


def main():
    logging.disable(logging.CRITICAL)
    if sys.stdin is None or sys.stdout is None:
        raise SystemExit(1)  # A PyInstaller windowed build cannot serve the parent process.
    if hasattr(sys.stdin, "reconfigure"):
        sys.stdin.reconfigure(encoding="utf-8", errors="replace")
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    output = sys.stdout
    with open(os.devnull, "w") as silent, redirect_stdout(silent), redirect_stderr(silent):
        if sys.argv[1:] == ["--self-test"]:
            raise SystemExit(0 if _self_test() else 1)
        worker = Worker()
        try:
            for line in sys.stdin:
                response = worker.handle(line)
                del line
                print(json.dumps(response), file=output, flush=True)
        finally:
            worker.close()


if __name__ == "__main__":
    main()
