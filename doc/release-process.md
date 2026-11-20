# Mercatura v1.0.0 release qualification

This is the current Mercatura procedure. The [upstream process](release-process-upstream.md)
is retained as historical tooling guidance, not authority to update Mercatura
consensus or publish through Bitcoin infrastructure.

## Source and configuration

Qualify one exact committed revision on every platform. Preserve the permanent
[mainnet identity](mainnet-v1.0.0.md), monetary rules, public-testnet history and
network separation. Record source and toolchain hashes, configuration, commands,
logs and artifact checksums. Local preparation does not authorize publication,
a tag, remote CI or deployment; those steps need the owner's separate approval.

Use `cmake --preset mainnet-qualification` for the common GUI/wallet/test options.
It selects Release, `MERCATURA_PUBLIC_TESTNET_RELEASE=OFF` and
`ENABLE_ASSUME_ABORT=ON` for assertion-enabled test qualification. Supply each host's
normal dependency paths/toolchain. A stale build cache with the testnet-only
option enabled must not be reused as a mainnet package. PQ transport remains
mandatory on mainnet; the deprecated testnet enforcement option does not relax it.

Mercatura's public application version is `MERCATURA_VERSION`/`1.0.0` in CLI,
P2P subversion, RPC `getnetworkinfo.version` (10000), Windows resources, installer
and macOS plist. The upstream `CLIENT_VERSION`/CMake project version remains an
internal compatibility/database value; do not lower it to 1.0.0 or rewrite wallet
versioning. Protocol version and wallet database version are separate identities.

The assumption-abort option enables the existing assertion-gated dynamic test
determinism used by long synthetic mainnet unit histories. Ordinary node processes
never enable the dynamic flag and still verify real PoW. Real genesis vectors and
all functional signing remain real. Normal release builds default this option OFF;
final release-artifact qualification is separate from the assertion-enabled test
build. Release/RelWithDebInfo unit CI explicitly enables it without changing
difficulty, authorization, test selection or timeouts.

## Coordinated platform gates

- Linux x86_64: build daemon, CLI, Qt, wallet utilities and relevant tests. Install
  into a disposable prefix and check the executable/manpage names and versions.
  Use portable release flags; do not add host-only CPU tuning to general binaries.
- Windows x86_64: use the supported MSVC/vcpkg preset or the UCRT MinGW depends
  cross build. Apply the same mainnet options explicitly. Validate version resources,
  NSIS prerequisites, shortcut/URI arguments and DLL deployment on an actual Windows
  host. Cross-compilation alone does not prove native wallet/Qt behavior.
- macOS ARM64 and Intel: use the appropriate native or depends/Xcode SDK toolchain.
  Build Qt and deployment targets, check architecture and minimum macOS version
  against the plist, and inspect bundled libraries on the target host. Native ARM64
  headless CI does not certify Intel or either GUI package. SDK availability/licensing,
  code signing and notarization are separate owner-controlled gates.

CUDA/OpenCL are optional build/device paths. A CPU qualification does not certify
GPU execution; this phase must not start GPU mining. Document which backend each
candidate contains. Existing signed/public testnet packages and the pinned historical
macOS testnet workflow are not v1.0.0 mainnet build recipes.

## Validation and packaging

Run focused checks after each change, then obtain authorization for the final
private CI matrix on the exact final revision. Require Linux, Windows and macOS
build/test results, wallet backup/restore, v2/v3 signing and PQ transport. Keep
negative tests intact. Investigate cache, resource, toolchain and repository settings
before treating a CI exit code as a production defect.

The default witness-ingress functional deliberately mines three real mainnet
children. At the permanent starting difficulty this is expensive and stochastic;
it was not run during Phases 3–5. Plan that gate explicitly before final CI. Do not
silently skip it, weaken difficulty, or claim regtest coverage is its execution.
Current shared-path unit coverage and independent genesis checks are separate evidence.

Generate current manpages from the matching rebuilt binaries. Use a disposable
configuration/datadir for help/version probes. Check `mercaturad`, `mercatura-cli`
and `mercatura-qt` pages rather than shipping inherited Bitcoin pages under those
names. Legacy utility target names do not imply Bitcoin network defaults.

Prepare source archives from the committed tree with `git archive`, not a filesystem
copy that captures wallets, untracked release artifacts or local configuration.
Use an explicit version/source revision when staging an untagged candidate; Guix
supports `FORCE_VERSION` and `DISTNAME`. Keep artifacts private and unsigned unless
signing/publication is separately authorized. Never reuse old testnet checksums
or claims of official release status for a new build.

## Launch handoff

Record the genesis ID, complete configuration, verified backups, explicit bootstrap
peers and clock policy in the runbook. The December 1 genesis timestamp is not a launch
lock and has prelaunch restart restrictions. Apply the
[known-range recovery procedure](mercaweave-backup-recovery.md) before issuing
custodial deposit addresses. Final CI, platform packaging and owner approval must
precede any release tag, public installer, announcement or network deployment.
