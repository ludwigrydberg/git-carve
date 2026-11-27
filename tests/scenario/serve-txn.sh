#!/bin/sh
# SPDX-License-Identifier: MIT
# Staging is one transaction with its own undo entry. Another git that
# stages after the transaction published makes undo refuse instead of
# taking that stage back. One that stages before the transaction began
# keeps its stage through undo. A rename whose lines cannot be applied
# leaves nothing staged and no undo entry. Undo itself checks and writes
# on a copy of the index and moves HEAD only from the HEAD it checked: a
# stage or a commit of another git in between makes it refuse with
# nothing undone. No private index is left.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

for f in a b c; do printf '1\n' >$f; done
i=1
while [ $i -le 20 ]; do echo "line $i"; i=$((i + 1)); done >old.c
commit_all "drv: base"
for f in a b c; do printf '1\n2\n' >$f; done
start=$(git ls-files -s | git hash-object --stdin)

stage_ab='{"op":"stage","paths":["a","b"],"sels":["",""]}'
# paused <point>: the batch of a and b, stopped at point
paused() {
	pause_at "$1"
	echo "$stage_ab" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" \
		>"$tmp/out" 2>"$tmp/err" &
	pid=$!
	pause_reached $pid
}
finish() {
	pause_release
	wait $pid || fail "server: $(cat "$tmp/err")"
	grep -qF '"ok":true' "$tmp/out" || fail "batch: $(cat "$tmp/out")"
}
no_private() {
	for f in .git/index.carve-*; do
		[ -e "$f" ] && fail "private index left: $f"
	done
	return 0
}

# another git stages c after the batch published: undo refuses
paused undo:record
git add c
finish
[ "$(staged_names)" = "a b c " ] || fail "after the batch: $(staged_names)"
must_fail carve undo
grep -qF 'the index has changed since' "$tmp/must_fail.out" ||
	fail "undo: $(cat "$tmp/must_fail.out")"
[ "$(staged_names)" = "a b c " ] || fail "undo took something: $(staged_names)"
no_private
carve undo --force >/dev/null || fail "undo --force"
git reset -q
[ "$(git ls-files -s | git hash-object --stdin)" = "$start" ] || fail "reset"

# another git stages c right after undo took its before state: undo of
# the batch keeps c
paused undo:captured
git add c
finish
carve undo >/dev/null || fail "undo of the batch"
[ "$(staged_names)" = "c " ] || fail "undo lost c staged after the capture: $(staged_names)"
git reset -q

# another git stages c before the batch began: undo keeps c
paused undo:begun
git add c
finish
carve undo >/dev/null || fail "undo of the batch"
[ "$(staged_names)" = "c " ] || fail "undo lost the stage of c: $(staged_names)"
no_private
git reset -q

# a rename with a line added, whose git apply fails: nothing staged
git mv old.c new.c
git reset -q
echo "line 21" >>new.c
before=$(git ls-files -s | git hash-object --stdin)
n0=$(carve undo --list | wc -l)
git_shim 'case " $* " in *" apply "*) exit 1 ;; esac'
serve_one '{"op":"stage","paths":["new.c"],"sels":["n21"]}'
rm "$tmp/bin/git"
grep -qF '"ok":false' "$tmp/out" || fail "went through: $(cat "$tmp/out")"
[ "$(git ls-files -s | git hash-object --stdin)" = "$before" ] ||
	fail "index changed: $(git status --short)"
[ "$(carve undo --list | wc -l)" -eq "$n0" ] || fail "an undo entry"
no_private
serve_one '{"op":"stage","paths":["new.c"],"sels":["n21"]}'
grep -qF '"ok":true' "$tmp/out" || fail "stage of the rename: $(cat "$tmp/out")"
[ "$(git show :new.c | tail -n 1)" = "line 21" ] || fail "line 21 not staged"
git reset -q

# paused_undo: carve undo, stopped right before it publishes the index
paused_undo() {
	pause_at undo:publish
	GIT_CARVE_PAUSE="$PAUSE" carve undo >"$tmp/undo" 2>&1 &
	pid=$!
	pause_reached $pid
}
undo_entries() { carve undo --list | wc -l | tr -d ' '; }

# another git stages c while undo is at work: refused, c kept
serve_one "$stage_ab"
n=$(undo_entries)
paused_undo
git add c
pause_release
wait $pid && fail "undo went through: $(cat "$tmp/undo")"
grep -qF 'changed by another git meanwhile' "$tmp/undo" ||
	fail "undo: $(cat "$tmp/undo")"
[ "$(staged_names)" = "a b c " ] || fail "undo changed the index: $(staged_names)"
[ "$(undo_entries)" = "$n" ] || fail "entry gone"
git reset -q c
carve undo >/dev/null || fail "undo after the refusal"
[ -z "$(staged_names)" ] || fail "after the undo: $(staged_names)"

# another git moves HEAD while the undo of a commit is at work: refused,
# the index as it was
git add a
carve commit -m "drv: a" >/dev/null || fail "commit"
n=$(undo_entries)
paused_undo
other=$(git commit-tree "HEAD^{tree}" -p HEAD -m other)
git update-ref HEAD "$other"
pause_release
wait $pid && fail "undo of the commit went through: $(cat "$tmp/undo")"
[ "$(git rev-parse HEAD)" = "$other" ] || fail "HEAD moved"
[ -z "$(staged_names)" ] || fail "index changed: $(staged_names)"
[ "$(undo_entries)" = "$n" ] || fail "entry gone"
no_private
exit 0
