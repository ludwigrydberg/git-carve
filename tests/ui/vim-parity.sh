#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin as the TUI, past its help and questions (vim-help.sh):
# untracked files come in after the tracked ones, a diff over
# carve.diffLimit has the TUI's note and gd loads it, g/ in Files filters
# the list and Esc clears it, O on a conflict's rows takes that conflict,
# J past the series loads older commits under -- up --, a split has the
# TUI's message and its keys in the tab line, a move that conflicts with
# a later commit asks and n gives it up, carve.seriesPane and
# carve.startPane set the view as the TUI starts it, and a conflict
# resolved to another tree stops at ZZ and keeps it at ZZ again.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
printf 'p\n' >b.c
commit_all base
edit "l 10" "l 10 P1"; commit_all "drv: P1"
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all "drv: P2"
edit "l 30 P2x" "l 30 P4"; commit_all "drv: P4"
git branch -q up HEAD~2
git branch -q --set-upstream-to=up
edit "l 5" "l 5 W"; edit "l 6" "l 6 W"; edit "l 7" "l 7 W"
printf 'q\n' >b.c
echo new >n.c

vim_start() {
	tmux_sock
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
}

git config carve.diffLimit 4
vim_start
wait_screen "Series: work tree" 150
# the untracked file comes in once its scan is done
wait_screen "? n.c"
# a.c's diff is over the limit: the TUI's note with the plugin's keys,
# and gd loads it
wait_screen "# (diff of more than 4 lines, over carve.diffLimit; <Space> takes"
vim_focus diff
keys gd
wait_screen "+l 7 W"
wait_gone "(diff of more than 4 lines"
git config --unset carve.diffLimit

# g/ in Files: only the files that match, Esc clears it
vim_focus files
keys g/ b.c Enter
wait_screen "1 file matches /b.c (<Esc> clears it)"
wait_screen "Files /b.c"
screen | grep -q "M a.c" && fail "a.c listed under the filter /b.c: $(screen)"
keys Escape
wait_screen "filter cleared"
wait_screen "M a.c"

# J past the series: older commits under -- up --
git checkout -q -- a.c b.c
rm n.c
keys F5
wait_screen "Nothing to stage"
keys J J
wait_screen "~1    "
keys J
wait_screen " -- up --"
wait_screen "drv: P1"
wait_screen "base"

# a split: the TUI's message and its keys in the tab line
keys K K K
wait_screen "Series: work tree"
keys s
wait_screen "Split HEAD "
keys y
wait_screen "HEAD's changes are unstaged now: stage and commit them piece by piece, then ZZ to finish"
wait_screen "ZZ: finish  X: abort"
keys X
wait_screen "Abort the split and restore "
keys y
wait_screen "split aborted"

# a move that conflicts with a later commit: asked, and n gives it up
head=$(git rev-parse HEAD)
keys F5
keys J J
wait_screen "Commit ~1: a.c"
vim_focus diff
keys gg '/+l 30 P2x$' Enter Space
answer_rewrite
wait_screen "The change conflicts with a commit of the series. Resolve it now? (n: give it up, nothing changes)"
keys n
wait_screen "given up: nothing changed"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "HEAD moved after n"
carve status | grep -q 'nothing in progress' ||
	fail "left in progress: $(carve status)"

# O on a conflict's rows: that conflict only, and its number kept
keys K K
git checkout -q -b theirs HEAD~1
edit "l 10 P1" "l 10 T"; edit "l 30 P2x" "l 30 T"; commit_all "drv: theirs"
git checkout -q main
edit "l 10 P1" "l 10 M"; commit_all "drv: M"
git merge -q theirs >/dev/null 2>&1 && fail "the merge did not conflict"
keys F5
wait_screen "U a.c"
vim_focus files
keys gg '/U a\.c$' Enter
wait_screen "conflict 1 of 2, line 10"
vim_focus diff
keys gg '/^< l 10 M$' Enter O
wait_screen "took ours for conflict 1 of 2 in a.c"
keys gg
wait_screen "conflict 2 of 2, line 30"
git ls-files -u | grep -q a.c || fail "the whole file was resolved"
grep -q '^l 10 M$' a.c || fail "ours not taken for conflict 1: $(grep 'l 10' a.c)"
keys ':qa!' Enter
tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
git merge --abort

