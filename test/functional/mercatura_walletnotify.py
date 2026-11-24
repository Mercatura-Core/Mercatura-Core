#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Native PQ wallet notifications, adapted from Bitcoin Core PR #36048."""

import platform
from pathlib import Path

from test_framework.pq_lab_proxy import run_owned_test
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class WalletNotifyTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.wallet_names = []

    def setup_network(self):
        self.notify_dir = Path(self.options.tmpdir) / 'walletnotify'
        self.notify_dir.mkdir()
        self.windows = platform.system() == 'Windows'
        output = '%s' if self.windows else '%w_%s'
        self.extra_args = [[
            '-fallbackfee=0.01',
            f'-walletnotify=echo %h_%b > {self.notify_dir / output}',
        ]]
        super().setup_network()

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def expect_notification(self, wallet_name, txid, height, blockhash):
        filename = txid if self.windows else f'{wallet_name}_{txid}'
        path = self.notify_dir / filename
        self.wait_until(lambda: path.exists() and path.stat().st_size > 0)
        assert_equal(path.read_text().strip(), f'{height}_{blockhash}')

    def run_test(self):
        node = self.nodes[0]
        node.createwallet('sender')
        sender = node.get_wallet_rpc('sender')
        mining_address = sender.getnewaddress()
        for _ in range(10):
            self.generatetoaddress(node, 10, mining_address)
        self.generatetoaddress(node, 1, mining_address)

        # Windows does not substitute %w: exercise its supported txid/height/hash
        # notifications. The utility regression is platform-independent.
        names = ['receiver'] if self.windows else [
            # Upstream malicious-wallet-name case; only a harmless marker echo.
            "$'$'; echo Pwned > walletnotify_injected; #",
            "literal $&$`$1$$ backslash\\ and quote'",
        ]
        # TestNode starts the daemon with the test's temporary directory as cwd.
        marker = Path(self.options.tmpdir) / 'walletnotify_injected'
        assert not marker.exists()
        for name in names:
            self.log.info('Checking literal wallet notification replacement')
            wallet_name = node.createwallet(name)['name']
            receiver = node.get_wallet_rpc(wallet_name)
            txid = sender.sendtoaddress(receiver.getnewaddress(), 1)
            filename = txid if self.windows else f'{wallet_name}_{txid}'
            path = self.notify_dir / filename
            self.wait_until(lambda: marker.exists() or (path.exists() and path.stat().st_size > 0))
            assert not marker.exists()
            self.expect_notification(wallet_name, txid, -1, 'unconfirmed')
            blockhash = self.generatetoaddress(node, 1, mining_address)[0]
            self.wait_until(lambda: receiver.gettransaction(txid)['confirmations'] == 1)
            self.wait_until(lambda: path.read_text().strip() == f'{node.getblockcount()}_{blockhash}')
            self.expect_notification(wallet_name, txid, node.getblockcount(), blockhash)
            assert not marker.exists()
            node.unloadwallet(wallet_name)

        self.stop_node(0)
        assert not marker.exists()


if __name__ == '__main__':
    run_owned_test(WalletNotifyTest(__file__))
