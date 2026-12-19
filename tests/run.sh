#!/bin/sh
# SPDX-License-Identifier: MIT
# Run tests, as tests/run.sh <suite> <test>... A test is an executable or a
# *.sh script, and exit status 77 means SKIP. A test written
# <suite>:<test> counts in a suite of its own, so that one run takes the
# tests of several suites, and <test>@<k>/<n> runs part k of n of a long
# test (TEST_SHARD=k/n, the test shares its work out by it). Tests run in
# parallel, JOBS at a time (by default the number of CPUs), the slowest of
# the last run first (tests/.times), and every test has its own
# repository, HOME and tmux server. A test still running after
# CARVE_TEST_TIMEOUT seconds (3600) fails: its processes are listed in its
# log and killed.
top=$(cd "$(dirname "$0")/.." && pwd)
times=${CARVE_TEST_TIMES:-$top/tests/.times}

# proc_tree <pid>...: the processes under the pids, each line "pid ppid
# elapsed args", indented by depth
proc_tree() {
	ps -A -o pid= -o ppid= -o etime= -o args= | awk -v roots="$*" '
	{ pid = $1; pp[pid] = $2; line[pid] = $0; kids[$2] = kids[$2] " " pid }
	function show(p, d,   n, k, i) {
		printf "%*s%s\n", 2 * d, "", line[p]
		n = split(kids[p], k, " ")
		for (i = 1; i <= n; i++) show(k[i], d + 1)
	}
	END { n = split(roots, r, " "); for (i = 1; i <= n; i++) if (r[i] in line) show(r[i], 0) }'
}

# bounded <out> <cmd>...: cmd with its output in out, killed after 3 s,
# for a tmux that does not answer
bounded() {
	_out=$1
	shift
	"$@" >"$_out" 2>/dev/null </dev/null &
	_q=$!
	_n=30
	while kill -0 "$_q" 2>/dev/null && [ "$_n" -gt 0 ]; do
		sleep 0.1
		_n=$((_n - 1))
	done
	kill -KILL "$_q" 2>/dev/null
	wait "$_q" 2>/dev/null
}

# timed_out <pid> <log> <secs>: list the processes of the test pid, with
# its tmux servers (named after it, they leave its tree), into its log,
# and kill them all, the pid and the servers also where ps lists nothing,
# waiting a while until each is gone
timed_out() {
	_servers=
	_socks=
	for _s in "${TMUX_TMPDIR:-/tmp}/tmux-$(id -u)/carve-test-$1-"*; do
		[ -S "$_s" ] || continue
		_socks="$_socks ${_s##*/}"
		bounded "$2.server" tmux -L "${_s##*/}" display-message -p '#{pid}'
		_p=$(cat "$2.server")
		case $_p in '' | *[!0-9]*) ;; *) _servers="$_servers $_p" ;; esac
	done
	rm -f "$2.server"
	{
		echo "TIMEOUT: still running after $3 s, its processes:"
		proc_tree "$1$_servers"
	} >>"$2"
	_all="$1$_servers $(proc_tree "$1$_servers" | awk '{ print $1 }')"
	# shellcheck disable=SC2086
	kill -TERM $_all 2>/dev/null
	sleep 1
	# shellcheck disable=SC2086
	kill -KILL $_all 2>/dev/null
	# a server whose pid tmux did not say
	for _s in $_socks; do
		bounded /dev/null tmux -L "$_s" kill-server
	done
	for _p in $_all; do
		_n=50
		while kill -0 "$_p" 2>/dev/null && [ "$_n" -gt 0 ]; do
			sleep 0.1
			_n=$((_n - 1))
		done
		kill -0 "$_p" 2>/dev/null && echo "TIMEOUT: $_p is still there" >>"$2"
	done
}

# watchdog <pid> <log> <secs> <mark>: after secs, unless killed first,
# the test pid timed out
watchdog() {
	trap 'kill "$_sl" 2>/dev/null; exit 0' TERM
	sleep "$3" &
	_sl=$!
	wait "$_sl"
	# from here it ends what it started, killed or not
	trap '' TERM
	: >"$4"
	timed_out "$1" "$2" "$3"
}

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
	# for tools/testmap.sh: the coverage of this test apart, its files
	# under $CARVE_TESTMAP_DIR/<key> without the leading parts of $top
	if [ -n "$CARVE_TESTMAP_DIR" ]; then
		GCOV_PREFIX=$CARVE_TESTMAP_DIR/$key
		GCOV_PREFIX_STRIP=$(printf '%s' "$top" | tr -cd / | wc -c | tr -d ' ')
		export GCOV_PREFIX GCOV_PREFIX_STRIP
		mkdir -p "$GCOV_PREFIX" && echo "$spec" >"$GCOV_PREFIX/.spec"
		# runs of this runner inside the test count as the test
		unset CARVE_TESTMAP_DIR
	fi
	case $t in
	*.sh) TEST_SHARD=$shard sh "$t" >"$log" 2>&1 </dev/null & ;;
	*) TEST_SHARD=$shard "$t" >"$log" 2>&1 </dev/null & ;;
	esac
	pid=$!
	# away from the runner's output, which a pipe may be waiting on
	watchdog $pid "$log" "${CARVE_TEST_TIMEOUT:-3600}" "$logdir/$key.timeout" \
		</dev/null >/dev/null 2>&1 &
	dog=$!
	# without the shell's notice of a job it killed
	wait $pid 2>/dev/null
	rc=$?
	[ -e "$logdir/$key.timeout" ] || kill $dog 2>/dev/null
	wait $dog
	[ -e "$logdir/$key.timeout" ] && rc=124
	secs=$(($(date +%s) - t0))
	echo $rc >"$logdir/$key.rc"
	echo "$suite/$name $secs" >"$logdir/$key.time"
	case $rc in
	0) printf '  PASS  %s/%s (%ds)\n' "$suite" "$name" $secs ;;
	77) printf '  SKIP  %s/%s: %s\n' "$suite" "$name" \
		"$(tail -n 1 "$log")" ;;
	124) printf '  FAIL  %s/%s (timed out after %ds)\n' "$suite" "$name" \
		$secs ;;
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
# not a test (a name without tests/, say): an error before any runs
for t in "$@"; do
	case $t in *:*) ;; *) t=$default:$t ;; esac
	f=$(echo "${t#*:}" | sed 's/@.*//')
	if [ ! -e "$f" ]; then
		echo "tests/run.sh: no test $f" >&2
		rm -rf "$logdir"
		exit 2
	fi
	printf '%s\n' "$t"
done >"$logdir/specs"
if [ ! -s "$logdir/specs" ]; then
	echo "tests/run.sh: no tests given" >&2
	rm -rf "$logdir"
	exit 2
fi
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
