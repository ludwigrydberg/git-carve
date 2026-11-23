/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_ACT_SEARCH_H
#define CARVE_ACTIONS_ACT_SEARCH_H

#include "ui/ui_int.h"

/* Keys that search and jump. */

/*
 * Each act_ function is what a key does. keys.c binds them by name, and
 * the comment at each definition names its key.
 */
void act_filter(void);
void act_goto(void);
/* n (dir 1) and N (dir -1): the next hit, into the next file too. */
void search_next(int dir);
void act_search(void);
void act_search_list(void);
/* Forget the hits, for a new search or a change to the files. */
void hits_clear(void);

#endif
