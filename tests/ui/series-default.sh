#!/bin/sh
# SPDX-License-Identifier: MIT
# Without an upstream the Series pane ends the series at the newest
# published commit: at a branch pushed for CI, unless carve.rewritableRemote
# names it, and then at the remote's default branch.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

i=1; while [ $i -le 30 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git update-ref refs/remotes/origin/main HEAD
git symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
for n in 1 2 3; do
	edit "l $((n * 5))" "l $((n * 5)) P$n"
	commit_all "P$n"
done
git update-ref refs/remotes/origin/ci HEAD~1

TUI_W=110 TUI_H=34 tui_start
wait_screen "Series: HEAD"
wait_screen " -- origin/ci --"
tui_quit

git config carve.rewritableRemote 'origin/ci'
TUI_W=110 TUI_H=34 tui_start
wait_screen "Series: HEAD"
wait_screen " -- origin/main --"
# P1 to P3 are the series, the divider under ~2
screen | awk '/~2 / { s = 1 } s && /-- origin\/main --/ { ok = 1 }
	/-- origin\/main --/ && !s { bad = 1 } END { exit !(ok && !bad) }' ||
	fail "divider: $(screen | head -14)"
tui_quit
