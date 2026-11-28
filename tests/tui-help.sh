#!/bin/sh
# SPDX-License-Identifier: MIT
# The TUI's help as data, read from its sources: one line per action of a
# help section, "section<TAB>name<TAB>panes<TAB>brief". The panes are
# letters in this order: f Files, d diff, s Series, m Message, o only
# while something is in progress, c only with conflicts; none: among all
# keys only. The Vim plugin's help is checked against it.
# usage: tui-help.sh <src dir>
src=$1
awk '
FNR == 1 { file++ }
# keys.c: [ACT_X] = { "name", "keys", "brief", "help" }, with strings
# that clang-format may break over lines
file == 1 {
	buf = buf " " $0
	if ($0 !~ /},?[ \t]*$/)
		next
	if (buf ~ /\[ACT_[A-Z_]+\][ \t]*=[ \t]*{/) {
		act = buf
		sub(/^[^[]*\[/, "", act)
		sub(/\].*/, "", act)
		rest = buf
		sub(/^[^{]*{/, "", rest)
		n = 0
		while (match(rest, /"([^"\\]|\\.)*"/)) {
			lit = substr(rest, RSTART + 1, RLENGTH - 2)
			if (n && substr(rest, 1, RSTART - 1) ~ /^[ \t]*$/)
				s[n] = s[n] lit
			else
				s[++n] = lit
			rest = substr(rest, RSTART + RLENGTH)
		}
		name[act] = s[1]
		brief[act] = s[3]
	}
	buf = ""
	next
}
# help.c: { "Title", { { ACT_X, H_A | H_B }, ... } }
{
	line = $0
	if (match(line, /\{ "[^"]+",/))
		sec = substr(line, RSTART + 3, RLENGTH - 5)
	while (match(line, /\{ ACT_[A-Z_]+, [^}]*\}/)) {
		item = substr(line, RSTART + 2, RLENGTH - 3)
		line = substr(line, RSTART + RLENGTH)
		split(item, f, ",")
		w = f[2]
		p = ""
		if (w ~ /H_ANY|H_FILES/) p = p "f"
		if (w ~ /H_ANY|H_DIFF/) p = p "d"
		if (w ~ /H_ANY|H_SERIES/) p = p "s"
		if (w ~ /H_ANY|H_MSG/) p = p "m"
		if (w ~ /H_OP/) p = p "o"
		if (w ~ /H_CONFLICT/) p = p "c"
		print sec "\t" name[f[1]] "\t" p "\t" brief[f[1]]
	}
}
' "$src/ui/base/keys.c" "$src/ui/actions/help.c"
