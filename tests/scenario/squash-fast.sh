#!/bin/sh
# SPDX-License-Identifier: MIT
# squash and squash-into go without a rebase (git merge-tree and git
# fast-import on trees, git 2.49 and newer) and make the very commits the
# rebase makes: the same ids, as the dates are fixed here, the same index
# and the same files. Your changes stay as they are. A squash! commit,
# or a fixup that conflicts on its way, goes to the rebase as before, and
# so does every squash before git 2.49.
. "$(dirname "$0")/../lib.sh"
new_repo

need_git_replay
need_merge_tree_stream
i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
printf 'b 1\nb 2\n' >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
env GIT_AUTHOR_NAME=Ann GIT_AUTHOR_DATE='2021-03-03T03:00:00Z' \
	sh -c 'sed "s/^l 10$/l 10 P1/" a.c >x && mv x a.c && git commit -qam "P1: one

Body of P1."'
edit "l 20" "l 20 P2"; commit_all "P2: two"
edit "l 30" "l 30 P3"; commit_all "P3: three"
edit "l 12" "l 12 fix"; commit_all "fixup! P1: one"
edit "l 35" "l 35 P4"; commit_all "P4: four"
edit "l 22" "l 22 fix"
git add a.c
git commit -q -m "amend! P2: two

P2: two, reworded

With a body."
edit "l 32" "l 32 fix"; commit_all "fixup! P3: three"
src=$(pwd)

# sequenced: the last run went without a rebase
sequenced() {
	grep -q ' git fast-import ' "$tmp/trace" ||
		fail "$1: not without a rebase: $(cat "$tmp/trace")"
	grep -q ' git rebase ' "$tmp/trace" && fail "$1: a rebase ran"
	return 0
}

dirty='echo "l 1 mine" >c.c && echo staged >>b.c && git add b.c'
for setup in : "$dirty"; do
	same_as_rebase "squash ($setup)" "$setup" squash
	sequenced "squash"
	same_as_rebase "squash, a base ($setup)" "$setup" squash HEAD~6
	sequenced "squash, a base"
	same_as_rebase "into ($setup)" "$setup" squash-into HEAD~6 HEAD~3 HEAD
	sequenced "into"
	same_as_rebase "into, a message ($setup)" "$setup" \
		squash-into -m "P1: all of it" HEAD~6 HEAD~4 HEAD~2
	sequenced "into, a message"
	same_as_rebase "into, --squash ($setup)" "$setup" \
		squash-into --squash HEAD~5 HEAD~4
	sequenced "into, --squash"
	same_as_rebase "into the commit below ($setup)" "$setup" \
		squash-into HEAD~1 HEAD
	sequenced "into the commit below"
done

# the trace says no ref is left behind
same_as_rebase "the ref" : squash
git -C "$tmp/fast" rev-parse -q --verify refs/worktree/carve/seq &&
	fail "the sequence ref is left"

# a squash! commit: the rebase, and its editor
edit "l 25" "l 25 sq"; commit_all "squash! P2: two"
src=$(pwd)
same_as_rebase "squash!" : squash
grep -q ' git rebase ' "$tmp/trace" || fail "squash!: no rebase"

# a fixup that conflicts on its way: the rebase stops on it
git reset -q --hard HEAD~1
edit "l 30 P3" "l 30 P3 again"; commit_all "P5: on P3"
edit "l 30 P3 again" "l 30 fixed"; commit_all "fixup! P3: three"
carve squash >"$tmp/out" 2>&1 && fail "no conflict: $(cat "$tmp/out")"
carve status | grep -q '^SQUASH' || fail "stopped: $(carve status)"
carve abort >/dev/null || fail "abort"

# before git 2.49 git merge-tree --stdin answers only at the end of its
# input and would wait for git carve for good, so the squash takes the
# rebase there
git reset -q --hard HEAD~2
edit "l 15" "l 15 fix"; commit_all "fixup! P1: one"
src=$(pwd)
git_shim 'case " $* " in *" version "*) echo "git version 2.48.1"; exit 0 ;; esac'
same_as_rebase "git 2.48" : squash
grep -q ' git rebase ' "$tmp/trace" || fail "git 2.48: no rebase"
grep -q 'merge-tree' "$tmp/trace" && fail "git 2.48: git merge-tree ran"
rm "$tmp/bin/git"
exit 0
