#!/bin/sh
# SPDX-License-Identifier: MIT
# d on lines of a commit whose taking out changes nothing (a last line
# without a newline paired with the same line that gets one for a line
# added after it) says so and changes nothing.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\nb' >n.txt
commit_all "n: base"
printf 'a\nb\nx y' >n.txt
commit_all "n: x y"
before=$(state)

# a clean work tree starts on HEAD
tui_start
wait_screen 'Commit HEAD (1)'
wait_screen 'x y'
tui_focus 'Commit HEAD:'
step_keys / '-b$' Enter v j d
wait_screen 'Drop the selected lines'
keys y
wait_screen 'changes nothing'
close_box
[ "$(state)" = "$before" ] || fail "the repository changed"
tui_quit
