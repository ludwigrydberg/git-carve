#!/bin/sh
# SPDX-License-Identifier: MIT
# Split a commit in the middle of a series with 3 descendants, which replay
# with identical trees (I7). Abort restores the tip.
. "$(dirname "$0")/../lib.sh"
new_repo

printf 'x\n' >base.c
commit_all C1
printf 'a\n' >a.c
printf 'b\n' >b.c
commit_all "C2: add a and b"
for i in 3 4 5; do
	printf 'c%s\n' "$i" >"c$i.c"
	printf 'more %s\n' "$i" >>a.c
	commit_all "C$i"
done
tip=$(git rev-parse HEAD)
c2=$(git rev-parse HEAD~3)
c2_tree=$(tree_of "$c2")
old_trees=$(git log --format=%T "$c2..HEAD")

carve split HEAD~3 >/dev/null || fail "split older"
git rev-parse -q --verify refs/worktree/carve/orig >/dev/null || fail "no orig ref"
[ "$(git rev-parse refs/worktree/carve/orig)" = "$c2" ] || fail "orig is C2"
[ "$(git rev-parse HEAD)" = "$(git rev-parse "$c2~1")" ] || fail "at C1"
carve split --status | grep -q 'older commit' || fail "status older"
carve status | grep -q '^SPLIT' || fail "carve status"

carve stage-file a.c
carve commit -m "C2a: add a" >/dev/null || fail "commit a"
carve stage-file b.c
carve commit -m "C2b: add b" >/dev/null || fail "commit b"
carve split --finish >"$tmp/out" || fail "finish: $(cat "$tmp/out")"
grep -q 'split finished: 2 commits' "$tmp/out" || fail "finish output"

# the series now has C1, C2a, C2b, C3, C4, C5 and the same final tree
[ "$(git rev-list --count HEAD)" = 6 ] || fail "count"
[ "$(tree_of HEAD)" = "$(tree_of "$tip")" ] || fail "tip tree"
[ "$(tree_of HEAD~3)" = "$c2_tree" ] || fail "C2b tree = C2 tree (I6)"
[ "$(git log --format=%T HEAD~3..HEAD)" = "$old_trees" ] ||
	fail "I7: descendant trees changed"
[ "$(git log -1 --format=%s HEAD~4)" = "C2a: add a" ] || fail "C2a"
[ "$(git symbolic-ref HEAD)" = refs/heads/main ] || fail "branch"
[ -z "$(short_status)" ] || fail "status after"

# abort goes back to the original tip, branch and all
new_tip=$(git rev-parse HEAD)
carve split HEAD~2 >/dev/null || fail "split older 2"
carve stage-file c3.c
carve commit -m partial >/dev/null
carve split --abort >/dev/null || fail "abort older"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "abort HEAD"
[ "$(git symbolic-ref HEAD)" = refs/heads/main ] || fail "abort branch"
[ -z "$(short_status)" ] || fail "abort status"

# a finish whose replayed commits git cannot list fails and says the trees
# went unchecked. Nothing unchecked can be kept: finish checks again
git_shim "case \"\$*\" in *'--no-walk=unsorted --format=%T'*)
	[ -e '$tmp/failed' ] || { : >'$tmp/failed'; echo 'fatal: injected' >&2; exit 1; } ;;
esac"
carve split HEAD~2 >/dev/null || fail "split older unchecked"
carve stage-file c3.c a.c
carve commit -m C3 >/dev/null || fail "commit unchecked"
must_fail carve split --finish
grep -q 'could not list it to check its trees' "$tmp/must_fail.out" ||
	fail "unchecked: $(cat "$tmp/must_fail.out")"
grep -q 'checks again' "$tmp/must_fail.out" ||
	fail "unchecked: no check again: $(cat "$tmp/must_fail.out")"
grep -q 'keeps it' "$tmp/must_fail.out" &&
	fail "unchecked: a keep offered: $(cat "$tmp/must_fail.out")"
must_fail carve continue --keep
grep -q 'nothing waits to be kept' "$tmp/must_fail.out" ||
	fail "unchecked: kept: $(cat "$tmp/must_fail.out")"
