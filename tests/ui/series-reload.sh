#!/bin/sh
# SPDX-License-Identifier: MIT
# After a change of the series made without a rebase the TUI reads only
# what changed. A new message leaves every file as it was: no git status
# and no scan for untracked files. A drop changes its own files: the
# status of those alone. Your changes and untracked files stay listed.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

have_git_replay || skip "git replay needs git 2.44"
i=1; while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
echo b >b.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 P1"; commit_all P1
edit "l 20" "l 20 P2"; edit "l 30" "l 30 P2x"; commit_all P2
edit "l 38" "l 38 P3"; commit_all P3
echo mine >>b.c
echo new >u.c
printf '#!/bin/sh\necho "P1: reworded" >"$1"\n' >"$tmp/editor"
chmod +x "$tmp/editor"

TUI_ENV="GIT_EDITOR=$tmp/editor GIT_CARVE_TRACE=$tmp/trace" tui_start
wait_screen 'Untracked (1)'
wait_idle

# since: the processes from line $1 of the trace on
since() {
	sed -n "$(($1 + 1)),\$p" "$tmp/trace"
}

# a new message for P1
keys J J J
wait_screen 'Commit ~2 ('
wait_idle
mark=$(wc -l <"$tmp/trace" | tr -d ' ')
keys r
answer_rewrite
wait_screen 'has its new message'
wait_idle
[ "$(git log -1 --format=%s HEAD~2)" = "P1: reworded" ] ||
	fail "reword: $(git log --format=%s)"
since "$mark" | grep -q ' git replay ' || fail "reword: a rebase"
since "$mark" | grep -q ' status --porcelain' &&
	fail "reword: a status: $(since "$mark")"
since "$mark" | grep -q ' ls-files -z -o' &&
	fail "reword: a scan: $(since "$mark")"
wait_screen 'Untracked (1)'
wait_screen 'b.c'

# a line of P2 dropped: the status of a.c alone
keys K
wait_screen 'Commit ~1 ('
wait_idle
tui_focus 'Commit ~1:'
keys / 'l 30 P2x' Enter v k d
wait_screen 'Drop the lines, from the work tree too'
mark=$(wc -l <"$tmp/trace" | tr -d ' ')
keys y
wait_screen 'dropped from '
wait_idle
git show HEAD~1 | grep -q 'l 30 P2x' && fail "drop: still there"
since "$mark" | grep ' status --porcelain' | grep -qv -- '-- a.c' &&
	fail "drop: a whole status: $(since "$mark")"
since "$mark" | grep -q ' ls-files -z -o' &&
	fail "drop: a scan: $(since "$mark")"
wait_screen 'Untracked (1)'
wait_screen 'b.c'
tui_quit
exit 0
