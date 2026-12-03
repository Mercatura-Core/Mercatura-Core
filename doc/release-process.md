# Mercatura v1.0.2 release preparation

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

Mercatura's public application version is `MERCATURA_VERSION`/`1.0.2` in CLI,
P2P subversion, RPC `getnetworkinfo.version` (10002), Windows resources, installer
and macOS plist. The upstream `CLIENT_VERSION`/CMake project version remains an
internal compatibility/database value at 31.1.0; do not lower it to the public
application version or rewrite wallet versioning. Preserve protocol versions,
database versions and copyright year. Protocol version and wallet database
version are separate identities.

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
macOS testnet workflow are not v1.0.2 mainnet build recipes. The separate macOS
packaging workflow remains pinned to v1.0.1 until dedicated packaging preparation
is approved. Do not use it unchanged to produce v1.0.2 artifacts.

## Validation and packaging

The wallet implementation has completed operator-reported native Windows manual
qualification (13/13 checks) and all six local functional suites. The
[recovery document](mercaweave-backup-recovery.md) records the coverage, source
parity and test-only custody sequencing correction. Preserve this qualified
production implementation. Do not unnecessarily repeat the completed suites;
version preparation needs focused application-version and network-identity checks.

The upcoming release CI qualification consists only of the existing eight jobs
in `.github/workflows/ci.yml`:

1. Runner selection metadata.
2. Linux native x86_64, headless.
3. Windows x86_64 UCRT cross-compile.
4. macOS ARM64 cross-compile.
5. macOS Intel x86_64 cross-compile.
6. macOS native ARM64.
7. Windows native x86_64 MSVC.
8. Lint.

After explicit push authorization, push the approved source only to `project` on
the existing `v1.0.1` branch. The branch push triggers standard CI. Do not open a
pull request: the current path filters would also trigger extended native-mining
and MercaWeave qualification workflows. Do not dispatch extra workflows or poll
CI automatically; the owner monitors all eight jobs manually. Preserve the
existing CI configuration and negative tests.

Do not begin release packaging until all eight jobs pass. Tags, a v1.0.2 branch,
release packaging and publication still require their own approval. Investigate
cache, resource, toolchain and repository settings before treating a CI exit code
as a production defect. Do not weaken difficulty, authorization or test selection
to obtain a passing result.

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
