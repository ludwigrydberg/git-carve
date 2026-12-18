# shellcheck shell=sh
# SPDX-License-Identifier: MIT
# Shared helpers for the shell tests. They are POSIX sh and must work with
# the stock tools of macOS and Debian.

TESTS_DIR=$(cd "$(dirname "$0")/.." && pwd)
# CARVE is the TUI (git-carve), and CARVE_CLI runs the commands the tests
# drive.
CARVE=${CARVE:-$TESTS_DIR/../git-carve}
case $CARVE in /*) ;; *) CARVE=$(pwd)/$CARVE ;; esac
CARVE_CLI=${CARVE_CLI:-$TESTS_DIR/../git-carve-cli}
case $CARVE_CLI in /*) ;; *) CARVE_CLI=$(pwd)/$CARVE_CLI ;; esac
export CARVE CARVE_CLI

fail() {
	echo "FAIL: $*" >&2
	exit 1
}

skip() {
	echo "$*"
	exit 77
}

cleanup_tmp() {
	if [ -n "$KEEP_TMP" ]; then
		echo "kept $tmp" >&2
	else
		rm -rf "$tmp"
	fi
}

write_hostile_config() {
	cat >"$1" <<'CFG'
[diff]
	noprefix = true
	mnemonicPrefix = true
	external = false
[color]
	ui = always
[apply]
	whitespace = fix
[core]
	autocrlf = input
	quotePath = true
CFG
}

# new_repo [name]: create an isolated repository and cd into it.
new_repo() {
	tmp=$(mktemp -d "${TMPDIR:-/tmp}/carve-test.XXXXXX") ||
		fail "mktemp"
	tmp=$(cd "$tmp" && pwd -P)
	trap cleanup_tmp EXIT
	mkdir -p "$tmp/home" "$tmp/bin"
	export HOME="$tmp/home" GIT_CONFIG_NOSYSTEM=1
	export GIT_CONFIG_GLOBAL="$tmp/home/.gitconfig"
	export GIT_AUTHOR_NAME=T GIT_AUTHOR_EMAIL=t@t
	export GIT_COMMITTER_NAME=T GIT_COMMITTER_EMAIL=t@t
	export GIT_AUTHOR_DATE='2020-01-01T00:00:00Z'
	export GIT_COMMITTER_DATE=$GIT_AUTHOR_DATE
	export EDITOR=true GIT_EDITOR=true
	# nothing from the caller's git environment (git -c, hooks, rebase -x)
	unset VISUAL GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_CONFIG_PARAMETERS \
		GIT_CONFIG_COUNT GIT_OBJECT_DIRECTORY GIT_PREFIX \
		GIT_ALTERNATE_OBJECT_DIRECTORIES
	: >"$GIT_CONFIG_GLOBAL"
	# The TUI tests were written for two diff panes, no message pane,
	# one file at a time and the Files pane at the start. A test that
	# needs a pane goes there by name (tui_focus, vim_focus), not by
	# the order of Tab. CARVE_TEST_LAYOUT=default tests the TUI as it
	# starts for users.
	if [ "${CARVE_TEST_LAYOUT:-two}" = two ]; then
		cat >"$GIT_CONFIG_GLOBAL" <<-EOF
		[carve]
			layout = two
			messagePane = false
			allFiles = false
			startPane = files
		EOF
	fi
	if [ -n "$CARVE_HOSTILE" ]; then
		write_hostile_config "$GIT_CONFIG_GLOBAL"
	fi
	# No housekeeping of git after a commit. From git 2.56 it writes the
	# commit graph once there are enough commits, and the gits a test
	# counts would depend on how many it made.
	cat >>"$GIT_CONFIG_GLOBAL" <<-EOF
	[maintenance]
		auto = false
	[gc]
		auto = 0
	EOF
	ln -s "$CARVE" "$tmp/bin/git-carve"
	PATH="$tmp/bin:$PATH"
	export PATH
	git init -q "$tmp/${1:-repo}" || fail "git init"
	cd "$tmp/${1:-repo}" || fail "cd"
	git symbolic-ref HEAD refs/heads/main
}

# "VAR=x carve ..." keeps VAR set afterwards in bash (/bin/sh on macOS),
# because carve is a function. Use env VAR=x "$CARVE_CLI" ... instead.
carve() {
	"$CARVE_CLI" "$@"
}

# The TUI binary's own commands (keys, --version, --help).
tui_cmd() {
	"$CARVE" "$@"
}

# Run a command that must fail.
# index_debug <path>: what git knows of path, for a failure that says a
# change was not seen: the file, its index entry with its stat data, the
# index file's time and git's diff of it
index_debug() {
	echo "file: $(od -c "$1" | head -n 3)"
	echo "entry: $(git ls-files -s --debug -- "$1")"
	echo "index: $(ls -l --time-style=full-iso "$(git rev-parse --git-path index)" 2>/dev/null ||
		ls -lT "$(git rev-parse --git-path index)")"
	echo "file time: $(ls -l --time-style=full-iso "$1" 2>/dev/null || ls -lT "$1")"
	echo "diff: $(git diff -- "$1")"
}

must_fail() {
	if "$@" >"$tmp/must_fail.out" 2>&1; then
		cat "$tmp/must_fail.out" >&2
		fail "expected failure: $*"
	fi
}

assert_eq() {
	[ "$1" = "$2" ] || fail "${3:-assert_eq}: got '$1', expected '$2'"
}

# Content hash of a file, no filters applied.
file_hash() {
	git hash-object --no-filters -- "$1"
}

# Blob id of the index entry for a path.
index_blob() {
	git rev-parse ":$1" 2>/dev/null || echo none
}

# assert_index <path> <file-with-expected-content>
assert_index() {
	exp=$(file_hash "$2")
	got=$(index_blob "$1")
	if [ "$exp" != "$got" ]; then
		echo "--- index content of $1:" >&2
		git cat-file blob ":$1" >&2
		echo "--- expected:" >&2
		cat "$2" >&2
		fail "index content of $1 differs"
	fi
}

# assert_index_text <path> <expected-text> (\n and the like expanded)
assert_index_text() {
	printf '%b' "$2" >"$tmp/expected"
	assert_index "$1" "$tmp/expected"
}

# Hash of every tracked (and i-t-a) file in the worktree plus names.
worktree_state() {
	git ls-files -z | xargs -0 git hash-object --no-filters -- | \
		git hash-object --stdin
	git ls-files | git hash-object --stdin
}

# untracked_state: the files git does not track, ignored ones too, the
# content of the files in one git, the target of the symlinks, and the
# empty directories
untracked_state() {
	git ls-files --others | sort
	git ls-files --others | sort | while IFS= read -r _f; do
		[ -L "$_f" ] || printf '%s\n' "$_f"
	done | git hash-object --no-filters --stdin-paths
	git ls-files --others | sort | while IFS= read -r _f; do
		[ -L "$_f" ] && printf '%s -> %s\n' "$_f" "$(readlink "$_f")"
	done
	find . -path ./.git -prune -o -type d -empty -print | sort
}

# Porcelain status without colors, independent of user config.
short_status() {
	git -c color.status=never status --porcelain --untracked-files=all
}

commit_all() {
	git add -A && git -c commit.gpgsign=false commit -q -m "$1" ||
		fail "commit $1"
}

tree_of() {
	git rev-parse "$1^{tree}"
}

# edit <line> <new line> [file]: replace a whole line (default a.c)
edit() {
	_f=${3:-a.c}
	awk -v a="$1" -v b="$2" '{ if ($0 == a) print b; else print }' "$_f" \
		>"$_f.tmp" && mv "$_f.tmp" "$_f"
}

# changes <commit>: its added and removed "l..." lines, on one line
changes() { git show "$1" --format= | grep '^[-+]l' | tr '\n' ' '; }

# now prints the seconds since the epoch, to the millisecond
now() {
	perl -MTime::HiRes=time -e 'printf "%.3f\n", time'
}

# elapsed <start> <end>: seconds between two now values
elapsed() {
	perl -e "printf \"%.2f\", $2 - $1"
}

# new_no [--cached] <path> <text>: new-side number of the first added line
# containing text in the annotated diff.
new_no() {
	_c=
	[ "$1" = --cached ] && { _c=--cached; shift; }
	carve diff $_c "$1" | awk -v pat="$2" '
		substr($0, 13, 1) == "+" && index(substr($0, 14), pat) {
			print substr($0, 7, 5) + 0; exit
		}'
}

# old_no [--cached] <path> <text>: old-side number of the first removed line
old_no() {
	_c=
	[ "$1" = --cached ] && { _c=--cached; shift; }
	carve diff $_c "$1" | awk -v pat="$2" '
		substr($0, 13, 1) == "-" && index(substr($0, 14), pat) {
			print substr($0, 1, 5) + 0; exit
		}'
}

# git_shim <sh-snippet>: put a git wrapper first in PATH that runs the
# snippet (with "$@" = git's arguments) and then the real git.
# serve_one <request>: the answer of git-carve-serve ($SERVE) in $tmp/out
# undo_count: the number of undo entries
undo_count() { carve undo --list | wc -l | tr -d ' '; }

serve_one() {
	printf '%s\n' "$1" | "$SERVE" >"$tmp/out" 2>"$tmp/err" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
}

# answer <n>: line n of the answers in $tmp/out, and has <n> <text>: it
# has text
answer() { sed -n "${1}p" "$tmp/out"; }
has() {
	case $(answer "$1") in *"$2"*) ;; *) fail "answer $1 has no $2: $(answer "$1")" ;; esac
}

# id_of <path> [<more fields>]: the id of path's diff from git-carve-serve
id_of() {
	serve_one "{\"op\":\"diff\",\"path\":\"$1\"$2}"
	sed 's/.*"id":"\([0-9a-f]*\)".*/\1/' "$tmp/out"
}

