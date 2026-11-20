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
claim that the software detected how old the backup is. Unlock encrypted wallets
to authenticate grouped records, then rescan available history. Cold locked
records are not authenticated grouped ownership; relocking after authentication
can retain public ownership while disabling signing.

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
