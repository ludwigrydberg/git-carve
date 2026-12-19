#!/bin/sh
# SPDX-License-Identifier: MIT
# A commit undone leaves its message as the one being written, to commit
# with again, unless another one is being written meanwhile.
. "$(dirname "$0")/../lib.sh"
new_repo

echo a >f.c
commit_all base
draft=$(git rev-parse --git-path CARVE_MESSAGE)

echo b >>f.c
carve stage-file f.c || fail stage
carve commit -m "drv: the subject" >/dev/null || fail commit
[ -s "$draft" ] && fail "a draft after the commit: $(cat "$draft")"
carve undo >/dev/null || fail undo
[ "$(git log -1 --format=%s)" = base ] || fail "not undone"
grep -q '^drv: the subject$' "$draft" || fail "message not kept: $(cat "$draft" 2>&1)"

# another message being written stays
carve commit --draft >/dev/null || fail "commit again"
printf 'drv: the next one\n' >"$draft"
carve undo >/dev/null || fail "undo again"
[ "$(cat "$draft")" = "drv: the next one" ] ||
	fail "the draft replaced: $(cat "$draft")"
exit 0
