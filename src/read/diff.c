// SPDX-License-Identifier: MIT
#include "read/diff.h"

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char *unquote_path(const char *s, size_t len)
{
	struct strbuf sb = STRBUF_INIT;
	size_t i;

	if (len < 2 || s[0] != '"' || s[len - 1] != '"')
		return xstrndup(s, len);
	for (i = 1; i + 1 < len; i++) {
		char c = s[i];

		if (c != '\\' || i + 2 >= len) {
			sb_addch(&sb, c);
			continue;
		}
		c = s[++i];
		switch (c) {
		case 'a':
			sb_addch(&sb, '\a');
			break;
		case 'b':
			sb_addch(&sb, '\b');
			break;
		case 't':
			sb_addch(&sb, '\t');
			break;
		case 'n':
			sb_addch(&sb, '\n');
			break;
		case 'v':
			sb_addch(&sb, '\v');
			break;
		case 'f':
			sb_addch(&sb, '\f');
			break;
		case 'r':
			sb_addch(&sb, '\r');
			break;
		case '0':
		case '1':
		case '2':
		case '3':
			if (i + 2 < len - 1 + 1 && s[i + 1] >= '0' &&
			    s[i + 1] <= '7' && s[i + 2] >= '0' &&
			    s[i + 2] <= '7') {
				sb_addch(&sb, (char)(((c - '0') << 6) |
						     ((s[i + 1] - '0') << 3) |
						     (s[i + 2] - '0')));
				i += 2;
				break;
			}
			sb_addch(&sb, c);
			break;
		default:
			sb_addch(&sb, c);
			break;
		}
	}
	return sb_detach(&sb);
}

static bool needs_quote(const char *path)
{
	const unsigned char *p;

	for (p = (const unsigned char *)path; *p; p++)
		if (*p < 0x20 || *p == 0x7f || *p == '"' || *p == '\\')
			return true;
	return false;
}

void quote_path(struct strbuf *sb, const char *path)
{
	const unsigned char *p;

	if (!needs_quote(path)) {
		sb_adds(sb, path);
		return;
	}
	sb_addch(sb, '"');
	for (p = (const unsigned char *)path; *p; p++) {
		switch (*p) {
		case '"':
			sb_adds(sb, "\\\"");
			break;
		case '\\':
			sb_adds(sb, "\\\\");
			break;
		case '\a':
			sb_adds(sb, "\\a");
			break;
		case '\b':
			sb_adds(sb, "\\b");
			break;
		case '\t':
			sb_adds(sb, "\\t");
			break;
		case '\n':
			sb_adds(sb, "\\n");
			break;
		case '\v':
			sb_adds(sb, "\\v");
			break;
		case '\f':
			sb_adds(sb, "\\f");
			break;
		case '\r':
			sb_adds(sb, "\\r");
			break;
		default:
			if (*p < 0x20 || *p == 0x7f)
				sb_addf(sb, "\\%03o", *p);
			else
				sb_addch(sb, (char)*p);
		}
	}
	sb_addch(sb, '"');
}

/*
 * Parse the name in a "--- a/foo" / "+++ b/foo" line. Returns NULL for
 * /dev/null. Git appends a TAB when the name contains a space.
 */
static char *parse_name(const char *s, size_t len)
{
	char *name, *res;

	if (len && s[len - 1] == '\t')
		len--;
	if (len == 9 && !memcmp(s, "/dev/null", 9))
		return NULL;
	name = unquote_path(s, len);
	if ((name[0] == 'a' || name[0] == 'b') && name[1] == '/') {
		res = xstrdup(name + 2);
		free(name);
		return res;
	}
	return name;
}

/* Names from "diff --git a/X b/Y" when both are equal (no rename). */
static void parse_git_line(struct fdiff *fd, const char *s, size_t len)
{
	size_t n;

	if (len && s[0] == '"') {
		/* "a/..." "b/..." or mixed. Find the end of the first. */
		size_t i = 1;

		while (i < len && s[i] != '"') {
			if (s[i] == '\\')
				i++;
			i++;
		}
		if (i >= len)
			return;
		free(fd->old_path);
		fd->old_path = parse_name(s, i + 1);
		if (i + 2 < len) {
			free(fd->new_path);
			fd->new_path = parse_name(s + i + 2, len - i - 2);
		}
		return;
	}
	if (len < 5 || (len - 5) % 2)
		return;
	n = (len - 5) / 2;
	if (memcmp(s, "a/", 2) || memcmp(s + 2 + n, " b/", 3) ||
	    memcmp(s + 2, s + 5 + n, n))
		return;
	free(fd->old_path);
	free(fd->new_path);
	fd->old_path = xstrndup(s + 2, n);
	fd->new_path = xstrndup(s + 2, n);
}

