#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Real native bridge owner-pipe lifecycle, with a short renewable lease."""
from contextlib import ExitStack
import os
from pathlib import Path
import socket
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

# Make the checkout's functional framework importable when invoked directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'test/functional'))
from test_framework.pq_test_peer import PQP2PBridge
from test_framework.pq_lab_proxy import exact
from test_framework.util import PortSeed, p2p_port


class BridgeLifecycleTest(unittest.TestCase):
    def test_renewal_expiry_and_owner_eof(self):
        PortSeed.n = os.getpid() % 1000
        for mode in ('release', 'expiry', 'eof'):
            with self.subTest(mode=mode):
                with ExitStack() as stack:
                    directory = stack.enter_context(tempfile.TemporaryDirectory())
                    stack.enter_context(patch.dict(os.environ, {'MERCATURA_TEST_PEER_LEASE_SECONDS': '2'}))
                    remote = stack.enter_context(socket.socket())
                    remote.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    remote.bind(('127.0.0.1', p2p_port(0)))
                    remote.listen(1)
                    remote.settimeout(5)
                    test = SimpleNamespace(config={'environment': {'BUILDDIR': os.environ['MERCATURA_BRIDGE_BUILD']}},
                                           options=SimpleNamespace(tmpdir=directory))
                    bridge = stack.enter_context(PQP2PBridge(test, SimpleNamespace(index=0), 'main'))
                    stack.enter_context(socket.create_connection(('127.0.0.1', bridge.port), timeout=5))
                    connection, _ = remote.accept()
                    stack.enter_context(connection)
                    connection.settimeout(5)
                    # Consume M1 before replying so the native crypto job and
                    # send complete. A silent socket hits PQTransport's five-
                    # second preface deadline before this owner's lease expires.
                    # Return only the valid preface: no authentication is needed
                    # to isolate ownership from the longer handshake deadline.
                    preface = b'Mercatura/P2P/PQ'
                    hello = exact(connection, len(preface) + 3265)  # RECORD_SIZES[1]
                    self.assertEqual(hello[:len(preface)], preface)
                    connection.sendall(preface)
                    time.sleep(4)  # More than one complete lease; renewals keep it alive.
                    self.assertIsNone(bridge.process.poll())
                    if mode != 'release':
                        bridge.stopping.set()
                        bridge.heartbeat.join(timeout=5)
                        self.assertFalse(bridge.heartbeat.is_alive())
                        if mode == 'eof':
                            bridge.process.stdin.close()
                        bridge.process.wait(timeout=5)
                        self.assertEqual(bridge.process.returncode, 1 if mode == 'expiry' else 0)
                        if mode == 'expiry':
                            self.assertFalse(bridge.process.stdin.closed)
                            self.assertIn('deadline reached', bridge.log_file.read_text())
                        else:
                            self.assertNotIn('deadline reached', bridge.log_file.read_text())
                self.assertIsNotNone(bridge.process.returncode)
                self.assertEqual(bridge.process.returncode, 1 if mode == 'expiry' else 0)
                self.assertFalse(bridge.heartbeat.is_alive())
                self.assertTrue(bridge.process.stdin.closed)
                self.assertTrue(all(stream.closed for stream in bridge.streams))


if __name__ == '__main__':
    unittest.main()