[ -e "$tmp/failed" ] || fail "the tree check ran no git log"
rm -f "$tmp/bin/git"
[ "$(tree_of HEAD)" = "$(tree_of "$new_tip")" ] || fail "unchecked tip tree"
# the split stays, and finish again checks again, with git back now
carve split --status | grep -q 'not replayed yet' ||
	fail "unchecked: split gone"
carve split --finish >"$tmp/out" 2>&1 || fail "again: $(cat "$tmp/out")"
grep -q 'kept as you chose' "$tmp/out" && fail "kept unchecked: $(cat "$tmp/out")"
carve status | grep -q 'nothing in progress' || fail "again: state left"
git reset -q --hard "$new_tip"

# split_c3: split C3 of the tip in two
split_c3() {
	carve split HEAD~2 >/dev/null || fail "split $1"
	carve stage-file c3.c
	carve commit -m C3a >/dev/null || fail "commit $1"
	carve stage-file a.c
	carve commit -m C3b >/dev/null || fail "commit $1"
}
# replayed: the series after a finished split of C3
replayed() {
	[ "$(tree_of HEAD)" = "$(tree_of "$new_tip")" ] || fail "$1: tip tree"
	[ "$(git log -1 --format=%s HEAD~3)" = C3a ] || fail "$1: C3a"
	carve status | grep -q 'nothing in progress' || fail "$1: state left"
	git rev-parse -q --verify refs/worktree/carve/orig >/dev/null &&
		fail "$1: orig ref left"
	[ -z "$(short_status)" ] || fail "$1: status"
}

# a replay that stops keeps the split: finish goes on, abort goes back
real=$(command -v git)
stop_once="case \"\$*\" in *'rebase --continue'*)
	[ -e '$tmp/stopped' ] || { : >'$tmp/stopped'; echo 'error: injected' >&2; exit 1; } ;;
esac"
git_shim "$stop_once"
split_c3 "stopped"
must_fail carve split --finish
grep -q 'replaying the commits above it stopped' "$tmp/must_fail.out" ||
	fail "stopped: $(cat "$tmp/must_fail.out")"
carve split --status | grep -q 'not replayed yet' || fail "stopped: status"
carve split --finish >"$tmp/out" 2>&1 || fail "stopped: $(cat "$tmp/out")"
grep -q 'split finished: 2 commits' "$tmp/out" || fail "stopped: output"
replayed stopped
git reset -q --hard "$new_tip"
rm -f "$tmp/stopped"
split_c3 "stopped abort"
must_fail carve split --finish
carve split --abort >"$tmp/out" 2>&1 || fail "stopped abort: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "stopped abort: HEAD"
[ "$(git symbolic-ref HEAD)" = refs/heads/main ] || fail "stopped abort: branch"
carve status | grep -q 'nothing in progress' || fail "stopped abort: state left"
rm -f "$tmp/bin/git"

# a replay that changes a tree stops, and abort goes back to the tip
git_shim "case \"\$*\" in *'rebase --continue'*)
	[ -e '$tmp/changed' ] || { : >'$tmp/changed'; '$real' \"\$@\" || exit
	echo z >z.c && '$real' add z.c && '$real' commit -q --amend --no-edit
	exit; } ;;
esac"
split_c3 "changed"
must_fail carve split --finish
grep -q 'replayed series differs' "$tmp/must_fail.out" ||
	fail "changed: $(cat "$tmp/must_fail.out")"
grep -q 'abort. goes back' "$tmp/must_fail.out" ||
	fail "changed: $(cat "$tmp/must_fail.out")"
carve split --abort >"$tmp/out" 2>&1 || fail "changed abort: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "changed abort: HEAD"
[ -z "$(short_status)" ] || fail "changed abort: status"
carve status | grep -q 'nothing in progress' || fail "changed abort: state left"
rm -f "$tmp/bin/git"

# killed before the replay or after it, before its check: finish goes on
for point in split:replay split:replayed; do
	split_c3 "$point"
	(env GIT_CARVE_KILL_AT="$point:$tmp/kill" "$CARVE_CLI" \
		split --finish) >/dev/null 2>&1 && fail "$point: not killed"
	carve split --status | grep -q 'not replayed yet' ||
		fail "$point: split gone"
	carve split --finish >"$tmp/out" 2>&1 || fail "$point: $(cat "$tmp/out")"
	replayed "$point"
	git reset -q --hard "$new_tip"
