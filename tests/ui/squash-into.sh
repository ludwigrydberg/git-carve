#!/bin/sh
# SPDX-License-Identifier: MIT
# Squash into from the Series pane. m marks commits (+ on the row), Esc
# clears the marks, and gs squashes the marked commits into an older one
# chosen from a list that starts on the commit below them. After the yes
# a choice of the message: k keeps the message of that commit, e edits
# all of them in the editor, Esc and Enter give up, and no other key
# answers it. With nothing marked gs takes the commit under the cursor.
# u undoes it, and the tip keeps its tree.
# matrix: M38
. "$(dirname "$0")/../lib-tmux.sh"
new_repo

i=1
while [ $i -le 40 ]; do echo "l $i"; i=$((i + 1)); done >a.c
commit_all base
git branch -q up
git branch -q --set-upstream-to=up
edit "l 10" "l 10 A"
commit_all "A: one"
edit "l 20" "l 20 B"
commit_all "B: two"
edit "l 30" "l 30 C"
commit_all "C: three"
edit "l 35" "l 35 D"
commit_all "D: four"
tip=$(git rev-parse HEAD)
tree=$(tree_of HEAD)
# the editor writes a message of its own
cat >"$tmp/editor" <<'X'
#!/bin/sh
grep -q '^C: three$' "$1" && grep -q '^D: four$' "$1" || exit 1
printf 'C and D\n' >"$1"
X
chmod +x "$tmp/editor"
export GIT_EDITOR="$tmp/editor"

tui_start
wait_screen 'Commit HEAD (1)'
tui_focus 'Series'
# m marks D and moves down, Esc clears the marks
step_keys m
inner | grep -q -E '^ \+HEAD +[0-9a-f]+ D: four' || fail "no +: $(screen | head -n 8)"
wait_screen '1 commit marked'
step_keys Escape
wait_screen 'marks cleared'
inner | grep -q -E '^ \+HEAD' && fail "Esc kept the mark"

# D and B marked, into A, with A's message
step_keys gg j m j m
inner | grep -q -E '^ \+~2 +[0-9a-f]+ B: two' || fail "B: $(screen | head -n 8)"
keys gs
wait_screen 'Squash 2 commits into which commit?'
# the list has the commits below B only, the overlay's rows
screen | grep -q -E 'x {9}x>  ~3 +[0-9a-f]+ A: one' || fail "A: $(screen)"
screen | grep -q -E 'x {9}x.  ~1 ' && fail "C listed: $(screen)"
keys Enter
# the question names the commits squashed, a row for each of the two
wait_screen 'The 2 commits squashed:'
screen | grep -q -E '[0-9a-f]{7} D: four' && screen | grep -q -E '  [0-9a-f]{7} B: two' ||
	fail "the commits squashed not named: $(screen)"
answer_rewrite
wait_screen 'e Edit combined message    k Keep target message    Esc Cancel squash'
# not a yes or a no here: it waits on
keys n y
wait_idle
screen | grep -q 'k Keep target message' || fail "n or y answered the choice"
keys k
wait_screen 'squashed 2 commits into'
[ "$(series_subjects)" = "C: three|A: one|" ] || fail "into A: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "into A: the tip changed"
inner | grep -q -E '^ \+' && fail "marks left after the squash"
step_keys u
wait_screen 'undid squash-into'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "undo: $(series_subjects)"

# Esc at the question gives up, nothing squashed
tui_focus 'Series'
step_keys gg j
keys gs
wait_screen 'Squash 1 commit into which commit?'
keys Enter
# one commit squashed: named by its id and subject
wait_match 'Squash [0-9a-f]* "D: four" into [0-9a-f]* "C: three"?'
answer_rewrite
wait_screen 'e Edit combined message    k Keep target message    Esc Cancel squash'
keys Escape
wait_screen 'not squashed'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "Esc squashed: $(series_subjects)"
# Enter gives it up too
tui_focus 'Series'
step_keys gg j
keys gs
wait_screen 'Squash 1 commit into which commit?'
keys Enter
answer_rewrite
wait_screen 'k Keep target message'
keys Enter
wait_gone 'k Keep target message'
wait_screen 'not squashed'
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "Enter squashed: $(series_subjects)"
# a no to the rewrite asks nothing more
tui_focus 'Series'
step_keys gg j
keys gs
wait_screen 'Squash 1 commit into which commit?'
keys Enter
wait_screen 'new id'
keys n
wait_screen 'nothing rewritten'
screen | grep -q 'Keep target message' && fail "a choice after a no"
[ "$(git rev-parse HEAD)" = "$tip" ] || fail "n squashed: $(series_subjects)"

# nothing marked: the cursor's D, into C below it, both messages edited
tui_focus 'Series'
step_keys gg j
keys gs
wait_screen 'Squash 1 commit into which commit?'
keys Enter
answer_rewrite
wait_screen 'e Edit combined message    k Keep target message    Esc Cancel squash'
keys e
wait_screen 'squashed 1 commit into'
[ "$(series_subjects)" = "C and D|B: two|A: one|" ] || fail "into C: $(series_subjects)"
[ "$(tree_of HEAD)" = "$tree" ] || fail "into C: the tip changed"
tui_quit
exit 0
