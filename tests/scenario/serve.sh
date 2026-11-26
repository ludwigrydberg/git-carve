#!/bin/sh
# SPDX-License-Identifier: MIT
# git-carve-serve: one JSON object per request and answer line, hello and
# the files, a diff with its rows and id, and lines staged by it. Lines
# chosen from a diff that changed since are refused (stage, unstage,
# discard, substitute) with nothing changed, line numbers stay numbers
# past five digits, fixup-to moves the lines of two files in one rewrite
# that one undo takes back, no path leaves the work tree or goes into
# .git, no editor runs, and what git prints never gets into the answers.
. "$(dirname "$0")/../lib.sh"
SERVE=$TESTS_DIR/../git-carve-serve
[ -x "$SERVE" ] || fail "build git-carve-serve first"
new_repo
# an editor that would block the test if anything started it
GIT_EDITOR=false EDITOR=false
export GIT_EDITOR EDITOR

printf 'a\nb\n' >f
printf 'x\n' >g
commit_all "drv: base"

# serve <request>...: the answers, one line each, in $tmp/out
serve() {
	printf '%s\n' "$@" | "$SERVE" >"$tmp/out" 2>"$tmp/err" ||
		fail "git-carve-serve: $(cat "$tmp/err")"
	[ "$(wc -l <"$tmp/out" | tr -d ' ')" = "$#" ] ||
		fail "answers for $# requests: $(cat "$tmp/out")"
}
line() { sed -n "$1p" "$tmp/out"; }
id_of() { serve "{\"op\":\"diff\",\"path\":\"$1\"$2}"; sed 's/.*"id":"\([0-9a-f]*\)".*/\1/' "$tmp/out"; }
# sel_req <op> <path> <sel> <id>: a request on one file's lines
sel_req() { echo "{\"op\":\"$1\",\"paths\":[\"$2\"],\"sels\":[\"$3\"],\"expects\":[\"$4\"]}"; }
repo_state() {
	echo "$(git write-tree) $(git hash-object f) $(carve undo --list | wc -l)"
}
# refused <request>: answered with the stale diff error, nothing changed
refused() {
	_before=$(repo_state)
	serve "$1"
	line 1 | grep -qF '"ok":false' || fail "went through: $1 -> $(line 1)"
	line 1 | grep -qF 'the diff changed since it was shown' ||
		fail "error: $(line 1)"
	[ "$(repo_state)" = "$_before" ] || fail "changed something: $1"
}

# hello, the files and a diff
printf 'a\nb\nselected\n' >f
serve '{"op":"hello","id":"7"}' '{"op":"files"}' '{"op":"diff","path":"f"}' \
	'junk' '{"op":"nope"}' '{"op":"stage","paths":["../f"],"sels":["n1"]}' \
	'{"op":"discard-file","paths":["/etc/hosts"]}'
line 1 | grep -q '^{"ok":true,"id":"7","carve":1,' || fail "hello: $(line 1)"
line 1 | grep -qF "\"top\":\"$(pwd -P)\"" || fail "top: $(line 1)"
line 1 | grep -qF '"ops":["hello","files",' || fail "ops: $(line 1)"
line 2 | grep -qF '{"path":"f","x":" ","y":"M","unmerged":false}' ||
	fail "files: $(line 2)"
line 3 | grep -qF '["+",0,3,"selected",0]' || fail "rows: $(line 3)"
line 4 | grep -qF '"err":"not a request' || fail "junk: $(line 4)"
line 5 | grep -qF "unknown op 'nope'" || fail "unknown: $(line 5)"
line 6 | grep -qF "'../f' is no path in the work tree" || fail "up: $(line 6)"
line 7 | grep -qF "'/etc/hosts' is no path" || fail "absolute: $(line 7)"

# nothing in a .git, in any case and at any depth: its config and hooks
# would run commands
config=$(git hash-object .git/config)
serve '{"op":"substitute","path":".git/config","all":true,"expr":"s/a/b/"}' \
	'{"op":"substitute","path":".GIT/config","all":true,"expr":"s/a/b/"}' \
	'{"op":"discard-file","paths":["f","sub/.Git/x"]}' \
	'{"op":"stage","paths":["a/../.git/hooks/x"],"sels":["n1"]}'
