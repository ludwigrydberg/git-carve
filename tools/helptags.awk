# SPDX-License-Identifier: MIT
# The help tags of a Vim help file (f its name) as Vim's :helptags finds
# them. A tag is *name* with no space, tab or | in name, a space or the
# start of the line before it and a space or the end after it. Each comes
# out as a line of the tags file, unsorted.
{
	line = $0
	pos = 0
	while ((i = index(line, "*")) > 0) {
		rest = substr(line, i + 1)
		j = index(rest, "*")
		if (j == 0)
			break
		name = substr(rest, 1, j - 1)
		before = i == 1 ? "" : substr(line, i - 1, 1)
		after = substr(rest, j + 1, 1)
		if (name != "" && name !~ /[ \t|]/ &&
		    (i == 1 || before ~ /[ \t]/) &&
		    (after == "" || after ~ /[ \t]/)) {
			pat = name
			gsub(/\\/, "\\\\", pat)
			gsub(/\//, "\\/", pat)
			printf "%s\t%s\t/*%s*\n", name, f, pat
			line = substr(rest, j + 1)
		} else {
			line = rest
		}
	}
}
