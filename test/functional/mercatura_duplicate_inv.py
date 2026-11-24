#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Bounded duplicate INV regression, adapted from Bitcoin Core PR #35878."""

from contextlib import ExitStack

from test_framework.messages import (
    CInv, COutPoint, CTransaction, CTxIn, CTxInWitness, CTxOut,
    MSG_BLOCK, MSG_TX, MSG_WITNESS_TX, MSG_WTX, msg_inv, msg_tx,
)
from test_framework.p2p import P2PInterface, p2p_lock
from test_framework.pq_lab_proxy import run_owned_test
from test_framework.pq_test_peer import PQP2PBridge
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class InvPeer(P2PInterface):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.requests = []

    def on_getdata(self, message):
        self.requests.extend(message.inv)


class DuplicateInvTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = False
        self.extra_args = [['-pqp2p=required', '-debug=net', '-debug=txpackages']]

    def setup_network(self):
        self.setup_nodes()

    def connect_peer(self, wtxidrelay=True):
        node = self.nodes[0]
        bridge = self.bridges.enter_context(PQP2PBridge(self, node, 'regtest'))
        peer = InvPeer(wtxidrelay=wtxidrelay)
        connect = peer.peer_connect(dstaddr='127.0.0.1', dstport=bridge.port, net='regtest',
                                    timeout_factor=self.options.timeout_factor,
                                    supports_v2_p2p=False, send_version=True)
        peer.on_connection_send_msg.nVersion = node.getnetworkinfo()['protocolversion']
        connect()
        node.p2ps.append(peer)
        peer.wait_until(lambda: peer.is_connected, check_connected=False)
        peer.wait_for_verack()
        peer.sync_with_ping()
        assert all(p['pq_encrypted'] and p['pq_authenticated'] for p in node.getpeerinfo())
        return peer

    def send_invs_and_read_log(self, peer, invs):
        node = self.nodes[0]
        start = node.debug_log_size(encoding='utf-8')
        peer.send_and_ping(msg_inv(invs))
        with open(node.debug_log_path, encoding='utf-8', errors='replace') as log:
            log.seek(start)
            return log.read()

    def check_inventory_types(self):
        for relay, inv_type, name, mismatch, mismatch_name, a, b in [
            (False, MSG_TX, 'tx', MSG_WTX, 'wtx', 0xaabbcc, 0xddeeff),
            (True, MSG_WTX, 'wtx', MSG_TX, 'tx', 0x112233, 0x445566),
        ]:
            peer = self.connect_peer(relay)
            log = self.send_invs_and_read_log(peer, [
                CInv(mismatch, a), CInv(inv_type, a), CInv(inv_type, b),
                CInv(inv_type, a), CInv(inv_type, b),
            ])
            assert_equal(log.count(f'got inv: {name} {a:064x}'), 1)
            assert_equal(log.count(f'got inv: {name} {b:064x}'), 1)
            assert_equal(log.count(f'got inv: {mismatch_name} {a:064x}'), 0)
            log = self.send_invs_and_read_log(peer, [CInv(inv_type, a)] * 2)
            assert_equal(log.count(f'got inv: {name} {a:064x}'), 1)
            assert_equal(log.count(f'got inv: {name} {b:064x}'), 0)

        peer = self.connect_peer(False)
        for first, first_name, second, second_name, h in [
            (MSG_TX, 'tx', MSG_WITNESS_TX, 'witness-tx', 0x667788),
            (MSG_WITNESS_TX, 'witness-tx', MSG_TX, 'tx', 0x778899),
        ]:
            log = self.send_invs_and_read_log(peer, [CInv(first, h), CInv(second, h)])
            assert_equal(log.count(f'got inv: {first_name} {h:064x}'), 1)
            assert_equal(log.count(f'got inv: {second_name} {h:064x}'), 0)

        peer = self.connect_peer()
        for first, second, h in [
            (MSG_WITNESS_TX, MSG_WTX, 0x8899aa),
            (MSG_WTX, MSG_WITNESS_TX, 0x99aabb),
        ]:
            log = self.send_invs_and_read_log(peer, [CInv(first, h), CInv(second, h)])
            assert_equal(log.count(f'got inv: witness-tx {h:064x}'), 1)
            assert_equal(log.count(f'got inv: wtx {h:064x}'), 1)

        # Block announcements still follow the existing block-processing path.
        h = int(self.nodes[0].getbestblockhash(), 16)
        log = self.send_invs_and_read_log(peer, [CInv(MSG_BLOCK, h)] * 2)
        assert_equal(log.count(f'got inv: block {h:064x}'), 2)

    def check_orphans(self):
        node = self.nodes[0]
        announcer = self.connect_peer()
        for count in (1, 3):
            source = self.connect_peer()
            tx = CTransaction()
            tx.vin = [CTxIn(COutPoint(0x100000 + count * 10 + i, 0)) for i in range(count)]
            tx.vout = [CTxOut(100000, bytes.fromhex('5220') + bytes(32))]
            tx.wit.vtxinwit = [CTxInWitness() for _ in tx.vin]
            for witness in tx.wit.vtxinwit:
                witness.scriptWitness.stack = [b'orphan']
            source.send_and_ping(msg_tx(tx))
            self.wait_until(lambda: tx.txid_hex in node.getorphantxs())
            inv = CInv(MSG_WTX, tx.wtxid_int)
            distinct = 0x200000 + count
            log = self.send_invs_and_read_log(announcer, [inv] * 16 + [CInv(MSG_WTX, distinct)])
            assert_equal(log.count(f'got inv: wtx {tx.wtxid_hex}'), 1)
            assert_equal(log.count(f'got inv: wtx {distinct:064x}'), 1)
            # A fresh INV must still be processed even for the same orphan.
            log = self.send_invs_and_read_log(announcer, [inv] * 16)
            assert_equal(log.count(f'got inv: wtx {tx.wtxid_hex}'), 1)
            # Leave a single candidate so parent selection is deterministic.
            peers = len(node.getpeerinfo())
            source.peer_disconnect()
            source.wait_for_disconnect()
            self.wait_until(lambda: len(node.getpeerinfo()) == peers - 1)
            node.bumpmocktime(10)
            parents = {vin.prevout.hash for vin in tx.vin}
            announcer.wait_until(lambda: parents <= {inv.hash for inv in announcer.requests})
            with p2p_lock:
                for parent in parents:
                    requests = [inv for inv in announcer.requests if inv.hash == parent]
                    assert_equal(len(requests), 1)
                    assert_equal(requests[0].type, MSG_WITNESS_TX)
            assert tx.txid_hex in node.getorphantxs()

    def run_test(self):
        self.generatetodescriptor(self.nodes[0], 1, 'raw(51)')
        self.nodes[0].setmocktime(self.nodes[0].getblockheader(self.nodes[0].getbestblockhash())['time'])
        with ExitStack() as self.bridges:
            self.check_inventory_types()
            self.check_orphans()


if __name__ == '__main__':
    run_owned_test(DuplicateInvTest(__file__))
