// SPDX-License-Identifier: MIT
/*
 * The message of an undo entry's commit, which records the state after the
 * change, and reading it back.
 */
#include "ops/undo_entry.h"

#include <stdlib.h>
#include <string.h>

void undo_state_release(struct undo_state *st)
{
	size_t i;

	for (i = 0; i < st->nfiles; i++) {
		free(st->files[i].path);
		free(st->files[i].blob);
		free(st->files[i].mode);
	}
	free(st->files);
	free(st->head);
	free(st->index);
	free(st->stamp);
	free(st->stages);
	memset(st, 0, sizeof(*st));
}

void undo_format(const char *op, const char *what,
		 const struct undo_state *before,
		 const struct undo_state *after, int pending_seq,
		 struct strbuf *out)
{
	size_t i;

	if (!what)
		what = "";
	sb_addf(out, "carve undo: %s%s%s\n\nop %s\nwhat %s\n", op,
		*what ? " " : "", what, op, what);
	sb_addf(out, "before-head %s\n", before->head);
	if (after->stamp)
		sb_addf(out, "after-stamp %s\n", after->stamp);
	sb_addf(out, "after-head %s\nafter-index %s\n",
		after->head ? after->head : "-",
		after->index ? after->index : "-");
	/* file <before blob> <mode> <after blob> <mode> <path> */
	for (i = 0; i < before->nfiles && i < after->nfiles; i++)
		sb_addf(out, "file %s %s %s %s %s\n", before->files[i].blob,
			before->files[i].mode, after->files[i].blob,
			after->files[i].mode, before->files[i].path);
	for (i = 0; i < before->nfiles; i++)
		if (before->files[i].ita)
			sb_addf(out, "ita %s\n", before->files[i].path);
	if (before->stages && after->stages)
		sb_addf(out, "stages-before %s\nstages-after %s\n",
			before->stages, after->stages);
	if (pending_seq >= 0)
		sb_addf(out, "pending-seq %d\n", pending_seq);
}

static char *field(const char *l, size_t len, const char *key)
{
	size_t k = strlen(key);

	if (len > k && !strncmp(l, key, k) && l[k] == ' ')
		return xstrndup(l + k + 1, len - k - 1);
	return NULL;
}

static void set_field(char **dst, char *v)
{
	if (v) {
		free(*dst);
		*dst = v;
	}
}

/* "file <blob> <mode> <blob> <mode> <path>" into both states. */
static int parse_file(char *v, struct undo_entry *e)
{
	char *w[4], *p = v;
	int i;

	for (i = 0; i < 4; i++) {
		char *sp = strchr(p, ' ');

		if (!sp)
			return -1;
		*sp = '\0';
		w[i] = p;
		p = sp + 1;
	}
	e->before.files =
		xrealloc(e->before.files,
			 (e->before.nfiles + 1) * sizeof(struct undo_file));
	e->after.files =
		xrealloc(e->after.files,
			 (e->after.nfiles + 1) * sizeof(struct undo_file));
	e->before.files[e->before.nfiles++] =
		(struct undo_file){ xstrdup(p), xstrdup(w[0]), xstrdup(w[1]),
				    false };
	e->after.files[e->after.nfiles++] =
		(struct undo_file){ xstrdup(p), xstrdup(w[2]), xstrdup(w[3]),
				    false };
	return 0;
}

int undo_parse(const char *obj, size_t olen, struct undo_entry *e)
{
	const char *pos = obj, *end = obj + olen, *l;
	bool body = false;
	size_t len;
	char *v;

	memset(e, 0, sizeof(*e));
	e->pending_seq = -1;
	while ((l = next_line(&pos, end, &len))) {
		/* "patch:" and the patch itself, to the end */
		if (body && len == 6 && !strncmp(l, "patch:", 6)) {
			e->patch = xstrndup(pos, (size_t)(end - pos));
			break;
		}
		if (!body) {
			if (!len) {
				body = true;
				continue;
			}
			set_field(&e->before.index, field(l, len, "tree"));
			/* in older entries HEAD before is the first parent */
			if (!e->before.head)
				e->before.head = field(l, len, "parent");
			v = field(l, len, "committer");
			if (v) {
				/* "name <email> <time> <tz>" */
				char *gt = strrchr(v, '>');

				e->time = gt ? strtol(gt + 1, NULL, 10) : 0;
				free(v);
			}
			continue;
		}
		set_field(&e->op, field(l, len, "op"));
		set_field(&e->what, field(l, len, "what"));
		set_field(&e->before.head, field(l, len, "before-head"));
		set_field(&e->after.head, field(l, len, "after-head"));
		set_field(&e->after.index, field(l, len, "after-index"));
		set_field(&e->after.stamp, field(l, len, "after-stamp"));
		set_field(&e->before.stages, field(l, len, "stages-before"));
		set_field(&e->after.stages, field(l, len, "stages-after"));
		v = field(l, len, "patch-reverse");
		if (v) {
			e->patch_reverse = number_or(v, 0) != 0;
			free(v);
		}
		v = field(l, len, "patch-zero");
		if (v) {
			e->patch_zero = number_or(v, 0) != 0;
			free(v);
		}
		v = field(l, len, "ita");
		if (v) {
			size_t k;

			for (k = 0; k < e->before.nfiles; k++)
				if (!strcmp(e->before.files[k].path, v))
					e->before.files[k].ita = true;
			free(v);
		}
		v = field(l, len, "file");
		if (v) {
			int bad = parse_file(v, e);

			free(v);
			if (bad) {
				undo_entry_release(e);
				return -1;
			}
		}
		v = field(l, len, "pending-seq");
		if (v) {
			e->pending_seq = (int)number_or(v, -1);
			free(v);
		}
	}
	if (!e->what)
		e->what = xstrdup("");
	if (!e->before.head)
		e->before.head = xstrdup("-");
	if (!e->before.index || !e->op || !e->after.head || !e->after.index) {
		undo_entry_release(e);
		return -1;
	}
	if (!strcmp(e->after.index, "-")) {
		free(e->after.index);
		e->after.index = NULL;
	}
	return 0;
}

void undo_entry_release(struct undo_entry *e)
{
	free(e->patch);
	free(e->ref);
	free(e->op);
	free(e->what);
	undo_state_release(&e->before);
	undo_state_release(&e->after);
	memset(e, 0, sizeof(*e));
}

void undo_list_free(struct undo_entry *e, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		undo_entry_release(&e[i]);
	free(e);
}

void undo_words(const char *done, struct strbuf *out)
{
	if (starts_with(done, "fixup-to "))
		sb_addf(out, "the move of %s", done + strlen("fixup-to "));
	else
		sb_adds(out, done);
}