# staged_names: the paths staged, on one line
staged_names() { git diff --cached --name-only | tr '\n' ' '; }

# pause_at <name>: a point where a carve stops (test_point), for one
# started with GIT_CARVE_PAUSE="$PAUSE"
pause_at() {
	rm -rf "$tmp/pause"
	mkdir "$tmp/pause"
	mkfifo "$tmp/pause/at" "$tmp/pause/go"
	PAUSE="$1:$tmp/pause"
}

# pause_reached <pid>: wait until the carve of pid is at the point; fails
# when it ended without getting there
pause_reached() {
	# the guard opens the fifo when the process is gone, so the wait ends
	(while kill -0 "$1" 2>/dev/null; do sleep 1; done
	 : >"$tmp/pause/at") >/dev/null 2>&1 &
	_guard=$!
	cat "$tmp/pause/at" >/dev/null
	# else the guard waits for a reader of the fifo for ever
	kill $_guard 2>/dev/null
	wait $_guard 2>/dev/null
	kill -0 "$1" 2>/dev/null || fail "it ended before the pause point"
}

# pause_release: the carve at the point goes on
pause_release() {
	echo >"$tmp/pause/go"
}

git_shim() {
	_real=$(command -v git)
	cat >"$tmp/bin/git" <<SHIM
#!/bin/sh
$1
exec "$_real" "\$@"
SHIM
	chmod +x "$tmp/bin/git"
}

