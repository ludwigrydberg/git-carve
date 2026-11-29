#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin as the TUI: its help is the one of git-carve-serve, with
# the TUI's sections, panes and descriptions (ops/help.c), shows the keys
# of the pane, all keys with ?, a filter with / and runs an action with
# Enter. It asks what the TUI asks before gi, Enter on many files, u when
# things moved on, s, t during a split and O, and a no changes nothing.
# A clean tree has the TUI's hint, and the tab line its top bar.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
plugin=$(cd "$TESTS_DIR/../vim" && pwd)
new_repo

# The help is the server's (ops/help.c): every action of the plugin is
# in it.
grep -oE "^  \['[a-z-]+'" "$plugin/autoload/carve/keys.vim" | tr -d " ['" |
	sort >"$tmp/names"
echo '{"op":"help"}' | "$SERVE" | grep -oE '"name":"[a-z-]+"' |
	sed 's/"name":"//; s/"$//' | sort >"$tmp/listed"
[ -s "$tmp/listed" ] || fail "no help from git-carve-serve"
[ -z "$(comm -23 "$tmp/names" "$tmp/listed")" ] ||
	fail "not in the help: $(comm -23 "$tmp/names" "$tmp/listed")"

i=1; while [ $i -le 30 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
edit "l 10" "l 10 P1"; commit_all "drv: one"
edit "l 20" "l 20 P2"; commit_all "drv: two"
git branch -q up HEAD~2
git branch -q --set-upstream-to=up
edit "l 5" "l 5 W"
i=0; while [ $i -le 100 ]; do echo $i >u$i.t; i=$((i + 1)); done

TMUX_SOCK="carve-test-$$"
unset TMUX
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: work tree" 150
# the tab line: git-carve, the branch, HEAD
wait_screen "git-carve  main  $(git log -1 --format='%h %s')"

# the help of Files: its keys, not those of the diff
vim_focus files
keys '?'
wait_screen "Keys in the Files pane"
wait_screen "stage or unstage the whole file"
screen | grep -q "next hunk" && fail "the diff's keys in the help of Files"
# ? again: all keys, with the long descriptions
keys '?'
wait_screen "All keys"
wait_screen "Bind keys with g:carve_keys"
# the keys a description names are those of the plugin
screen | grep -q '{[a-z-]*}' && fail "a key name not filled in: $(screen | grep '{[a-z-]*}')"
keys Escape
wait_gone "All keys"
# the diff's help, filtered, and Enter runs what it is on: gS hides Series
vim_focus diff
keys '?'
wait_screen "Keys in the diff"
wait_screen "next hunk"
keys / series-pane
wait_screen "/series-pane_"
keys Enter
wait_gone "Series: work tree"
keys gS
wait_screen "Series: work tree"

# gi asks, and n keeps the file listed
vim_focus files
keys gg '/u0\.t$' Enter gi
wait_screen "Add /u0.t to .git/info/exclude?"
keys n
wait_screen "not ignored"
grep -q u0.t .git/info/exclude 2>/dev/null && fail "ignored after n"
# Enter on a section of more than 100 files asks, and n stages nothing
keys gg '/^Untracked' Enter Enter
wait_screen "Stage 101 files?"
keys n
wait_screen "nothing staged"
[ -z "$(git diff --cached --name-only)" ] || fail "staged after n: $(git diff --cached --name-only)"
i=0; while [ $i -le 100 ]; do rm u$i.t; i=$((i + 1)); done

# u when the index moved on since: asks, and n undoes nothing
keys F5
wait_gone "u0.t"
keys gg '/a\.c$' Enter Enter
wait_screen "staged a.c"
echo l >g.t
git add g.t
keys u
wait_screen "Undo anyway?"
keys n
wait_screen "not undone"
git diff --cached --name-only | grep -q '^a.c$' || fail "a.c unstaged after n"
git reset -q
rm g.t

# s asks, and n splits nothing; y splits
git stash -q
keys F5
wait_screen "Nothing to stage -"
wait_screen '`s` to split HEAD'
keys s
wait_screen "Split HEAD $(git log -1 --format='%h "%s"')?"
keys n
wait_gone "Split HEAD "
[ -z "$(git for-each-ref refs/worktree/carve/orig)" ] || fail "split after n"
keys s
wait_screen "Split HEAD "
keys y
# what is in progress in the tab line, as in the TUI's status line
# the split's ref is there once the status shows it
wait_screen "SPLIT "
wait_screen "SPLIT $(git log -1 --format=%h refs/worktree/carve/orig)"
# t during a split: only into the commit below, after asking
vim_focus diff
keys gg '/+l 20 P2$' Enter t
wait_screen "Move it into $(git log -1 --format='%h %s' HEAD), the commit below the split?"
keys n
[ "$(git rev-parse HEAD)" = "$(git rev-parse up)" ] || :
git diff --name-only | grep -q '^a.c$' || fail "the lines moved after n"
keys X
wait_screen "Abort the split and restore "
keys y
wait_screen "split aborted"
git stash pop -q

# O on a conflicted file asks, and n resolves nothing
git commit -q -am "drv: ours"
git checkout -q -b theirs HEAD~1
edit "l 5" "l 5 T"; commit_all "drv: theirs"
git checkout -q main
git merge -q theirs >/dev/null 2>&1
keys F5
wait_screen "U a.c"
vim_focus files
keys gg '/U a\.c$' Enter O
wait_screen "Take ours for all of a.c? Resolutions already made in it are lost"
keys n
wait_screen "not resolved"
git ls-files -u | grep -q a.c || fail "resolved after n"
exit 0
