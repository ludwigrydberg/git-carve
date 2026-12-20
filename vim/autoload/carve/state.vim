vim9script
# The state of a view (t:carve) and the loading of it from the server,
# without buffers: the files, the series, the commit shown, the diff of
# the pane, the operation in progress and the message.

import autoload 'carve/server.vim'
import autoload 'carve/model.vim'
import autoload 'carve/keys.vim'

# The state of a new view, from the hello of its server.
export def New(hello: dict<any>): dict<any>
  return {
    top: hello.top,
    files: [], tracked: [], rows: [], cur: {kind: '', path: ''},
    series: {base: '', commits: [], older: [], more: false},
    # commits under the series shown, carve.seriesStep more each time
    below: 0, step: get(hello, 'seriesStep', 5),
    commit: '', label: '', cfiles: [],
    diff: model.NoteRows([]), dkey: '', dkind: 'unstaged',
    all: get(hello, 'allFiles', false), ctx: 3, fctx: false, ignore_ws: false,
    signoff: get(hello, 'signoff', false),
    status: '', splitting: false, branch: '', marks: {}, smarks: {}, place: {}, zoom: '',
    # the Message window's height to read in, the diff's top line kept
    msg_read: 0, msg_set: 0, diff_top: 0,
    untracked: [], scan: 0, scanning: false,
    force: '',
    filter: '',
    opkeys: '',
    # the comment character of the last template (Template)
    template_comment: '',
  }
enddef

export def S(): dict<any>
  if !exists('t:carve')
    throw 'carve: this tab has no carve view'
  endif
  return t:carve
enddef

# --- requests ------------------------------------------------------------

export def Error(msg: string)
  echohl ErrorMsg
  for l in split(keys.Expand(msg), "\n")
    echomsg l
  endfor
  echohl None
enddef

# A warning of the server, its key names as the keys in effect here.
export def Warn(msg: string)
  echohl WarningMsg
  for l in split(keys.Expand(trim(msg)), "\n")
    echomsg l
  endfor
  echohl None
enddef

export def Say(msg: string)
  redraw
  echo Fit(trim(keys.Expand(msg)))
enddef

# The columns at the right of the command line that Vim keeps for
# 'showcmd' and 'ruler': a message into them asks for Enter.
def Reserved(): number
  var status = &laststatus == 2 || (&laststatus == 1 && winnr('$') > 1)
  var n = &ruler && !status ? 18 : 0
  if &showcmd && (!exists('&showcmdloc') || &showcmdloc == 'last')
    n += 10 + (!&ruler || status ? 1 : 0)
  endif
  return n
enddef

# A message of one line cut to the width, as the TUI cuts it: a line that
# wraps asks for Enter, which takes the next key. The keys after its last
# two spaces stay, and the cut shows as ~ without UTF-8.
def Fit(m: string): string
  var room = &columns - 1 - Reserved()
  if m =~ "\n" || strdisplaywidth(m) <= room
    return m
  endif
  var cut = strridx(m, '  ')
  var tail = cut > 0 ? strpart(m, cut) : ''
  var head = cut > 0 ? strpart(m, 0, cut) : m
  var ell = &encoding == 'utf-8' ? "\u2026" : '~'
  if strdisplaywidth(ell .. tail) >= room
    [head, tail] = [m, '']
  endif
  while head != '' && strdisplaywidth(head .. ell .. tail) > room
    head = strcharpart(head, 0, strchars(head) - 1)
  endwhile
  return head .. ell .. tail
enddef

# The answer to req without showing anything.
export def Quiet(req: dict<any>): dict<any>
  var a: dict<any>
  try
    a = server.Request(S().top, req)
  catch /^carve:/
    a = {ok: false, err: v:exception}
  endtry
  return a
enddef

# The answer to req, with its error or warnings shown.
export def Ask(req: dict<any>): dict<any>
  var a = Quiet(req)
  if !a.ok
    Error(get(a, 'err', 'failed') .. (get(a, 'detail', '') != '' ? "\n" .. a.detail : ''))
  elseif get(a, 'warn', '') != ''
    Warn(a.warn)
  endif
  return a
enddef

# The help of every action from the server (ops/help.c), asked once.
export def Help(): dict<any>
  var st = S()
  if !has_key(st, 'help')
    var a = Ask({op: 'help'})
    st.help = a.ok ? a : {actions: [], after_title: '', after: ''}
  endif
  return st.help
