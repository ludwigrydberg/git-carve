#!/bin/sh
# SPDX-License-Identifier: MIT
# A commit's diff shows all its files one after another, as a section of
# the work tree does, with the defaults users start with. j goes on from
# one file into the next with no git, the title says where the file is
# among the commit's, and J goes on to the next commit. In the view of one
# file a dim row names the file before and the file after, and j and k at
# the edge open them. } and { go round within the commit's files.
CARVE_TEST_LAYOUT=default
. "$(dirname "$0")/../lib-tmux.sh"
new_repo
# written for all files shown at the start, no longer the default
git config carve.allFiles true

for f in a b c d; do
	i=1
	while [ $i -le 12 ]; do echo "$f line $i"; i=$((i + 1)); done >$f.c
done
commit_all base
for f in a b c; do
	sed "s/^$f line 6\$/$f line SIX/" $f.c >t && mv t $f.c
done
commit_all "three files"
sed 's/^d line 6$/d line SIX/' d.c >t && mv t d.c
commit_all "one file"

: >"$tmp/trace"
TUI_ENV="$TUI_ENV GIT_CARVE_TRACE=$tmp/trace" tui_start
wait_screen "one file"
# the commit before HEAD, three files
tui_focus "Series"
keys J
wait_screen "Commit ~1: a.c  1/3"
wait_screen "M b.c"
wait_screen "+b line SIX"
tui_focus "Commit ~1"

# j goes through the end of a.c into b.c and c.c, the title follows, and
# none of it runs git: the commit's diff was loaded once
n=$(wc -l <"$tmp/trace")
keys j j j j j j j j j
wait_active "Commit ~1: b.c  2/3"
keys j j j j j j j j j j j j j j j j j j
wait_active "Commit ~1: c.c  3/3"
[ "$(wc -l <"$tmp/trace")" -eq "$n" ] ||
	fail "moving through the commit ran git: $(tail -n +$((n + 1)) "$tmp/trace")"
# j stops at the end of the commit's last file
keys j j j j j j j j j j
wait_screen "no next file with commit changes"
wait_active "Commit ~1: c.c  3/3"

# } after the last file goes on from the first, { the other way, never
# into another commit
keys '}'
wait_screen "from the first file"
wait_active "Commit ~1: a.c  1/3"
keys '{'
wait_screen "from the last file"
wait_active "Commit ~1: c.c  3/3"

# K and J go on to another commit, here one file without a place in the
# title
keys K
wait_screen "Commit HEAD: d.c  +1 -1  [all files]"
keys J
wait_screen "Commit ~1: "

# the view of one file: a row for the next file names } and its place,
# the first file's row before it names the last (wrap). j stays in the
# file and only } and { leave it
keys g D
wait_screen "one file"
# a commit shown again starts at its first file
tui_focus "Commit ~1: a.c  1/3"
wait_active "Commit ~1: a.c  1/3"
wait_screen "v }  2/3  b.c"
wait_screen "^ {  3/3  c.c  (wrap)"
keys G j
wait_screen "the end of the file: } opens the next one"
wait_active "Commit ~1: a.c  1/3"
keys '}'
wait_active "Commit ~1: b.c  2/3"
wait_screen "^ {  1/3  a.c"
wait_screen "v }  3/3  c.c"
keys g g k
wait_screen "the start of the file: { opens the one before"
wait_active "Commit ~1: b.c  2/3"
keys '{'
wait_active "Commit ~1: a.c  1/3"
tui_quit
