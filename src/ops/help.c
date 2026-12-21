// SPDX-License-Identifier: MIT
#include "ops/help.h"
#include "base/util.h"

#include <string.h>

/* The sections of the help. */
#define SEC_STAGING "Staging and editing"
#define SEC_SELECTING "Selecting lines"
#define SEC_COMMITTING "Committing"
#define SEC_SPLITTING "Splitting and moving changes"
#define SEC_SERIES "The Series pane"
#define SEC_GOING "Going through the changes"
#define SEC_VIEW "Panes and the view"
#define SEC_MOVING "Moving"
#define SEC_GENERAL "General"

const struct help_action help_actions[] = {
	{ SEC_STAGING, "stage", "stage or unstage the line, range or hunk",
	  "stage (Unstaged) / unstage (Staged) the line, range, marked "
	  "lines, or on a hunk header the hunk; on a commit's lines: "
	  "take them out of it into the work tree",
	  NULL, HELP_FILES | HELP_DIFF },
	{ SEC_STAGING, "stage-file", "stage or unstage the whole file",
	  "Files pane: stage/unstage the whole file; on a section's row "
	  "(Staged, Unstaged) all its files, those the filter shows",
	  NULL, HELP_FILES },
	{ SEC_STAGING, "edit", "edit the file at the line, or the message",
	  "edit what the cursor is on: the file at the line, a commit's "
	  "lines as the commit has them, a commit's message in the "
	  "Series pane",
	  "edit the file at the line, a commit's lines as the commit has "
	  "them (:w applies), in Series its message",
	  HELP_ANY },
	{ SEC_STAGING, "open-file", "open the whole work-tree file",
	  "open the whole work-tree file at the line, a commit's line "
	  "followed to the work tree (the nearest when it changed since); "
	  "in the Series pane one of the commit's files, chosen from a "
	  "list where / filters, at the first line the commit changed",
	  "the whole work-tree file at the line in a tab, a commit's line "
	  "followed to the work tree; in Series one of the commit's files "
	  "from a list where / filters",
	  HELP_ANY },
	{ SEC_STAGING, "discard", "throw the unstaged lines away",
	  "throw the selected unstaged lines (Files pane: the file's "
	  "unstaged changes) away, or drop a commit's lines from it and "
	  "the work tree, after asking; {undo} undoes it",
	  NULL, HELP_FILES | HELP_DIFF },
	{ SEC_STAGING, "remove", "delete the file and stage it (git rm)",
	  "Files pane: delete the file and stage its deletion (git rm), "
	  "after asking; {undo} undoes it",
	  NULL, HELP_FILES },
	{ SEC_STAGING, "ignore", "never list this untracked file again",
	  "an untracked file: add it to .git/info/exclude, so it is "
	  "never listed again",
	  NULL, HELP_FILES },
	{ SEC_STAGING, "take-ours", "take our side of the conflict",
	  "conflicts: take our side of the one under the cursor (Files "
	  "pane: of the whole file)",
	  NULL, HELP_FILES | HELP_DIFF | HELP_CONFLICT },
	{ SEC_STAGING, "take-theirs", "take their side of the conflict",
	  "conflicts: take their side, likewise (elsewhere the trailer "
	  "menu, {trailers})",
	  NULL, HELP_FILES | HELP_DIFF | HELP_CONFLICT },
	{ SEC_STAGING, "undo", "undo the last change to the index or HEAD",
	  "undo the last change to the index or HEAD (the work tree is "
	  "not touched)",
	  NULL, HELP_ANY },
	{ SEC_SELECTING, "range", "start or end a range",
	  "start/stop a range selection (in Files: of files, for "
	  "{stage-file})",
	  NULL, HELP_FILES | HELP_DIFF },
	{ SEC_SELECTING, "mark", "mark or unmark a line or a commit",
	  "mark/unmark a line. Stage, fixup and edit on a commit's lines "
	  "then act on the marked lines. In the Series pane: mark/unmark "
	  "a commit, for {squash-into}",
	  NULL, HELP_DIFF | HELP_SERIES },
	{ SEC_SELECTING, "mark-pair", "mark a changed line and its pair",
	  "mark a changed line and its pair on the other side (-a +A), "
	  "or unmark both",
	  NULL, HELP_DIFF },
	{ SEC_SELECTING, "select-hunk", "select the whole hunk",
	  "select the whole hunk", NULL, HELP_DIFF },
	{ SEC_SELECTING, "clear", "clear the range, the marks or the filter",
	  "clear the range and the marks (Files pane: the filter, Series "
	  "pane: the marked commits)",
	  NULL, HELP_FILES | HELP_DIFF | HELP_SERIES },
	{ SEC_COMMITTING, "commit", "commit what is staged",
	  "commit what is staged",
	  "commit what is staged with the Message pane's message",
	  HELP_FILES | HELP_DIFF | HELP_MSG },
	{ SEC_COMMITTING, "amend", "amend HEAD with what is staged",
	  "amend HEAD", "amend HEAD, with the message being written or HEAD's",
	  HELP_FILES | HELP_DIFF | HELP_MSG },
	{ SEC_COMMITTING, "fixup", "a fixup! commit for an older commit",
	  "a fixup! commit of the selected lines (or what is staged) for "
	  "a commit chosen from a list (b: the commit that last touched "
	  "the lines), to be squashed later ({squash}); nothing is "
	  "rewritten",
	  "a fixup! commit of what is staged (or the lines) for a "
	  "commit, squashed later ({squash})",
	  HELP_FILES | HELP_DIFF | HELP_SERIES },
	{ SEC_COMMITTING, "amend-fixup",
	  "an amend! commit, a new message for a commit",
	  "an amend! commit: a new message for a commit chosen from a "
	  "list (in the editor), with what is staged; squashed later "
	  "({squash})",
	  NULL, HELP_FILES | HELP_DIFF | HELP_SERIES },
	{ SEC_COMMITTING, "squash",
	  "squash the fixup! commits into their commits",
	  "squash the fixup!, amend! and squash! commits of the series "
	  "into their commits, after asking (the commits above them are "
	  "replayed; {undo} undoes it)",
	  NULL, HELP_FILES | HELP_SERIES },
	{ SEC_COMMITTING, "squash-into", "squash commits into an older one",
	  "squash the marked commits (none marked: the one under the "
	  "cursor) into an older commit chosen from a list, the one below "
	  "first; keep its message or edit all of them (the commits above "
	  "are replayed; {undo} undoes it)",
	  NULL, HELP_SERIES },
	{ SEC_COMMITTING, "drop-commit", "drop the commit from the series",
	  "take the commit under the cursor out of the series, its changes "
	  "out of the work tree too, after a question that shows the series "
	  "as it will be (the commits above are replayed; a conflict stops "
	  "for {finish} or {abort}; {undo} undoes it)",
	  NULL, HELP_SERIES },
	{ SEC_COMMITTING, "move-commit", "move the commit in the series",
	  "move the commit under the cursor to another place in the series: "
	  "the movement keys move it through the series as it would be, "
	  "Enter asks about the order shown and Esc gives up; the question "
	  "shows the series as it will be and y moves it (a conflict "
	  "stops for {finish} or {abort}; {undo} undoes it)",
	  NULL, HELP_SERIES },
	{ SEC_COMMITTING, "signoff-series",
	  "your Signed-off-by on a commit or the marked ones",
	  "add your Signed-off-by to the commit under the cursor in the "
	  "Series pane, or to the commits marked with {mark}, as git commit "
	  "-s adds it, after a question that says how many commits get new "
	  "ids; only the messages change ({undo} undoes it)",
	  NULL, HELP_SERIES },
	{ SEC_COMMITTING, "trailers", "add a trailer (also T)",
	  "add a trailer to what the Message pane shows, the message being "
	  "written or a commit, or in the Series pane to the marked "
	  "commits: Signed-off-by, Reviewed-by, Tested-by, Acked-by, "
	  "Reported-by, Suggested-by, Co-developed-by (with that person's "
	  "Signed-off-by after it), Fixes (a commit), Link or Closes; a "
	  "person from a list, you first, then those of the history's "
	  "trailers, / filters it and its last row types someone else; the "
	  "last entry "
	  "tidies the block (order, duplicates, your Signed-off-by last), "
	  "on commits after showing it ({undo} undoes it on commits)",
	  NULL, HELP_ANY },
	{ SEC_COMMITTING, "reword", "a new message for the commit shown",
	  "a new message for the commit shown (none shown: HEAD's), in "
	  "the editor; the commits above it are replayed",
	  "a new message for the commit shown (or HEAD): edit it in the "
	  "Message pane, :w rewords",
	  HELP_SERIES | HELP_MSG },
	{ SEC_COMMITTING, "signoff", "sign off commits on or off",
	  "sign off commits on/off (Signed-off-by, no duplicates)", NULL, 0 },
	{ SEC_COMMITTING, "message-pane", "hide or show the message pane",
	  "hide the message pane, or show it again (carve.messagePane = "
	  "false: hidden from the start); in it {edit} writes the "
	  "message, or renames the commit shown, and {commit} commits "
	  "with it",
	  "hide the Message pane, or show it again (carve.messagePane = "
	  "false: hidden from the start)",
	  HELP_MSG },
	{ SEC_SPLITTING, "split", "split HEAD, or the commit shown",
	  "split HEAD, or the older commit shown (the commits above are "
	  "replayed when it is finished); {finish} finishes it",
	  NULL, HELP_FILES | HELP_SERIES },
	{ SEC_SPLITTING, "fixup-to", "move the lines into an older commit now",
	  "move the selection, the staged changes or the file into an "
	  "older commit (b in the list: the commit that last touched the "
	  "lines); on a commit's lines: into another commit, or a new "
	  "one in a gap",
	  "move the lines, the file or what is staged into an older "
	  "commit; a commit's lines into another commit or a new one",
	  HELP_FILES | HELP_DIFF },
	{ SEC_SPLITTING, "absorb",
	  "move every change into the commit it belongs to",
	  "move every unstaged change block into the commit of the "
	  "series that last touched its lines (a plan first)",
	  NULL, HELP_FILES | HELP_DIFF },
	{ SEC_SPLITTING, "finish", "finish the split or move in progress",
	  "finish what is in progress: a split, a move or fixup-to after "
	  "its conflict was resolved",
	  NULL, HELP_ANY | HELP_OP },
	{ SEC_SPLITTING, "abort", "give up the operation in progress",
	  "give up what is in progress: a split, a move, fixup-to; "
	  "everything as it was",
	  NULL, HELP_ANY | HELP_OP },
	{ SEC_SERIES, "next-commit", "show the next older commit",
	  "the next (older) commit of the Series pane, below", NULL, HELP_ANY },
	{ SEC_SERIES, "prev-commit", "show the next newer commit",
	  "the previous (newer) commit of the Series pane, above, up to "
	  "the work tree",
	  NULL, HELP_ANY },
	{ SEC_SERIES, "series-pane", "hide or show the Series pane",
	  "hide the Series pane, or show it again (carve.seriesPane = "
	  "false: hidden from the start; J / K still move through the "
	  "commits)",
	  NULL, HELP_SERIES },
	{ SEC_GOING, "next-hunk", "next hunk", "next hunk (or conflict)", NULL,
	  HELP_DIFF },
	{ SEC_GOING, "prev-hunk", "previous hunk",
	  "previous hunk (or conflict)", NULL, HELP_DIFF },
	{ SEC_GOING, "next-change", "next change",
	  "next block of changed lines", NULL, HELP_DIFF },
	{ SEC_GOING, "prev-change", "previous change",
	  "previous block of changed lines", NULL, HELP_DIFF },
	{ SEC_GOING, "next-file", "next file",
	  "next file with changes in this pane, after the last the first", NULL,
	  HELP_DIFF },
	{ SEC_GOING, "prev-file", "previous file",
	  "previous file with changes in this pane, before the first the "
	  "last",
	  NULL, HELP_DIFF },
	{ SEC_GOING, "search", "search the diffs, in Files filter the list",
	  "search the diffs of all files (smart case); in the Files "
	  "pane: filter the list by path as you type",
	  "in the Files pane: only the files whose path matches (smart "
	  "case); {clear} clears it",
	  HELP_FILES | HELP_DIFF },
	{ SEC_GOING, "search-next", "next search hit",
	  "next search hit, on into the next files", NULL, HELP_DIFF },
	{ SEC_GOING, "search-prev", "previous search hit",
	  "previous search hit", NULL, HELP_DIFF },
	{ SEC_GOING, "search-list", "list every search hit",
	  "list every search hit in all files, to jump to",
	  "every line of the diff matching a pattern, in the location "
	  "list (/ n N search as ever)",
	  HELP_DIFF },
	{ SEC_VIEW, "show-commit",
	  "the whole commit: message, stat and full diff",
	  "show the commit shown in the Commit section, else HEAD "
	  "(message, stat and diff)",
	  "the commit shown (or HEAD) with message, stat and diff in a "
	  "tab",
	  HELP_ANY },
	{ SEC_VIEW, "all-files",
	  "one file at a time, or the diffs of all files",
	  "the diff pane shows the diffs of all files of its section or "
	  "commit one "
	  "after another. Moving past the end of a file goes on into the "
	  "next, and the Files cursor follows, and {next-file} and "
	  "{prev-file} jump to the next and previous file. {all-files} "
	  "again shows one file, which no motion leaves: only "
	  "{next-file} and {prev-file} open another, going round "
	  "(carve.allFiles = true: all files from the start)",
	  "the diff of all files of the section, or of one",
	  HELP_FILES | HELP_DIFF },
	{ SEC_VIEW, "next-pane", "next pane",
	  "next pane: Series, Message, the diffs, Files",
	  "next pane: Series, Message, diff, Files", HELP_ANY },
	{ SEC_VIEW, "prev-pane", "previous pane", "previous pane", NULL,
	  HELP_ANY },
	{ SEC_VIEW, "focus-series", "the Series pane",
	  "the Series pane, shown again when it was hidden", NULL, 0 },
	{ SEC_VIEW, "focus-message", "the Message pane",
	  "the Message pane, with room to read it, shown again when it "
	  "was hidden",
	  NULL, 0 },
	{ SEC_VIEW, "focus-diff", "the diff pane, again the other one",
	  "the diff pane, and from one diff pane the other (Unstaged or "
	  "Staged)",
	  NULL, 0 },
	{ SEC_VIEW, "focus-files", "the Files pane", "the Files pane", NULL,
	  0 },
	{ SEC_VIEW, "last-pane", "the pane before",
	  "back to the pane that was active before", NULL, 0 },
	{ SEC_VIEW, "zoom", "this pane on the whole screen, or back",
	  "the active pane on the whole screen (Files, Series, Message "
	  "or a diff), or back; {next-pane} goes on zoomed",
	  "the pane on the whole tab, or back", HELP_ANY },
	{ SEC_VIEW, "resize", "resize the panes",
	  "resize the panes: {scroll-left} / {scroll-right} move the "
	  "divider between the lists and the diffs, {down} / {up} the "
	  "active pane's divider, = puts the layout back, Enter ends it",
	  NULL, 0 },
	{ SEC_VIEW, "more-context", "more context lines",
	  "more context lines in the diffs", NULL, HELP_DIFF },
	{ SEC_VIEW, "less-context", "fewer context lines",
	  "fewer context lines (down to 0)", NULL, HELP_DIFF },
	{ SEC_VIEW, "function-context", "whole functions on or off",
	  "show whole functions around changes (git diff -W) on/off", NULL,
	  HELP_DIFF },
	{ SEC_VIEW, "ignore-whitespace",
	  "ignore whitespace on or off, a view only",
	  "ignore whitespace changes on/off; a view only: line "
	  "operations are off meanwhile",
	  NULL, HELP_DIFF },
	{ SEC_VIEW, "show-whitespace", "show tabs and trailing spaces",
	  "show whitespace in the diffs and in D on/off: a tab as an arrow "
	  "and its padding, a trailing space as a dot (> and . without "
	  "UTF-8)",
	  "show whitespace in the diffs on/off, as Vim's list: a tab as an "
	  "arrow, a trailing space as a dot",
	  HELP_DIFF },
	{ SEC_VIEW, "load-diff", "load a diff that is big or skipped",
	  "load the diff of the file although it is big or "
	  "carve.skipDiff names it",
	  NULL, HELP_DIFF },
	{ SEC_VIEW, "refresh", "read the status and the diffs again",
	  "read the status, the diffs and the configuration again "
	  "({repaint} does too)",
	  "read the status, the diffs and the configuration again", HELP_ANY },
	{ SEC_VIEW, "repaint", "repaint the screen",
	  "repaint the screen and read the status and the diffs again", NULL,
	  0 },
	{ SEC_MOVING, "down", "down", "move down", NULL, HELP_ANY },
	{ SEC_MOVING, "up", "up", "move up", NULL, HELP_ANY },
	{ SEC_MOVING, "page-down", "page down", "page down", NULL, HELP_ANY },
	{ SEC_MOVING, "page-up", "page up", "page up", NULL, HELP_ANY },
	{ SEC_MOVING, "half-page-down", "half a page down", "half a page down",
	  NULL, 0 },
	{ SEC_MOVING, "half-page-up", "half a page up", "half a page up", NULL,
	  0 },
	{ SEC_MOVING, "top", "to the top",
	  "go to the top (in Files: the first file)", NULL, HELP_ANY },
	{ SEC_MOVING, "bottom", "to the bottom", "go to the bottom", NULL,
	  HELP_ANY },
	{ SEC_MOVING, "screen-top", "the cursor to the top of the view",
	  "cursor to the top line of the view", NULL, 0 },
	{ SEC_MOVING, "screen-middle", "the cursor to the middle of the view",
	  "cursor to the middle of the view", NULL, 0 },
	{ SEC_MOVING, "screen-bottom", "the cursor to the bottom of the view",
	  "cursor to the bottom line of the view", NULL, 0 },
	{ SEC_MOVING, "scroll-down", "scroll down a line",
	  "scroll the view down a line (the cursor stays if it can)", NULL, 0 },
	{ SEC_MOVING, "scroll-up", "scroll up a line",
	  "scroll the view up a line", NULL, 0 },
	{ SEC_MOVING, "scroll-center", "the cursor line to the middle",
	  "scroll the cursor line to the middle", NULL, 0 },
	{ SEC_MOVING, "scroll-cursor-top", "the cursor line to the top",
	  "scroll the cursor line to the top", NULL, 0 },
	{ SEC_MOVING, "scroll-cursor-bottom", "the cursor line to the bottom",
	  "scroll the cursor line to the bottom", NULL, 0 },
	{ SEC_MOVING, "scroll-left",
	  "scroll left, back to the start of long lines",
	  "show more of the left: the start of long lines, paths, "
	  "subjects (a mark at a row's edge: more there)",
	  NULL, HELP_FILES | HELP_DIFF | HELP_SERIES },
	{ SEC_MOVING, "scroll-right", "scroll right, to the end of long lines",
	  "show more of the right: the end of long lines, paths, subjects",
	  NULL, HELP_FILES | HELP_DIFF | HELP_SERIES },
	{ SEC_MOVING, "line-start", "back to the start of the lines",
	  "scroll the diff text back to the start of the lines", NULL, 0 },
	{ SEC_MOVING, "line-end", "to the end of the cursor line",
	  "scroll the diff text to the end of the cursor line", NULL, 0 },
	{ SEC_MOVING, "goto-line", "go to a line, or replace with :s/old/new/",
	  "go to line: {goto-line}N or {goto-line}nN new side, "
	  "{goto-line}oN old side; replace: "
	  "{goto-line}s/pattern/replacement/[gi] on the selected lines, "
	  "{goto-line}%s/.../ on the whole file (the work tree)",
	  NULL, HELP_DIFF },
	{ SEC_GENERAL, "help", "the keys of this pane, again for all keys",
	  "this help", NULL, HELP_ANY },
	{ SEC_GENERAL, "quit", "quit", "quit", "close the view", HELP_ANY },
};

const size_t help_nactions = ARRAY_SIZE(help_actions);

const struct help_action *help_of(const char *name)
{
	size_t i;

	for (i = 0; i < help_nactions; i++)
		if (!strcmp(help_actions[i].name, name))
			return &help_actions[i];
	return NULL;
}

void help_panes(unsigned where, char out[7])
{
	static const struct {
		unsigned bit;
		char letter;
	} letters[] = {
		{ HELP_FILES, 'f' }, { HELP_DIFF, 'd' }, { HELP_SERIES, 's' },
		{ HELP_MSG, 'm' },   { HELP_OP, 'o' },	 { HELP_CONFLICT, 'c' },
	};
	size_t i, n = 0;

	for (i = 0; i < ARRAY_SIZE(letters); i++)
		if (where & letters[i].bit)
			out[n++] = letters[i].letter;
	out[n] = '\0';
}