static int parse_range(const char **p, int *start, int *count)
{
	if (parse_int(*p, p, start))
		return -1;
	*count = 1;
	if (**p == ',') {
		(*p)++;
		if (parse_int(*p, p, count))
			return -1;
	}
	return 0;
}

static int parse_hunk_header(const char *s, size_t len, struct hunk *h)
{
	char *line = xstrndup(s, len);
	const char *p = line + 3, *end;
	int rc = -1;

	/* "@@ -a[,b] +c[,d] @@[ section]" */
	if (p[0] != '-')
		goto out;
	p++;
	if (parse_range(&p, &h->old_start, &h->old_count))
		goto out;
	if (p[0] != ' ' || p[1] != '+')
		goto out;
	p += 2;
	if (parse_range(&p, &h->new_start, &h->new_count))
		goto out;
	if (strncmp(p, " @@", 3))
		goto out;
	p += 3;
	if (*p == ' ')
		p++;
	end = line + len;
	h->section = xstrndup(p, (size_t)(end - p));
	rc = 0;
out:
	free(line);
	return rc;
}

static void hdr_push(struct fdiff *fd, size_t *alloc, const char *s, size_t len)
{
	ALLOC_GROW(fd->hdr, fd->nhdr + 1, *alloc);
	fd->hdr[fd->nhdr++] = xstrndup(s, len);
}

void fdiff_free(struct fdiff *fd)
{
	size_t i;

	if (!fd)
		return;
	for (i = 0; i < fd->nhdr; i++)
		free(fd->hdr[i]);
	free(fd->hdr);
	for (i = 0; i < fd->nhunks; i++) {
		free(fd->hunks[i].section);
		free(fd->hunks[i].lines);
	}
	free(fd->hunks);
	free(fd->old_path);
	free(fd->new_path);
	free(fd->raw);
	memset(fd, 0, sizeof(*fd));
}

void fdiff_dup(const struct fdiff *src, struct fdiff *dst)
{
	size_t i, j, total = 0;
	char *p;

	*dst = *src;
	dst->hdr = xcalloc(src->nhdr + 1, sizeof(*dst->hdr));
	for (i = 0; i < src->nhdr; i++)
		dst->hdr[i] = xstrdup(src->hdr[i]);
	dst->old_path = src->old_path ? xstrdup(src->old_path) : NULL;
	dst->new_path = src->new_path ? xstrdup(src->new_path) : NULL;
	/* the lines' text in a buffer of its own (src's may be shared) */
	for (i = 0; i < src->nhunks; i++)
		for (j = 0; j < src->hunks[i].nlines; j++)
			total += src->hunks[i].lines[j].len + 1;
	dst->raw = p = xmalloc(total + 1);
	dst->hunks = xcalloc(src->nhunks + 1, sizeof(*dst->hunks));
	for (i = 0; i < src->nhunks; i++) {
		const struct hunk *h = &src->hunks[i];
		struct hunk *d = &dst->hunks[i];

		*d = *h;
		d->section = xstrdup(h->section ? h->section : "");
		d->lines = xcalloc(h->nlines + 1, sizeof(*d->lines));
		for (j = 0; j < h->nlines; j++) {
			d->lines[j] = h->lines[j];
			memcpy(p, h->lines[j].text, h->lines[j].len);
			d->lines[j].text = p;
			p += h->lines[j].len;
			*p++ = '\0';
		}
	}
	*p = '\0';
}

char *fdiff_blob(const struct fdiff *fd, bool new_side)
{
	size_t i;

	for (i = 0; fd && i < fd->nhdr; i++) {
		const char *h = fd->hdr[i], *dots;

		if (strncmp(h, "index ", 6) || !(dots = strstr(h, "..")))
			continue;
		if (!new_side)
			return xstrndup(h + 6, dots - (h + 6));
		dots += 2;
		return xstrndup(dots, strcspn(dots, " \n"));
	}
	return NULL;
}

void fdiff_free_array(struct fdiff *fd, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		fdiff_free(&fd[i]);
	free(fd);
}

static int perr(struct strbuf *err, int lineno, const char *msg)
{
	if (err)
		sb_addf(err, "diff parse error at line %d: %s", lineno, msg);
	return -1;
}

