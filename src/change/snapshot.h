/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SNAPSHOT_H
#define CARVE_SNAPSHOT_H

#include "base/git.h"

#include <time.h>

/*
 * The index file as it is, byte for byte (intent-to-add entries, both
 * paths of a rename and the stat data included), for an operation of
 * several steps that works on a copy and then publishes it.
 */
struct index_copy {
	struct strbuf data;
	bool exists;
	time_t mtime; /* of the index file, for a copy of it to have */
};

#define INDEX_COPY_INIT { STRBUF_INIT, false, 0 }

int index_save(struct repo *r, struct index_copy *c);
/*
 * Make c the index as git writes it, through index.lock, but only when
 * the index is still expect: when another git wrote it since, what that
 * git wrote stays and this fails saying so. Fails too while a git holds
 * the lock.
 */
int index_publish(struct repo *r, const struct index_copy *c,
		  const struct index_copy *expect);
void index_copy_release(struct index_copy *c);
/*
 * The root tree of the tree cache in c (hashlen bytes, 20 or 32), as hex
 * in hex (2 * hashlen + 1 bytes), when the cache has a valid root: then it
 * is the tree of c's entries, as write-tree would write it.
 */
bool index_root_tree(const struct index_copy *c, size_t hashlen, char *hex);
/* Whether the index is still c, byte for byte. */
bool index_still(struct repo *r, const struct index_copy *c);

#endif
