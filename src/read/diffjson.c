// SPDX-License-Identifier: MIT
/* A diff for editors: its id and its rows as JSON. */
#include "read/diffjson.h"
#include "base/json.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* FNV-1a, 64 bits */
static void hash_add(uint64_t *h, const void *p, size_t len)
{
	const unsigned char *s = p;
	size_t i;

	for (i = 0; i < len; i++) {
		*h ^= s[i];
		*h *= 1099511628211ULL;
	}
}

void fdiff_id(const struct fdiff *fd, char *out)
{
	uint64_t h = 14695981039346656037ULL;
	size_t i, j;

	hash_add(&h, &fd->binary, sizeof(fd->binary));
	hash_add(&h, &fd->mode_change, sizeof(fd->mode_change));
	for (i = 0; i < fd->nhunks; i++)
		for (j = 0; j < fd->hunks[i].nlines; j++) {
			const struct dline *d = &fd->hunks[i].lines[j];
			char head[48];
			int n;

			if (d->op == ' ')
				continue;
			n = snprintf(head, sizeof(head), "%c%d %d %zu%c", d->op,
				     d->old_no, d->new_no, d->len,
				     d->no_eol ? '!' : '.');
			hash_add(&h, head, (size_t)n);
			hash_add(&h, d->text, d->len);
		}
	snprintf(out, FDIFF_ID_LEN + 1, "%016llx", (unsigned long long)h);
}

void fdiffs_id(const struct fdiff *fds, size_t n, char *out)
{
	uint64_t h = 14695981039346656037ULL;
	char id[FDIFF_ID_LEN + 1];
	size_t i;

	for (i = 0; i < n; i++) {
		const char *p = fds[i].new_path ? fds[i].new_path :
						  fds[i].old_path;

		hash_add(&h, p, strlen(p) + 1);
		fdiff_id(&fds[i], id);
		hash_add(&h, id, FDIFF_ID_LEN);
	}
	snprintf(out, FDIFF_ID_LEN + 1, "%016llx", (unsigned long long)h);
}

void diff_json(const struct fdiff *fd, const char *path, const char *note,
	       struct strbuf *out)
{
	char id[FDIFF_ID_LEN + 1];
	const char *why = NULL;
	size_t i, j;

	fdiff_id(fd, id);
	sb_adds(out, "{\"path\":");
	json_add_str(out, path, strlen(path));
	json_add_field(out, "id", id, FDIFF_ID_LEN);
	sb_addf(out, ",\"lineops\":%s",
		fdiff_line_ops(fd, &why) ? "true" : "false");
	if (why)
		json_add_field(out, "why", why, strlen(why));
	if (note)
		json_add_field(out, "note", note, strlen(note));
	sb_adds(out, ",\"head\":[");
	for (i = 0; i < fd->nhdr; i++) {
		if (i)
			sb_addch(out, ',');
		json_add_str(out, fd->hdr[i], strlen(fd->hdr[i]));
	}
	sb_adds(out, "],\"hunks\":[");
	for (i = 0; i < fd->nhunks; i++) {
		const struct hunk *h = &fd->hunks[i];

		sb_addf(out, "%s{\"old\":[%d,%d],\"new\":[%d,%d]", i ? "," : "",
			h->old_start, h->old_count, h->new_start, h->new_count);
		json_add_field(out, "section", h->section, strlen(h->section));
		sb_adds(out, ",\"rows\":[");
		for (j = 0; j < h->nlines; j++) {
			const struct dline *d = &h->lines[j];

			sb_addf(out, "%s[\"%c\",%d,%d,", j ? "," : "", d->op,
				d->old_no, d->new_no);
			json_add_str(out, d->text, d->len);
			sb_addf(out, ",%d]", d->no_eol);
		}
		sb_adds(out, "]}");
	}
	sb_adds(out, "]}");
}
