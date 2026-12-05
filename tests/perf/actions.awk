# SPDX-License-Identifier: MIT
# One row per action from git carve's trace (GIT_CARVE_TRACE, the first
# file) and git's own (GIT_TRACE2_EVENT, the second):
#
#	<name> gits <n> reads <n> writes <n> scans <n> wall <ms> cpu <ms> git-cpu <ms> sid <sid>
#
# gits counts every git the action ran, those a git ran too. reads and
# writes count the reads and writes of an index of at least half of the
# <whole> entries (-v whole=<n>): the whole index or a copy of it, which
# cost the most on a big tree. A small temporary index is not counted.
# scans counts the gits that stat at least half of the files of the work
# tree, to refresh the index or for status.
FILENAME == ARGV[1] {
	if ($1 == "action") {
		n++
		name[n] = $2
		wall[n] = $3
		cpu[n] = $5
		gcpu[n] = $7
		sid[n] = $9
		at[$9] = n
	}
	next
}
{
	if (!match($0, /"sid":"carve-[0-9]+-[0-9]+[^"]*/))
		next
	full = substr($0, RSTART + 7, RLENGTH - 7)
	s = full
	sub(/\/.*/, "", s)
	if (!(s in at))
		next
	i = at[s]
	if ($0 ~ /"event":"start"/)
		gits[i]++
	if (!match($0, /"key":"(read\/cache_nr|write\/cache_nr|refresh\/sum_lstat|preload\/sum_lstat)","value":"[0-9]+"/))
		next
	kv = substr($0, RSTART, RLENGTH)
	v = kv
	sub(/.*"value":"/, "", v)
	sub(/"$/, "", v)
	if (v + 0 < whole / 2)
		next
	if (kv ~ /read\//)
		reads[i]++
	else if (kv ~ /write\//)
		writes[i]++
	else if (!(full in scanned)) {
		# a preload and the refresh after it are one scan
		scanned[full] = 1
		scans[i]++
	}
}
END {
	for (i = 1; i <= n; i++) {
		w = wall[i]; sub(/ms$/, "", w)
		c = cpu[i]; sub(/ms$/, "", c)
		g = gcpu[i]; sub(/ms$/, "", g)
		printf "%s gits %d reads %d writes %d scans %d wall %s cpu %s git-cpu %s sid %s\n",
			name[i], gits[i], reads[i], writes[i], scans[i], w, c, g, sid[i]
	}
}
