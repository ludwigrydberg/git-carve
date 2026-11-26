#!/bin/sh
# SPDX-License-Identifier: MIT
# Every function of the Vim plugin compiles (Vim9 compiles a function on
# its first call, so a test that never calls one would miss its errors),
# and each module imports only the layers below it: server, model and
# keys, then state, pane, edit, view and actions (CONTRIBUTING.md).
. "$(dirname "$0")/../lib.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
new_repo

src=$(cd "$TESTS_DIR/../vim" && pwd)
layers="server:0 model:0 keys:0 state:1 pane:2 edit:2 view:3 actions:4"
layer_of() { echo "$layers" | tr ' ' '\n' | sed -n "s/^$1://p"; }
mods=
for f in "$src"/autoload/carve/*.vim; do
	m=$(basename "$f" .vim)
	r=$(layer_of "$m")
	[ -n "$r" ] || fail "autoload/carve/$m.vim has no layer in this test"
	mods="$mods $m"
	sed -n "s/^import autoload 'carve\/\(.*\)\.vim'$/\1/p" "$f" >"$tmp/imports"
	while read -r d; do
		[ "$(layer_of "$d")" -lt "$r" ] ||
			fail "$m imports $d, which is not below it"
	done <"$tmp/imports"
done

# a copy with defcompile at the end of each module
cp -R "$src" "$tmp/vim" || fail "cannot copy the plugin"
for f in "$tmp"/vim/autoload/carve/*.vim; do
	echo defcompile >>"$f"
done
# from the lowest layer up, so that each module is loaded by its own call
# and not first as an import, whose errors would only be messages
list=
for l in $layers; do
	list="$list'${l%%:*}',"
done
vim -Nu NONE -es --cmd "set rtp^=$tmp/vim" \
	-c "for n in [$list] | try | exe 'call carve#' .. n .. '#Nothing()' | catch /E117/ | catch | call writefile([n .. ': ' .. v:exception], '$tmp/err', 'a') | endtry | endfor" \
	-c 'qa!'
[ ! -s "$tmp/err" ] || fail "$(cat "$tmp/err")"
exit 0
