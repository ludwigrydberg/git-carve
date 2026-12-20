# Contributing to git-carve

## Building and testing

The TUI tests need `tmux` and are skipped without it. The performance
test needs `perl` for its timing, and the test of the release check
`jq`. `make check`
runs the lint and analysis tools too, and fails when one of them is
missing, so that no check goes away unnoticed. They are `clang-format`
22, `shellcheck`, `codespell`, `lizard`, `cloc`, `clang-tidy`,
`cppcheck` and a gcc with `-fanalyzer` (Homebrew's `gcc-<version>` on
macOS). `pip install --user lizard==1.26.0 clang-tidy
'clang-format==22.*'` installs three of them, clang-format 22 next to
another version, which formats some lines differently. A run that
cannot have one names it in `CARVE_SKIP_TOOLS` (`clang-format
shellcheck codespell lizard cloc clang-tidy cppcheck gcc-analyzer
gcov`, and `kernel` for the KPIs on a kernel checkout in `make
torture`), as the CI jobs do that leave them to the job that runs them.

| Target | What it does |
|---|---|
| `make` | build `git-carve` (`make WERROR=0` if an unfamiliar compiler warns) |
| `make check` | unit, scenario, fuzz, TUI and performance tests side by side in a few minutes, then `make lint` and `make analyze` |
| `make torture` | `make check` with 25 times the fuzzing and every crash point, the TUI tests three more times, everything under the sanitizers, the KPIs against their baselines (`ACTIONS_KERNEL=<linux checkout>` for those on a kernel), and every commit since the last tag built (about an hour and a half) |
| `make check-linux`, `torture-linux` | `make check` or `make torture` in Linux containers (Docker) with gcc and clang, on Ubuntu 24.04 (git 2.43, where every change of the series goes through the rebase), Debian 13 (git 2.47, where squash and absorb still do) and Ubuntu 26.04 (git 2.53, where all go without), and `check-linux` again with the oldest git git carve takes, built from source (`tests/linux/run.sh -g`). CI runs the seven of `check-linux` as jobs of their own on every push, with the images from its cache and the base images from mirror.gcr.io before Docker Hub (`CARVE_DOCKER_MIRROR`, `CARVE_DOCKER_CACHE`) |
| `make check-fast` | only the tests a change can affect, from the map of `make testmap` (which tests ran which source files, as long as `make check`), with the unit tests, the static checks and the short interaction set for a change of the UI. In doubt (no map, a build file, a shared helper, a file the map does not know) it runs all of `make check`. `DRY=1` lists the tests and why, `BASE=<commit>` sets what the change is against. Under evaluation (1.6 B2): `make check` stays the check before a commit |
| `make check-commits` | every commit since the last tag (`BASE=<commit>`) built on its own, `UNIT=1` for its unit tests too, `CHECK=1` for `make check` on each, `FAST=1` for `make check-fast` on each and then `make check` with and without `SANITIZE=1` on the last |
| `make check-unit`, `check-scenario`, `check-fuzz`, `check-ui`, `check-perf` | one stage of the tests |
| `make check SANITIZE=1` | the same with AddressSanitizer and UBSan (macOS: `ASAN_OPTIONS=detect_leaks=0`) |
| `make fuzz`, `make fuzz-long` | longer fuzzing runs (`FUZZ_ITERS`, `FUZZ_SEED`, `FUZZ_SEEDS`) |
| `make install` / `make uninstall` | binary and man page under `PREFIX` (`DESTDIR` for packaging) |
| `make dist` | `git-carve-<version>.tar.gz` of the committed tree |
| `make format` | format the sources with `clang-format` of that version |
| `make lint` | the formatting, the comments and declaration order (`tools/style.pl`), `shellcheck`, `codespell`, and limits (`lizard`, `cloc`): per function a complexity of 40, 7 parameters and 100 lines of code, per module 600 lines of code, and no block of code that is the same in two places. `tools/*.allow` hold what is above them as it is, with its number. Every number may only go down: more fails, and less fails until the file follows |
| `make analyze` | `clang-tidy` with `.clang-tidy`, `cppcheck` and `gcc -fanalyzer` (checked false positives of gcc in `tools/analyzer.supp`) |
| `make sizes` | the lines of code of every module, biggest first (`cloc`) |
| `make coverage` | line and branch coverage of all test stages with gcov or llvm-cov, the total after each stage, annotated sources in `coverage/`, each file held to `tools/coverage.allow` (`COVERAGE_MIN=<percent>` fails under it, see [`docs/ROBUSTNESS.md`](docs/ROBUSTNESS.md)) |
| `make kpi` | the KPI suite on a huge change set, the median of three runs, with the time and git processes of each step against `tests/perf/kpi-full.txt` (see [`docs/KPI.md`](docs/KPI.md)) |
| `make kpi-save` | the same, saving the medians as the baseline |
| `make kpi-actions` | every action on a kernel checkout (`ACTIONS_KERNEL`), against its target in `tests/perf/targets.txt` and its time in `tests/perf/kernel-times.txt` (`ACTIONS_SAVE=1` saves them) |

