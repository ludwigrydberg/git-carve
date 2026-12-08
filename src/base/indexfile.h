/* SPDX-License-Identifier: MIT */
#ifndef CARVE_INDEXFILE_H
#define CARVE_INDEXFILE_H

#include "base/util.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * The root tree of the tree cache in the index file data (len bytes),
 * with ids of hashlen bytes (20 or 32), as hex in hex (2 * hashlen + 1
 * bytes), when the cache has a valid root: then it is the tree of its
 * entries, as write-tree would write it.
 */
bool index_root_tree(const char *data, size_t len, size_t hashlen, char *hex);
/* The extension sig of the index file data (size bytes), or NULL. */
const unsigned char *index_ext(const char *data, size_t len, size_t hashlen,
			       const char *sig, size_t *size);
/*
 * An entry of an index file, read in place: name points into the file, or
 * into the walk for index version 4, until the next entry.
 */
struct ientry {
	const char *name;
	size_t namelen;
	uint32_t mode;
	const unsigned char *oid; /* hashlen bytes */
	unsigned stage;		  /* 0, or 1 to 3 in a conflict */
	bool ita;		  /* intent-to-add, not in the index's tree */
};

/* A walk over the entries of an index file, in their order. */
struct iwalk {
	const unsigned char *d;
	size_t len, pos, hashlen;
	uint32_t ver, left;
	struct strbuf prev;
	struct ientry e;
};

/*
 * Start a walk over the entries of the index file data (len bytes, kept
 * while the walk goes), by name, then stage, with ids of hashlen bytes.
 * Returns -1 for an index this does not read: a split or a sparse index,
 * or one not well-formed.
 */
int iwalk_start(struct iwalk *w, const char *data, size_t len, size_t hashlen);
/* The next entry into w->e: 1, 0 after the last, -1 for a bad one. */
int iwalk_next(struct iwalk *w);
void iwalk_end(struct iwalk *w);

#endif
