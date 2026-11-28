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
  ['clear', '<Esc>', 'fd', A .. 'Clear()', '', 'clear the marks, in Files the filter'],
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
  ['search', 'g/', 'f', A .. 'Filter()', '', 'only the files whose path matches (smart case), as the TUI''s / in Files; <Esc> clears it'],
  ['search-list', 'g/', 'ds', A .. 'SearchList()', '', 'every line of the diff matching a pattern, in the location list (/ n N search as ever)'],
  ['all-files', 'gD', 'fds', A .. 'AllFiles()', '', 'the diff of all files of the section, or of one'],
  ['load-diff', 'gd', 'd', A .. 'LoadDiff()', '', 'load a diff that is big (carve.diffLimit, carve.maxFileSize) or skipped (carve.skipDiff)'],
  ['series-pane', 'gS', 'fds', V .. 'Toggle("series")', '', 'hide or show the Series pane'],
  ['message-pane', 'gc', 'fds', V .. 'Toggle("message")', '', 'hide or show the Message pane'],
  ['zoom', 'o', 'fds', V .. 'Zoom()', '', 'the pane on the whole tab, or back'],
  ['quit', 'q', 'fds', V .. 'Close()', '', 'close the view'],
  ['help', '?', 'fds', A .. 'Help()', '', 'the keys of this pane, again for all keys'],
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

# The TUI's help: its sections in order, the panes each action is listed
# in (f Files, d diff, s Series, m Message, o only while something is in
# progress, c only with conflicts, none: among all keys only) and its
# short description. tests/ui/vim-help.sh checks it against the TUI.
const SECTIONS = [
  ['Staging and editing', 'stage', 'fd', 'stage or unstage the line, range or hunk'],
  ['Staging and editing', 'stage-file', 'f', 'stage or unstage the whole file'],
  ['Staging and editing', 'edit', 'fdsm', 'edit the file at the line, or the message'],
  ['Staging and editing', 'discard', 'fd', 'throw the unstaged lines away'],
  ['Staging and editing', 'remove', 'f', 'delete the file and stage it (git rm)'],
  ['Staging and editing', 'ignore', 'f', 'never list this untracked file again'],
  ['Staging and editing', 'take-ours', 'fdc', 'take our side of the conflict'],
  ['Staging and editing', 'take-theirs', 'fdc', 'take their side of the conflict'],
  ['Staging and editing', 'undo', 'fdsm', 'undo the last change to the index or HEAD'],
  ['Selecting lines', 'mark', 'd', 'mark or unmark a line'],
  ['Selecting lines', 'mark-pair', 'd', 'mark a changed line and its pair'],
  ['Selecting lines', 'select-hunk', 'd', 'select the whole hunk'],
  ['Selecting lines', 'clear', 'fd', 'clear the range, the marks or the filter'],
  ['Committing', 'commit', 'fdm', 'commit what is staged'],
  ['Committing', 'amend', 'fdm', 'amend HEAD with what is staged'],
  ['Committing', 'fixup', 'fds', 'a fixup! commit for an older commit'],
  ['Committing', 'amend-fixup', 'fds', 'an amend! commit, a new message for a commit'],
  ['Committing', 'squash', 'fs', 'squash the fixup! commits into their commits'],
  ['Committing', 'reword', 'sm', 'a new message for the commit shown'],
  ['Committing', 'signoff', '', 'sign off commits on or off'],
  ['Committing', 'message-pane', 'm', 'hide or show the message pane'],
  ['Splitting and moving changes', 'split', 'fs', 'split HEAD, or the commit shown'],
  ['Splitting and moving changes', 'fixup-to', 'fd', 'move the lines into an older commit now'],
  ['Splitting and moving changes', 'absorb', 'fd', 'move every change into the commit it belongs to'],
  ['Splitting and moving changes', 'finish', 'fdsmo', 'finish the split or move in progress'],
  ['Splitting and moving changes', 'abort', 'fdsmo', 'give up the operation in progress'],
  ['The Series pane', 'next-commit', 'fdsm', 'show the next older commit'],
  ['The Series pane', 'prev-commit', 'fdsm', 'show the next newer commit'],
  ['The Series pane', 'series-pane', 's', 'hide or show the Series pane'],
  ['Going through the changes', 'next-hunk', 'd', 'next hunk'],
  ['Going through the changes', 'prev-hunk', 'd', 'previous hunk'],
  ['Going through the changes', 'next-change', 'd', 'next change'],
  ['Going through the changes', 'prev-change', 'd', 'previous change'],
  ['Going through the changes', 'next-file', 'd', 'next file'],
  ['Going through the changes', 'prev-file', 'd', 'previous file'],
  ['Going through the changes', 'search', 'fd', 'search the diffs, in Files filter the list'],
  ['Going through the changes', 'search-list', 'd', 'list every search hit'],
  ['Panes and the view', 'show-commit', 'fdsm', 'the whole commit: message, stat and full diff'],
  ['Panes and the view', 'all-files', 'fd', 'one file at a time, or the diffs of all files'],
  ['Panes and the view', 'next-pane', 'fdsm', 'next pane'],
  ['Panes and the view', 'prev-pane', 'fdsm', 'previous pane'],
  ['Panes and the view', 'zoom', 'fdsm', 'this pane on the whole screen, or back'],
  ['Panes and the view', 'more-context', 'd', 'more context lines'],
  ['Panes and the view', 'less-context', 'd', 'fewer context lines'],
  ['Panes and the view', 'function-context', 'd', 'whole functions on or off'],
  ['Panes and the view', 'ignore-whitespace', 'd', 'ignore whitespace on or off, a view only'],
  ['Panes and the view', 'load-diff', 'd', 'load a diff that is big or skipped'],
  ['Panes and the view', 'refresh', 'fdsm', 'read the status and the diffs again'],
  ['General', 'help', 'fdsm', 'the keys of this pane, again for all keys'],
  ['General', 'quit', 'fdsm', 'quit'],
]

