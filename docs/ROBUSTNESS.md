# Robustness

git-carve rewrites your index, your commits and sometimes your work
tree. A tool like that is only worth using if you can trust it with
work that is not saved anywhere else. This document says what git-carve
promises, how it keeps those promises, and how the tests try to break
them.

The question behind all of it: what must never go wrong, whatever you
or the rest of your system do while git-carve runs?

## The promises

1. **Your work is never lost.** Lines you have not committed stay in
   the index or the work tree. Lines git-carve takes out of the work
   tree (a discard, a drop) are saved first, so `u` brings them back.
2. **A rewrite gives the result it claims, or none.** Changing an older
   commit moves lines between commits without changing what the series
   adds up to, unless you asked for that (a drop, an edit). git-carve
   checks the trees after a rewrite. When a check fails it puts
   everything back and says so. After a conflict you resolved by hand
   it stops instead, names the files that differ, and keeps the result
   only when you say so: y at the question of the TUI and of Vim,
   `continue --keep` in the CLI. Continuing again only checks again.
   Where the tree it should make cannot be known (a later commit
   changed the moved lines themselves), it stops as well: a result
   nobody checked is never taken without you.

   One limit: for a move out, a drop or an edit whose lines a later
   commit moved around, git-carve finds the tree from the lines
   themselves, and only where they occur once, both in the commit and
   at the tip of the series. git keeps no identity of lines, so a later
   commit that deletes those lines and adds the same lines elsewhere
   makes the lines elsewhere count as the ones meant. A resolution that
   keeps them is then stopped, and one that removes them goes through.
3. **An operation finishes, is taken back, or stays in progress where
   you can see it.** There is no fourth state. An interrupted operation
   (a crash, a kill, a closed terminal) is found the next
   time git-carve starts, and `X` (or `git-carve-cli abort`) brings the
   repository back to where it was.
4. **Everything can be undone.** Every action that changes the index,
   HEAD or a ref records an undo entry. Undo restores the states the
   action left, and refuses when someone else has changed them since,
   instead of throwing their work away.
5. **Other writers are respected.** git-carve never overwrites what
   another program wrote to the index or a file while it was working. It
   refuses instead.
6. **Your git config cannot change the result.** A diff prefix, a
   colour setting, an external diff or `apply.whitespace=fix` in your
   config never changes what gets staged or committed. Line-end
   conversion (`core.autocrlf`) applies as it does for `git add`:
   staging every line gives the blob `git add` gives. Your hooks, signing and fsmonitor are still used, because
   git-carve runs the real git binary.

## How git-carve keeps them

**Exact git.** Every change goes through the git binary, never a
reimplementation. Every git whose output git-carve reads runs with
options that pin its format (`core.quotePath=false`, fixed `a/` and `b/`
prefixes, `--no-color`, `--no-ext-diff`, `--no-textconv`), and every
patch is applied with `--whitespace=nowarn`, so the bytes staged are the
bytes selected.

**Line staging builds its own patches.** A selection of lines becomes a
patch where the lines not selected keep the side they are on. git-carve
writes the hunk headers itself and lets git count them again
(`--recount`). A missing newline at the end of a file is handled on
both sides.

**One operation at a time.** Every action that changes the repository
holds a lock. A second git-carve (another TUI, the Vim plugin, the CLI)
is told what the first one is doing and refused, never left waiting.

**Transactions for the index.** A change of the index that needs more
than one git runs on a private copy of the index. The copy becomes the
index only if the index is still what the copy was made from. If
another git wrote to it meanwhile, nothing is published and the action
is refused. A failure throws the copy away.

**Files are written only while they are as saved.** A work-tree file is
written only when it still has the bytes, the inode and the change time
git-carve saw, so an editor that saves in the middle is noticed. Whole
files are written to a new file and renamed into place.

**State on disk, not in memory.** An operation of several steps writes
its state to `$GIT_DIR/carve/` and to refs under `refs/worktree/carve/`
before each step. The original commit, the saved work tree and the
undo history are refs, so they survive a crash, a restart and
`git gc --prune=now`. A file marked intent-to-add (`Space` on a new
file) is saved whole and marked again when the files are put back.

**Tree checks.** A finished split must have the tree of the commit it
split. After a split, defer or move of an older commit every later
commit must keep its tree, or get exactly the expected one. A drop
must leave something of its commit. The checks run after the rewrite.
A failed check rolls the whole operation back. After a split or defer
of an older commit, whose replay runs last, the operation stays in
progress until its check passes: abort goes back to the series before
it, and only an explicit keep (y at the question of finish) takes a
result that differs. A replay git could not check is checked again at
the next finish, never kept unchecked.

