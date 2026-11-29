#!/bin/sh
# SPDX-License-Identifier: MIT
# Re-run scenarios with hostile user configuration in the isolated
# ~/.gitconfig (diff.noprefix, color.ui=always, apply.whitespace=fix, ...).
# Results must not change.
# With TEST_SHARD=k/n (tests/run.sh) it runs every n-th of them from the
# k-th.
dir=$(dirname "$0")
rc=0 i=0
k=${TEST_SHARD%/*} n=${TEST_SHARD#*/}
[ -n "$TEST_SHARD" ] || k=1 n=1
for t in stage-lines new-file-lines line-258 diff-cli split-head split-older \
	fixup-to defer check; do
	i=$((i + 1))
	[ $(( (i - k) % n )) = 0 ] || continue
	[ -f "$dir/$t.sh" ] || continue
	if ! CARVE_HOSTILE=1 sh "$dir/$t.sh"; then
		echo "FAIL under hostile config: $t"
		rc=1
	fi
done
exit $rc
