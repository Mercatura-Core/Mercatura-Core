# Mercatura local CI

Run from a WSL2 Ubuntu checkout on the Linux filesystem, rather than `/mnt/c`:

```sh
./ci/mercatura-local-ci.sh --help
./ci/mercatura-local-ci.sh --job linux-native
```

The runner defaults to four build/test workers, runs major jobs sequentially,
never dispatches GitHub Actions, and never pushes commits. Existing builds,
wallets, node directories, and caches are not deleted. All local CI state belongs
under `work/local-ci/` (already ignored by Git).

## Audit of official CI

Audited `.github/workflows/ci.yml`, `ci/test_run_all.sh`, all selected
`ci/test/00_setup_env_*.sh`, `01_base_install.sh`, `02_run_container.py`,
`03_test_script.sh`, `.github/actions/`, `ci/*imagefile`, lint installation and
entry points, CMake configuration/presets, `depends/` and `vcpkg.json` at
`76269c6cbdce756c4df0a260d95bccd0dfb07025` on `v1.0.0`.
No production code was changed during the audit.

### Coverage matrix

| Official job | Environment and compiler | Build and dependencies | Local coverage |
| --- | --- | --- | --- |
| Linux native x86_64, headless | Linux Docker; Ubuntu 24.04; distribution GCC 13 | depends; RelWithDebInfo; wallet, unit tests, bench and fuzz binary; GUI, ZMQ, USDT, IPC off; assume abort ON; install | WSL native build and execution with host GCC; Docker required for compiler parity |
| Windows x86_64 UCRT cross-compile | Linux Docker; Debian trixie; `g++-mingw-w64-ucrt64` | `HOST=x86_64-w64-mingw32ucrt`; `dev-mode`; IPC and USDT off; reduced exports; deploy including NSIS | Cross build and packaging only; no Windows runtime tests |
| macOS ARM64 cross-compile | Linux Docker; Debian trixie; distribution Clang/LLD/LLVM 19 | `HOST=arm64-apple-darwin`; `dev-mode`; USDT, tests, bench, fuzz binary off; reduced exports; deploy | Cross build and packaging; requires matching Apple SDK; no macOS runtime tests |
| macOS Intel x86_64 cross-compile | Same as ARM64 | `HOST=x86_64-apple-darwin`; otherwise same flags | Same limitations; native Intel testing requires an Intel Mac/VM |
| macOS native ARM64 | `macos-15`; Apple Clang and Homebrew | Ninja Release; GUI, ZMQ, IPC off; wallet, tests, assume abort ON | Requires native ARM64 macOS; cross compilation cannot validate assertions or filesystem behavior |
| Windows native x86_64 MSVC | `windows-2025-vs2026`; Visual Studio 18 2026 | `vs2026` preset; Release; vcpkg `wallet;tests`, no default features; GUI, ZMQ, IPC off; assume abort ON | Requires native Windows; use the documented PowerShell procedure |
| lint | Linux Docker; Ubuntu 24.04 | `ci/lint.py`, `ci/lint/06_script.sh`, Rust lint runner and Python linters | Docker lint job includes repository formatting checks |
| [meta] determine runners | Ubuntu slim, Bash | Selects Warp only for `bitcoin/bitcoin`, otherwise GitHub-hosted runners | Hosting metadata; no source validation to reproduce |

The matrix jobs call `./ci/test_run_all.sh` with `FILE_ENV` selecting the row.
`00_setup_env.sh` defaults to all available CPUs, `BOOST_TEST_RANDOM=1`,
`CCACHE_MAXSIZE=2G`, and test timeout factor 40. `03_test_script.sh` builds depends
with `LOG=1`, then configures with `CMAKE_COMPILE_WARNING_AS_ERROR=ON`,
`BUILD_BENCH=ON`, `BUILD_FUZZ_BINARY=ON`, the depends toolchain, an isolated install
prefix and `-Werror=dev`, followed by the row's flags. It builds `all install`
for Linux and `all deploy` for cross builds. CTest uses a 2400-second timeout;
the functional runner uses the timeout factor 40 and `--failfast`. The local
native runner executes the full suites without stopping at the first failure.
Cross rows explicitly set both runtime test switches false. Building a fuzz
binary is not a fuzz-corpus test run.

Native macOS runs CTest and the functional runner with three workers. Native
Windows runs both with four workers, plus 20 repetitions of
`cpu_miner_tests/six_worker_v2_logic_and_version_turnover` with
`--catch_system_error=no --log_level=message` before the unit suite.
These native workflow steps do not enable compiler warnings as errors.

