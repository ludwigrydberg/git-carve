#!/bin/sh
# SPDX-License-Identifier: MIT
# git processes per operation. Each command and key below has a budget, and
# more than 5 needs a reason here. A count above its budget fails, and so
# does one that depends on the size of what is involved. Two fixtures
# differ in tracked files, commits in the series and change blocks.
. "$(dirname "$0")/../lib-tmux.sh"

failed=

# budget <key> <name> <max> [reason]: c_<key> against max
budget() {
	eval "_c=\$c_$1"
	if [ "$3" -gt 5 ] && [ -z "$4" ]; then
		echo "$2: budget $3 is above 5 without a reason"
		failed="$failed '$2'"
	fi
	if [ "$_c" -gt "$3" ]; then
		echo "$2: $_c git processes, budget $3; the calls:"
		sed 's/^/	/' "$tmp/log_$1"
		failed="$failed '$2'"
	else
		echo "$2: $_c (budget $3)"
	fi
}

# count <key>: the processes logged since the last : >gitlog
count() {
	cp "$tmp/gitlog" "$tmp/log_$1"
	eval "c_$1=$(wc -l <"$tmp/gitlog" | tr -d ' ')"
}

# one line per git process, whatever newlines its arguments hold
log_shim() {
	git_shim "{ printf '%s' \"\$*\" | tr '\n' ' '; echo; } >>\"$tmp/gitlog\""
}

# cli <key> <args...>: the processes of one command
cli() {
	_k=$1
	shift
	: >"$tmp/gitlog"
	carve "$@" >/dev/null 2>&1
	count "$_k"
}

# serve_req <key> <request>: the processes git-carve-serve starts for one
# request, which must succeed, those of opening the repository (hello)
# taken off
serve_req() {
	: >"$tmp/gitlog"
	echo '{"op":"hello"}' | "$TESTS_DIR/../git-carve-serve" >/dev/null 2>&1
	_open=$(wc -l <"$tmp/gitlog" | tr -d ' ')
	: >"$tmp/gitlog"
	printf '%s\n' '{"op":"hello"}' "$2" |
		"$TESTS_DIR/../git-carve-serve" 2>/dev/null | sed -n 2p >"$tmp/answer"
	grep -q '^{"ok":true' "$tmp/answer" ||
		fail "serve $2: $(cat "$tmp/answer")"
	count "$1"
	eval "c_$1=\$((c_$1 - _open))"
}

# staged <n>: wait until n changed lines of a.c are staged
staged() {
	_n=$WAIT_TRIES
	while [ "$_n" -gt 0 ]; do
		[ "$(git diff --cached a.c | grep -c '^+LINE')" = "$1" ] &&
			return 0
		sleep 0.1
		_n=$((_n - 1))
	done
	fail "$1 staged lines expected"
}

# a.c has no unstaged changes
all_staged() {
	git diff --quiet a.c || fail "a.c not staged"
}

# new.c is staged
new_staged() {
	[ -n "$(git diff --cached --name-only -- new.c)" ] ||
		fail "new.c not staged"
}

# tui <key> <keys...>: the processes of keys sent in one write, from the
# TUI idle before them until it is idle again (lib-tmux.sh). That includes
# the undo entries kept back until the keys pause.
tui() {
	_k=$1
	shift
	wait_idle
	_ic=$(idle_count)
	: >"$tmp/gitlog"
	keys "$@"
	idle_after "$_ic"
	count "$_k"
}

# fixture <extra files> <commits> <blocks>: a series of commits on an
# upstream, a.c with <blocks> changed lines (every 10th), new.c untracked
fixture() {
	new_repo "r$1"
	i=0
	while [ $i -lt "$1" ]; do
		mkdir -p "d$((i / 100))"
		echo "x $i" >"d$((i / 100))/f$i.c"
		i=$((i + 1))
	done
	awk -v n="$3" 'BEGIN { for (i = 1; i <= n * 10; i++) print "line " i }' >a.c
	commit_all base
	git branch -q up
	git branch -q --set-upstream-to=up
	i=1
	while [ $i -le "$2" ]; do
		printf 'c%s\nd%s\n' "$i" "$i" >"s$i.c"
		commit_all "s: commit $i"
		i=$((i + 1))
	done
	awk -v n="$3" 'BEGIN { for (i = 1; i <= n * 10; i++)
		print (i % 10 == 5 ? "LINE " : "line ") i }' >a.c
	awk 'BEGIN { for (i = 1; i <= 20; i++) print "new " i }' >new.c
	# dated in the past, or the diff cache would not trust them for 2 s
	# (kpi.sh), and the counts would depend on the machine's speed
	touch -t 202001010000 a.c new.c
	log_shim
	carve status >/dev/null	# the version check, remembered
	# the commit editor writes a message
	printf '#!/bin/sh\nprintf "s: tui commit\\n" >"$1"\n' >"$tmp/editor"
	chmod +x "$tmp/editor"
	GIT_EDITOR="$tmp/editor"
	export GIT_EDITOR
}

