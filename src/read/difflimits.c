// SPDX-License-Identifier: MIT
#include "read/difflimits.h"
#include "base/catfile.h"
#include "base/config.h"
#include "base/indexfile.h"
#include "read/diffload.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

/*
 * carve.skipDiff, patterns of files whose diff is not loaded. Unset, it is
 * the tag files editors and code browsers generate. An empty value clears
 * the list up to there, as for git's options with several values.
 */
static void load_skip(struct repo *r, struct diff_limits *l)
{
	static const char *const defaults[] = {
		"tags",	 "TAGS",   "cscope.out", "cscope.*.out",
		"GTAGS", "GRTAGS", "GPATH",
	};
	struct strbuf out = STRBUF_INIT;
	const char *pos, *end, *line;
	size_t len, alloc = 0, i;

	if (!repo_config_all(r, "carve.skipDiff", true, &out)) {
		for (i = 0; i < ARRAY_SIZE(defaults); i++) {
			ALLOC_GROW(l->skip, l->nskip + 1, alloc);
			l->skip[l->nskip++] = xstrdup(defaults[i]);
		}
		return;
	}
	pos = sb_str(&out);
	end = pos + out.len;
	while ((line = next_line(&pos, end, &len))) {
		if (!len) {
			while (l->nskip)
				free(l->skip[--l->nskip]);
			continue;
		}
		ALLOC_GROW(l->skip, l->nskip + 1, alloc);
		l->skip[l->nskip++] = xstrndup(line, len);
	}
	sb_release(&out);
}

void diff_limits_load(struct repo *r, struct diff_limits *l)
{
	diff_limits_release(l);
	l->lines =
		repo_config_range(r, "carve.diffLimit", 100000, 0, 1000000000L);
	l->file_size = repo_config_range(r, "carve.maxFileSize", 5L << 20, 0,
					 LONG_MAX);
	load_skip(r, l);
}

void diff_limits_release(struct diff_limits *l)
{
	size_t i;

	for (i = 0; i < l->nskip; i++)
		free(l->skip[i]);
	free(l->skip);
	l->skip = NULL;
	l->nskip = 0;
}

long whole_file_size(struct repo *r, const char *path, char x, char y,
		     bool cached)
{
	struct strbuf spec = STRBUF_INIT;
	long n = -1;

	if (!cached && (y == '?' || y == 'A'))
		return worktree_size(path);
	if ((!cached && y == 'D') || (cached && x == 'A'))
		return index_size(r, path);
	if (cached && x == 'D')
		sb_addf(&spec, "HEAD:%s", path);
	if (spec.len)
		n = repo_size(r, spec.buf);
	sb_release(&spec);
	return n;
}

static void human_size(long n, char *buf, size_t len)
{
	if (n >= 1 << 20)
		snprintf(buf, len, "%.1f MB", (double)n / (1 << 20));
	else
		snprintf(buf, len, "%ld KB", (n + 1023) / 1024);
}

bool diff_skip_note(const struct diff_limits *l, const char *path, long size,
		    struct strbuf *out)
{
	char human[32];

	if (path_matches(path, l->skip, l->nskip)) {
		sb_adds(out,
			"(not loaded: carve.skipDiff names it; "
			"{load-diff} loads it, {ignore} ignores the file)");
		return true;
	}
	if (l->file_size <= 0 || size <= l->file_size)
		return false;
	human_size(size, human, sizeof(human));
	sb_addf(out,
		"(a whole file of %s, over carve.maxFileSize: "
		"{load-diff} loads it, {stage} takes the whole file)",
		human);
	return true;
}

void diff_limit_note(const struct diff_limits *l, struct strbuf *out)
{
	sb_addf(out,
		"(diff of more than %ld lines, over carve.diffLimit; {stage} "
		"takes the whole file, {load-diff} loads it anyway)",
		l->lines);
}