enddef

# --- loading -------------------------------------------------------------

# The files and the series, and the commit shown in them. A commit that is
# gone (rewritten) is followed by its place in the series.
export def LoadAll(): string
  var st = S()
  # the tracked files now, the untracked ones of the last scan until the
  # one this starts is done (TakeUntracked), as the TUI does
  # F5 reads the configuration again, as the TUI's does
  var a = Quiet({op: 'files', untracked: 'later', reread: get(st, 'reread', false)})
  st.reread = false
  if !a.ok
    return get(a, 'err', 'carve: no answer')
  endif
  st.tracked = a.files
  st.scan += 1
  st.scanning = get(a, 'scan', false)
  if !get(a, 'scan', false)
    st.untracked = []
  endif
  st.files = WithUntracked(st.tracked, st.untracked)
  var old = st.commit
  var was = model.SeriesAll(st.series)
  var at = index(mapnew(was, (_, c) => c.id), old)
  var s = Quiet(st.below > 0 ? {op: 'series', below: string(st.below)} : {op: 'series'})
  st.series = s.ok ? model.Series(s, st.below) : {base: '', commits: [], older: [], more: false}
  var all = model.SeriesAll(st.series)
  if old != '' && index(mapnew(copy(all), (_, c) => c.id), old) < 0
    st.commit = at >= 0 && at < len(all) ? all[at].id : ''
  endif
  LoadCommit()
  var o = Quiet({op: 'status'})
  st.status = o.ok ? o.line : ''
  st.splitting = o.ok && o.split
  st.branch = o.ok ? get(o, 'branch', '') : ''
  # the keys of what is in progress, as the TUI's status line has them
  st.opkeys = o.ok ? keys.Expand(get(o, 'keys', '')) : ''
  st.dkey = ''
  return ''
enddef

# The Files rows of the files, those the filter (g/ in Files) keeps.
export def MakeRows()
  var st = S()
  st.rows = model.FileRows(Kept(st.files), st.commit == '' ? {} : {id: st.commit, label: st.label}, Kept(st.cfiles))
enddef

# The files whose path (or a rename's old one) matches the filter, as the
# TUI matches: smart case, anywhere in the path.
def Kept(files: list<dict<any>>): list<dict<any>>
  var st = S()
  if st.filter == ''
    return files
  endif
  var ic = st.filter !~ '\u'
  var Has = (p: string) => (ic ? stridx(tolower(p), tolower(st.filter)) : stridx(p, st.filter)) >= 0
  return filter(copy(files), (_, f) => Has(f.path) || Has(get(f, 'from', '')))
enddef

# The Files rows, with the files of the commit shown.
export def LoadCommit()
  var st = S()
  st.label = ''
  st.cfiles = []
  for c in model.SeriesAll(st.series)
    if c.id == st.commit
      st.label = c.label
    endif
  endfor
  if st.commit != ''
    var a = Quiet({op: 'commit-files', commit: st.commit})
    st.cfiles = a.ok ? a.files : []
  endif
  MakeRows()
enddef

# The tracked files and those untracked files that git does not track by
# now, by path.
def WithUntracked(tracked: list<dict<any>>, untracked: list<dict<any>>): list<dict<any>>
  var known: dict<bool> = {}
  for f in tracked
    known[f.path] = true
  endfor
  var out = tracked + filter(copy(untracked), (_, f) => !has_key(known, f.path))
  return sort(out, (x, y) => x.path < y.path ? -1 : x.path > y.path ? 1 : 0)
enddef

# The untracked files of the scan that load scan started, once it is done:
# 'wait' while it runs, 'gone' when a newer load or another view took its
# place, 'done' when they are in the files and rows.
export def TakeUntracked(scan: number): string
  var st = S()
  if scan != st.scan || !st.scanning
    return 'gone'
  endif
  var a = Quiet({op: 'untracked'})
  if get(a, 'busy', false) || (a.ok && !a.ready)
    return 'wait'
  endif
  st.scanning = false
  if !a.ok
    return 'gone'
  endif
  st.untracked = a.files
  st.files = WithUntracked(st.tracked, st.untracked)
  MakeRows()
  return 'done'
enddef

