# Mercatura Core v1.0.0 mainnet identity

This is the permanent v1.0.0 source configuration, installed and independently
verified in Phase 3. Publication and launch remain owner-controlled release
steps. It does not change historical public-testnet rules.

| Field | Value |
|---|---|
| Genesis nTime | 1796101200 — 2026-12-01 05:00:00 UTC / 13:00 Philippine Standard Time |
| nVersion / nNonce | 1 / 26616 |
| nBits | `0x1f00ffff` |
| powLimit | `000fffff00000000000000000000000000000000000000000000000000000000` |
| Expanded initial target | `0000ffff00000000000000000000000000000000000000000000000000000000` |
| Coinbase txid / Merkle root | `b0c99eda385fbc3314f2e877cb2a563ad9d22d6dd18f80fac9653c2f65a8caa6` |
| SHA256d block ID | `e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3` |
| MercaHash V2 proof, uint256 display | `00006ee96f02120302d8bd2adc28827f09a27fe15c873e9aae5ea3e3be64748c` |

Serialized 80-byte header:

```text
010000000000000000000000000000000000000000000000000000000000000000000000a6caa8652f3c65c9fa808fd16d2dd2d93a562acb77e8f21433bc5f38da9ec9b050540e6bffff001ff8670000
```

The exact coinbase/OP_RETURN text remains `012b30242c31233b612b20336d1360`.
The nominal 50 MCA output is unspendable and does not enter the genesis UTXO set.
The SHA256d identity and MercaHash proof are distinct values.

## Consensus and network defaults

MercaHash V2 and MercaWeave witness v3 are active at height 0. Witness-v2
ML-DSA-65 remains supported. Capacity starts at 4,194,304 complete serialized
bytes and doubles at absolute multiples of 1,051,200 blocks, capped at
1,073,741,824 bytes (first reached at height 8,409,600). Witness bytes count
fully. Spacing is 150 seconds; DGWv3 retains the starting bits for blocks 1–24
and first recalculates for block 25. No mainnet minimum-difficulty exception,
monetary-rule change, premine, treasury or developer allocation is introduced.

Mainnet P2P/RPC ports are 27777/27776. Native addresses use HRP `mca`:
standard v2 begins `mca1z`, optional grouped v3 begins `mca1r`. Receive/change
and default mining rewards remain standard v2 unless grouped ownership is
explicitly requested. PSBT v0 and DEFAULT signing are the native supported
coordinator path; generic Bitcoin recovery/signing interfaces are not substitutes.

Mainnet PQ-v1 networking is mandatory: ML-KEM-768 key establishment and
ML-DSA-65 authentication, with no classical/BIP324 fallback. DNS/fixed seeds
are empty; approved peers must be configured explicitly. No bootstrap hostname
is invented by this document. Use a distinct datadir for each network.

## Timestamp and launch operations

The genesis timestamp is **not a launch lock**. Fresh initialization accepts
future genesis specially, while restarting a nonempty chain whose tip is over
7,200 seconds in the future fails. Block 1 must be later than genesis median
time and within the two-hour future allowance; acceptance can therefore begin
near 2026-12-01 03:00:01 UTC. Keep clocks accurate and plan prelaunch restarts
accordingly. A fresh node leaving IBD does not prove that 05:00 is enforced.
Do not change the host clock or permanent genesis to conceal this behavior.
Controlled process-local mock time is suitable only for isolated qualification.

See [backup/recovery safety](mercaweave-backup-recovery.md),
[capacity schedule](4mib-initial-block-capacity.md) and
[release qualification](release-process.md).
