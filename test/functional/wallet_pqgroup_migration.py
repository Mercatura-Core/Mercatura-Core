#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.

"""SQLite grouped migration, authenticated rollback recovery and restart safety."""

from contextlib import closing
from pathlib import Path
import shutil
import sqlite3
import struct
import subprocess
import sys

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_raises_rpc_error


class PQGroupMigrationTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.wallet_names = [False]
        self.extra_args = [["-mercaweaveheight=0"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def records(self, name):
        with closing(sqlite3.connect(self.nodes[0].wallets_path / name / "wallet.dat")) as db:
            return dict(db.execute("SELECT key, value FROM main"))

    @staticmethod
    def key(records, name):
        return next(key for key in records if key[1:] == name.encode())

    def run_test(self):
        node = self.nodes[0]
        node.createwallet("legacy")
        wallet = node.get_wallet_rpc("legacy")
        first = wallet.getnewaddress("first", "mercaweave")
        node.unloadwallet("legacy")
        initial = self.records("legacy")
        monitor_key = self.key(initial, "mercaturapqgroupmonitoring")
        locator_key = next(key for key in initial if b"mercaturapqkeylocator" in key)
        state_key = self.key(initial, "mercaturapqstate")
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("DELETE FROM main WHERE key IN (?, ?)", (monitor_key, locator_key))
            state = bytearray(initial[state_key])
            state[-4:] = bytes(4)
            db.execute("UPDATE main SET value=? WHERE key=?", (state, state_key))
        legacy = self.records("legacy")

        self.log.info("The inherited cross-chain boundary rejects loading before migration writes")
        best_key = self.key(legacy, "bestblock_nomerkle")
        foreign_locator = struct.pack("<i", 70016) + b"\x01" + bytes([1]) * 32
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("UPDATE main SET value=? WHERE key=?", (foreign_locator, best_key))
        foreign = self.records("legacy")
        assert_raises_rpc_error(-4, "Wallet files should not be reused across chains", node.loadwallet, "legacy")
        assert self.records("legacy") == foreign
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("UPDATE main SET value=? WHERE key=?", (legacy[best_key], best_key))

        self.log.info("A process exit during an uncommitted migration restores the exact logical database")
        script = """
import os, sqlite3, sys
c = sqlite3.connect(sys.argv[1])
c.execute('BEGIN IMMEDIATE')
c.execute('INSERT INTO main VALUES (?, ?)', (bytes.fromhex(sys.argv[2]), b'incomplete'))
os._exit(0)
"""
        subprocess.run([sys.executable, "-c", script, str(node.wallets_path / "legacy" / "wallet.dat"), monitor_key.hex()], check=True)
        assert self.records("legacy") == legacy

        node.loadwallet("legacy")
        assert wallet.getaddressinfo(first)["ismine"]
        node.unloadwallet("legacy")
        migrated = self.records("legacy")
        assert monitor_key in migrated
        node.loadwallet("legacy")
        node.unloadwallet("legacy")
        assert self.records("legacy") == migrated

        self.log.info("A valid historical prefix authorizes append-only rollback recovery")
        certificate = migrated[monitor_key]
        node.loadwallet("legacy")
        second = wallet.getnewaddress("second", "mercaweave")
        node.unloadwallet("legacy")
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("UPDATE main SET value=? WHERE key=?", (certificate, monitor_key))
        node.loadwallet("legacy")
        assert wallet.getaddressinfo(first)["ismine"]
        assert wallet.getaddressinfo(second)["ismine"]
        backup = Path(self.options.tmpdir) / "recovered-wallet.dat"
        wallet.backupwallet(str(backup))
        node.unloadwallet("legacy")
        recovered = self.records("legacy")
        assert recovered[monitor_key] != certificate
        node.restorewallet("restored", str(backup))
        assert node.get_wallet_rpc("restored").getaddressinfo(second)["ismine"]
        node.unloadwallet("restored")

        self.log.info("Rollback recovery discovers receipts older than the previous catch-up cursor")
        node.createwallet("funding")
        funding = node.get_wallet_rpc("funding")
        mining = funding.getnewaddress()
        for _ in range(11):
            self.generatetoaddress(node, 10, mining)
        node.loadwallet("legacy")
        incoming = funding.sendtoaddress(second, 2)
        self.generatetoaddress(node, 2, mining)
        self.wait_until(lambda: wallet.gettransaction(incoming)["confirmations"] == 2)
        node.unloadwallet("legacy")
        cursor_name = b"mercaturapqgroupcatchup"
        cursor_key = bytes([len(cursor_name)]) + cursor_name
        old_cursor = struct.pack("<i", 70016) + b"\x01" + bytes.fromhex(node.getbestblockhash())[::-1]
        tx_key = b"\x02tx" + bytes.fromhex(incoming)[::-1]
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("DELETE FROM main WHERE key=?", (tx_key,))
            db.execute("UPDATE main SET value=? WHERE key=?", (certificate, monitor_key))
            db.execute("INSERT OR REPLACE INTO main VALUES (?, ?)", (cursor_key, old_cursor))
        node.loadwallet("legacy")
        self.wait_until(lambda: not wallet.getwalletinfo()["pq_group_catchup_pending"])
        assert wallet.gettransaction(incoming)["confirmations"] == 2
        node.unloadwallet("legacy")
        recovered = self.records("legacy")

        self.log.info("Recoverable transaction records retain ordinary authenticated rescan behavior")
        recovery_path = node.wallets_path / "tx-recovery"
        recovery_path.mkdir()
        shutil.copy2(node.wallets_path / "legacy" / "wallet.dat", recovery_path / "wallet.dat")
        misplaced_key = bytearray(tx_key)
        misplaced_key[-1] ^= 1
        with closing(sqlite3.connect(recovery_path / "wallet.dat")) as db, db:
            value = db.execute("SELECT value FROM main WHERE key=?", (tx_key,)).fetchone()[0]
            db.execute("DELETE FROM main WHERE key IN (?, ?)", (tx_key, monitor_key))
            db.execute("INSERT INTO main VALUES (?, ?)", (misplaced_key, value))
        result = node.loadwallet("tx-recovery")
        assert result["warnings"]
        transaction_recovery = node.get_wallet_rpc("tx-recovery")
        self.wait_until(lambda: not transaction_recovery.getwalletinfo()["pq_group_catchup_pending"])
        assert transaction_recovery.getaddressinfo(second)["ismine"]
        assert transaction_recovery.gettransaction(incoming)["confirmations"] == 2
        outgoing = transaction_recovery.sendtoaddress(mining, 0.5)
        self.generatetoaddress(node, 1, mining)
        assert transaction_recovery.gettransaction(outgoing)["confirmations"] == 1
        node.unloadwallet("tx-recovery")
        assert monitor_key in self.records("tx-recovery")

        self.log.info("Damaged certificates fail closed without rewriting logical records")
        damaged = bytearray(recovered[monitor_key])
        damaged[-1] ^= 1
        with closing(sqlite3.connect(node.wallets_path / "legacy" / "wallet.dat")) as db, db:
            db.execute("UPDATE main SET value=? WHERE key=?", (damaged, monitor_key))
        before = self.records("legacy")
        for _ in range(2):
            assert_raises_rpc_error(-4, "Wallet corrupted", node.loadwallet, "legacy")
            assert self.records("legacy") == before
        self.restart_node(0)
        assert_raises_rpc_error(-4, "Wallet corrupted", self.nodes[0].loadwallet, "legacy")
        assert self.records("legacy") == before


if __name__ == "__main__":
    PQGroupMigrationTest(__file__).main()
