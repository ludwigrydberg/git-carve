#!/bin/sh
# SPDX-License-Identifier: MIT
# The series in the Vim plugin: t moves lines into an older commit chosen
# in a menu, t on a commit's lines into a new commit, e edits a commit's
# lines in a buffer that :w applies, f and S make and squash a fixup!, F
# writes an amend! message in the Message pane,
# ga absorbs, and gS gc o D show and hide what the TUI does.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

printf '1\n2\n3\n4\n5\n6\n7\n8\n9\n' >a.c
printf 'p\nq\n' >b.c
commit_all base
printf '1\nTWO\n3\n4\n5\n6\n7\n8\n9\n' >a.c
printf 'p\nQ\n' >b.c
commit_all "drv: one"
printf '1\nTWO\n3\n4\n5\n6\n7\nEIGHT\nNINE\n' >a.c
commit_all "drv: two"
one=$(git rev-parse HEAD~1)

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
# ttimeout as defaults.vim sets it, else Esc waits for more keys
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: HEAD" 150

# The message line cleared, so that a wait for a message sees the next
# one and not one an earlier step left.
clear_msg() {
	keys ':echo' Enter
	wait_gone "moved "
}

# t: lines of two files into ~1, chosen in the menu, in one rewrite that
# one u takes back
printf '1\nTWO!\n3\n4\n5\n6\n7\nEIGHT\nNINE\n' >a.c
printf 'p\nQ!\n' >b.c
head=$(git rev-parse HEAD)
# a clean tree opened on HEAD: the work tree's row for its changes
vim_focus series
keys F5 gg
wait_screen "Series: work tree"
wait_screen "   2 +TWO!"
wait_screen "   2 +Q!"
vim_focus diff
wait_screen "Diff (unstaged): a.c"
clear_msg
keys gg '/+TWO!$' Enter gm '/+Q!$' Enter gm t
wait_screen "Move 4 lines of 2 files into which commit?"
keys j Enter
answer_rewrite
wait_screen "moved 4 lines of 2 files into"
# the result names the key that takes it back
screen | grep -q 'moved 4 lines of 2 files into .*  u: undo' ||
	fail "no undo hint: $(screen | tail -n 1)"
[ "$(git show HEAD~1:a.c | sed -n 2p)" = 'TWO!' ] || fail "a.c not in ~1: $(git show HEAD~1:a.c)"
[ "$(git show HEAD~1:b.c | sed -n 2p)" = 'Q!' ] || fail "b.c not in ~1: $(git show HEAD~1:b.c)"
[ -z "$(git --no-optional-locks status --porcelain)" ] || fail "left over: $(git --no-optional-locks status --porcelain)"
keys u
wait_screen "undid the move of 4 lines of 2 files into"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "u left the rewrite"
[ "$(git --no-optional-locks diff --name-only | tr '\n' ' ')" = "a.c b.c " ] ||
	fail "u did not bring both back: $(git --no-optional-locks status --porcelain)"
clear_msg
keys gg '/+TWO!$' Enter gm '/+Q!$' Enter gm t
wait_screen "Move 4 lines of 2 files into which commit?"
keys j Enter
answer_rewrite
wait_screen "moved 4 lines of 2 files into"
[ -z "$(git --no-optional-locks status --porcelain)" ] || fail "left over: $(git --no-optional-locks status --porcelain)"

# t on a commit's line: a new commit on top
keys J
wait_screen "Commit HEAD: a.c"
keys gg '/+NINE$' Enter gm t
wait_screen "a new commit on top"
keys gg Enter
wait_screen ":w moves the lines, Esc gives up"
# the message is written in the Message pane, from the template
keys ggdG i 'drv: nine' Escape ':w' Enter
wait_screen "into a new commit"
[ "$(git log --format=%s | wc -l | tr -d ' ')" = 4 ] ||
	fail "no new commit: $(git log --oneline) $(screen | tail -2)"
git show HEAD | grep -q '^+NINE$' || fail "NINE not on top: $(git show HEAD)"

# e on the commit's line: the buffer has it, :w applies the edit (the
# cursor is back in the diff after the message of the new commit, as
# it came from there)
wait_screen "Commit HEAD: a.c"
# the heights of the Series and Message panes, written to $tmp/rows
top_rows() {
	rm -f "$tmp/rows"
	keys ':call writefile([join(map(getwininfo(), "v:val.height"))], "'"$tmp/rows"'")' Enter
	n=$WAIT_TRIES
	while [ ! -s "$tmp/rows" ] && [ "$n" -gt 0 ]; do sleep 0.1; n=$((n - 1)); done
	awk '{ print $2, $3 }' "$tmp/rows"
}
# g:carve_top_height, kept after the message of the new commit
top="6 6"
r=$(top_rows)
[ "$r" = "$top" ] || fail "the top panes, $top, are $r after a buffer closed"
keys gg '/+NINE$' Enter e
wait_screen "(:w applies it"
# the buffer takes its rows from the diff, not from the panes above
r=$(top_rows)
[ "$r" = "$top" ] || fail "the top panes, $top, are $r while editing"
keys S 'nine' Escape ':w' Enter
wait_screen "has the lines as edited"
git show HEAD | grep -q '^+nine$' || fail "not edited: $(git show HEAD)"
r=$(top_rows)
[ "$r" = "$top" ] || fail "the top panes, $top, are $r after the edit"

# The waits below read the status without refreshing the index, which
# would lock it under the plugin's feet.