for i in 1 2 3 4; do
	line $i | grep -qF 'is no path in the work tree' || fail ".git $i: $(line $i)"
done
[ "$(git hash-object .git/config)" = "$config" ] || fail ".git/config changed"
[ -n "$(git diff --name-only f)" ] || fail "a refused request changed f"

# stage: refused once the file changed, then staged from the new diff
id=$(id_of f)
[ "$(id_of f ',"context":"0"')" = "$id" ] || fail "the id depends on the context"
printf 'a\nb\nnewer\nselected\n' >f
refused "$(sel_req stage f n3 "$id")"
serve "$(sel_req stage f n4 "$(id_of f)")"
line 1 | grep -qF '"ok":true' || fail "stage: $(line 1)"
[ "$(git show :f)" = "$(printf 'a\nb\nselected')" ] || fail "staged: $(git show :f)"

# unstage after the index changed under the view
id=$(id_of f ',"cached":true')
printf 'a\nb\nselected\nother\n' >"$tmp/blob"
git update-index --cacheinfo "100644,$(git hash-object -w "$tmp/blob"),f"
refused "$(sel_req unstage f n3 "$id")"

# discard and substitute after the work tree changed
git reset -q
printf 'a\nb\nselected item\n' >f
id=$(id_of f)
printf 'a\nb\nnewer item\nselected item\n' >f
refused "$(sel_req discard f n3 "$id")"
refused "{\"op\":\"substitute\",\"path\":\"f\",\"sel\":\"n3\",\"expr\":\"s/item/thing/\",\"expect\":\"$id\"}"
serve "{\"op\":\"substitute\",\"path\":\"f\",\"sel\":\"n4\",\"expr\":\"s/item/thing/\",\"expect\":\"$(id_of f)\"}"
line 1 | grep -qF '"msg":"1 line changed"' || fail "substitute: $(line 1)"
[ "$(sed -n 3,4p f)" = "$(printf 'newer item\nselected thing')" ] ||
	fail "substituted: $(cat f)"

# numbers past what text columns hold, with a second file in the view
git checkout -q f
seq 1 100001 >big
git add big
git commit -q -m big
sed 's/^100000$/X/' big >"$tmp/big" && cp "$tmp/big" big
echo y >>g
serve '{"op":"diff","all":true}'
line 1 | grep -qF '["-",100000,0,"100000",0]' || fail "old row: $(cut -c1-300 "$tmp/out")"
line 1 | grep -qF '["+",0,100000,"X",0]' || fail "new row: $(cut -c1-300 "$tmp/out")"
g_before=$(git rev-parse :g)
serve "$(sel_req stage big o100000,n100000 "$(id_of big)")"
[ "$(git show :big | sed -n 100000p)" = X ] || fail "line 100000 not staged"
[ "$(git rev-parse :g)" = "$g_before" ] || fail "the other file was staged"
git reset -q --hard

# fixup-to: the lines of two files into one commit, one rewrite, one undo
printf 'a\nB\n' >f
printf 'X\n' >g
commit_all "drv: change f and g"
target=$(git rev-parse HEAD)
git commit -q --allow-empty -m "drv: other"
printf 'a\nB2\n' >f
printf 'X2\n' >g
head_before=$(git rev-parse HEAD)
idf=$(id_of f) idg=$(id_of g)
serve "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"paths\":[\"f\",\"g\"],\"sels\":[\"o2,n2\",\"o1,n1\"],\"expects\":[\"$idf\",\"$idg\"]}"
line 1 | grep -qF '"ok":true' || fail "fixup-to: $(line 1)"
[ "$(git show HEAD~1:f | sed -n 2p)" = B2 ] || fail "f not moved: $(git show HEAD~1:f)"
[ "$(git show HEAD~1:g)" = X2 ] || fail "g not moved: $(git show HEAD~1:g)"
[ -z "$(git status --porcelain)" ] || fail "left over: $(git status --porcelain)"
serve '{"op":"undo"}'
line 1 | grep -qF '"msg":"undid fixup-to' || fail "undo: $(line 1)"
[ "$(git rev-parse HEAD)" = "$head_before" ] || fail "undo left HEAD moved"
[ "$(git diff --name-only | tr '\n' ' ')" = "f g " ] ||
	fail "undo did not bring both back: $(git status --porcelain)"

