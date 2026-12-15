/* SPDX-License-Identifier: MIT */
#ifndef CARVE_CONFIG_H
#define CARVE_CONFIG_H

#include "base/git.h"

/* The question config.c asks, prefetched at startup. */
#define CONFIG_ARGS "config", "-z", "--list"

/*
 * The user's configuration, read with one git config and kept, and what
 * git var answers from it (the committer, the editor).
 */

/*
 * Run the editor on file (at line if > 0) with the terminal attached.
 * Returns 0 if the editor exited successfully.
 */
int run_editor(struct repo *r, const char *file, int line);

/*
 * The last value of key, or NULL. Names compare as git compares them,
 * and a key set without "=" gives "". The whole configuration is read
 * with one git config -z --list and kept until repo_config_drop.
 */
const char *repo_config(struct repo *r, const char *key);

/*
 * "Name <email>" of the committer, or NULL: from the environment and the
 * configuration as git reads them, without a git (GIT_COMMITTER_NAME,
 * committer.name or user.name, and GIT_COMMITTER_EMAIL, committer.email,
 * user.email or EMAIL). Without a name or an email git var says it, asked
 * once.
 */
char *repo_committer_cfg(struct repo *r);
/*
 * The same where the name and the email are set, NULL without asking git
 * otherwise, as git var makes one up from the user and the host.
 */
char *repo_committer_set(struct repo *r);

/* repo_config as a copy. */
char *repo_config_dup(struct repo *r, const char *key);

/* The value as git config --bool / --int would read it, else def. */
bool repo_config_bool(struct repo *r, const char *key, bool def);

/*
 * The number of key, from min to max, else def. A value that is no such
 * number gives one warning saying so, however often key is read.
 */
long repo_config_range(struct repo *r, const char *key, long def, long min,
		       long max);

/*
 * parse_config_bool reads a value as git reads a bool, NULL being a key
 * without "=", and returns 1, 0, or -1 when it is no bool.
 * parse_config_int takes git's k, m and g suffixes and returns 0 or -1.
 */
int parse_config_bool(const char *v);

int parse_config_int(const char *v, long *out);

/*
 * Every value of key, or of every key starting with it when it ends with
 * ".". They come as "key value" lines like git config --get-regexp, or
 * with values_only one value per line like --get-all. Returns how many.
 */
size_t repo_config_all(struct repo *r, const char *key, bool values_only,
		       struct strbuf *out);

/* Forget the configuration. The next question reads it again. */
void repo_config_drop(struct repo *r);
#endif
