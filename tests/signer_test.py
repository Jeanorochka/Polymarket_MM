"""Offline-only checks for the PM Arbitrage SDK worker. No wallet or network needed."""
import ctypes
import io
import json
import logging
from pathlib import Path
import sys
import unittest
from datetime import datetime, timezone
from decimal import Decimal as D
from threading import Event
from types import SimpleNamespace as Obj
from unittest.mock import Mock, call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import signer

WALLET = "0x" + "Ab" * 20
OTHER = "0x" + "Cd" * 20
# The all-zero scalar is invalid on EVM. It is only a placeholder for a fake SDK.
DUMMY = "0x" + "0" * 64
ASSET = "7" * 76


def original(**changes):
    row = dict(side="BUY", price=D("0.52"), original_size=D("6"), size_matched=D("1"),
               id="order1", asset_id=ASSET, maker_address=WALLET, owner="owner1",
               outcome="Yes", created_at=datetime.fromtimestamp(1700000000, timezone.utc),
               order_type="GTC", expires_at=None, status="LIVE", condition_id="condition")
    return Obj(**{**row, **changes})


class WorkerTests(unittest.TestCase):
    def setUp(self):
        # Always use the mocked Secret Service unless a native API is mocked
        # below. This also keeps CI on macOS and Windows out of real keychains.
        self.enterContext(patch.object(signer, "_KEYRING_PLATFORM", "linux"))
        self.worker = signer.Worker()
        self.client = Mock(wallet=WALLET.lower())
        self.client._ctx.signer_type = "OWNER"
        self.client.get_closed_only_mode.return_value = False
        self.client.get_balance_allowance.return_value = Obj(balance=12_345_678, allowances={})
        self.book = Obj(asset_id=ASSET, tick_size=D("0.001"), min_order_size=D("5"),
                        bids=[Obj(price=D("0.540"))], asks=[Obj(price=D("0.544"))])
        self.client.get_order_book.return_value = self.book
        self.client.post_order.return_value = Obj(ok=True, order_id="order1", status="live")
        self.client.cancel_order.return_value = Obj(canceled=("order1",), not_canceled={})
        self.worker.client = self.client
        self.web = self.enterContext(patch.object(signer, "urlopen"))
        self.web.side_effect = lambda *a, **k: io.BytesIO(b'{"blocked": false}')
        self.tool = self.enterContext(patch.object(signer.subprocess, "run"))
        self.tool.return_value = Obj(returncode=0, stdout=DUMMY.encode())
        self.sdk = self.enterContext(patch.object(signer, "connect_existing", return_value=self.client))

    def call(self, op, **args):
        data = {"id": "request", "op": op, **args}
        response = self.worker.handle(json.dumps(data))
        self.assertEqual(response["id"], "request")
        self.assertIsInstance(response["unknown"], bool)
        self.assertNotIn(DUMMY, json.dumps(response))
        return response

    def place(self, **args):
        req = dict(asset=ASSET, side="BUY", price="0.543", size="5.20", postOnly=True)
        return self.call("place", **{**req, **args})

    def test_keyring_separation(self):
        answer = self.call("connect", wallet=WALLET, key=DUMMY)
        self.assertTrue(answer["ok"] and answer["saved"])
        self.sdk.assert_called_once_with(WALLET, DUMMY)
        cmd = self.tool.call_args.args[0]
        self.assertEqual(cmd, ["/usr/bin/secret-tool", "store", "--label=PM Arbitrage · Polymarket",
                               "application", "pmarbitrage", "wallet", WALLET.lower()])
        self.assertEqual(self.tool.call_args.kwargs["input"], DUMMY.encode())
        self.assertTrue(self.call("connect", wallet=WALLET)["saved"])
        self.assertEqual(self.tool.call_args.args[0][1], "lookup")
        self.assertTrue(self.call("forget", wallet=OTHER)["ok"])
        self.assertEqual(self.tool.call_args.args[0],
                         ["/usr/bin/secret-tool", "clear", "application", "pmarbitrage", "wallet", OTHER.lower()])
        self.assertIsNone(self.worker.client)
        self.assertFalse(self.place()["ok"])
        self.web.assert_not_called()

    def test_session_only_on_storage_failure(self):
        self.tool.side_effect = FileNotFoundError()
        answer = self.call("connect", wallet=WALLET, key=DUMMY)
        self.assertTrue(answer["ok"])
        self.assertFalse(answer["saved"])
        self.assertIs(self.worker.client, self.client)
        self.assertFalse(self.call("connect", wallet=WALLET)["ok"])
        self.assertIsNone(self.worker.client)

    def test_windows_credential_manager(self):
        api = Mock()
        self.enterContext(patch.object(ctypes, "WinDLL", return_value=api, create=True))
        self.enterContext(patch.object(signer, "_KEYRING_PLATFORM", "win32"))
        target = "PM Arbitrage/Polymarket/" + WALLET.lower()
        recorded = []

        def write(item, flags):
            entry = item._obj
            recorded.append((entry.Type, entry.Persist, entry.TargetName, entry.UserName, flags,
                             ctypes.string_at(entry.CredentialBlob, entry.CredentialBlobSize)))
            return 1

        api.CredWriteW.side_effect = write
        self.assertTrue(self.call("connect", wallet=WALLET, key=DUMMY)["saved"])
        self.assertEqual(recorded, [(1, 2, target, WALLET.lower(), 0, DUMMY.encode())])
        blob = ctypes.create_string_buffer(DUMMY.encode())
        entry = signer._CredentialW(CredentialBlob=ctypes.addressof(blob), CredentialBlobSize=66)

        def read(name, kind, flags, result):
            result_type = ctypes.POINTER(ctypes.POINTER(signer._CredentialW))
            ctypes.cast(result, result_type)[0] = ctypes.pointer(entry)
            return 1

        api.CredReadW.side_effect = read
        self.assertTrue(self.call("connect", wallet=WALLET)["saved"])
        self.assertEqual(api.CredReadW.call_args.args[:3], (target, 1, 0))
        self.assertEqual(blob.value, b"")
        api.CredFree.assert_called_once()
        entry.CredentialBlobSize = 4096
        self.assertFalse(self.call("connect", wallet=WALLET)["ok"])
        self.assertEqual(api.CredFree.call_count, 2)
        api.CredDeleteW.return_value = 1
        self.assertTrue(self.call("forget", wallet=OTHER)["ok"])
        api.CredDeleteW.assert_called_once_with("PM Arbitrage/Polymarket/" + OTHER.lower(), 1, 0)
        self.tool.assert_not_called()

    def test_macos_keychain(self):
        cf, sec = Mock(), Mock()
        self.enterContext(patch.object(ctypes, "CDLL",
                                      side_effect=lambda path: cf if "CoreFoundation" in path else sec))
        self.enterContext(patch.object(signer, "_KEYRING_PLATFORM", "darwin"))
        self.enterContext(patch.object(signer, "_cf_constant", side_effect=lambda lib, name: name))
        self.enterContext(patch.object(signer, "_cf_callbacks", return_value=1))
        cf.CFDictionaryCreateMutable.side_effect = lambda *a: Obj(fields={})
        cf.CFDictionarySetValue.side_effect = lambda ref, k, v: ref.fields.update({k: v})
        cf.CFStringCreateWithCString.side_effect = lambda _, value, encoding: value.decode()
        cf.CFDataCreate.side_effect = lambda _, value, size: value[:size]
        sec.SecItemUpdate.side_effect = [-25300, 0, -25293]
        sec.SecItemAdd.return_value = 0
        self.assertTrue(self.call("connect", wallet=WALLET, key=DUMMY)["saved"])
        identity = {"kSecClass": "kSecClassGenericPassword", "kSecAttrService": "PM Arbitrage · Polymarket",
                    "kSecAttrAccount": WALLET.lower()}
        self.assertEqual(sec.SecItemAdd.call_args.args[0].fields, {**identity, "kSecValueData": DUMMY.encode()})
        self.assertTrue(self.call("connect", wallet=WALLET, key=DUMMY)["saved"])
        query, changes = sec.SecItemUpdate.call_args.args
        self.assertEqual(query.fields, identity)
        self.assertEqual(changes.fields, {"kSecValueData": DUMMY.encode()})
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY)["saved"])
        sec.SecItemAdd.assert_called_once()
        sec.SecItemDelete.assert_not_called()

        def lookup(query, result):
            result._obj.value = 1234
            return 0

        sec.SecItemCopyMatching.side_effect = lookup
        blob = ctypes.create_string_buffer(DUMMY.encode())
        cf.CFDataGetTypeID.return_value = cf.CFGetTypeID.return_value = 19
        cf.CFDataGetLength.return_value = 66
        cf.CFDataGetBytePtr.return_value = ctypes.addressof(blob)
        self.assertTrue(self.call("connect", wallet=WALLET)["saved"])
        self.assertEqual(sec.SecItemCopyMatching.call_args.args[0].fields,
                         {**identity, "kSecReturnData": "kCFBooleanTrue", "kSecMatchLimit": "kSecMatchLimitOne"})
        cf.CFRelease.assert_any_call(1234)
        sec.SecItemDelete.return_value = 0
        self.assertTrue(self.call("forget", wallet=OTHER)["ok"])
        self.assertEqual(sec.SecItemDelete.call_args.args[0].fields,
                         {**identity, "kSecAttrAccount": OTHER.lower()})
        self.tool.assert_not_called()

    def test_native_keyring_failure_has_no_fallback(self):
        self.enterContext(patch.object(ctypes, "WinDLL", side_effect=OSError(DUMMY), create=True))
        self.enterContext(patch.object(ctypes, "CDLL", side_effect=OSError(DUMMY)))
        for platform in ("win32", "darwin"):
            with patch.object(signer, "_KEYRING_PLATFORM", platform):
                result = self.call("connect", wallet=WALLET, key=DUMMY)
                self.assertTrue(result["ok"])
                self.assertFalse(result["saved"])
                self.assertFalse(self.call("connect", wallet=WALLET)["ok"])
                self.assertFalse(self.call("forget", wallet=WALLET)["ok"])
        self.tool.assert_not_called()

    def test_packaging_check_skips_worker_and_pipes(self):
        self.addCleanup(logging.disable, logging.root.manager.disable)
        self.enterContext(patch.object(sys, "argv", ["worker", "--self-test"]))
        self.enterContext(patch.object(sys, "stdout", io.StringIO()))
        self.enterContext(patch.object(sys, "stderr", io.StringIO()))
        worker = self.enterContext(patch.object(signer, "Worker"))
        for success, code in [(True, 0), (False, 1)]:
            with patch.object(signer, "_self_test", return_value=success), self.assertRaises(SystemExit) as exit:
                signer.main()
            self.assertEqual(exit.exception.code, code)
        self.assertEqual(sys.stdout.getvalue() + sys.stderr.getvalue(), "")
        worker.assert_not_called()
        self.tool.assert_not_called()
        self.web.assert_not_called()
        self.sdk.assert_not_called()

    def test_exact_wallet_balance_without_a_market(self):
        response = self.call("connect", wallet=WALLET, key=DUMMY)
        self.assertEqual(response["balance"], "12.345678")
        self.client.get_balance_allowance.assert_called_once_with(asset_type="COLLATERAL")
        self.client.reset_mock()
        amounts = [(0, "0.00"), (1, "0.000001"), (1_000_000, "1.00"),
                   (12_340_000, "12.34"), (9_007_199_254_740_993, "9007199254.740993"),
                   (-1, ""), (True, ""), (1 << 256, ""), (None, "")]
        for raw, expected in amounts:
            self.client.get_balance_allowance.return_value = Obj(balance=raw, allowances={"x": 99})
            answer = self.call("list", asset="", balanceOnly=True)
            self.assertTrue(answer["ok"])
            self.assertEqual(answer["balance"], expected)
            self.assertEqual(answer["orders"], [])
        self.assertEqual(self.client.method_calls,
                         [call.get_balance_allowance(asset_type="COLLATERAL")] * len(amounts))
        self.web.assert_not_called()

    def test_balance_and_orders_fail_independently(self):
        self.client.get_balance_allowance.side_effect = TimeoutError(DUMMY)
        response = self.call("connect", wallet=WALLET, key=DUMMY)
        self.assertTrue(response["ok"] and response["saved"])
        self.assertEqual(response["balance"], "")
        self.client.list_open_orders.return_value = [Obj(items=[original()])]
        answer = self.call("list", asset=ASSET, condition="condition")
        self.assertTrue(answer["ok"])
        self.assertEqual(answer["balance"], "")
        self.assertEqual(answer["orders"][0]["orderId"], "order1")
        self.assertTrue(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        self.client.get_balance_allowance.side_effect = None
        self.client.list_open_orders.side_effect = TimeoutError(DUMMY)
        answer = self.call("list", asset=ASSET, condition="condition")
        self.assertFalse(answer["ok"])
        self.assertEqual(answer["balance"], "12.345678")
        self.assertIs(self.worker.client, self.client)
        self.assertNotIn("balance", self.call("forget", wallet=WALLET))
        self.assertNotIn("balance", self.call("list", asset="", balanceOnly=True))

    def test_auth_failure_does_not_store_or_echo(self):
        self.sdk.side_effect = ValueError(DUMMY)
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY)["ok"])
        self.sdk.side_effect = None
        self.client.wallet = OTHER
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY)["ok"])
        self.assertFalse(self.call("connect", wallet="", key=DUMMY)["ok"])
        self.tool.assert_not_called()

    def test_no_deployment(self):
        class FakeSecure:
            @classmethod
            def create(cls, **kwargs):
                cls()._deploy_default_deposit_wallet()

        with patch.dict(sys.modules, {"polymarket": Obj(SecureClient=FakeSecure)}):
            with self.assertRaises(signer.Refused):
                actual_connect(WALLET, DUMMY)

    def test_explicit_session_key_and_authenticated_reads(self):
        self.client._ctx.signer_type = "SESSION_KEY"
        self.client.signer = OTHER
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY)["ok"])
        self.client.get_closed_only_mode.side_effect = TimeoutError()
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY, sessionKey=True)["ok"])
        self.client.get_closed_only_mode.side_effect = None
        self.client.list_wallet_open_orders.side_effect = PermissionError()
        self.assertFalse(self.call("connect", wallet=WALLET, key=DUMMY, sessionKey=True)["ok"])
        self.tool.assert_not_called()
        self.client.list_wallet_open_orders.side_effect = None
        self.client.list_wallet_open_orders.return_value = iter(())
        self.assertTrue(self.call("connect", wallet=WALLET, key=DUMMY, sessionKey=True)["saved"])
        self.client.list_wallet_open_orders.assert_called_with(signer_addresses=[OTHER])
        self.assertEqual(self.tool.call_args.args[0][1], "store")

    def test_limit_order(self):
        answer = self.place()
        self.assertEqual((answer["orderId"], answer["status"]), ("order1", "live"))
        self.client.create_limit_order.assert_called_once_with(
            asset_id=ASSET, side="BUY", price=D("0.543"), size=D("5.20"), post_only=True)
        self.client.post_order.assert_called_once_with(self.client.create_limit_order.return_value)
        self.client.place_limit_order.assert_not_called()
        self.assertTrue(self.place(side="SELL", price="0.535", postOnly=False)["ok"])
        self.assertEqual(self.client.get_order_book.call_count, 2)

    def test_preflight(self):
        for invalid in [dict(side="LONG"), dict(price="0.5431"), dict(price="0.544"),
                        dict(price="1"), dict(price="nan"), dict(size="4.99"), dict(size="5.001"),
                        dict(postOnly="true"), dict(side="SELL", price="0.540"), dict(asset="123")]:
            answer = self.place(**invalid)
            self.assertFalse(answer["ok"] or answer["unknown"], invalid)
        self.client.create_limit_order.assert_not_called()
        self.client.post_order.assert_not_called()

    def test_geoblock_fails_closed(self):
        self.web.side_effect = [io.BytesIO(b'{"blocked":true}'), io.BytesIO(b'{"blocked":0}'), TimeoutError()]
        for _ in range(3):
            self.assertFalse(self.place()["ok"])
        self.client.get_order_book.assert_not_called()
        self.client.post_order.assert_not_called()

    def test_frozen_tls_uses_bundle_and_fails_closed(self):
        self.enterContext(patch.object(sys, "frozen", True, create=True))
        tls = self.enterContext(patch.object(signer, "_packaged_tls_context"))
        signer.check_region()
        self.assertIs(self.web.call_args.kwargs["context"], tls.return_value)
        tls.side_effect = OSError(DUMMY)
        self.assertFalse(self.place()["ok"])
        self.web.assert_called_once()
        self.client.post_order.assert_not_called()

    def test_uncertain_submission_not_retried(self):
        self.client.post_order.side_effect = TimeoutError(DUMMY)
        self.assertTrue(self.place()["unknown"])
        self.client.post_order.assert_called_once()
        self.client.post_order.side_effect = None
        self.client.post_order.return_value = Obj(ok=False, message=DUMMY)
        rejected = self.place()
        self.assertFalse(rejected["unknown"] or rejected["ok"])

    def test_http_rejection_vs_unknown(self):
        class Rejected(Exception):
            def __init__(self, status):
                self.status = status
                super().__init__(DUMMY)

        class RateLimit(Exception):
            pass

        errors = Obj(RequestRejectedError=Rejected, RateLimitError=RateLimit)
        with patch.dict(sys.modules, {"polymarket.errors": errors}):
            for error in [Rejected(400), Rejected(403), RateLimit(DUMMY)]:
                self.client.post_order.side_effect = error
                response = self.place()
                self.assertFalse(response["ok"] or response["unknown"])
            for status in (408, 500, 503):
                self.client.post_order.side_effect = Rejected(status)
                self.assertTrue(self.place()["unknown"])

    def test_listing_and_single_cancellation(self):
        active = original()
        self.client.list_open_orders.return_value = [
            Obj(items=[Obj(asset_id="123"), Obj(asset_id=ASSET, maker_address=OTHER)]),
            Obj(items=[active]),
        ]
        rows = self.call("list", asset=ASSET, condition="condition")["orders"]
        self.assertEqual(rows, [dict(orderId="order1", price="0.52", side="BUY", size="6",
                                     matched="1", editable=True)])
        self.client.list_open_orders.assert_called_once_with(asset_id=ASSET, market="condition")
        self.client.list_markets.assert_not_called()
        self.assertFalse(self.call("cancel", asset="123", orderId="order1")["ok"])
        self.assertFalse(self.call("cancel", asset=ASSET, orderId="wrong")["ok"])
        self.assertTrue(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        self.assertFalse(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        self.client.cancel_order.assert_called_once_with(order_id="order1")
        self.call("list", asset=ASSET)
        self.client.cancel_order.side_effect = TimeoutError(DUMMY)
        self.assertTrue(self.call("cancel", asset=ASSET, orderId="order1")["unknown"])
        self.web.assert_not_called()

    def test_all_orders_signer_scope_and_cached_market_titles(self):
        self.client.list_open_orders.return_value = [
            Obj(items=[original(), original(maker_address=OTHER, condition_id="foreign", id="foreign")]),
            Obj(items=[original(asset_id="123", id="order2", outcome="No"),
                       original(asset_id="456", id="order3", condition_id="second", order_type="GTD")]),
        ]
        self.client.list_markets.return_value = [
            Obj(items=[Obj(condition_id="second", question="Second market?")]),
            Obj(items=[Obj(condition_id="CONDITION", question="First market?")]),
        ]
        answer = self.call("list", allOrders=True)
        self.assertTrue(answer["ok"], answer)
        self.assertEqual(answer["balance"], "12.345678")
        rows = answer["orders"]
        self.assertEqual(len(rows), 3)
        self.assertEqual(rows[0], dict(orderId="order1", price="0.52", side="BUY", size="6",
                                       matched="1", editable=True, asset=ASSET, condition="condition",
                                       outcome="Yes", title="First market?", orderType="GTC",
                                       createdAt=1700000000))
        self.assertEqual((rows[1]["asset"], rows[1]["outcome"], rows[1]["title"]),
                         ("123", "No", "First market?"))
        self.assertEqual((rows[2]["orderType"], rows[2]["editable"], rows[2]["title"]),
                         ("GTD", False, "Second market?"))
        self.client.list_open_orders.assert_called_once_with()
        self.client.list_wallet_open_orders.assert_not_called()
        self.assertEqual(self.call("list", allOrders=True, asset="")["orders"], rows)
        self.client.list_markets.assert_called_once_with(
            condition_ids=["condition", "second"], version=["v1", "v2"], page_size=50)
        self.assertFalse(self.call("cancel", asset=ASSET, orderId="foreign")["ok"])
        self.assertFalse(self.call("cancel", asset="123", orderId="order1")["ok"])
        self.assertFalse(self.replace(asset="123")["ok"])
        self.client.cancel_order.assert_not_called()
        self.assertTrue(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        self.client.cancel_order.assert_called_once_with(order_id="order1")
        self.assertFalse(self.call("cancel", asset=ASSET, orderId="order1")["ok"])

    def test_all_orders_metadata_batches_fail_independently(self):
        orders = [original(asset_id=str(i), id=f"o{i}", condition_id=f"c{i}") for i in range(1, 52)]
        self.client.list_open_orders.return_value = [Obj(items=orders)]
        self.client.list_markets.side_effect = [
            TimeoutError(DUMMY),
            [Obj(items=[Obj(condition_id="c51", question="Market 51?")])],
        ]
        rows = self.call("list", allOrders=True)["orders"]
        self.assertEqual(len(rows), len(orders))
        self.assertEqual((rows[0]["title"], rows[-1]["title"]), ("", "Market 51?"))
        batches = [request.kwargs["condition_ids"] for request in self.client.list_markets.call_args_list]
        self.assertEqual(batches, [[order.condition_id for order in orders[:50]], ["c51"]])

    def test_all_orders_without_titles_and_failed_refresh(self):
        self.client.list_open_orders.return_value = [Obj(items=[original()])]
        self.client.list_markets.side_effect = TimeoutError(DUMMY)
        with patch.object(signer, "monotonic", return_value=100):
            for _ in range(2):
                answer = self.call("list", allOrders=True)
                self.assertTrue(answer["ok"], answer)
                self.assertEqual(answer["orders"][0]["title"], "")
            self.client.list_markets.assert_called_once()
        self.client.list_markets.side_effect = None
        self.client.list_markets.return_value = [Obj(items=[Obj(condition_id="condition", question="Back?")])]
        with patch.object(signer, "monotonic", return_value=161):
            self.assertEqual(self.call("list", allOrders=True)["orders"][0]["title"], "Back?")
        self.client.list_open_orders.side_effect = TimeoutError(DUMMY)
        self.assertFalse(self.call("list", allOrders=True)["ok"])
        self.assertFalse(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        self.client.cancel_order.assert_not_called()

    def test_all_orders_slow_metadata_does_not_block_cancel(self):
        released = Event()
        self.addCleanup(released.set)

        def delayed(**filters):
            released.wait(2)
            return [Obj(items=[Obj(condition_id="condition", question="Ready?")])]

        self.client.list_open_orders.return_value = [Obj(items=[original()])]
        self.client.list_markets.side_effect = delayed
        self.assertEqual(self.call("list", allOrders=True)["orders"][0]["title"], "")
        self.assertTrue(self.call("cancel", asset=ASSET, orderId="order1")["ok"])
        released.set()
        self.worker.market_titles.job.join(2)
        self.client.list_open_orders.return_value = [Obj(items=[original(id="order2")])]
        self.assertEqual(self.call("list", allOrders=True)["orders"][0]["title"], "Ready?")
        self.client.list_markets.assert_called_once()

    def test_all_orders_replacement_keeps_original_checks(self):
        self.list_original()
        self.client.list_markets.return_value = []
        self.client.list_open_orders.return_value = [Obj(items=[original(), original(asset_id="123", id="other")])]
        self.assertTrue(self.call("list", allOrders=True)["ok"])
        self.assertFalse(self.replace(asset="123")["ok"])
        self.assertFalse(self.replace(oldMatched="0")["ok"])
        self.client.cancel_order.assert_not_called()
        self.assertTrue(self.replace()["ok"])
        self.client.cancel_order.assert_called_once_with(order_id="order1")
        self.client.post_order.assert_called_once()

    def list_original(self, side="BUY", **changes):
        order = original(side=side, **changes)
        self.client.list_open_orders.return_value = [Obj(items=[order])]
        row = self.call("list", asset=ASSET, condition="condition")["orders"][0]
        self.client.get_order.side_effect = [original(side=side), original(side=side, status="CANCELED")]
        self.client.post_order.return_value = Obj(ok=True, order_id="order2", status="live")
        # 5.2 new shares at $0.543 each, in SDK base units.
        maker, taker = (2_823_600, 5_200_000) if side == "BUY" else (5_200_000, 2_823_600)
        self.client.create_limit_order.return_value = Obj(
            token_id=ASSET, maker=WALLET, order_type="GTC", expiration=0,
            side=side, post_only=True, maker_amount=maker, taker_amount=taker)
        return row

    def replace(self, **args):
        request = dict(asset=ASSET, side="BUY", orderId="order1", price="0.543", size="5.20",
                       oldPrice="0.5200", oldSize="6", oldMatched="1", postOnly=True)
        return self.call("replace", **{**request, **args})

    def test_replace_signed_before_cancel_and_confirmed_before_post(self):
        for side in ("BUY", "SELL"):
            self.list_original(side=side)
            self.client.reset_mock()
            answer = self.replace(side=side)
            self.assertTrue(answer["ok"], answer)
            self.assertEqual((answer["oldOrderId"], answer["orderId"]), ("order1", "order2"))
            self.assertEqual(self.client.method_calls, [
                call.get_closed_only_mode(),
                call.get_order_book(asset_id=ASSET),
                call.create_limit_order(asset_id=ASSET, side=side, price=D("0.543"),
                                        size=D("5.20"), post_only=True),
                call.get_order(order_id="order1"),
                call.cancel_order(order_id="order1"),
                call.get_order(order_id="order1"),
                call.post_order(self.client.create_limit_order.return_value)])
            self.assertFalse(self.replace(side=side)["ok"])
            self.client.post_order.assert_called_once()

    def test_replace_preflight_rejects_bad_original_or_new_ticket(self):
        self.assertFalse(self.replace()["ok"])
        for changes in (dict(status="DELAYED"), dict(order_type="GTD"),
                        dict(size_matched=D("6")), dict(expires_at="future")):
            self.assertFalse(self.list_original(**changes)["editable"])
            self.assertFalse(self.replace()["ok"])
        self.list_original()
        for changes in (dict(orderId="order2"), dict(oldPrice="0.6"), dict(oldSize="8"),
                        dict(oldMatched="0"), dict(side="SELL"), dict(asset="33"),
                        dict(price="0.5431"), dict(size="4"), dict(price="0.6")):
            self.assertFalse(self.replace(**changes)["ok"])
        self.client.get_closed_only_mode.return_value = True
        self.assertFalse(self.replace()["ok"])
        self.client.get_closed_only_mode.return_value = False
        self.client.create_limit_order.return_value.maker_amount += 1
        self.assertFalse(self.replace()["ok"])
        self.client.create_limit_order.side_effect = ValueError(DUMMY)
        self.assertFalse(self.replace()["ok"])
        self.client.cancel_order.assert_not_called()
        self.client.post_order.assert_not_called()

    def test_replace_rechecks_original_immediately_before_cancel(self):
        for changed in [original(size_matched=D("1.01")), original(price=D("0.51")),
                        original(original_size=D("7")), original(order_type="GTD"),
                        original(side="SELL"), original(id="other"), original(asset_id="22"),
                        original(owner="other"), original(maker_address=OTHER),
                        original(status="MATCHED"), TimeoutError(DUMMY)]:
            self.list_original()
            self.client.get_order.side_effect = [changed]
            response = self.replace()
            self.assertFalse(response["ok"] or response["unknown"])
        self.client.cancel_order.assert_not_called()
        self.client.post_order.assert_not_called()

    def test_replace_halts_on_failed_or_uncertain_cancel(self):
        for result, unknown in [(Obj(canceled=(), not_canceled={"order1": "filled"}), False),
                                (Obj(canceled=("other",), not_canceled={}), True),
                                (Obj(canceled=("order1",), not_canceled={"order1": "conflict"}), True),
                                (TimeoutError(DUMMY), True)]:
            self.list_original()
            self.client.cancel_order.side_effect = [result]
            response = self.replace()
            self.assertFalse(response["ok"])
            self.assertEqual(response["unknown"], unknown)
            self.assertIn("не отправлена", response["message"])
        self.client.post_order.assert_not_called()

    def test_replace_halts_on_fill_race_or_unconfirmed_terminal_state(self):
        for final, unknown in [(original(status="CANCELED", size_matched=D("2")), False),
                               (original(status="CANCELED", maker_address=OTHER), True),
                               (original(status="CANCELED", owner="other"), True),
                               (original(status="LIVE"), True),
                               (original(status="MATCHED"), True),
                               (original(status="CANCELED_MARKET_RESOLVED"), True),
                               (TimeoutError(DUMMY), True)]:
            self.list_original()
            self.client.get_order.side_effect = [original(), final]
            response = self.replace()
            self.assertFalse(response["ok"])
            self.assertEqual(response["unknown"], unknown)
            self.assertIn("не отправлена", response["message"])
        self.client.post_order.assert_not_called()

    def test_replace_failed_post_does_not_restore_or_resubmit(self):
        for post_result, unknown in [(Obj(ok=False, message=DUMMY), False), (TimeoutError(DUMMY), True)]:
            self.list_original()
            self.client.reset_mock()
            self.client.post_order.side_effect = [post_result]
            response = self.replace()
            self.assertFalse(response["ok"])
            self.assertEqual(response["unknown"], unknown)
            self.assertIn("Прежняя заявка отменена", response["message"])
            self.assertFalse(self.replace()["ok"])
            self.client.cancel_order.assert_called_once_with(order_id="order1")
            self.client.post_order.assert_called_once()

    def test_pipe_shutdown(self):
        data = json.dumps(dict(id="one", op="connect", wallet=WALLET, key=DUMMY))
        transmitted = io.StringIO()
        previous = logging.root.manager.disable
        self.addCleanup(logging.disable, previous)
        with patch.object(sys, "stdin", io.StringIO(data + "\nmalformed\n")), patch.object(sys, "stdout", transmitted):
            signer.main()
        rows = [json.loads(row) for row in transmitted.getvalue().splitlines()]
        self.assertEqual(len(rows), 2)
        self.assertNotIn(DUMMY, transmitted.getvalue())
        self.assertEqual(rows[0]["id"], "one")
        self.assertTrue(rows[0]["ok"])
        self.assertFalse(rows[1]["ok"])
        self.client.close.assert_called_once()

    def test_pipe_overrides_local_codepage(self):
        self.addCleanup(logging.disable, logging.root.manager.disable)
        data = json.dumps(dict(id="тест", op="list"), ensure_ascii=False).encode("utf-8")
        with io.TextIOWrapper(io.BytesIO(data + b"\n"), encoding="ascii") as incoming, \
                io.TextIOWrapper(io.BytesIO(), encoding="ascii") as outgoing, \
                patch.object(sys, "stdin", incoming), patch.object(sys, "stdout", outgoing):
            signer.main()
            self.assertEqual(incoming.encoding, "utf-8")
            self.assertEqual(outgoing.encoding, "utf-8")
            self.assertEqual(json.loads(outgoing.buffer.getvalue())["id"], "тест")


actual_connect = signer.connect_existing
if __name__ == "__main__":
    unittest.main()
