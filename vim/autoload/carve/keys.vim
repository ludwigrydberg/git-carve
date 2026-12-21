vim9script
# The keys of the carve buffers, as in the TUI: every action by its name
# with its default keys, the panes it works in (f Files, d diff, s Series)
# and what it calls. g:carve_keys changes them, {'stage': 'x <Space>'},
# and 'none' unbinds one. Movement, search, visual ranges, windows and
# the rest stay Vim's own.

const A = 'carve#actions#'
const V = 'carve#view#'

# [name, keys, panes, call in normal mode, call in visual mode or ''].
# What each does is the server's help (ops/help.c).
const TABLE = [
  ['next-pane', '<Tab>', 'fds', V .. 'NextPane(1)', ''],
  ['prev-pane', '<S-Tab>', 'fds', V .. 'NextPane(-1)', ''],
  ['stage', '<Space>', 'fd', A .. 'Stage(0)', A .. 'Stage(1)'],
  ['stage-file', '<CR>', 'f', A .. 'StageFile(0)', A .. 'StageFile(1)'],
  ['mark', 'm', 'ds', A .. 'Mark()', ''],
  ['mark-pair', 'gm', 'd', A .. 'MarkPair()', ''],
  ['select-hunk', 'a', 'd', A .. 'SelectHunk()', ''],
  ['clear', '<Esc>', 'fds', A .. 'Clear()', ''],
  ['next-hunk', ']', 'd', A .. 'Next("hunk", 1)', A .. 'Next("hunk", 1)'],
  ['prev-hunk', '[', 'd', A .. 'Next("hunk", -1)', A .. 'Next("hunk", -1)'],
  ['next-change', ')', 'd', A .. 'Next("change", 1)', A .. 'Next("change", 1)'],
  ['prev-change', '(', 'd', A .. 'Next("change", -1)', A .. 'Next("change", -1)'],
  ['next-file', '}', 'd', A .. 'Next("file", 1)', A .. 'Next("file", 1)'],
  ['prev-file', '{', 'd', A .. 'Next("file", -1)', A .. 'Next("file", -1)'],
  ['edit', 'e', 'fds', A .. 'Edit(0)', A .. 'Edit(1)'],
  ['open-file', 'E', 'fds', A .. 'OpenWhole()', ''],
  ['discard', 'd', 'fd', A .. 'Discard(0)', A .. 'Discard(1)'],
  ['take-ours', 'O', 'fd', A .. 'TakeSide(0)', ''],
  ['take-theirs', 'T', 'fds', A .. 'TakeSide(1)', ''],
  ['remove', 'R', 'f', A .. 'Remove()', ''],
  ['ignore', 'gi', 'f', A .. 'Ignore()', ''],
  ['commit', 'c', 'fds', A .. 'Commit()', ''],
  ['amend', 'A', 'fds', A .. 'Amend()', ''],
  ['signoff', '<C-S>', 'fds', A .. 'Signoff()', ''],
  ['split', 's', 'fds', A .. 'Split()', ''],
  ['fixup-to', 't', 'fd', A .. 'FixupTo(0)', A .. 'FixupTo(1)'],
  ['fixup', 'f', 'fd', A .. 'Fixup(0)', A .. 'Fixup(1)'],
  ['amend-fixup', 'F', 'fds', A .. 'AmendFixup()', ''],
  ['squash', 'S', 'fds', A .. 'Squash()', ''],
  ['signoff-series', 'gt', 'fs', A .. 'SignoffSeries()', ''],
  ['trailers', 'gT', 'fds', A .. 'Trailers()', ''],
  ['squash-into', 'gs', 's', A .. 'SquashInto()', ''],
  ['drop-commit', 'gR', 's', A .. 'DropCommit()', ''],
  ['move-commit', 'gp', 's', A .. 'MoveCommit()', ''],
  ['absorb', 'ga', 'fds', A .. 'Absorb()', ''],
  ['reword', 'r', 'fds', A .. 'Reword()', ''],
  ['finish', 'ZZ', 'fds', A .. 'Finish()', ''],
  ['abort', 'X', 'fds', A .. 'Abort()', ''],
  ['undo', 'u', 'fds', A .. 'Undo()', ''],
  ['refresh', '<F5>', 'fds', A .. 'Refresh()', ''],
  ['next-commit', 'J', 'fds', A .. 'NextCommit(1)', ''],
  ['prev-commit', 'K', 'fds', A .. 'NextCommit(-1)', ''],
  ['show-commit', 'D', 'fds', A .. 'ShowCommit()', ''],
  ['more-context', '+ =', 'fds', A .. 'Context(1)', ''],
  ['less-context', '-', 'fds', A .. 'Context(-1)', ''],
  ['function-context', 'W', 'fds', A .. 'FuncContext()', ''],
  ['ignore-whitespace', 'w', 'fds', A .. 'IgnoreWs()', ''],
  ['show-whitespace', 'gl', 'fds', A .. 'ShowWs()', ''],
  ['search', 'g/', 'f', A .. 'Filter()', ''],
  ['search-list', 'g/', 'ds', A .. 'SearchList()', ''],
  ['all-files', 'gD', 'fds', A .. 'AllFiles()', ''],
  ['load-diff', 'gd', 'd', A .. 'LoadDiff()', ''],
  ['series-pane', 'gS', 'fds', V .. 'Toggle("series")', ''],
  ['message-pane', 'gc', 'fds', V .. 'Toggle("message")', ''],
  ['zoom', 'o', 'fds', V .. 'Zoom()', ''],
  ['quit', 'q', 'fds', V .. 'Close()', ''],
  ['help', '?', 'fds', A .. 'Help()', ''],
]

