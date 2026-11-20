# Mercatura Core v1.0.0 (MCA)

Mercatura is an independent proof-of-work network derived from Bitcoin Core,
with native post-quantum transaction ownership and mandatory authenticated PQ
peer transport. This branch prepares mainnet v1.0.0 for final qualification;
local builds are not a published release.

## Mainnet configuration

| Property | Permanent v1.0.0 value |
|---|---|
| Proof of work | MercaHash V2 from genesis, height 0 |
| Grouped authorization | MercaWeave witness v3 from height 0 |
| Standard wallet ownership | Witness-v2 ML-DSA-65; permanently supported and the default |
| Block interval | 150 seconds |
| Difficulty adjustment | DGWv3, 24-block history; no mainnet minimum-difficulty exception |
| Initial block capacity | 4,194,304 complete serialized bytes, including witness |
| Capacity growth | Doubles every 1,051,200 blocks; maximum 1,073,741,824 bytes |
| Monetary rules | Existing SP-LT bootstrap/adaptive emission; 1 MCA = 100 base units |
| Premine / treasury / developer allocation | None |
| Peer transport | Mandatory PQ-v1: ML-KEM-768 establishment and ML-DSA-65 authentication |
| Mainnet P2P / RPC ports | 27777 / 27776 |
| Mainnet address HRP | `mca`; standard v2 `mca1z…`, optional grouped v3 `mca1r…` |

Permanent genesis block ID (SHA256d):

```text
e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3
```

Genesis time is **2026-12-01 05:00:00 UTC** (`1796101200`), with version 1,
bits `0x1f00ffff` and nonce 26616. The block ID is separate from the MercaHash
proof. The nominal 50 MCA genesis OP_RETURN output is unspendable.
[Complete genesis and launch details](doc/mainnet-v1.0.0.md) include the proof,
target and prelaunch timestamp restrictions. Genesis time is not a launch lock.

No Bitcoin chain identity, historical chainwork or premine is inherited. Mainnet
starts without DNS/fixed seeds and requires explicitly approved bootstrap peers.
A mainnet build must have `MERCATURA_PUBLIC_TESTNET_RELEASE=OFF`; ordinary builds
can still select supported networks explicitly. The native wallet defaults to
standard v2 addresses and v2 change; grouped addresses/change are optional.

## Wallet and custody safety

[Read the grouped-wallet backup and recovery procedure](doc/mercaweave-backup-recovery.md)
before issuing MercaWeave deposit addresses. Back up authenticated issued ranges
after creating addresses and before distributing them. A stale backup can miss
deposits and repeat previously issued addresses. Rescan does not discover unknown
ranges, and grouped seed-only or descriptor-only recovery is not implemented.

Native coordination supports PSBT v0 and fixed DEFAULT signing, including mixed
v2/v3 inputs and independent group owners. Each group/key authorizes separately;
there is no cross-key signature aggregation. Stateless PSBT finalization proves
authorization against its supplied snapshot, not live UTXO availability. Check
live coins and normal mempool/block validation before crediting or broadcasting.

## Build and qualification

See the [coordinated release procedure](doc/release-process.md),
[Linux](doc/build-unix.md), [Windows](doc/build-windows.md),
[MSVC](doc/build-windows-msvc.md), and [macOS](doc/build-osx.md) build notes.
The `mainnet-qualification` CMake preset fixes the common mainnet/wallet/GUI
options; platform dependencies and toolchains must still be configured.

```sh
cmake --preset mainnet-qualification
cmake --build build-mainnet-qualification --parallel 2
```

Native CPU mining is available in Qt. CUDA/OpenCL availability depends on the
build and device; no GPU performance or platform pass follows from a CPU build.
[Mining guidance](doc/native-cpu-mining.md) describes the existing interfaces.

Focused local qualification is complete through wallet/PSBT/recovery workflows.
Final private CI, platform packaging and owner launch approval remain separate
release gates. Do not treat successful local tests as a published release.

## Public-testnet history

The historical public testnet is a separate chain: MercaHash V1 through 16,999,
V2 from 17,000, and 4 MiB capacity from 8,000. Its P2P/RPC ports remain
27778/27775 and its HRP is `tmca`. Mainnet activation decisions do not reset it.
See the [historical v0.1.4 overview](README-testnet-v0.1.4.md) and retained release
artifacts for that release cycle. Testnet MCA has no monetary value.

## Documentation and security

The [documentation index](doc/README.md) distinguishes current Mercatura guidance
from upstream and historical material. See the [developer notes](doc/developer-notes.md),
[SECURITY.md](SECURITY.md) and [COPYING](COPYING). Mercatura retains upstream
copyright/provenance; inherited Bitcoin ownership and release instructions do
not override Mercatura's native PQ rules.
