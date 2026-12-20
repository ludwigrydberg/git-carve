#!/bin/sh
# SPDX-License-Identifier: MIT
# tools/release-ready.sh passes a commit only when the last attempt of
# every job of tools/release-jobs.txt passed for that commit and the KPI
# note of the commit says the KPIs passed. It fails closed on a stale
# KPI note, a missing job, a skipped job, a failed rerun, a job of
# another commit and a run not done, from saved answers of GitHub. The
# answers of a real failed run (data/release-ready) read the same way.
top=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/../lib.sh"
new_repo
command -v jq >/dev/null 2>&1 || fail "no jq"

echo a >a.txt
commit_all "base: one"
sha=$(git rev-parse HEAD)
other=$(git hash-object --stdin </dev/null)
mkdir "$tmp/r"

# runs <status> <attempt>: the ci run of the commit, with its message as
# GitHub gives it (the body after a \n that echo would expand)
runs() {
	jq -n --arg sha "$sha" --arg st "$1" --argjson n "$2" \
		'{total_count: 2, workflow_runs: [
		{id: 7, name: "ci", head_sha: $sha, status: $st,
		 conclusion: null, run_attempt: $n,
		 head_commit: {message: "base: one\n\nAdd a.txt.\n"}},
		{id: 5, name: "git-upstream", head_sha: $sha,
		 status: "completed", conclusion: "success", run_attempt: 1}]}' \
		>"$tmp/r/runs.json"
}
# jobs <jq filter>: every required job passed, changed by the filter
jobs() {
	grep -v '^#' "$top/tools/release-jobs.txt" |
		jq -R --arg sha "$sha" '{name: ., status: "completed",
		conclusion: "success", head_sha: $sha, run_attempt: 1}' |
		jq -s "{total_count: length, jobs: .} | $1" >"$tmp/r/jobs-7.json"
}
# says <text>: the output says it
says() {
	case $(cat "$tmp/out") in
	*"$1"*) ;;
	*) fail "no '$1' in: $(cat "$tmp/out")" ;;
	esac
}
note() {
	git notes --ref=carve-kpi add -f -m "commit $1
result $2
date 2026-12-19T00:00:00Z" HEAD 2>/dev/null
}
ready() {
	CARVE_RELEASE_RESPONSES=$tmp/r sh "$top/tools/release-ready.sh" HEAD \
		>"$tmp/out" 2>&1
}

runs completed 1
jobs .
note "$sha" ok
ready || fail "a passed release is not ready: $(cat "$tmp/out")"
says "is ready"

note "$other" ok
ready && fail "a stale KPI note passed"
says "FAIL the KPI note of"
note "$sha" failed
ready && fail "a failed KPI note passed"
says "says the KPIs failed"
git notes --ref=carve-kpi remove HEAD 2>/dev/null
ready && fail "no KPI note passed"
says "FAIL no KPI note"
note "$sha" ok

jobs 'del(.jobs[] | select(.name == "torture macos-latest ui"))'
ready && fail "a missing job passed"
says "FAIL torture macos-latest ui: missing"

jobs '(.jobs[] | select(.name == "instructions") | .conclusion) = "skipped"'
ready && fail "a skipped job passed"
says "FAIL instructions: skipped"

jobs '(.jobs[] | select(.name == "ubuntu:24.04 gcc")) |=
	(.conclusion = "failure" | .run_attempt = 2)'
runs completed 2
ready && fail "a failed rerun passed"
says "FAIL ubuntu:24.04 gcc: failure after a rerun"

jobs "(.jobs[0].head_sha) = \"$other\""
ready && fail "a job of another commit passed"
says "a result for $(echo "$other" | cut -c1-7)"

jobs '(.jobs[1].status) = "in_progress" | (.jobs[1].conclusion) = null'
runs in_progress 1
ready && fail "a run not done passed"
says "FAIL the ci run is in_progress"
says ": in_progress"

jq -n '{total_count: 0, workflow_runs: []}' >"$tmp/r/runs.json"
ready && fail "no run passed"
says "FAIL no ci run for"

# a real failed run of CI, its commit made this one
data=$top/tests/scenario/data/release-ready
real=$(jq -r '.workflow_runs[0].head_sha' "$data/runs-failed.json")
id=$(jq -r '.workflow_runs[0].id' "$data/runs-failed.json")
sed "s/$real/$sha/" "$data/runs-failed.json" >"$tmp/r/runs.json"
sed "s/$real/$sha/" "$data/jobs-failed.json" >"$tmp/r/jobs-$id.json"
ready && fail "a real failed run passed"
says "FAIL ubuntu-latest / gcc: failure"
says "FAIL torture ubuntu-latest tests: missing"
exit 0