# The keys of action name, after g:carve_keys.
def KeysOf(name: string, def_keys: string): list<string>
  var k = get(get(g:, 'carve_keys', {}), name, def_keys)
  return k == 'none' ? [] : split(k)
enddef

# The keys of the buffer of pane p (f, d or s).
export def Install(p: string)
  for [name, ks, panes, ncall, xcall] in TABLE
    if stridx(panes, p) < 0
      continue
    endif
    # in Series a key acts on the commit of the cursor row, and while a
    # commit is placed no key but its own acts (carve#actions#Gated)
    var series = p == 's' ? 'v:true' : 'v:false'
    for k in KeysOf(name, ks)
      execute 'nnoremap <buffer> <silent> <nowait> ' .. k
        .. ' <Cmd>call carve#actions#Gated(' .. string(ncall) .. ', ' .. series .. ')<CR>'
      if xcall != ''
        execute 'xnoremap <buffer> <silent> <nowait> ' .. k
          .. ' <Cmd>call carve#actions#Gated(' .. string(xcall) .. ', v:false)<CR>'
      endif
    endfor
  endfor
  InstallPrefixes(p)
enddef

# The first key of each key of pane p of two characters (g of gs), once
# each.
def Prefixes(p: string): list<string>
  var out: list<string> = []
  for [name, ks, panes, _, _] in TABLE
    if stridx(panes, p) >= 0
      for k in KeysOf(name, ks)
        if strchars(k) == 2 && index(out, k[0]) < 0
          add(out, k[0])
        endif
      endfor
    endif
  endfor
  return out
enddef

# Whether the mapping of lhs in normal mode is the user's: one there is
# that the plugin did not make.
def UsersMapping(lhs: string): bool
  var m = maparg(lhs, 'n', false, true)
  return !empty(m) && (!m.buffer || m.rhs !~ 'carve#view#Prefix')
enddef

# A prefix alone, with no second key within 'timeoutlen' or one Vim does
# not map, waits for it with a hint (carve#view#Prefix), unless the user
# maps the prefix alone. Prefix then ? is the list of what follows it,
# unless it is a key of the plugin's or the user's own. Vim's own g?
# gives way to it in these buffers. b:carve_menus has the prefixes with
# the list.
def InstallPrefixes(p: string)
  var mine = mapnew(PrefixKeysAll(p), (_, e) => e[0])
  b:carve_menus = []
  for pre in Prefixes(p)
    var args = string(pre) .. ', ' .. string(p)
    if !UsersMapping(pre)
      execute 'nnoremap <buffer> <silent> ' .. pre .. ' <Cmd>call carve#view#Prefix(' .. args .. ')<CR>'
    endif
    if index(mine, pre .. '?') < 0 && !UsersMapping(pre .. '?')
      execute 'nnoremap <buffer> <silent> ' .. pre .. '? <Cmd>call carve#view#PrefixMenu(' .. args .. ')<CR>'
      add(b:carve_menus, pre)
    endif
  endfor
enddef

# Every key of pane p of two characters, [[key, name]].
def PrefixKeysAll(p: string): list<list<string>>
  var out: list<list<string>> = []
  for pre in Prefixes(p)
    out += PrefixKeys(pre, p)
  endfor
  return out
enddef

# The keys of pane p of two characters that start with pre, with their
# actions: [[key, name]], in the order of the keys.
export def PrefixKeys(pre: string, p: string): list<list<string>>
  var out: list<list<string>> = []
  for [name, ks, panes, _, _] in TABLE
    if stridx(panes, p) >= 0
      for k in KeysOf(name, ks)
        if strchars(k) == 2 && k[0] ==# pre
          add(out, [k, name])
        endif
      endfor
    endif
  endfor
  # by letter, gs before gS, as the TUI
  return sort(out, (a, b) => tolower(a[0]) != tolower(b[0])
    ? (tolower(a[0]) < tolower(b[0]) ? -1 : 1)
    : a[0] == b[0] ? 0 : a[0] < b[0] ? 1 : -1)
enddef

# The rows of the menu after pre in pane p, "gt  what it does", for the
# keys of the actions the help of p lists.
export def PrefixRows(help: dict<any>, pre: string, p: string, busy: bool,
    conflicts: bool): list<string>
  var out: list<string> = []
  for [k, name] in PrefixKeys(pre, p)
    for h in help.actions
      if h.name == name && Here(name, h.panes, p, busy, conflicts)
        add(out, k .. '  ' .. h.brief)
      endif
    endfor
  endfor
  return out