# a failed file leaves nothing staged and moves nothing
serve "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"paths\":[\"f\",\"g\"],\"sels\":[\"o2,n2\",\"o1,n1\"],\"expects\":[\"$(id_of f)\",\"0000000000000000\"]}"
line 1 | grep -qF 'g: the diff changed' || fail "second file: $(line 1)"
[ -z "$(git diff --cached --name-only)" ] || fail "the first file stayed staged"
[ "$(git rev-parse HEAD)" = "$head_before" ] || fail "moved although refused"

# lines of two files staged or thrown away together or not at all: the
# second diff changed, and the first file is as it was
idf=$(id_of f) idg=$(id_of g)
printf 'X3\n' >g
two="\"paths\":[\"f\",\"g\"],\"sels\":[\"o2,n2\",\"o1,n1\"],\"expects\":[\"$idf\",\"$idg\"]"
index=$(git write-tree) fblob=$(git hash-object f)
serve "{\"op\":\"stage\",$two}" "{\"op\":\"discard\",$two}"
line 1 | grep -qF 'g: the diff changed' || fail "stage of two: $(line 1)"
line 2 | grep -qF 'g: the diff changed' || fail "discard of two: $(line 2)"
[ "$(git write-tree)" = "$index" ] || fail "a refused stage of two staged f"
[ "$(git hash-object f)" = "$fblob" ] || fail "a refused discard of two threw f away"

# a refused fixup-to leaves neither path of a rename staged
seq 1 10 >r
git add r
git commit -q -m "drv: add r"
mv r r2
sed 's/^10$/ten/' r2 >"$tmp/r2" && cp "$tmp/r2" r2
head_r=$(git rev-parse HEAD) index=$(git write-tree)
serve "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"paths\":[\"r2\",\"g\"],\"sels\":[\"o10,n10\",\"o1,n1\"],\"expects\":[\"$(id_of r2)\",\"$idg\"]}"
line 1 | grep -qF 'g: the diff changed' || fail "rename and stale: $(line 1)"
[ "$(git write-tree)" = "$index" ] || fail "the index kept a half: $(git diff --cached --name-status)"
[ -z "$(git diff --cached --name-only)" ] || fail "staged: $(git diff --cached --name-status)"
[ "$(git rev-parse HEAD)" = "$head_r" ] || fail "moved although refused"
mv r2 r
git checkout -q r

# fixup-to of what is staged names what was shown: staged since is refused
git add f
serve '{"op":"diff","cached":true,"all":true}'
sid=$(grep -o '"all_id":"[0-9a-f]*"' "$tmp/out" | cut -d'"' -f4)
git add g
serve "{\"op\":\"fixup-to\",\"commit\":\"$target\",\"cached\":true,\"expect\":\"$sid\"}"
line 1 | grep -qF 'what is staged: the diff changed' || fail "staged since: $(line 1)"
[ "$(git rev-parse HEAD)" = "$head_r" ] || fail "moved what was staged since"
[ "$(git diff --cached --name-only | tr '\n' ' ')" = "f g " ] || fail "the index lost what was staged"
git reset -q

# whole files (an empty sel), a binary one too, move along with the rest
printf 'bin\0\1\n' >bin
echo text >t
git add bin t
git commit -q -m "drv: add bin and t"
binc=$(git rev-parse HEAD)
printf 'bin\0\2\n' >bin
echo text2 >t
serve "{\"op\":\"fixup-to\",\"commit\":\"$binc\",\"paths\":[\"bin\",\"t\"],\"sels\":[\"\",\"\"]}"
line 1 | grep -qF '"ok":true' || fail "whole files: $(line 1)"
[ "$(git rev-parse HEAD:bin)" = "$(git hash-object bin)" ] || fail "bin not moved"
[ "$(git show HEAD:t)" = text2 ] || fail "t not moved"

# no editor: what makes a commit needs its message
serve "{\"op\":\"reword\",\"commit\":\"$target\"}" \
	'{"op":"commit"}' "{\"op\":\"fixup\",\"commit\":\"$target\",\"amend\":true}"
line 1 | grep -qF 'needs \"message\"' || fail "reword: $(line 1)"
line 2 | grep -qF '"ok":false' || fail "commit: $(line 2)"
line 3 | grep -qF '"ok":false' || fail "amend!: $(line 3)"

