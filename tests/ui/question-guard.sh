#!/bin/sh
# SPDX-License-Identifier: MIT
# A question answered after a git from elsewhere changed the repository
# while it was open. A yes is refused when HEAD, its branch or the index
# is no longer what the screen showed: the move of one line does not take
# along what another git staged, a split does not split the commit made
# meanwhile, and the commits stay on the branch they were on. A no or a
# cancelled list leaves no undo entry, so u cannot take back the commit
# another git made. Each case checks the branches, the index, the work
# tree and the undo entries. The move also with an index without its
# checksum (index.skipHash), which only the file itself tells changed.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo
top=$tmp

# guard_fixture <name>: a new sensor repository, the cwd
guard_fixture() {
	sh "$TESTS_DIR/demo/sensor.sh" "$top/$1"
	cd "$top/$1" || fail "no fixture $1"
}
# guard_undo: the undo entries
guard_undo() { carve undo --list 2>&1; }
# guard_close: Esc closes the box of a refusal
guard_close() {
	keys Escape
	wait_gone "nothing done, look again"
}
# guard_tips: every branch and where it points, and HEAD's branch
guard_tips() {
	git for-each-ref --format='%(refname) %(objectname)' refs/heads
	git symbolic-ref -q HEAD || echo detached
}

# 1. the move of one line: another git stages a file while the question
# is open, and the yes is refused with that file still staged, with the
# index as git writes it and without its checksum
for setup in default skiphash; do
	guard_fixture "move-$setup"
	if [ $setup != default ] && ! index_setup $setup; then
		echo "$setup: not in $(git version)"
		continue
	fi
	tui_start
	wait_screen "Series: work tree"
	keys 3 t
	wait_screen "which commit?"
	keys Enter
	wait_screen "y Confirm"
	echo unrelated >unrelated
	git add unrelated
	staged=$(git write-tree)
	tips=$(guard_tips)
	undo0=$(guard_undo)
	keys y
	wait_screen "the index changed while the question was open"
	[ "$(guard_tips)" = "$tips" ] || fail "move $setup: the branches changed"
	[ "$(git write-tree)" = "$staged" ] || fail "move $setup: the index changed"
	[ "$(git diff --stat | tail -n 1)" = " 1 file changed, 2 insertions(+)" ] ||
		fail "move $setup: the work tree changed: $(git diff --stat)"
	[ "$(guard_undo)" = "$undo0" ] || fail "move $setup: an undo entry: $(guard_undo)"
	# the same staged while the list is open, before the question
	git reset -q unrelated
	guard_close
	keys t
	wait_screen "which commit?"
	git add unrelated
	staged=$(git write-tree)
	keys Enter
	wait_screen "y Confirm"
	keys y
	wait_screen "the index changed while the question was open"
	[ "$(git write-tree)" = "$staged" ] || fail "move $setup after the list: the index"
	[ "$(guard_tips)" = "$tips" ] || fail "move $setup after the list: the branches"
	[ "$(guard_undo)" = "$undo0" ] || fail "move $setup after the list: an undo entry"
	tui_quit
done

# what is staged moved: another git stages more, the yes is refused
guard_fixture staged
git add sensor.c
tui_start
wait_screen "Series: work tree"
keys 4
wait_screen "Staged (1)"
keys G t
wait_screen "Move what is staged into which commit?"
keys Enter
wait_screen "y Confirm"
echo more >more.c
git add more.c
staged=$(git write-tree)
tips=$(guard_tips)
keys y
wait_screen "the index changed while the question was open"
[ "$(git write-tree)" = "$staged" ] || fail "staged: the index changed"
[ "$(guard_tips)" = "$tips" ] || fail "staged: the branches changed"
[ -z "$(guard_undo)" ] || fail "staged: an undo entry: $(guard_undo)"
tui_quit

# 4. the move: HEAD goes to another branch at the same commit while the
# question is open, and the yes is refused with both branches where
# they were
guard_fixture branch
tui_start
wait_screen "Series: work tree"
keys 3 t
wait_screen "which commit?"
keys Enter
wait_screen "y Confirm"
git switch -q -c other
tips=$(guard_tips)
keys y
wait_screen "HEAD went to another branch while the question was open"
[ "$(guard_tips)" = "$tips" ] || fail "branch: the branches changed"
[ -z "$(guard_undo)" ] || fail "branch: an undo entry: $(guard_undo)"
tui_quit

# 2. split HEAD: another git commits while the question is open, and the
# yes is refused, the new commit kept, no split begun
guard_fixture split
git restore sensor.c
tui_start
wait_screen "Series: HEAD"
keys s
wait_screen 'Split HEAD 0119864 "docs: describe temperature units"?'
echo new >new
git add new
git commit -q -m "new: add a file"
tips=$(guard_tips)
keys y
wait_screen "HEAD moved while the question was open"
[ "$(guard_tips)" = "$tips" ] || fail "split: the branches changed"
[ -z "$(git status --porcelain)" ] || fail "split: not clean: $(git status)"
[ "$(carve split --status 2>&1)" = "no split in progress" ] ||
	fail "split: a split began: $(carve split --status 2>&1)"
[ -z "$(guard_undo)" ] || fail "split: an undo entry: $(guard_undo)"

# 3. no to split HEAD while another git commits: no undo entry, and u
# cannot take that commit back
guard_close
keys s
wait_screen "Split HEAD"
echo more >>README
git commit -q -a -m "docs: more"
tips=$(guard_tips)
keys n
wait_gone "Split HEAD"
[ -z "$(guard_undo)" ] || fail "no: an undo entry: $(guard_undo)"
keys u
wait_screen "nothing to undo"
[ "$(guard_tips)" = "$tips" ] || fail "no then u: the branches changed"
keys Escape
wait_gone "nothing to undo"
# the same for a list cancelled with Esc
printf '    if (raw < 0) return -1;\n' >>sensor.c
keys 3 t
wait_screen "which commit?"
echo again >>README
git commit -q -a -m "docs: again"
tips=$(guard_tips)
keys Escape
wait_gone "which commit?"
[ -z "$(guard_undo)" ] || fail "Esc: an undo entry: $(guard_undo)"
[ "$(guard_tips)" = "$tips" ] || fail "Esc: the branches changed"
tui_quit
exit 0
