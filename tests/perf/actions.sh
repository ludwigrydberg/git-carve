#!/bin/sh
# SPDX-License-Identifier: MIT
# The cost of every action, as git-carve-serve runs it for an editor and
# git-carve-cli for what only it does. Each step is one request (or one
# command) and has its gits, and the reads of the
# whole index among them and its scans of the work tree
# (tests/perf/actions.awk), in
# tests/perf/actions.txt (actions-rebase.txt with a git before 2.44,
# where the series changes through the rebase, and actions-replay.txt
# before 2.49, where squash and absorb do). A count other than the
# one there fails, and so
# does one that depends on the size of the tree, a step that does not
# succeed, and a request of the server without a step.
#
#   ACTIONS_SAVE=1        write the counts of this run to actions.txt,
#                         keeping the reasons there
#   ACTIONS_SHOW=<step>   print the gits of one step
#   ACTIONS_TIMES=1       print the times and index writes of the bigger
#                         tree too (writes vary with timing, see run)
#   ACTIONS_KERNEL=<repo> the steps on a shared clone of a Linux checkout at
#                         ACTIONS_REV (the tag of kernel-times.txt), the
#                         median of ACTIONS_RUNS runs (3), against
#                         tests/perf/targets.txt and kernel-times.txt,
#                         and nothing else checked (make kpi-actions, see
#                         the kernel)
#   ACTIONS_INSN=1        the instructions of git carve itself in each
#                         step instead, against tests/perf/instructions.txt
#                         (make kpi-insn, see insn_run)
. "$(dirname "$0")/../lib.sh"

SERVE=$TESTS_DIR/../git-carve-serve
# git before 2.44 has no git replay, and every change of the series goes
# through the rebase, with counts of its own. Before 2.49 squash and
# absorb do.
table=$TESTS_DIR/perf/actions.txt
have_merge_tree_stream || table=$TESTS_DIR/perf/actions-replay.txt
have_git_replay || table=$TESTS_DIR/perf/actions-rebase.txt
failed=

# --- the repository -------------------------------------------------------

# act_tree <files> <commits>: <files> tracked files besides a.c and b.c, a
# series of <commits> commits on an upstream, each adding s<i>.c, and a
# last one changing the first line of s1.c. a.c has changes on lines 5,
# 15, 25 and so on, and new.c is untracked.
act_tree() {
	new_repo "r$1"
	if [ -n "$ACTIONS_KERNEL" ]; then
		kernel_clone "$ACTIONS_KERNEL" "${ACTIONS_REV:-$(git -C \
			"$ACTIONS_KERNEL" describe --tags --abbrev=0)}" "$tmp/kernel"
		git checkout -q -b main
		skip_case_twins rm
	else
		i=0
		while [ $i -lt "$1" ]; do
			mkdir "d$((i / 100))"
			i=$((i + 100))
		done
		awk -v n="$1" 'BEGIN { for (i = 0; i < n; i++) {
			f = "d" int(i / 100) "/f" i ".c"
			print "x " i >f
			close(f)
		} }'
	fi
	awk 'BEGIN { for (i = 1; i <= 80; i++) print "line " i }' >a.c
	printf 'b1\nb2\n' >b.c
	commit_all base
	git branch -q up
	git branch -q --set-upstream-to=up
	i=1
	while [ $i -le "$2" ]; do
		printf 'c%s\nd%s\nx%s\n' "$i" "$i" "$i" >"s$i.c"
		commit_all "s: commit $i"
		i=$((i + 1))
	done
	printf 'c1 touched\nd1\n' >s1.c
	commit_all "s: touch s1"
	awk 'BEGIN { for (i = 1; i <= 80; i++)
		print (i % 10 == 5 ? "LINE " : "line ") i }' >a.c
	awk 'BEGIN { for (i = 1; i <= 20; i++) print "new " i }' >new.c
	# dated in the past, so that no git sees them racily clean and hashes
	# them again, which would make the counts depend on timing
	touch -t 202001010000 a.c new.c
	whole=$(git ls-files | wc -l | tr -d ' ')
}

# c <n>: the commit "s: commit <n>"
c() { git log --format=%H --grep="^s: commit $1\$" -1; }

# --- the server and the steps ---------------------------------------------