# measure <extra files> <commits> <blocks>: c_<op> of every operation
measure() {
	fixture "$@"

	cli cli_diff diff a.c
	# the first records the index before it too, and the second is the
	# rule
	cli cli_first_stage stage a.c o5,n5
	cli cli_unstage unstage a.c o5,n5
	cli cli_stage stage a.c o5,n5
	cli cli_unstage unstage a.c o5,n5
	cli cli_stage_file stage-file a.c
	cli cli_unstage_file unstage-file a.c
	cli cli_status split --status
	cli cli_absorb absorb
	cli cli_blame blame a.c
	# an editor's view and keys, through git-carve-serve
	serve_req serve_files '{"op":"files"}'
	serve_req serve_series '{"op":"series"}'
	serve_req serve_diff_all '{"op":"diff","all":true}'
	serve_req serve_stage '{"op":"stage","paths":["a.c"],"sels":["o5,n5"]}'
	serve_req serve_unstage '{"op":"unstage","paths":["a.c"],"sels":["o5,n5"]}'

	: >"$tmp/gitlog"
	tui_start
	wait_idle
	wait_screen ">M a.c"
	count startup
	tui_focus "Unstaged: a.c"
	wait_active "Unstaged: a.c"
	# the first stage reads the undo history, then comes the steady
	# state
	tui first a Space; staged 1
	tui space a Space; staged 2
	tui burst a Space a Space; staged 4
	tui_focus "Staged: a.c"
	wait_active "Staged: a.c"
	tui space_unstage a Space; staged 3
	tui undo u; staged 4
	tui_focus Files
	wait_active "Files"
	# a.c in the Unstaged section, below its Staged entry (the first)
	# and the section's row, and Enter stages it all
	step_keys g g j j
	tui enter Enter; all_staged
	tui commit c; wait_screen "committed"
	tui series_move J; wait_screen "Commit HEAD"
	tui refresh C-l
	# a new file after a commit is staged without listing HEAD's tree.
	# It is under the folded Untracked row, the last, which l unfolds.
	step_keys G l j
	wait_screen ">? new.c"
	tui enter_new Enter; new_staged
	tui_quit

	cli cli_commit_undo undo
	cli cli_commit commit -m "s: again" --no-signoff
	# a fixup! commit of HEAD~1, then the squash of it
	echo more >>a.c
	git add a.c
	cli cli_fixup fixup HEAD~1
	cli cli_squash squash
	# a line of the oldest commit of the series dropped, with a.c
	# changed, then on a clean tree
	echo changed >>a.c
	cli cli_drop drop "$(s1)" s1.c n2
	git stash -q
	cli cli_drop_clean drop "$(s1)" s1.c n1
	[ -z "$(git show "$(s1):s1.c")" ] || fail "drop: s1.c keeps its lines"
	# a whole commit moved under the one below it, then dropped, each
	# without a rebase
	cli cli_move_commit move-commit HEAD HEAD~2
	cli cli_drop_commit drop-commit "$(s1)"

	# typing: the second key once the first is done, and still one write
	# of the undo entries after both. The test holds the pause, so that
	# the keys come within it however slow the machine, and quitting
	# writes the entries. A key before them reads the undo history (the
	# first stage of a session).
	awk '{ print (NR % 30 == 1 ? "LINE " NR " typed" : $0) }' a.c \
		>a.c.new && mv a.c.new a.c || fail "typing: a.c not changed"
	TUI_ENV=GIT_CARVE_TEST_FLAGS=undo-pause-held
	tui_start
	TUI_ENV=
	wait_idle
	wait_screen ">M a.c"
	tui_focus "Unstaged: a.c"
	wait_active "Unstaged: a.c"
	keys a Space
	staged 1
	wait_idle
	: >"$tmp/gitlog"
	keys a Space
	staged 2
	keys a Space
	staged 3
	tui_quit
	count typing
}

# s1: the commit that adds s1.c
s1() { git log --format=%H --grep='^s: commit 1$' -1; }

all() {
	for k in cli_diff cli_first_stage cli_stage cli_unstage cli_stage_file \
		cli_unstage_file cli_status cli_absorb cli_blame startup space burst \
		typing space_unstage undo refresh enter enter_new commit \
		series_move \
		cli_commit_undo cli_commit cli_fixup cli_squash cli_drop \
		cli_drop_clean cli_move_commit cli_drop_commit; do
		eval "printf '%s=%s ' $k \$c_$k"
	done
}

