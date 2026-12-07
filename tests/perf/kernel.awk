# SPDX-License-Identifier: MIT
# The steps of tests/perf/actions.sh on the kernel: the targets
# (tests/perf/targets.txt, the first file), then the rows of each run
# (tests/perf/actions.awk, after the step's name). Prints per step the
# counts, the median wall, CPU and git CPU times, the target and whether
# the step is over it, then the steps over their target by how much.
# With medians set, writes each step's median wall time to that file.
function median(s, n,   v, i, j, t) {
	n = split(s, v, " ")
	for (i = 2; i <= n; i++)
		for (j = i; j > 1 && v[j - 1] + 0 > v[j] + 0; j--) {
			t = v[j]; v[j] = v[j - 1]; v[j - 1] = t
		}
	return v[int((n + 1) / 2)]
}
FILENAME == ARGV[1] {
	if (!/^#/ && NF >= 3) {
		target[$1] = $2
		kind[$1] = $3
	}
	next
}
{
	s = $1
	if (!(s in seen)) {
		seen[s] = 1
		order[++n] = s
		gits[s] = $4; reads[s] = $6; scans[s] = $10
	}
	wall[s] = wall[s] " " $12
	cpu[s] = cpu[s] " " $14
	gcpu[s] = gcpu[s] " " $16
}
END {
	printf "%-20s %-7s %5s %5s %5s %8s %7s %8s %7s\n", "step", "kind",
		"gits", "reads", "scans", "wall", "cpu", "git-cpu", "target"
	for (i = 1; i <= n; i++) {
		s = order[i]
		w = median(wall[s])
		t = (s in target) ? target[s] : "?"
		over = t ~ /^[0-9]+$/ && w + 0 > t + 0
		printf "%-20s %-7s %5s %5s %5s %8.1f %7.1f %8.1f %7s%s\n", s,
			kind[s], gits[s], reads[s], scans[s], w,
			median(cpu[s]), median(gcpu[s]), t, over ? "  OVER" : ""
		if (medians != "")
			printf "%s %.1f\n", s, w >medians
		if (over) {
			by[++m] = w - t
			late[m] = sprintf("%8.1f ms  %-20s (target %s)", w - t,
					  s, t)
		}
	}
	# the latest first
	for (i = 2; i <= m; i++)
		for (j = i; j > 1 && by[j - 1] < by[j]; j--) {
			t = by[j]; by[j] = by[j - 1]; by[j - 1] = t
			t = late[j]; late[j] = late[j - 1]; late[j - 1] = t
		}
	printf "\n%d of %d steps over their target", m, n
	print m ? ", by:" : ""
	for (i = 1; i <= m; i++)
		print "\t" late[i]
}
