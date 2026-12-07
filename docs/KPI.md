# KPIs for huge change sets

These benchmarks measure how long it takes for git-carve to show the
result of common actions with about 15,000 changed files.

## Running it

| Command | What it does |
|---|---|
| `make check` | process counts only, on a small tree of 450 changed files, against `tests/perf/kpi-quick.txt` |
| `make kpi` | time common actions on a generated tree (20,000 files with 15,000 changed and 1,500 new), against `tests/perf/kpi-full.txt` |
| `make kpi-save` | the same, saving the results as the new baseline (`KPI_SHOW=<step>` prints the git processes of one step) |
| `KPI_KERNEL=<linux repo> KPI_FROM=v7.1 KPI_TO=v7.2 make kpi` | a real kernel increment, in a shared clone of that repository, against `tests/perf/kpi-kernel.txt` |

A step's git processes are those its keys cause, from the TUI waiting
idle before them until it is idle again (`GIT_CARVE_IDLE`), and they
are the same on every machine. A step fails when it runs more git
processes than its baseline, or takes more than twice its baseline time
plus 0.3 s. Full runs compare timings with the baseline for the same
machine. Use `KPI_TIMES=0` to skip timing comparisons on other
machines.

## Every action

`tests/perf/actions.sh`, part of `make check`, runs every request of
git-carve-serve and the commands only git-carve-cli has, one step each,
and counts for each step the gits it runs, how often they read the whole
index, and how often they stat the whole work tree. The counts are in
`tests/perf/actions.txt`, with a reason for every step over five gits.
They must be the same on 1,100 and 3,300 files, and the number of gits
must not grow with the commits an operation replays. Reads and scans may,
and the table shows it: `reads 14+1c` is 14 reads on a series of three
commits and one more for each commit after them. Index writes are not
counted, as git writes the index back on its own when a file changed in
the same instant as the index, which depends on timing.

`make profile STEP=<step>` prints the gits of one step with the time of
each, then what takes the time inside each git from git's own trace2
(reading, refreshing and writing the index, `unpack_trees`, checkout),
and the wall, CPU and git CPU times and index writes of every step.

`make kpi-actions ACTIONS_KERNEL=<linux checkout>` runs the same steps
on a shared clone of the kernel at its last tag, with the same small
series on top, and prints for each step its counts and the median wall,
CPU and git CPU times of three runs (`ACTIONS_RUNS`) against its target
in `tests/perf/targets.txt`: under 50 ms for what only shows, 100 ms for
staging, commit and undo, 300 ms for operations on the series. It ends
with the steps over their target, the latest first. The clone shares
the objects of the checkout and nothing else, so the branches, stash and
refs of the run stay in it. `make profile STEP=<step>
ACTIONS_KERNEL=<linux checkout>` profiles one step there.

`make kpi-insn` counts the instructions git carve itself executes in
each step, without those of its gits, under cachegrind: the same on any
machine and at any load, unlike times. Each step runs in a
git-carve-serve or git-carve-cli of its own, so the counts include the
start of the program. The CI job `instructions` (Linux, gcc) fails when
a step is more than 3 % over `tests/perf/instructions.txt`, and when the
file is missing. It runs on Ubuntu 24.04, where the file comes from, as
the counts depend on the compiler and the C library. `ACTIONS_SAVE=1`
writes the file from a run. Without valgrind, as on
macOS on arm64, the counts are the instructions retired that `time -l`
reports, which vary by a few percent from run to run: a look, not a
check.

## The steps of the TUI

| KPI | What it measures |
|---|---|
| startup | `git carve` until the Files list is shown |
| untracked-scan | until the background scan of untracked files is merged |
| hold-j-files | git processes for 30 `j` in one burst, as a held key sends them, in the Files pane |
| hold-j-series | the same with 40 `j` in the Series pane |
| search | `/` for a line in the last changed file, until it is shown (or the search says the diffs are too big) |
| refresh | F5 |
| stage-file | Enter on one file |
| commit-one | `c` with one file staged |
| stage-all | Enter on the Unstaged section row |
| unstage-all | Enter on the Staged section row |
| commit-all | `c` with everything staged |
| split | `s` on that commit |
| split-abort | `X` on that split |
| reword | `r` on the commit below HEAD, which HEAD's big commit is replayed over |
| undo-reword | `u` after it |
| drop | `d` on the first changed line of that commit's diff |
| undo-drop | `u` after it |
| rss-kb | memory of the TUI after startup |

## Results

Measured on November 28, 2026, on a MacBook Pro M2 with Git 2.50.1, on
mains power. The generated tree's column is the median of three runs,
the kernel's one run. Since November 22 staging and committing run on a
copy of the index, which commit-one (0.13 s on the generated tree) and
stage-all (0.08 s) pay for; the other steps are within noise of the
build before it.

| KPI | generated tree (15,000 changed) | kernel v7.2 reset to v7.1 (14,900 changed, 1,535 new) |
|---|---|---|
| startup | 0.51 s | 1.79 s |
| untracked-scan | 0.02 s | 0.02 s |
| search | 0.49 s | 1.49 s |
| refresh | 0.49 s | 1.85 s |
| stage-file | 0.19 s | 0.42 s |
| commit-one | 0.80 s | 2.68 s |
| stage-all | 0.56 s | 2.13 s |
| unstage-all | 0.57 s | 1.96 s |
| commit-all | 0.18 s | 0.30 s |
| split | 0.35 s | 0.96 s |
| split-abort | 0.19 s | 0.35 s |
