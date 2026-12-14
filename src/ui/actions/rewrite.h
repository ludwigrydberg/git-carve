/* SPDX-License-Identifier: MIT */
#ifndef CARVE_ACTIONS_REWRITE_H
#define CARVE_ACTIONS_REWRITE_H

#include "ops/ask.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * Before an operation rewrites existing commits (ops/ask.h, struct
 * rewrite), of the Series pane. Asks with the commit and its subject, or
 * how many, and how many commits get new ids. Only HEAD rewritten goes
 * ahead without a question, as an amend does. A commit below the end of
 * the series is published: refused with a message. Whether to go on.
 */
bool ask_rewrite_w(const struct rewrite *w);
/*
 * Before what rewrites HEAD alone: a question only when a remote branch
 * for CI has HEAD (carve.rewritableRemote). Whether to go on.
 */
bool ask_amend(const char *what);
/* ask_rewrite_w for the commits ids and nothing else. */
bool ask_rewrite(const char *what, const char *const *ids, size_t n);
/* ask_rewrite for messages (sign-off, trailer), which asks for HEAD too. */
bool ask_rewrite_messages(const char *what, const char *const *ids, size_t n);
#endif