# what git prints goes to standard error, not into the answers: git
# commit with nothing staged says so on its standard output
serve '{"op":"commit","message":"drv: nothing"}' '{"op":"status"}'
line 1 | grep -q '^{"ok":false' || fail "empty commit: $(line 1)"
line 2 | grep -q '^{"ok":true,"split":false' || fail "after it: $(line 2)"
git add f
serve '{"op":"commit","message":"drv: commit f"}'
line 1 | grep -q '^{"ok":true' || fail "commit: $(line 1)"
[ "$(git log -1 --format=%s)" = "drv: commit f" ] || fail "no commit"

# a discard of two whose second write fails puts the first file back
mkdir sub
printf 'p\nq\n' >sub/h
git add sub/h
git commit -q -m "drv: add sub/h"
printf 'a\nB3\n' >f
printf 'p\nQ\n' >sub/h
fblob=$(git hash-object f)
chmod 444 sub/h && chmod 555 sub
serve "{\"op\":\"discard\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"o2,n2\"],\"expects\":[\"$(id_of f)\",\"$(id_of sub/h)\"]}"
chmod 755 sub && chmod 644 sub/h
line 1 | grep -qF '"ok":false' || fail "the second write did not fail: $(line 1)"
[ "$(git hash-object f)" = "$fblob" ] || fail "f was not put back: $(cat f)"

# another git that stages ext while a batch runs (from its step on file
# $1): its own index, not the batch's private copy
other_git() {
	real=$(command -v git)
	: >"$tmp/hit"
	git_shim "case \"\$*\" in *'-- $1'*) [ -f '$tmp/hit' ] && rm -f '$tmp/hit' && (unset GIT_INDEX_FILE; '$real' add ext) ;; esac"
}
no_other_git() {
	rm -f "$tmp/bin/git"
	[ ! -f "$tmp/hit" ] || fail "the other git did not run during the batch"
}
two_lines() {
	echo "{\"op\":\"stage\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"o2,n2\"],\"expects\":[\"$1\",\"$2\"]}"
}
git checkout -q -- f sub/h
printf 'a\nB4\n' >f
printf 'p\nQ4\n' >sub/h
echo ext >ext
idf=$(id_of f) idh=$(id_of sub/h)

# a batch refused (a stale second file) leaves what another git staged
# during its first step, and nothing of its own
other_git f
serve "$(two_lines "$idf" 0000000000000000)"
no_other_git
line 1 | grep -qF 'sub/h: the diff changed' || fail "stale: $(line 1)"
[ "$(git diff --cached --name-only)" = ext ] || fail "staged: $(git diff --cached --name-only)"
git reset -q

# a batch that went through is not published over what another git staged
# meanwhile: stopped right before it publishes, another git stages ext
pause_at batch:publish
two_lines "$idf" "$idh" | GIT_CARVE_PAUSE="$PAUSE" "$SERVE" >"$tmp/out" 2>"$tmp/err" &
pid=$!
pause_reached $pid
git add ext
pause_release
wait $pid || fail "git-carve-serve: $(cat "$tmp/err")"
line 1 | grep -qF 'changed by another git meanwhile' || fail "published: $(line 1)"
[ "$(git diff --cached --name-only)" = ext ] || fail "staged: $(git diff --cached --name-only)"
git reset -q

# another git staging during the failing step: ext stays, and the failed
# batch leaves no undo entry that could unstage it
entries=$(carve undo --list | wc -l)
other_git sub/h
serve "$(two_lines "$idf" 0000000000000000)"
no_other_git
line 1 | grep -qF 'sub/h: the diff changed' || fail "stale: $(line 1)"
[ "$(git diff --cached --name-only)" = ext ] || fail "staged: $(git diff --cached --name-only)"
[ "$(carve undo --list | wc -l)" = "$entries" ] || fail "the failed batch has an undo entry"
git reset -q

