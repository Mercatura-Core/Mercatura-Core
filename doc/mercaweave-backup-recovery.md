# MercaWeave backup and recovery safety

MercaWeave keys and address nonces derive deterministically from the native PQ
master seed, genesis domain, account, purpose, group and address index. Each
account/purpose has its own issued sequence; a group contains 64 addresses.
The authenticated wallet records, not a blockchain scan, determine the next
issued location. Standard v2 remains the normal wallet default.

## What a stale backup does

Restoring a valid older database rolls back its recorded issued sequences.
The next grouped issuance can repeat an address previously distributed after
that backup. This also applies when the backup predates the wallet's first
grouped address and therefore has no MercaWeave feature marker. Authentication
rejects tampered records; it cannot tell that an intact old database is stale.

The wallet does not claim ownership of unknown grouped ranges. Deposits to them
can be absent from its balance and transaction history even after a rescan.
Reusing an address can link deposits and assign the same invoice address to
different customers. It repeats the output commitment, address nonce and intended
signing key; it does not by itself compromise ML-DSA or introduce a new owner.
Group keys are already intentionally shared within a 64-address group.

The Phase 4 real-node test restored a stale backup, missed a still-unspent 5 MCA
deposit, and repeated its address on the next issuance. Explicit test-only
reissuance followed by rescan then recognized the coin. This does not establish
seed-only range discovery or a safe automatic recovery method.

## Safe issuance and backup

1. Create addresses with the native wallet on the correct network. Confirm its
   authenticated group account/purpose/group/address metadata.
2. Complete `backupwallet` after issuance and before handing out an address or
   invoice. Include receive, change, mining and additional account ranges.
3. Keep protected, versioned full-wallet backups and an independent issuance
   journal. Record the highest issued location per account/purpose and the
   applicable genesis identity. Never put private seeds in public logs.
4. Keep the passphrase and encrypted backup accessible under the custodian's
   recovery controls. Test restoration with disposable copies and sufficient
   historical block data before relying on the procedure.

A coherent backup must contain the native encrypted seed envelope and wallet
master-key records, authenticated group records (network/derivation version,
account/purpose/group/address, public key, nonce and MAC), required markers and
feature bit, plus native-v2 ownership locators/counters. Transaction history can
be rebuilt by rescan only for ownership the wallet can establish and only when
its relevant block history is available.

## Safe restoration

Restore a copy into an isolated datadir on the correct network. Preserve the
original backup. Treat the restore warning as a known-range limitation, not a
claim that the software detected how old the backup is. A backup with a valid
public monitoring certificate recognizes its authenticated known ranges while
locked and recovers available history automatically. A legacy encrypted backup
without that certificate needs one successful ordinary unlock to authenticate
its grouped records and persist the certificate. It can then be relocked while
automatic recovery continues; signing still requires private authority.

Inspect `getwalletinfo` before treating the inventory as complete. Authentication
and catch-up must both be complete, and `pq_group_catchup_error` must be empty.
An explicit `rescanblockchain` shares the automatic worker's rescan reservation.
Wait for `pq_group_catchup_pending: false` and `scanning: false` before starting
an explicit scan; unlocking alone does not establish recovery completion.

Before issuing any new grouped address, reconcile the backup with the external
issuance journal and newer authenticated backups. If any range is missing, stop
issuing addresses and reconcile it under a separately reviewed recovery plan.
Do not blindly regenerate addresses for new customers, assume a plausible balance
is complete, edit database counters/MACs, or import generic Bitcoin descriptors.
The current native interface has no grouped seed-only or arbitrary missing-range
recovery/import workflow. Automatic rollback prevention would require trusted
external state or a new design; the current warning does not provide it.

A wallet restored by copying `wallet.dat` directly or loaded from an old datadir
has the same limitation, even if it did not pass through the restore dialog/RPC.
No warning can prove the absence of later issuance. A lost or spent coin is not
recovered merely by recognizing its address; normal chain membership, maturity
and authorization checks still apply.

## v1.0.2 locked monitoring and inherited Qt wallet behavior

The reference is the inherited Bitcoin Core v31.1 implementation in the source
import, commit `8337761`. Its Overview balance formatting, transaction table,
private-key unlock boundary, synchronization indicators and explicit rescan
progress are retained. Mercatura's public ownership index must be ready before
wallet transactions are loaded; rebuilding only a Qt balance cache cannot fix
cold-start ownership or incoming-payment detection.