serve_start() {
	: >"$tmp/insn"
	[ -z "$ACTIONS_INSN" ] || return 0
	rm -f "$tmp/req" "$tmp/answers" "$tmp/trace" "$tmp/trace2"
	mkfifo "$tmp/req" "$tmp/answers"
	env GIT_CARVE_TRACE="$tmp/trace" GIT_TRACE2_EVENT="$tmp/trace2" \
		"$SERVE" <"$tmp/req" >"$tmp/answers" 2>"$tmp/serve.err" &
	serve_pid=$!
	exec 3>"$tmp/req" 4<"$tmp/answers"
	: >"$tmp/steps"
}

serve_stop() {
	[ -z "$ACTIONS_INSN" ] || return 0
	exec 3>&- 4<&-
	wait "$serve_pid"
}

# insn_run <step> <command...>: run the command with the instructions it
# executes itself (not those of its gits) added to $tmp/insn as
# "<step> <count>". cachegrind counts them exactly, where valgrind runs.
# macOS has no valgrind on arm64, and the instructions retired that
# time -l gives vary by a few percent from run to run there, good for a
# look but not for the check.
insn_run() {
	_s=$1
	shift
	if command -v valgrind >/dev/null; then
		valgrind -q --tool=cachegrind --cache-sim=no \
			--cachegrind-out-file="$tmp/cg.out" "$@"
		_rc=$?
		_i=$(sed -n 's/^summary: *//p' "$tmp/cg.out")
	else
		/usr/bin/time -l -o "$tmp/time.out" "$@"
		_rc=$?
		_i=$(awk '/instructions retired/ { print $1 }' "$tmp/time.out")
	fi
	echo "$_s ${_i:-?}" >>"$tmp/insn"
	return $_rc
}

# act_req <name> <request> [stopped|refused]: one request, which must
# succeed, or with stopped stop at a conflict, or with refused fail. With ACTIONS_INSN each request has a
# server of its own, so that its instructions are counted apart.
act_req() {
	if [ -n "$ACTIONS_INSN" ]; then
		printf '%s\n' "$2" | insn_run "$1" "$SERVE" >"$tmp/answer" \
			2>"$tmp/serve.err"
		IFS= read -r _a <"$tmp/answer" ||
			fail "$1: the server ended: $(cat "$tmp/serve.err")"
	else
		printf '%s\n' "$2" >&3
		IFS= read -r _a <&4 ||
			fail "$1: the server ended: $(cat "$tmp/serve.err")"
	fi
	case $3:$_a in
	:'{"ok":true'*) ;;
	stopped:'{"ok":false,"stopped":true'*) ;;
	refused:'{"ok":false,"err"'*) ;;
	*) fail "$1: $2 failed: $_a" ;;
	esac
	echo "$1" >>"$tmp/steps"
}

# act_cli <name> <args...>: one command of git-carve-cli, which must
# succeed
act_cli() {
	_n=$1
	shift
	if [ -n "$ACTIONS_INSN" ]; then
		insn_run "$_n" "$CARVE_CLI" "$@" >"$tmp/cli.out" 2>&1
	else
		env GIT_CARVE_TRACE="$tmp/trace" \
			GIT_TRACE2_EVENT="$tmp/trace2" \
			"$CARVE_CLI" "$@" >"$tmp/cli.out" 2>&1
	fi || fail "$_n: git-carve-cli $*: $(cat "$tmp/cli.out")"
	echo "$_n" >>"$tmp/steps"
}

