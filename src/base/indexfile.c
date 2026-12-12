// SPDX-License-Identifier: MIT
/*
 * Reading an index file of git (see indexfile.h), versions 2 to 4: its
 * entries in place and its extensions.
 */
#include "base/indexfile.h"
#include "base/catfile.h"
#include "base/git.h"
#include "base/gitver.h"
#include "base/revs.h"
#include "base/spawn.h"
#include "base/testpoint.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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

static int path_cmp(const void *a, const void *b)
{
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Whether name (len bytes) is one of the paths sorted, or in a folder of them. */
static bool wanted(const char *const *sorted, size_t n, const char *name,
		   size_t len, struct strbuf *tmp)
{
	size_t i;

	if (!sorted)
		return true;
	sb_reset(tmp);
	sb_add(tmp, name, len);
	/* the name itself, then each folder it is in */
	for (i = len; i > 0; i--) {
		if (i < len && tmp->buf[i] != '/')
			continue;
		tmp->buf[i] = '\0';
		if (bsearch(&tmp->buf, sorted, n, sizeof(*sorted), path_cmp))
			return true;
	}
	return false;
}

/*
 * What index_list lists: the entries of paths (every one for n 0), or
 * only the intent-to-add ones, each ended by term.
 */
struct ilist {
	const char *const *paths;
	size_t n;
	bool ita;
	char term;
};

/* The walk of index_ls and index_ita over data, with what each wants. */
static int index_list(const char *data, size_t len, size_t hashlen,
		      const struct ilist *q, struct strbuf *out)
{
	struct strbuf tmp = STRBUF_INIT;
	const char **sorted = NULL;
	int got, rc = 0;
	struct iwalk w;
	struct stat st;
	size_t i;

	if (iwalk_start(&w, data, len, hashlen))
		return -1;
	if (q->n) {
		sorted = xcalloc(q->n, sizeof(*sorted));
		for (i = 0; i < q->n; i++)
			sorted[i] = q->paths[i];
		qsort(sorted, q->n, sizeof(*sorted), path_cmp);
	}
	while ((got = iwalk_next(&w)) > 0) {
		const struct ientry *e = &w.e;

		if ((q->ita && !e->ita) ||
		    !wanted(sorted, q->n, e->name, e->namelen, &tmp))
			continue;
		if (q->ita) {
			/* as diff-files: a file gone or a folder now is no A */
			sb_reset(&tmp);
			sb_add(&tmp, e->name, e->namelen);
			if (lstat(tmp.buf, &st) || S_ISDIR(st.st_mode))
				continue;
			sb_add(out, e->name, e->namelen);
			sb_addch(out, '\0');
			continue;
		}
		sb_addf(out, "%06o ", (unsigned)e->mode);
		for (i = 0; i < hashlen; i++) {
			sb_addch(out, "0123456789abcdef"[e->oid[i] >> 4]);
			sb_addch(out, "0123456789abcdef"[e->oid[i] & 15]);
		}
		sb_addf(out, " %u\t", e->stage);
		sb_add(out, e->name, e->namelen);
		sb_addch(out, q->term);
	}
	if (got < 0)
		rc = -1;
	iwalk_end(&w);
	free(sorted);
	sb_release(&tmp);
	return rc;
}

/* CE_INTENT_TO_ADD of git's cache.h, as ls-files --debug shows it */
#define CE_ITA_FLAG 0x20000000UL

/*
 * The intent-to-add paths of git ls-files --debug -z in dbg, which are
 * there as files, into out as diff-files --name-only -z lists them. Each
 * path ends in a NUL and its lines follow, the last "  size: N\tflags: X".
 */
static int ita_from_debug(const struct strbuf *dbg, struct strbuf *out)
{
	const char *p = sb_str(dbg), *end = p + dbg->len;
	struct strbuf name = STRBUF_INIT;
	struct stat st;

	while (p < end) {
		const char *nul = memchr(p, '\0', (size_t)(end - p));
		const char *f, *eol;
		unsigned long flags;
		char *stop;

		if (!nul)
			break;
		sb_reset(&name);
		sb_add(&name, p, (size_t)(nul - p));
		/* the lines up to the next path's NUL, or the end's */
		f = strstr(nul + 1, "\tflags: ");
		eol = f ? strchr(f, '\n') : NULL;
		if (!eol) {
			sb_release(&name);
			return -1;
		}
		errno = 0;
		flags = strtoul(f + 8, &stop, 16);
		if (errno || stop != eol) {
			sb_release(&name);
			return -1;
		}
		/* as diff-files: a file gone or a folder now is no A */
		if ((flags & CE_ITA_FLAG) && !lstat(name.buf, &st) &&
		    !S_ISDIR(st.st_mode)) {
			sb_add(out, name.buf, name.len);
			sb_addch(out, '\0');
		}
		p = eol + 1;
	}
	sb_release(&name);
	return 0;
}

/* What git ls-files -s or git diff-files says for q, added to out. */
static int ask_git(struct repo *r, const struct ilist *q, struct strbuf *out)
{
	bool old_ita = q->ita && !git_can(r, GIT_DIFF_FILES_ITA);
	struct strbuf dbg = STRBUF_INIT;
	struct argv a = ARGV_INIT;
	size_t i;
	int rc;

	argv_pushl(&a, "--literal-pathspecs", NULL);
	if (old_ita)
		argv_pushl(&a, "ls-files", "--debug", "-z", NULL);
	else if (q->ita)
		argv_pushl(&a, "diff-files", "--name-only", "--diff-filter=A",
			   "-z", NULL);
	else
		argv_pushl(&a, GIT_PLAIN, "ls-files", "-s", NULL);
	if (!q->ita && !q->term)
		argv_push(&a, "-z");
	argv_push(&a, "--");
	for (i = 0; i < q->n; i++)
		argv_push(&a, q->paths[i]);
	rc = git_argv(r, &a, old_ita ? &dbg : out, NULL);
	argv_clear(&a);
	if (!rc && old_ita && ita_from_debug(&dbg, out))
		rc = repo_err(r, "cannot read git ls-files --debug");
	sb_release(&dbg);
	return rc;
}

/* Dies unless out (from was on) is what git says, for the tests. */
static void check_list(struct repo *r, const struct ilist *q,
		       const struct strbuf *out, size_t was)
{
	struct strbuf want = STRBUF_INIT;

	if (ask_git(r, q, &want))
		die("cannot check the index read in place");
	if (want.len != out->len - was ||
	    memcmp(sb_str(&want), sb_str(out) + was, want.len))
		die("the index read in place is\n%.*s\nnot\n%s",
		    (int)(out->len - was), sb_str(out) + was, sb_str(&want));
	sb_release(&want);
}

/*
 * index_list of the index file now (none when there is no file), git for
 * an index the walk does not read.
 */
static int index_file_list(struct repo *r, const struct ilist *q,
			   struct strbuf *out)
{
	struct strbuf data = STRBUF_INIT;
	char *path = repo_index_path(r);
	size_t was = out->len;
	int rc = -1;

	if (path && !read_file(path, &data))
		rc = index_list(data.buf, data.len,
				strlen(repo_empty_tree(r)) / 2, q, out);
	else if (path && errno == ENOENT)
		rc = 0;
	if (rc) {
		sb_setlen(out, was);
		rc = ask_git(r, q, out);
	} else if (test_flag("check-index-read")) {
		check_list(r, q, out, was);
	}
	free(path);
	sb_release(&data);
	return rc;
}

int index_ls(struct repo *r, const char *const *paths, size_t n, char term,
	     struct strbuf *out)
{
	struct ilist q = { paths, n, false, term };

	return index_file_list(r, &q, out);
}

int index_ita(struct repo *r, const char *const *paths, size_t n,
	      struct strbuf *out)
{
	struct ilist q = { paths, n, true, '\0' };

	return index_file_list(r, &q, out);
}

int index_entry_of(struct repo *r, const char *path, struct strbuf *line)
{
	char *stamp = repo_index_stamp(r);
	int rc;

	/* the same index file as last time, asked for the same path */
	if (stamp && r->ie_stamp && !strcmp(stamp, r->ie_stamp) && r->ie_path &&
	    !strcmp(path, r->ie_path)) {
		free(stamp);
		if (line)
			sb_add(line, r->ie_line.buf ? r->ie_line.buf : "",
			       r->ie_line.len);
		return r->ie_line.len > 0;
	}
	free(r->ie_stamp);
	free(r->ie_path);
	r->ie_stamp = r->ie_path = NULL;
	sb_reset(&r->ie_line);
	if (index_ls(r, &path, 1, '\n', &r->ie_line)) {
		free(stamp);
		sb_reset(&r->ie_line);
		return -1;
	}
	rc = r->ie_line.len > 0;
	if (line)
		sb_add(line, sb_str(&r->ie_line), r->ie_line.len);
	r->ie_stamp = stamp;
	r->ie_path = stamp ? xstrdup(path) : NULL;
	return rc;
}

long index_size(struct repo *r, const char *path)
{
	struct strbuf e = STRBUF_INIT;
	const char *sp;
	long n = -1;

	/* the blob id from the ls-files answer kept */
	if (index_entry_of(r, path, &e) == 1 &&
	    (sp = strchr(sb_str(&e), ' '))) {
		char *oid = xstrndup(sp + 1, strcspn(sp + 1, " "));

		n = repo_size(r, oid);
		free(oid);
	}
	sb_release(&e);
	return n;
}
