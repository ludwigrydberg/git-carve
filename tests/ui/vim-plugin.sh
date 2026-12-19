#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin in a real Vim, with the TUI's keys: the layout of the
# TUI, Space on a line and a range, Enter on a file, a commit with the
# Message pane's message, u, the commit view (J) and its lines taken out
# (Space) and edited (e), r with :w, s and ZZ, a diff that changed before
# its lines were staged, and line numbers past the text columns.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
# the settings users start with: all files in the diff
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

printf 'a\nb\nc\n' >f.c
commit_all "drv: add f"
printf 'a\nB\nc\nd\n' >f.c
echo new >n.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT

# the layout of the TUI: Series and Message, Files and all files' diff
wait_screen "Diff (unstaged): f.c  +2 -1  [all files]" 150
wait_screen "*  work tree"
wait_screen "HEAD "
wait_screen "Message  (c commits it"
wait_screen "M f.c  +2 -1"
wait_screen "   4 +d"

# one line, undone, then a range of the diff
vim_focus diff
wait_screen "Diff (unstaged): f.c"
keys '/+d$' Enter
keys Space
wait_screen "staged f.c n4"
git diff --cached | grep -q '^+d$' || fail "line not staged: $(git diff --cached)"
keys u
wait_screen "undid stage"
[ -z "$(git diff --cached --name-only)" ] || fail "undo left it staged"
keys gg '/-b$' Enter V j Space
wait_screen "staged f.c o2,n2"
git diff --cached | grep -q '^+B$' || fail "range not staged: $(git diff --cached)"

# the untracked file with Enter in Files
vim_focus files
wait_screen " Files"
keys G Enter
wait_screen "staged n.c"
git diff --cached --name-only | grep -qx n.c || fail "n.c not staged"

# c without a message: the Message pane to write it, then c commits
keys c
wait_screen "write the message, then c"
keys ggdG i 'drv: add n' Escape
vim_focus files
wait_screen " Files"
keys c
wait_screen "Message  (c commits it"
wait_screen "committed "
[ "$(git log -1 --format=%s)" = "drv: add n" ] || fail "no commit: $(git log -1 --format=%s)"
git show --name-only --format= HEAD | grep -qx n.c || fail "n.c not in the commit"

# the commit view: J shows HEAD, Space takes a line out of it
keys J
wait_screen "Series: HEAD"
wait_screen "Commit HEAD (2)"
wait_screen "Commit HEAD: f.c  1/2  +"
wait_screen "  [all files]"
vim_focus diff
keys gg '/+B$' Enter Space
wait_screen "taken out of the commit:"
git show HEAD | grep -q '^+B$' && fail "+B still in the commit"
git diff | grep -q '^+B$' || fail "+B not in the work tree: $(git diff)"
keys u
wait_screen "undid move"
git show HEAD | grep -q '^+B$' || fail "undo did not put +B back"

# r: the message in the Message pane, :w rewords
keys r
wait_screen "Message of HEAD  (:w rewords"
keys ggcc 'drv: add n.c and B' Escape ':w' Enter
wait_screen "has its new message"
[ "$(git log -1 --format=%s)" = "drv: add n.c and B" ] || fail "no reword: $(git log -1 --format=%s)"

# a diff that changed between showing and staging is read again
vim_focus files
wait_screen " Files"
keys K
wait_screen "Series: work tree"
vim_focus diff
wait_screen "Diff (unstaged): f.c"
keys gg '/+d$' Enter
printf 'a\nB\nc\nX\nd\n' >f.c
keys Space
wait_screen "the file changed since its diff was shown, it is read again"
[ -z "$(git diff --cached --name-only)" ] || fail "a changed diff was staged"
wait_screen "   5 +d"

# :CarveSubstitute on lines of a diff that changed is refused, the file
# as it was, and works on the diff read again
printf 'a\nB\nc\nitem\n' >f.c
keys F5
wait_screen "   4 +item"
keys gg '/+item$' Enter
printf 'a\nB\nc\nnew item\nitem\n' >f.c
keys ':CarveSubstitute s/item/thing/' Enter
wait_screen "the file changed since its diff was shown, it is read again"
[ "$(cat f.c)" = "$(printf 'a\nB\nc\nnew item\nitem')" ] || fail "substituted: $(cat f.c)"
wait_screen "   5 +item"
keys gg '/+item$' Enter ':CarveSubstitute s/item/thing/' Enter
wait_screen "1 line changed"
[ "$(cat f.c)" = "$(printf 'a\nB\nc\nnew item\nthing')" ] || fail "not substituted: $(cat f.c)"

# Space on marked lines of two files stages none of them when the second
# changed since
printf 'a\nB\nc\nZ\n' >f.c
echo new2 >n.c
keys F5
wait_screen "   4 +Z"
wait_screen "   1 +new2"
keys gg '/+Z$' Enter m '/+new2$' Enter m
echo new3 >n.c
keys Space
wait_screen "the file changed since its diff was shown, it is read again"
[ -z "$(git diff --cached --name-only)" ] || fail "staged part of it: $(git diff --cached --name-only)"
git checkout -q n.c

# s splits HEAD, and ZZ finishes when everything is committed again
git checkout -q f.c
keys F5
wait_screen "(no unstaged changes)"
# s asks first, as the TUI does
keys s
wait_screen "Split HEAD "
keys y
wait_screen "SPLIT"
wait_screen "Untracked (1)"
vim_focus files
wait_screen " Files"
keys 3G Enter
wait_screen "Staged (1)"
keys G Enter
wait_screen "Staged (2)"
keys c
wait_screen "Message  (c commits it"
keys ZZ
wait_screen "split finished: 1 commit"
[ "$(git log -1 --format=%s)" = "drv: add n.c and B" ] ||
	fail "the split commit: $(git log -1 --format=%s)"

# a reword refused (the commit was amended outside) keeps the message
keys ':call carve#view#Focus("files")' Enter
keys J
wait_screen "Series: HEAD"
keys r
wait_screen "Message of HEAD  (:w rewords"
keys ggcc 'drv: my words' Escape
git commit -q --amend -m "drv: amended outside"
keys ':w' Enter
wait_screen ", not saved  (:w tries again)"
wait_screen "drv: my words"
[ "$(git log -1 --format=%s)" = "drv: amended outside" ] || fail "reworded: $(git log -1 --format=%s)"
keys u
keys ':call carve#view#Focus("files")' Enter
keys K
wait_screen "Series: work tree"

# :Carve again in the same repository goes to its view (the tab Vim
# started with and the view's are all)
keys ':Carve' Enter ':echo "tabs " .. tabpagenr("$") .. " view " .. exists("t:carve")' Enter
wait_screen "tabs 2 view 1"

# numbers past five digits stage the right line
seq 1 100001 >big
git add big && git commit -q -m big
sed 's/^100000$/X/' big >"$tmp/big" && cp "$tmp/big" big
keys F5
wait_screen "100000 +X"
vim_focus diff
keys gg '/-100000$' Enter V j Space
wait_screen "staged big o100000,n100000"
[ "$(git show :big | sed -n 100000p)" = X ] || fail "line 100000 not staged: $(git diff --cached | tail -5) | $(screen | tail -3)"

keys '?'
wait_screen "Keys in the "
exit 0
