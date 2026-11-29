#!/bin/sh
# SPDX-License-Identifier: MIT
# make torture, the run before a release: every test of make check with
# the long fuzz and every crash, the TUI tests TORTURE_REPEAT times more to
# find the flaky ones, all of it again under AddressSanitizer and UBSan,
# and every commit since the last tag built and unit tested
# (tests/check-commits.sh). usage: tests/torture.sh <tests of make check>
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
bad=
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
step() {
	echo "== $1"
}

step "every test, the long fuzz and every crash"
FUZZ_ITERS=${FUZZ_ITERS:-5000} CRASH_ITERS=${CRASH_ITERS:-200} \
	CRASH_MODES="before after" sh tests/run.sh torture "$@" ||
	bad="$bad tests"

i=1
while [ "$i" -le "${TORTURE_REPEAT:-3}" ]; do
	step "the TUI tests again ($i)"
	sh tests/run.sh ui tests/ui/*.sh || bad="$bad ui-$i"
	i=$((i + 1))
done

step "every test under the sanitizers"
# leak checks are not supported on macOS
case $(uname) in Darwin) ASAN_OPTIONS=detect_leaks=0 && export ASAN_OPTIONS ;; esac
make -s clean && make -s -j"$jobs" SANITIZE=1 check-build >/dev/null &&
	FUZZ_ITERS=${SAN_FUZZ_ITERS:-1000} CRASH_MODES="before after" \
		sh tests/run.sh sanitize "$@" || bad="$bad sanitize"
make -s clean && make -s -j"$jobs" check-build >/dev/null || bad="$bad rebuild"

step "every commit since the last tag"
sh tests/check-commits.sh || bad="$bad commits"

[ -z "$bad" ] || { echo "torture FAILED:$bad"; exit 1; }
echo "torture: ok"
