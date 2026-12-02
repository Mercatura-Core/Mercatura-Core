#!/usr/bin/env python3
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license.

"""Native funding policies use actual PQ coins and signatures on isolated regtest."""
from decimal import Decimal

from test_framework.messages import COIN
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class SpendingModesTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.wallet_names = [False]
        self.rpc_timeout = 240
        self.extra_args = [["-mercaweaveheight=0", "-pqp2p=required"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    @staticmethod
    def version(script):
        raw = bytes.fromhex(script["hex"])
        assert_equal(len(raw), 34)
        assert_equal(raw[1], 32)
        assert raw[0] in (0x52, 0x53)
        return raw[0] - 0x50

    def versions(self, decoded):
        return [self.version(self.nodes[0].gettxout(vin["txid"], vin["vout"])["scriptPubKey"])
                for vin in decoded["vin"]]

    def run_test(self):
        node = self.nodes[0]
        node.createwallet("policy")
        wallet = node.get_wallet_rpc("policy")
        standard = wallet.getnewaddress()
        group0 = wallet.getnewaddress("group0", "mercaweave")
        group1 = wallet.getnewaddress("group1", "mercaweave")
        other = wallet.getnewmercaweaveaddress("other-account", 1)
        blocks = []
        for address in [group0, group1, standard, other]:
            blocks += self.generatetoaddress(node, 1, address)
        for _ in range(11):
            self.generatetoaddress(node, 10, standard)
        coins = [{"txid": node.getblock(block, 2)["tx"][0]["txid"], "vout": 0} for block in blocks]

        def funded(mode, inputs, destination=standard):
            return wallet.walletcreatefundedpsbt(inputs, {destination: Decimal("1")},
                options={"spending_mode": mode, "add_inputs": not inputs, "fee_rate": Decimal("0.001")})

        def signed(result, maxfeerate=Decimal("0.1")):
            processed = wallet.walletprocesspsbt(result["psbt"])
            assert processed["complete"]
            final = node.finalizepsbt(processed["psbt"])
            assert final["complete"]
            acceptance = node.testmempoolaccept([final["hex"]], maxfeerate=maxfeerate)[0]
            assert acceptance["allowed"], acceptance
            return final["hex"]

        self.log.info("Selected-only funding covers all native group combinations at the fee boundary")
        for indices in ([2], [0], [0, 1], [0, 3], [0, 2], [0, 1, 2, 3]):
            self.log.info("Selected indices: %s", indices)
            inputs = [coins[i] for i in indices]
            total = sum(node.gettxout(c["txid"], c["vout"])["value"] for c in inputs)
            generous = funded("automatic", inputs)
            raw = signed(generous)
            decoded = node.decoderawtransaction(raw)
            groups = {wallet.getaddressinfo([group0, group1, standard, other][i])["pq_group_public_key"]
                      for i in indices if i != 2}
            assert_equal(sum(len(vin["txinwitness"]) == 3 for vin in decoded["vin"]), len(groups))
            assert_equal(generous["fee"], Decimal((decoded["size"] + 999) // 1000) / COIN)
            # Removing change leaves exactly one native output. Each started
            # 1000 full bytes costs one base unit at the requested fee rate.
            size = decoded["size"] - 43
            fee = Decimal((size + 999) // 1000) / COIN
            options = {"add_inputs": False, "fee_rate": Decimal("0.001")}
            tight = wallet.walletcreatefundedpsbt(inputs, {standard: total - fee}, options=options)
            assert_equal(tight["changepos"], -1)
            assert_equal(tight["fee"], fee)
            assert_equal(node.decoderawtransaction(signed(tight))["size"], size)
            assert_raises_rpc_error(-4, "", wallet.walletcreatefundedpsbt,
                                    inputs, {standard: total}, options=options)
            # The same insufficient selected set can use automatic supplementation.
            supplemented = wallet.walletcreatefundedpsbt(inputs, {standard: total},
                options={**options, "add_inputs": True})
            assert len(node.decodepsbt(supplemented["psbt"])["tx"]["vin"]) > len(inputs)
            signed(supplemented)

        self.log.info("Grouped fee and weight estimates retain explicit input weight overrides")
        for indices in ([0], [0, 1], [0, 3], [0, 2]):
            inputs = [coins[i] for i in indices]
            raw = node.createrawtransaction(inputs, {standard: Decimal("1")})
            options = {"add_inputs": False, "fee_rate": Decimal("0.5"),
                       "input_weights": [{**coin, "weight": 6000} for coin in inputs]}
            overridden = wallet.fundrawtransaction(raw, options)
            # Header, marker/flag and two native outputs, plus conservative
            # full-byte bounds for every explicitly overridden input.
            assert_equal(overridden["fee"], Decimal(12 + 2 * 43 + 6000 * len(inputs)) / (2 * COIN))
            options["input_weights"] = [{**coin, "weight": 400000} for coin in inputs]
            assert_raises_rpc_error(-4, "Transaction too large", wallet.fundrawtransaction, raw, options)

        self.log.info("Change includes output-count growth after 252 recipients")
        recipients = {wallet.getnewaddress(): Decimal("0.02") for _ in range(252)}
        many_outputs = wallet.walletcreatefundedpsbt([coins[0]], recipients,
            options={"add_inputs": False, "fee_rate": Decimal("0.5")})
        assert many_outputs["changepos"] >= 0
        many_decoded = node.decoderawtransaction(signed(many_outputs, maxfeerate=0))
        assert_equal(len(many_decoded["vout"]), 253)
        assert_equal(many_outputs["fee"], Decimal((many_decoded["size"] + 1) // 2) / COIN)

        self.log.info("Locks exclude automatic selection; explicit RPC inputs retain their existing override")
        wallet.lockunspent(False, [coins[0]])
        signed(funded("automatic", [coins[0]]))
        unlocked_selection = node.decodepsbt(funded("v3", [])["psbt"])["tx"]["vin"]
        assert all((vin["txid"], vin["vout"]) != (coins[0]["txid"], coins[0]["vout"])
                   for vin in unlocked_selection)
        wallet.lockunspent(True, [coins[0]])

        self.log.info("Immature selections and selections made immature by a reorg fail funding")
        tip = node.getblock(node.getbestblockhash(), 2)
        immature = {"txid": tip["tx"][0]["txid"], "vout": 0}
        assert_raises_rpc_error(-4, "not available", funded, "automatic", [immature])
        reorg = node.getblockhash(100)
        node.invalidateblock(reorg)
        assert_raises_rpc_error(-4, "not available", funded, "automatic", [coins[0]])
        node.reconsiderblock(reorg)
        signed(funded("automatic", [coins[0]]))

        self.log.info("Explicit v2 funding excludes grouped coins even for a v3 recipient")
        v2 = funded("v2", [], group0)
        decoded = node.decodepsbt(v2["psbt"])["tx"]
        assert set(self.versions(decoded)) == {2}
        assert_equal(self.version(decoded["vout"][v2["changepos"]]["scriptPubKey"]), 2)
        signed(v2)

        self.log.info("Conflicting manual inputs fail at the native funding boundary")
        assert_raises_rpc_error(-4, "conflicts with the spending mode", funded, "v2", [coins[0]])
        assert_raises_rpc_error(-4, "conflicts with the spending mode", funded, "v3", [coins[2]])
        assert_raises_rpc_error(-8, "Unknown spending_mode", funded, "invalid", [])
        assert_raises_rpc_error(-4, "v2", wallet.walletcreatefundedpsbt, [], {standard: wallet.getbalance() + 1},
                                options={"spending_mode": "v2", "fee_rate": Decimal("0.001")})

        self.log.info("Automatic retains real mixed-input signing and unchanged defaults")
        mixed = funded("automatic", [coins[0], coins[2]])
        assert set(self.versions(node.decodepsbt(mixed["psbt"])["tx"])) == {2, 3}
        signed(mixed)
        default = wallet.walletcreatefundedpsbt([coins[0], coins[2]], {standard: Decimal("1")},
                                              options={"add_inputs": False, "fee_rate": Decimal("0.001")})
        signed(default)

        self.log.info("V3-only uses one authorization per group and default v2 change")
        grouped = funded("v3", [coins[0], coins[1], coins[3]])
        decoded = node.decodepsbt(grouped["psbt"])["tx"]
        assert_equal(self.versions(decoded), [3, 3, 3])
        assert_equal(self.version(decoded["vout"][grouped["changepos"]]["scriptPubKey"]), 2)
        raw = signed(grouped)
        transaction = node.decoderawtransaction(raw)
        assert_equal(sorted(len(vin["txinwitness"]) for vin in transaction["vin"]), [2, 3, 3])

        unsigned = node.createrawtransaction(coins[:2], {standard: Decimal("1")})
        raw_funded = wallet.fundrawtransaction(unsigned, {"spending_mode": "v3", "add_inputs": False, "fee_rate": Decimal("0.001")})
        assert_equal(self.versions(node.decoderawtransaction(raw_funded["hex"])), [3, 3])
        txid = node.sendrawtransaction(raw)
        self.generatetoaddress(node, 1, standard)
        assert_equal(wallet.gettransaction(txid)["confirmations"], 1)
        assert wallet.getbalance() > 1
        assert_raises_rpc_error(-4, "v3", funded, "v3", [])


if __name__ == "__main__":
    SpendingModesTest(__file__).main()
