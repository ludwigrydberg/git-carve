#!/bin/sh
# SPDX-License-Identifier: MIT
# One file at a time: no motion leaves the file, a burst of j or k
# included. Only } and { open the next and the previous file and go
# round, and the rows at the file's real ends say so, with the key and
# the place, (wrap) past the last file. The middle of a long file has
# none, a short file both, an only file none. All files (gD) still go on
# from file to file. At 80x24, 120x40 and 60x20, with arrows in UTF-8,
# ^ and v without it or with carve.asciiLines, and reverse without
# colours.
. "$(dirname "$0")/../lib-tmux.sh"
CARVE_TEST_LAYOUT=default
new_repo

echo a >a.c
i=1
while [ $i -le 80 ]; do echo "b $i"; i=$((i + 1)); done >b.c
echo c >c.c
commit_all base
echo a2 >>a.c
sed 's/^b /B /' b.c >b.new && mv b.new b.c
echo c2 >>c.c
state0=$(state)

# onefile_burst <key> <n>: n keys sent at once, queued before the first
# is read, as a held key
onefile_burst() {
	_s=
	_i=0
	while [ $_i -lt "$2" ]; do _s=$_s$1; _i=$((_i + 1)); done
	tmux -L "$TMUX_SOCK" send-keys -t t -l "$_s"
	wait_idle
}

for size in 80x24 120x40 60x20; do
	TUI_W=${size%x*}
	TUI_H=${size#*x}
	tui_start
	wait_screen "Series: work tree"
	keys 3
	wait_active "a.c"
	# one file at a time by default
	active_title | grep -q 'all files' && fail "$size: all files at the start"
	# a short file: both rows, the one before it the last file (wrap)
	wait_screen "v }  2/3  b.c"
	wait_screen "^ {  3/3  c.c  (wrap)"
	onefile_burst j 30
	wait_active "a.c"
	wait_screen "the end of the file: } opens the next one"
	onefile_burst k 30
	wait_active "a.c"
	# the long file: the row before it at its top only
	keys '}'
	wait_active "b.c"
	wait_screen "^ {  1/3  a.c"
	screen | grep -q 'v }  3/3' && fail "$size: next row at the top: $(screen)"
	keys C-d C-d
	wait_idle
	screen | grep -q -E '\^ \{|v \}' && fail "$size: a row in the middle: $(screen)"
	# the row before scrolls like a row of the diff: gg shows it at
	# once, L stays on a row in view below it, Ctrl-E scrolls it away
	# and Ctrl-Y back
	keys g g
	wait_screen "^ {  1/3  a.c"
	keys L
	wait_idle
	screen | grep -q '^x>' || fail "$size: L out of view: $(screen)"
	screen | grep -q -F '^ {  1/3  a.c' || fail "$size: L scrolled: $(screen)"
	keys C-e
	wait_gone "^ {  1/3  a.c"
	keys C-y
	wait_screen "^ {  1/3  a.c"
	# held j, PgDn and G stay in it, the next row at its bottom
	onefile_burst j 200
	wait_active "b.c"
	wait_screen "v }  3/3  c.c"
	# no empty rows below the row of the next file at the end
	screen | grep -A1 -F 'v }  3/3  c.c' | tail -n 1 | grep -q '^m' ||
		fail "$size: rows after the end: $(screen)"
	keys NPage G
	wait_active "b.c"
	# up from the last line is no end of the file
	keys k
	wait_idle
	screen | grep -q 'the end of the file' && fail "$size: end after k: $(screen)"
	keys g g PPage
	wait_active "b.c"
	# the last file: the row after it is the first (wrap)
	keys '}'
	wait_active "c.c"
	wait_screen "v }  1/3  a.c  (wrap)"
	keys '}'
	wait_active "a.c"
	wait_screen "from the first file"
	keys '{'
	wait_active "c.c"
	[ "$(state)" = "$state0" ] || fail "$size: navigation changed something"
	# all files: j at the end goes on into the next file as before
	keys g D
	wait_screen "[all files]"
	keys '{' G j
	wait_active "c.c"
	keys g D
	wait_gone "[all files]"
	tui_quit
done

# arrows in UTF-8, ^ and v with carve.asciiLines, reverse without colours
TUI_W=80
TUI_H=24
TUI_LOCALE=C.UTF-8
tui_start
keys 3
wait_screen "▼ }  2/3  b.c"
wait_screen "▲ {  3/3  c.c  (wrap)"
tui_quit
git config carve.asciiLines true
tui_start
keys 3
wait_screen "v }  2/3  b.c"
tui_quit
git config --unset carve.asciiLines
TUI_LOCALE=C
TUI_TERM=vt100
tui_start
keys 3
wait_screen "v }  2/3  b.c"
tmux -L "$TMUX_SOCK" capture-pane -p -e -t t | grep -F 'v }  2/3' |
	grep -q "$(printf '\033')\\[[0-9;]*7m" || fail "not in reverse without colours"
tui_quit
TUI_TERM=screen

# the title has the place, the counts and the keys, and a narrow pane
# drops the key names, then the keys, then the label and the folders,
# then the counts, and at last cuts the name
mkdir -p aa/drivers/net
echo d >aa/drivers/net/ethernet_driver_main.c
git add aa
echo d2 >>aa/drivers/net/ethernet_driver_main.c
long=aa/drivers/net/ethernet_driver_main.c
for want in "120 Diff (unstaged): b.c  2/4  +80 -80  { prev  } next" \
	"120 Diff (unstaged): $long  4/4  +1 -0  {}" \
	"80 Diff (unstaged): $long  4/4  +1 -0  {}" \
	"60 Unstaged  ethernet_driver_main.c  4/4  +1 -0 q" \
	"44 U  ethernet_driver_main.c  4/4 q" \
	"44 U  ethernet_driver>  4/4  [1 marked] q"; do
	TUI_W=${want%% *}
	TUI_H=24
	tui_start
	keys 3
	case $want in
	*b.c*) keys '}' ;;
	*) keys '{' ;;
	esac
	# the name is cut and the marks stay
	case $want in
	*marked*) keys : n 2 Enter m ;;
	esac
	wait_screen "${want#* }"
	tui_quit