### Public verification and private authority

`mercaturapqgroupmonitoring` stores a versioned ML-DSA-65 public key and signature
under the separate `Mercatura/PQGroupMonitoring/v1` context. The signed message
is the complete serialized grouped record set: format and derivation versions,
network genesis, ordered issued records and existing seed-authenticated MAC.
No balance, transaction cache, private key, child seed or signing randomness is
stored in this certificate.

The verifier does not accept a certificate-selected public key on its own. Its
native PQ commitment must already exist in the wallet's independent native key
locator map. This map is the wallet's public trust anchor, just as inherited
wallet public descriptors establish the wallet's monitoring identity. A wallet
that has issued only grouped addresses reserves one internal native key when
first establishing its certificate. Its locator, derivation counter, group
records, presence marker, wallet flag and certificate commit together. An
existing native wallet key is reused whenever available; no external receiving
address or grouped derivation counter changes for migration.

This is authentication relative to the wallet's public identity, not protection
against replacement of the entire wallet or coordinated substitution of its
public trust anchors. Public wallet metadata and backups retain the inherited
wallet-file trust boundary. A valid signature made with an unrelated key must
be rejected. A valid old backup remains an old backup: signatures cannot prove
that no later addresses were issued. Existing backup and range rollback limits
above continue to apply.

On locked startup, network and structural validation, the independent native
commitment and the certificate signature are checked before grouped ownership
is published and wallet transactions are indexed. Altered signed records or an
invalid certificate fail wallet loading. A certificate never enables signing.
On unlock, the encrypted seed still has to decrypt and pass its seed check; the
original group MAC, every deterministic grouped record and the certificate
signer's derivation from that seed must also verify. Transaction signing retains
its existing private-key, prevout, maturity and consensus checks. Temporary
private keys, child seeds and randomness are cleansed. Relocking retains only
public monitoring data.

### Existing encrypted wallets

Legacy encrypted wallets have no publicly verifiable ownership certificate.
They require one successful ordinary unlock to verify the original MAC and all
derivations and persist the certificate. Incorrect passphrases and corrupted
metadata cannot create certificates. Migration storage failures report an error
and leave private authority locked. The migration adds public records and does
not delete existing wallet transactions or grouped records. Subsequent cold
startups and incoming-payment monitoring require no unlock.

Before that one-time migration, legacy grouped ownership cannot safely be
inferred from unsigned metadata. The inherited out-of-sync icons remain visible
and RPC accounting continues to report the authentication failure. No automatic
unlock prompt, balance-replacement text or added history banner is used.

### Accounting and Qt behavior

The initial Qt balance snapshot comes directly from the verified core wallet,
including when views are constructed before the balance timer starts. Overview
and Send use the inherited numeric balance formatting. Verified transaction
history and coin control use the normal ownership index while locked. Existing
ownership notifications still refresh balances, reconstruct transaction rows and
refresh open coin control and pending custom change after migration.

Background recovery retains its separate durable chain cursor, bounded replay,
mempool catch-up, restart/reorg retry and historical-notification suppression.
Only this automatic worker suppresses `ShowProgress`; explicitly requested and
ordinary inherited rescans retain their normal progress signals. Both inherited
Overview out-of-sync icons remain visible while authentication or accounting
recovery is incomplete, in addition to their ordinary chain-sync behavior.
No replacement widgets, banners, dialogs or controls are added.

After public ownership verification, RPC balance and history queries return the
currently verified core accounting while catch-up proceeds, matching Qt.
`getwalletinfo` continues to expose authentication, recovery and recovery-error
state; the normal wallet tip alone never establishes recovery completion.
No displayed or cached balance serves as spending authority.

### Incoming payments and durable catch-up

While group authentication is pending, the ordinary transaction ownership gate
continues to reject transactions not otherwise owned. The secure recovery
mechanism is a separate optional database record, `mercaturapqgroupcatchup`,
containing a block locator. Ordinary wallet-tip progress cannot advance this
boundary while ownership or recovery is pending. This prevents shutdown, flush,
backup and restart from losing the interval of potentially missed deposits.
No untrusted candidate is credited or added as an owned transaction.

