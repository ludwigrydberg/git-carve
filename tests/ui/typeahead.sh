#!/bin/sh
# SPDX-License-Identifier: MIT
# Keys typed ahead do not stop the reload that follows an action, since
# they are meant for its result: with every git diff slow (longer than
# the moment after which a key stops a load), two hunks staged with one
# burst of keys are both staged. A slow load the cursor moved to waits
# for Tab too, which is meant for the diff, and only moving on or Esc
# stop it (big-files.sh).
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

awk 'BEGIN { for (i = 1; i <= 30; i++) print "line " i }' >f.c
commit_all base
awk 'BEGIN { for (i = 1; i <= 30; i++)
	print (i % 10 == 5 ? "LINE " : "line ") i }' >f.c

tui_start
wait_screen "M f.c"
keys Tab
wait_active "Unstaged: f.c"
wait_screen "+LINE 5"
# from now on every diff takes a second
git_shim 'case " $* " in *" diff "*) sleep 1 ;; esac'
keys a Space a Space
n=$WAIT_TRIES
while [ "$n" -gt 0 ] && [ "$(git diff --cached | grep -c '^+LINE')" != 2 ]; do
	sleep 0.1
	n=$((n - 1))
done
[ "$(git diff --cached | grep -c '^+LINE')" = 2 ] ||
	fail "typed ahead, staged: $(git diff --cached | grep -c '^+LINE') of 2: $(screen | tail -2)"
screen | grep -q 'loading stopped by a key' && fail "a key typed ahead stopped a load"
# the reload after the last stage takes its seconds
wait_idle
# Tab during a slow load moved to waits for its diff (of an untracked
# file, which the background cache does not hold)
echo N >n.t
keys BTab C-l
wait_screen "Untracked (1)"
keys / n.t Enter
wait_screen "loading the diff of n.t"
keys Tab
wait_active "Unstaged: n.t"
wait_screen "+N"
screen | grep -q 'loading stopped by a key' && fail "Tab stopped the load"
rm "$tmp/bin/git"
wait_idle
tui_quit
exit 0
