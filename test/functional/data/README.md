# Various test vectors

## mainnet_alt.json

> **Mercatura note:** This is an inherited Bitcoin Core periodic-retarget
> fixture and is not valid for Mercatura's every-block DGW consensus.
> `mining_mainnet.py` is therefore excluded from the default functional-test
> runner. Permanent-mainnet DGW coverage uses `mercatura_dgw.py` and
> `pow_tests`; the native-PoW ingress fixture is `mercatura_mainnet_pow.json`
> described below.

For the original Bitcoin Core test, difficulty is maximally increased in the
first (and only) periodic-retarget window by producing blocks approximately
2 minutes apart.

The alternate mainnet chain was generated as follows:
- use faketime to set node clock to 2 minutes after genesis block
- mine a block using a CPU miner such as https://github.com/pooler/cpuminer
- restart node with a faketime 2 minutes later

```sh
for i in {1..2016}
do
 t=$(( 1231006505 + $i * 120 ))
 faketime "`date -d @$t  +'%Y-%m-%d %H:%M:%S'`" \
 bitcoind -connect=0 -nocheckpoints -stopatheight=$i
done
```

The CPU miner is kept running as follows:

```sh
./minerd -u ... -p ... -o http://127.0.0.1:8332 --no-stratum \
        --coinbase-addr 1NQpH6Nf8QtR2HphLRcvuVqfhXBXsiWn8r \
        --algo sha256d --no-longpoll --scantime 3 --retry-pause 1
```

The payout address is derived from first BIP32 test vector master key:

```
pkh(xprv9s21ZrQH143K3QTDL4LXw2F7HEK3wJUD2nW2nRk4stbPy6cq3jPPqjiChkVvvNKmPGJxWUtg6LnF5kejMRNNU3TGtRBeJgk33yuGBxrMPHi/44h/0h/0h/<0;1>/*)#fkjtr0yn
```

It uses `pkh()` because `tr()` outputs at low heights are not spendable (`unexpected-witness`).

This makes each block deterministic except for its timestamp and nonce, which
are stored in `mainnet_alt.json` and used to reconstruct the chain without
having to redo the proof-of-work.

The timestamp was not kept constant because at difficulty 1 it's not sufficient
to only grind the nonce. Grinding the extra_nonce or version field instead
would have required additional (stratum) software. It would also make it more
complicated to reconstruct the blocks in this test.

The `getblocktemplate` RPC code needs to be patched to ignore not being connected
to any peers, and to ignore the IBD status check.

On macOS use `faketime "@$t"` instead.

## mercatura_mainnet_pow.json

A 260-byte height-1 block mined by `generatetoaddress` with native MercaHash V2
on the permanent mainnet genesis. Its source CI block file is recorded in the
JSON. The block identifier is
`c3fd3623a25134874954ae099d58b6046a1ada52682d0eaf9af78c61871b044b`;
header nBits is `0x1f00ffff`, timestamp `1796101350`, nonce `33059`.
The sole transaction is a native witness-v2 PQ coinbase plus witness commitment.
This is public test data; the payout is never spent and no private key is needed.

`mercatura_dgw.py` submits this block through normal mainnet validation.
`mercatura_witness_resource.py` uses fresh mainnet receivers for full-block,
compact-block and chunk ingress. Each receiver validates its actual V2 PoW,
commitments and payout. Malformed alternate bodies retain the original header;
all rejection/recovery and both reindex assertions remain active.

Routine DGW arithmetic uses synthetic `CBlockIndex` histories in `pow_tests`,
including permanent-mainnet startup and rolling fast/slow vectors, 24-target
averaging, both clamp edges, ceiling and overflow. Python uses unbounded integer
arithmetic as an independent reference. Neither fixture mining nor a PoW
simulation is needed for the functional ingress scenarios. Fresh nonce search
remains covered by the native solo-mining and MercaHash tests on existing regtest
parameters; these mainnet fixtures exercise native proof verification instead.
