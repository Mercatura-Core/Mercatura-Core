#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.
"""Real V2/Weave regtest custody: independent signers, hostile PSBTs and recovery.

Evidence is public transactions and classifications only. Backups and all wallet
material stay in the disposable test directory, never the evidence directory.
"""

from contextlib import closing
from decimal import Decimal
import base64
import hashlib
import json
from pathlib import Path
import shutil
import sqlite3
import time

from mercatura_mercaweave import MercaWeaveTest
from test_framework.address import address_to_scriptpubkey
from test_framework.authproxy import JSONRPCException
from test_framework.messages import COIN, CTxOut, ser_string, tx_from_hex
from test_framework.psbt import (
    PSBT,
    PSBT_GLOBAL_UNSIGNED_TX,
    PSBT_GLOBAL_VERSION,
    PSBT_IN_WITNESS_UTXO,
    PSBT_IN_NON_WITNESS_UTXO,
    PSBT_IN_SIGHASH_TYPE,
)
from test_framework.segwit_addr import encode_segwit_address
from test_framework.util import (
    assert_equal,
    assert_raises_rpc_error,
    initialize_datadir,
    append_config,
)

GROUP = b"\xfc\x0aMercaWeave"
NATIVE = b"\xfc\x09Mercatura"
PASS = "phase4-disposable-public-test-passphrase"