done
# and abort goes back to the tip
split_c3 "killed abort"
(env GIT_CARVE_KILL_AT="split:replayed:$tmp/kill" "$CARVE_CLI" \
	split --finish) >/dev/null 2>&1 && fail "replayed: not killed"
carve split --abort >"$tmp/out" 2>&1 || fail "killed abort: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "killed abort: HEAD"
carve status | grep -q 'nothing in progress' || fail "killed abort: state left"

# an abort killed once the branch is back, before it forgets the split:
# the next abort only forgets it
carve split HEAD~2 >/dev/null || fail "split older 3"
carve stage-file c3.c
carve commit -m partial >/dev/null
(env GIT_CARVE_KILL_AT="split:abort-older:$tmp/kill" "$CARVE_CLI" \
	split --abort) >/dev/null 2>&1 && fail "abort not killed"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "killed abort: HEAD"
carve split --abort >"$tmp/out" 2>&1 || fail "abort again: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "abort again: HEAD"
carve status | grep -q 'nothing in progress' || fail "abort again: state left"

# a start killed once the rebase stopped at the commit: the split goes on,
# and its finish checks the replay
(env GIT_CARVE_KILL_AT="split:started:$tmp/kill" "$CARVE_CLI" \
	split HEAD~2) >/dev/null 2>&1 && fail "start not killed"
carve split --status | grep -q '^SPLIT' || fail "killed start: no split"
carve stage-file c3.c
carve commit -m C3a >/dev/null || fail "killed start: commit"
carve stage-file a.c
carve commit -m C3b >/dev/null || fail "killed start: commit"
carve split --finish >"$tmp/out" 2>&1 || fail "killed start: $(cat "$tmp/out")"
replayed "killed start"
git reset -q --hard "$new_tip"
# and abort goes back to the tip
(env GIT_CARVE_KILL_AT="split:started:$tmp/kill" "$CARVE_CLI" \
	split HEAD~2) >/dev/null 2>&1 && fail "start not killed"
carve split --abort >"$tmp/out" 2>&1 || fail "killed start abort: $(cat "$tmp/out")"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "killed start abort: HEAD"
carve status | grep -q 'nothing in progress' || fail "killed start abort: state left"

# an update-ref that writes the split's ref but says it failed: the start
# leaves no split behind, and the next one starts
git_shim "case \"\$*\" in *'update-ref -m carve: split '*)
	'$(command -v git)' \"\$@\"; echo 'fatal: injected' >&2; exit 1 ;;
esac"
must_fail carve split HEAD~2
rm -f "$tmp/bin/git"
git rev-parse -q --verify refs/worktree/carve/orig >/dev/null &&
	fail "failed start: the split's ref left"
carve status | grep -q 'nothing in progress' || fail "failed start: $(carve status)"
[ "$(git rev-parse HEAD)" = "$new_tip" ] || fail "failed start: HEAD"
carve split HEAD~2 >"$tmp/out" 2>&1 || fail "start after: $(cat "$tmp/out")"
carve split --abort >/dev/null || fail "start after: abort"
[ -z "$(short_status)" ] || fail "abort again: status"

# refused when not an ancestor, with merges above, and with a dirty tree
git checkout -q -b side HEAD~1
printf 's\n' >s.c
commit_all side
must_fail carve split main
grep -q 'not an ancestor' "$tmp/must_fail.out" || fail "ancestor message"
git checkout -q main
printf 'dirty\n' >>a.c
must_fail carve split HEAD~1
git checkout -q a.c
# a merge, neither as the commit nor above it
below=$(git rev-parse HEAD~1)
git merge -q --no-ff --no-edit side
must_fail carve split HEAD
grep -q 'is a merge commit' "$tmp/must_fail.out" ||
	fail "merge message: $(cat "$tmp/must_fail.out")"
must_fail carve split "$below"
grep -q 'merges between' "$tmp/must_fail.out" ||
	fail "merges message: $(cat "$tmp/must_fail.out")"
exit 0