# fixup-to that rolls back (a commit outside the series) unstages only
# its own lines: what another git staged after it started stays, and no
# undo entry could take that back
other=$(git commit-tree "$(git rev-parse HEAD^{tree})" -m other </dev/null)
idf=$(id_of f) idh=$(id_of sub/h)
entries=$(carve undo --list | wc -l)
real=$(command -v git)
: >"$tmp/hit"
git_shim "case \"\$*\" in *rev-list*) [ -f '$tmp/hit' ] && rm -f '$tmp/hit' && '$real' add ext ;; esac"
serve "{\"op\":\"fixup-to\",\"commit\":\"$other\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"o2,n2\"],\"expects\":[\"$idf\",\"$idh\"]}"
no_other_git
line 1 | grep -qF '"ok":false' || fail "went through: $(line 1)"
[ "$(git diff --cached --name-only)" = ext ] ||
	fail "after the rollback: $(git diff --cached --name-only | tr '\n' ' ')"
[ "$(carve undo --list | wc -l)" = "$entries" ] || fail "the rolled back fixup-to has an undo entry"
git reset -q
rm ext

# during a split, a discard refused at its second file leaves both files
# and the split's target as they were, and the first can go then
git checkout -q -- f sub/h g
printf 'a\nB5\nc5\n' >f
printf 'p\nQ5\n' >sub/h
git add f sub/h
git commit -q -m "drv: five"
carve split >"$tmp/split" 2>&1 || fail "split: $(cat "$tmp/split") $(git status --porcelain)"
# a first discard, which gives the split its target
serve "$(sel_req discard f n3 "$(id_of f)")"
line 1 | grep -qF '"ok":true' || fail "first discard: $(line 1)"
target=$(cat "$(git rev-parse --git-path carve)/target")
[ -n "$target" ] || fail "no target after the first discard"
fblob=$(git hash-object f) hblob=$(git hash-object sub/h)
serve "{\"op\":\"discard\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"n99\"],\"expects\":[\"$(id_of f)\",\"$(id_of sub/h)\"]}"
line 1 | grep -qF '"ok":false' || fail "went through: $(line 1)"
[ "$(git hash-object f)" = "$fblob" ] || fail "f changed"
[ "$(git hash-object sub/h)" = "$hblob" ] || fail "sub/h changed"
[ "$(cat "$(git rev-parse --git-path carve)/target" 2>/dev/null)" = "$target" ] ||
	fail "the split's target changed"
serve "$(sel_req discard f o2,n2 "$(id_of f)")"
line 1 | grep -qF '"ok":true' || fail "the valid discard after it: $(line 1)"
carve split --abort --force >/dev/null || fail "split --abort"

# the lines of two files of a commit out of it in one rewrite, which one
# undo takes back, from an older commit and from HEAD
git checkout -q -- f sub/h
printf 'a\nB6\n' >f
printf 'p\nQ6\n' >sub/h
git add f sub/h
git commit -q -m "drv: six"
six=$(git rev-parse HEAD)
echo top >top.txt
git add top.txt
git commit -q -m "drv: top"
head=$(git rev-parse HEAD)
serve "{\"op\":\"move\",\"commit\":\"$six\",\"how\":\"out\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"\"]}"
line 1 | grep -qF '"ok":true' || fail "move of two: $(line 1)"
[ "$(git show HEAD~1:f | sed -n 2p)" = B5 ] || fail "f still in the commit: $(git show HEAD~1:f)"
[ "$(git show HEAD~1:sub/h | sed -n 2p)" = Q5 ] || fail "sub/h still in the commit"
[ "$(git diff --name-only | tr '\n' ' ')" = "f sub/h " ] || fail "not in the work tree: $(git status --porcelain)"
serve '{"op":"undo"}'
[ "$(git rev-parse HEAD)" = "$head" ] || fail "undo of the move of two"
[ -z "$(git status --porcelain)" ] || fail "after the undo: $(git status --porcelain)"
printf 'a\nB7\n' >f
printf 'p\nQ7\n' >sub/h
echo top7 >top.txt
git add f sub/h top.txt
git commit -q -m "drv: seven"
serve "{\"op\":\"drop\",\"commit\":\"$(git rev-parse HEAD)\",\"paths\":[\"f\",\"sub/h\"],\"sels\":[\"o2,n2\",\"o2,n2\"]}"
line 1 | grep -qF '"ok":true' || fail "drop of two from HEAD: $(line 1)"
[ "$(sed -n 2p f) $(sed -n 2p sub/h)" = "B6 Q6" ] || fail "dropped: $(cat f sub/h)"
exit 0
