vim9script
# The keys of the carve buffers, as in the TUI: every action by its name
# with its default keys, the panes it works in (f Files, d diff, s Series)
# and what it calls. g:carve_keys changes them, {'stage': 'x <Space>'},
# and 'none' unbinds one. Movement, search, visual ranges, windows and
# the rest stay Vim's own.

const A = 'carve#actions#'
const V = 'carve#view#'

# [name, keys, panes, call in normal mode, call in visual mode or '',
# description]
const TABLE = [
  ['next-pane', '<Tab>', 'fds', V .. 'NextPane(1)', '', 'next pane: Files, diff, Series, Message'],
  ['prev-pane', '<S-Tab>', 'fds', V .. 'NextPane(-1)', '', 'previous pane'],
  ['stage', '<Space>', 'fd', A .. 'Stage(0)', A .. 'Stage(1)', 'stage (unstaged) or unstage (staged) the line, range, marked lines, hunk on its @@ row, or file; on a commit''s lines take them out into the work tree'],
  ['stage-file', '<CR>', 'f', A .. 'StageFile(0)', A .. 'StageFile(1)', 'stage or unstage the file, on a section''s row all its files'],
  ['mark', 'm', 'd', A .. 'Mark()', '', 'mark or unmark a changed line; the line keys then act on the marked lines'],
  ['mark-pair', 'gm', 'd', A .. 'MarkPair()', '', 'mark a changed line and its pair on the other side'],
  ['select-hunk', 'a', 'd', A .. 'SelectHunk()', '', 'select the hunk'],
  ['clear', '<Esc>', 'd', A .. 'Clear()', '', 'clear the marks'],
  ['next-hunk', ']', 'd', A .. 'Next("hunk", 1)', A .. 'Next("hunk", 1)', 'next hunk'],
  ['prev-hunk', '[', 'd', A .. 'Next("hunk", -1)', A .. 'Next("hunk", -1)', 'previous hunk'],
  ['next-change', ')', 'd', A .. 'Next("change", 1)', A .. 'Next("change", 1)', 'next block of changed lines'],
  ['prev-change', '(', 'd', A .. 'Next("change", -1)', A .. 'Next("change", -1)', 'previous block of changed lines'],
  ['next-file', '}', 'd', A .. 'Next("file", 1)', A .. 'Next("file", 1)', 'next file'],
  ['prev-file', '{', 'd', A .. 'Next("file", -1)', A .. 'Next("file", -1)', 'previous file'],
  ['edit', 'e', 'fds', A .. 'Edit(0)', A .. 'Edit(1)', 'edit the file at the line, a commit''s lines as the commit has them (:w applies), in Series its message'],
  ['discard', 'd', 'fd', A .. 'Discard(0)', A .. 'Discard(1)', 'throw the unstaged lines (or the file''s changes) away, a commit''s lines out of it and the work tree, after asking'],
  ['take-ours', 'O', 'fd', A .. 'TakeSide(0)', '', 'conflicts: take our side of the file'],
  ['take-theirs', 'T', 'fd', A .. 'TakeSide(1)', '', 'conflicts: take their side'],
  ['remove', 'R', 'f', A .. 'Remove()', '', 'delete the file and stage its deletion, after asking'],
  ['ignore', 'gi', 'f', A .. 'Ignore()', '', 'never list the untracked file again (.git/info/exclude)'],
  ['commit', 'c', 'fds', A .. 'Commit()', '', 'commit what is staged with the Message pane''s message'],
  ['amend', 'A', 'fds', A .. 'Amend()', '', 'amend HEAD, with the message being written or HEAD''s'],
  ['signoff', '<C-S>', 'fds', A .. 'Signoff()', '', 'sign off commits on/off'],
  ['split', 's', 'fds', A .. 'Split()', '', 'split HEAD, or the older commit shown; ZZ finishes it'],
  ['fixup-to', 't', 'fd', A .. 'FixupTo(0)', A .. 'FixupTo(1)', 'move the lines, the file or what is staged into an older commit; a commit''s lines into another commit or a new one'],
  ['fixup', 'f', 'fd', A .. 'Fixup(0)', A .. 'Fixup(1)', 'a fixup! commit of what is staged (or the lines) for a commit, squashed later (S)'],
  ['amend-fixup', 'F', 'fds', A .. 'AmendFixup()', '', 'an amend! commit: a new message for a commit, with what is staged'],
  ['squash', 'S', 'fds', A .. 'Squash()', '', 'squash the fixup!, amend! and squash! commits, after asking'],
  ['absorb', 'ga', 'fds', A .. 'Absorb()', '', 'move every unstaged change block into the commit that last touched its lines, a plan first'],
  ['reword', 'r', 'fds', A .. 'Reword()', '', 'a new message for the commit shown (or HEAD): edit it in the Message pane, :w rewords'],
  ['finish', 'ZZ', 'fds', A .. 'Finish()', '', 'finish what is in progress: a split, or a move after its conflict'],
  ['abort', 'X', 'fds', A .. 'Abort()', '', 'give up what is in progress'],
  ['undo', 'u', 'fds', A .. 'Undo()', '', 'undo the last change to the index or HEAD'],
  ['refresh', '<F5>', 'fds', A .. 'Refresh()', '', 'read everything again'],
  ['next-commit', 'J', 'fds', A .. 'NextCommit(1)', '', 'show the next (older) commit of the series'],
  ['prev-commit', 'K', 'fds', A .. 'NextCommit(-1)', '', 'show the previous commit, up to the work tree'],
  ['show-commit', 'D', 'fds', A .. 'ShowCommit()', '', 'the commit shown (or HEAD) with message, stat and diff in a tab'],
  ['more-context', '+ =', 'fds', A .. 'Context(1)', '', 'more context lines'],
  ['less-context', '-', 'fds', A .. 'Context(-1)', '', 'fewer context lines'],
  ['function-context', 'W', 'fds', A .. 'FuncContext()', '', 'whole functions around changes on/off'],
  ['ignore-whitespace', 'w', 'fds', A .. 'IgnoreWs()', '', 'ignore whitespace on/off, a view only'],
  ['search-list', 'g/', 'fds', A .. 'SearchList()', '', 'every line of the diff matching a pattern, in the location list (/ n N search as ever)'],
  ['all-files', 'gD', 'fds', A .. 'AllFiles()', '', 'the diff of all files of the section, or of one'],
  ['series-pane', 'gS', 'fds', V .. 'Toggle("series")', '', 'hide or show the Series pane'],
  ['message-pane', 'gc', 'fds', V .. 'Toggle("message")', '', 'hide or show the Message pane'],
  ['zoom', 'o', 'fds', V .. 'Zoom()', '', 'the pane on the whole tab, or back'],
  ['quit', 'q', 'fds', V .. 'Close()', '', 'close the view'],
  ['help', '?', 'fds', A .. 'Help()', '', 'these keys'],
]

