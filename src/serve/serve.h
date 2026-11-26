/* SPDX-License-Identifier: MIT */
#ifndef CARVE_SERVE_H
#define CARVE_SERVE_H

#include <stdio.h>

#include "base/git.h"
#include "base/json.h"
#include "shared/optable.h"

/*
 * git-carve-serve, the frontend for editors. A request is one line with a
 * JSON object, its operation in "op" and its arguments as named fields:
 * {"op":"stage","path":"a.c","sel":"n12","expect":"<diff id>"}. The answer
 * is one line with a JSON object: "ok", "id" when the request had one,
 * "err", "detail" and "warn", and the fields of the operation. Fields are
 * only ever added, and "hello" says the version of the protocol and lists
 * the operations.
 */

/* The version of the protocol, raised only when an answer changes. */
#define SERVE_VERSION 1

/*
 * An operation. It reads the fields of q and adds the fields of its answer
 * to out, each as ,"key":value. Returns 0, 1 when it stopped on a
 * conflict, or -1, with r->err saying why for both.
 */
typedef int serve_fn(struct repo *r, const struct json_obj *q,
		     struct strbuf *out);

/* Requests on in answered on out, until in ends. */
int serve(struct repo *r, FILE *in, FILE *out);

#endif