# path_without_git <dir>: links in dir to every command of PATH but git,
# for a PATH of dir as on a machine whose git went (a disk unmounted).
path_without_git() {
	mkdir -p "$1"
	_pw_ifs=$IFS
	IFS=:
	for _pw_d in $PATH; do
		[ -d "$_pw_d" ] || continue
		for _pw_f in "$_pw_d"/*; do
			_pw_b=${_pw_f##*/}
			[ "$_pw_b" = git ] || [ -e "$1/$_pw_b" ] ||
				[ ! -x "$_pw_f" ] || ln -s "$_pw_f" "$1/$_pw_b"
		done
	done
	IFS=$_pw_ifs
}

# The state of a repository for the tests that interrupt operations
# (rollback.sh, crash.sh), each check in its own directory $_w with a
# template repository $tmpl.

# the files of the operation in progress, but the undo history
state_files() {
	for f in "$(git rev-parse --git-path carve)"/*; do
		case ${f##*/} in
		# the lock a killed git carve left, which the next one takes over
		undo* | lock | "*") ;;
		*) printf '%s ' "${f##*/}" ;;
		esac
	done
}

# HEAD, index, work tree and the operation's state, and the files git does
# not track
state() {
	printf '%s %s %s %s\n' "$(git rev-parse HEAD)" \
		"$(git write-tree 2>/dev/null || echo conflict)" \
		"$(worktree_state)" "$(state_files)"
	untracked_state | git hash-object --stdin
}

# git_can <name>: whether git carve uses that feature of a newer git (the
# table of src/base/gitver.c), as its --version says for the git in PATH
# and the no-cap-<name> flags of GIT_CARVE_TEST_FLAGS
git_can() {
	"$CARVE" --version | grep -q "^  $1 .* yes\$"
}

# have_git_replay: whether git carve uses git replay, and need_git_replay
# skips the test without it
have_git_replay() {
	git_can replay
}
need_git_replay() {
	have_git_replay || skip "git replay needs git 2.44"
}

# The index setups the readers of the index file are checked with: the
# versions, a split index, one without its checksum and a sparse index.
INDEX_SETUPS="v2 v3 v4 split skiphash sparse"

# index_setup <setup> <folder...>: the index of the repository here in that
# setup, a sparse one with the folders given in its cone (outside/ in the
# commit stays out). Fails when this git has no such setup.
index_setup() {
	case $1 in
	v[234]) git update-index --index-version "${1#v}" ;;
	split) git config core.splitIndex true &&
		git update-index --split-index ;;
	skiphash) git config index.skipHash true &&
		git read-tree HEAD &&
		# a git before 2.40 writes the checksum all the same
		[ "$(tail -c 20 "$(git rev-parse --git-path index)" |
			od -An -tx1 | tr -d ' \n')" = \
			0000000000000000000000000000000000000000 ] ;;
	sparse) shift
		git config advice.sparseIndexExpanded false
		git sparse-checkout set --cone --sparse-index "$@" \
			>/dev/null 2>&1 &&
		git ls-files --sparse | grep -q '^outside/$' ;;
	*) fail "index_setup $1" ;;
	esac
}