enddef

# The Message pane is Vim's for writing: only the keys of the panes, which
# no writing needs.
const MESSAGE_KEYS = ['next-pane', 'prev-pane', 'series-pane', 'message-pane']

export def InstallMessage()
  for [name, ks, _, ncall, _] in TABLE
    if index(MESSAGE_KEYS, name) >= 0
      for k in KeysOf(name, ks)
        execute 'nnoremap <buffer> <silent> ' .. k .. ' <Cmd>call ' .. ncall .. '<CR>'
      endfor
    endif
  endfor
enddef

# The first key of action name in effect here, or '' without one.
export def KeyOf(name: string): string
  for [n, ks, _, _, _] in TABLE
    if n == name
      return get(KeysOf(n, ks), 0, '')
    endif
  endfor
  return ''
enddef

# msg with the TUI's key names ({finish}) as the keys in effect here.
export def Expand(msg: string): string
  # {keep} is no action of its own: the finish, then y at its question
  var out = substitute(msg, '{keep}', '{finish} then y', 'g')
  for [name, ks, _, _, _] in TABLE
    if stridx(out, '{' .. name .. '}') >= 0
      out = substitute(out, '{' .. name .. '}', escape(get(KeysOf(name, ks), 0, name), '&\\'), 'g')
    endif
  endfor
  return out
enddef

# What an action does in the help: its call in normal mode.
export def Call(name: string): string
  for [n, _, _, ncall, _] in TABLE
    if n == name
      return ncall
    endif
  endfor
  return ''
enddef

# Whether the help of pane p (f, d, s or m) lists the action: the help
# lists it there (panes: f Files, d diff, s Series, m Message, o only
# while something is in progress, c only with conflicts) and it has a key
# there.
def Here(name: string, panes: string, p: string, busy: bool,
    conflicts: bool): bool
  if stridx(panes, p) < 0 || (stridx(panes, 'o') >= 0 && !busy)
      || (stridx(panes, 'c') >= 0 && !conflicts)
    return false
  endif
  if p == 'm'
    return index(MESSAGE_KEYS, name) >= 0
  endif
  for [n, _, bound, _, _] in TABLE
    if n == name
      return stridx(bound, p) >= 0
    endif
  endfor
  return false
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

# The rows of the help of the server (state.Help()), with the keys in
# effect here and only the actions the plugin has: with a filter the
# actions that match it, with all every action with its long
# description, else those of pane p (f, d, s or m). A row is {text, name
# (the action it runs, '' for none), title}.
export def HelpRows(help: dict<any>, p: string, all: bool, filter: string,
    busy: bool, conflicts: bool): list<dict<any>>
  var out: list<dict<any>> = []
  if all && filter == ''
    add(out, {text: 'Bind keys with g:carve_keys (:help carve-keys).', name: '', title: false})
  endif
  var ic = filter !~ '\u'
  var sec = ''
  for h in help.actions
    var ks = join(mapnew(copy(TABLE), (_, e) => e[0] == h.name ? join(KeysOf(h.name, e[1]), ' ') : '')->filter((_, k) => k != ''))
    if ks == '' && Call(h.name) == ''
      continue
    endif
    ks = ks == '' ? '(none)' : ks
    if filter != ''
      var hay = ks .. ' ' .. h.name .. ' ' .. h.brief
      if (ic ? stridx(tolower(hay), filter) : stridx(hay, filter)) < 0
        continue
      endif
    elseif !all && !Here(h.name, h.panes, p, busy, conflicts)
      continue
    endif
    if h.section != sec
      if !empty(out)
        add(out, {text: '', name: '', title: false})
      endif
      add(out, {text: h.section, name: '', title: true})
      sec = h.section
    endif
    if !all
      add(out, {text: printf('  %-14s %s', ks, h.brief), name: h.name, title: false})
      continue
    endif
    var first = true
    for l in Wrap(Expand(h.help), 52)
      add(out, {text: printf('  %-18s %s', first ? ks : '', l), name: first ? h.name : '', title: false})
      first = false
    endfor
  endfor
  if all && filter == ''
    out += mapnew(['', 'Vim''s own', '  Moving, search (/ n N), ranges (v V), windows (CTRL-W)',
      '  and the rest are Vim''s.', '', 'In the Message pane',
      '  Vim writes: :w keeps the draft (or rewords the commit shown),',
      '  c in another pane commits.', '', 'Commands',
      '  :CarveLine n12 goes to a line, :''<,''>CarveSubstitute s/a/b/',
      '  replaces in the work tree. :help carve for more.', '', help.after_title]
      + mapnew(Wrap(Expand(help.after), 52), (_, l) => '  ' .. l),
      (k, t) => ({text: t, name: '', title: t != '' && t[0] != ' '}))
  endif
  return out
enddef
