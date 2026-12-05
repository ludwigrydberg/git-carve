#!/bin/sh
# SPDX-License-Identifier: MIT
# make install-share puts the Vim plugin with its help tags where git
# carve looks for it, and git carve install-vim links a Vim package to
# it, outside any repository. Again it links anew, also over a link to
# an older version that is gone, and uninstall-vim removes the link. A
# plugin installed from a checkout, another link or a file in the way
# stays as it is. Where Vim is installed the tags are the ones of Vim's
# helptags, and :Carve opens through the link with git-carve-serve from
# PATH.
. "$(dirname "$0")/../lib.sh"
src=$(cd "$TESTS_DIR/.." && pwd)
new_repo
printf 'a\n' >f
commit_all base
printf 'a\nb\n' >f

share=$tmp/share
pack=$tmp/vimfiles
link=$pack/pack/git-carve/start/carve
# it copies only: the flags of the build stay, so no make after it
# rebuilds what the other tests run
flags=$(cat "$src/.build-flags")
make -s -C "$src" install-share SHAREDIR="$share" >"$tmp/make" 2>&1 ||
	fail "make install-share: $(cat "$tmp/make")"
[ "$(cat "$src/.build-flags")" = "$flags" ] || fail "install-share changed the build flags"
[ -f "$share/vim/plugin/carve.vim" ] || fail "no plugin in $share"
[ -s "$share/vim/doc/tags" ] || fail "no help tags"
GIT_CARVE_DATADIR=$share
export GIT_CARVE_DATADIR
gc() { (cd "$tmp" && "$src/git-carve" "$@"); }
# the link target (readlink without -f, as on every system)
target() { readlink "$1"; }

# made with its parents, outside a repository
gc install-vim "$link" >"$tmp/out" 2>&1 || fail "install-vim: $(cat "$tmp/out")"
[ -L "$link" ] || fail "no link"
[ "$(target "$link")" = "$share/vim" ] || fail "link to $(target "$link")"
grep -q "linked $link" "$tmp/out" || fail "said: $(cat "$tmp/out")"
# again, and over a link to an old version that is gone
gc install-vim "$link" >/dev/null 2>&1 || fail "install-vim again"
rm "$link" && ln -s "$tmp/old/share/vim" "$link"
gc install-vim "$link" >/dev/null 2>&1 || fail "over a gone version"
[ "$(target "$link")" = "$share/vim" ] || fail "gone: link to $(target "$link")"
# by default under HOME
gc install-vim >/dev/null 2>&1 || fail "install-vim to HOME"
[ -L "$HOME/.vim/pack/git-carve/start/carve" ] || fail "no link in HOME"
gc uninstall-vim >/dev/null 2>&1 || fail "uninstall-vim in HOME"
[ -e "$HOME/.vim/pack/git-carve/start/carve" ] && fail "HOME link stays"

# no plugin where it looks: refused, nothing made
(GIT_CARVE_DATADIR=$tmp/none && gc install-vim "$tmp/x/carve") \
	2>"$tmp/err" && fail "installed without a plugin"
grep -q "no Vim plugin in $tmp/none/vim" "$tmp/err" || fail "said: $(cat "$tmp/err")"
[ -e "$tmp/x" ] && fail "made the parents without a plugin"
gc install-vim a b c 2>/dev/null && fail "three arguments taken"

# what is in the way stays: a checkout's plugin, a file, another link
other=$tmp/other
mkdir -p "$other/plugin" && echo x >"$other/plugin/carve.vim"
gc install-vim "$other" 2>"$tmp/err" && fail "over a checkout's plugin"
grep -q "make uninstall-vim" "$tmp/err" || fail "said: $(cat "$tmp/err")"
[ -f "$other/plugin/carve.vim" ] || fail "the checkout's plugin is gone"
gc uninstall-vim "$other" 2>/dev/null && fail "uninstall over a checkout's plugin"
[ -f "$other/plugin/carve.vim" ] || fail "uninstall removed a checkout's plugin"
echo mine >"$tmp/file"
gc install-vim "$tmp/file" 2>/dev/null && fail "over a file"
gc uninstall-vim "$tmp/file" 2>/dev/null && fail "uninstall of a file"
[ "$(cat "$tmp/file")" = mine ] || fail "the file changed"
mkdir "$tmp/elsewhere" && ln -s "$tmp/elsewhere" "$tmp/l"
gc install-vim "$tmp/l" 2>/dev/null && fail "over another link"
gc uninstall-vim "$tmp/l" 2>/dev/null && fail "uninstall of another link"
[ "$(target "$tmp/l")" = "$tmp/elsewhere" ] || fail "the other link changed"

if command -v vim >/dev/null 2>&1 &&
	vim -Nu NONE -es -c 'if !has("vim9script") | cquit | endif' -c qa; then
	# the tags of Vim's helptags
	cp -R "$share/vim/doc" "$tmp/doc" && rm "$tmp/doc/tags"
	vim -u NONE -es -c "helptags $tmp/doc" -c q
	cmp -s "$tmp/doc/tags" "$share/vim/doc/tags" ||
		fail "tags: $(diff "$tmp/doc/tags" "$share/vim/doc/tags")"
	# :Carve through the link, the server from PATH
	cat >"$tmp/open.vim" <<EOF2
packloadall
Carve
call writefile([t:carve.top, string(len(t:carve.rows))], '$tmp/vout')
qa!
EOF2
	PATH=$src:/usr/bin:/bin vim -Nu NONE -es --cmd "set packpath^=$pack" \
		-S "$tmp/open.vim" || fail "vim: $(cat "$tmp/vout" 2>/dev/null)"
	[ "$(sed -n 1p "$tmp/vout")" = "$(pwd -P)" ] || fail "the view: $(cat "$tmp/vout")"
	[ "$(sed -n 2p "$tmp/vout")" -gt 1 ] || fail "no files: $(cat "$tmp/vout")"
fi

gc uninstall-vim "$link" >/dev/null 2>&1 || fail "uninstall-vim"
[ -e "$link" ] || [ -L "$link" ] && fail "the link stays"
[ -f "$share/vim/plugin/carve.vim" ] || fail "uninstall removed the plugin"
gc uninstall-vim "$link" >"$tmp/out" 2>&1 || fail "uninstall without a link"
grep -q "no link" "$tmp/out" || fail "said: $(cat "$tmp/out")"
exit 0
