# Mercatura Core v1.0.0 qualification notes

These notes describe the local mainnet candidate source. No v1.0.0 release,
installer publication or launch is claimed. Final private CI and coordinated
platform qualification remain release gates.

## Permanent mainnet configuration

- MercaHash V2 and MercaWeave witness v3 are active from genesis; native
  witness-v2 ML-DSA-65 remains supported and the wallet default.
- Initial capacity is 4,194,304 full serialized bytes, doubling every 1,051,200
  blocks up to 1,073,741,824 bytes, without a witness discount.
- Spacing remains 150 seconds; DGWv3 uses 24 blocks and first retargets at block 25.
  Mainnet has no minimum-difficulty exception. SP-LT emission is unchanged.
- Mandatory PQ-v1 transport, no premine, no treasury and no developer allocation.

Genesis SHA256d ID:
`e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3`.
Time `1796101200`, version 1, bits `0x1f00ffff`, nonce 26616.
[Complete identity and launch constraints](mainnet-v1.0.0.md) are authoritative.
Mainnet P2P/RPC ports are 27777/27776 and address HRP is `mca`.

## Custody and recovery

Native mixed v2/v3 PSBT v0 workflows, independent group owners, full-byte fees,
grouped change, single-owner RBF and encrypted full-wallet recovery have executable
local qualification. Each independent key/group signs separately. External grouped
hardware signing, descriptor-only or seed-only range recovery, alternate sighashes
and PSBT v2 are not offered as equivalent interfaces.

An older backup can omit issued grouped addresses and repeat them on subsequent
issuance. Restored native PQ wallets now receive a warning through the shared
restore path used by RPC and Qt. This also covers backups made before the first
grouped address. The warning does not detect staleness or prevent rollback.
Unlock and rescan recover authenticated known ranges only. Follow the
[backup/recovery procedure](mercaweave-backup-recovery.md).

## Version and packaging

Public application metadata reports v1.0.0; `getnetworkinfo.version` uses Mercatura's
numeric application version rather than the inherited compatibility number.
Internal wallet/database and protocol versioning remain unchanged. The mainnet
qualification preset disables the public-testnet-only GUI lock. Historical testnet
workflows, releases, identities and activation schedules are preserved.

Current [release preparation](release-process.md) distinguishes local Linux build
checks from Windows/macOS execution, signed packaging and final private CI. The
[historical testnet overview](../README-testnet-v0.1.4.md) retains prior facts;
upstream release notes under `release-notes/` remain provenance, not Mercatura
launch instructions.
