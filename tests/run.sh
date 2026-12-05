#!/bin/sh
# SPDX-License-Identifier: MIT
# Run tests, as tests/run.sh <suite> <test>... A test is an executable or a
# *.sh script, and exit status 77 means SKIP. A test written
# <suite>:<test> counts in a suite of its own, so that one run takes the
# tests of several suites, and <test>@<k>/<n> runs part k of n of a long
# test (TEST_SHARD=k/n, the test shares its work out by it). Tests run in
# parallel, JOBS at a time (by default the number of CPUs), the slowest of
# the last run first (tests/.times), and every test has its own
# repository, HOME and tmux server.
top=$(cd "$(dirname "$0")/.." && pwd)
times=$top/tests/.times
if [ "$1" = --one ]; then
	# --one <logdir> <suite:test@shard>: run one test, record how it went
	logdir=$2 spec=$3
	suite=${spec%%:*} t=${spec#*:}
	shard=
	case $t in *@*) shard=${t#*@} t=${t%%@*} ;; esac
	name=$(basename "$t")${shard:+@$shard}
	key=$(printf '%s/%s' "$suite" "$name" | tr '/@' '__')
	log=$logdir/$key.log
	t0=$(date +%s)
	case $t in
	*.sh) TEST_SHARD=$shard sh "$t" >"$log" 2>&1 ;;
	*) TEST_SHARD=$shard "$t" >"$log" 2>&1 ;;
	esac
	rc=$?
	secs=$(($(date +%s) - t0))
	echo $rc >"$logdir/$key.rc"
	echo "$suite/$name $secs" >"$logdir/$key.time"
	case $rc in
	0) printf '  PASS  %s/%s (%ds)\n' "$suite" "$name" $secs ;;
	77) printf '  SKIP  %s/%s: %s\n' "$suite" "$name" \
		"$(tail -n 1 "$log")" ;;
	*) printf '  FAIL  %s/%s (exit %d, %ds)\n' "$suite" "$name" $rc \
		$secs ;;
	esac
	exit 0
fi
default=$1
shift
CARVE=${CARVE:-$top/git-carve}
CARVE_CLI=${CARVE_CLI:-$top/git-carve-cli}
export CARVE CARVE_CLI
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
logdir=$(mktemp -d "${TMPDIR:-/tmp}/carve-log.XXXXXX")
# every test as suite:test, the slowest of the last run first and a test
# not timed yet before them
for t in "$@"; do
	case $t in *:*) ;; *) t=$default:$t ;; esac
	[ -e "$(echo "${t#*:}" | sed 's/@.*//')" ] && printf '%s\n' "$t"
done >"$logdir/specs"
awk -v times="$times" '
BEGIN { while ((getline l <times) > 0) { split(l, f, " "); s[f[1]] = f[2] } }
{
	suite = $0; sub(/:.*/, "", suite)
	t = $0; sub(/^[^:]*:/, "", t)
	shard = ""
	if (index(t, "@")) { shard = substr(t, index(t, "@")); t = substr(t, 1, index(t, "@") - 1) }
	n = split(t, p, "/")
	k = suite "/" p[n] shard
	print (k in s ? s[k] : 100000) " " $0
}' "$logdir/specs" | sort -k1,1nr | cut -d' ' -f2- |
	xargs -n 1 -P "$jobs" sh "$0" --one "$logdir"
# the times of this run, kept with those of the tests it did not run
if ls "$logdir"/*.time >/dev/null 2>&1; then
	cat "$logdir"/*.time >"$logdir/times.new"
	{
		[ -f "$times" ] && awk 'NR == FNR { new[$1] = 1; next }
			!($1 in new)' "$logdir/times.new" "$times"
		cat "$logdir/times.new"
	} | sort >"$logdir/times.all"
	cp "$logdir/times.all" "$times"
fi
fail=0 failed=
suites=$(sed 's/:.*//' "$logdir/specs" | awk '!seen[$0]++')

# show_log <log>: the last 40 lines of a failed test's log, and before
# them the first FAIL line with what follows it when the tail leaves it
# out (a test of many runs fails at its end, the cause is above)
show_log() {
	_first=$(grep -n 'FAIL: ' "$1" | head -n 1 | cut -d: -f1)
	_total=$(wc -l <"$1")
	if [ -n "$_first" ] && [ "$_first" -le $((_total - 40)) ]; then
		sed -n "${_first},$((_first + 39))p" "$1" | sed 's/^/        | /'
		echo "        | ..."
	fi
	tail -n 40 "$1" | sed 's/^/        | /'
}
for s in $suites; do
	pass=0 sfail=0 skip=0
	while read -r spec; do
		[ "${spec%%:*}" = "$s" ] || continue
		t=${spec#*:}
		shard=
		case $t in *@*) shard=${t#*@} t=${t%%@*} ;; esac
		name=$(basename "$t")${shard:+@$shard}
		key=$(printf '%s/%s' "$s" "$name" | tr '/@' '__')
		rc=$(cat "$logdir/$key.rc" 2>/dev/null || echo 1)
		if [ "$rc" -eq 0 ]; then
			pass=$((pass + 1))
		elif [ "$rc" -eq 77 ]; then
			skip=$((skip + 1))
		else
			sfail=$((sfail + 1))
			failed="$failed $s/$name"
			printf '  FAIL  %s/%s (exit %d)\n' "$s" "$name" "$rc"
			show_log "$logdir/$key.log"
		fi
	done <"$logdir/specs"
	printf '%s: %d passed, %d failed, %d skipped\n' "$s" $pass $sfail $skip
	fail=$((fail + sfail))
done
rm -rf "$logdir"
[ $fail -eq 0 ] || { echo "FAILED:$failed"; exit 1; }
