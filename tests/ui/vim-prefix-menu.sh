#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI: a prefix such as g waits for its second key
# with no time limit and opens no popup. A key typed on at once runs its
# action with nothing drawn, and after 'timeoutlen' only a hint on the
# command line says what can follow. Esc ends the sequence and nothing
# else, the marks stay. ? after the prefix opens a list of the keys that
# follow it in the window in focus. j, k and the arrows move, Enter or a
# row's last key runs it, Esc and q close it, other keys do nothing. A
# rewrite it starts asks first and a no changes nothing. Vim's own g
# commands keep their count and the keys after them, a longer mapping of
# the user's and the user's own g? stay, the message window and other
# buffers get no prefix, and no option changes. The keys rebound under a
# comma list there. The terminal output shows that a typed sequence draws
# neither the hint nor the list.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\nb\nc\n' >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
echo d >>a.c
commit_all "drv: one"
printf 'a\nB\nc\nd\ne\nf\ng\nh\ni\n' >a.c
echo e >b.c
git add b.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)

# vp_start <vim commands>: Vim with the plugin and Carve open, what it
# writes to the terminal in $tmp/stream
vp_start() {
	tmux_sock
	: >"$tmp/stream"
	tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 160 -y 40 -s t \
		"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
		--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
		--cmd 'set ttimeout ttimeoutlen=50 timeoutlen=200' $1 \
		-c 'runtime plugin/carve.vim' -c Carve" ||
		fail "tmux new-session"
	trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
	wait_screen "Series: " 150
	tmux -L "$TMUX_SOCK" pipe-pane -t t -o "cat >>'$tmp/stream'" ||
		fail "tmux pipe-pane"
}
# vp_never <text>: Vim never wrote text to the terminal
vp_never() {
	grep -q -F "$1" "$tmp/stream" && fail "drew '$1'"
	return 0
}
# vp_eval <expr>: its value in the window in focus
vp_eval() {
	rm -f "$tmp/eval"
	keys ":call writefile([string($1)], '$tmp/eval')" Enter
	n=0
	while [ ! -s "$tmp/eval" ]; do
		[ $n -lt 50 ] || fail "no value of $1"
		sleep 0.1
		n=$((n + 1))
	done
	cat "$tmp/eval"
}
# vp_row <text>: a row of the list
vp_row() {
	screen | grep -q -F "$1" || fail "no row $1: $(screen | tail -n 16)"
}
# vp_lacks <key>: no row of the list for it
vp_lacks() {
	screen | grep -q -E "[^a-zA-Z]$1  " && fail "$1 listed: $(screen | tail -n 16)"
	return 0
}
# vp_files: the line of the diff that says one file or all
vp_files() {
	screen | grep -E "Diff \(|Unstaged  "
}
# vp_toggled <before>: gF has run, the line differs from before
vp_toggled() {
	n=0
	while [ "$(vp_files)" = "$1" ]; do
		[ $n -lt 50 ] || fail "gF did not run: $(vp_files)"
		sleep 0.1
		n=$((n + 1))
	done
}
# vp_staged <n>: until the index has n changed lines
vp_staged() {
	n=0
	while [ "$(git diff --cached --numstat | awk '{ s += $1 + $2 } END { print s + 0 }')" != "$1" ]; do
		[ $n -lt 50 ] || fail "not $1 lines staged: $(git diff --cached --numstat)"
		sleep 0.1
		n=$((n + 1))
	done
}

vp_start "--cmd 'let g:carve_keys = {\"all-files\": \"gF\"}' \
	--cmd \"nnoremap gxy <Cmd>call writefile(['y'], '$tmp/gxy')<CR>\""
vim_focus diff

# typed on at once or after a wait: gF runs once, and only the wait shows
# the hint
before=$(vp_files)
keys gF
vp_toggled "$before"
vp_never "Choose an action"
before=$(vp_files)
keys g
keys F
vp_toggled "$before"
before=$(vp_files)
keys g
wait_screen "g...  Choose an action   ? Show commands   Esc Cancel"
keys F
vp_toggled "$before"
wait_gone "Choose an action"
vp_never "after g"

# Esc ends the sequence only: the five lines marked stay marked
keys gg ')' ')'
keys m m m m m
keys g
wait_screen "Choose an action"
keys Escape
wait_gone "Choose an action"
keys Space
vp_staged 6
keys u
vp_staged 1