# carve.seriesPane and carve.startPane: no Series pane, the cursor in the
# diff
git config carve.seriesPane false
git config carve.startPane diff
edit "l 5" "l 5 S"
vim_start
wait_screen "Diff (unstaged): a.c" 150
screen | grep -q "Series: " && fail "the Series pane shown with carve.seriesPane = false"
keys ':call writefile([bufname("%")], "'"$tmp/buf"'")' Enter
n=$WAIT_TRIES
while [ ! -s "$tmp/buf" ] && [ "$n" -gt 0 ]; do sleep 0.1; n=$((n - 1)); done
grep -q '/diff$' "$tmp/buf" || fail "the cursor not in the diff: $(cat "$tmp/buf")"
keys ':qa!' Enter
tmux -L "$TMUX_SOCK" kill-server 2>/dev/null

# a conflict resolved to another tree than fixup-to makes: ZZ stops and
# names X, and ZZ again asks whether to keep it: n no, y yes
new_repo wrong
printf 'l1\nl2\nl3\n' >f.c
commit_all C1
printf 'l1\nL2 typo\nl3\n' >f.c
commit_all C2
printf 'l1\nL2 typo\nL3 changed\n' >f.c
commit_all C3
printf 'l1\nL2 fixed\nL3 changed\n' >f.c
must_fail carve fixup-to HEAD~1 f.c o2,n2
printf 'l1\nL2 fixed\nL3 other\n' >f.c
git add f.c
vim_start
wait_screen "ZZ: continue  X: abort" 150
keys ZZ
wait_screen "ZZ then y keeps it"
# ZZ again asks, and n keeps nothing
keys ZZ
wait_screen "keep HEAD as you resolved it"
keys n
wait_screen "not kept: X goes back"
carve status | grep -q '^FIXUP-TO' || fail "not kept: $(carve status)"
keys ZZ
wait_screen "keep HEAD as you resolved it"
keys y
wait_screen "kept as you chose"
carve status | grep -q 'nothing in progress' ||
	fail "left in progress: $(carve status)"
git show HEAD:f.c | grep -q '^L3 other$' || fail "not kept: $(git show HEAD:f.c)"

# a split of an older commit whose replay stops stays: ZZ again goes on
tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
new_repo replay
printf 'a\n' >a.c
commit_all C1
printf 'b\n' >b.c
printf 'c\n' >c.c
commit_all C2
printf 'd\n' >d.c
commit_all C3
tip=$(git rev-parse HEAD)
carve split HEAD~1 >/dev/null || fail "split"
carve stage-file b.c
carve commit -m C2b >/dev/null || fail "commit b"
carve stage-file c.c
carve commit -m C2c >/dev/null || fail "commit c"
git_shim "case \"\$*\" in *'rebase --continue'*)
	[ -e '$tmp/stopped' ] || { : >'$tmp/stopped'; echo 'error: injected' >&2; exit 1; } ;;
esac"
vim_start
wait_screen "SPLIT" 150
keys ZZ
wait_screen "replaying the commits above it stopped"
wait_screen "not replayed yet"
keys ZZ
wait_screen "split finished"
[ "$(git log --format=%s | tr '\n' '|')" = "C3|C2c|C2b|C1|" ] ||
	fail "series: $(git log --format=%s)"
[ "$(tree_of HEAD)" = "$(tree_of "$tip")" ] || fail "tip tree"
rm -f "$tmp/bin/git"

# what an interrupted operation left behind is offered for cleanup, and a
# kept snapshot of the work tree is named, as the TUI does at startup
tmux -L "$TMUX_SOCK" kill-server 2>/dev/null
new_repo leftovers
printf 'a\n' >a.c
commit_all base
mkdir -p .git/carve
printf 'x\n' >.git/carve/target
git update-ref refs/worktree/carve/worktree HEAD
vim_start
wait_screen "Clean them up?" 150
keys y
wait_screen "kept a snapshot of your work tree"
[ -e .git/carve/target ] && fail "y kept the state"
git rev-parse -q --verify refs/worktree/carve/worktree >/dev/null ||
	fail "snapshot removed"
exit 0
