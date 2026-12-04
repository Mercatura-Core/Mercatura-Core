# Mercatura Core v1.0.3 stabilization — local qualification

This is the intended release designation, superseding v1.0.2-hf1 for this work.
Linux and native Windows incremental
builds and targeted local qualification are recorded in
`artifacts/v1.0.3-independent/continuation-report.txt`. Prior qualification applies
only to the source/binary snapshots named in its evidence. RPC development
is deferred to v1.0.4; this change adds no recovery RPC or loading interface.

The existing wallet migration remediation and authentication requirements remain
in place. Native PQ issuance now removes an unpublished locator on unsuccessful
exit, including a database exception, while advancing its counter only after
commit. MiningPage now guards WalletModel and ClientModel lifetime, stops its
timer and detaches from the shared session on wallet destruction, and checks
page/model survival after unlock and modal address dialogs. Address-error message boxes use guarded parent-owned heap
storage so page destruction during their modal loop cannot delete a stack object. Detaching a page
does not stop another wallet's miner.

## Encrypted stale-certificate limitation

An encrypted wallet with a stale or invalid grouped public monitoring certificate
is rejected during locked loading. The current interface cannot obtain its
private seed before that rejection, so `walletpassphrase` cannot repair this
case after a failed `loadwallet`. This remains a fail-closed compatibility
limitation in the v1.0.3 candidate.

A genuine released sequence demonstrated the limitation:

1. A synthetic encrypted mixed wallet created by v1.0.0 had no monitoring
   certificate. Loading and normally unlocking it in released v1.0.2 created one.
2. After a clean lock/unload/shutdown, released v1.0.0 loaded and unlocked the
   wallet and issued another MercaWeave address. It updated the grouped records
   and their seed-authenticated MAC, while retaining the unknown certificate.
   A grouped spend and confirmation also succeeded.
3. Released v1.0.2 then rejected `loadwallet` with `Wallet corrupted`.
   The failed load left every logical database record unchanged.

This is a bounded rollback-triggered case; it does not imply every encrypted
wallet is affected or that every corruption error has this cause. Valid
certificates retain locked ownership monitoring. Legacy encrypted wallets with
no certificate migrate after successful ordinary unlock. Plaintext stale-prefix
recovery requires the authenticated seed, correct network/MAC/derivations, an
independently bound native signer, and an exact valid earlier signed prefix.
None of these checks is relaxed for encrypted wallets.

## Demonstrated recovery procedure and its limits

The following procedure was demonstrated previously on a separate disposable
copy of that synthetic wallet, using the released v1.0.0 binary. It has not been
repeated for this implementation and is not evidence of forward recovery in
v1.0.3 or a general recommendation to downgrade an operational wallet.

1. Preserve the original wallet and chain data with the node stopped. Use a
   separate recovery copy and the verified released v1.0.0 binary with compatible
   chain data. The demonstration used isolated regtest only, disabled networking,
   loopback RPC, and no real funds or operational wallets.
2. Load the copied wallet in v1.0.0 and unlock normally with the correct
   passphrase. Confirm that the rollback-issued address is recognized as owned.
   No certificate deletion, replacement, forgery, or direct record edit is part
   of this procedure. Do not expose the passphrase through shell history or logs.
3. **Rescan after unlocking**, starting at height 0 in the demonstration, and
   wait for completion. This was necessary to discover/select the historical
   grouped change output; selection before this scan failed.
4. Check recovered outputs and signing authority. The demonstration constructed
   a PSBT with an explicit recovered grouped input and the supported
   `changeAddress` option, processed and finalized it, and confirmed the spend
   on the isolated synthetic regtest chain.
5. Create a backup using `backupwallet`, unload, and shut down cleanly. Keep the
   original and recovery copies. A backup retains the stale certificate and
   **does not make this wallet forward-loadable** in v1.0.2 or the v1.0.3 candidate.

The demonstrated outcome was recovered ownership, unlocked signing, a confirmed
synthetic spend, and a successful backup. Older software has its own compatibility
limits; this procedure does not establish a safe general-purpose production
downgrade, a restored forward-compatible certificate, or recovery from unrelated
corruption. New authenticated forward-recovery machinery remains deferred.

The prior evidence is preserved at
[discovery-report.txt](../../artifacts/blocker-discovery/discovery-report.txt),
[released sequence](../../artifacts/blocker-discovery/encrypted-released-results-v3.json),
and [post-unlock/rescan recovery](../../artifacts/blocker-discovery/encrypted-released-recovery-results.json).
The corresponding local harnesses are
[encrypted_released_workflow_v3.py](../../artifacts/blocker-discovery/encrypted_released_workflow_v3.py)
and [encrypted_released_recovery.py](../../artifacts/blocker-discovery/encrypted_released_recovery.py).
These paths describe retained local evidence; they are not newly executed tests
or a permanent historical CI lane.

## Qualification still required

Local build and targeted regression outcomes, including any initial failures and
reruns, are recorded in the continuation report and checksum manifests. GitHub CI
qualification of an approved commit and native macOS compilation, affected tests,
and ordinary Quit/manual GUI qualification remain required. Durable checksum-pinned
historical wallet replay coverage remains deferred. The encrypted stale limitation
above remains an explicit release support boundary.
