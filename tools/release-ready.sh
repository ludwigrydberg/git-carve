#!/bin/sh
# SPDX-License-Identifier: MIT
# Whether a commit may be tagged as a release: the last attempt of every
# job of tools/release-jobs.txt passed in the ci run of its release-*
# branch, and the KPIs on the kernel passed on the Mac for it (the note
# refs/notes/carve-kpi that make torture adds). It fails closed: no run,
# a run not done, a job missing, skipped, cancelled or failed, a job of
# another commit, or no KPI note for this commit.
#
#   tools/release-ready.sh <commit>
#
# CARVE_RELEASE_RESPONSES=<dir> reads the answers of GitHub from saved
# files instead (runs.json, jobs-<run>.json), for the tests.
top=$(cd "$(dirname "$0")/.." && pwd)
[ $# -eq 1 ] || { echo "usage: tools/release-ready.sh <commit>" >&2; exit 2; }
command -v jq >/dev/null 2>&1 || { echo "release-ready: no jq" >&2; exit 2; }
sha=$(git rev-parse --verify -q "$1^{commit}") ||
	{ echo "release-ready: no commit $1" >&2; exit 2; }
short=$(git rev-parse --short "$sha")
bad=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/carve-ready.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT

# answer <path> <file>: GitHub's answer, or the saved one
answer() {
	if [ -n "$CARVE_RELEASE_RESPONSES" ]; then
		cat "$CARVE_RELEASE_RESPONSES/$2"
	else
		gh api "repos/{owner}/{repo}/$1"
	fi
}
fail() {
	echo "FAIL $*"
	bad=1
}

runs=$(answer "actions/runs?head_sha=$sha&per_page=100" runs.json) ||
	{ echo "release-ready: GitHub gave no runs" >&2; exit 2; }
# printf, as the echo of sh and dash turns the \n of a message into a
# line break that jq refuses
run=$(printf '%s\n' "$runs" | jq -r --arg sha "$sha" '[.workflow_runs[] |
	select(.name == "ci" and .head_sha == $sha)] | max_by(.id) //
	empty | "\(.id) \(.status) \(.run_attempt)"')
if [ -z "$run" ]; then
	fail "no ci run for $short"
else
	# shellcheck disable=SC2086  # three words
	set -- $run
	id=$1
	echo "ci run $id, attempt $3"
	[ "$2" = completed ] || fail "the ci run is $2"
	jobs=$(answer "actions/runs/$id/jobs?filter=latest&per_page=100" \
		"jobs-$id.json") ||
		{ echo "release-ready: GitHub gave no jobs" >&2; exit 2; }
	printf '%s\n' "$jobs" | jq -r '.jobs[] | "\(.name)\t\(.status)\t" +
		"\(.conclusion // "none")\t\(.head_sha)\t\(.run_attempt)"' \
		>"$tmp/jobs"
	while IFS="$(printf '\t')" read -r name status concl head attempt; do
		if [ "$head" != "$sha" ]; then
			fail "$name: a result for ${head%"${head#???????}"}"
		elif [ "$status" != completed ]; then
			fail "$name: $status"
		elif [ "$concl" != success ] && [ "$attempt" -gt 1 ]; then
			fail "$name: $concl after a rerun"
		elif [ "$concl" != success ]; then
			fail "$name: $concl"
		fi
	done <"$tmp/jobs"
	grep -v '^#' "$top/tools/release-jobs.txt" | while read -r want; do
		cut -f1 "$tmp/jobs" | grep -qxF "$want" ||
			echo "FAIL $want: missing"
	done >"$tmp/missing"
	if [ -s "$tmp/missing" ]; then
		cat "$tmp/missing"
		bad=1
	fi
fi

# The note names its commit, since notes.rewriteRef copies a note to the
# commit an amend or a rebase makes, whose KPIs were never taken.
note=$(git notes --ref=carve-kpi show "$sha" 2>/dev/null)
if [ -z "$note" ]; then
	fail "no KPI note for $short (make torture with ACTIONS_KERNEL)"
elif [ "$(echo "$note" | sed -n 's/^commit //p')" != "$sha" ]; then
	fail "the KPI note of $short was taken on another commit"
elif ! echo "$note" | grep -qx 'result ok'; then
	fail "the KPI note of $short says the KPIs failed"
else
	echo "KPI note: $(echo "$note" | sed -n 's/^date //p')"
fi

if [ $bad -ne 0 ]; then
	echo "release-ready: $short is not ready"
	exit 1
fi
echo "release-ready: $short is ready"
