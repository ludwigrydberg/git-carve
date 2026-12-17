#!/bin/sh
# SPDX-License-Identifier: MIT
# tests/run.sh refuses a test it cannot find before any test runs, and a
# run without tests, instead of leaving them out and passing. Where GNU
# xargs runs its command once without arguments, an empty list ran a
# test named "" and still passed (FAIL / (exit 127), then passed).
top=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/../lib.sh"
new_repo

echo "echo ran >>'$tmp/ran'" >"$tmp/ok.sh"
run_tests() {
	CARVE_TEST_TIMES="$tmp/times" sh "$top/tests/run.sh" t "$@" \
		>"$tmp/out" 2>&1
}

run_tests "$tmp/ok.sh" "$tmp/nothing.sh" && fail "an unknown test passed"
assert_eq "$(cat "$tmp/out")" "tests/run.sh: no test $tmp/nothing.sh"
[ -e "$tmp/ran" ] && fail "a test ran before the unknown one was refused"

# a name without its directory, as the runner of the Linux images got it
run_tests scenario/crash.sh && fail "a name without tests/ passed"
assert_eq "$(cat "$tmp/out")" "tests/run.sh: no test scenario/crash.sh"

run_tests && fail "no tests passed"
assert_eq "$(cat "$tmp/out")" "tests/run.sh: no tests given"

run_tests "$tmp/ok.sh" "t2:$tmp/ok.sh@1/2" || fail "known tests: $(cat "$tmp/out")"
assert_eq "$(cat "$tmp/ran")" "ran
ran"
exit 0
