#!/bin/sh
# SPDX-License-Identifier: MIT
# What git-carve-serve gives a view, as the TUI shows it: the tracked
# files first and the untracked ones from a scan in the background
# (none with carve.untrackedFiles = no), the diffs it does not load
# (carve.skipDiff, carve.maxFileSize, carve.diffLimit) unless forced, a
# conflicted file's conflicts with their numbers kept as one is taken,
# older commits under the series, the view settings in hello, the keys
# of a split in status, and the help of the TUI with an editor's words.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo

i=1; while [ $i -le 20 ]; do echo "l $i"; i=$((i + 1)); done >a.c
printf 'p\n' >b.c
commit_all "drv: base"
edit "l 3" "l 3 one"; commit_all "drv: one"
edit "l 15" "l 15 two"; commit_all "drv: two"
git branch -q up HEAD~1
git branch -q --set-upstream-to=up

# serve_all <requests...>: the answers, one per line, in $tmp/out
serve_all() {
	printf '%s\n' "$@" | "$SERVE" >"$tmp/out" 2>"$tmp/err" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
}

# files later: the tracked ones, then untracked gives the scan's files
echo new >n.c
edit "l 5" "l 5 W"
serve_all '{"op":"files","untracked":"later"}' '{"op":"untracked","wait":true}'
has 1 '"path":"a.c"'
has 1 '"scan":true'
case $(answer 1) in *n.c*) fail "an untracked file before the scan: $(answer 1)" ;; esac
has 2 '"path":"n.c"'
# no untracked files at all with carve.untrackedFiles = no
git config carve.untrackedFiles no
serve_all '{"op":"files","untracked":"later"}' '{"op":"untracked"}'
has 1 '"scan":false'
has 2 '"ready":true,"files":[]'
git config --unset carve.untrackedFiles
# files without untracked waits for them, as before
serve_all '{"op":"files"}'
has 1 '"path":"n.c"'
rm n.c

# the diffs not loaded, and force
echo t >tags
awk 'BEGIN { for (i = 0; i < 2000; i++) printf "x" }' >big.txt
git config carve.diffLimit 3
git config carve.maxFileSize 1000
serve_all '{"op":"diff","path":"tags","x":"?","y":"?"}' \
	'{"op":"diff","path":"big.txt","x":"?","y":"?"}' \
	'{"op":"diff","path":"a.c"}' \
	'{"op":"diff","path":"a.c","force":true}' \
	'{"op":"diff","path":"tags","x":"?","y":"?","force":true}'
has 1 '"not_loaded":"(not loaded: carve.skipDiff names it; {load-diff} loads it, {ignore} ignores the file)"'
has 2 '"not_loaded":"(a whole file of 2 KB, over carve.maxFileSize: {load-diff} loads it, {stage} takes the whole file)"'
has 3 '"not_loaded":"(diff of more than 3 lines, over carve.diffLimit; {stage} takes the whole file, {load-diff} loads it anyway)"'
has 4 '"hunks":[{'
has 5 '["+",0,1,"t",0]'
# all files: a file over the limit has the note, limited and no hunks
serve_all '{"op":"diff","all":true}'
has 1 '"limited":true'
has 1 '"hunks":[]'
# more than ten times the limit in all: not loaded
git config carve.diffLimit 1
i=1; while [ $i -le 20 ]; do edit "l $i" "l $i m"; i=$((i + 1)); done
serve_all '{"op":"diff","all":true}'
has 1 '"not_loaded":"(the diffs of all files are more than 1 lines'
git config --unset carve.diffLimit
git config --unset carve.maxFileSize
git checkout -q a.c
rm tags big.txt

# older commits under the series, and the series as before without below
serve_all '{"op":"series"}' '{"op":"series","below":"5"}'
case $(answer 1) in *older*) fail "older without below: $(answer 1)" ;; esac
has 2 '"older":[{'
has 2 '"subject":"drv: one"'
has 2 '"subject":"drv: base"'

# the view settings in hello, as the TUI reads them
git config carve.seriesPane false
git config carve.startPane diff
git config carve.seriesStep 7
serve_all '{"op":"hello"}'
has 1 '"seriesPane":false'
has 1 '"startPane":"diff"'
has 1 '"seriesStep":7'
git config --unset carve.seriesPane
git config --unset carve.startPane
git config --unset carve.seriesStep

# a split: the TUI's message, and its keys in status
serve_all '{"op":"split"}' '{"op":"status"}'
has 1 "HEAD's changes are unstaged now: stage and commit them piece by piece, then {finish} to finish"
has 2 '"keys":"{finish}: finish  {abort}: abort"'
serve_all '{"op":"split-abort"}'
has 1 '"ok":true'

# a conflict: its rows, the first taken keeps the second's number
git checkout -q -b theirs HEAD~1
edit "l 3 one" "l 3 T"; edit "l 18" "l 18 T"; commit_all "drv: theirs"
git checkout -q main
edit "l 3 one" "l 3 M"; edit "l 18" "l 18 M"; commit_all "drv: ours"
git merge -q theirs >/dev/null 2>&1 && fail "the merge did not conflict"
serve_all '{"op":"conflicts","path":"a.c"}' \
	'{"op":"resolve","path":"a.c","side":"ours","n":"1"}' \
	'{"op":"conflicts","path":"a.c"}' \
	'{"op":"resolve","path":"a.c","side":"theirs","n":"1"}'
has 1 '["note",0,"(unmerged: 2 conflicts; {take-ours} / {take-theirs} take ours / theirs for the one under the cursor)"]'
has 1 '["head",1,"conflict 1 of 2, line 3:'
has 2 '"msg":"took ours for conflict 1 of 2 in a.c"'
has 3 '["head",1,"conflict 2 of 2, line 18:'
has 4 '"msg":"took theirs for conflict 2 of 2 in a.c; resolved and staged"'
[ -z "$(git ls-files -u)" ] || fail "still unmerged: $(git ls-files -u)"
grep -q '^l 18 T$' a.c || fail "theirs not taken: $(cat a.c)"

# help: every action in the TUI's order, with its panes, and an editor's
# long description where the editor works another way
serve_all '{"op":"help"}'
has 1 '"actions":[{"section":"Staging and editing","name":"stage","brief":"stage or unstage the line, range or hunk",'
has 1 '"name":"take-ours",'
has 1 '"panes":"fdc"}'
has 1 "\"help\":\"edit the file at the line, a commit's lines as the commit has them (:w applies), in Series its message\""
has 1 '"after":"resolve ({edit}), stage the file, then {finish} continues and {abort} gives up."'
exit 0
