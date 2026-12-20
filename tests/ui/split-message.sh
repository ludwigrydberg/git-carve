#!/bin/sh
# SPDX-License-Identifier: MIT
# e in the Message pane during a split starts from the message of the
# commit split (vim-split-message.sh). Its #define line is message, not
# comment, and c commits the first part with it.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

echo a >a.c
echo b >b.c
commit_all base
echo a2 >>a.c
echo b2 >>b.c
printf 'drv: two things\n\nUse this value\n#define TIMEOUT 20\n' >"$tmp/msg"
carve stage-file a.c && carve stage-file b.c || fail stage
carve commit -F "$tmp/msg" >/dev/null || fail commit
carve split >/dev/null || fail split
carve stage-file a.c || fail "stage a part"

# the editor adds a word to the subject
cat >"$tmp/editor" <<'X'
#!/bin/sh
awk 'NR == 1 { $0 = $0 " first" } { print }' "$1" >"$1.new" &&
	mv "$1.new" "$1"
X
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor"

tui_start
wait_screen "SPLIT"
tui_focus Message
keys e
wait_screen "drv: two things first"
keys c
wait_screen "committed"
[ "$(git log -1 --format=%B)" = "$(printf 'drv: two things first\n\nUse this value\n#define TIMEOUT 20')" ] ||
	fail "the first part: $(git log -1 --format=%B)"
exit 0