### Dependencies, toolchains and caches

Official Linux/container base packages are `build-essential pkgconf curl
ca-certificates ccache python3-dev rsync git procps bison e2fsprogs cmake
ninja-build`. Windows adds UCRT GCC and NSIS; macOS cross adds `clang lld llvm zip`.
The checked-in depends recipes pin archives with SHA256 checksums, including
Boost 1.90.0, libevent 2.1.12-stable, SQLite 3500400 (3.50.4), Qt 6.8.3 and
Cap'n Proto 1.3.0. Recipes and patches, rather than a second dependency list,
remain authoritative. Darwin requires Xcode 26.1.1 build 17B100's extracted SDK
and libc++ headers; `depends/hosts/darwin.mk` specifies deployment/SDK version
14.0. The official SDK download has no independent archive checksum in
`01_base_install.sh`.

MSVC uses the `vs2026` CMake preset, vcpkg baseline
`120deac3062162151622ca4860575a33844ba10b`, and the libevent 2.1.12#7 override.
Native macOS installs `cmake boost pkgconf libevent ninja` with Homebrew; this
workflow does not pin Homebrew package versions. The repository requires C++20,
CMake 3.22 or newer and Python 3.10 or newer. Assertions remain enabled by the
build system even in Release. `ENABLE_ASSUME_ABORT=ON` additionally enables
checks which normal optimized builds may omit; it is a separate behavior.

Lint pins Python 3.10.14, lief 0.16.6, mypy 1.19.1, pyzmq 27.1.0, ruff 0.15.5,
vulture 2.14, ShellCheck 0.11.0 and mlc 1.2.0. Cargo dependencies use the checked-in
lockfile. Distribution packages and the pyenv checkout are not pinned by the
workflow. Its Rust runner invokes the repository's full lint suite, including
whitespace/newline checks. There is no separate clang-format job in `ci.yml`.

