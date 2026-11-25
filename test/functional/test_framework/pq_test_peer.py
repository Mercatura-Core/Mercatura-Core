#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
"""Owned loopback message injector using the actual native authenticated adapter.

Only test builds contain this executable. Product daemons never accept the
classical envelope used between the Python injector and this local fixture.
"""
from pathlib import Path
import os
import subprocess
import time
import threading

from test_framework.util import p2p_port


class PQP2PBridge:
    def __init__(self, test, node, chain, *, mercahash_v2_height=None):
        build = Path(test.config['environment']['BUILDDIR']) / 'bin'
        filename = 'pq-test-peer.exe' if os.name == 'nt' else 'pq-test-peer'
        # Native MSVC is a multi-configuration build; other toolchains use bin/.
        candidates = [build / 'Release' / filename, build / filename]
        binary = next((path for path in candidates if path.is_file()), None)
        if binary is None:
            raise RuntimeError('Build the test-only pq_test_peer target before this fixture')
        self.command = [str(binary), chain, str(p2p_port(node.index))]
        if mercahash_v2_height is not None:
            self.command.append(str(mercahash_v2_height))
        root = Path(test.options.tmpdir)
        index = len(list(root.glob('pq-test-peer-*.port')))
        self.port_file = root / f'pq-test-peer-{index}.port'
        self.log_file = root / f'pq-test-peer-{index}.log'
        self.process = None
        self.streams = []
        self.stopping = threading.Event()
        self.heartbeat = None

    def __enter__(self):
        try:
            self.streams.append(self.port_file.open('xb'))
            self.streams.append(self.log_file.open('xb'))
            self.process = subprocess.Popen(self.command, stdin=subprocess.PIPE, bufsize=0,
                                            stdout=self.streams[0], stderr=self.streams[1])

            def renew_lease():
                try:
                    while not self.stopping.is_set():
                        self.process.stdin.write(b".")
                        self.stopping.wait(1)
                except (BrokenPipeError, OSError):
                    pass  # Readiness/P2P checks report native bridge failure.

            self.heartbeat = threading.Thread(target=renew_lease, name="pq-peer-owner", daemon=True)
            self.heartbeat.start()
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if self.process.poll() is not None:
                    raise RuntimeError(f'Owned PQ injector exited before readiness; see {self.log_file}')
                text = self.port_file.read_text().strip()
                if text.isdecimal():
                    self.port = int(text)
                    assert 1 <= self.port <= 65535
                    return self
                time.sleep(.02)
            raise TimeoutError('Owned PQ injector did not become ready')
        except BaseException:
            self.__exit__(None, None, None)
            raise

    def __exit__(self, *_):
        self.stopping.set()
        try:
            if self.heartbeat is not None:
                self.heartbeat.join(timeout=5)
                if self.heartbeat.is_alive():
                    # Killing a wedged reader also unblocks a pipe writer.
                    self.process.kill()
                    self.process.wait(timeout=5)
                    self.heartbeat.join(timeout=5)
            if self.process is not None:
                if not self.process.stdin.closed:
                    self.process.stdin.close()
                try:
                    self.process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    self.process.terminate()
                    try:
                        self.process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        self.process.kill()
                        self.process.wait(timeout=5)
        finally:
            for stream in self.streams:
                stream.close()
        assert self.heartbeat is None or not self.heartbeat.is_alive(), 'PQ bridge lease worker did not stop'
