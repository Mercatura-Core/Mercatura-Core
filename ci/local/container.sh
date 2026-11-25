#!/usr/bin/env bash
# Copyright (c) 2026 The Mercatura Core developers
# Distributed under the MIT software license, see the accompanying file COPYING.
export LC_ALL=C.UTF-8
set -eo pipefail
cd /local-ci/source
source ci/test/00_setup_env.sh
# Keep official flags, with optional diagnostic assume mode in a separate workspace.
if [[ "$LOCAL_ASSUME_ABORT" != ci ]]; then
    BITCOIN_CONFIG+=" -DENABLE_ASSUME_ABORT=${LOCAL_ASSUME_ABORT^^}"
    export BITCOIN_CONFIG
fi
mkdir -p "$HOME" "$CCACHE_DIR" "$CCACHE_TEMPDIR" "$PREVIOUS_RELEASES_DIR"
printf '%s\n' missing-toolchain > /local-ci/phase
required_tools=(cmake python3 ccache make)
case "${HOST:-native}" in
    *mingw32ucrt) required_tools+=(x86_64-w64-mingw32ucrt-g++) ;;
    *apple-darwin) required_tools+=(clang clang++ llvm-ar llvm-nm llvm-objcopy llvm-ranlib llvm-strip lld) ;;
    native) required_tools+=(gcc g++) ;;
esac
for tool in "${required_tools[@]}"; do command -v "$tool"; done
for compiler in gcc g++ clang x86_64-w64-mingw32ucrt-g++; do
    if command -v "$compiler" > /dev/null; then "$compiler" --version; fi
done
command cmake --version
python3 --version
ccache --version
dpkg-query -W -f='${Package}=${Version}\n'
printf '%s\n' dependency > /local-ci/phase
# Transparent stage markers allow the host to distinguish failures in the reused script.
make() { printf '%s\n' dependency > /local-ci/phase; command make "$@"; }
cmake() {
    case "$1" in
        --build) printf '%s\n' compilation > /local-ci/phase ;;
        -S) printf '%s\n' configure > /local-ci/phase ;;
    esac
    command cmake "$@"
}
ctest() { printf '%s\n' test > /local-ci/phase; command ctest "$@"; }
export -f make cmake ctest
exec bash ci/test/03_test_script.sh
