// SPDX-License-Identifier: MIT
/*
 * Reading an index file of git (see indexfile.h), versions 2 to 4: its
 * entries in place and its extensions.
 */
#include "base/indexfile.h"

#include <stdlib.h>
#include <string.h>

static uint32_t be32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	       (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

/* The end of the entries of an index of version ver, or 0 if bad. */
static size_t entries_end(const unsigned char *d, size_t len, uint32_t ver,
			  uint32_t n, size_t hashlen)
{
	size_t pos = 12, i;

	for (i = 0; i < n; i++) {
		size_t fixed = 40 + hashlen + 2, name;
		unsigned flags;

		if (pos + fixed > len)
			return 0;
		flags = (unsigned)d[pos + 40 + hashlen] << 8 |
			d[pos + 40 + hashlen + 1];
		if (ver >= 3 && (flags & 0x4000))
			fixed += 2;
		if (pos + fixed > len)
			return 0;
		if (ver == 4) {
			/* a varint (how much of the last name goes), a suffix */
			size_t p = pos + fixed;

			while (p < len && (d[p] & 0x80))
				p++;
			p++;
			while (p < len && d[p])
				p++;
			if (p >= len)
				return 0;
			pos = p + 1;
			continue;
		}
		name = flags & 0xfff;
		if (name == 0xfff) {
			const unsigned char *z =
				memchr(d + pos + fixed, 0, len - pos - fixed);

			if (!z)
				return 0;
			name = (size_t)(z - (d + pos + fixed));
		}
		/* padded with 1 to 8 NULs to a multiple of 8 */
		pos += (fixed + name + 8) & ~(size_t)7;
		if (pos > len)
			return 0;
	}
	return pos;
}

/* git's offset varint of index version 4, at *p, which moves past it. */
static size_t varint(const unsigned char **p, const unsigned char *end)
{
	size_t v;

	if (*p >= end)
		return (size_t)-1;
	v = **p & 127;
	while (*(*p)++ & 128) {
		if (*p >= end)
			return (size_t)-1;
		v = ((v + 1) << 7) + (**p & 127);
	}
	return v;
}

/* Whether c has an extension sig after its entries, which end at pos. */
static bool has_ext(const unsigned char *d, size_t len, size_t pos,
		    size_t hashlen, const char *sig)
{
	while (pos + 8 <= len - hashlen) {
		if (!memcmp(d + pos, sig, 4))
			return true;
		pos += 8 + be32(d + pos + 4);
	}
	return false;
}

/*
 * The entry at pos into e, prev the name before it (version 4). Returns
 * where the next one starts, 0 for an entry not well-formed.
 */
static size_t one_entry(const unsigned char *d, size_t len, size_t pos,
			uint32_t ver, size_t hashlen, struct strbuf *prev,
			struct ientry *e)
{
	size_t fixed = 40 + hashlen + 2, name;
	unsigned flags, xflags = 0;

	if (pos + fixed > len)
		return 0;
	flags = (unsigned)d[pos + 40 + hashlen] << 8 |
		d[pos + 40 + hashlen + 1];
	if (ver >= 3 && (flags & 0x4000)) {
		if (pos + fixed + 2 > len)
			return 0;
		xflags = (unsigned)d[pos + fixed] << 8 | d[pos + fixed + 1];
		fixed += 2;
	}
	e->mode = be32(d + pos + 24);
	/* a folder of a sparse index has no place in a tree of files */
	if ((e->mode & 0170000) == 0040000)
		return 0;
	e->oid = d + pos + 40;
	e->stage = (flags >> 12) & 3;
	e->ita = (xflags & 0x2000) != 0;
	if (ver == 4) {
		const unsigned char *p = d + pos + fixed, *z;
		size_t strip = varint(&p, d + len);

		z = p < d + len ? memchr(p, 0, (size_t)(d + len - p)) : NULL;
		if (!z || strip > prev->len)
			return 0;
		prev->len -= strip;
		sb_add(prev, (const char *)p, (size_t)(z - p));
		e->name = sb_str(prev);
		e->namelen = prev->len;
		return (size_t)(z + 1 - d);
	}
	name = flags & 0xfff;
	if (name == 0xfff) {
		const unsigned char *z =
			memchr(d + pos + fixed, 0, len - pos - fixed);

		if (!z)
			return 0;
		name = (size_t)(z - (d + pos + fixed));
	}
	if (pos + fixed + name > len)
		return 0;
	e->name = (const char *)d + pos + fixed;
	e->namelen = name;
	/* padded with 1 to 8 NULs to a multiple of 8 */
	pos += (fixed + name + 8) & ~(size_t)7;
	return pos > len ? 0 : pos;
}

int iwalk_start(struct iwalk *w, const char *data, size_t len, size_t hashlen)
{
	const unsigned char *d = (const unsigned char *)data;
	size_t end;

	/* no buffer for prev until a name of version 4 */
	memset(w, 0, sizeof(*w));
	if (len < 12 + hashlen || memcmp(d, "DIRC", 4))
		return -1;
	w->ver = be32(d + 4);
	if (w->ver < 2 || w->ver > 4)
		return -1;
	end = entries_end(d, len, w->ver, be32(d + 8), hashlen);
	/* the entries of a split index are in another file */
	if (!end || has_ext(d, len, end, hashlen, "link"))
		return -1;
	w->d = d;
	w->len = len;
	w->pos = 12;
	w->hashlen = hashlen;
	w->left = be32(d + 8);
	return 0;
}

int iwalk_next(struct iwalk *w)
{
	if (!w->left)
		return 0;
	w->pos = one_entry(w->d, w->len, w->pos, w->ver, w->hashlen, &w->prev,
			   &w->e);
	if (!w->pos) {
		w->left = 0;
		return -1;
	}
	w->left--;
	return 1;
}

void iwalk_end(struct iwalk *w)
{
	sb_release(&w->prev);
}

const unsigned char *index_ext(const char *data, size_t len, size_t hashlen,
			       const char *sig, size_t *size)
{
	const unsigned char *d = (const unsigned char *)data;
	size_t pos, end;
	uint32_t ver;

	if (len < 12 + hashlen || memcmp(d, "DIRC", 4))
		return NULL;
	ver = be32(d + 4);
	if (ver < 2 || ver > 4)
		return NULL;
	pos = entries_end(d, len, ver, be32(d + 8), hashlen);
	if (!pos)
		return NULL;
	end = len - hashlen;
	while (pos + 8 <= end) {
		uint32_t n = be32(d + pos + 4);

		if (pos + 8 + n > end)
			return NULL;
		if (!memcmp(d + pos, sig, 4)) {
			*size = n;
			return d + pos + 8;
		}
		pos += 8 + n;
	}
	return NULL;
}

bool index_root_tree(const char *data, size_t len, size_t hashlen, char *hex)
{
	const unsigned char *t, *nl;
	size_t size, i;

	t = index_ext(data, len, hashlen, "TREE", &size);
	/* the root first: "" NUL "<entries> <subtrees>" LF <oid> */
	if (!t || !size || t[0])
		return false;
	nl = memchr(t, '\n', size);
	if (!nl || t[1] == '-' || (size_t)(nl + 1 - t) + hashlen > size)
		return false;
	for (i = 0; i < hashlen; i++) {
		hex[2 * i] = "0123456789abcdef"[nl[1 + i] >> 4];
		hex[2 * i + 1] = "0123456789abcdef"[nl[1 + i] & 15];
	}
	hex[2 * hashlen] = '\0';
	return true;
}
