#!/bin/sh
# SPDX-License-Identifier: MIT
# The Vim plugin, as the TUI's pickers: t on the unstaged lines of one
# file, or on one file in Files, opens the menu on the commit those lines
# come from where git blame names one, its row saying so. Lines of
# published history name none: the menu opens on the commit shown,
# without the note.
. "$(dirname "$0")/../lib-tmux.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
CARVE_TEST_LAYOUT=default
SERVE=$TESTS_DIR/../git-carve-serve
new_repo

printf 'a\n' >a.c
commit_all base
git tag v0
printf 'one\ntwo\n' >b.c
commit_all "drv: add b"
printf 'c\n' >c.c
commit_all "drv: add c"
printf 'd\n' >d.c
commit_all "drv: add d"
printf 'ONE\ntwo\n' >b.c

plugin=$(cd "$TESTS_DIR/../vim" && pwd)
tmux_sock
tmux -L "$TMUX_SOCK" -f /dev/null new-session -d -x 140 -y 40 -s t \
	"LC_ALL=C TERM=screen vim -Nu NONE --cmd 'set rtp^=$plugin' \
	--cmd 'let g:carve_serve = \"$SERVE\"' --cmd 'filetype plugin on' \
	--cmd 'set ttimeout ttimeoutlen=50' \
	-c 'runtime plugin/carve.vim' -c Carve" ||
	fail "tmux new-session"
trap 'tmux -L "$TMUX_SOCK" kill-server 2>/dev/null; cleanup_tmp' EXIT
wait_screen "Series: " 150

# t on one -> ONE: the menu on drv: add b, which wrote one
vim_focus diff
wait_screen "Diff (unstaged): b.c"
keys gg '/-one$' Enter V j t
wait_screen "Move 2 lines of b.c into which commit?"
wait_screen "drv: add b  (the lines come from it)"
keys Enter
answer_rewrite
wait_screen 'moved 2 lines of b.c into "drv: add b"'
[ "$(git show HEAD~2:b.c)" = "$(printf 'ONE\ntwo')" ] ||
	fail "not in drv: add b: $(git show HEAD~2:b.c)"

# t on a file in Files: the same
printf 'C\n' >c.c
vim_focus series
keys F5
vim_focus files
wait_screen "M c.c"
keys gg '/M c.c' Enter t
wait_screen "Move all changes of c.c into which commit?"
wait_screen "drv: add c  (the lines come from it)"
keys Escape
wait_gone "which commit?"
git checkout -q c.c

# a line of published history: no commit named
printf 'A\n' >a.c
vim_focus series
keys F5
vim_focus diff
wait_screen "Diff (unstaged): a.c"
keys gg '/+A$' Enter t
wait_screen "Move 1 line of a.c into which commit?"
screen | grep -q "the lines come from it" && fail "a commit named: $(screen)"
keys Escape
wait_gone "which commit?"
exit 0
