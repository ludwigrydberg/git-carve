# SPDX-License-Identifier: MIT
# Inside the gits of one action, from git's trace2 events
# (GIT_TRACE2_EVENT): each git the action ran with its time, and under it
# the regions that took 2 ms or more, such as index/do_read_index,
# index/refresh, unpack_trees or checkout. -v sid=<the action's sid>.
# A git that a git ran is indented under it.
function depth(s,   t) {
	t = s
	return gsub(/\//, "", t)
}
index($0, "\"sid\":\"" sid) {
	if (!match($0, /"sid":"[^"]*"/))
		next
	s = substr($0, RSTART + 7, RLENGTH - 8)
	if ($0 ~ /"event":"start"/) {
		order[++n] = s
		a = $0
		sub(/.*"argv":\[/, "", a)
		sub(/\].*/, "", a)
		gsub(/","/, " ", a)
		gsub(/"/, "", a)
		sub(/^[^ ]*\//, "", a)
		argv[s] = substr(a, 1, 100)
	} else if ($0 ~ /"event":"exit"/ && match($0, /"t_abs":[0-9.]+/)) {
		total[s] = substr($0, RSTART + 8, RLENGTH - 8) * 1000
	} else if ($0 ~ /"event":"region_leave"/ &&
		   match($0, /"t_rel":[0-9.]+/)) {
		ms = substr($0, RSTART + 8, RLENGTH - 8) * 1000
		if (ms < 2)
			next
		c = $0; sub(/.*"category":"/, "", c); sub(/".*/, "", c)
		l = $0; sub(/.*"label":"/, "", l); sub(/".*/, "", l)
		nest = $0; sub(/.*"nesting":/, "", nest); sub(/[^0-9].*/, "", nest)
		regions[s] = regions[s] sprintf("%s%8.1f ms  %s/%s\n",
			sprintf("%*s", 2 * nest, ""), ms, c, l)
	}
}
END {
	for (i = 1; i <= n; i++) {
		s = order[i]
		ind = sprintf("%*s", 4 * (depth(s) - 1), "")
		printf "%s%8.1f ms  %s\n", ind, total[s], argv[s]
		k = split(regions[s], r, "\n")
		for (j = 1; j < k; j++)
			print ind "    " r[j]
	}
}
