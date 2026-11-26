#!/bin/sh
# SPDX-License-Identifier: MIT
# make install-vim puts the plugin with its own git-carve-serve into a Vim
# package, where :Carve finds it without g:carve_serve and without the
# server in PATH. Installing again updates: what the new plugin no longer
# has is gone. A directory that is no plugin is never removed, and
# uninstall-vim removes the plugin.
. "$(dirname "$0")/../lib.sh"
command -v vim >/dev/null 2>&1 || skip "vim not installed"
vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa ||
	skip "vim without Vim9 script"
src=$(cd "$TESTS_DIR/.." && pwd)
new_repo
printf 'a\n' >f
commit_all base
printf 'a\nb\n' >f

pack=$tmp/vimfiles
dir=$pack/pack/git-carve/start/carve
install() { make -s -C "$src" "$1" VIMDIR="$dir" >"$tmp/make" 2>&1 || fail "make $1: $(cat "$tmp/make")"; }

install install-vim
[ -x "$dir/bin/git-carve-serve" ] || fail "no git-carve-serve in the package"
[ -f "$dir/doc/tags" ] || fail "no help tags"

# :Carve with nothing but the package: no g:carve_serve, no server in PATH
cat >"$tmp/open.vim" <<EOF2
packloadall
Carve
call writefile([t:carve.top, string(len(t:carve.rows))], '$tmp/out')
qa!
EOF2
PATH=/usr/bin:/bin vim -Nu NONE -es --cmd "set packpath^=$pack" -S "$tmp/open.vim" ||
	fail "vim: $(cat "$tmp/out" 2>/dev/null)"
[ "$(sed -n 1p "$tmp/out")" = "$(pwd -P)" ] || fail "the view: $(cat "$tmp/out")"
[ "$(sed -n 2p "$tmp/out")" -gt 1 ] || fail "no files: $(cat "$tmp/out")"

# again over an older install: what the plugin dropped since is gone
echo old >"$dir/autoload/carve/gone.vim"
install install-vim
[ ! -e "$dir/autoload/carve/gone.vim" ] || fail "a file of the old plugin is left"
[ -x "$dir/bin/git-carve-serve" ] || fail "the update lost the server"

# a directory that holds no plugin keeps its files
other=$tmp/other
mkdir -p "$other" && echo keep >"$other/mine"
make -s -C "$src" install-vim VIMDIR="$other" >/dev/null 2>&1 || fail "install into another directory"
[ -f "$other/mine" ] || fail "install-vim removed a directory that held no plugin"
make -s -C "$src" uninstall-vim VIMDIR="$tmp/nothing" >/dev/null 2>&1 || fail "uninstall of nothing"

install uninstall-vim
[ ! -e "$dir" ] || fail "uninstall-vim left $dir"
exit 0