# ga: a change to a line of ~1 goes into ~1 once the plan is confirmed
keys K
wait_screen "Series: work tree"
sed 's/^TWO!$/TWO?/' a.c >"$tmp/a" && cp "$tmp/a" a.c
keys F5
wait_screen "+TWO?"
keys ga
wait_screen "Move them?"
keys y
# done when the plugin says so: a clean work tree is also a step of the
# rebase
wait_screen "absorbed 1 change"
[ -z "$(git --no-optional-locks status --porcelain)" ] ||
	fail "not absorbed: $(git --no-optional-locks status --porcelain)"
git log --format=%B | grep -q '^fixup! ' && fail "absorb left a fixup! commit"
git log -p --format=%s | grep -q '^+TWO?$' || fail "TWO? is in no commit"

# f and S: a fixup! for the commit shown, squashed after asking
sed 's/^3$/THREE/' a.c >"$tmp/a" && cp "$tmp/a" a.c
keys F5
wait_screen "Diff (unstaged): a.c"
keys gg '/+THREE$' Enter gm f
wait_screen "A fixup! commit for"
keys Enter
# the answer, not the history, says the request is done: the server
# may still be at work after git log shows the new commit
wait_screen "made a fixup! commit"
git log -1 --format=%s | grep -q '^fixup! ' || fail "no fixup!: $(git log --oneline)"
keys S
wait_screen "Squash 1 fixup into 1 commit, from"
keys y
wait_screen "squashed 1 fixup"
! git log --format=%s | grep -q '^fixup! ' || fail "not squashed: $(git log --oneline)"

# t in Files moves whole files, a binary one too
printf 'bin\0\1\n' >bin
echo text >t.txt
git add bin t.txt
git commit -q -m "drv: add bin and t"
binc=$(git rev-parse HEAD)
printf 'bin\0\2\n' >bin
echo text2 >t.txt
vim_focus files
wait_screen " Files"
keys F5
# the rows of this step, not a list of two files drawn before
wait_screen "  M bin"
wait_screen "  M t.txt"
clear_msg
keys gg '/  M bin$' Enter V j t
wait_screen "Move all changes of 2 files into which commit?"
keys Enter
wait_screen "moved all changes of 2 files into"
[ "$(git rev-parse HEAD:bin)" = "$(git hash-object bin)" ] ||
	fail "bin was not moved: $(git log --stat --format=%s -2) $(screen)"
[ "$(git show HEAD:t.txt)" = text2 ] || fail "t.txt was not moved"
[ -z "$(git --no-optional-locks status --porcelain)" ] || fail "left: $(git --no-optional-locks status --porcelain)"

# 3Gs in Series splits the commit of row 3 (~1), the keys together with
# no wait: the action reads the row, not what the panes show yet
vim_focus series
wait_screen "Series: work tree"
one=$(git rev-parse HEAD~1)
keys 3G s
wait_screen "(the commits above it are replayed when it is finished)?"
keys y
wait_screen "SPLIT"
[ "$(git rev-parse refs/worktree/carve/orig)" = "$one" ] ||
	fail "3Gs split $(git rev-parse refs/worktree/carve/orig), not ~1 $one"
keys X
wait_screen "Abort the split and restore "
keys y
wait_screen "split aborted"
wait_screen "Series: work tree"

# s splits the commit selected, not one made outside since
keys ':call carve#view#Focus("series")' Enter
keys 2G
wait_screen "Series: HEAD"
selected=$(git rev-parse HEAD)
git commit -q --allow-empty -m "drv: made outside"
keys s
# no longer HEAD: the question says the commits above it are replayed
wait_screen "Split $(git rev-parse --short "$selected") "
wait_screen "(the commits above it are replayed when it is finished)?"
keys y
wait_screen "SPLIT"
[ "$(git rev-parse refs/worktree/carve/orig)" = "$selected" ] ||
	fail "s split $(git rev-parse refs/worktree/carve/orig), not the selected $selected"
keys X
wait_screen "Abort the split and restore "
keys y
wait_screen "split aborted"

# F: the new message of an amend! commit in the Message pane, from the
# commit's own. Esc gives up and the cursor is back in Files, :w commits
keys ':call carve#view#Focus("files")' Enter
head=$(git rev-parse HEAD)
subject=$(git log -1 --format=%s)
keys F
wait_screen "An amend! commit for"
keys Enter
wait_screen ":w commits it, Esc gives up"
screen | grep -q "|$subject" || fail "no message of HEAD: $(screen)"
keys Escape
wait_screen "given up: nothing changed"
[ "$(git rev-parse HEAD)" = "$head" ] || fail "Esc committed: $(git log -1 --format=%s)"
screen | grep -q ":w commits it" && fail "the message still waits: $(screen)"
keys F
wait_screen "An amend! commit for"
keys Enter
wait_screen ":w commits it, Esc gives up"
keys ggdG i 'drv: better' Escape ':w' Enter
# the title goes once the commit is made
wait_gone ":w commits it, Esc gives up"
[ "$(git log -1 --format=%s)" = "amend! $subject" ] ||
	fail "amend!: $(git log -1 --format=%s)"
git log -1 --format=%b | grep -q '^drv: better$' || fail "message: $(git log -1 --format=%B)"
git reset -q --hard "$head"
keys F5

# the panes: hidden, shown, zoomed, and a commit in a tab
keys ':call carve#view#Focus("files")' Enter
keys gS
wait_gone "Series: "
keys gS
wait_screen "Series: "
keys gc
wait_gone " Message "
keys gc
wait_screen " Message "
keys D
wait_screen "commit HEAD"
keys q
wait_screen "Series: "
exit 0
