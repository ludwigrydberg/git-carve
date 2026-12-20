#!/bin/sh
# SPDX-License-Identifier: MIT
# The keys that change something do from the Series pane, where git carve
# starts, what they do from the Files pane, and u undoes each of them one
# entry at a time: Space both ways (a partly staged file too), d, and t on
# the work tree row act on the file of the Files cursor, e on a commit
# rewords it. On a commit Space, d and t leave the work tree alone. Each
# check compares HEAD, the index and the work tree with the start.
# matrix: M3 M4 M5 M6 M9 M10 M21 M22 M29
. "$(dirname "$0")/../lib-tmux.sh"
# the layout and start pane users get (lib.sh)
CARVE_TEST_LAYOUT=default
new_repo

printf 'f1\nf2\n' >f.c
printf 'g1\ng2\n' >g.c
printf 'p1\np2\np3\n' >p.c
commit_all "C1: base"
printf 'g1\ng2 C2\n' >g.c
commit_all "C2: touch g"
c2=$(git rev-parse HEAD)
printf 'f1 x\nf2\n' >f.c
printf 'g1\ng2 C2\ng3 wt\n' >g.c
printf 'p1 staged\np2\np3\n' >p.c
git add p.c
printf 'p1 staged\np2\np3 unstaged\n' >p.c
start=$(state)

cat >"$tmp/editor" <<'X'
#!/bin/sh
printf 'C2: touch g again\n' >"$1"
X
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor"

# same_as_start <what>: HEAD, index and work tree as at the start, once
# the TUI is done with the key, as its status refresh holds index.lock
# where git write-tree fails
same_as_start() {
	wait_idle
	[ "$(state)" = "$start" ] || fail "$1: not as at the start
$(git status --short)"
}

# wait_file <path> <text>: the work tree's file has the text
wait_file() {
	printf '%b' "$2" >"$tmp/want"
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		cmp -s "$1" "$tmp/want" && return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	screen >&2
	fail "$1 is not as wanted: $(cat "$1")"
}

# files_to <regex> [last]: the Files cursor on the first row from the
# top that matches (the Staged section comes first), or with last on the
# last row, then the Series pane again
files_to() {
	tui_focus Files
	if [ "${2:-}" = last ]; then
		step_keys G
	else
		step_keys g g
		_n=12
		until fcur | grep -q -- "$1"; do
			_n=$((_n - 1))
			[ "$_n" -gt 0 ] || fail "no row $1 in Files"
			step_keys j
		done
	fi
	wait_fcur "$1"
	tui_focus Series
}

tui_start
wait_active Series

# an earlier entry, a file staged from the Files pane
files_to 'M f.c'
tui_focus Files
step_keys Enter
tui_focus Series
wait_index f.c 'f1 x\nf2\n'

# Space on the work tree row stages the file of the Files cursor, u takes
# it back and a second u the entry before it
files_to 'M g.c'
step_keys Space
wait_index g.c 'g1\ng2 C2\ng3 wt\n'
keys u
wait_index g.c 'g1\ng2 C2\n'
keys u
wait_index f.c 'f1\nf2\n'
same_as_start "two undos"

# a partly staged file, staged whole and back
files_to 'M p.c' last
step_keys Space
wait_index p.c 'p1 staged\np2\np3 unstaged\n'
keys u
wait_index p.c 'p1 staged\np2\np3\n'
same_as_start "partly staged file"

# the other way, the Staged section's file unstaged and back
files_to 'M p.c'
step_keys Space
wait_index p.c 'p1\np2\np3\n'
keys u
wait_index p.c 'p1 staged\np2\np3\n'
same_as_start "unstaged file"

# d discards the file's unstaged changes, u puts them back
files_to 'M f.c'
keys d
wait_screen "Discard"
keys y
wait_file f.c 'f1\nf2\n'
keys u
wait_file f.c 'f1 x\nf2\n'
same_as_start "discard"

# e on a commit rewords it, u brings the commit back
keys J
wait_screen "C2: touch g"
keys e
_n=$WAIT_TRIES
until [ "$(git log -1 --format=%s)" = "C2: touch g again" ]; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "not reworded: $(git log -1 --format=%s)"
	sleep 0.1
done
keys u
_n=$WAIT_TRIES
until [ "$(git rev-parse HEAD)" = "$c2" ]; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "reword not undone"
	sleep 0.1
done
same_as_start "reword"

# on a commit Space, d and t do not reach the work tree's file of the
# commit's file of that name
wait_screen "C2: touch g"
for k in Space d t; do
	step_keys "$k"
	close_box
	same_as_start "$k on a commit"
done
tui_quit

# t on the work tree row moves the file into an older commit, with
# nothing staged, and u brings all back
git reset -q
start=$(state)
tui_start
wait_active Series
files_to 'M f.c'
keys t
wait_screen "Move all changes of f.c into which commit?"
keys j Enter
wait_screen 'new id'
screen | tail -n 1 | grep -q '^Move all changes of f.c into [0-9a-f]*' ||
	fail "question: $(screen | tail -n 1)"
keys y
wait_screen 'moved all changes of f.c into "C1: base"'
[ "$(git show HEAD~1:f.c)" = "$(printf 'f1 x\nf2')" ] ||
	fail "t content: $(git show HEAD~1:f.c)"
step_keys u
_n=$WAIT_TRIES
until [ "$(state)" = "$start" ]; do
	_n=$((_n - 1))
	[ "$_n" -gt 0 ] || fail "t not undone: $(git log --oneline)"
	sleep 0.1
done
tui_quit
check_sanitizers