GitHub caches ccache per container with a run-ID key and prefix fallback;
depends sources and built packages use a hash of the depends tree and selected
environment script, also with prefix fallbacks. Previous-release binaries use
a hash of `test/get_previous_releases.py`; these selected rows do not request
previous releases. Cache writes are limited to pushes to the default branch.
Buildx uses the GitHub Actions cache backend (Warp's endpoint for Warp runners),
`--load`, and cache export only on default-branch pushes. Local Docker caches
must use the local BuildKit store instead; no Actions credentials are needed.

The official launcher creates an IPv6 Docker network, grants
`LINUX_IMMUTABLE`, copies source into its container and uses ccache/depends
volumes or host bind mounts. Its image-pruning and host-home writes are reasons
not to invoke `DANGER_RUN_CI_ON_HOST` on a working development machine.
The GitHub-only `clear-files` action deletes hosted-runner software; it must not
be used on a personal PC.

### Audited local environment

The initial machine is WSL2 Ubuntu 22.04 x86_64, GCC 11.4, Clang 14, CMake
3.31.10, Ninja 1.10.1, ccache 4.5.1, Docker 29.1.3 and Buildx 0.30.1, with
13 GiB RAM, 4 GiB swap and approximately 914 GiB free. This differs materially
from the official Linux compiler. A GCC 11 is below the documented minimum and cannot establish official
GCC 13 warning cleanliness. Existing `build/` uses host Boost 1.74 and SQLite
3.37.2 with assume abort OFF; local CI uses its own build and checked-in depends.

## Official comparison baseline

The latest successful upstream `ci.yml` run for `v1.0.0` available during this
audit is [44474522209](https://github.com/Mercatura-Core/Mercatura-Core/actions/runs/44474522209),
created 2026-11-19 at 06:45:36 UTC, revision
`38ea09c2124b5a7849c8996bd5a6098c8a64df24`. All seven substantive jobs and the
runner-selection job passed. This was read through the GitHub API; no workflow
was dispatched. The origin repository API returned HTTP 404 with the available
CLI credentials; the configured `project` upstream was accessible.

That baseline predates current `ENABLE_ASSUME_ABORT=ON` workflow changes.
Do not treat its success as validation of HEAD. The private origin was three commits ahead of the initial local checkout.
After inspecting the complete diffs, the local branch was fast-forwarded to
`e5aa36d63fa9b8726b3c90e39b0c8bf3ea68039d` without creating or pushing a commit.
The intended targeted fixes are `42e635e` (const-reference structured binding
in the DGW startup test), `bf20c37` (explicit sparse flatfile close), and
`e5aa36d` (initialized chainstate for the PQ wallet atomic-failure fixture).
The older `187816a` locale fix and `ba016cf` seed-restoration fixture fix were
already present but are separate changes. Native Windows/macOS validation
remains necessary; cross compilation cannot validate their runtime assertions.

## Prerequisites and setup

Use an x86_64 Ubuntu WSL2 installation with Python 3.10+, Git, CMake 3.22+,
GCC 12.1+ (or Clang 17+), GNU Make, ccache and pkg-config, as specified in
[the dependency guide](dependencies.md). Ubuntu 24.04 brings the
native compiler closer to official CI. Ubuntu 22.04's default GCC 11 and
Clang 14 are below the documented compiler minimums; native preflight rejects
them before building. Use a supported installed compiler explicitly or the
Linux Docker job. Install prerequisites yourself; the
runner does not change the host package manager:

```sh
sudo apt update
sudo apt install build-essential pkgconf curl ca-certificates ccache python3-dev \
  rsync git procps bison e2fsprogs cmake ninja-build autoconf automake libtool
```

On Ubuntu 22.04, a user-installed current CMake can be useful. The runner keeps
Python's original user package base available even while using an isolated
HOME, so pip-installed CMake continues to work.

Docker jobs require Docker Engine or Docker Desktop's WSL integration and the
Buildx plugin. Verify `docker info` and `docker buildx version`. Docker access
must already work for your user. Container package installation occurs inside
the image, not on the host. Building dependencies and images initially needs
network access; warmed builds can reuse cached archives and layers.

### Native Windows MSVC validation

Use a Windows checkout on NTFS and Developer PowerShell for Visual Studio 2026
with the Desktop development with C++ workload, CMake, Git, Python 3.10+ and
vcpkg. CMake must support the `Visual Studio 18 2026` generator; the general
3.22 project minimum alone is insufficient for that preset. See
[the MSVC setup guide](build-windows-msvc.md). Running these commands
in WSL or using MinGW is not MSVC validation. Use a dedicated directory, and
keep a transcript. In the repository root:

```powershell
$ErrorActionPreference = 'Stop'
$jobs = 4
$base = Join-Path (Get-Location) 'work/local-ci/windows-msvc'
New-Item -ItemType Directory -Force $base | Out-Null
$ciRun = Join-Path $base ('runs/' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + $PID)
New-Item -ItemType Directory -Force $ciRun | Out-Null
Start-Transcript -Path (Join-Path $ciRun 'job.log')
$ciTimer = [Diagnostics.Stopwatch]::StartNew()
$ciResult = 'FAIL'
$ciStage = 'setup'
$originalTemp, $originalTmp = $env:TEMP, $env:TMP
$env:TEMP = $env:TMP = Join-Path $base 'tmp'
New-Item -ItemType Directory -Force $env:TEMP | Out-Null
function Invoke-CI {
    param([string]$Exe, [Parameter(ValueFromRemainingArguments=$true)][string[]]$Arguments)
    Write-Host ('+ ' + $Exe + ' ' + ($Arguments -join ' '))
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed with exit code $LASTEXITCODE" }
}
try {
    Invoke-CI git @('rev-parse', 'HEAD')
    Invoke-CI git @('status', '--short')
    Invoke-CI cmake @('--version')
    Invoke-CI python @('--version')
    # cl without a source prints its compiler version; exit 2 is expected here.
    & cl 2>&1 | ForEach-Object { Write-Host $_ }
    if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = $env:VCPKG_INSTALLATION_ROOT }
    if (-not $env:VCPKG_ROOT) { throw 'Set VCPKG_ROOT to an existing vcpkg checkout' }
    $build = Join-Path $base 'build-assume-on'
    $ciStage = 'configure'
    Invoke-CI cmake @('-B', $build, '--preset', 'vs2026',
        '-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON',
        '-DVCPKG_MANIFEST_FEATURES=wallet;tests', '-DBUILD_GUI=OFF',
        '-DENABLE_ASSUME_ABORT=ON', '-DWITH_ZMQ=OFF', '-DENABLE_IPC=OFF')
    $ciStage = 'compilation'
    Invoke-CI cmake @('--build', $build, '--config', 'Release', '--parallel', "$jobs")
    $ciStage = 'test'
    1..20 | ForEach-Object {
        Write-Host "Turnover regression $_/20"
        Invoke-CI (Join-Path $build 'bin/Release/test_bitcoin.exe') @(
            '--run_test=cpu_miner_tests/six_worker_v2_logic_and_version_turnover',
            '--catch_system_error=no', '--log_level=message')
    }
    Invoke-CI ctest @('--test-dir', $build, '-C', 'Release', '--output-on-failure',
        '-j', "$jobs", '--output-junit', (Join-Path $ciRun 'unit.xml'))
    Invoke-CI python @((Join-Path $build 'test/functional/test_runner.py'),
        "--jobs=$jobs", '--tmpdirprefix', (Join-Path $base 'functional'))
    $ciResult = 'PASS'
} finally {
    $ciTimer.Stop()
    @{job='windows-msvc'; status=$ciResult; stage=$ciStage; seconds=$ciTimer.Elapsed.TotalSeconds} |
        ConvertTo-Json | Set-Content (Join-Path $ciRun 'report.json')
    Write-Host "Result: $ciResult; elapsed $($ciTimer.Elapsed)"
    $env:TEMP, $env:TMP = $originalTemp, $originalTmp
    Stop-Transcript
}
```

CTest exercises the fixed flatfile and PQ wallet cases as part of the whole
suite. For targeted diagnosis, run `test_bitcoin.exe` with
`--run_test=flatfile_tests,wallet_tests/mercatura_pq_seed_restore_sequence_and_spendability`
and `--log_level=test_suite`, preserving the exit code. Keep these results
separate from UCRT cross-compilation. For a normal optimized build, use a new
`build-assume-off` directory with `-DENABLE_ASSUME_ABORT=OFF`; do not overwrite
the assume-on cache or call its results equivalent.

### Native macOS validation

Use an ARM64 Mac with macOS 15 and Apple command-line developer tools for the
closest match. See [the macOS guide](build-osx.md). The dedicated `ci/test`
`mac_native` environment is an inherited dev-mode configuration; `ci.yml` uses
the following direct headless configuration instead. From the repository root:

```sh
brew install cmake boost pkgconf libevent ninja
bash -o errexit -o pipefail <<'MAC_CI'
jobs=4
base="$PWD/work/local-ci/macos-native"
mkdir -p "$base/tmp"
export TMPDIR="$base/tmp"
ci_run="$base/runs/$(date +%Y%m%d-%H%M%S)-$$"
mkdir -p "$ci_run"
exec > >(tee "$ci_run/job.log") 2>&1
ci_start=$(date +%s)
trap 'ci_exit=$?; ci_elapsed=$(( $(date +%s) - ci_start ));
  printf "{\"job\":\"macos-native\",\"exit_code\":%s,\"seconds\":%s}\n" "$ci_exit" "$ci_elapsed" > "$ci_run/report.json";
  cat "$ci_run/report.json"; exit "$ci_exit"' EXIT
git rev-parse HEAD
git status --short
sw_vers
xcrun clang --version
cmake --version
python3 --version
brew list --versions cmake boost pkgconf libevent ninja
cmake -S . -B "$base/build-assume-on" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_GUI=OFF -DWITH_ZMQ=OFF \
  -DENABLE_IPC=OFF -DENABLE_WALLET=ON -DBUILD_TESTS=ON \
  -DENABLE_ASSUME_ABORT=ON
cmake --build "$base/build-assume-on" --parallel "$jobs"
ctest --test-dir "$base/build-assume-on" --output-on-failure -j "$jobs" \
  --output-junit "$ci_run/unit.xml"
python3 "$base/build-assume-on/test/functional/test_runner.py" --jobs="$jobs" \
  --tmpdirprefix "$base/functional"
MAC_CI
```

Official macOS CI uses three workers; use `jobs=3` to reproduce its scheduling.
Tests use temporary regtest data; never supply a personal datadir. Native
macOS x86_64 coverage requires Intel macOS hardware or an appropriate VM;
the official native job covers ARM64 only. A Linux cross build or Rosetta
execution does not replace native ARM64 testing. Record the same focused
flatfile/PQ wallet regression results described for Windows if investigating
those failures. Keep assume-on and assume-off builds separate.

## Resource and cache management

Budget approximately 8–12 GiB RAM for a four-worker build and functional tests;
13 GiB available to WSL plus swap is workable. Heavy C++ translation units and
GUI dependency builds can require more. Reduce `--jobs` if the kernel kills a
compiler or WSL becomes unresponsive. The runner does not tune WSL memory,
swap, kernel settings, or Docker daemon configuration.

Reserve at least 12 GiB free for the native headless job; a complete matrix
with Qt, IPC tools, SDKs, packaging outputs, multiple compiler caches and image
layers can consume 60–100 GiB or more. These are planning estimates, not measured
upper bounds. Docker's storage may live in another WSL virtual disk, so check
both `df -h` and `docker system df`. Major jobs execute sequentially, while
`--jobs N` controls compilation and test parallelism inside each job.

Each native assume mode has an independent build, install prefix, dependency
work area, temporary test data and HOME under the dedicated CI workspace.
Existing checkout `depends/sources` and `depends/built` caches are copied into a
new native workspace once when available; they are never moved or removed.
The depends build validates archive checksums and manages its own package
hashes. Later runs use incremental compilation and ccache (2 GiB limit per
workspace). Changing a compiler may require selecting a new dedicated workspace
with `--directory work/local-ci-gcc13`; CMake caches compiler selection.

Inspect disk use with:

```sh
du -sh work/local-ci/*
docker system df
```

There is deliberately no cleanup/prune command. Retain failed functional-test
directories for investigation. If you choose to reclaim space, first identify
the exact CI-owned directory and confirm no run uses it; deleting builds,
caches, images or volumes is a separate, explicit user decision. The runner
never deletes the pre-existing `build/`, checkout depends work area, wallets,
blockchain data or Docker caches.

## Diagnostics and troubleshooting

Every completed run writes `report.md`, `report.json` and one combined log per
job below `work/local-ci/runs/<UTC timestamp>-<PID>/`. Reports contain per-job
status, failure category, exact argument vectors, working directories and
elapsed time. Job logs contain compiler/tool versions, CMake dependency
configuration, commands, compiler diagnostics and test output. Native CTest
also writes JUnit XML and retains `Testing/Temporary/LastTest.log` in its build
directory. Functional failures retain their dedicated temporary datadirs and
debug logs. Do not publish logs without reviewing their contents.

A nonzero command is a failure; missing tooling and unsupported platforms do
not count as a pass. Categories distinguish dependency builds, CMake configure,
compilation, tests, missing toolchains, unsupported native platforms,
infrastructure, insufficient resources and interruption. The exit status is
nonzero if any selected job fails. Available independent jobs continue after a
failure; a failed build does not run stale test binaries.

* **Dependency failure:** inspect the `make ... LOG=1` section and depends work
  logs. Check archive checksums, download connectivity, package prerequisites
  and target compiler. Do not bypass SHA256 validation.
* **Compilation failure:** inspect the first compiler diagnostic and the command
  in the job log. `CMAKE_COMPILE_WARNING_AS_ERROR=ON` is intentional for matrix
  builds. GCC 11 results do not establish GCC 13 warning cleanliness.
* **Test failure:** rerun the exact failing case from the dedicated build with
  its original assume mode. Check CTest's log or the preserved functional
  datadir. A normal build and `ENABLE_ASSUME_ABORT=ON` may exercise different
  checks; preserve both results without disabling assertions.
* **Missing toolchain:** install the prerequisites or select a machine with the
  required native toolchain. The runner never silently switches compiler or
  treats cross compilation as runtime validation.
* **Docker permission error:** verify Docker access from the same WSL shell;
  enable Docker Desktop WSL integration or arrange daemon access yourself.
  The runner does not change socket permissions or restart Docker.
* **Interrupted run:** rerun the same job/workspace to reuse compiled objects.
  An uncatchable process/host termination can leave a report at `RUNNING`;
  that status is incomplete, never a success. No cache cleanup is needed.

The runner's own reporting and locking checks can be run without building
Mercatura:

```sh
python3 ci/local/test_runner.py -v
```

### Linux validation findings

The first native attempt exposed a runner bootstrap defect: a pip-installed
CMake could not import its Python module after HOME isolation. Preserving the
original Python user package base fixed this without using the real HOME for
tests. A server restart then interrupted compilation; existing objects were
preserved and the build resumed.

The resumed GCC 11.4 build failed at `src/net_pq.cpp:462` with
`-Werror=stringop-overflow`, in the optimized `std::vector` insertion within
`PQTransport::SetMessageToSend`. This is an actual compilation failure under
the unsupported local host toolchain, separate from the reported GCC 13 bitset
warning. `doc/dependencies.md` requires GCC 12.1+ or Clang 17+; the runner now
rejects older native compilers early as a missing supported toolchain.
The diagnostic alone does not establish a runtime overflow. No warning was
suppressed and no transport/authorization behavior was changed to obtain a
pass. The failed run is retained under
`work/local-ci/runs/20261120T104644Z-6578/`.

The cached official Linux image resolves to
`sha256:dcfa83a72f9071b9786259b0c752f7ec8986212e10d1f2336ad39a0a0d82b1c3`,
with GCC 13.3.0 and CMake 3.28.3, matching the successful upstream compiler.
Use `--container-image ci_native_linux` only when that image already exists;
its actual immutable ID and complete package inventory are logged. The default
Docker path builds from the pinned base with the official package installer.
Base digests in `ci/local/images.json` were resolved on 2026-11-20 for
`linux/amd64`. A pinned base does not pin future apt repository contents;
retain the built image by ID for an exact compiler/package replay.

The initial dedicated IPv6 bridge resolved DNS but stalled outbound TLS on
this WSL installation. Host HTTPS worked. The optional `--docker-network host`
uses the host network without changing Docker configuration; it reduces network
isolation and is explicitly recorded in the command log. Prefer the default
isolated IPv6 bridge when it works. Functional tests still use dedicated
regtest datadirs with either network option.

The official script caches its external unit-test asset by directory existence,
which can leave incomplete state after an interrupted download. The local
runner verifies `script_assets_test.json` before invoking it, pinned to qa-assets
revision `2e9ddaf8b12b11485104d9b09eac0540ca6c0914` with SHA256 recorded in
`ci/local/assets.json`. A checksum mismatch fails as a dependency error and
retains the file. Mercatura's inherited classical-script asset fixture is
already explicitly skipped by the existing test code; local CI does not change
that decision.

## Running jobs and selecting compilers

```sh
# Host Linux build, full CTest suite and full configured functional suite:
./ci/mercatura-local-ci.sh --job linux-native -j 4

# Explicit installed native compiler; uses a separate workspace:
./ci/mercatura-local-ci.sh --job linux-native --cc gcc-13 --cxx g++-13

# Linux with official container dependencies/compiler:
./ci/mercatura-local-ci.sh --job linux-docker

# Replay an existing CI image; use host networking only for the diagnosed WSL issue:
./ci/mercatura-local-ci.sh --job linux-docker \
  --container-image ci_native_linux --docker-network host

# Full official lint suite, including repository text-format checks:
./ci/mercatura-local-ci.sh --job lint --docker-network host

# Supplementary, read-only clang-format check of changed C/C++ lines:
./ci/mercatura-local-ci.sh --job format --format-base HEAD~1 \
  --clang-format clang-format-19

# Compare a normal optimized build separately from official assume-on Linux CI:
./ci/mercatura-local-ci.sh --job linux-native --assume-abort off
```

The format job reuses `contrib/devtools/clang-format-diff.py` without `-i`.
Its default base is `HEAD`, covering staged and unstaged tracked changes under
`src/`; choose a base commit to include committed work. It produces a suggested
patch and fails if formatting differs. Install the selected clang-format binary
before running it; this is supplementary coverage, since official `ci.yml` has
no dedicated clang-format job. Its version is recorded, not silently chosen.

`--assume-abort ci` preserves each official job's setting. `on` and `off` are
diagnostic overrides with separate build areas. A normal optimized build still
has C/C++ assertions enabled; the override does not define `NDEBUG`.

Reports and logs stay below the directory selected by `--directory`.
`--timeout-minutes` overrides the default per-job limit (180 minutes, or 20 for
lint). The default is not an estimate of completion time. The workspace lock
prevents overlapping invocations in the same directory.

Docker source snapshots include tracked files with current working-tree
contents, full local Git history, and the local CI runner/documentation plus
`test/functional/data/mercatura_mainnet_pow.json` even before those new files
are committed. The runner stages these new files only inside the snapshot so
Git-based lint sees them. It never changes the real
index. Other untracked files, node data, release archives and existing build
outputs are excluded. Stage new production source files yourself before CI so
they are included. Avoid editing source during a run. Compiler caches and
builds persist between snapshots; only stale source copies previously recorded
in the CI manifest are removed.

The Docker worker invokes the existing `03_test_script.sh`, with the same
environment selection and official dependency installer. It uses a dedicated
IPv6 network, immutable-file capability, and the invoking UID/GID. Official
CI runs as root inside its disposable container; local non-root execution
avoids root-owned build outputs. The local launcher does not run the official
image-pruning, daemon-restart, GitHub cache, or hosted-runner cleanup steps.
Apple SDK download is intentionally excluded from image installation and must
be supplied separately for macOS cross builds. Container caches are regular
dedicated files and local BuildKit layers rather than GitHub cache objects.

The official Windows cross configuration already contains
`-Wno-error=maybe-uninitialized`. Reusing that existing flag keeps the local
configuration aligned; local CI adds no warning suppression. Native MSVC and
macOS procedures preserve their own workflow flags. Do not equate them with
the Linux matrix's warnings-as-errors policy.

The GCC 13.3.0 replay successfully compiled the transport source which failed
under host GCC 11.4; the GCC 11 diagnostic is therefore compiler-dependent in
this comparison. The successful upstream baseline's Linux job passed 193 CTest
checks and the full configured functional suite. The current branch still
requires its own complete runtime results.

## Cross-compilation and the full matrix

```sh
./ci/mercatura-local-ci.sh --job windows-ucrt
./ci/mercatura-local-ci.sh --job macos-arm64 --macos-sdk /path/to/Xcode-26.1.1-17B100-extracted-SDK-with-libcxx-headers
./ci/mercatura-local-ci.sh --job macos-x86_64 --macos-sdk /path/to/Xcode-26.1.1-17B100-extracted-SDK-with-libcxx-headers
./ci/mercatura-local-ci.sh --all --jobs 4
```

Use `--docker-network host` with these commands on the audited WSL machine if
its bridge still cannot reach dependency servers. Each major job runs to
completion or failure before the next begins. `--all` includes the additional
native host Linux and clang-format checks, followed by explicit coverage-gap
entries for native Windows/MSVC and macOS. Those entries fail with
`unsupported-native-platform` and point to the separate procedures. They never
count as passing native tests. Consequently a full Linux-hosted invocation is
expected to return nonzero when required native hardware/toolchains or SDKs
are unavailable, even if all available build jobs pass. Run selected jobs when
you need an exit status scoped to available coverage.

Repeat `--job` to choose any subset. `--container-image` is a single-job replay
option; it cannot be applied to an entire matrix because each row needs its
own dependency/toolchain image. Cross jobs reuse the exact checked-in selected
environment and `all deploy` target, including GUI/packaging requirements; they
are not reduced headless substitutes. NSIS packaging is part of the Windows
UCRT job. The successful upstream UCRT baseline used GCC 14.0.0.

For macOS, obtain the matching extracted Xcode SDK through an authorized source
and follow [SDK extraction](../contrib/macdeploy/README.md#sdk-extraction).
Supply the named root directory, including libc++ headers and system frameworks.
The runner checks the expected name/layout, records SDK metadata hashes, and
mounts it read-only. It also accepts the matching directory already under
`depends/SDKs/`. Layout and filename checks cannot independently authenticate
an SDK's provenance. The source and licensing of the SDK remain yours to
verify. No proprietary SDK is downloaded or installed automatically.

The audited checkout has no matching extracted Apple SDK. macOS cross builds
therefore have a real prerequisite blocker until it is supplied. Native macOS
validation also requires macOS hardware. Windows/MSVC must be validated from
native Windows with the documented toolchain; WSL/UCRT results do not substitute
for it. These blockers do not require changing production code or weakening
checks.

### GCC 13 bitset diagnostic investigation

The GCC 13.3.0 replay reproduced the reported warnings as compilation errors in
`cluster_linearize_tests.cpp`, inlining `MultiIntBitSet::Reset`, `Singleton` and
`operator[]`. It used `ENABLE_ASSUME_ABORT=ON`, `-O2`, and the official warning
flags including `-Werror`. The complete pre-fix log is retained under
`work/local-ci/runs/20261120T105313Z-8817/`.

`assertion_fail` always either throws `NonFatalCheckError` in the existing test
mode or calls `std::abort`, but its declaration did not express that it never
returns. Annotating its declaration and definition `[[noreturn]]` describes
that existing control flow without changing assertions, exception behavior or
normal/assume-on build selection. A focused rebuild of the originally failing
translation unit passed with the same GCC 13 compiler and warning flags after
the declaration annotation. The source fix is confined to `src/util/check.h`
and `src/util/check.cpp`. The focused probe log is
`work/local-ci/reference/bitset-noreturn-probe.log`. Full build and test results
must still be considered separately from that compile probe.

The successful native upstream baseline used MSVC 19.51.36260.0 and AppleClang
17.0.0.17000013, each passing 193 CTest checks. Those remain reference results
at `38ea09c`, not local validation of the current branch.

### Backing disk and optional local formatting tool

WSL's virtual filesystem reported roughly 900 GiB free during validation, but
`df -h /mnt/c` showed about 124 GiB free on the Windows backing drive. The runner
checks both when `/mnt/c` is available on WSL; verify the actual backing drive
separately if the distribution or Docker disk image lives elsewhere. Cross
jobs require at least 25 GiB free before starting. No disk is resized or cleaned
automatically.

For formatting without changing host packages, an optional pinned installation
can live entirely in the dedicated workspace:

```sh
python3 -m pip install --no-deps --target work/local-ci/tools/clang-format-19.1.7 \
  --cache-dir work/local-ci/tools/pip-cache clang-format==19.1.7
./ci/mercatura-local-ci.sh --job format
```

The runner prefers that local binary when present; `--clang-format` explicitly
overrides it. This installation and the read-only format check passed during
validation. Docker commands require a local endpoint and explicitly use the
built-in `default` builder; a configured remote builder is not used. A remote
Docker endpoint fails preflight before any build context is submitted.

The local GCC 13 run on the old checkout also reproduced the structured-binding
copy warning at `src/test/pow_tests.cpp:125`. Its const-reference correction
matches the already-pushed `42e635e`; after fast-forwarding, it is part of the
branch history rather than an additional local source change. Final validation
runs use `e5aa36d` plus the uncommitted assertion-helper annotation.

### Observed Linux runtime results

The strict official-script replay on `e5aa36d` built and installed successfully,
then stopped with 80 passing CTest entries and one failure in
`disconnected_transactions`. Its 100-block fixture rejected two candidate
blocks as `high-hash` and asserted that the final tip was below coinbase
maturity. The complete failure is retained in
`work/local-ci/runs/20261120T113229.685476Z-28549/`.

The recorded RNG seed was
`66c4ff8c2b5ab4b8912c0dc727416f54c02e751a40b399a18c6b136236670a44`;
Boost reported shuffle seed `9139241`. Three unmodified sequential replays and
four unmodified simultaneous replays passed with those seeds. This does not
resolve the original intermittent failure. No PoW implementation, target,
fixture assertion or validation rule was changed in response. Temporary
logging was confined to the CI copy and removed before the unmodified replays.

An additional verification collected the entire unit suite without stopping
at the first failed entry: 194 entries completed, 193 passed, and the existing
classical script-assets fixture was skipped. Total unit wall time was
1641.83 seconds. `flatfile_tests`, `pow_tests`, `util_check_tests` and the full
wallet suite passed. These validate the current fixture changes on Linux;
Windows/macOS runtime validation remains separate. This additional run does
not replace or relabel the earlier failed official-script replay. Its JUnit
and logs are in `work/local-ci/reference/linux-complete-unit.*`.

GCC 12.3 is also installed on the audited host. Native compiler selection now
prefers installed GCC 13, then installed GCC 12, then the default `gcc/g++`;
explicit `--cc` and `--cxx` take precedence. Selected executables and versions
are logged. The early GCC 11 result remains an unsupported-toolchain finding,
not the only available native compiler.

### Functional mainnet-mining blocker

The full functional verification reached two impractical fixtures on the
current mainnet candidate: `mercatura_dgw.py` and
`mercatura_witness_resource.py` create isolated mainnet nodes and mine real
mainnet blocks. The latter explicitly uses two mainnet nodes plus a testnet
inspection node. Their mainnet nodes showed no block progress for more than
ten minutes after startup. The new mainnet target makes this substantially
different from the older successful baseline.

The verification was stopped with a resource-blocker result, retaining its
logs and temporary test data. No target, PoW implementation, validation rule,
assertion, or fixture chain selection was changed to obtain a pass. Full
functional coverage is therefore not validated. Resolving this requires an
appropriate fixture strategy or precomputed valid data, rather than lowering
production difficulty. See `work/local-ci/reference/linux-complete-report.json`
and the retained `functional-complete` test directories.

For this validation session the subsequent native GCC 12 job is bounded to
60 minutes using `--timeout-minutes 60`, so these same functional fixtures
cannot occupy the PC indefinitely. This is a recorded validation resource
limit; the runner's default remains the official 180-minute job limit.