After authentication, the wallet scheduler recovers bounded ranges of at most
128 blocks using the existing rescan engine and its authenticated script filter
when available. Each range overlaps the previous endpoint. A locator resolves
to the active-chain common ancestor after a reorganization. The cursor advances
only after successful transaction persistence and complete range scanning.
Database failures and interrupted ranges keep the old boundary; retries rewrite
wallet transactions even when a previous failed write left an in-memory entry.
Transaction IDs provide idempotent insertion. Completion also enumerates the
current mempool through the existing wallet notification path.

An older wallet without this optional record recovers conservatively from
MercaWeave activation rather than assuming its ordinary wallet tip proves group
completeness. Subsequent loads use the durable locator. This may scan a larger
range once for a legacy wallet, but does not require a full preactivation chain
scan. Backups retain their existing issued-range limitation: no recovery can
discover group addresses absent from the authenticated backup metadata.

Pruned or unreadable required blocks leave recovery pending with an explicit
`pq_group_catchup_error`; the cursor never skips the unavailable interval.
Restore the required block data to permit recovery. Aborted or shutdown scans
also leave pending recovery and resume automatically. The worker uses only
public ownership information, reserves the existing wallet rescan slot, and
never needs the private seed to remain unlocked. Replayed transactions refresh
Qt through snapshot resets rather than new-receipt events; replay also suppresses
external `walletnotify` commands. Live payments arriving during blockchain
recovery retain their normal notifications, including Standard PQ Witness V2
payments. Synchronous mempool replay is distinguished from live callbacks while
holding the wallet lock.

### Authentication diagnostics

A wrong wallet passphrase continues to return RPC `-14` and the existing Qt
incorrect-passphrase message. A group metadata MAC, network or derivation failure
after native seed decryption is instead reported as a PQ group metadata
authentication failure (RPC `-4`, and a distinct Qt error), both when unlocking
and when changing the passphrase. Authentication failure does not publish
ownership or allow recovery. Structurally invalid records may be rejected earlier
during wallet loading as corrupt metadata.
No wallet encryption format or group authentication algorithm changes.

### Qualification and custody sequencing

Native Windows manual wallet qualification passed all 13 checks, as reported by
the operator. This includes migration of the existing encrypted mainnet wallet,
locked restart, persistent balances and transaction history, coin control,
address generation, sending, receiving while locked and normal peer connectivity.
Development tooling did not access the operational wallet or its backups.

The primary WSL repository compiled successfully. All six local functional
suites passed against disposable regtest wallets:

- `mercatura_mercaweave.py`
- `mercatura_mercaweave_recovery.py`
- `mercatura_mercaweave_multinode.py`
- `mercatura_mercaweave_custody.py`
- `wallet_mercatura_pq_encryption.py`
- `mercatura_wallet_historical_recovery.py`

The custody suite passed with the original failing seed
`8839069858820389135`, with 60 passing evidence checks. Its existing five
unsupported classifications and one not-tested classification remain explicit;
these are not claims of additional supported interfaces.

The custody failure was an outdated sequencing assumption: after unlock, the
test immediately requested an explicit scan while the scheduler held the
inherited wallet rescan reservation. The automatic scan completed normally.
The test now waits deterministically for catch-up completion and scan idleness,
and fails if recovery reports an error. It also waits after vault restart and
before the stale-backup explicit scan. Both stale-range rescans, the real
independent-node recovery spend, and the security assertions remain intact.
No fixed sleep delay or production lifecycle change was needed.

All 23 modified production files were compared byte-for-byte with the qualified
native Windows source at `C:\mercatura-msvc-ci\source-v1.0.1` and matched. The
subsequent custody correction is test-only. A broader comparison of 2,611 tracked
source, build and resource files found only the expected Git archive expansion
of `GIT_COMMIT_ID` in `src/clientversion.cpp`.

Previously recorded Linux GCC 12 Release qualification passed 69 selected core
cases (2,094 assertions): wallet (41), encryption persistence (11), PSBT (9) and
spending (8). The complete Qt suite passed 23 checks with no failures or skips.
These completed suites were not repeated for release documentation preparation.
The earlier sandbox-blocked functional and Windows-tooling attempts are
superseded by the completed functional and operator-reported native Windows
qualification above.

`git diff --check` passed. No consensus, cryptographic primitive, P2P protocol,
wallet-encryption format or private signing boundary changed. The new public
monitoring certificate is wallet-local metadata using the existing ML-DSA-65
primitive under its separate context.

Remote CI qualification and release packaging remain separate, future steps.
The approved CI scope is only the standard eight jobs; no extended qualification
workflows or automated CI polling are part of this release preparation.