**Moves without the work tree.** With git 2.44 or newer a drop, a move
out of a commit, a move into another commit and an edit of a commit's
lines are made on trees: the commit gets its new tree from objects,
`git replay` makes the commits after it, and only the files of the move
are written, the only ones that differ between the old tip and the new
one. Your other changes are not touched at all. Its tree check runs
before the branch moves, so a failed check changes nothing. Where it
cannot do exactly what the rebase does (a conflict, a commit left empty,
a file of yours in the way, signed commits, a `post-rewrite` hook or
`notes.rewriteRef`, which only the rebase serves) the rebase does it.
Squash, squash into, absorb and a fixup-to into several commits run the
steps of the rebase on trees with git 2.49 or newer, where `git
merge-tree --stdin` answers each merge at once. With an older git they
go through the rebase.
`tests/scenario/move-fast.sh` checks that both make the same commits,
ids included.

A new message for an older commit goes the same way, and touches no
file at all: the commit is written again with its tree and the new
message, cleaned up and signed off as `git commit` does it, and `git
replay` makes the commits after it. The editor opens on
`COMMIT_EDITMSG` when no message is given. Where `git commit` would do
more (a pre-commit, prepare-commit-msg, commit-msg or post-commit hook,
`commit.cleanup`, `i18n.commitEncoding`, a comment character of its
own choice) the rebase does it. `tests/scenario/reword-fast.sh` checks
the same ids.

fixup-to into an older commit goes that way too and touches neither the
index nor a file: the commit is written again with the staged change,
`git replay` makes the commits after it, and the series must then end
in the tree of your index, which it already is. A conflict falls back
to the rebase as for a move. absorb, which moves changes into several
commits at once, runs the steps of the rebase on trees as squash does.
`tests/scenario/fixup-fast.sh` checks the same ids for both.

Lines into a new commit, and a defer, touch no file either. Into a new
commit after an older one, that commit gets the lines on its tree.
After the commit itself or a newer one, the commit loses them and the
new commit gets back the tree the newer one had, so every commit above
keeps its tree. The message is made as `git commit` makes it, with the
same template in the editor, which opens only once the commits are made
and checked, so it never opens for a move the rebase then does. A defer
needs no clean work tree this way. `tests/scenario/move-fast.sh` checks
the same ids for both.

squash and squash into touch no file either. They run the rebase's
steps on trees: one `git merge-tree` for every merge and one `git
fast-import` for every commit, so their cost does not grow with the work
tree. A fixup keeps the message of its commit as the rebase does, an
amend! or a message of yours is cleaned up as `git commit -F` does it.
A squash! commit, which opens the editor, a conflict, or a commit made
empty go to the rebase. `tests/scenario/squash-fast.sh` checks the same
ids.

**A last point of refusal.** Before an operation saves the work tree
and starts to rewrite, it checks everything that could make it refuse:
the commit still exists and is in the series, HEAD has not moved, a
split's base is still the same. Past that point its own abort can take
it back.

## What is out of scope

These rules hold against the writers of a normal workflow: another
git-carve, another git command (a shell, an IDE, fugitive), a program
that saves files, and hooks that check, format or stage what a commit
takes. They do not cover:

- changing the permissions of `.git` while git-carve runs, or a file
  system that fails part way through a write;
- hooks that react to git-carve's own refs and state files;
- another git that moves HEAD or a branch in the middle of a history
  rewrite (git-carve then stops and says where HEAD is, and does not
  rewind it);
- the instant between the last check of a file and its write, which no
  POSIX program can close and which git has too.

In those cases git-carve tries to refuse, or to record no undo entry,
rather than claim something it did not do.

## How it is tested

`make check` runs all of this on every commit, on Linux and macOS, also
under AddressSanitizer and UBSan. `make torture` runs it all at a much
larger scale (below). Every test runs in its own repository with its own
`HOME`, so it never sees your git config.

### Invariants

The fuzzer generates random files, random edits (including line ends
and missing final newlines) and random selections, and checks each
step against a real git repository. The scenario tests check the same
invariants by name.

| | Invariant |
|---|---|
| I1 | staging a selection and unstaging it again leaves the index blob as it was |
| I2 | staging every line equals `git add` (the same blob) |
| I3 | the staged blob equals an independent model of the selected changes, built without a diff or a patch |
| I4 | the changes not selected stay in `git diff` |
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