# run <files> <commits>: every step, their rows in $tmp/full and the
# counts in $tmp/counts
run() {
	act_tree "$1" "$2"
	serve_start
	act_req hello '{"op":"hello"}'
	act_req files '{"op":"files","untracked":"later"}'
	act_req untracked '{"op":"untracked","wait":true}'
	act_req status '{"op":"status"}'
	act_req series '{"op":"series"}'
	act_req commit-files '{"op":"commit-files","commit":"HEAD"}'
	act_req commit-message '{"op":"commit-message","commit":"HEAD"}'
	act_req diff '{"op":"diff","path":"a.c"}'
	act_req diff-all '{"op":"diff","all":true}'
	act_req show '{"op":"show","commit":"HEAD","all":true}'
	act_req place '{"op":"place","commit":"HEAD","path":"a.c","line":1}'
	act_req place-first '{"op":"place","commit":"HEAD","path":"a.c"}'
	act_req blame '{"op":"blame","path":"a.c","sel":"o5"}'
	act_req message '{"op":"message"}'
	act_req template '{"op":"template"}'
	act_req help '{"op":"help"}'
	act_req set-message '{"op":"set-message","text":"s: draft\n"}'
	act_req clear-message '{"op":"clear-message"}'
	act_req stage '{"op":"stage","paths":["a.c"],"sels":["o5,n5"]}'
	act_req unstage '{"op":"unstage","paths":["a.c"],"sels":["o5,n5"]}'
	act_req stage-file '{"op":"stage-file","paths":["a.c"]}'
	act_req unstage-file '{"op":"unstage-file","paths":["a.c"]}'
	act_req substitute '{"op":"substitute","path":"a.c","all":true,"expr":"s/LINE 15$/LINE 15x/"}'
	act_req discard '{"op":"discard","paths":["a.c"],"sels":["o15,n15"]}'
	echo b3 >>b.c
	act_req discard-file '{"op":"discard-file","paths":["b.c"]}'
	echo junk >junk.c
	act_req ignore '{"op":"ignore","paths":["junk.c"]}'
	act_req remove '{"op":"remove","paths":["b.c"]}'
	git add a.c
	act_req commit '{"op":"commit","message":"s: commit a"}'
	act_req commit-amend '{"op":"commit","amend":true,"message":"s: commit a and b"}'
	echo e2 >>s2.c
	git add s2.c
	act_req fixup "{\"op\":\"fixup\",\"commit\":\"$(c 2)\"}"
	act_req squash-plan '{"op":"squash-plan"}'
	act_req squash '{"op":"squash"}'
	act_req squash-into-plan "{\"op\":\"squash-into-plan\",\"target\":\"$(c 1)\",\"commits\":[\"$(c 3)\"]}"
	act_req squash-into "{\"op\":\"squash-into\",\"target\":\"$(c 1)\",\"commits\":[\"$(c 3)\"]}"
	act_req signoff "{\"op\":\"signoff\",\"commits\":[\"$(c 1)\"]}"
	act_req trailer-menu '{"op":"trailer-menu"}'
	act_req trailer-menu-commit '{"op":"trailer-menu","commits":["HEAD"]}'
	act_req trailer "{\"op\":\"trailer\",\"kind\":\"Reviewed-by\",\"value\":\"R <r@r>\",\"commits\":[\"$(c 1)\",\"$(c 2)\"]}"
	act_req trailer-tidy "{\"op\":\"trailer-tidy\",\"yes\":true,\"commits\":[\"$(c 1)\",\"$(c 2)\"]}"
	printf 'c2 absorbed\nd2\nx2\ne2\n' >s2.c
	act_req absorb-plan '{"op":"absorb-plan"}'
	act_req absorb '{"op":"absorb"}'
	act_req move "{\"op\":\"move\",\"commit\":\"$(c 2)\",\"how\":\"out\",\"paths\":[\"s2.c\"],\"sels\":[\"n4\"]}"
	git checkout -q s2.c
	act_req drop "{\"op\":\"drop\",\"commit\":\"$(c 2)\",\"paths\":[\"s2.c\"],\"sels\":[\"n2\"]}"
	act_req edit "{\"op\":\"edit\",\"commit\":\"$(c 2)\",\"path\":\"s2.c\",\"sel\":\"n1\",\"text\":\"c2 edited\\n\"}"
	act_req reword "{\"op\":\"reword\",\"commit\":\"$(c 1)\",\"message\":\"s: commit 1\\n\\nreworded\"}"
	# a commit of its own moved down the series, then dropped, so the
	# steps after it meet the series as it was
	echo extra >extra.c
	git add extra.c
	git commit -q -m "s: extra" -- extra.c
	act_req move-commit "{\"op\":\"move-commit\",\"commit\":\"$(git rev-parse HEAD)\",\"onto\":\"$(c 1)\"}"
	act_req drop-commit "{\"op\":\"drop-commit\",\"commit\":\"$(git log --format=%H --grep='^s: extra$' -1)\"}"
	echo LINE 81 >>a.c
	git add a.c
	act_req fixup-to "{\"op\":\"fixup-to\",\"commit\":\"$(c 2)\",\"cached\":true}"
	act_req undo '{"op":"undo"}'
	act_req gc '{"op":"gc","yes":true}'
	git stash -q
	act_req split '{"op":"split","commit":"HEAD"}'
	act_req split-abort '{"op":"split-abort"}'
	act_req split-again '{"op":"split","commit":"HEAD"}'
	git add -A . ':!new.c'
	git commit -q -m "s: split 1"
	act_req split-finish '{"op":"split-finish"}'
	# a change to the line of s1.c the last commit changes stops the
	# fixup-to there
	printf 'c1 fixed\nd1\n' >s1.c
	git add s1.c
	act_req fixup-to-conflict "{\"op\":\"fixup-to\",\"commit\":\"$(c 1)\",\"cached\":true}" stopped
	act_req conflicts '{"op":"conflicts","path":"s1.c"}'
	act_req resolve '{"op":"resolve","path":"s1.c","side":"theirs"}'
	# the change conflicts with commit 1 and again with the last commit
	act_req continue '{"op":"continue"}' stopped
	act_req resolve-2 '{"op":"resolve","path":"s1.c","side":"theirs"}'
	# theirs drops the change, so the series ends in another tree than
	# it should: continue stops, and only yes at its question keeps it
	act_req continue-2 '{"op":"continue"}' refused
	act_req continue-keep '{"op":"continue","yes":true}'
	printf 'c1 fixed again\nd1\n' >s1.c
	git add s1.c
	act_req fixup-to-conflict2 "{\"op\":\"fixup-to\",\"commit\":\"$(c 1)\",\"cached\":true}" stopped
	act_req abort '{"op":"abort"}'
	# a line of commit 2 into a newer commit, last as the steps after it
	# would meet it
	act_req move-into "{\"op\":\"move\",\"commit\":\"$(c 2)\",\"how\":\"into\",\"dest\":\"$(git log --format=%H --grep='^s: touch s1$' -1)\",\"paths\":[\"s2.c\"],\"sels\":[\"n2\"]}"
	serve_stop
	git stash pop -q

	# what only git-carve-cli does
	git mv s3.c s3m.c
	act_cli unstage-move unstage-move s3.c s3m.c
	act_cli stage-move stage-move s3.c s3m.c
	git commit -q -m "s: move s3.c"
	awk 'NR == 1 { $0 = "LINE 1 new" } { print }' a.c >"$tmp/a.c"
	cat "$tmp/a.c" >a.c
	printf 'LINE 1 staged\n' >"$tmp/lines"
	act_cli set-staged set-staged a.c n1 "$tmp/lines"
	git reset -q
	git checkout -q a.c
	act_cli defer defer "$(c 2)" s2.c n1 -m "s: deferred"
	[ -z "$ACTIONS_INSN" ] || return 0

	awk -v whole="$whole" -f "$TESTS_DIR/perf/actions.awk" \
		"$tmp/trace" "$tmp/trace2" >"$tmp/rows"
	[ "$(wc -l <"$tmp/rows")" = "$(wc -l <"$tmp/steps")" ] ||
		fail "$(wc -l <"$tmp/rows" | tr -d ' ') actions for $(wc -l <"$tmp/steps" | tr -d ' ') steps"
	paste -d' ' "$tmp/steps" "$tmp/rows" >"$tmp/full"
	# the step and the counts that do not depend on timing: gits, reads
	# and scans. Writes do, as a git writes the index back after hashing
	# a file again that was changed in the same instant as the index.
	awk '{ print $1, $4, $6, $10 }' "$tmp/full" >"$tmp/counts"
	if [ -n "$ACTIONS_SHOW" ]; then
		_sid=$(awk -v s="$ACTIONS_SHOW" '$1 == s { print $NF }' "$tmp/full")
		echo "$ACTIONS_SHOW, $1 files and $2 commits:"
		awk -v sid="$_sid" '$1 == "action" { if ($9 == sid) exit; n = 0; next }
			{ l[++n] = $0 } END { for (i = 1; i <= n; i++) print "	" l[i] }' \
			"$tmp/trace"
		echo "inside the gits (git's trace2, regions of 2 ms and more):"
		awk -v sid="$_sid" -f "$TESTS_DIR/perf/regions.awk" "$tmp/trace2" |
			sed 's/^/	/'
	fi
}

