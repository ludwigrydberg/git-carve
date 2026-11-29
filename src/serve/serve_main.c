// SPDX-License-Identifier: MIT
/*
 * git-carve-serve, git carve for editors: requests as JSON lines on
 * standard input, one answer per line on standard output, the repository
 * open between them (serve.h has the protocol). One process serves the
 * repository of its working directory.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "serve/serve.h"
#include "base/git.h"
#include "base/gitver.h"

static const char usage[] =
	"usage: git-carve-serve\n"
	"\n"
	"git carve for editors: requests as JSON lines on standard input,\n"
	"answers on standard output (see git-carve-serve(1)). The Vim plugin\n"
	"of git carve starts it.\n";

int main(int argc, char **argv)
{
	struct repo r = { 0 };
	FILE *answers;
	int fd, rc;

	signal(SIGPIPE, SIG_IGN);
	if (argc > 1 && !strcmp(argv[1], "--version")) {
		printf("git-carve-serve version %s\n", CARVE_VERSION);
		return 0;
	}
	if (argc > 1) {
		fputs(usage,
		      strcmp(argv[1], "-h") && strcmp(argv[1], "--help") ?
			      stderr :
			      stdout);
		return strcmp(argv[1], "-h") && strcmp(argv[1], "--help");
	}
	if (repo_open(&r) || check_git_version_cached(&r)) {
		fprintf(stderr, "git-carve-serve: %s\n", sb_str(&r.err));
		repo_release(&r);
		return 1;
	}
	/* no editor and no question: nobody is at a terminal here */
	r.tty = false;
	/*
	 * The answers go out on a copy of standard output, which itself goes
	 * to standard error from now on, so that what a git prints cannot
	 * get into them.
	 */
	fd = dup(1);
	answers = fd < 0 ? NULL : fdopen(fd, "w");
	if (!answers || dup2(2, 1) < 0) {
		fprintf(stderr, "git-carve-serve: cannot set up the answers\n");
		if (answers)
			fclose(answers);
		else if (fd >= 0)
			close(fd);
		repo_release(&r);
		return 1;
	}
	rc = serve(&r, stdin, answers);
	fclose(answers);
	repo_release(&r);
	return rc ? 1 : 0;
}