### Failure of every git

`tests/scenario/rollback.sh` runs each operation once for every git
process it starts, and makes that one process fail, in three ways: it
fails before doing anything, it is killed by a signal, or it does its
work and then fails with its output cut short. The last is the hard
one, as git-carve must not trust that a git which failed changed
nothing. Afterwards the repository must be exactly as before (HEAD,
index, work tree, no state left), or the operation must be done, or it
must be in progress and abort must bring everything back. `rollback-fail.sh` then makes the
rollback itself fail: the state must stay where git-carve can find it,
and abort must still bring everything back.

### Crashes

`tests/scenario/crash.sh` kills git-carve in the middle of every
command that changes the repository, the same operations as the
failure test above (`tests/lib-ops.sh`): every command of the CLI is
either one of them, or only reads, or has a written reason, and `make
check` fails on a command that is none of these. It kills git-carve

- just before each git it starts;
- while each git runs on by itself, with git-carve already gone;
- at each named point between its own steps, such as a state file
  written, half of the state removed, or an index copy put in place;

and it takes git away from each git on, as a shared disk that goes
does, where git-carve must say so instead of something misleading.

Then git-carve starts again. The repository must be as it was or as
done, after abort and the clean-up a fresh start offers. The check
covers files git does not track too (untracked, ignored, inside
untracked directories, symlinks), and the operations that accept
staged changes run with an unrelated one, which must stay. Random runs
pick an operation, a point and a signal, in chains of operations.

### Other writers

A race test stops git-carve at a named point, runs the other writer
there (another git, an editor's save, a second git-carve), and lets it
go on. There are no sleeps in the tests, so a race test does the same
thing on every run and every machine.

### Hostile configuration

A set of scenario tests runs again with `diff.noprefix`,
`diff.mnemonicPrefix`, `color.ui=always`, `apply.whitespace=fix`,
`core.autocrlf=input`, `diff.external` and `core.quotePath=true` in the
user's config. The results must be the same.

### Every git from 2.26 on

Where a newer git does something better, git carve uses it and keeps a
way for an older one (the table of `src/base/gitver.c`, which `git carve
--version` shows). `make check` runs in CI with the gits of Ubuntu 24.04,
Debian 13 and Ubuntu 26.04, and before every push with the oldest git
git carve takes, 2.26, built from source. Every week CI builds the newest
release of git and its master too. `make torture` runs every test with
each feature of a newer git switched off, so that the ways of an older
one run with the newest too.

### The real terminal

The TUI tests drive the real program in tmux and check the screen and
the repository: every key, a monochrome terminal, an 80x24 terminal,
resizing down to too small and back, `Ctrl-Z` and `fg`, and a refused
operation or a failing hook. The Vim plugin has its own tests in a real Vim.

### make torture

Before every release, and once a week in CI, `make torture` runs the
fuzzer 25 times longer (5,000 iterations), 200 random crashes with all
three kinds of kill, the TUI tests several times over to find tests
that fail only sometimes, all of it again under the sanitizers, and a
build of every commit since the last release.

### Coverage

`make coverage` builds git-carve with coverage counters and runs every
stage of `make check` on it. The scenario, fuzz and TUI tests run the
real programs against a real git, and every process that ends counts,
so the error paths that the failure test above reaches count as
covered: no git output is recorded or faked. A process killed with
SIGKILL writes no counts, so the crashes themselves do not, though
the recovery after them does. The totals after each stage, on macOS
with its git:

| after | lines | branches | what the stage adds |
|---|---|---|---|
| unit tests | 14.9% | 13.8% | the parsers, the patch builder, the key map, in-process |
| + scenario | 64.1% | 51.6% | the CLI and serve on real repositories, every git failing and crashing |
| + fuzz | 64.3% | 52.1% | random edits and selections (the same code, many more inputs) |
| + ui | 91.4% | 78.3% | the TUI in tmux, every key |
| + perf | 91.5% | 78.6% | the process budgets and the KPI suite |
| total | 91.5% of 27,355 | 78.6% of 18,448 | |

`tools/coverage.allow` holds the lines covered of each file, and no
file may fall below its number.

## Known gaps

None at the moment.

## Reporting a break

If you find a way to lose work or to get a result git-carve did not
claim, please open an issue. Say which program wrote to the repository
besides git-carve, what you did, and what you lost or got wrong.