# --- the kernel -----------------------------------------------------------

# The median of each step's times over the runs, against its target, and
# against tests/perf/kernel-times.txt, the medians of an earlier run on the
# kernel and the machine it names. A step more than ACTIONS_SLACK percent
# (SLACK_PCT) and ACTIONS_SLACK_MS (SLACK_MS) over its time there fails, and
# so does a step without one or a run on another machine. ACTIONS_SAVE=1
# writes the file, with the reason for a slower step in the commit.
SLACK_PCT=25
SLACK_MS=30
# machine: what the times depend on besides git carve
machine() {
	echo "$(uname -s) $(sysctl -n hw.model 2>/dev/null || uname -m)" \
		"$(getconf _NPROCESSORS_ONLN) cpus"
}
if [ -n "$ACTIONS_KERNEL" ]; then
	times=$TESTS_DIR/perf/kernel-times.txt
	[ -n "$ACTIONS_REV" ] || [ -n "$ACTIONS_SAVE" ] || [ ! -f "$times" ] ||
		ACTIONS_REV=$(awk '$2 == "kernel" { print $3 }' "$times")
	ACTIONS_REV=${ACTIONS_REV:-$(git -C "$ACTIONS_KERNEL" describe --tags \
		--abbrev=0)}
	export ACTIONS_REV
	out=$(mktemp -d "${TMPDIR:-/tmp}/carve-actions.XXXXXX") || exit 1
	k=1
	while [ $k -le "${ACTIONS_RUNS:-3}" ]; do
		run kernel 3
		cp "$tmp/full" "$out/run.$k"
		cd / && rm -rf "$tmp"
		k=$((k + 1))
	done
	echo "the kernel ($ACTIONS_REV), median of ${ACTIONS_RUNS:-3} runs, times in ms:"
	awk -v medians="$out/medians" -f "$TESTS_DIR/perf/kernel.awk" \
		"$TESTS_DIR/perf/targets.txt" "$out"/run.*
	if [ -n "$ACTIONS_SAVE" ]; then
		{
			echo "# the median wall time in ms of each step of"
			echo "# tests/perf/actions.sh on the kernel (make kpi-actions)"
			echo "# kernel $ACTIONS_REV"
			echo "# machine $(machine)"
			echo "# git $(git --version | cut -d' ' -f3-)"
			cat "$out/medians"
		} >"$times"
		echo "wrote $times"
	elif [ ! -f "$times" ]; then
		failed="no $times (ACTIONS_SAVE=1 writes it)"
	elif [ "$(awk '$2 == "machine" { sub(/^# machine /, ""); print }' \
		"$times")" != "$(machine)" ]; then
		failed="the times of $times are of another machine (ACTIONS_SAVE=1 takes them here)"
	else
		awk -v pct="${ACTIONS_SLACK:-$SLACK_PCT}" \
			-v ms="${ACTIONS_SLACK_MS:-$SLACK_MS}" '
			FILENAME == ARGV[1] { if (!/^#/) was[$1] = $2; next }
			{ w = was[$1]
			  if (w == "")
				  printf "	%-20s %8.1f ms  no time in kernel-times.txt\n", $1, $2
			  else if ($2 > w * (1 + pct / 100) + ms)
				  printf "	%-20s %8.1f ms  was %s\n", $1, $2, w }' \
			"$times" "$out/medians" >"$out/over"
		if [ -s "$out/over" ]; then
			echo "slower than tests/perf/kernel-times.txt:"
			cat "$out/over"
			failed="slower steps"
		else
			echo "no step slower than tests/perf/kernel-times.txt"
		fi
	fi
	rm -rf "$out"
	[ -z "$failed" ] || fail "$failed"
	exit 0
fi

# --- the instructions -----------------------------------------------------

# Each step's instructions against tests/perf/instructions.txt, which
# holds those of the Linux job of CI (gcc, cachegrind). More than 3 % above
# fails, and so does a step without a count there or no file at all.
# ACTIONS_SAVE=1 writes them.
if [ -n "$ACTIONS_INSN" ]; then
	insn=$TESTS_DIR/perf/instructions.txt
	run 1100 3
	if [ -n "$ACTIONS_SAVE" ]; then
		cp "$tmp/insn" "$insn"
		echo "wrote $insn"
	fi
	if [ ! -f "$insn" ]; then
		echo "the instructions of each step:"
		sed 's/^/	/' "$tmp/insn"
		fail "no $insn to check them against (ACTIONS_SAVE=1 writes it)"
	fi
	awk 'FILENAME == ARGV[1] { want[$1] = $2; next }
		{ w = want[$1]
		  if (w == "")
			  printf "	%-20s %12s  no count in instructions.txt\n", $1, $2
		  else if ($2 !~ /^[0-9]+$/ || $2 > w * 1.03)
			  printf "	%-20s %12s  was %s\n", $1, $2, w }' \
		"$insn" "$tmp/insn" >"$tmp/over"
	awk '{ s += $2 } END { printf "%d steps, %d instructions\n", NR, s }' \
		"$tmp/insn"
	[ ! -s "$tmp/over" ] || {
		echo "instructions over tests/perf/instructions.txt by more than 3 % (ACTIONS_SAVE=1 takes them, with the reason in the commit):"
		cat "$tmp/over"
		fail "instructions"
	}
	exit 0
fi

# --- the checks -----------------------------------------------------------

# The counts of 1100 and of 3300 files must be the same. Those of 8
# commits instead of 3 give what a count grows by for each commit an
# operation replays: N+Mc is N on 3 commits and M more for each commit
# after them. git stats the work tree in threads (preload) and says how
# many files from 1000 entries of the index on, so both trees have more.
run 1100 3
small=$(cat "$tmp/counts")
cd / && rm -rf "$tmp"
run 1100 8
long=$(cat "$tmp/counts")
cd / && rm -rf "$tmp"
run 3300 3
echo "$small" >"$tmp/counts.small"
echo "$long" >"$tmp/counts.long"

if ! cmp -s "$tmp/counts.small" "$tmp/counts"; then
	echo "counts depend on the size of the tree (1100 files, then 3300):"
	diff "$tmp/counts.small" "$tmp/counts" | sed 's/^/	/'
	failed="$failed size"
fi
# <step> gits <n> reads <n> scans <n>, each with its growth
paste -d' ' "$tmp/counts.small" "$tmp/counts.long" | awk '
	function g(a, b, d) {
		d = b - a
		if (!d)
			return a
		return a "+" (d % 5 ? d "/5" : d / 5) "c"
	}
	{ printf "%s gits %s reads %s scans %s\n", $1, g($2, $6),
		g($3, $7), g($4, $8) }' >"$tmp/table.now"
awk '$3 ~ /c$/ { print "	" $1 ": gits " $3 }' "$tmp/table.now" >"$tmp/grow"
if [ -s "$tmp/grow" ]; then
	echo "gits that grow with the commits (AGENTS.md, process budget):"
	cat "$tmp/grow"
	failed="$failed grow"
fi

if [ -n "$ACTIONS_TIMES" ]; then
	echo "3300 files and 3 commits, times in ms:"
	awk '{ printf "	%-20s wall %7s  cpu %6s  git-cpu %7s  index writes %s\n",
		$1, $12, $14, $16, $8 }' "$tmp/full"
fi

# every request of the server has a step of its name
ops=$(printf '%s\n' '{"op":"hello"}' | "$SERVE" |
	sed -n 's/.*"ops":\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
[ -n "$ops" ] || fail "no operations from hello"
for op in $ops; do
	awk -v op="$op" '$1 == op { f = 1 } END { exit !f }' "$tmp/table.now" ||
		{ echo "request $op has no step"; failed="$failed $op"; }
done

# the counts against the table, whose lines are those of table.now with
# " # <reason>" after them, and more than 5 gits needs a reason (AGENTS.md,
# process budget)
[ -f "$table" ] || : >"$table"
if [ -n "$ACTIONS_SAVE" ]; then
	awk 'FILENAME == ARGV[1] { if (match($0, / # .*/)) why[$1] = substr($0, RSTART); next }
		{ print $0 (($1 in why) ? why[$1] : "") }' \
		"$table" "$tmp/table.now" >"$tmp/table.new"
	cp "$tmp/table.new" "$table"
	echo "wrote $table"
fi
awk 'FILENAME == ARGV[1] { sub(/ # .*/, ""); want[$1] = $0; next }
	{ if (!($1 in want)) print "new step: " $0
	  else if (want[$1] != $0) print "was: " want[$1] "\n	now: " $0
	  seen[$1] = 1 }
	END { for (s in want) if (!(s in seen)) print "no longer measured: " s }' \
	"$table" "$tmp/table.now" >"$tmp/changed"
# the tables hold the counts of git 2.43 and newer, the gits of CI. An
# older one starts a few gits more (no apply --cached --3way, say), and
# only the checks above hold for it.
minor=$(git version | sed -n 's/^git version 2\.\([0-9]*\).*/\1/p')
if [ "${minor:-0}" -lt 43 ]; then
	echo "actions: $(git version): counts not held to $table (2.43 and newer)"
	: >"$tmp/changed"
fi
if [ -s "$tmp/changed" ]; then
	echo "counts other than in $table (ACTIONS_SAVE=1 takes them, with a reason for a rise):"
	sed 's/^/	/' "$tmp/changed"
	failed="$failed table"
fi
awk '$3 + 0 > 5 && !/ # / { print "	" $1 ": " $3 " gits without a reason" }' \
	"$table" >"$tmp/noreason"
if [ -s "$tmp/noreason" ]; then
	echo "steps over 5 gits need a reason in $table:"
	cat "$tmp/noreason"
	failed="$failed reasons"
fi

[ -z "$failed" ] || fail "actions:$failed"
exit 0