# The request of the diff the pane shows for kind and path, {} for none.
def DiffRequest(kind: string, path: string): dict<any>
  var st = S()
  var many = st.all && (kind == 'unstaged' || kind == 'staged' || kind == 'commit')
  if !many && path == ''
    return {}
  endif
  if kind == 'conflict'
    # its conflicts as the TUI shows them, which O and T take one by one
    return {op: 'conflicts', path: path}
  endif
  var req: dict<any> = many ? {all: true} : {path: path}
  # gd: loaded although it is big or skipped, until another file is
  if st.force != '' && st.force == kind .. ':' .. (many ? '' : path)
    req.force = true
  endif
  if kind == 'commit'
    # the status tells the server a whole file to measure
    for f in st.cfiles
      if !many && f.path == path
        req.status = f.status
      endif
    endfor
    return extend(req, {op: 'show', commit: st.commit})
  endif
  for f in st.files
    if !many && f.path == path
      extend(req, {x: f.x, y: f.y})
    endif
  endfor
  return extend(req, {op: 'diff', cached: kind == 'staged', context: st.ctx,
    function_context: st.fctx, ignore_ws: st.ignore_ws})
enddef

# gd: the diff shown loaded although it is big or skipped.
export def ForceDiff()
  var st = S()
  var many = st.all && (st.dkind == 'unstaged' || st.dkind == 'staged' || st.dkind == 'commit')
  st.force = st.dkind .. ':' .. (many ? '' : st.cur.path)
enddef

# The diff for the Files row under the cursor, unless it is loaded.
# Returns whether it was loaded again.
export def LoadDiff(force: bool = false): bool
  var st = S()
  var kind = st.cur.kind
  var req = DiffRequest(kind, st.cur.path)
  # the view of all files shows the files the filter leaves, as the TUI
  var key = string(req) .. (get(req, 'all', false) ? st.filter : '')
  if !force && key == st.dkey
    return false
  endif
  st.dkey = key
  st.marks = {}
  st.dkind = kind
  if empty(req)
    st.diff = model.NoteRows(['(no file here)'])
    return true
  endif
  var a = Quiet(req)
  if !a.ok
    st.diff = model.NoteRows(split(get(a, 'err', 'carve: no answer'), "\n"))
    return true
  endif
  if get(a, 'not_loaded', '') != ''
    st.diff = model.NoteRows([keys.Expand(a.not_loaded)])
    return true
  endif
  if has_key(a, 'rows')
    st.diff = model.ConflictRows(st.cur.path, mapnew(a.rows, (_, r) => r[0] == 'note' ? [r[0], r[1], keys.Expand(r[2])] : r))
    return true
  endif
  if get(req, 'all', false) && st.filter != ''
    var shown: dict<bool> = {}
    for r in st.rows
      if has_key(r, 'path')
        shown[r.path] = true
      endif
    endfor
    filter(a.files, (_, f) => has_key(shown, f.path))
  endif
  # the notes name the keys as the TUI's ({load-diff}), these are ours
  for f in a.files
    if has_key(f, 'note')
      f.note = keys.Expand(f.note)
    endif
  endfor
  var status: dict<string> = {}
  for r in st.rows
    if r.kind == kind && has_key(r, 'path')
      status[r.path] = r.status
    endif
  endfor
  st.diff = model.DiffRows(a.files, status)
  if empty(st.diff.lines)
    var what = {staged: 'staged', commit: 'commit'}
    st.diff = model.NoteRows(['(no ' .. get(what, kind, 'unstaged') .. ' changes)'])
  endif
  return true
enddef

# The message the Message pane shows: the draft, or the commit's message.
export def Message(): list<string>
  var st = S()
  if st.commit != ''
    return CommitMessage(st.commit)
  endif
  var a = Quiet({op: 'message'})
  return a.ok ? Lines(a.text) : []
enddef

# The message of commit.
export def CommitMessage(commit: string): list<string>
  var a = Quiet({op: 'commit-message', commit: commit})
  return a.ok ? Lines(a.text) : []
enddef

# The start of a new message: the subsystem prefix, a split's message.
# Its comment character, one no line of a split's message starts with,
# is in S().template_comment.
export def Template(): list<string>
  var a = Quiet({op: 'template'})
  var st = S()
  st.template_comment = a.ok ? get(a, 'comment', '') : ''
  return a.ok ? Lines(a.text) : []
enddef

# The lines of text without the empty ones at its end.
export def Lines(text: string): list<string>
  var l = split(text, "\n", 1)
  while !empty(l) && l[-1] == ''
    remove(l, -1)
  endwhile
  return l
enddef

export def InProgress(): bool
  return S().status != ''
enddef
