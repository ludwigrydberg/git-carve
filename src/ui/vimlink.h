/* SPDX-License-Identifier: MIT */
#ifndef CARVE_UI_VIMLINK_H
#define CARVE_UI_VIMLINK_H

/*
 * git carve install-vim and uninstall-vim: the link at path (NULL:
 * ~/.vim/pack/git-carve/start/carve) to the Vim plugin installed with git
 * carve, made or removed. Anything else at path stays. Return 0 or -1,
 * said on stderr.
 */
int install_vim(const char *path);
int uninstall_vim(const char *path);

#endif
