#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura developers
# Distributed under the MIT software license.

"""Permanent-mainnet DGW reference vectors and recorded native-PoW acceptance."""

import json
from pathlib import Path

from test_framework.messages import uint256_from_compact
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


DGW_WINDOW = 24
TARGET_SPACING = 150
TARGET_TIMESPAN = 3600
MIN_TIMESPAN = 1200
MAX_TIMESPAN = 10800
POW_LIMIT_BITS = 0x1f0fffff

FAST_SPACING = 50
SLOW_SPACING = 200


def compact_from_target(target):
    """Encode a positive integer target using Bitcoin compact format."""
    assert target > 0

    size = (target.bit_length() + 7) // 8

    if size <= 3:
        compact = target << (8 * (3 - size))
    else:
        compact = target >> (8 * (size - 3))

    if compact & 0x00800000:
        compact >>= 8
        size += 1

    compact &= 0x007fffff
    compact |= size << 24

    return compact


class MercaturaDGWTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = False
        self.chain = ""  # Permanent mainnet; never alter its difficulty.
        self.extra_args = [["-dnsseed=0", "-fixedseeds=0", "-mocktime=1796101350"]]

    @staticmethod
    def bits_to_int(bits):
        if isinstance(bits, str):
            return int(bits, 16)

        return bits

    @staticmethod
    def target_from_bits(bits):
        if isinstance(bits, str):
            bits = int(bits, 16)

        return uint256_from_compact(bits)

    def calculate_dgw_bits(self, history):
        """
        Independently calculate the nBits required for the next block.

        history contains header dictionaries in ascending height order,
        including genesis and ending at the active tip.
        """
        last = history[-1]

        #
        # Launch difficulty remains unchanged until a complete 24-block
        # DGW window exists. Block 25 is the first retargeted block.
        #
        if last["height"] < DGW_WINDOW:
            return self.bits_to_int(last["bits"])

        #
        # DGW averages targets H through H-23.
        #
        target_headers = history[-DGW_WINDOW:]

        average = self.target_from_bits(target_headers[-1]["bits"])
        for count, header in enumerate(reversed(target_headers[:-1]), start=2):
            average = (average * count + self.target_from_bits(header["bits"])) // (count + 1)

        #
        # Measure H back to H-24 so the window contains 24 complete
        # block intervals.
        #
        time_start = history[-DGW_WINDOW - 1]["time"]

        actual_timespan = (
            history[-1]["time"]
            - time_start
        )

        actual_timespan = max(
            MIN_TIMESPAN,
            min(MAX_TIMESPAN, actual_timespan),
        )

        # Python integers provide an independent, unbounded arithmetic oracle.
        target = min(average * actual_timespan // TARGET_TIMESPAN, self.pow_limit_target)
        return compact_from_target(target)

    def run_test(self):
        node = self.nodes[0]
        assert_equal(node.getblockchaininfo()["chain"], "main")
        genesis = node.getblockheader(node.getblockhash(0))
        assert_equal(genesis["hash"], "e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3")
        assert_equal(int(genesis["bits"], 16), 0x1f00ffff)
        self.pow_limit_target = self.target_from_bits(POW_LIMIT_BITS)

        # Arithmetic vectors are synthetic, never submitted as valid blocks.
        # pow_tests independently exercises GetNextWorkRequired with the same
        # histories, all clamp edges, mixed targets, and overflow cases.
        def history(spacing, bits=0x1f00ffff):
            return [{"height": h, "bits": bits, "time": genesis["time"] + h * spacing}
                    for h in range(25)]

        nominal = history(TARGET_SPACING)
        for height in range(24):
            assert_equal(self.calculate_dgw_bits(nominal[:height + 1]), 0x1f00ffff)
        assert_equal(self.calculate_dgw_bits(nominal), 0x1f00ffff)
        for span, expected in ((1199, 0x1c055550), (1200, 0x1c055550),
                               (1201, 0x1c055673), (10800, 0x1c2fffd0),
                               (10799, 0x1c2ffeac), (10801, 0x1c2fffd0)):
            headers = history(TARGET_SPACING, 0x1c0ffff0)
            headers[-1]["time"] = headers[0]["time"] + span
            assert_equal(self.calculate_dgw_bits(headers), expected)
        headers = history(TARGET_SPACING, 0x1c0ffff0)
        headers[0]["bits"] = 0x1c07fff8  # Timestamp anchor excluded from average.
        assert_equal(self.calculate_dgw_bits(headers), 0x1c0ffff0)
        for h in range(1, 25):
            headers[h]["bits"] = 0x1c0ffff0 if h % 2 == 0 else 0x1c07fff8
        assert_equal(self.calculate_dgw_bits(headers), 0x1c0c28e9)
        assert_equal(self.calculate_dgw_bits(history(1000, POW_LIMIT_BITS)), POW_LIMIT_BITS)
        mainnet_limit = self.pow_limit_target
        try:
            # Test-only near-256-bit arithmetic oracle; never a node parameter.
            self.pow_limit_target = (1 << 256) - 1
            assert_equal(self.calculate_dgw_bits(history(450, 0x2100ffff)), 0x2100ffff)
            assert_equal(self.calculate_dgw_bits(history(50, 0x2100ffff)), 0x20555500)
        finally:
            self.pow_limit_target = mainnet_limit

        # Replay the bounded fast/slow history formerly mined with dozens of
        # expensive mainnet blocks. Native arithmetic coverage lives in pow_tests.
        headers = nominal[:]
        for spacing in [150] + [FAST_SPACING] * 25 + [SLOW_SPACING] * 24:
            bits = self.calculate_dgw_bits(headers)
            headers.append({"height": len(headers), "time": headers[-1]["time"] + spacing, "bits": bits})
        assert_equal(headers[49]["time"] - headers[25]["time"], MIN_TIMESPAN)
        assert_equal(headers[50]["bits"], 0x1e335b61)
        for previous, current in zip(headers[50:], headers[51:]):
            assert_equal(current["time"] - previous["time"], SLOW_SPACING)
        assert self.target_from_bits(headers[49]["bits"]) < self.target_from_bits(headers[25]["bits"])
        assert self.target_from_bits(headers[-1]["bits"]) > self.target_from_bits(headers[50]["bits"])

        # Native-PoW integration: no simulation or difficulty override. Validate
        # an actual mined mainnet block through the normal submitblock path.
        fixture = json.loads((Path(__file__).resolve().parent / "data/mercatura_mainnet_pow.json").read_text())
        assert_equal(node.submitblock(fixture["block"]), None)
        assert_equal(node.getbestblockhash(), fixture["hash"])
        header = node.getblockheader(fixture["hash"])
        assert_equal(header["height"], 1)
        assert_equal(int(header["bits"], 16), self.calculate_dgw_bits([genesis]))
        assert_equal(node.verifychain(4, 0), True)


if __name__ == "__main__":
    MercaturaDGWTest(__file__).main()