# The keys of action name, after g:carve_keys.
def KeysOf(name: string, def_keys: string): list<string>
  var k = get(get(g:, 'carve_keys', {}), name, def_keys)
  return k == 'none' ? [] : split(k)
enddef

# The keys of the buffer of pane p (f, d or s).
export def Install(p: string)
  for [name, ks, panes, ncall, xcall, _] in TABLE
    if stridx(panes, p) < 0
      continue
    endif
    # in Series a key acts on the commit of the cursor row
    var first = p == 's' ? 'call carve#pane#SyncSeries() \| ' : ''
    for k in KeysOf(name, ks)
      execute 'nnoremap <buffer> <silent> <nowait> ' .. k .. ' <Cmd>' .. first .. 'call ' .. ncall .. '<CR>'
      if xcall != ''
        execute 'xnoremap <buffer> <silent> <nowait> ' .. k .. ' <Cmd>call ' .. xcall .. '<CR>'
      endif
    endfor
  endfor
enddef

# The Message pane is Vim's for writing: only the keys of the panes, which
# no writing needs.
const MESSAGE_KEYS = ['next-pane', 'prev-pane', 'series-pane', 'message-pane']

export def InstallMessage()
  for [name, ks, _, ncall, _, _] in TABLE
    if index(MESSAGE_KEYS, name) >= 0
      for k in KeysOf(name, ks)
        execute 'nnoremap <buffer> <silent> ' .. k .. ' <Cmd>call ' .. ncall .. '<CR>'
      endfor
    endif
  endfor
enddef

# msg with the TUI's key names ({finish}) as the keys in effect here.
export def Expand(msg: string): string
  var out = msg
  for [name, ks, _, _, _, _] in TABLE
    if stridx(out, '{' .. name .. '}') >= 0
      out = substitute(out, '{' .. name .. '}', escape(get(KeysOf(name, ks), 0, name), '&\\'), 'g')
    endif
  endfor
  return out
enddef

# The lines of the help: the keys in effect.
export def HelpLines(): list<string>
  var out: list<string> = []
  for [name, ks, panes, _, _, desc] in TABLE
    var k = join(KeysOf(name, ks), ' ')
    add(out, printf('%-10s %-18s %s', k == '' ? '(none)' : k, name, desc))
  endfor
  return out + ['', 'In the Message pane Vim writes: :w keeps the draft (or rewords',
    'the commit shown), c in another pane commits. :CarveLine n12 goes to',
    'a line, :''<,''>CarveSubstitute s/a/b/ replaces in the work tree.',
    ':help carve for more.']
enddef
