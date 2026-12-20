#!/bin/sh
# SPDX-License-Identifier: MIT
# Every commit from BASE (by default the last tag before HEAD, so that
# the commits of a release tagged on HEAD are checked too) to HEAD builds, each
# on its own in a worktree of its own, so that git bisect can stop on any
# of them. Its message has a subject "subsystem: summary" and no , ' ; or
# : after that prefix (CONTRIBUTING.md, Commits). UNIT=1 runs the unit tests of each too, and CHECK=1 make check
# on each, for a short range. FAST=1 runs make check-fast on each, the
# tests its change can affect by the map of the repository (.testmap),
# and all of make check and make check SANITIZE=1 once on the last.
# usage: tests/check-commits.sh [<base>]
top=$(cd "$(dirname "$0")/.." && pwd)
cd "$top" || exit 1
base=${1:-${BASE:-$(git describe --tags --abbrev=0 HEAD^ 2>/dev/null)}}
[ -n "$base" ] || { echo "check-commits: no tag, give a base"; exit 2; }
wt=$(mktemp -d "${TMPDIR:-/tmp}/carve-commits.XXXXXX") || exit 1
git worktree add -q --detach "$wt/tree" HEAD || exit 1
trap 'git worktree remove --force "$wt/tree"; rm -f "$wt/log"; rmdir "$wt"' EXIT
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
bad=0 n=0

# message_problems <commit>: what breaks the rules of its message, if any
message_problems() {
	git log -1 --format=%B "$1" | awk '
		NR == 1 && !/^[a-z][a-z0-9-]*: [^ ]/ {
			print "the subject is not \"subsystem: summary\""
		}
		NR == 1 { sub(/^[a-z][a-z0-9-]*: /, "") }
		/[,;:'"'"']/ { print "line " NR " has , \047 ; or : in " $0 }'
}
for c in $(git rev-list --reverse "$base..HEAD"); do
	n=$((n + 1))
	# each from scratch: objects of the commit before, whose sources a
	# commit moved or split, would look up to date and fail the link
	(cd "$wt/tree" && git checkout -q --detach "$c" &&
		git clean -q -f -d -x) || exit 1
	subject=$(git log -1 --format=%s "$c")
	problems=$(message_problems "$c")
	if [ -n "$problems" ]; then
		echo "FAIL $(git log -1 --format=%h "$c") $subject"
		echo "$problems" | sed 's/^/        | /'
		bad=1
		continue
	fi
	if [ -n "$CHECK" ]; then
		(cd "$wt/tree" && make -s -j"$jobs" check) >"$wt/log" 2>&1
	elif [ -n "$FAST" ] && [ ! -f "$wt/tree/tools/check-fast.sh" ]; then
		# a commit from before check-fast
		(cd "$wt/tree" && make -s -j"$jobs" check) >"$wt/log" 2>&1
	elif [ -n "$FAST" ]; then
		(cd "$wt/tree" && make -s -j"$jobs" check-build &&
			CARVE_TESTMAP=$top/.testmap sh tools/check-fast.sh \
			--commit "$c") >"$wt/log" 2>&1
	elif [ -n "$UNIT" ]; then
		(cd "$wt/tree" && make -s -j"$jobs" &&
			make -s -j"$jobs" check-unit) >"$wt/log" 2>&1
	else
		(cd "$wt/tree" && make -s -j"$jobs") >"$wt/log" 2>&1
	fi || {
		echo "FAIL $(git log -1 --format=%h "$c") $subject"
		tail -n 20 "$wt/log" | sed 's/^/        | /'
		bad=1
		continue
	}
	echo "ok   $(git log -1 --format=%h "$c") $subject"
done
# the last commit in full, with and without the sanitizers
if [ -n "$FAST" ] && [ $bad = 0 ]; then
	for flags in "" "SANITIZE=1"; do
		# no leak checks on macOS, where ASan has none (CI too)
		[ "$(uname)" = Darwin ] && [ -n "$flags" ] &&
			export ASAN_OPTIONS=detect_leaks=0
		# shellcheck disable=SC2086
		if (cd "$wt/tree" && git clean -q -f -d -x &&
			make -s -j"$jobs" check $flags) >"$wt/log" 2>&1; then
			echo "ok   the last commit: make check $flags"
		else
			echo "FAIL the last commit: make check $flags"
			tail -n 20 "$wt/log" | sed 's/^/        | /'
			bad=1
		fi
	done
fi
echo "check-commits: $n commits since $base"
exit $bad
