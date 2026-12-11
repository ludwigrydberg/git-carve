#!/bin/sh
# SPDX-License-Identifier: MIT
# E opens the whole work-tree file in the editor. In the Series pane it
# lists the commit's files, with / to filter them, and opens the chosen
# one at the first line the commit changed, followed to the work tree. In
# a commit's diff it opens at the cursor's line, followed the same way,
# and says so when that line changed since. On the work tree row a single
# changed file opens at once.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

seq 1 20 >a
seq 1 5 >b
commit_all one
sed 's/^5$/five/' a >x && mv x a
sed 's/^3$/three/' b >x && mv x b
commit_all two
{ printf 'x\ny\n'; cat a; } >x && mv x a
commit_all three

cat >"$tmp/editor" <<X
#!/bin/sh
for a in "\$@"; do printf '%s\n' "\$a"; done >"$tmp/args"
exit 0
X
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor"

# wait_opened <line> <file>: the editor was given +line and file
wait_opened() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ] && [ ! -s "$tmp/args" ]; do
		sleep 0.1
		_n=$((_n - 1))
	done
	grep -q "^+$1\$" "$tmp/args" || fail "line $1: $(cat "$tmp/args")"
	grep -q "/$2\$\|^$2\$" "$tmp/args" || fail "file $2: $(cat "$tmp/args")"
	rm -f "$tmp/args"
}

tui_start
tui_focus Series
wait_active Series
# commit two: a's line 5 is line 7 now
keys j E
wait_screen "Open a file of the commit whole"
wait_screen "M b"
keys Enter
wait_opened 7 a
# / filters the list
keys E
wait_screen "Open a file of the commit whole"
keys / b Enter
wait_screen "(filter: b)"
# b comes first now
keys Enter
wait_opened 3 b

# in the commit's diff, at the cursor's line
tui_focus "a"
keys E
wait_opened 7 a

# a line changed since lands on the nearest and the status line says so
sed 's/^five$/FIVE/' a >x && mv x a
commit_all four
keys F5
tui_focus Series
wait_active Series
keys g g j j j E
wait_screen "Open a file of the commit whole"
keys Enter
wait_opened 7 a
wait_screen "the line changed since the commit"

# the work tree row with one changed file opens it at its first change
echo 21 >>a
keys F5 g g E
wait_opened 23 a
tui_quit