## Layout

The modules form layers, and each layer is a folder of `src/`. A module
uses its own layer and the ones below it, and no two modules use each
other. A new module goes into the folder of its layer:

| Layer | Modules |
|---|---|
| base, `src/base/` | `util.c` (strbuf, memory), `spawn.c` (running processes), `git.c` (`struct repo`, asking git), `json.c` (the JSON of git-carve-serve), `gitver.c` (the git version), `config.c` (the configuration), `catfile.c` (objects through `cat-file --batch`), `revs.c` (commits, HEAD, the upstream) |
| reading git, `src/read/` | `diff.c` (the diff parser), `diffjson.c` (a diff's id and rows as JSON), `diffload.c` (diffs from git), `diffscan.c` (searching all diffs), `selection.c` (selections by line number), `linemap.c` (line mapping, word changes), `status.c` (git status) |
| one change, `src/change/` | `patch.c` (partial patches, stage/unstage, discard), `index.c` (editing the index), `rename.c`, `copies.c` (where a new file was copied from), `pathdiff.c` (a path's diff with its rename or copy), `snapshot.c` (a copy of the index, published when nobody wrote it meanwhile), `batch.c` (the lines of several files, all or none), `conflict.c`, `subst.c` (`:s`) |
| shared by operations, `src/shared/` | `opstate.c` (an operation's state and refs), `rebase.c` (rebases, the series), `cdiff.c` (a commit's diff), `message.c` (commit messages), `commit.c` (running `git commit`), `optable.c` (the table of operations) |
| operations, `src/ops/` | `split.c`, `series.c` (the state of fixup-to, defer and squash), `fixup.c` (fixup-to), `defer.c`, `squash.c`, `move.c` (any commit of the series), `undo.c`, `undo_entry.c` (an undo entry's message), `absorb.c`, `blame.c` (the commits lines come from, for absorb and the pickers), `gc.c`, `ops.c` (continue, abort), `worktree.c` (discard, remove, resolve, substitute as a split needs them), `ask.c` (the questions before an operation), `help.c` (the help of every action, for every frontend) |
| frontends | `src/ui/` (the TUI), `src/cli/` (`git-carve-cli`: the command table in `cli.c`, arguments in `args.c`, the commands in `cmds/`), `src/serve/` (`git-carve-serve` for editors: the loop and its table of operations in `serve.c`, the fields of requests in `fields.c`, the operations in `req_*.c`). No frontend uses another. *checked* |

The TUI has layers of its own, a folder each, lowest first. A module
uses its own layer and the ones below it, as in the core.

| Layer | Modules |
|---|---|
| `src/ui/base/` | `text.c` (text on the screen, colours), `paint.c` (colours of text windows), `keys.c` (bindings), `msg.c` (the status line's message), `input.c` (reading keys), `term.c` (the terminal), `global.c` (the one global, `struct ui`) |
| `src/ui/view/` | `state.c` (loading the status), `filestat.c` (the loaded status of the files), `items.c` (the rows of Files), `focus.c` (the active pane and the order of the panes), `dpload.c` (loading a diff pane), `dprows.c` (its rows), `conflictview.c`, `scan.c` (the untracked scan), `dcache.c` (diff cache), `sview.c` (the Series pane's commits) |
| `src/ui/draw/` | `draw.c` (the whole screen), `layout.c`, `frame.c` (header, frames, status line), `msgbox.c`, one file per pane |
| `src/ui/actions/` | what keys do, a file for each kind, `nav.c` (moving and scrolling), `overlay.c` (prompts and the list overlay), `help.c` |
| `src/ui/` | `ui.c` (the main loop), `act_table.c` (the action table), `main.c`, `vimlink.c` (`git carve install-vim`) |

The Vim plugin in `vim/` has layers too, in `vim/autoload/carve/`, and
a module imports only those below it (`tests/ui/vim-compile.sh` checks
it): `server.vim` (the only one that starts processes: the channel to
`git-carve-serve`), `model.vim` (the rows of the panes and the
selections, no buffers) and `keys.vim` (the key table), then `state.vim`
(the view's state, loaded through the server), `pane.vim` (the buffers
and what they show) and `edit.vim` (the inputs: edit buffers, the menu),
`view.vim` (the layout), and `actions.vim` (what keys do) on top, with
`vim/plugin/carve.vim` (the command). Lines go to the server with the id
of the diff they were chosen from, and an operation that rewrites a
commit is one request.

Each has a header with what it offers the others. `ui_int.h` holds the
shared types and `struct ui`. The loop gives the layers below it what
they call back as hooks in `struct ui` (`redraw`, `before_child`).

```
tests/          unit/ scenario/ fuzz/ ui/ perf/
docs/           git-carve.1 (man page), git-carve-cli.1, KPI.md,
                ROBUSTNESS.md, images/
```

## Code

- C (`-std=gnu11`) in Linux kernel style, with tabs, 80 columns as a soft
  limit, `snake_case` and early returns. The tree is formatted with
  clang-format (`.clang-format`, `make format`).
- Comments as in the kernel. One that spans lines opens with `/*` and
  closes with ` */` on lines of their own, and each line between starts
  with ` * `. No `//` comments, except the SPDX line at the top of a
  `.c`.
- Local declarations in reverse xmas tree order, longest line first. A
  declaration whose initializer uses a variable declared above it comes
  after that one. When the order needs it elsewhere, its initialization
  moves below the declarations.
- `make check` and `make lint` check all three with
  `tests/scenario/style.sh`. The clang-format part needs the version
  `.clang-format` names, which `tools/clang-format.sh` finds.
- Only POSIX APIs. No `/proc`, and no glibc-only functions without a
  fallback. It must build and pass `make check` on Linux and macOS, with
  gcc and clang, `-Wall -Wextra -Werror` and the further warnings the
  Makefile names.
- The only runtime dependency is ncursesw.
- git is always run as the `git` binary, never through a library. The
  user's configuration, hooks, filters and fsmonitor then apply. `src/base/spawn.c`
  owns all process spawning. Any git output that is parsed is made
  immune to user configuration (`push_diff_args()` in `src/base/git.c`),
  and `git apply` always gets `--whitespace=nowarn`.
- Core modules are plain functions over explicit structs, without global
  state. Only `src/ui/` keeps state.
- A function that returns a `char *` or fills a `struct strbuf` gives it
  to the caller, who frees it. A `const char *` stays owned by whoever
  returned it.
- Comment what the code cannot say, such as why, and what is not
  obvious. Write plain sentences. A function's comment sits at its definition, or in the header when the
  definition has none.

## Rules for new code

They keep the code base easy to change. Those marked *checked* fail
`make check` (`tests/scenario/structure.sh`, `tests/scenario/docs.sh`)
when broken. The others are for review. A change that breaks one says
why in its commit message.

Where code goes:

1. A module uses its own layer and lower ones, never a higher one, and
   modules do not use each other in a cycle. *checked*
2. The frontends ask the core. There are no git commands in `ui/`,
   `cli/` or `serve/`, except the TUI's two background runs. Reading
   something to show it gets a core function too, and every frontend
   sees the same.
   *checked*
3. A whole operation (check, change, roll back on failure) lives in the
   core, once. The frontends collect input and show results. The
   questions before an operation (`ops/ask.h`) and the help of the
   actions (`ops/help.c`) are the core's too, and the Vim plugin gets
   them from git-carve-serve. *checked*
4. Only `spawn.c` starts processes. *checked*

Sharing instead of copying:

5. Before writing a helper, look for one. The second copy of an idea
   moves to the lowest layer both users may call. No two files have a
   static function of the same name. *checked*
6. Options that make git's output parseable come from `git.h`
   (`GIT_PLAIN`, `GIT_APPLY_PLAIN`, `push_diff_args()`). *checked*
7. One text, one place. A message or argument used twice is a
   `#define` in the module that owns it. *checked*
8. A test helper used by two tests lives in `tests/lib.sh` or
   `tests/lib-tmux.sh`. *checked*

Size and visibility:

9. Functions stay under 60 lines where they can, never over 150. A
   switch over actions or commands is a table of small functions.
   *checked* (150)
10. A module does one job. From about 400 to 600 lines of code (`make
    sizes`) look at whether it does more than one, and split it by what
    it does. A module that stays bigger says in its header comment why
    it is one job. There is no hard limit, since cutting one job apart
    only moves its parts behind a header.
11. A header declares what other files use. Everything else is
    `static`. *checked*

State:

12. No mutable global state outside `src/ui/`. *checked*
13. A module keeps its cache in a struct of its own, declared in its
    `.c`, behind a pointer in `struct repo`. The module frees it through
    `repo_on_release()`, and `git.c` does not call up.
14. New TUI state goes into a group of `struct ui` (`ui.msg`,
    `ui.lay`, `ui.cfg`, `ui.sv`), or stays `static` in its file.

A new operation:

15. If it changes the index, HEAD, refs or the work tree, it is in the
    operation table (`src/shared/optable.c`) that the CLI, the TUI and
    undo share. One that changes the work tree saves its files first.
16. Every TUI action has a function in `action_fn` (*checked*), a CLI
    command, a scenario test through the CLI (*checked* for every
    operation in `src/shared/optable.c`), a tmux test of its key and,
    if it can change the repository, a row of the UI test matrix
    `tests/ui/matrix.txt` that names that test (*checked*), a
    step in `tests/perf/actions.sh` with its counts in
    `tests/perf/actions.txt` (*checked* for every request of
    git-carve-serve), a budget line in `tests/perf/spawns.sh` for its
    key if it runs git, and its
    documentation in the README, the man page and the `?` help
    (*checked* for every key and option in the man page).
17. A refusal says "reason; what to do" in the user's terms, one "; "
    at most, lower case, no full stop, with keys as `{action}`. The TUI
    shows it in a box with the second part on its own lines. A failure
    from git keeps git's output with `repo_err_detail()`. *checked*
18. Count the git processes (below). Anything on a performance path is
    measured with `make kpi` before and after. A baseline (`kpi-*.txt`,
    `kernel-times.txt`, `instructions.txt`) changes only in a commit
    that says why: a step got faster, or the reason it is slower.
    `make torture` fails a step that slipped.

Removing:

19. A dropped feature goes everywhere in the same series, from code and
    fields to keys, options, tests and docs. What it left in users' repositories
    is for `gc.c` alone. *checked* for the names of dropped features.
20. A comment describes the code below it. When the code moves or
    changes, the comment follows.

Newer git:

21. A feature of a git newer than the minimum goes through the table of
    `src/base/gitver.c`: its row has the first version that has it as
    git carve needs it, measured, and why, and the code asks
    `git_can()`. No code compares the version itself (`git_at_least()`
    is static there, *checked* by the compiler). Its fallback is tested
    with the flag `no-cap-<name>` (make torture runs every test so), and
    the Linux matrix has a git on each side of the boundary.

Input from outside:

22. Settings, keys, selections, command arguments, editor requests and
    files read back are input. Numbers go through `parse_int`,
    `parse_long` or `repo_config_range`, which refuse signs where none
    belong, spaces, junk after the number and overflow. A number
    setting has a range: outside it, or no number at all, it gets one
    warning and its default. *checked* (no `strtol`, `atoi` or `sscanf`
    outside the files that read git's output or our own files)
23. Every parser of input has tests of its edges: empty, zero,
    negative, the largest value, one past it, overflow, junk after,
    invalid UTF-8. `tests/unit/test_parsefuzz.c` feeds the diff
    parser, the editor protocol and the config values random input; a
    new parser joins it.

Interrupted operations:

24. Every command that changes the repository (the index, the work
    tree, a commit, a ref or the state of an operation) is an
    operation of `tests/lib-ops.sh`, and so runs interrupted at each git
    it starts. `crash.sh` kills git carve before that git, while it
    runs and between its own steps, and takes git away from there on
    (a disk that goes). `rollback.sh` makes that git fail, killed by a
    signal, and done but failed (its work done, its output cut short,
    exit 1). Afterwards the repository is as before or as done, or
    abort brings it back, and no work is lost. *checked* (every command
    of the CLI is in `tests/lib-ops.sh`, on the read-only list of
    `structure.sh` or in `tools/interrupt.allow` with the reason, in
    one of them only, so a new command always needs that decision)
25. Never trust that a git which failed changed nothing. A git killed
    right after its work reports failure with the work done: read
    back what matters before rolling back (`ref_is`,
    `git_ref_delete`), and remove the record of an operation only after
    what it records is undone.

## A budget of git processes

A git process costs about 14 ms to start on macOS, and one that reads
the index or the work tree tens to hundreds of ms on a kernel tree.

- A command or a TUI key spawns a bounded number of git processes that
  never grows with the number of files, commits, hunks or refs involved.
  Batch (one git for many paths, `cat-file --batch`, `for-each-ref`,
  `update-ref --stdin`) instead of running one git per item.
- Never ask git twice for what cannot have changed during the operation
  (configuration, `--git-path`, HEAD while only the index changes).
- `tests/perf/actions.txt` holds, for every action, its gits, its reads
  of the whole index and its scans of the work tree, exactly, and how
  they grow with the commits an operation replays. `tests/perf/actions.sh`
  fails when a count changes, depends on the size of the tree, or when
  the gits grow with the commits. More than five gits needs a reason in
  that file, and a change that raises a count says why in its commit.
  `tests/perf/spawns.sh` holds the budgets of the TUI's keys.
- `make profile STEP=<step>` prints the gits of one step with their
  times, and the wall, CPU and git CPU time of every step.
  `make kpi-insn` counts the instructions of git carve in every step
  against `tests/perf/instructions.txt`, the counts of the CI job, which
  runs `tests/linux/run.sh -i ubuntu:24.04 -c gcc kpi-insn` on x86_64.
  The same container on an arm64 Mac counts about 9 % fewer. A step more
  than 3 % over it fails, and a change that raises one says why in its
  commit.
  `GIT_CARVE_TRACE=<file>` logs every git process run and every action.

## Other writers of the repository

git carve is not alone in a repository: the TUI, the CLI and a
git-carve-serve for every editor, other git commands (a shell, an IDE,
a hook) and programs that save files may all write while an operation
runs. git has no transaction across commands, so an operation of several
gits must hold these guarantees itself. `docs/ROBUSTNESS.md` gives the
same promises for users, with the tests behind them. A change to a rule
or a test here changes it too.

1. One operation of git carve runs at a time. Every operation that
   changes the repository holds the lock (`base/carvelock.c`), taken in
   `undo_run` for the CLI and git-carve-serve and in `handle_action` for
   the TUI. Another git carve is refused while it is held, never kept
   waiting.
2. The index changes in one git command, which git itself makes all or
   nothing, or through a transaction (`change/txn.c`). The steps of a
   transaction run on a private copy, which becomes the index only when
   the index is still what the copy was made from. What another git
   wrote meanwhile is never overwritten. The operation is refused
   instead. Line staging of more than one git (a rename's move or a new
   file first), discard of lines, fixup-to and absorb of lines and undo
   run in transactions, in the TUI, the CLI and git-carve-serve alike.
3. A failure leaves no trace. The copy is thrown away, and a work-tree
   file goes back only while it holds what the operation wrote.
   Taking back a published transaction (`txn_revert`) goes path by path
   and leaves a path that another git changed.
4. A work-tree file is written only while it is still the very file that
   was saved (the same bytes, and its change time and inode, so that a
   write and a write back show too). A whole file git checks out to a
   file of its own, and a rename puts it in place, so what was written is
   known without reading it. Lines git apply writes in place, and they are
   read back once, for the put back, the split's target and the undo
   entry. A save in the instant between the last check and the write, or
   between git apply and that read, is the one race accepted: POSIX has
   no compare and swap of a file, and git has the same window.
5. An undo entry holds the operation's own states, from its transaction
   and the files it wrote, not the repository as it is afterwards. Undo runs its check and its
   index on a transaction, writes each file only while it is as the
   entry left it, and moves HEAD (and drops the entry) last, only from
   the HEAD it checked. It refuses when the repository moved on, puts
   back what it did when a step fails, and never takes back what another
   git did.
6. An operation that rewrites history (fixup-to, also into HEAD or the
   commit below a split, move, defer, squash, split of an older commit)
   checks before it starts that the commit asked for, HEAD and the
   recorded base of a split still match, and names its last point of
   refusal before it saves the work tree and starts the rebase or the
   amend. Past that point its own abort takes it back. Once a history
   rewrite has begun, another git that moves HEAD or a ref is not
   supported: when git carve sees such a change and cannot show that the
   tip is its own, it stops and says where HEAD is, and does not rewind
   it.
7. An amend of HEAD is git commit --amend on a copy of the index, so its
   hooks, signing, notes and message encoding are git's. That also means
   git's own side effects of it (notes rewritten by notes.rewriteRef, the
   post-rewrite hook, a removed SQUASH_MSG) can happen before git carve
   finds that another git changed the index meanwhile and refuses to
   publish it.

These rules hold against the writers of a normal workflow: another git
carve (the TUI, the CLI, an editor's git-carve-serve), another git
command (a shell, an IDE, fugitive), a program that saves files (an
editor, a formatter) and the ordinary use of git's hooks (one that
checks, formats or stages what a commit takes). A report of a break
names that writer and what a user loses or gets wrong. Out of scope, and
no reason to add a special case:

- changing the permissions of `.git` or of git's own files while git
  carve runs, or a file system that fails partway (full, read only);
- hooks that react to git carve's own refs or state files
  (`refs/worktree/carve/*`, `$GIT_DIR/carve/`), or that change the index
  or HEAD from a hook git carve's internal gits run;
- another git moving HEAD or a ref during a history rewrite (rule 6),
  and the side effects of git's own amend (rule 7);
- the instant between the last check of a file and its write (rule 4).

Where one of these leads to a wrong result, git carve should at least
refuse or record no undo entry rather than claim what it did not do, but
a fix for it must not make the code for the normal case harder to read.

A test of a race stops git carve at a named point (`test_point`, and
`pause_at` / `pause_reached` / `pause_release` in `tests/lib.sh`) and
runs the other writer there. No sleeps. Every such point is also a
place to kill git carve (`GIT_CARVE_KILL_AT`, `src/base/testpoint.h`),
which the crash test uses for the crashes between its own steps.

## Tests

`make check` must pass before every commit, also with `make check
SANITIZE=1`. It runs every test side by side in one run
(`tests/run.sh`), the slowest of the last run first (`tests/.times`),
and long tests in parts (`<test>@<k>/<n>`, the test reads
`TEST_SHARD`). A test still running after an hour (two under
`make torture`, `CARVE_TEST_TIMEOUT` in seconds) fails, with its
processes and those of its tmux servers listed in its log, and the run
goes on. It runs 200 fuzz iterations, 8 random crashes, the kills
before each git and at each test point. `make torture` runs 5,000, 200
and the kills while a git runs too. Run it whenever a change needs more than `make
check`. CI runs it on `release-*` branches and once a week, in three
parts on runners of their own (`TORTURE_STEPS` names the steps of
`tests/torture.sh`: the tests and the rest, the sanitizers, the TUI tests
again), also with clang in the Linux images, and it must pass before a
release is tagged. Each step gives its time. On the Mac with
`ACTIONS_KERNEL` it records the result of the KPIs on the kernel as a
local note of the commit (`refs/notes/carve-kpi`), and
`tools/release-ready.sh <commit>` then says whether the commit may be
tagged: every job of `tools/release-jobs.txt` passed for that commit in
its last attempt, and the note says the KPIs passed. It fails on
anything missing, skipped, pending or cancelled, a failed rerun and a
result of another commit. Never run two full runs at once: each starts
one test per CPU.

- `tests/unit/` has the C unit tests, with golden files for the diff
  parser and tables for partial patches.
- `tests/scenario/` has one POSIX `sh` script per workflow. Each drives
  `git-carve-cli` in isolated repositories with their own `HOME`. A
  subset runs again under hostile git configuration.
- `tests/fuzz/` checks invariants on random input with a fixed seed
  (`FUZZ_SEED`, `FUZZ_ITERS`). `tests/fuzz/reshape.c` runs each change
  of the series twice, without a rebase and through it, and both must
  end alike. Which way runs depends on the git, so the tests run with
  an old git and a new one (`make check-linux`).
- `tests/ui/` drives the real TUI in tmux with `send-keys` and
  `capture-pane`. It is skipped without tmux. A test waits for what it
  checks, never for a fixed time. To count what keys cause, the TUI
  writes when it is idle to `GIT_CARVE_IDLE`, and `step_keys` in
  `tests/lib-tmux.sh` waits for that, so the counts are the same on
  every machine. `tests/ui/matrix.txt` is the UI test matrix: for each
  key that can change the repository, where it is pressed and on what,
  the git state, the screen, the operation, its undo and the test, which
  names the row (`# matrix: M12`). `tests/scenario/ui-matrix.sh` finds
  the changing keys in `src/ui/act_table.c` and fails one without a row.
- `tests/perf/` has a generated 50,000-file tree and the process budgets.
- `tests/scenario/rollback.sh` makes every git process of an operation
  fail in turn. The repository must be as it was, or `abort` must
  bring it back, or the operation must be done.
  `tests/scenario/rollback-fail.sh` makes the rollback itself fail. The
  state must stay, and `abort` must then bring everything back.
- `tests/scenario/crash.sh` kills git carve at every git process of an
  operation, before that git runs and while it runs on by itself, and
  then starts it again. The repository must be as before or as done,
  after `abort` and the cleanup a fresh start offers. `CRASH_SEED` and
  `CRASH_ITERS` add random operations, points and signals.

The fuzz and scenario tests check these invariants by name:

| | Invariant |
|---|---|
| I1 | staging a selection and unstaging it again leaves the index blob as it was |
| I2 | staging every line equals `git add` (the same blob) |
| I3 | the staged blob equals an in-memory model of the selected changes |
| I4 | the unselected changes stay in `git diff` |
| I5 | staging, unstaging and editing the index never touch the work tree |
| I6 | a finished split has the tree of the commit split |
| I7 | after a split, defer or fixup of an older commit, every later commit keeps its tree (split, defer) or gets the expected one (fixup) |
| I8 | aborting a split restores HEAD, the index and the work tree exactly |
| I9 | undoing staging steps one by one restores each earlier index |
| I10 | drop, a move, squash, squash into and absorb without a rebase end exactly as through the rebase (the same commits, index and files), or the rebase refuses a move into a newer commit that they can do |
| I11 | a drop takes exactly the selected lines out of the commit, as the model takes them out of its file |
| I12 | a move, squash and squash into keep the tip's tree and the commits below, and a new commit after a newer one has its tree |
| I13 | absorb leaves the work tree as it was and nothing staged |
| I14 | an operation stopped on a conflict and aborted leaves HEAD, the index and the work tree exactly as before |

Shell tests use only tools present on stock macOS and Debian. That
rules out `sed -i`, `readlink -f`, `sha256sum` (use `git hash-object`)
and GNU-only flags. Tests never touch your own git configuration.

Never weaken or delete a test to make it pass. Fix the code. If the
test is wrong, fix the test in its own commit and say why.

## Commits

One logical change per commit, with a kernel-style message of
`subsystem: short imperative summary` and a body. The subsystems are
`base`, `diff`, `patch`, `index`, `split`, `series`, `cli`, `ui`,
`undo`, `absorb`, `rename`, `tests`, `build`, `docs`. `make check` passes
for every commit.

The summary describes what the change does, in the imperative mood, as
in `ui: frame every pane`. It is not an order to the code. The body
starts with the change itself, in the imperative mood and active voice,
as in `Move user_key and the idle notes from ui.c to input.c.` Then it
adds short context where that helps, such as what the change fixes.
Keep both short, in plain sentences without `,` `'` `;` or `:` (the
colon after the subsystem aside). `make check-commits` checks the form of the
subject and the punctuation of every commit since the last tag.

Documentation moves with the code. A change updates `README.md`, the
man page (`docs/git-carve.1`) where they describe it.
These describe the TUI only. The commands of `git-carve-cli` are an
internal interface for the tests, documented in its `help` and in
`docs/git-carve-cli.1`. `tests/scenario/docs.sh` checks that every key
and configuration option is documented and that the user documentation
does not describe the CLI.