class CustodyTest(MercaWeaveTest):
    def set_test_params(self):
        self.num_nodes = 3
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.wallet_names = [False] * 3
        self.rpc_timeout = 240
        self.extra_args = [
            [
                "-mercahashv2height=0",
                "-mercaweaveheight=0",
                "-pqp2p=required",
                "-connect=0",
                "-keypool=5",
                "-unsafesqlitesync=0",
            ]
            for _ in range(3)
        ]
        self.results = []

    def add_options(self, parser):
        parser.add_argument("--artifact-dir", type=Path)

    def setup_network(self):
        self.setup_nodes()
        self.connect_nodes(0, 1)
        self.connect_nodes(1, 2)

    def sync_all(self, nodes=None):
        # Unlike the activation-boundary parent test, all three nodes share one chain.
        super(MercaWeaveTest, self).sync_all(
            nodes=self.nodes if nodes is None else nodes
        )

    def record(self, name, status="PASS", **details):
        self.results.append(dict(name=name, status=status, **details))
        directory = (
            self.options.artifact_dir
            or Path(self.options.tmpdir) / "custody-public-evidence"
        )
        directory.mkdir(parents=True, exist_ok=True)
        (directory / "results.json").write_text(
            json.dumps(self.results, indent=2, default=str) + "\n"
        )
        self.log.info("%s: %s", status, name)

    def reject(self, name, call, *args):
        started = time.monotonic()
        try:
            result = call(*args)
        except JSONRPCException as e:
            self.record(
                name, error=e.error, seconds=round(time.monotonic() - started, 4)
            )
            return
        assert (
            isinstance(result, dict)
            and result.get("complete") is False
            and "hex" not in result
        ), (name, result)
        # Incomplete may retain already verified signatures, but never extract a transaction.
        self.record(
            name,
            complete=False,
            extracted=False,
            seconds=round(time.monotonic() - started, 4),
        )

    def coin(self, wallet, address):
        return next(c for c in wallet.listunspent() if c.get("address") == address)

    @staticmethod
    def point(coin):
        return dict(txid=coin["txid"], vout=coin["vout"])

    def measure(self, name, raw, coins, funded=None):
        tx = self.nodes[0].decoderawtransaction(raw)
        size = len(bytes.fromhex(raw))
        fee = sum((c["amount"] for c in coins), Decimal(0)) - sum(
            (o["value"] for o in tx["vout"]), Decimal(0)
        )
        assert_equal(tx["size"], size)
        assert_equal(tx["vsize"], size)
        # BIP141 weight remains a separate legacy transaction-limit diagnostic.
        # Mercatura's fee/capacity bytes and RPC vsize do not use its discount.
        stripped = len(tx_from_hex(raw).serialize_without_witness())
        assert_equal(tx["weight"], 3 * stripped + size)
        if funded:
            assert_equal(fee, funded["fee"])
            assert_equal(fee, Decimal((size + 999) // 1000) / COIN)
        self.record(
            name,
            txid=tx["txid"],
            raw_transaction=raw,
            bytes=size,
            vsize=tx["vsize"],
            weight=tx["weight"],
            fee_MCA=fee,
            wallet_fee_estimate_MCA=funded["fee"] if funded else None,
            fee_base_units=fee * COIN,
            input_count=len(tx["vin"]),
            output_count=len(tx["vout"]),
            spent_outputs=[
                {k: c[k] for k in ["txid", "vout", "amount", "scriptPubKey"]}
                for c in coins
            ],
            witness_stack_lengths=[
                len(w.scriptWitness.stack) for w in tx_from_hex(raw).wit.vtxinwit
            ],
        )
        return tx

    def funding(self, wallet, points, outputs, **options):
        opts = dict(add_inputs=False, fee_rate=Decimal("0.001"))
        opts.update(options)
        return wallet.walletcreatefundedpsbt(points, outputs, 0, opts)

    def run_test(self):
        node, relay, cold = self.nodes
        for peer, name in zip(self.nodes, ("alice", "bob", "miner")):
            peer.createwallet(name, load_on_startup=True)
        alice, bob, miner = (
            peer.get_wallet_rpc(name)
            for peer, name in zip(self.nodes, ("alice", "bob", "miner"))
        )
        reward = alice.getnewaddress()
        other_reward = miner.getnewaddress()
        self.mine(105, reward)
        for peer in self.nodes:
            peers = peer.getpeerinfo()
            assert peers and all(
                p["pq_encrypted"]
                and p["pq_authenticated"]
                and p["transport_protocol_type"] == "pq-v1"
                for p in peers
            )
        self.record(
            "three-real-V2-genesis-nodes-with-mandatory-PQ",
            genesis=node.getblockhash(0),
            height=105,
            pow="real CPU MercaHash V2",
            authorization="real native ML-DSA-65",
            public_connections=0,
        )

        # Real owned deposits; two groups interleaved plus two independent native inputs.
        ag = [alice.getnewmercaweaveaddress("alice-group") for _ in range(2)]
        bg = [bob.getnewmercaweaveaddress("bob-group") for _ in range(2)]
        av, bv = alice.getnewaddress(), bob.getnewaddress()
        deposits = {a: Decimal("4") for a in ag + bg}
        deposits.update({av: Decimal("2"), bv: Decimal("2")})
        deposit_id = alice.sendmany("", deposits)
        self.mine(1, reward)
        selected = [
            self.coin(w, a)
            for w, a in [
                (alice, ag[0]),
                (bob, bg[0]),
                (alice, ag[1]),
                (bob, bg[1]),
                (alice, av),
                (bob, bv),
            ]
        ]
        points = [self.point(c) for c in selected]
        recipient1, recipient2 = miner.getnewaddress(), miner.getnewmercaweaveaddress()
        blank = PSBT.from_base64(
            node.createpsbt(
                points, {recipient1: Decimal("9.50"), recipient2: Decimal("10")}
            )
        )
        for i, c in enumerate(selected):
            blank.i[i].map[PSBT_IN_WITNESS_UTXO] = CTxOut(
                int(c["amount"] * COIN), bytes.fromhex(c["scriptPubKey"])
            ).serialize()
        for i, (w, a) in enumerate(
            [(alice, ag[0]), (bob, bg[0]), (alice, ag[1]), (bob, bg[1])]
        ):
            public = w.getaddressinfo(a)
            blank.i[i].map[GROUP + b"\x01"] = bytes.fromhex(public["pq_address_nonce"])
            blank.i[i].map[GROUP + (b"\x03" if i < 2 else b"\x02")] = (
                bytes.fromhex(public["pq_group_public_key"])
                if i < 2
                else (i - 2).to_bytes(4, "little")
            )
        for i, w in [(4, alice), (5, bob)]:
            one = node.createpsbt([points[i]], {recipient1: Decimal("1.90")})
            updater = PSBT.from_base64(
                w.walletprocesspsbt(one, False, "DEFAULT", False, False)["psbt"]
            )
            assert NATIVE + b"\x01" not in updater.i[0].map
            public = PSBT.from_base64(
                w.walletprocesspsbt(one, True, "DEFAULT", False, False)["psbt"]
            )
            blank.i[i].map[NATIVE + b"\x01"] = public.i[0].map[NATIVE + b"\x01"]
        self.record(
            "foreign-native-v2-public-key-updater",
            status="UNSUPPORTED",
            reason="sign=False does not export the native public key. Coordinator test obtains only the public key from a separate unbroadcast, owner-signed single-input PSBT; that signature is not reused.",
        )
        # Compatible opaque fields at every map location must survive real RPC merge.
        blank.g.map[b"\x80custody"] = b"public-coordinator-v1"
        blank.i[0].map[b"\xfc\x04demo\x01"] = b"public-input"
        blank.o[0].map[b"\x80output"] = b"public-output"
        unsigned = blank.to_base64()
        left = alice.walletprocesspsbt(unsigned, True, "DEFAULT", False, False)
        right = bob.walletprocesspsbt(unsigned, True, "DEFAULT", False, False)
        assert not left["complete"] and not right["complete"]
        for partial, owned in [(left, {0, 4}), (right, {1, 5})]:
            p = PSBT.from_base64(partial["psbt"])
            signed = {
                i
                for i, m in enumerate(p.i)
                if GROUP + b"\x04" in m.map or NATIVE + b"\x02" in m.map
            }
            assert_equal(signed, owned)
            for i in range(6):
                for k, v in blank.i[i].map.items():
                    assert_equal(p.i[i].map[k], v)
            self.reject(
                "partial-cannot-extract-" + str(sorted(owned)),
                node.finalizepsbt,
                partial["psbt"],
            )
        repeated = alice.walletprocesspsbt(unsigned, True, "DEFAULT", False, False)
        assert (
            PSBT.from_base64(repeated["psbt"]).i[0].map[GROUP + b"\x04"]
            != PSBT.from_base64(left["psbt"]).i[0].map[GROUP + b"\x04"]
        )
        self.reject(
            "distinct-valid-randomized-signature-records-conflict",
            node.combinepsbt,
            [left["psbt"], repeated["psbt"]],
        )
        combined = node.combinepsbt([left["psbt"], right["psbt"]])
        merged = PSBT.from_base64(combined)
        assert_equal(merged.g.map[b"\x80custody"], b"public-coordinator-v1")
        assert_equal(merged.i[0].map[b"\xfc\x04demo\x01"], b"public-input")
        assert_equal(merged.o[0].map[b"\x80output"], b"public-output")
        final = node.finalizepsbt(combined)
        assert final["complete"]
        assert_equal(node.combinepsbt([combined, combined]), combined)
        self.record(
            "mixed-six-input-two-owner-PSBT-v0-combine",
            deposit_txid=deposit_id,
            alice_signature_inputs=[0, 4],
            bob_signature_inputs=[1, 5],
            follower_references={2: 0, 3: 1},
            independent_group_signatures=2,
            independent_native_signatures=2,
            compatible_proprietary_fields_preserved=True,
            identical_duplicates="idempotent",
            unsigned_psbt=unsigned,
            alice_partial=left["psbt"],
            bob_partial=right["psbt"],
            combined_psbt=combined,
        )

        # Adversarial PSBTs stay unbroadcast; every available signature must remain valid.
        def mutated(name, source, change, signer=None):
            p = PSBT.from_base64(source)
            change(p)
            self.reject(name, signer or node.finalizepsbt, p.to_base64())

        def process(p):
            return alice.walletprocesspsbt(p, True, "DEFAULT", False, False)

        def amount(p):
            c = selected[0]
            p.i[0].map[PSBT_IN_WITNESS_UTXO] = CTxOut(
                int(c["amount"] * COIN) + 1, bytes.fromhex(c["scriptPubKey"])
            ).serialize()

        mutated("wrong-live-prevout-amount", unsigned, amount, process)
        mutated(
            "wrong-live-prevout-script",
            unsigned,
            lambda p: p.i[0].map.__setitem__(
                PSBT_IN_WITNESS_UTXO, blank.i[1].map[PSBT_IN_WITNESS_UTXO]
            ),
            process,
        )
        mutated(
            "missing-prevout-coordinator",
            unsigned,
            lambda p: p.i[0].map.pop(PSBT_IN_WITNESS_UTXO),
        )
        mutated(
            "inconsistent-full-previous-transaction",
            unsigned,
            lambda p: p.i[0].map.__setitem__(
                PSBT_IN_NON_WITNESS_UTXO, tx_from_hex(final["hex"]).serialize()
            ),
            process,
        )
        for subtype in [1, 3, 4]:
            mutated(
                "corrupt-group-field-" + str(subtype),
                combined,
                lambda p, s=subtype: p.i[0].map.__setitem__(
                    GROUP + bytes([s]),
                    bytes([p.i[0].map[GROUP + bytes([s])][0] ^ 1])
                    + p.i[0].map[GROUP + bytes([s])][1:],
                ),
            )
        mutated(
            "missing-group-role", combined, lambda p: p.i[2].map.pop(GROUP + b"\x02")
        )
        mutated(
            "self-follower-role",
            combined,
            lambda p: p.i[2].map.__setitem__(
                GROUP + b"\x02", (2).to_bytes(4, "little")
            ),
        )
        mutated(
            "contradictory-anchor-and-follower",
            combined,
            lambda p: p.i[0].map.__setitem__(
                GROUP + b"\x02", (0).to_bytes(4, "little")
            ),
        )
        mutated(
            "duplicate-group-anchor",
            combined,
            lambda p: (
                p.i[2].map.pop(GROUP + b"\x02"),
                p.i[2].map.__setitem__(GROUP + b"\x03", p.i[0].map[GROUP + b"\x03"]),
            ),
        )
        mutated(
            "cross-key-signature-substitution",
            combined,
            lambda p: p.i[1].map.__setitem__(
                GROUP + b"\x04", p.i[0].map[GROUP + b"\x04"]
            ),
        )
        mutated(
            "native-signature-substitution",
            combined,
            lambda p: p.i[5].map.__setitem__(
                NATIVE + b"\x02", p.i[4].map[NATIVE + b"\x02"]
            ),
        )
        mutated(
            "unsupported-SIGHASH-ALL-field",
            unsigned,
            lambda p: p.i[0].map.__setitem__(
                PSBT_IN_SIGHASH_TYPE, (1).to_bytes(4, "little")
            ),
            process,
        )
        self.reject(
            "unsupported-SIGHASH-ALL-RPC",
            alice.walletprocesspsbt,
            unsigned,
            True,
            "ALL",
            False,
            False,
        )
        mutated(
            "unsupported-PSBT-version-2",
            unsigned,
            lambda p: p.g.map.__setitem__(
                PSBT_GLOBAL_VERSION, (2).to_bytes(4, "little")
            ),
        )
        mutated(
            "unknown-group-proprietary-subtype",
            unsigned,
            lambda p: p.i[0].map.__setitem__(GROUP + b"\x05", b"x"),
        )

        def body(p):
            tx = tx_from_hex(p.g.map[PSBT_GLOBAL_UNSIGNED_TX].hex())
            tx.vout[0].nValue -= 1
            p.g.map[PSBT_GLOBAL_UNSIGNED_TX] = tx.serialize_without_witness()

        mutated("changed-body-after-partial-signing", left["psbt"], body, process)

        def reorder(p):
            tx = tx_from_hex(p.g.map[0].hex())
            tx.vin.reverse()
            p.i.reverse()
            p.g.map[0] = tx.serialize_without_witness()

        mutated("reordered-input-roles-after-signing", combined, reorder)
        for location in ["global", "input", "output"]:
            p = PSBT.from_base64(right["psbt"])
            m = {"global": p.g, "input": p.i[0], "output": p.o[0]}[location]
            key = {
                "global": b"\x80custody",
                "input": b"\xfc\x04demo\x01",
                "output": b"\x80output",
            }[location]
            m.map[key] = b"conflicting"
            self.reject(
                "conflicting-" + location + "-opaque-field",
                node.combinepsbt,
                [left["psbt"], p.to_base64()],
            )
        # Exact duplicate raw key bypasses Python's unique-key map, testing native parser.
        raw = blank.serialize()
        offset = 5 + len(blank.g.serialize())
        duplicate = (
            raw[:offset]
            + ser_string(GROUP + b"\x01")
            + ser_string(blank.i[0].map[GROUP + b"\x01"])
            + raw[offset:]
        )
        self.reject(
            "duplicate-raw-proprietary-key",
            node.finalizepsbt,
            base64.b64encode(duplicate).decode(),
        )

        # Exercise coordinator limits with bounded payloads, one request at a time.
        for size in [4096, 4097]:
            p = PSBT.from_base64(combined)
            p.g.map[b"\x80" + b"k" * (size - 1)] = b"x"
            result = lambda: node.finalizepsbt(p.to_base64())
            if size == 4096:
                assert result()["complete"]
                self.record("opaque-key-4096-byte-boundary")
            else:
                self.reject("opaque-key-4097-rejected", result)
        for size in [4 * 1024 * 1024, 4 * 1024 * 1024 + 1]:
            p = PSBT.from_base64(combined)
            p.g.map[b"\x80large"] = b"x" * size
            if size == 4 * 1024 * 1024:
                assert node.finalizepsbt(p.to_base64())["complete"]
                self.record("opaque-value-4MiB-boundary")
            else:
                self.reject(
                    "opaque-value-over-4MiB-rejected", node.finalizepsbt, p.to_base64()
                )
        for count in [256, 257]:
            p = PSBT.from_base64(combined)
            p.g.map = {0: p.g.map[0]}
            for i in range(count):
                p.g.map[b"\x80" + i.to_bytes(2, "little")] = b"x"
            if count == 256:
                assert node.finalizepsbt(p.to_base64())["complete"]
                self.record("opaque-map-256-fields-boundary")
            else:
                self.reject(
                    "opaque-map-257-fields-rejected", node.finalizepsbt, p.to_base64()
                )
        p = PSBT.from_base64(combined)
        for i in range(4):
            p.g.map[b"\x80large" + bytes([i])] = b"x" * (4 * 1024 * 1024)
        self.reject(
            "serialized-PSBT-over-16MiB-rejected", node.finalizepsbt, p.to_base64()
        )
        mutated(
            "future-witness-v4-coordinator-fails-closed",
            combined,
            lambda p: p.i[0].map.__setitem__(
                PSBT_IN_WITNESS_UTXO,
                CTxOut(4 * COIN, bytes([0x54, 0x20]) + bytes(32)).serialize(),
            ),
        )
        self.record(
            "4096-input-and-32768-total-field-limits",
            status="NOT TESTED",
            reason="No large transaction construction or allocation-stress campaign; bounded per-map/value/key/serialized limits exercised with real PSBTs",
        )

        # Wrong-genesis commitment is an actual funded output, not a fake UTXO snapshot.
        public = alice.getaddressinfo(ag[0])
        tag = hashlib.sha256(b"Mercatura/PQGroupKey/v1").digest()
        wrong = bytes.fromhex(node.getblockhash(0))[::-1]
        wrong = bytes([wrong[0] ^ 1]) + wrong[1:]
        program = hashlib.sha256(
            tag
            + tag
            + wrong
            + bytes.fromhex(public["pq_group_public_key"])
            + bytes.fromhex(public["pq_address_nonce"])
        ).digest()
        foreign = encode_segwit_address("mcrt", 3, program)
        reserve = next(
            c
            for c in alice.listunspent()
            if c.get("address") == reward and self.point(c) not in points
        )
        foreign_fund = self.funding(
            alice, [self.point(reserve)], {foreign: Decimal("1")}
        )
        foreign_raw, _ = self.finish(alice, foreign_fund["psbt"])
        node.sendrawtransaction(foreign_raw)
        self.mine(1, reward)
        foreign_coin = next(
            dict(txid=t["txid"], vout=t["vout"], amount=t["amount"])
            for t in alice.listtransactions("*", 100)
            if t.get("address") == foreign and t["category"] == "send"
        )
        p = PSBT.from_base64(
            node.createpsbt([self.point(foreign_coin)], {recipient1: Decimal("0.90")})
        )
        p.i[0].map[PSBT_IN_WITNESS_UTXO] = CTxOut(
            COIN, address_to_scriptpubkey(foreign)
        ).serialize()
        p.i[0].map[GROUP + b"\x01"] = bytes.fromhex(public["pq_address_nonce"])
        p.i[0].map[GROUP + b"\x03"] = bytes.fromhex(public["pq_group_public_key"])
        assert not alice.getaddressinfo(foreign)["ismine"]
        self.reject(
            "funded-wrong-genesis-commitment-no-ownership-or-signature",
            process,
            p.to_base64(),
        )

        raw = final["hex"]
        self.measure("two-owner-mixed-batched-withdrawal", raw, selected)
        for peer in self.nodes:
            admission = peer.testmempoolaccept([raw])[0]
            assert admission["allowed"], admission
        txid = node.sendrawtransaction(raw)
        self.sync_all()
        assert all(txid in peer.getrawmempool() for peer in self.nodes)
        self.mine(1, reward)
        assert all(
            txid in peer.getblock(peer.getbestblockhash())["tx"] for peer in self.nodes
        )
        self.reject("confirmed-spent-inputs-refuse-new-signing", process, unsigned)
        # Stateless coordinator authenticates snapshots, not live UTXO membership.
        assert node.finalizepsbt(combined)["complete"]
        assert not node.testmempoolaccept([raw])[0]["allowed"]
        self.record(
            "stateless-finalizer-versus-live-wallet-and-admission",
            finalizer_complete_for_old_snapshot=True,
            wallet_signer_rejected_spent=True,
            mempool_rejected_spent=True,
        )

        # Refill separate deposits for equal-shape group/native consolidation comparisons.
        av2 = alice.getnewaddress()
        alice.sendmany(
            "",
            {
                ag[0]: Decimal("3"),
                ag[1]: Decimal("3"),
                av: Decimal("3"),
                av2: Decimal("3"),
            },
        )
        self.mine(1, reward)
        grouped = [self.coin(alice, a) for a in ag]
        native = [self.coin(alice, a) for a in [av, av2]]
        self.reject(
            "change-type-mercaweave-option-rejected",
            alice.walletcreatefundedpsbt,
            [self.point(c) for c in grouped],
            {recipient1: Decimal("1")},
            0,
            {
                "add_inputs": False,
                "fee_rate": Decimal("0.001"),
                "change_type": "mercaweave",
            },
        )
        self.record(
            "automatic-mercaweave-change-type-option",
            status="UNSUPPORTED",
            reason="change_type accepts inherited output type enum. Supported grouped change uses explicit changeAddress from getrawchangeaddress(mercaweave).",
        )
        sizes = []
        for name, coins in [
            ("grouped-consolidation", grouped),
            ("native-comparison", native),
        ]:
            funded = self.funding(
                alice,
                [self.point(c) for c in coins],
                {recipient1: Decimal("1"), recipient2: Decimal("1")},
                changeAddress=alice.getrawchangeaddress("mercaweave"),
            )
            signed, _ = self.finish(alice, funded["psbt"])
            decoded = self.measure(name, signed, coins, funded)
            sizes.append(decoded["size"])
            change = decoded["vout"][funded["changepos"]]["scriptPubKey"]["address"]
            assert alice.getaddressinfo(change)["ismine"]
            assert_equal(alice.getaddressinfo(change)["witness_version"], 3)
            if name == "grouped-consolidation":
                consolidate_id = node.sendrawtransaction(signed)
                self.sync_all()
                # RBF is qualified as supported: a future regression must fail,
                # rather than be reclassified as an absent capability.
                replacement = alice.bumpfee(
                    consolidate_id, {"fee_rate": Decimal("0.003")}
                )
                assert replacement["fee"] > replacement["origfee"]
                self.sync_all()
                assert all(
                    replacement["txid"] in n.getrawmempool()
                    and consolidate_id not in n.getrawmempool()
                    for n in self.nodes
                )
                replacement_raw = alice.gettransaction(replacement["txid"])["hex"]
                self.measure("grouped-RBF-replacement", replacement_raw, coins)
                self.record(
                    "native-grouped-bumpfee", old_txid=consolidate_id, **replacement
                )
                self.mine(1, reward)
        assert sizes[0] < sizes[1]
        self.record(
            "equal-shape-group-savings",
            grouped_bytes=sizes[0],
            native_bytes=sizes[1],
            saved_bytes=sizes[1] - sizes[0],
        )
        self.reject(
            "insufficient-funds",
            alice.walletcreatefundedpsbt,
            [],
            {recipient1: Decimal("1000000000")},
            0,
            {"fee_rate": Decimal("0.001")},
        )
        # Re-signing already spent inputs is independently rejected above; get a fresh zero-fee spend.
        fresh = (
            self.coin(alice, ag[0])
            if any(c.get("address") == ag[0] for c in alice.listunspent())
            else next(c for c in alice.listunspent() if c.get("address") == reward)
        )
        zero = node.createpsbt([self.point(fresh)], {recipient1: fresh["amount"]})
        signed_zero = alice.walletprocesspsbt(zero)
        assert signed_zero["complete"]
        zero_raw = node.finalizepsbt(signed_zero["psbt"])["hex"]
        admission = node.testmempoolaccept([zero_raw])[0]
        assert not admission["allowed"]
        assert_equal(admission["reject-reason"], "min relay fee not met")
        self.record(
            "zero-fee-admission-rejection", reason=admission.get("reject-reason")
        )

        self.recovery(alice, reward, recipient1)
        self.reorg(reward, other_reward, recipient1)
        self.record(
            "external-hardware-signer-and-descriptor-only-group-recovery",
            status="UNSUPPORTED",
            reason="Grouped ownership requires native authenticated seed/range records; no grouped external-signer or descriptor-only recovery interface implemented",
        )
        self.record(
            "PSBT-v2-and-alternate-sighashes",
            status="UNSUPPORTED",
            reason="Executable rejection above; supported native coordinator is PSBT v0 and fixed DEFAULT sighash",
        )
        for peer in self.nodes:
            assert peer.verifychain(4, 0)
        assert all(n.getbestblockhash() == node.getbestblockhash() for n in self.nodes)
        self.record(
            "final-three-node-validation",
            height=node.getblockcount(),
            tip=node.getbestblockhash(),
            same_tip=all(
                n.getbestblockhash() == node.getbestblockhash() for n in self.nodes
            ),
        )

    def wait_for_recovery(self, wallet):
        def complete():
            info = wallet.getwalletinfo()
            assert_equal(info["pq_group_catchup_error"], "")
            # Idle gaps between bounded scans do not imply recovery is complete.
            return not info["pq_group_catchup_pending"] and info["scanning"] is False

        self.wait_until(complete)

    def recovery(self, alice, reward, recipient):
        node, relay, cold = self.nodes
        node.createwallet("vault", load_on_startup=True)
        vault = node.get_wallet_rpc("vault")
        v2 = vault.getnewaddress()
        known = [vault.getnewmercaweaveaddress() for _ in range(2)]
        vault.encryptwallet(PASS)
        assert_raises_rpc_error(
            -14, "passphrase", vault.walletpassphrase, "wrong-test-password", 30
        )
        vault.walletpassphrase(PASS, 600)
        early = Path(self.options.tmpdir) / "vault-stale.sqlite"
        vault.backupwallet(str(early))
        late = vault.getnewmercaweaveaddress()
        alice.sendmany(
            "",
            {
                v2: Decimal("2"),
                known[0]: Decimal("3"),
                known[1]: Decimal("4"),
                late: Decimal("5"),
            },
        )
        self.mine(1, reward)
        current = Path(self.options.tmpdir) / "vault-current.sqlite"
        expected = vault.getbalance()
        assert_equal(expected, Decimal("14"))
        coins = [self.coin(vault, a) for a in [v2, *known]]
        funded = self.funding(
            vault, [self.point(c) for c in coins], {recipient: Decimal("1")}
        )
        vault.backupwallet(str(current))
        vault.walletlock()
        self.reject(
            "encrypted-locked-wallet-cannot-sign",
            vault.walletprocesspsbt,
            funded["psbt"],
        )
        vault.walletpassphrase(PASS, 600)
        signed, _ = self.finish(vault, funded["psbt"])
        assert node.testmempoolaccept([signed])[0]["allowed"]
        vault.walletlock()
        self.restart_node(0)
        self.connect_nodes(0, 1)
        self.sync_all()
        vault = node.get_wallet_rpc("vault")
        alice = node.get_wallet_rpc("alice")
        assert_equal(vault.getwalletinfo()["unlocked_until"], 0)
        self.wait_for_recovery(vault)
        cold_info = vault.getaddressinfo(known[0])
        assert cold_info["pq_group_authenticated"]
        assert not cold_info["pq_group_authentication_pending"]
        assert cold_info["ismine"] and cold_info["solvable"]
        foreign_info = vault.getaddressinfo(recipient)
        assert not foreign_info["ismine"] and not foreign_info["solvable"]
        foreign_group = vault.getaddressinfo(alice.getnewmercaweaveaddress())
        assert not foreign_group["pq_group_authentication_pending"]
        assert not foreign_group["pq_group_authenticated"]
        assert not foreign_group["ismine"] and not foreign_group["solvable"]
        assert vault.getaddressinfo(v2)["ismine"]
        assert vault.getaddressinfo(v2)["solvable"]
        assert_equal({c["address"] for c in vault.listunspent(0, 9999999, known)}, set(known))
        assert_equal(vault.getbalance(), expected)
        assert_raises_rpc_error(-14, "passphrase", vault.walletpassphrase, "wrong-test-password", 30)
        assert_equal({c["address"] for c in vault.listunspent(0, 9999999, known)}, set(known))
        self.reject("cold-locked-monitoring-does-not-authorize-spending", vault.walletprocesspsbt, funded["psbt"])
        vault.walletpassphrase(PASS, 600)
        assert_equal({c["address"] for c in vault.listunspent()}, {v2, *known, late})
        for address in [*known, late]:
            info = vault.getaddressinfo(address)
            assert info["ismine"] and info["solvable"] and info["pq_group_authenticated"]
            assert not info["pq_group_authentication_pending"]
        # Fund and sign using previously owned grouped inputs, without a rescan.
        grouped = [self.coin(vault, a) for a in known]
        unlocked_funding = self.funding(vault, [self.point(c) for c in grouped], {recipient: Decimal("1")})
        unlocked_signed, _ = self.finish(vault, unlocked_funding["psbt"])
        assert node.testmempoolaccept([unlocked_signed])[0]["allowed"]
        assert_equal(vault.getbalance(), expected)
        vault.walletlock()
        assert vault.getaddressinfo(known[0])["pq_group_authenticated"]
        self.record(
            "encrypted-cold-restart-unlock-without-rescan-relock",
            balance=expected,
            cold_group_authenticated_without_unlock=True,
            public_ownership_retained_after_authentication=True,
        )
        # Reinitialize only this test's own node-2 datadir, retaining the old
        # disposable directory in the fixture for diagnosis. Recovery starts
        # with an empty wallet inventory and a genuinely fresh chain database.
        self.stop_node(2)
        shutil.move(
            str(cold.datadir_path),
            str(Path(self.options.tmpdir) / "archived-node2-before-recovery"),
        )
        initialize_datadir(self.options.tmpdir, 2, self.chain)
        append_config(cold.datadir_path, ["bind=127.0.0.1"])
        self.start_node(2)
        assert_equal(cold.listwallets(), [])
        self.record(
            "fresh-third-node-recovery-initialization",
            initial_height=cold.getblockcount(),
            wallet_inventory_empty=True,
        )
        self.connect_nodes(1, 2)
        self.sync_all()
        cold.restorewallet("restored", str(current))
        restored = cold.get_wallet_rpc("restored")
        assert_equal(restored.getwalletinfo()["unlocked_until"], 0)
        self.reject(
            "restored-cold-locked-wallet-cannot-sign",
            restored.walletprocesspsbt,
            funded["psbt"],
        )
        restored.walletpassphrase(PASS, 600)
        self.wait_for_recovery(restored)
        assert_equal(restored.getbalance(), expected)
        assert all(restored.getaddressinfo(a)["ismine"] for a in [v2, *known, late])
        assert all(
            restored.getaddressinfo(a)["pq_group_authenticated"] for a in [*known, late]
        )
        assert_equal(
            restored.getaddressinfo(restored.getnewmercaweaveaddress())[
                "pq_address_index"
            ],
            3,
        )
        recovered, _ = self.finish(restored, funded["psbt"])
        assert cold.testmempoolaccept([recovered])[0]["allowed"]
        recovered_id = cold.sendrawtransaction(recovered)
        self.sync_all()
        self.mine(1, reward)
        self.record(
            "encrypted-backup-restored-on-independent-node-and-real-spend",
            balance_before=expected,
            txid=recovered_id,
            known_v2_v3_ranges_recovered=True,
        )
        cold.restorewallet("stale", str(early))
        stale = cold.get_wallet_rpc("stale")
        stale.walletpassphrase(PASS, 600)
        self.wait_for_recovery(stale)
        stale.rescanblockchain()
        assert not stale.getaddressinfo(late)["ismine"]
        before = stale.getbalance()
        assert not any(c.get("address") == late for c in stale.listunspent())
        replay = stale.getnewmercaweaveaddress()
        assert_equal(replay, late)
        stale.rescanblockchain()
        assert_equal(stale.getbalance(), before + Decimal("5"))
        self.record(
            "stale-backup-issued-range-boundary",
            unknown_later_address_unowned_before_reissue=True,
            next_issuance_repeats_missing_address=True,
            recovered_after_explicit_reissuance_MCA=Decimal("5"),
            warning="Valid database rollback is not detected. Preserve up-to-date authenticated issued-range records and external issuance journal.",
        )
        # Alter only a copied disposable encrypted backup's public authentication MAC.
        corrupt = Path(self.options.tmpdir) / "vault-corrupt.sqlite"
        shutil.copy2(current, corrupt)
        with closing(sqlite3.connect(corrupt)) as db, db:
            rows = [
                (k, v)
                for k, v in db.execute("SELECT key,value FROM main")
                if b"mercaturapqgrouprecords" in k
            ]
            assert_equal(len(rows), 1)
            k, value = rows[0]
            value = value[:-1] + bytes([value[-1] ^ 1])
            db.execute("UPDATE main SET value=? WHERE key=?", (value, k))
        try:
            cold.restorewallet("corrupt", str(corrupt))
        except JSONRPCException as e:
            self.record(
                "corrupt-authenticated-range-metadata-rejected",
                stage="load",
                error=e.error,
            )
        else:
            bad = cold.get_wallet_rpc("corrupt")
            assert not bad.getaddressinfo(known[0]).get("pq_group_authenticated", False)
            self.reject("corrupt-range-cannot-unlock", bad.walletpassphrase, PASS, 600)
            assert_equal(bad.getwalletinfo()["unlocked_until"], 0)
            info = bad.getaddressinfo(known[0])
            assert info["pq_group_authentication_pending"]
            assert not info["ismine"] and not info["solvable"]
            assert not bad.listunspent(0, 9999999, known)
            self.reject(
                "corrupt-range-cannot-sign", bad.walletprocesspsbt, funded["psbt"]
            )
            self.record(
                "corrupt-authenticated-range-metadata-rejected",
                stage="unlock",
                ownership_authenticated=False,
            )
        self.record(
            "seed-only-grouped-recovery",
            status="UNSUPPORTED",
            reason="No native seed-only grouped range discovery/import RPC. Tests never export or handle wallet seeds. Full encrypted wallet plus authenticated issued ranges is required.",
        )

    def reorg(self, reward, other_reward, recipient):
        node, relay, validator = self.nodes
        alice = node.get_wallet_rpc("alice")
        group = alice.getnewmercaweaveaddress()
        alice.sendtoaddress(group, Decimal("4"))
        self.mine(1, reward)
        coin = self.coin(alice, group)
        funded = self.funding(alice, [self.point(coin)], {recipient: Decimal("1")})
        raw, _ = self.finish(alice, funded["psbt"])
        txid = node.sendrawtransaction(raw)
        self.sync_all()
        # A preconfirmation tip invalidation must preserve/revalidate the live spend.
        tip = node.getbestblockhash()
        for peer in self.nodes:
            peer.invalidateblock(tip)
        for peer in self.nodes:
            peer.reconsiderblock(tip)
        self.sync_all()
        assert all(txid in peer.getrawmempool() for peer in self.nodes)
        self.record("preconfirmation-tip-reorg-revalidation", txid=txid)
        height = node.getblockcount()
        self.disconnect_nodes(1, 2)
        self.generatetoaddress(node, 1, reward, sync_fun=self.no_op)
        self.sync_blocks(self.nodes[:2])
        confirmed = node.getbestblockhash()
        assert txid in node.getblock(confirmed)["tx"]
        validator.prioritisetransaction(txid, 0, -100000000)
        self.generatetoaddress(validator, 2, other_reward, sync_fun=self.no_op)
        assert all(
            txid not in validator.getblock(validator.getblockhash(h))["tx"]
            for h in [height + 1, height + 2]
        )
        self.connect_nodes(1, 2)
        self.sync_all()
        assert_equal(alice.gettransaction(txid)["confirmations"], 0)
        assert all(txid in peer.getrawmempool() for peer in self.nodes)
        validator.prioritisetransaction(txid, 0, 100000000)
        self.generatetoaddress(validator, 1, other_reward)
        assert all(
            txid in peer.getblock(peer.getbestblockhash())["tx"] for peer in self.nodes
        )
        self.reject(
            "post-reorg-reconfirmation-stale-PSBT",
            alice.walletprocesspsbt,
            funded["psbt"],
        )
        expected = alice.getbalance()
        self.restart_node(0)
        self.connect_nodes(0, 1)
        self.sync_all()
        alice = node.get_wallet_rpc("alice")
        alice.rescanblockchain()
        assert_equal(alice.getbalance(), expected)
        assert alice.getaddressinfo(group)["pq_group_authenticated"]
        self.record(
            "competing-chain-reorg-reconfirmation-and-restart-rescan",
            txid=txid,
            disconnected_block=confirmed,
            confirmed_balance=expected,
        )


if __name__ == "__main__":
    CustodyTest(__file__).main()
