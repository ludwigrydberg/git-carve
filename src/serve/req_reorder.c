// SPDX-License-Identifier: MIT
/*
 * drop-commit and move-commit: a whole commit of the series out of it or
 * to another place in it (ops/reorder.h), and the question before.
 */
#include "serve/requests.h"
#include "ops/reorder.h"

#include <string.h>

/* The plan of the request, onto only for move-commit. */
static int plan_of(struct repo *r, const struct json_obj *q, struct reorder *p)
{
	const char *op = json_get(q, "op"), *id = need_str(r, q, "commit");
	const char *onto = NULL;

	if (!id)
		return -1;
	if (op && !strcmp(op, "move-commit")) {
		onto = need_str(r, q, "onto");
		if (!onto)
			return -1;
	}
	return reorder_plan(r, id, onto, p);
}

int req_reorder(struct repo *r, const struct json_obj *q, struct strbuf *out)
{
	struct strbuf text = STRBUF_INIT;
	struct reorder p;
	int rc;

	rc = plan_of(r, q, &p);
	if (rc == 2) {
		/* where it is already: said, nothing done */
		add_msg(out, sb_str(&r->err));
		sb_reset(&r->err);
		return 0;
	}
	if (rc)
		return -1;
	rc = reorder_run(r, &p, &text);
	if (!rc)
		add_msg(out, text.buf);
	reorder_release(&p);
	sb_release(&text);
	return rc;
}

/*
 * The question with the series as it will be. None for a request that is
 * refused or changes nothing, which the request says itself.
 */
bool ask_reorder_req(struct repo *r, const struct json_obj *q, struct strbuf *a)
{
	struct reorder p;
	int rc = plan_of(r, q, &p);

	sb_reset(&r->err);
	if (rc)
		return false;
	reorder_predict(r, &p);
	reorder_question(&p, a);
	reorder_release(&p);
	return true;
}
