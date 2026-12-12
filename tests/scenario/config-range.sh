#!/bin/sh
# SPDX-License-Identifier: MIT
# A number setting outside its range, or no number at all, gives one
# warning and the default: in the CLI (carve.undoLimit) and in the
# server (carve.seriesStep). Values that overflow a long are no numbers.
. "$(dirname "$0")/../lib.sh"
new_repo

SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"

printf 'a\nb\n' >a.c
commit_all base
printf 'A\nb\n' >a.c

# undo_entries: the undo entries now
undo_entries() {
	git for-each-ref refs/worktree/carve/undo/ | wc -l | tr -d ' '
}

for v in -1 10001 99999999999999999999 9999999999999999g 12x abc ""; do
	git config carve.undoLimit "$v"
	before=$(undo_entries)
	carve stage a.c n1 >"$tmp/out" 2>&1 || fail "stage ($v): $(cat "$tmp/out")"
	grep -q "warning: carve.undoLimit = $v is not a number from 0 to 10000: 50 is used" \
		"$tmp/out" || fail "no warning for '$v': $(cat "$tmp/out")"
	[ "$(grep -c warning "$tmp/out")" = 1 ] || fail "warned twice: $(cat "$tmp/out")"
	# the default of 50 still records
	[ "$(undo_entries)" -gt "$before" ] || fail "'$v' did not record"
	git reset -q
done

# the edges themselves are fine, and 0 turns recording off
git config carve.undoLimit 0
before=$(undo_entries)
carve stage a.c n1 >"$tmp/out" 2>&1 || fail "stage (0)"
grep -q warning "$tmp/out" && fail "warning for 0: $(cat "$tmp/out")"
[ "$(undo_entries)" = "$before" ] || fail "0 recorded"
git reset -q
git config carve.undoLimit 9k
carve stage a.c n1 >"$tmp/out" 2>&1 || fail "stage (9k)"
grep -q warning "$tmp/out" && fail "warning for 9k: $(cat "$tmp/out")"
git config --unset carve.undoLimit

# the server says so in its answer, and uses the default
for v in 0 -5 99999999999999999999 x; do
	git config carve.seriesStep "$v"
	printf '%s\n' '{"op":"hello"}' | "$SERVE" >"$tmp/out" 2>"$tmp/err" ||
		fail "serve ($v): $(cat "$tmp/err")"
	grep -q '"seriesStep":5' "$tmp/out" || fail "step ($v): $(cat "$tmp/out")"
	grep -q "carve.seriesStep = $v is not a number from 1 to 10000" \
		"$tmp/out" || fail "no warning for '$v': $(cat "$tmp/out")"
done
git config carve.seriesStep 10000
printf '%s\n' '{"op":"hello"}' | "$SERVE" >"$tmp/out" 2>"$tmp/err"
grep -q '"seriesStep":10000' "$tmp/out" || fail "step 10000: $(cat "$tmp/out")"
grep -q warning "$tmp/out" && fail "warning for 10000: $(cat "$tmp/out")"
exit 0