# ? opens the list, Enter runs the row chosen
keys g '?'
wait_screen "Keys in the diff after g"
vp_row "gF  one file at a time, or the diffs of all files"
vp_row "gm  mark a changed line and its pair"
vp_lacks gs
vp_lacks gD
# another key does nothing, j k and the arrows move
keys x
vp_row "gF  one file at a time"
rows=$(screen | sed -n 's/^.*[^a-zA-Z]\(g.\)  .*/\1/p' | tr '\n' ' ')
case $rows in
"g/ ga gd gF "*) ;;
*) fail "order: $rows" ;;
esac
before=$(vp_files)
keys j Down k Up j j j Enter
wait_gone "after g"
vp_toggled "$before"
# a row's last key runs it, Esc and q close
before=$(vp_files)
keys g '?'
wait_screen "Keys in the diff after g"
keys F
wait_gone "after g"
vp_toggled "$before"
for k in Escape q; do
	keys g '?'
	wait_screen "Keys in the diff after g"
	keys $k
	wait_gone "after g"
done

# Vim's own g commands, with their count and the keys after them
keys G
[ "$(vp_eval "line('.')")" -gt 3 ] || fail "G stayed near the top"
keys 3gg
[ "$(vp_eval "line('.')")" = 3 ] || fail "3gg: not on line 3"
keys ggj
[ "$(vp_eval "line('.')")" = 2 ] || fail "ggj: not on line 2"
keys 3g
wait_screen "Choose an action"
keys g
wait_gone "Choose an action"
[ "$(vp_eval "line('.')")" = 3 ] || fail "3g g: not on line 3"
# the user's longer mapping
keys gxy
n=0
while [ ! -s "$tmp/gxy" ]; do
	[ $n -lt 50 ] || fail "gxy did not run"
	sleep 0.1
	n=$((n + 1))
done
# Z without the finish here: no ?
keys Z
wait_screen "Z...  Choose an action   Esc Cancel"
keys Escape
wait_gone "Choose an action"

# a rewrite from the list asks first, and no changes nothing
vim_focus series
keys F5
wait_screen "Series: work tree"
keys j
state=$(git rev-parse HEAD; git write-tree; git diff)
keys g '?'
wait_screen "Keys in the Series pane after g"
vp_row "gR  drop the commit from the series"
keys R
wait_screen "y Confirm"
keys n
wait_gone "y Confirm"
keys g R
wait_screen "y Confirm"
keys n
wait_gone "y Confirm"
[ "$(git rev-parse HEAD; git write-tree; git diff)" = "$state" ] ||
	fail "a no to gR changed the repository"

# a narrow window: the short hint
vim_resize 45
keys g
wait_screen "g...  ? commands   Esc cancel"
keys Escape
wait_gone "? commands"
vim_resize 160

# the message window and other buffers: no prefix, no option changed
vim_focus message
[ "$(vp_eval "maparg('g', 'n')")" = "''" ] || fail "a g mapping in the message window"
keys ":new" Enter
[ "$(vp_eval "maparg('g', 'n') .. maparg('g?', 'n')")" = "''" ] ||
	fail "a g mapping in another buffer"
[ "$(vp_eval "&timeoutlen")" = 200 ] || fail "timeoutlen changed"
tmux -L "$TMUX_SOCK" kill-server

# rebound under a comma, and the user's own g?
vp_start "--cmd \"let g:carve_keys = {'absorb': ',a', 'squash-into': ',s', 'trailers': ',t'}\" \
	--cmd \"nnoremap g? <Cmd>call writefile(['q'], '$tmp/gq')<CR>\""
vim_focus series
keys ',' '?'
wait_screen "Keys in the Series pane after ,"
vp_row ",s  squash commits into an older one"
vp_row ",t  add a trailer"
keys Escape
wait_gone "after ,"
keys ','
wait_screen ",...  Choose an action"
keys Escape
wait_gone "Choose an action"
vim_focus diff
keys ',' '?'
wait_screen "Keys in the diff after ,"
vp_row ",a  move every change"
vp_lacks ",s"
keys Escape
wait_gone "after ,"
# g? is the user's: it runs, typed on or after the hint, which offers no
# list
keys 'g?'
n=0
while [ ! -s "$tmp/gq" ]; do
	[ $n -lt 50 ] || fail "the user's g? did not run"
	sleep 0.1
	n=$((n + 1))
done
rm -f "$tmp/gq"
keys g
wait_screen "g...  Choose an action   Esc Cancel"
keys '?'
n=0
while [ ! -s "$tmp/gq" ]; do
	[ $n -lt 50 ] || fail "the user's g? did not run after the hint"
	sleep 0.1
	n=$((n + 1))
done
vp_never "after g"
exit 0