done
git reset -q
rm -r aa

git checkout -q -- b.c c.c
tui_start
keys 3
wait_active "a.c"
screen | grep -q -E '\^ \{|v \}' && fail "rows for an only file: $(screen)"
tui_quit

# gD both ways keeps the file, the line and the marks
sed -e 's/^b 10$/B 10/' -e 's/^b 20$/B 20/' b.c >b.new && mv b.new b.c
TUI_W=100
TUI_H=30
tui_start
keys 3 '}'
wait_active "b.c"
keys : n 2 0 Enter m
wait_screen "[1 marked]"
for view in all one; do
	keys g D
	if [ $view = all ]; then
		wait_screen "[all files]"
	else
		wait_gone "[all files]"
	fi
	active_title | grep -q 'b.c .*\[1 marked\]' ||
		fail "$view: file or marks lost: $(active_title)"
	screen | grep -q '>    21    21  b 21' ||
		fail "$view: line lost: $(screen)"
done
tui_quit

# Files counts in the cursor's section as the diff does, the files } and
# { go through
git checkout -q -- b.c
echo a2 >>a.c
echo b2 >>b.c
git add a.c b.c
echo a3 >>a.c
echo b3 >>b.c
echo c2 >>c.c
tui_start
keys 4
wait_screen "Files: 1/3"
keys j j
wait_screen "Files: 3/3"
wait_screen "Diff (unstaged): c.c  3/3"
# past the header of the section
keys k k k k
wait_screen "Files: 2/2"
tui_quit
exit 0
