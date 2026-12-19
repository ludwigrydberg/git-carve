#!/bin/sh
# SPDX-License-Identifier: MIT
# The evaluation of check-fast on history (1.6 B2): for every commit of
# a range that changes code (src/, vim/) and tests together, check-fast
# chooses from the code alone, and every test of make check that the
# commit adds or changes must be among the chosen, as a fix and the test
# that shows its bug come together. A miss is a test it did not choose
# without falling back to all of make check, and that fails before the
# commit: a test that passes on its parent too shows no bug of the
# commit (a parity test, say), which it runs in a worktree to tell. The
# map is that of now, so a file since renamed falls back.
#
#   tools/check-fast-eval.sh [<range>]      (v1.5.0..HEAD)
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
range=${1:-v1.5.0..HEAD}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/carve-eval.XXXXXX") || exit 1
trap 'git worktree remove --force "$tmp/wt" 2>/dev/null; rm -rf "$tmp"' EXIT

# fails_before <commit> <test>: whether the test of the commit fails on
# its parent
fails_before() {
	git worktree remove --force "$tmp/wt" 2>/dev/null
	git worktree add -q --detach "$tmp/wt" "$1^" || return 0
	git show "$1:$2" >"$tmp/wt/$2"
	! (cd "$tmp/wt" && make -s >/dev/null 2>&1 && sh "$2" >/dev/null 2>&1)
}
make -s print-check-tests | tr ' ' '\n' >"$tmp/all"
n=0 fell=0 missed=0 chosen=0 total=$(wc -l <"$tmp/all" | tr -d ' ')
for c in $(git rev-list --reverse --no-merges "$range"); do
	git diff-tree --no-commit-id --name-only -r "$c" >"$tmp/changed"
	grep -E '^(src|vim)/' "$tmp/changed" >"$tmp/code" || continue
	grep -E '^tests/(scenario|ui)/[^/]*\.sh$' "$tmp/changed" |
		while read -r t; do
			grep -qE "^[a-z]+:$t(@|\$)" "$tmp/all" && echo "$t"
		done >"$tmp/want"
	[ -s "$tmp/want" ] || continue
	n=$((n + 1))
	sh tools/check-fast.sh --dry-run --paths "$tmp/code" >"$tmp/out"
	subject="$(git log -1 --format='%h %s' "$c")"
	if head -n 1 "$tmp/out" | grep -q 'all of make check'; then
		fell=$((fell + 1))
		echo "all   $subject: $(head -n 1 "$tmp/out" | sed 's/.*make check: //')"
		continue
	fi
	k=$(sed -n '1s/.*, \([0-9]*\) of .*/\1/p' "$tmp/out")
	chosen=$((chosen + k))
	miss='' passed=''
	while read -r t; do
		grep -qE "^  [a-z]+:$t(@| )" "$tmp/out" && continue
		if fails_before "$c" "$t"; then
			miss="$miss $t"
		else
			passed="$passed $t"
		fi
	done <"$tmp/want"
	if [ -n "$miss" ]; then
		missed=$((missed + 1))
		echo "MISS  $subject:$miss"
	else
		echo "ok    $subject: $k tests${passed:+ (not chosen, passing before too:$passed)}"
	fi
done
picked=$((n - fell))
echo "check-fast-eval: $n commits, $fell fell back to all, $missed missed," \
	"$( [ $picked -gt 0 ] && echo "$((chosen / picked)) of $total tests on average otherwise")"
[ "$missed" -eq 0 ]
