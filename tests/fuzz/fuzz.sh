#!/bin/sh
# SPDX-License-Identifier: MIT
# Randomized invariant tests, in tests/fuzz/fuzz.c. With TEST_SHARD=k/n
# (tests/run.sh) it runs part k of the FUZZ_ITERS iterations. Each
# iteration has a seed of its own, so the parts together are the whole run.
. "$(dirname "$0")/../lib.sh"
new_repo
if [ -n "$TEST_SHARD" ]; then
	k=${TEST_SHARD%/*} n=${TEST_SHARD#*/}
	iters=${FUZZ_ITERS:-300}
	from=$(( (k - 1) * iters / n ))
	FUZZ_START=$(( ${FUZZ_START:-0} + from ))
	FUZZ_ITERS=$(( k * iters / n - from ))
	export FUZZ_START FUZZ_ITERS
fi
"$TESTS_DIR/fuzz/fuzz"