# the undo bracket of a single command, the list of entries, write-tree,
# commit-tree, update-ref and the configuration (carve.undoLimit)
undo_cli="the undo bracket (for-each-ref, config, write-tree, commit-tree, update-ref)"

measure 0 2 8
small=$(all)
budget cli_diff "cli diff" 3
budget cli_stage "cli stage" 10 "apply, diff, ls-files; $undo_cli; open, cat-file"
budget cli_first_stage "cli stage (first)" 10 "as cli stage (no entry yet: the index before it from write-tree)"
budget cli_unstage "cli unstage" 10 "as cli stage"
budget cli_stage_file "cli stage-file" 9 "git add; $undo_cli; open, both cat-file workers"
budget cli_unstage_file "cli unstage-file" 9 "as cli stage-file"
budget cli_status "cli split --status" 3
budget cli_absorb "cli absorb (plan)" 12 "diff, blame per file, rev-list, log of the targets"
budget cli_blame "cli blame" 5
budget serve_files "serve files" 1
budget serve_series "serve series" 3
budget serve_diff_all "serve diff --all" 1
budget serve_stage "serve stage" 8 "as cli stage, the repository open already"
budget serve_unstage "serve unstage" 8 "as cli unstage, the repository open already"
budget startup "tui startup" 20 "see tests/perf/big-tree.sh"
# A line key runs apply and the two diffs, and its undo entry is the patch
# it applied. When the keys pause, the entries kept back are written in one
# go with for-each-ref, hash-object and update-ref.
budget space "tui Space" 6 "3 per key + 3 per pause, see above"
budget burst "tui Space x2" 9 "3 per key + 3 per pause"
budget typing "tui Space, then Space again" 9 "3 per key + 3 for the entries of both, written as the TUI quits"
budget space_unstage "tui Space unstage" 6 "as tui Space"
budget enter "tui Enter" 9 "git add, two diffs; its undo entry keeps the index tree: after line keys (patches) the history and write-tree, write-tree after; 3 per pause"
budget undo "tui u" 9 "for-each-ref, diff-tree + update-index, update-ref; the file reloaded"
budget enter_new "tui Enter (new file)" 8 "as tui Enter; not git ls-tree -r of HEAD"
budget refresh "tui F5" 10 "everything again, as asked: status, config, upstream, the series and its published end, scan, diffs"
budget commit "tui c" 9 "prefix (staged names, their log), git commit, status, the undo entry (list, commit-tree, update-ref; the index tree is HEAD's), the untracked file's diff, the unstaged side of the diff cache; nothing staged, title and series from the status and the cat-file worker"
budget series_move "tui J" 3
budget cli_commit_undo "cli undo" 8 "list, cat-file, diff-tree + update-index, update-ref"
budget cli_commit "cli commit" 10 "git commit; $undo_cli"
budget cli_fixup "cli fixup" 11 "rev-list (the commit in the series), git commit; $undo_cli; open, cat-file workers; nothing staged: diff-index only after git commit failed"
budget cli_drop_clean "cli drop (clean)" 25 "the commit and its diff (rev-list, diff, diff-files), status, the expected tree (apply into a copy of the index, write-tree), the rebase and its continue, at the break apply, commit --amend and rev-parse (the commit not left empty); $undo_cli with the work-tree file saved (hash-object, mktree, commit-tree); open, cat-file workers. Measured on the kernel in PLAN-1.3.md 0.2"
budget cli_drop "cli drop" 34 "as cli drop (clean) (only unstaged changes: the expected tree from a copy of the index too), with stash create, update-ref and reset --hard before the rebase, and after it the staged diff, diff-tree and restore of the paths that differ, reset, write-tree, update-ref -d, and apply of the lines to your files"
budget cli_move_commit "cli move-commit" 14 "as cli squash: the series (upstream, config, log), rev-list for whether it is published, merge-tree, var, fast-import, update-ref; $undo_cli; open, cat-file workers"
budget cli_drop_commit "cli drop-commit" 23 "as cli move-commit, with the files of the commit saved for undo (diff-tree, hash-object, mktree, commit-tree), and to land the new tip the files it changes (diff-tree), whether you changed them (status), restore of them, update-ref of HEAD, update-ref -d of the sequence ref"
budget cli_squash "cli squash" 14 "upstream, one log of the series, config for whether it can go without a rebase, one rev-list for whether the oldest commit it rewrites is published (shared/publish.c), merge-tree, var for the committer, fast-import, update-ref (shared/treeseq.c); $undo_cli; open, cat-file workers"

measure 1000 8 12
big=$(all)
if [ "$small" != "$big" ]; then
	echo "counts depend on the size:"
	echo "  small: $small"
	echo "  big:   $big"
	failed="$failed size"
fi
[ -z "$failed" ] || fail "over budget:$failed"
exit 0
