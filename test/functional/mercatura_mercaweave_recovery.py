#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.
"""Restore warnings and authenticated range rollback, including pre-group backups."""
from pathlib import Path

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class RecoveryTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.wallet_names = [False]
        self.extra_args = [["-mercahashv2height=0", "-mercaweaveheight=0", "-pqp2p=required", "-connect=0"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        node.createwallet("source")
        source = node.get_wallet_rpc("source")
        native = source.getnewaddress()
        password = "public-disposable-recovery-test-password"
        source.encryptwallet(password)
        source.walletpassphrase(password, 120)
        before = Path(self.options.tmpdir) / "before-group.sqlite"
        source.backupwallet(str(before))
        first = source.getnewmercaweaveaddress()
        second = source.getnewmercaweaveaddress()
        after = Path(self.options.tmpdir) / "known-range.sqlite"
        source.backupwallet(str(after))
        later = source.getnewmercaweaveaddress()
        source.walletlock()

        for name, backup, repeated in [("pre-group", before, first), ("known-range", after, later)]:
            result = node.restorewallet(name, str(backup))
            warning = " ".join(result.get("warnings", []))
            assert "MercaWeave" in warning and "repeat previously issued addresses" in warning
            assert "rescan alone cannot discover unknown ranges" in warning
            restored = node.get_wallet_rpc(name)
            assert_equal(restored.getwalletinfo()["unlocked_until"], 0)
            restored.walletpassphrase(password, 120)
            assert restored.getaddressinfo(native)["ismine"]
            if name == "known-range":
                assert all(restored.getaddressinfo(a)["pq_group_authenticated"] for a in [first, second])
            assert not restored.getaddressinfo(repeated)["ismine"]
            restored.rescanblockchain()
            assert not restored.getaddressinfo(repeated)["ismine"]
            assert_equal(restored.getnewmercaweaveaddress(), repeated)
            assert restored.getaddressinfo(repeated)["pq_group_authenticated"]
            restored.walletlock()

        # A wallet without native PQ ownership state has no grouped range to restore.
        node.createwallet("watch", disable_private_keys=True, blank=True)
        watch_backup = Path(self.options.tmpdir) / "watch.sqlite"
        node.get_wallet_rpc("watch").backupwallet(str(watch_backup))
        result = node.restorewallet("restored-watch", str(watch_backup))
        assert not any("MercaWeave" in item for item in result.get("warnings", []))
        assert "before sharing" in source.help("backupwallet")
        assert "unknown ranges" in source.help("restorewallet")
        self.log.info("Restore warnings cover grouped and pre-group native backups; unknown ranges remain undiscovered")


if __name__ == "__main__":
    RecoveryTest(__file__).main()