/*
 * Whether hunk h is not where a hunk can be: a side with lines starts at
 * line 1 or later, and a hunk after another (after) starts past its end,
 * where *old_no and *new_no are. Else they become h's first lines.
 */
static bool hunk_misplaced(const struct hunk *h, bool after, int *old_no,
			   int *new_no)
{
	int first_old = h->old_count ? h->old_start : h->old_start + 1;
	int first_new = h->new_count ? h->new_start : h->new_start + 1;

	if ((h->old_count && h->old_start < 1) ||
	    (h->new_count && h->new_start < 1) ||
	    (after && (first_old < *old_no || first_new < *new_no)))
		return true;
	*old_no = first_old;
	*new_no = first_new;
	return false;
}

int diff_parse(const char *buf, size_t len, struct fdiff **out, size_t *nout,
	       struct strbuf *err)
{
	int old_left = 0, new_left = 0, old_no = 0, new_no = 0, lineno = 0;
	size_t nfiles = 0, afiles = 0, ahdr = 0, alines = 0, ahunks = 0;
	struct fdiff *files = NULL, *fd = NULL;
	const char *pos, *end, *l;
	bool in_binary = false;
	struct hunk *h = NULL;
	const char *msg;
	char *raw;
	size_t ll;

	/*
	 * Every file shares one copy of the input. Only the first file
	 * owns it (fdiff.raw), and later ones point into it through
	 * dline.text.
	 */
	raw = xmalloc(len + 1);
	if (len)
		memcpy(raw, buf, len);
	raw[len] = '\0';
	pos = raw;
	end = raw + len;

	while ((l = next_line(&pos, end, &ll))) {
		lineno++;
		if (mem_starts_with(l, ll, "diff --git ") ||
		    mem_starts_with(l, ll, "diff --cc ") ||
		    mem_starts_with(l, ll, "diff --combined ")) {
			if (h && (old_left || new_left))
				goto truncated;
			ALLOC_GROW(files, nfiles + 1, afiles);
			fd = &files[nfiles++];
			memset(fd, 0, sizeof(*fd));
			ahdr = ahunks = 0;
			h = NULL;
			in_binary = false;
			hdr_push(fd, &ahdr, l, ll);
			if (!mem_starts_with(l, ll, "diff --git "))
				fd->combined = true;
			else
				parse_git_line(fd, l + 11, ll - 11);
			continue;
		}
		/*
		 * git diff --cached during a merge names each unmerged path
		 * so, on a line of no file's
		 */
		if (mem_starts_with(l, ll, "* Unmerged path "))
			continue;
		if (!fd)
			continue; /* junk before the first diff */
		if (in_binary)
			continue;
		if (h && (old_left || new_left)) {
			char op = ll ? l[0] : ' ';
			struct dline *d;

			if (ll && l[0] == '\\') {
				if (!h->nlines) {
					msg = "stray '\\'";
					goto fail;
				}
				h->lines[h->nlines - 1].no_eol = true;
				continue;
			}
			if (op != ' ' && op != '+' && op != '-') {
				msg = "bad hunk line";
				goto fail;
			}
			ALLOC_GROW(h->lines, h->nlines + 1, alines);
			d = &h->lines[h->nlines++];
			memset(d, 0, sizeof(*d));
			d->op = op;
			d->text = ll ? l + 1 : l;
			d->len = ll ? ll - 1 : 0;
			if (op != '+') {
				if (!old_left)
					goto overflow;
				old_left--;
				d->old_no = old_no++;
			}
			if (op != '-') {
				if (!new_left)
					goto overflow;
				new_left--;
				d->new_no = new_no++;
			}
			continue;
		}
		if (h && ll && l[0] == '\\') {
			/* "\ No newline" after the last line of a hunk */
			if (!h->nlines) {
				msg = "stray '\\'";
				goto fail;
			}
			h->lines[h->nlines - 1].no_eol = true;
			continue;
		}
		if (fd->combined && mem_starts_with(l, ll, "@@@")) {
			/*
			 * skip to the next file, this one cannot be edited
			 * by line
			 */
			in_binary = true;
			continue;
		}
		if (mem_starts_with(l, ll, "@@ ")) {
			if (fd->combined)
				continue;
			ALLOC_GROW(fd->hunks, fd->nhunks + 1, ahunks);
			h = &fd->hunks[fd->nhunks++];
			memset(h, 0, sizeof(*h));
			alines = 0;
			if (parse_hunk_header(l, ll, h) ||
			    hunk_misplaced(h, fd->nhunks > 1, &old_no,
					   &new_no)) {
				msg = "bad hunk header";
				goto fail;
			}
			old_left = h->old_count;
			new_left = h->new_count;
			continue;
		}
		if (h) {
			if (fd->combined)
				continue;
			msg = "unexpected line after hunk";
			goto fail;
		}
		/* extended header */
		hdr_push(fd, &ahdr, l, ll);
		if (mem_starts_with(l, ll, "new file mode ")) {
			fd->is_new = true;
		} else if (mem_starts_with(l, ll, "deleted file mode ")) {
			fd->is_deleted = true;
		} else if (mem_starts_with(l, ll, "old mode ") ||
			   mem_starts_with(l, ll, "new mode ")) {
			fd->mode_change = true;
		} else if (mem_starts_with(l, ll, "rename from ")) {
			fd->is_rename = true;
			free(fd->old_path);
			fd->old_path = unquote_path(l + 12, ll - 12);
		} else if (mem_starts_with(l, ll, "rename to ")) {
			fd->is_rename = true;
			free(fd->new_path);
			fd->new_path = unquote_path(l + 10, ll - 10);
		} else if (mem_starts_with(l, ll, "--- ")) {
			free(fd->old_path);
			fd->old_path = parse_name(l + 4, ll - 4);
		} else if (mem_starts_with(l, ll, "+++ ")) {
			free(fd->new_path);
			fd->new_path = parse_name(l + 4, ll - 4);
		} else if (mem_starts_with(l, ll, "Binary files ")) {
			fd->binary = true;
		} else if (mem_starts_with(l, ll, "GIT binary patch")) {
			fd->binary = true;
			in_binary = true;
		}
	}
	if (h && (old_left || new_left))
		goto truncated;

