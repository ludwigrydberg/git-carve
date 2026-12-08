/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SNAPSHOT_H
#define CARVE_SNAPSHOT_H

#include "base/git.h"

#include <stdint.h>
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
/* index_save when the index has the stamp stamp, else c has no index. */
void index_save_if(struct repo *r, struct index_copy *c, const char *stamp);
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
/* The data of the extension sig of c (size bytes), NULL when it has none. */
const unsigned char *index_ext(const struct index_copy *c, size_t hashlen,
			       const char *sig, size_t *size);
/*
 * An entry of an index file, read in place: name points into the copy, or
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

/* A walk over the entries of an index copy, in their order. */
struct iwalk {
	const unsigned char *d;
	size_t len, pos, hashlen;
	uint32_t ver, left;
	struct strbuf prev;
	struct ientry e;
};

/*
 * Start a walk over the entries of c (by name, then stage), with ids of
 * hashlen bytes. Returns -1 for an index this does not read: a split or a
 * sparse index, or one not well-formed.
 */
int iwalk_start(struct iwalk *w, const struct index_copy *c, size_t hashlen);
/* The next entry into w->e: 1, 0 after the last, -1 for a bad one. */
int iwalk_next(struct iwalk *w);
void iwalk_end(struct iwalk *w);
/* Whether the index is still c, byte for byte. */
bool index_still(struct repo *r, const struct index_copy *c);

#endif
