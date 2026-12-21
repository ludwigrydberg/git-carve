# git-carve

**Turn messy Git changes into clean, reviewable patch series.**

Reviewers want a series where every commit does one thing. Your work
rarely starts out that way: a fix and a cleanup in the same hunk, a
review comment that belongs in patch 2 of 5, a commit that does two
things at once. git-carve is a terminal UI that turns that into the
series you want to send. Stage single lines, split commits, and move a
change into the commit it belongs in anywhere in the branch, with the
whole series in view. Every step can be undone, and every rewrite is
checked before it counts. It is made for kernel-sized trees, over ssh
and in tmux, and the same view runs inside Vim 9 ([In Vim](#in-vim)).

![git carve showing the file list, commit message and diff for a driver change](docs/images/screenshot.png)

## What it is for

**A hunk mixes a fix and a cleanup.** Stage the fix line by line and
commit it. Then commit the cleanup.

**A reviewer wants a change in patch 2 of 5.** Make the change and press
`t` to move it into patch 2. Or press `f` for a `fixup!` commit and
squash all fixups with `S` before you send the next version.

**A commit does two things.** Press `s` and commit the pieces one at a
time. The split only finishes when the pieces add up to the original.

**You don't remember which commit a fix belongs in.** `ga` proposes the
commit that last touched the lines. You review the plan before anything
is rewritten.

**You got it wrong.** Press `u`. Every action that changes the index or
HEAD can be undone. That includes commits and splits and squashes.
Undoing a commit stages its changes again. Discarded lines are saved
first so `u` brings them back. A finished split or move is one undo
step. While it is in progress you can step back inside it or give it up
with `X`. The history is kept as refs so it survives a restart and
`git gc`.

Commit messages start with the subsystem prefix from the history of the
files. `Ctrl-S` toggles sign-off. A split keeps the Gerrit `Change-Id` in
one of its commits.

git-carve runs git with your config and hooks. After a rewrite it checks
the resulting trees and puts everything back if a check fails. A crash
in the middle of an operation leaves nothing you cannot get back
([Robustness](docs/ROBUSTNESS.md)).

## See it work

![Staging one fix out of a hunk, writing its message, committing it, and moving another into an older commit](docs/images/demo.gif)

*One fix is staged out of a hunk, its message written in the message
pane and committed. Another moves into an older commit. `J` and `K`
browse the result.*

## How git-carve compares to other Git frontends

git-carve only edits and reviews patch series. It is not a full Git
client and Tig or Lazygit suit that better. Tig is a terminal Git
browser with line by line staging. Lazygit is a broader client that can
also stage lines and move changes between commits with custom patches.
([Tig](https://jonas.github.io/tig/) ·
[Lazygit](https://github.com/jesseduffield/lazygit))

## Install

With Homebrew, on macOS or Linux:

```sh
brew install ludwigrydberg/tap/git-carve
git carve install-vim      # only for the Vim plugin
```

`brew upgrade` then updates git carve and the Vim plugin together.

From source, you need git 2.26 or newer, a C compiler, `make`,
`pkg-config` and ncursesw. With git 2.44 or newer, dropping lines and
moving them between commits leave your work tree alone and are faster
on big trees.

```sh
git clone https://github.com/ludwigrydberg/git-carve.git
cd git-carve
make
make install PREFIX="$HOME/.local"
```

With `$HOME/.local/bin` in your `PATH`, `git carve` works, and
`git carve --help` opens the man page.

For Vim 9, from the same checkout:

```sh
make install-vim
```

That installs the plugin with its own server into
`~/.vim/pack/git-carve/start/carve`. `git pull && make install-vim`
updates it. See [In Vim](#in-vim) for plugin managers and the rest.

| Platform | Packages |
|---|---|
| Debian, Ubuntu | `build-essential pkg-config libncurses-dev` |
| Fedora | `gcc make pkgconf-pkg-config ncurses-devel` |
| Arch Linux | `base-devel ncurses` |
| macOS | `brew install ncurses pkgconf`, then `export PKG_CONFIG_PATH="$(brew --prefix ncurses)/lib/pkgconfig"` |

## Quick start

Run `git carve` in a repository with unstaged changes. It opens in the
**Series** pane and shows the diff of your changes. In a clean tree it
shows the last commit instead. `Tab` moves on to Message, the diff and
Files, and back to Series. The active pane has a heavy frame, and its
top line names the pane `Tab` goes to next. In the diff, put the
cursor on a changed line and press `Space` to stage it. For a replacement, press `gm` to
mark both the old and new lines before pressing `Space`. The bottom
line shows the keys that act where you are, `gm` among them in the
diff. Select the
file under **Staged** to check the result, then press `c` to commit.

The Message pane above the diff is a small preview of the message, the
same size for every commit, so the diff stays put as you browse with
`J` and `K`. Press `2` to read the whole message, `o` for the whole
screen, and `3` to go back to the same lines of the diff.

| Key | Action |
|---|---|
| `Tab` | next pane |
| `1` `2` `3` `4` | the Series, Message, diff or Files pane (the number shows in each frame), `` ` `` the pane before |
| `j` `k` | move |
| `Space` | stage the line, or unstage it on a staged file |
| `v` | select a range |
| `gm` | mark both sides of a replacement |
| `e` | open the file in your editor at the line |
| `E` | open the whole work-tree file, a commit's line followed to the work tree; in Series one of the commit's files |
| `c` | commit (with the message pane's message, if you wrote one) |
| `gc` | show or hide the message pane |
| `J` `K` | browse the commits of your branch |
| `f` | make a fixup! commit for an older commit |
| `t` | move the lines into another commit now |
| `s` | split a commit |
| `u` | undo |
| `?` | the keys of this pane, `?` again for all keys |

The diff pane shows the unstaged changes of a file in Unstaged and the
staged changes of a file in Staged. Space moves a line from one to the
other.

The **Series** pane shows your commits since the upstream branch, down
to the newest published commit at most. git carve never rewrites
published history: every commit reachable from a tag or a
remote-tracking branch, unless its only remote branches match
`carve.rewritableRemote`. Tags and every remote's default branch always
count, so a branch you started from a release tag ends at the tag. To
rewrite a branch you pushed for CI, name it, for example
`git config carve.rewritableRemote 'origin/ci/*'`. Every rewrite of
commits below HEAD asks first, saying how many commits get new ids, and
so does a sign-off or trailer on HEAD, naming only the commits that lack
it. An amend asks only when such a CI
branch has HEAD. When something else moved HEAD while a question was
open, the yes does nothing. Every question before a rewrite or a loss
of work opens in one framed dialog, in the TUI and in Vim, with its
answer keys at its foot: only `y` or `Y` says yes. `n`, `Esc` and
`Enter` say no, the movement keys scroll a long preview, and other keys
wait. **Enter no longer approves a preview**, as it did in gp, gR,
absorb and the trailer questions before 1.6: press `y`.
A `!` marks a commit without your Signed-off-by (when the others have
it) or with a broken trailer block, and the status line says what is
wrong. To choose a base for a session, run `git carve origin/main..`
with the appropriate ref.

## More keys

`?` lists the keys of the pane you are in, and `?` again every key. `/`
in the help searches them, and Enter runs the one under the cursor.
After `g` the bottom line waits for the next key with no time limit.
`g?` lists what can follow `g` there, to run with Enter or its last
key, and `Esc` gives up the sequence. `z` and `Z` work the same.
`D` shows the whole commit, its message, stat and diff. The most useful
keys beyond the quick start:

| Key | Action |
|---|---|
| `]` `[` | next or previous hunk |
| `}` `{` | next or previous file, round from the last to the first |
| `gD` | the diffs of all files (of a section or the commit shown) in one view, scrolling from file to file (`}` and `{` jump between them) |
| `/` `n` `N` | search all diffs (in the Files pane `/` filters the list) |
| `:N` | go to line N |
| `a` | select the hunk |
| `m` | mark lines that are not next to each other |
| `Enter` | stage or unstage the whole file, or all files of a section row |
| `d` | discard lines from the work tree |
| `:s/a/b/` | replace in the selected lines, as in vim |
| `O` `T` | in a conflict, take ours or theirs (`T` elsewhere: trailers) |
| `A` | amend |
| `r` | reword a commit |
| `F` | make an amend! commit with a new message |
| `S` | squash the fixup! and amend! commits |
| `m` `gs` | in the Series pane, mark commits and squash them into an older one |
| `gp` `gR` | in the Series pane, move a commit to another place, or drop it |
| `gt` | add your Signed-off-by to the commit under the cursor in the Series pane, or to the marked commits |
| `T` `gT` | add a trailer (Reviewed-by, Tested-by, Co-developed-by, Fixes, Link...) to the message or to commits |
| `Ctrl-S` | sign-off on or off |
| `ga` | absorb fixes into their commits |
| `ZZ` | finish what is in progress |
| `X` | give up what is in progress |
| `D` | show the whole commit |
| `+` `-` | more or fewer context lines |
| `W` | show whole functions |
| `gl` | show tabs and trailing spaces |
| `w` | ignore whitespace |
| `o` | zoom the pane |
| `Ctrl-W` | resize the panes with `h` `j` `k` `l` |
| `gS` | hide the Series pane |
| `F5` | read everything again |

You can rebind any key in git config. `git carve keys` lists the action
names.

```ini
[carve "keys"]
	stage = y Space
	quit = Ctrl-Q
```

Two characters make a sequence, and its first one a prefix with its own
`?` list. This moves three commands under a comma, listed by `,?`:

```sh
git config carve.keys.absorb ',a'
git config carve.keys.squash-into ',s'
git config carve.keys.trailers ',t'
```

## In Vim

![git carve in Vim: the series, the files and the diff of the work tree, with a changed line and its pair marked](docs/images/vim.png)

`:Carve` opens git carve in a Vim tab, with the same layout and keys as
the TUI. Everything the TUI does works there, with Vim doing the
editing. You write every message in the Message pane (a commit, a
reword, a new commit, an `amend!`, a squash) and `:w` it, edit a
commit's lines in a buffer and `:w` them, and pick a commit from a
menu.

It needs Vim 9 with `+vim9script` (not Neovim). With Homebrew,
`git carve install-vim` links the plugin that came with it into
`~/.vim/pack/git-carve/start/carve` and `git carve uninstall-vim`
removes the link. Packagers install it with `make install-share` and
`make install-serve`.

From a checkout, with the packages from [Install](#install):

```sh
make install-vim           # into ~/.vim/pack/git-carve/start/carve
```

That is all: the plugin brings its own `git-carve-serve` (in its `bin/`),
so nothing goes into `PATH` and no sudo is needed. Then `:Carve` in a
repository, `?` for the keys and `:help carve` for the rest.

**Update** with `git pull && make install-vim`, which replaces the
plugin and its server together, and restart Vim. **Remove** it with
`make uninstall-vim`. To install somewhere else, set `VIMDIR`.

With a plugin manager, load the `vim/` folder of the repository and let
it build the server there, with vim-plug for example:

```vim
Plug 'ludwigrydberg/git-carve', {'rtp': 'vim', 'do': 'make vim-plugin'}
```

`:PlugUpdate` then updates both. The plugin talks to `git-carve-serve`,
which other editors can use too. `make install-serve` installs it and
its man page into `PREFIX`.

If you save a file in Vim while git carve moves a change into an older
commit, your save is kept. The warning names the files that were there
before. `git stash apply refs/worktree/carve/worktree` brings them back,
and `git update-ref -d refs/worktree/carve/worktree` drops them.

## Performance

In a Linux v7.2 checkout with one changed file, git-carve took
**0.20 s** to show its first screen and **0.17 s** to stage one line
on a MacBook Pro M2 (median of seven runs). On a Linux tree staging or
unstaging a file takes about 70 ms and a line 110 to 125 ms, and
none of them writes the whole index again for undo. See
[benchmarks](docs/KPI.md) for every action on a kernel tree and for
measurements with about 15,000 changed files, including bulk staging.

git's own `git config feature.manyFiles true` changes little for
git-carve on a Linux tree. Every action of git-carve in a row took
10.1 s with it and 10.5 s without (`make kpi-actions`). The gain comes
from writing the index without its checksum (`index.skipHash`), which
speeds up the operations that rebase. Without the checksum git-carve
cannot tell one index from another, so discard, unstage and the other
steps that change the index take 10 to 50 ms longer each. With
`index.skipHash false` next to it the setting makes no difference.

## Configuration

Set these with `git config [--global] carve.<name> <value>`.

| Setting | Default | What it does |
|---|---|---|
| `carve.signoff` | `false` | sign off every commit |
| `carve.trailerOrder` | the kernel tip tree's | the order the trailer menu's tidy puts trailers in, `*` for the others |
| `carve.keepChangeId` | `first` | which piece of a split keeps the Gerrit `Change-Id` (`first`, `last` or `none`) |
| `carve.suggestPrefix` | `true` | start commit messages with the usual subsystem prefix of the files |
| `carve.untrackedFiles` | `async` | look for untracked files in the background, or `no` |
| `carve.narrowWidth` | `100` | below this many columns the panes stack (0 to 10000, `0` never) |
| `carve.layout` | `one` | `one` shows one diff pane for the cursor's section, `two` shows the unstaged and the staged diff |
| `carve.startPane` | `series` | the pane git carve starts in: `series`, `message`, `diff` or `files` |
| `carve.allFiles` | `false` | show the diffs of all files in one view at the start (`gD` toggles it) |
| `carve.messagePane` | `true` | show the commit message pane at the start (`gc` toggles it) |
| `carve.seriesPane` | `true` | set to `false` to start with the Series pane hidden |
| `carve.rewritableRemote` | none | remote branches git carve may rewrite, such as `origin/ci/*` (a pattern, more than one allowed); every other pushed or tagged commit is never rewritten |
| `carve.seriesStep` | `5` | how many older commits the Series pane loads at a time (1 to 10000) |
| `carve.tabWidth` | `8` | tab width (1 to 16) |
| `carve.asciiLines` | `false` | plain ASCII frames, for a broken locale over ssh |
| `carve.colors` | `8` | `256` uses a fixed palette for dark terminal backgrounds |
| `carve.escDelay` | `100` | how many ms Esc waits for the rest of a key, more for a slow link (0 to 1000) |
| `carve.diffLimit` | `100000` | the most lines a diff pane loads (up to 1000000000, `0` for no limit) |
| `carve.maxFileSize` | `5m` | larger new or deleted files are not diffed (`0` for no limit) |
| `carve.skipDiff` | tag files | files that are never diffed or searched |
| `carve.absorbCopies` | `false` | let absorb follow lines copied from other files (slower) |
| `carve.undoLimit` | `50` | how many undo steps are kept (up to 10000, `0` turns undo off) |
| `carve.keys.<action>` | | the keys for an action (`none` unbinds it) |

A number outside its range, or no number, gets a warning and the default.
`NO_COLOR` turns colours off. See `git carve --help` for details.

## How it works

git-carve runs the git binary for everything, with options that make
its output the same whatever your config says. A selection of lines
becomes a small patch that git applies to the index. Changes to
older commits run a rebase and check the trees afterwards. Undo steps
and everything else git-carve keeps are stored as refs, and `git gc`
leaves them alone. If an operation gets interrupted, git-carve
notices what it left behind next time it starts and offers to clean it
up.

The TUI, Vim and plain git can work on one repository at the same time.
Only one git carve at a time changes it. Another one that tries is told
what the first is doing, and you try again a moment later.

When git-carve refuses something, or git fails, a box in the middle of
the screen says why and what to do. A failing commit hook's output is
in it too. The next key only closes the box.

## Testing

`make check` runs unit tests, a test for every workflow, a fuzzer, tests
that drive the real TUI in tmux, and performance tests on a generated
50,000-file tree. CI runs it on Linux and macOS, also with sanitizers.
`make torture` adds 25 times the fuzzing, every crash point, the
sanitizers and a build of every commit since the last tag, in about an
hour. CI runs it before each release and once a week.

The tests start from one question: what must never go wrong, whatever
you or the rest of your system do while git-carve runs? Every git an
operation starts is made to fail in turn, and git-carve is killed at
every one of them and between its own steps. Each time the repository
must be as it was, or as done, or in progress with abort bringing it
back. [`docs/ROBUSTNESS.md`](docs/ROBUSTNESS.md) describes what
git-carve promises, how it keeps it, and how the tests try to break it.

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Limitations

- Binary files, renames, mode changes and deletions can only be staged
  as a whole file.
- Changing an older commit needs a branch without merges above it.
- Splitting an older commit, fixup-to and absorb wait until a rebase of
  your own is done.
- No Windows.

## License

MIT, see [LICENSE](LICENSE).

`.clang-format` is the Linux kernel's and keeps its GPL-2.0 license. It
is only a style setting for the build and is not part of the program.