	for (size_t i = 0; i < nfiles; i++) {
		fd = &files[i];
		if (fd->is_new && fd->old_path && !fd->is_rename) {
			free(fd->old_path);
			fd->old_path = NULL;
		}
		if (fd->is_deleted && fd->new_path) {
			free(fd->new_path);
			fd->new_path = NULL;
		}
		fd->mode_only = fd->mode_change && !fd->nhunks && !fd->binary &&
				!fd->is_rename;
	}
	if (nfiles)
		files[0].raw = raw;
	else
		free(raw);
	*out = files;
	*nout = nfiles;
	return 0;

overflow:
	msg = "hunk longer than its header says";
	goto fail;
truncated:
	msg = "hunk shorter than its header says";
fail:
	fdiff_free_array(files, nfiles);
	free(raw);
	return perr(err, lineno, msg);
}

bool fdiff_line_ops(const struct fdiff *fd, const char **why)
{
	const char *w = NULL;

	if (fd->combined)
		w = "unmerged path; resolve the conflict first";
	else if (fd->view_only)
		w = "whitespace is ignored in this view: line operations are "
		    "off";
	else if (fd->binary)
		w = "binary file: whole-file operations only";
	else if (fd->is_rename)
		w = "renamed file: whole-file operations only";
	else if (fd->is_deleted)
		w = "deleted file: whole-file operations only";
	else if (fd->mode_only)
		w = "mode change only: whole-file operations only";
	else if (!fd->nhunks)
		w = "no content changes: whole-file operations only";
	if (why)
		*why = w;
	return !w;
}

static void put_no(struct strbuf *sb, int no)
{
	if (no)
		sb_addf(sb, "%5d ", no);
	else
		sb_adds(sb, "      ");
}

void diff_annotate(const struct fdiff *fd, struct strbuf *out)
{
	const char *why;
	size_t i, j;

	for (i = 0; i < fd->nhdr; i++) {
		sb_adds(out, fd->hdr[i]);
		sb_addch(out, '\n');
	}
	if (!fdiff_line_ops(fd, &why))
		sb_addf(out, "# %s\n", why);
	if (fd->nhunks)
		sb_adds(out, "  old   new\n");
	for (i = 0; i < fd->nhunks; i++) {
		const struct hunk *h = &fd->hunks[i];

		sb_addf(out, "@@ -%d,%d +%d,%d @@%s%s\n", h->old_start,
			h->old_count, h->new_start, h->new_count,
			*h->section ? " " : "", h->section);
		for (j = 0; j < h->nlines; j++) {
			const struct dline *d = &h->lines[j];

			put_no(out, d->old_no);
			put_no(out, d->new_no);
			sb_addch(out, d->op);
			sb_add(out, d->text, d->len);
			sb_addch(out, '\n');
			if (d->no_eol)
				sb_adds(out, "            " NO_EOL_MARKER);
		}
	}
}
