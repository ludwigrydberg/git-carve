// SPDX-License-Identifier: MIT
/* A mark of the state of the repository, for the test flag check-undo. */
#include "base/statemark.h"

#include <stdlib.h>
#include <sys/stat.h>

char *repo_state_mark(struct repo *r, const char *path, size_t *len)
{
	struct strbuf sb = STRBUF_INIT, st = STRBUF_INIT;
	struct strbuf head = STRBUF_INIT;
	char *idx = repo_index_stamp(r);
	struct stat f = { 0 };

	if (path)
		stat(path, &f);
	git_out(r, &head, "rev-parse", "-q", "--verify", "HEAD", NULL);
	git_out(r, &st, "status", "--porcelain", "-z", "--untracked-files=no",
		NULL);
	sb_addf(&sb, "%s %s %lld %lld ", sb_str(&head), idx ? idx : "",
		(long long)f.st_size, (long long)f.st_mtime);
	sb_add(&sb, sb_str(&st), st.len);
	free(idx);
	sb_release(&head);
	sb_release(&st);
	*len = sb.len;
	return sb_detach(&sb);
}
