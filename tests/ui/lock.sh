#!/bin/sh
# SPDX-License-Identifier: MIT
# The TUI and git-carve-serve take turns: while a batch of the server is
# of two files stopped before it publishes, Enter in Files is refused with who holds
# the lock and changes nothing, and works once the batch is done.
. "$(dirname "$0")/../lib-tmux.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
printf '1\n' >a
printf '1\n' >b
printf '1\n' >c
commit_all base
printf '1\n2\n' >a
printf '1\n2\n' >b
printf '1\n2\n' >c

tui_start
wait_screen "Unstaged (3)"
pause_at batch:publish
echo '{"op":"stage","paths":["b","c"],"sels":["",""]}' |
	GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/s.out" 2>"$tmp/s.err" &
pid=$!
pause_reached $pid
keys Enter
wait_screen "another git carve is at stage"
[ -z "$(git diff --cached --name-only)" ] || fail "staged under the lock"
pause_release
wait $pid || fail "server: $(cat "$tmp/s.err")"
# the refusal is a box that a key closes
keys Escape
wait_gone "another git carve"
keys F5
wait_screen "Staged (2)"
wait_fcur 'M a' || fail "cursor: $(fcur)"
keys Enter
wait_screen "Staged (3)"
[ "$(git diff --cached --name-only | tr '\n' ' ')" = "a b c " ] ||
	fail "staged: $(git diff --cached --name-only)"
tui_quit
exit 0
