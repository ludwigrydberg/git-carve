# SPDX-License-Identifier: MIT
# The baseline of the KPI suite from the results of several runs
# (tests/perf/kpi.sh, KPI_RESULTS): each KPI with the processes of the
# first run, which do not vary, and the median of its times or memory.
function median(s,   v, n, i, j, t) {
	n = split(s, v, " ")
	for (i = 2; i <= n; i++)
		for (j = i; j > 1 && v[j - 1] + 0 > v[j] + 0; j--) {
			t = v[j]; v[j] = v[j - 1]; v[j - 1] = t
		}
	return v[int((n + 1) / 2)]
}
{
	if (!($1 in procs)) {
		order[++n] = $1
		procs[$1] = $2
	}
	if ($1 == "rss-kb")
		mem[$1] = mem[$1] " " $2
	else
		secs[$1] = secs[$1] " " $3
}
END {
	for (i = 1; i <= n; i++) {
		k = order[i]
		if (k == "rss-kb")
			print k, median(mem[k]), "-"
		else if (secs[k] ~ /-/)
			print k, procs[k], "-"
		else
			print k, procs[k], median(secs[k])
	}
}
