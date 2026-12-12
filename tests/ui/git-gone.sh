#!/bin/sh
# SPDX-License-Identifier: MIT
# git gone while the TUI runs, as a disk that is unmounted. A key that
# needs git says that git cannot be run and the TUI stays up. Once git is
# back the same key works.
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

printf 'a\nb\n' >f.c
commit_all base
printf 'a x\nb\n' >f.c

path_without_git "$tmp/nogit"
mkdir -p "$tmp/gitdir"
ln -s "$(command -v git)" "$tmp/gitdir/git"
TUI_ENV="PATH=$tmp/gitdir:$tmp/nogit" tui_start
wait_screen "M f.c"
rm "$tmp/gitdir/git"
# Enter on the file stages it
keys Enter
wait_screen "cannot run git: there is no git in PATH"
[ -z "$(git diff --cached --name-only)" ] || fail "staged without git"
close_box
# a refresh too
keys r
wait_screen "cannot run git"
close_box
ln -s "$(command -v git)" "$tmp/gitdir/git"
keys Enter
wait_index f.c 'a x\nb\n'
tui_quit