# What an action does in the help: its call in normal mode.
export def Call(name: string): string
  for [n, _, _, ncall, _, _] in TABLE
    if n == name
      return ncall
    endif
  endfor
  return ''
enddef

# Whether the help of pane p (f, d, s or m) lists the action: the TUI
# lists it there and it has a key there.
def Here(name: string, panes: string, p: string, busy: bool,
    conflicts: bool): bool
  if stridx(panes, p) < 0 || (stridx(panes, 'o') >= 0 && !busy)
      || (stridx(panes, 'c') >= 0 && !conflicts)
    return false
  endif
  if p == 'm'
    return index(MESSAGE_KEYS, name) >= 0
  endif
  for [n, _, bound, _, _, _] in TABLE
    if n == name
      return stridx(bound, p) >= 0
    endif
  endfor
  return false
enddef

# The long description of an action.
def Long(name: string): string
  for [n, _, _, _, _, desc] in TABLE
    if n == name
      return desc
    endif
  endfor
  return ''
enddef

# Text wrapped at width columns.
def Wrap(text: string, width: number): list<string>
  var out: list<string> = []
  var rest = text
  while strchars(rest) > width
    var cut = strridx(rest[: width], ' ')
    cut = cut > 0 ? cut : width
    add(out, rest[: cut - 1])
    rest = trim(rest[cut :], ' ', 1)
  endwhile
  return out + [rest]
enddef

# The rows of the help as the TUI has them: with a filter the actions
# that match it, with all every action with its long description, else
# those of pane p (f, d, s or m). A row is {text, name (the action it
# runs, '' for none), title}.
export def HelpRows(p: string, all: bool, filter: string, busy: bool,
    conflicts: bool): list<dict<any>>
  var out: list<dict<any>> = []
  if all && filter == ''
    add(out, {text: 'Bind keys with g:carve_keys (:help carve-keys).', name: '', title: false})
  endif
  var ic = filter !~ '\u'
  var sec = ''
  for [title, name, panes, brief] in SECTIONS
    var ks = join(mapnew(copy(TABLE), (_, e) => e[0] == name ? join(KeysOf(name, e[1]), ' ') : '')->filter((_, k) => k != ''))
    ks = ks == '' ? '(none)' : ks
    if filter != ''
      var hay = ks .. ' ' .. name .. ' ' .. brief
      if (ic ? stridx(tolower(hay), filter) : stridx(hay, filter)) < 0
        continue
      endif
    elseif !all && !Here(name, panes, p, busy, conflicts)
      continue
    endif
    if title != sec
      if !empty(out)
        add(out, {text: '', name: '', title: false})
      endif
      add(out, {text: title, name: '', title: true})
      sec = title
    endif
    if !all
      add(out, {text: printf('  %-14s %s', ks, brief), name: name, title: false})
      continue
    endif
    var first = true
    for l in Wrap(Long(name), 52)
      add(out, {text: printf('  %-18s %s', first ? ks : '', l), name: first ? name : '', title: false})
      first = false
    endfor
  endfor
  if all && filter == ''
    out += mapnew(['', 'Vim''s own', '  Moving, search (/ n N), ranges (v V), windows (CTRL-W)',
      '  and the rest are Vim''s.', '', 'In the Message pane',
      '  Vim writes: :w keeps the draft (or rewords the commit shown),',
      '  c in another pane commits.', '', 'Commands',
      '  :CarveLine n12 goes to a line, :''<,''>CarveSubstitute s/a/b/',
      '  replaces in the work tree. :help carve for more.', '',
      'After a conflict in fixup-to',
      '  resolve (' .. join(KeysOf('edit', 'e')) .. '), stage the file, then '
      .. join(KeysOf('finish', 'ZZ')) .. ' continues and',
      '  ' .. join(KeysOf('abort', 'X')) .. ' gives up.'],
      (k, t) => ({text: t, name: '', title: t != '' && t[0] != ' '}))
  endif
  return out
enddef