# have_merge_tree_stream: whether git merge-tree --stdin answers each merge
# at once (git 2.49), where squash, absorb and fixup-to into several
# commits go without a rebase
have_merge_tree_stream() {
	git_can merge-tree-stream
}
need_merge_tree_stream() {
	have_merge_tree_stream ||
		skip "squash on trees needs git 2.49 for git merge-tree --stdin"
}

# dir_state <dir>: HEAD, the index and the files of a copy, every one git
# knows of
dir_state() {
	(cd "$1" && git rev-parse HEAD && git write-tree &&
		git status --porcelain &&
		git ls-files -co --exclude-standard -z | xargs -0 cat 2>/dev/null)
}

# same_as_rebase <name> <setup> <carve args...>: carve in two copies of
# $src, after <setup>, without and with the rebase (no-fast-move). They
# must end alike by ${state_of:-dir_state} <dir> and say the same. The
# trace of the first is in $tmp/trace.
same_as_rebase() {
	_n=$1 _setup=$2
	shift 2
	rm -rf "$tmp/fast" "$tmp/slow" "$tmp/trace"
	cp -R "$src" "$tmp/fast"
	cp -R "$src" "$tmp/slow"
	(cd "$tmp/fast" && eval "$_setup" &&
		env GIT_CARVE_TRACE="$tmp/trace" "$CARVE_CLI" "$@") \
		>"$tmp/out.fast" 2>&1 || fail "$_n: $(cat "$tmp/out.fast")"
	(cd "$tmp/slow" && eval "$_setup" &&
		env GIT_CARVE_TEST_FLAGS=no-fast-move "$CARVE_CLI" "$@") \
		>"$tmp/out.slow" 2>&1 || fail "$_n, rebase: $(cat "$tmp/out.slow")"
	_fast=$("${state_of:-dir_state}" "$tmp/fast")
	_slow=$("${state_of:-dir_state}" "$tmp/slow")
	[ "$_fast" = "$_slow" ] || fail "$_n: not as the rebase makes it
without: $_fast
rebase:  $_slow"
	cmp -s "$tmp/out.fast" "$tmp/out.slow" ||
		fail "$_n: says $(cat "$tmp/out.fast"), the rebase $(cat "$tmp/out.slow")"
}

# kernel_clone <repo> <rev> <dir>: a clone of a Linux checkout at <rev>
# in <dir>, the current directory then, sharing its objects (git clone
# --shared) but nothing else. Branches, the stash and undo refs made in it
# stay in it, which a worktree would share with <repo>. Commits made in it
# get today's date, as yours would: the tests' fixed date of 2020 is
# older than the kernel's history, and git, which walks history by date,
# would walk years of it to count a series (4 s instead of 10 ms).
kernel_clone() {
	git clone -q --shared --no-checkout "$1" "$3" || fail "clone $1"
	cd "$3" || fail "cd"
	git checkout -q --detach "$2" || fail "checkout $2"
	unset GIT_AUTHOR_DATE GIT_COMMITTER_DATE
}

# skip_case_twins [rm]: paths that differ only in case (xt_CONNMARK.h,
# xt_connmark.h) always look changed on a file system that ignores case.
# They are put out of the way (skip-worktree), since a split needs a clean
# tree. After any reset, which drops the mark. With rm they are removed
# from the index and the work tree instead, for a commit without them
# that no reset brings back.
skip_case_twins() {
	git ls-files | awk '{ k = tolower($0); n[k]++; p[NR] = $0 }
		END { for (i = 1; i <= NR; i++) if (n[tolower(p[i])] > 1)
			print p[i] }' >"$tmp/case"
	[ -s "$tmp/case" ] || return 0
	if [ "$1" = rm ]; then
		tr '\n' '\0' <"$tmp/case" | xargs -0 git rm -q -f --
	else
		tr '\n' '\0' <"$tmp/case" |
			xargs -0 git update-index --skip-worktree --
	fi
}

# fresh <prepare>: in $_w, a copy of the template repository, prepared
fresh() {
	cd "$_w" || fail "cd"
	rm -rf run
	cp -R "$tmpl" run
	cd run || fail "cd run"
	eval "$1"
}

# series_subjects: the subjects of up..HEAD, newest first, each ending in |
series_subjects() { git log --format=%s up..HEAD | tr '\n' '|'; }
