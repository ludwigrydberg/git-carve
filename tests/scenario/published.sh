#!/bin/sh
# SPDX-License-Identifier: MIT
# No operation rewrites published history: a commit a tag or a remote
# branch has, unless all the remote branches that have it match
# carve.rewritableRemote. Every refusal leaves HEAD, the index, the work
# tree, the refs, the operation state and the undo history as they were.
# Checked again when a stopped rewrite goes on and by undo, as a fetch or
# a push may come in between.
. "$(dirname "$0")/../lib.sh"
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git update-ref refs/remotes/origin/main HEAD
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
them() { (GIT_COMMITTER_EMAIL=them@x && export GIT_COMMITTER_EMAIL &&
	commit_all "$1"); }
edit "l 5" "l 5 R1"
them R1
edit "l 10" "l 10 R2"
git add a.c
# a doubled trailer, for trailer-tidy
printf 'R2\n\nSigned-off-by: A <a@a>\nSigned-off-by: A <a@a>\n' |
	GIT_COMMITTER_EMAIL=them@x git commit -q -F -
git tag v1
# the release branch moved on past the tag
git checkout -q -b rel
edit "l 40" "l 40 R3"
them R3
git update-ref refs/remotes/origin/rel HEAD
git checkout -q -
git branch -q -D rel
edit "l 20" "l 20 M1"
commit_all M1
edit "l 30" "l 30 M2"
commit_all M2

# pub_state: everything a refused rewrite must leave alone
pub_state() {
	git rev-parse HEAD
	git write-tree 2>/dev/null || echo conflicts
	git status --porcelain
	git for-each-ref --format='%(refname) %(objectname)'
	carve undo --list 2>&1
	carve status 2>&1
	for _f in "$(git rev-parse --git-dir)"/carve/*; do
		case $_f in *lock*) ;; *) echo "$_f" ;; esac
	done
}
# pub_refused <what> <command...>: refused as published, nothing changed
pub_refused() {
	_what=$1
	shift
	_was=$(pub_state)
	must_fail "$@"
	grep -q 'is published' "$tmp/must_fail.out" ||
		fail "$_what: not refused as published: $(cat "$tmp/must_fail.out")"
	[ "$(pub_state)" = "$_was" ] || fail "$_what: the refusal changed something"
}

pub_refused "reword" carve reword HEAD~2 -m "R2 again"
pub_refused "the tag named" carve reword HEAD~2 -m x
grep -q '(tag v1)' "$tmp/must_fail.out" ||
	fail "the tag is not named: $(cat "$tmp/must_fail.out")"
pub_refused "signoff from a base below" carve signoff HEAD~4
pub_refused "trailer" carve trailer -v "R <r@r>" Reviewed-by HEAD~2
pub_refused "trailer-tidy" carve trailer-tidy HEAD~2
pub_refused "squash-into" carve squash-into HEAD~2 HEAD~1
pub_refused "drop" carve drop HEAD~2 a.c
pub_refused "move into it" carve move HEAD a.c o30,n30 --into HEAD~2
pub_refused "split" carve split HEAD~2
pub_refused "defer" carve defer HEAD~2 a.c o10,n10
edit "l 6" "l 6 fix"
pub_refused "fixup-to" carve fixup-to HEAD~2 a.c o6,n6
git checkout -q a.c

# your own commits above it are yours to change
carve reword HEAD~1 -m "M1 better" >/dev/null || fail "reword M1"
[ "$(git log -1 --format=%s HEAD~1)" = "M1 better" ] || fail "M1 not reworded"

# HEAD pushed: no amend, split, reword, nor undo of the commit that made it
edit "l 35" "l 35 M3"
git add a.c
carve commit -m M3 >/dev/null || fail "commit M3"
git update-ref refs/remotes/origin/topic HEAD
edit "l 36" "l 36 M3b"
git add a.c
pub_refused "amend" carve commit --amend -m "M3 amended"
git reset -q
git checkout -q a.c
pub_refused "split HEAD" carve split
pub_refused "reword HEAD" carve reword HEAD -m x
pub_refused "undo after push" carve undo

# a rewritable remote branch for CI: yours again, the default branch not
git config carve.rewritableRemote 'origin/t*'
carve reword HEAD -m "M3 better" >/dev/null || fail "reword on a CI branch"
git config carve.rewritableRemote 'origin/*'
pub_refused "reword with the default branch" carve reword HEAD~4 -m x
git config --unset-all carve.rewritableRemote
git update-ref -d refs/remotes/origin/topic

# every remote's default branch counts, whatever the patterns take in:
# a second remote's, and with no origin/HEAD those of several remotes
git update-ref refs/remotes/fork/main HEAD
git symbolic-ref refs/remotes/fork/HEAD refs/remotes/fork/main
git config carve.rewritableRemote 'fork/*'
pub_refused "a second remote's default branch" carve reword HEAD -m x
grep -q '(fork/main)' "$tmp/must_fail.out" ||
	fail "not named: $(cat "$tmp/must_fail.out")"
git config carve.rewritableRemote '*'
pub_refused "every branch rewritable" carve reword HEAD -m x
git update-ref refs/remotes/up/dev HEAD
git symbolic-ref refs/remotes/up/HEAD refs/remotes/up/dev
git symbolic-ref -d refs/remotes/origin/HEAD
pub_refused "remotes without origin/HEAD" carve reword HEAD -m x
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
for _r in fork/HEAD fork/main up/HEAD up/dev; do
	git update-ref --no-deref -d "refs/remotes/$_r"
done
git config --unset-all carve.rewritableRemote

# a stopped rewrite goes on only while it stays unpublished
new_repo
i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git update-ref refs/remotes/origin/main HEAD
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
edit "l 10" "l 10 P1"
commit_all P1
edit "l 20" "l 20 P2"
commit_all P2
edit "l 21" "l 21 P3"
commit_all P3
p1=$(git rev-parse HEAD~2)
export GIT_CARVE_TEST_FLAGS=no-fast-move
must_fail carve move HEAD a.c o21,n21 --into HEAD~2
carve status | grep -q '^MOVE ' || fail "no stop: $(carve status)"
# fetched meanwhile: P1 is someone's now
git update-ref refs/remotes/net/main "$p1"
pub_refused "continue" carve continue
carve abort >/dev/null || fail "abort"
unset GIT_CARVE_TEST_FLAGS
git update-ref -d refs/remotes/net/main

# a split finishes only while what it splits stays unpublished, for HEAD
# and for an older commit, and abort is left
for _c in HEAD HEAD~1; do
	tip=$(git rev-parse HEAD)
	carve split "$_c" >/dev/null || fail "split $_c"
	carve stage-file a.c >/dev/null
	carve commit -m "part" >/dev/null || fail "commit the part of $_c"
	git update-ref refs/remotes/net/main "$tip"
	pub_refused "split $_c --finish" carve split --finish
	carve split --abort >/dev/null || fail "abort the split of $_c"
	[ "$(git rev-parse HEAD)" = "$tip" ] || fail "abort of $_c: HEAD"
	git update-ref -d refs/remotes/net/main
done
exit 0
