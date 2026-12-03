# Mercatura Core v1.0.2 release notes

These notes describe the v1.0.2 source preparation. The qualified wallet repair
restores inherited Bitcoin Core wallet behavior for authenticated MercaWeave
ownership. Release publication, tags and packaging are separate approved steps;
these notes do not claim that a package has been published.

## Wallet and Qt repair

- Existing encrypted wallets without a public monitoring certificate require
  one successful ordinary unlock to authenticate their grouped records and
  persist the certificate. Relocking then removes private signing authority
  while retaining verified public ownership.
- Subsequent locked restarts recognize known grouped outputs before loading
  wallet transactions. Balances, transaction history and coin control persist,
  and normal chain notifications recognize new receipts while locked.
- Authenticated ownership changes refresh the initial Qt balance snapshot,
  transaction rows, Overview history, open coin control and pending owned
  custom change without requiring networking or a new block. Historical
  recovery does not announce old receipts as new incoming payments.
- Automatic background recovery uses a durable chain cursor and bounded scans,
  catches up the mempool and retries incomplete ranges after restart or reorg.
  It continues while locked. Required unavailable block data leaves recovery
  pending with an explicit error; the cursor does not skip the missing range.
- Inherited numeric balances, private-key unlock prompts, synchronization
  indicators, foreign-change confirmation and explicit rescan progress remain.
  A wrong passphrase retains its existing error; authenticated metadata failure
  has a distinct diagnostic and leaves private authority locked.

The public certificate adds wallet-local verification using the existing
ML-DSA-65 primitive under a separate context. It does not replace seed decryption,
the original MAC and derivation checks, or transaction signing authorization.
Consensus, monetary rules, cryptographic primitives, P2P wire protocols and
wallet-encryption formats are unchanged.

## Completed local qualification

The operator reported native Windows manual wallet qualification passing all
13 checks, including migration of the existing encrypted mainnet wallet, locked
restart, persistent balances/history, coin control, address generation, sending,
receiving while locked and normal peer connectivity. The 23 modified production
files match the qualified native Windows implementation byte-for-byte.

All six local functional suites passed: `mercatura_mercaweave.py`,
`mercatura_mercaweave_recovery.py`, `mercatura_mercaweave_multinode.py`,
`mercatura_mercaweave_custody.py`, `wallet_mercatura_pq_encryption.py` and
`mercatura_wallet_historical_recovery.py`. The custody suite passed its original
failing seed `8839069858820389135` after a test-only correction that waits for
automatic recovery rather than racing it with an explicit rescan. Security
assertions, stale-range rescans and the real independent-node recovery spend
remain intact. Previously completed Linux core and Qt qualification is recorded
in the [recovery documentation](mercaweave-backup-recovery.md).

Release preparation rebuilt the seven current manpage binaries from the
committed v1.0.2 metadata, verified their version output, and regenerated the
seven matching manpages. The focused `mercatura_network_identity.py` regression
passed on mainnet, testnet, signet and regtest, including numeric version 10002
and peer subversion `/MercaturaCore:1.0.2/`. The completed wallet suites were not
rerun for these metadata checks.

The release CI scope is the standard eight jobs only. No additional extended
qualification workflows or automated CI polling are part of this preparation.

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
Authentication and automatic recovery cover known ranges only. Unlocking is
not a recovery-completion barrier: inspect `getwalletinfo` and wait for catch-up
completion and scan idleness before requesting an explicit rescan. Follow the
[backup/recovery procedure](mercaweave-backup-recovery.md).

## Version and packaging

Public application metadata reports v1.0.2 and `getnetworkinfo.version` is 10002.
The numeric application version is separate from the inherited compatibility
number. Upstream `CLIENT_VERSION` remains 31.1.0; internal wallet/database and
protocol versioning and copyright year remain unchanged. The mainnet
qualification preset disables the public-testnet-only GUI lock. Historical testnet
workflows, releases, identities and activation schedules are preserved.

Current [release preparation](release-process.md) distinguishes local Linux build
checks from Windows/macOS execution, signed packaging and the standard eight-job
CI qualification. The [historical testnet overview](../README-testnet-v0.1.4.md)
retains prior facts;
upstream release notes under `release-notes/` remain provenance, not Mercatura
launch instructions.
