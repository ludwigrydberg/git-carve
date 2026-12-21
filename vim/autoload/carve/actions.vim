vim9script
# What the keys do, as in the TUI: each action asks git-carve-serve and
# reads the view again. Line operations send the id of the diff they were
# chosen from (expect), and a diff that changed meanwhile is read again
# for the user to choose again. An operation that rewrites a commit is
# one request: the commit ids of a second would be gone.

import autoload 'carve/state.vim'
import autoload 'carve/model.vim'
import autoload 'carve/pane.vim'
import autoload 'carve/edit.vim'
import autoload 'carve/view.vim'
import autoload 'carve/keys.vim' as keymap

const STALE = 'the diff changed since it was shown'

# --- running -------------------------------------------------------------

# Run the requests in order until one fails, then read the view again
# (also after a failure, which may have changed something, or a server
# that gave no answer). Only requests that change no commit go together.
# Returns whether all went through.
# What an interrupted operation left behind, cleaned up after the server's
# question, as the TUI offers it at startup.
export def Leftovers()
  if !exists('t:carve')
    return
  endif
  if get(t:carve, 'cleanup', false)
    t:carve.cleanup = false
    redraw
    Run([{op: 'gc'}])
  endif
  if get(t:carve, 'kept', '') != ''
    state.Warn(t:carve.kept)
    t:carve.kept = ''
  endif
enddef

def Run(reqs: list<dict<any>>, msg: string = ''): bool
  var ok = true
  var said = ''
  var stale = false
  var err = ''
  var asked = ''
  var warn = ''
  var undoable = false
  for req in reqs
    var a = Answered(req)
    if !a.ok
      ok = false
      if has_key(a, 'said')
        # a question the user answered: what that leaves to say
        asked = a.said
        break
      endif
      stale = get(a, 'err', '') =~ STALE
      err = get(a, 'err', 'failed') .. (get(a, 'detail', '') != '' ? "\n" .. a.detail : '')
      break
    endif
    warn ..= get(a, 'warn', '')
    said = get(a, 'msg', said)
    undoable = undoable || get(a, 'undoable', false)
  endfor
  pane.Refresh()
  redraw
  if asked != '' || (!ok && err == '' && !stale)
    state.Say(keymap.Expand(asked))
  elseif stale
    state.Error('carve: the file changed since its diff was shown, it is read again: choose again')
  elseif !ok
    state.Error(err)
  elseif warn != ''
    # after the redraw, which would wipe it, and in place of the message
    state.Warn(warn)
  else
    # the first line, more would ask for Enter, and the key that takes
    # it back while nothing is in progress, as the TUI says
    var line = msg != '' ? msg : get(split(said, "\n"), 0, '')
    state.Say(line .. (line != '' && undoable && !state.InProgress()
      && keymap.KeyOf('undo') != '' ? '  {undo}: undo' : ''))
  endif
  return ok
enddef

# A question of the server with the key in its end, the only one it
# names: a path or a subject in the rest may hold {undo} too.
def Question(q: string): string
  const undoes = ' ({undo} undoes it)'
  if q[-len(undoes) :] ==# undoes
    return q[: -len(undoes) - 1] .. keymap.Expand(undoes)
  endif
  return q
enddef

# The answer to req, with the server's questions asked (git-carve-serve
# asks what the TUI asks): on yes the request again with the fields of
# again, on no what declined says. A question after the request stopped
# (a move's conflict) leaves it on yes (kept) and sends no on no. An
# answer that ends at a question has said.
def Answered(req: dict<any>): dict<any>
  var a = state.Quiet(req)
  while !a.ok && has_key(a, 'ask')
    if has_key(a, 'again')
      # a question before the request: the dialog, only y says yes
      var yes = edit.Confirm(OpTitle(req.op), Question(a.ask))
      if yes <= 0
        return {ok: false, said: yes < 0 ? edit.SMALL : get(a, 'declined', '')}
      endif
      a = state.Quiet(extend(copy(req), a.again))
    elseif edit.Ask(Question(a.ask))
      return {ok: false, said: get(a, 'kept', '')}
    else
      var n = state.Quiet(get(a, 'no', {}))
      return {ok: false, said: n.ok ? get(a, 'declined', '') : get(n, 'err', 'failed')}
    endif
  endwhile
  return a
enddef

# The title of the dialog of a request: its op as words.
def OpTitle(op: string): string
  var t = substitute(op, '-', ' ', 'g')
  return toupper(t[0]) .. t[1 :]
enddef

def Pane(): string
  var st = state.S()
  for [name, id] in items(st.wins)
    if id == win_getid()
      return name
    endif
  endfor
  return ''
enddef

def Err(msg: string)
  state.Error('carve: ' .. msg)
enddef


# --- what an action acts on ----------------------------------------------

# The rows of the diff an action acts on: the marked ones, else the visual
# range, else on a hunk's @@ row the hunk, on a file's row the file, else
# the cursor row.
def DiffRows(visual: bool): list<number>
  var st = state.S()
  if !empty(st.marks)
    return sort(mapnew(keys(st.marks), (_, k) => str2nr(k)), 'n')
  endif
  var first = line('.')
  var last = first
  if visual
    first = min([line('v'), line('.')])
    last = max([line('v'), line('.')])
    execute "normal! \<Esc>"
  elseif first <= len(st.diff.kinds) && st.diff.kinds[first - 1] == 'hunk'
    var h = model.HunkAt(st.diff, first)
    if !empty(h)
      [first, last] = h
    endif
  elseif first <= len(st.diff.kinds) && st.diff.kinds[first - 1] == 'file'
    return model.RowsOf(st.diff, st.diff.paths[first - 1])
  endif
  return range(first, last)
enddef

# The selections of the diff rows of an action, by file, or [] with an
# error said.
def DiffSel(visual: bool): list<list<string>>
  var st = state.S()
  if st.ignore_ws
    Err('line operations are off while whitespace is ignored (w)')
    return []
  endif
  var sel = model.SelectionByPath(st.diff, DiffRows(visual))
  if empty(sel)
    Err('no changed lines here')
  endif
  return sel
enddef

# The Files rows an action acts on: the visual range or the cursor row,
# a section's row as all its files. [{kind, path}, ...]
def FileRows(visual: bool): list<dict<any>>
  var st = state.S()
  var first = line('.')
  var last = first
  if visual
    first = min([line('v'), line('.')])
    last = max([line('v'), line('.')])
    execute "normal! \<Esc>"
  endif
  var out: list<dict<any>> = []
  for n in range(first, last)
    if n < 1 || n > len(st.rows)
      continue
    endif
    var r = st.rows[n - 1]
    if has_key(r, 'path')
      add(out, {kind: r.kind, path: r.path})
    else
      for e in st.rows
        if e.kind == r.kind && has_key(e, 'path')
          add(out, {kind: e.kind, path: e.path})
        endif
      endfor
    endif
  endfor
  return uniq(out)
enddef

# The path the cursor is on, in the Files list or the diff.
def CursorPath(): string
  var st = state.S()
  if Pane() == 'diff'
    var n = line('.')
    return n <= len(st.diff.paths) ? st.diff.paths[n - 1] : ''
  endif
  return st.cur.path
enddef

# The id of the diff of path the lines were chosen from.
def Id(path: string): string
  return get(state.S().diff.ids, path, '')
enddef

# One request on the lines of several files ([[path, sel], ...], an
# empty sel for the whole file), with the ids of their diffs: all of them
# or none.
def Lines(op: string, sel: list<list<string>>): dict<any>
  return {op: op, paths: mapnew(copy(sel), (_, e) => e[0]),
    sels: mapnew(copy(sel), (_, e) => e[1]),
    expects: mapnew(copy(sel), (_, e) => Id(e[0]))}
enddef

# The lines of several files of a commit, for move and drop: one request,
# since the first rewrite would leave the next naming a commit that is
# gone.
def CommitLines(sel: list<list<string>>): dict<any>
  return {paths: mapnew(copy(sel), (_, e) => e[0]), sels: mapnew(copy(sel), (_, e) => e[1])}
enddef

# The lines of a commit are edited in one file at a time (a buffer).
def OneFile(sel: list<list<string>>, what: string): bool
  if len(sel) > 1
    Err(what .. ' takes the lines of one file of a commit at a time')
    return false
  endif
  return true
enddef

# --- staging -------------------------------------------------------------

# Space: in the diff the lines (in a commit: out of it into the work
# tree), in Files the files.
export def Stage(visual: bool)
  if Pane() == 'files'
    StageFile(visual)
    return
  endif
  var st = state.S()
  if st.dkind == 'conflict'
    Err('conflicts: O and T take a side, Enter marks the file resolved')
    return
  endif
  var sel = DiffSel(visual)
  if empty(sel)
    return
  endif
  var reqs = [st.dkind == 'staged' ? Lines('unstage', sel)
    : st.dkind == 'commit' ? extend({op: 'move', commit: st.commit, how: 'out'}, CommitLines(sel))
    : Lines('stage', sel)]
  var verb = st.dkind == 'staged' ? 'unstaged' : st.dkind == 'commit' ? 'taken out of the commit:' : 'staged'
  if Run(reqs, verb .. ' ' .. join(mapnew(sel, (_, e) => e[0] .. ' ' .. e[1]), ', '))
    ToChange(line('.', state.S().wins.diff))
    pane.LookAhead()
  endif
enddef

# The cursor on the first changed row from row n on, as the TUI goes on.
def ToChange(n: number)
  var st = state.S()
  if !win_gotoid(st.wins.diff)
    return
  endif
  var m = min([n, len(st.diff.lines)])
  if m >= 1 && !model.IsChange(st.diff, m)
    var next = model.NextRow(st.diff, m, 1, (k) => model.IsChange(st.diff, k))
    m = next > 0 ? next : m
  endif
  cursor(max([m, 1]), 1)
enddef

# Enter in Files: stage or unstage the files (out of the commit shown).
export def StageFile(visual: bool)
  var st = state.S()
  var files = FileRows(visual)
  if empty(files)
    Err('no file here')
    return
  endif
  var by: dict<list<string>> = {}
  for f in files
    by[f.kind] = get(by, f.kind, []) + [f.path]
  endfor
  var reqs: list<dict<any>> = []
  for [kind, paths] in items(by)
    if kind == 'staged'
      add(reqs, {op: 'unstage-file', paths: paths})
    elseif kind == 'commit'
      add(reqs, extend({op: 'move', commit: st.commit, how: 'out'},
        CommitLines(mapnew(copy(paths), (_, p) => [p, '']))))
    else
      add(reqs, {op: 'stage-file', paths: paths, filtered: st.filter != ''})
    endif
  endfor
  var verb = files[0].kind == 'staged' ? 'unstaged ' : files[0].kind == 'commit' ? 'taken out of the commit: ' : 'staged '
  Run(reqs, verb .. (len(files) == 1 ? files[0].path : len(files) .. ' files'))
enddef

# d: throw the unstaged lines (in a commit: take them out of it and of
# the work tree), in Files the file's unstaged changes.
export def Discard(visual: bool)
  var st = state.S()
  if Pane() == 'files'
    var files = FileRows(visual)
    var un = filter(copy(files), (_, f) => f.kind == 'unstaged')
    var co = filter(copy(files), (_, f) => f.kind == 'commit')
    if !empty(co)
      Run([extend({op: 'drop', commit: st.commit}, CommitLines(mapnew(copy(co), (_, f) => [f.path, ''])))])
    elseif !empty(un)
      # the rename and an untracked file, for the question
      var req: dict<any> = {op: 'discard-file', paths: mapnew(copy(un), (_, f) => f.path)}
      var first = filter(copy(st.files), (_, f) => f.path == un[0].path)
      if len(un) == 1 && !empty(first) && get(first[0], 'from', '') != ''
        req.from = first[0].from
      endif
      Run([req])
    else
      Err('d takes the unstaged changes of a file, or a file of the commit shown')
    endif
    return
  endif
  if st.dkind != 'unstaged' && st.dkind != 'commit'
    Err('only unstaged lines or those of a commit are thrown away, unstage them first')
    return
  endif
  var sel = DiffSel(visual)
  if empty(sel)
    return
  endif
  if st.dkind == 'commit'
    Run([extend({op: 'drop', commit: st.commit}, CommitLines(sel))])
  else
    Run([Lines('discard', sel)])
  endif
enddef

# O and T: our or their side of a conflicted file.
export def TakeSide(theirs: bool)
  var p = CursorPath()
  # T elsewhere opens the trailer menu, as in the TUI
  if theirs && (Pane() == 'series' || p == '' || state.S().cur.kind != 'conflict')
    Trailers()
    return
  endif
  if p == '' || state.S().cur.kind != 'conflict'
    Err('O and T take a side of a conflicted file')
    return
  endif
  var side = theirs ? 'theirs' : 'ours'
  var st = state.S()
  # on a conflict's rows in the diff that conflict, else the whole file
  var n = Pane() == 'diff' && line('.') <= len(st.diff.rows) ? get(st.diff.rows[line('.') - 1], 'conflict', 0) : 0
  Run([n > 0 ? {op: 'resolve', path: p, side: side, n: string(n)} : {op: 'resolve', path: p, side: side}])
enddef

# R: delete the file and stage its deletion.
export def Remove()
  var p = CursorPath()
  if p != ''
    Run([{op: 'remove', paths: [p]}])
  endif
enddef

# gi: never list the untracked file again.
export def Ignore()
  var r = pane.FileRow()
  if get(r, 'kind', '') != 'untracked' || !has_key(r, 'path')
    Err('gi takes an untracked file')
    return
  endif
  Run([{op: 'ignore', paths: [r.path]}])
enddef

# --- marks and moving ----------------------------------------------------

export def Mark()
  var st = state.S()
  if Pane() == 'series'
    SeriesMark()
    return
  endif
  var n = line('.')
  if !model.IsChange(st.diff, n)
    Err('m marks changed lines')
    return
  endif
  if has_key(st.marks, n)
    remove(st.marks, n)
  else
    st.marks[n] = 1
  endif
  pane.DrawMarks()
  cursor(n + 1, 1)
enddef

# gm: the changed line and its pair on the other side.
export def MarkPair()
  var st = state.S()
  var n = line('.')
  var p = model.PairOf(st.diff, n)
  if p == 0
    Err('this line has no pair on the other side')
    return
  endif
  var on = !has_key(st.marks, n)
  for k in [n, p]
    if on
      st.marks[k] = 1
    elseif has_key(st.marks, k)
      remove(st.marks, k)
    endif
  endfor
  pane.DrawMarks()
enddef

export def Clear()
  var st = state.S()
  if Pane() == 'files'
    if st.filter != ''
      st.filter = ''
      state.MakeRows()
      pane.DrawFiles()
      # the view of all files shows them all again
      pane.FilesMoved()
      state.Say('filter cleared')
    endif
    return
  endif
  if Pane() == 'series'
    if !empty(st.smarks)
      st.smarks = {}
      pane.DrawSeries()
      state.Say('marks cleared')
    endif
    return
  endif
  st.marks = {}
  pane.DrawMarks()
enddef

# g/ in Files: only the files whose path matches, as the TUI's / there.
# Empty clears it.
export def Filter()
  var st = state.S()
  var pat = input('filter files: ')
  st.filter = pat
  state.MakeRows()
  pane.DrawFiles()
  # the diff of the row the cursor is on now, before the message: the
  # cursor's autocommand would load it after it and draw over it. The
  # view of all files shows only the files left.
  pane.FilesMoved()
  redraw
  if pat == ''
    state.Say('filter cleared')
    return
  endif
  var n = len(filter(copy(st.rows), (_, r) => has_key(r, 'path')))
  state.Say(keymap.Expand(printf('%d file%s match%s /%s ({clear} clears it)', n, n == 1 ? '' : 's', n == 1 ? 'es' : '', pat)))
enddef

export def SelectHunk()
  var h = model.HunkAt(state.S().diff, line('.'))
  if !empty(h)
    execute 'normal! ' .. h[0] .. 'GV' .. h[1] .. 'G'
  endif
enddef

# ] [ ) ( } {: the next hunk, change block or file, also extending a
# visual range.
export def Next(what: string, dir: number)
  var d = state.S().diff
  var Want = what == 'hunk' ? (n) => d.kinds[n - 1] == 'hunk'
    : what == 'file' ? (n) => d.kinds[n - 1] == 'file'
    : (n) => model.ChangeStart(d, n)
  var from = line('.')
  # { goes to the file before the one the cursor is in, not to its start
  if what == 'file' && dir < 0 && from <= len(d.paths)
    from = get(d.starts, d.paths[from - 1], from)
  endif
  var n = model.NextRow(d, from, dir, Want)
  var visual = mode() =~ "^[vV\<C-v>]"
  if what == 'file' && !visual && len(d.starts) < 2
    # the view of one file: the next file of its section, as the TUI
    pane.StepFile(dir)
    return
  endif
  if n == 0 && what == 'file' && !visual
    # past the last file from the first, as the TUI, never into another
    # section or commit
    n = model.NextRow(d, dir > 0 ? 0 : len(d.lines) + 1, dir, Want)
    var here = line('.') <= len(d.paths) ? d.paths[line('.') - 1] : ''
    if n > 0 && d.paths[n - 1] != here
      pane.ToFile(d.paths[n - 1])
      state.Say(dir > 0 ? 'from the first file' : 'from the last file')
    else
      state.Say(printf('no %s file', dir > 0 ? 'next' : 'previous'))
    endif
    return
  endif
  if n > 0 && what == 'file' && !visual
    # where it was left, the first time at its first change, as the TUI
    pane.ToFile(d.paths[n - 1])
  elseif n > 0
    cursor(n, 1)
  endif
enddef

# :CarveLine n12, o12 or 12 in the diff: that line of the file there.
export def GotoLine(want: string)
  var st = state.S()
  var n = model.RowOfLine(st.diff, CursorPath(), want)
  if n == 0
    Err('no line ' .. want .. ' in the diff of ' .. CursorPath())
    return
  endif
  win_gotoid(st.wins.diff)
  cursor(n, 1)
enddef

# g/: every row of the diff matching a pattern, in the location list.
export def SearchList()
  var st = state.S()
  var pat = input('Search the diff: ')
  if pat == ''
    return
  endif
  var re = (pat =~ '\u' ? '\C' : '\c') .. pat
  var hits: list<dict<any>> = []
  for i in range(len(st.diff.lines))
    var r = st.diff.rows[i]
    if !empty(r) && r.text =~ re
      add(hits, {bufnr: st.bufs.diff, lnum: i + 1,
        text: st.diff.paths[i] .. ':' .. (r.new != 0 ? r.new : r.old) .. ': ' .. r.text})
    endif
  endfor
  if empty(hits)
    Err('no hit for ' .. pat)
    return
  endif
  win_gotoid(st.wins.diff)
  setloclist(0, hits, 'r')
  setloclist(0, [], 'a', {title: 'carve: ' .. pat})
  lopen
enddef

# :'<,'>CarveSubstitute s/a/b/[gi]: replace in those lines of the work
# tree, as the diff showed them, or with ! in the whole file.
export def Substitute(first: number, last: number, expr: string, all: bool)
  var st = state.S()
  var p = CursorPath()
  if all
    Run([{op: 'substitute', path: p, all: true, expr: expr}])
    return
  endif
  if st.dkind != 'unstaged'
    Err('the lines are replaced in the work tree, from the unstaged diff')
    return
  endif
  var sel = model.SelectionByPath(st.diff, range(first, last))
  if empty(sel)
    Err('no changed lines here')
    return
  endif
  if len(sel) > 1
    Err('the lines of one file at a time are replaced')
    return
  endif
  Run([{op: 'substitute', path: sel[0][0], sel: sel[0][1], expr: expr, expect: Id(sel[0][0])}])
enddef

# --- editing -------------------------------------------------------------

# e: the file at the line, the commit's lines as it has them, or in
# Series the commit's message.
export def Edit(visual: bool)
  var st = state.S()
  var pn = Pane()
  if pn == 'series'
    Reword()
    return
  endif
  if pn == 'diff' && st.dkind == 'commit'
    EditCommitLines(visual)
    return
  endif
  var p = CursorPath()
  if p == ''
    Err('no file here')
    return
  endif
  var lnum = 1
  if pn == 'diff'
    var r = st.diff.rows[line('.') - 1]
    lnum = empty(r) ? 1 : max([r.new, r.old, 1])
  endif
  execute 'tabedit +' .. lnum .. ' ' .. fnameescape(st.top .. '/' .. p)
enddef

# E: the whole work-tree file, a commit's line followed to the work tree
# by the server, from Series one of the commit's files from a list.
export def OpenWhole()
  var st = state.S()
  var pn = Pane()
  if pn == 'series'
    OpenFromSeries()
    return
  endif
  var p = CursorPath()
  if p == ''
    Err('no file here')
    return
  endif
  if pn == 'diff' && st.dkind == 'commit'
    var r = st.diff.rows[line('.') - 1]
    OpenPlace({op: 'place', commit: st.commit, path: p, line: empty(r) || r.new < 1 ? 0 : r.new})
  elseif pn == 'files' && st.cur.kind == 'commit'
    OpenPlace({op: 'place', commit: st.commit, path: p})
  else
    Edit(false)
  endif
enddef

# The file and line the server answers q with, in a new tab.
def OpenPlace(q: dict<any>)
  var a = state.Ask(q)
  if !a.ok
    return
  endif
  execute 'tabedit +' .. a.line .. ' ' .. fnameescape(state.S().top .. '/' .. a.path)
  if get(a, 'moved', false)
    echo 'carve: ' .. a.msg
  endif
enddef

# E in the Series pane: the commit's files (the changed files on the work
# tree row), one opened at the first line it changes.
def OpenFromSeries()
  var st = state.S()
  var c = SeriesCommit()
  var files: list<dict<any>> = []
  if c == ''
    files = mapnew(copy(st.files), (_, f) => ({path: f.path, status: f.x .. f.y}))
  elseif c == st.commit
    files = st.cfiles
  else
    var a = state.Quiet({op: 'commit-files', commit: c})
    files = a.ok ? a.files : []
  endif
  if empty(files)
    Err('no files')
    return
  endif
  var Open = (n: number) => {
    var f = files[n - 1]
    if c != '' && f.status == 'D'
      Err('the commit deletes ' .. f.path)
    else
      OpenPlace({op: 'place', commit: c, path: f.path})
    endif
  }
  if len(files) == 1
    Open(1)
    return
  endif
  edit.PickFiltered('Open a file of the ' .. (c == '' ? 'work tree' : 'commit') .. ' whole',
    mapnew(copy(files), (_, f) => f.status .. ' ' .. f.path), Open)
enddef

def EditCommitLines(visual: bool)
  var st = state.S()
  var rows = DiffRows(visual)
  var sel = model.SelectionByPath(st.diff, rows)
  if empty(sel)
    Err('no changed lines here')
    return
  endif
  if !OneFile(sel, 'e')
    return
  endif
  var [p, s] = sel[0]
  var mine = filter(copy(rows), (_, n) => st.diff.paths[n - 1] == p && model.IsChange(st.diff, n))
  var commit = st.commit
  var name = 'carve://' .. st.top .. '/' .. st.label .. '/' .. p .. ' ' .. s
  edit.Buffer(name, model.NewText(st.diff, mine), &filetype, (lines) => {
    var ok = Run([{op: 'edit', commit: commit, path: p, sel: s,
      text: join(lines, "\n") .. "\n"}])
    return ok || state.InProgress()
  })
enddef

# r: the message of the commit shown (HEAD's when none is) in the Message
# pane, where :w rewords it.
export def Reword()
  var st = state.S()
  if st.commit == ''
    if empty(st.series.commits)
      Err('no commit yet')
      return
    endif
    pane.Show(st.series.commits[0].id)
  endif
  view.Focus('message')
  state.Say('edit the message, :w rewords ' .. state.S().label)
enddef

# :w in the Message pane: keep the draft, or reword the commit shown.
export def MessageWrite()
  var st = state.S()
  if !empty(pane.PendingOf())
    PendingWrite(pane.PendingOf())
    return
  endif
  if getbufvar(st.bufs.message, 'carve_shown', '') == ''
    pane.SaveDraft()
    state.Say('the message is kept: c commits with it')
    return
  endif
  var text = pane.MessageText()
  if empty(text)
    Err('the message is empty')
    return
  endif
  # the commit the message was written for, which may have moved on
  var target = getbufvar(st.bufs.message, 'carve_shown', '')
  if Run([{op: 'reword', commit: target, message: join(text, "\n")}])
    setbufvar(st.bufs.message, '&modified', 0)
    pane.DrawMessage(true)
  endif
enddef

# --- committing ----------------------------------------------------------

# The message being written, [] for none.
def Draft(): list<string>
  pane.SaveDraft()
  var a = state.Quiet({op: 'message'})
  return a.ok ? state.Lines(a.text) : []
enddef

# c: commit what is staged with the message of the Message pane. Without
# one the pane is there to write it, from the template.
export def Commit()
  var st = state.S()
  if empty(Draft())
    if st.commit != ''
      pane.Show('')
    endif
    view.Focus('message')
    pane.MessageEnter()
    state.Say('write the message, then c (in another pane) commits')
    return
  endif
  if Run([{op: 'commit', draft: true, signoff: st.signoff}])
    pane.DrawMessage(true)
  endif
enddef

# A: amend HEAD with what is staged, and with the message being written
# if there is one, else with HEAD's.
export def Amend()
  var st = state.S()
  var draft = Draft()
  var text = !empty(draft) ? draft : state.CommitMessage('HEAD')
  var reqs = [{op: 'commit', amend: true, message: join(text, "\n"), signoff: st.signoff}]
  if !empty(draft)
    add(reqs, {op: 'clear-message'})
  endif
  Run(reqs, 'amended HEAD')
  pane.DrawMessage(true)
enddef

export def Signoff()
  var st = state.S()
  st.signoff = !st.signoff
  pane.StatusLines()
  state.Say('sign-off ' .. (st.signoff ? 'on' : 'off'))
enddef

# s: split HEAD, or the older commit shown. The first commit starts with
# the message of the one split.
export def Split()
  var st = state.S()
  # the commit shown, the work tree's HEAD as it was shown: a commit made
  # since outside is not split instead
  var c = st.commit != '' ? st.commit : empty(st.series.commits) ? '' : st.series.commits[0].id
  if c == ''
    Err('no commit to split')
    return
  endif
  if Run([{op: 'split', commit: c}])
    pane.Show('')
    pane.SetDraft(state.Template())
    pane.DrawMessage(true)
  endif
enddef

# ZZ: finish what is in progress, a split or what stopped on a conflict.
export def Finish()
  var st = state.S()
  if st.splitting
    Run([{op: 'split-finish'}])
  elseif state.InProgress()
    Run([{op: 'continue'}])
  else
    Err('nothing in progress')
  endif
enddef

# X: give up what is in progress, everything as it was.
export def Abort()
  var st = state.S()
  if !state.InProgress()
    Err('nothing in progress')
  else
    Run([{op: st.splitting ? 'split-abort' : 'abort'}])
  endif
enddef

# The commits of the series in a menu, under the cursor the commit at
# (the one the lines come from) where given, else the shown one. Done
# gets the id chosen.
def PickCommit(title: string, Done: func, at = '')
  var st = state.S()
  var cs = st.series.commits
  if empty(cs)
    Err('no commits in the series')
    return
  endif
  var ids = mapnew(copy(cs), (_, c) => c.id)
  var cur = max([index(ids, index(ids, at) >= 0 ? at : st.commit) + 1, 1])
  edit.Pick(title, mapnew(copy(cs), (_, c) => printf('%-5s %s %s', c.label, c.short, c.subject)
      .. (c.id == at ? '  (git blame names it)' : '')),
    cur, (n) => Done(cs[n - 1].id))
enddef

# The commit the unstaged lines of sel ([[path, sel]], one file) come
# from where git blame names one, as the TUI's t and f pickers open on
# it, else ''.
def Blamed(sel: list<list<string>>): string
  if len(sel) != 1
    return ''
  endif
  var a = state.Quiet({op: 'blame', path: sel[0][0], sel: sel[0][1]})
  return a.ok && len(get(a, 'commits', [])) == 1 ? a.commits[0].id : ''
enddef

# How many changed lines a selection (n12,o7,n20-22) names, counted as
# the server counts them (sel_lines).
def SelLines(spec: string): number
  var n = 0
  for item in split(spec, ',')
    var m = matchlist(item, '^\s*\%(new:\|old:\|[no]\)\=\(\d\+\)\%(-\(\d\+\)\)\=')
    if empty(m)
      break
    endif
    var a = str2nr(m[1])
    var b = m[2] == '' ? a : str2nr(m[2])
    n += b >= a ? b - a + 1 : 1
  endfor
  return n
enddef

# What t moves of sel ([[path, sel], ...], an empty sel a whole file),
# worded as the server words it (move_scope).
def Scope(sel: list<list<string>>): string
  var lines = 0
  var whole = 0
  for [_, s] in sel
    if s == ''
      whole += 1
    else
      lines += SelLines(s)
    endif
  endfor
  var of = len(sel) == 1 ? sel[0][0] : len(sel) .. ' files'
  if lines > 0 && whole == 0
    return lines .. ' line' .. (lines == 1 ? '' : 's') .. ' of ' .. of
  elseif whole > 0 && lines == 0
    return 'all changes of ' .. of
  endif
  return 'the changes of ' .. of
enddef

# Whether the series has a commit to move into, else an error as the
# TUI's (NO_SERIES_TARGET_MSG).
def HasTarget(): bool
  if empty(state.S().series.commits)
    Err("no commit to move into: all of HEAD's history is published")
    return false
  endif
  return true
enddef

# t: move the unstaged lines (or the files, or what is staged) into an
# older commit, all of them in one rewrite. On a commit's lines: into
# another commit, or a new one.
export def FixupTo(visual: bool)
  var st = state.S()
  if Pane() == 'diff' && st.dkind == 'commit'
    MoveTo(visual)
    return
  endif
  if (Pane() == 'files' && st.cur.kind == 'staged') || (Pane() == 'diff' && st.dkind == 'staged')
    # what is staged as it is now, which must still be so when moved
    if !HasTarget()
      return
    endif
    var shown = state.Ask({op: 'diff', cached: true, all: true})
    if !shown.ok
      return
    endif
    PickCommit('Move what is staged into which commit?', (id) => {
      Run([{op: 'fixup-to', commit: id, cached: true, expect: shown.all_id}])
    })
    return
  endif
  # [[path, sel], ...], whole files (an empty sel) from Files: binary
  # files and modes too
  var sel: list<list<string>> = []
  if Pane() == 'files'
    sel = mapnew(filter(FileRows(visual), (_, f) => f.kind == 'unstaged'), (_, f) => [f.path, ''])
  else
    sel = DiffSel(visual)
  endif
  if empty(sel)
    Err('t moves unstaged lines or files')
    return
  endif
  var req = Lines('fixup-to', sel)
  if st.splitting && !empty(st.series.commits)
    # the one commit a change can go into during a split, after asking
    Run([extend(copy(req), {commit: st.series.commits[0].id})])
    return
  elseif !HasTarget()
    return
  endif
  PickCommit('Move ' .. Scope(sel) .. ' into which commit?', (id) => {
    Run([extend(copy(req), {commit: id})])
  }, Blamed(sel))
enddef

# t on a commit's lines: into another commit of the series, or a new one
# in a gap between them, its message written in the Message pane.
def MoveTo(visual: bool)
  var st = state.S()
  var sel = DiffSel(visual)
  if empty(sel)
    return
  endif
  var cs = st.series.commits
  var items: list<string> = []
  var dest: list<list<string>> = []
  for k in range(len(cs))
    add(items, k == 0 ? '   -- a new commit on top --'
      : '   -- a new commit between ' .. cs[k - 1].label .. ' and ' .. cs[k].label .. ' --')
    add(dest, ['new-after', cs[k].id])
    add(items, (cs[k].id == st.commit ? '*  ' : '   ') .. printf('%-5s %s %s', cs[k].label, cs[k].short, cs[k].subject))
    add(dest, ['into', cs[k].id])
  endfor
  add(items, '   -- a new commit below ' .. cs[-1].label .. ' --')
  add(dest, ['new-before', cs[-1].id])
  var commit = st.commit
  var cur = index(mapnew(copy(dest), (_, e) => e[1]), commit) + 1
  edit.Pick('Move the lines into (a -- row: a new commit there)', items, cur, (n) => {
    var [how, to] = dest[n - 1]
    var req = extend({op: 'move', commit: commit, how: how, dest: to}, CommitLines(sel))
    if how == 'into' && to == commit
      Err('the lines are in that commit already')
    elseif how == 'into'
      Run([req])
    elseif MessageFree()
      # the new commit's message, as the TUI asks the editor for it
      WriteMessage({what: 'move', req: req,
        title: 'Message of the new commit  (:w moves the lines, Esc gives up)'},
        state.Template(), 'the message of the new commit: :w moves the lines, Esc gives up')
    endif
  })
enddef

# f: a fixup! commit of what is staged (else of the lines, staged first)
# for a commit of the series, to be squashed later (S).
export def Fixup(visual: bool)
  var st = state.S()
  var staged = !empty(filter(copy(st.rows), (_, r) => r.kind == 'staged' && has_key(r, 'path')))
  var first: list<dict<any>> = []
  var at = ''
  if !staged
    if Pane() != 'diff' || st.dkind != 'unstaged'
      Err('f makes a fixup! commit of what is staged, or of unstaged lines')
      return
    endif
    var sel = DiffSel(visual)
    if empty(sel)
      return
    endif
    first = [Lines('stage', sel)]
    at = Blamed(sel)
  endif
  PickCommit('A fixup! commit for', (id) => {
    Run(first + [{op: 'fixup', commit: id}])
  }, at)
enddef

# F: an amend! commit with a new message for a commit, written in the
# Message pane, with what is staged.
export def AmendFixup()
  if !MessageFree()
    return
  endif
  PickCommit('An amend! commit for', (id) => {
    var label = ''
    for c in model.SeriesAll(state.S().series)
      label = c.id == id ? c.label : label
    endfor
    label = label == '' ? id[: 6] : label
    WriteMessage({what: 'amend', req: {op: 'fixup', commit: id, amend: true},
      title: 'Message of the amend! commit for ' .. label .. '  (:w commits it, Esc gives up)'},
      state.CommitMessage(id), 'the new message of ' .. label .. ': :w commits the amend!, Esc gives up')
  })
enddef

# S: squash the fixup!, amend! and squash! commits, after asking.
export def Squash()
  Run([{op: 'squash'}])
enddef

# gt: your Signed-off-by on the marked commits, else the commit under the
# cursor in the Series pane or the one shown, after the server's question.
export def SignoffSeries()
  var st = state.S()
  var ids = !empty(st.smarks) ? keys(st.smarks)
    : [Pane() == 'series' ? SeriesCommit() : st.commit]
  if ids == ['']
    Err('gt signs off the commit under the cursor in the Series pane, or the commits marked (m)')
    return
  endif
  if Run([{op: 'signoff', commits: ids}])
    st.smarks = {}
  endif
enddef

# --- trailers ------------------------------------------------------------

# T (gT anywhere): the trailer menu for what the Message pane shows, the
# message being written or a commit, or in the Series pane the marked
# commits. The kinds and the people of the history come from the server.
export def Trailers()
  var st = state.S()
  if state.InProgress()
    Err('finish or abort what is in progress first')
    return
  endif
  var ids: list<string> = []
  var what = 'the message being written'
  if Pane() == 'series' && !empty(st.smarks)
    ids = keys(st.smarks)
    what = 'the ' .. len(ids) .. ' marked commit' .. (len(ids) == 1 ? '' : 's')
  else
    var c = Pane() == 'series' ? SeriesCommit() : st.commit
    if c != ''
      ids = [c]
      what = c[: 6]
    endif
  endif
  if empty(ids) && !MessageFree()
    return
  endif
  # the people with the authors of the commits it goes on
  var menu = state.Ask({op: 'trailer-menu', commits: ids})
  if !menu.ok
    return
  endif
  var rows = mapnew(copy(menu.kinds), (_, k) => k.token) + ['Tidy the trailers: in order, once each']
  edit.Pick('Add a trailer to ' .. what, rows, 1,
    (n) => n > len(menu.kinds) ? TidyTrailers(ids) : TrailerValue(menu.kinds[n - 1], menu.people, get(menu, 'you', false), ids))
enddef

# The trailers of the commits ids in order, after the server's question
# with their new blocks, or with none those of the message being written.
def TidyTrailers(ids: list<string>)
  var st = state.S()
  if !empty(ids)
    if Run([{op: 'trailer-tidy', commits: ids}])
      st.smarks = {}
    endif
    return
  endif
  var text = pane.MessageText()
  var a = state.Ask({op: 'trailer-tidy', text: empty(text) ? '' : join(text, "\n") .. "\n"})
  if a.ok
    SetMessage(a.text)
    echo 'carve: tidied the trailers'
  endif
enddef

# A person typed as Name <email> for trailer kind token: a name, then one
# address in brackets that ends it, with something on both sides of its
# one @ (trailer_person_ok of the server, which checks it again).
def TypePerson(token: string, ids: list<string>)
  var t = input(token .. ': Name <email>: ')
  if t =~ '^\s*[^<>[:space:]][^<>]*<[^<>@[:space:]]\+@[^<>@[:space:]]\+>$'
    AddTrailer(token, t, ids)
  elseif t != ''
    Err(token .. " takes Name <email>, not '" .. t .. "'")
  endif
enddef

# The Message pane's text, kept as the draft.
def SetMessage(text: string)
  var b = state.S().bufs.message
  var lines = split(text, "\n", 1)
  if !empty(lines) && lines[-1] == ''
    remove(lines, -1)
  endif
  deletebufline(b, 1, '$')
  setbufline(b, 1, lines)
  pane.SaveDraft()
enddef

# The value of trailer kind k: a person chosen from a list (you first,
# marked on the screen only, the people of the history, and last a row to
# type someone else, which comes at once with nobody to list), a commit
# (typed, or chosen from the Series pane), or text.
def TrailerValue(k: dict<any>, people: list<string>, you: bool, ids: list<string>)
  if k.value == 'person' && empty(people)
    TypePerson(k.token, ids)
  elseif k.value == 'person'
    var me = you && !empty(people) ? people[0] : ''
    var rows = mapnew(copy(people), (i, p) => i == 0 && p ==# me ? p .. '  (you)' : p)
      + ['Someone else: type Name <email>']
    edit.PickFiltered(k.token .. ': who?', rows,
      (n) => n <= len(people) ? AddTrailer(k.token, people[n - 1], ids) : TypePerson(k.token, ids), true)
  elseif k.value == 'commit'
    # without commits only typing, with no list to offer
    var all = model.SeriesAll(state.S().series)
    var t = input(k.token .. ': a commit' .. (empty(all) ? '' : ' (Enter: choose from a list)') .. ': ')
    if t != ''
      AddTrailer(k.token, t, ids)
      return
    elseif empty(all)
      return
    endif
    edit.Pick(k.token .. ': which commit?',
      mapnew(copy(all), (_, c) => printf('%-5s %s %s', c.label, c.short, c.subject)), 1,
      (n) => AddTrailer(k.token, all[n - 1].id, ids))
  else
    var t = input(k.token .. ': ')
    if t != ''
      AddTrailer(k.token, t, ids)
    endif
  endif
enddef

# The trailer on the commits ids, or with none on the message being
# written in the Message pane, kept as its draft.
def AddTrailer(kind: string, value: string, ids: list<string>)
  var st = state.S()
  if !empty(ids)
    if Run([{op: 'trailer', kind: kind, value: value, commits: ids}])
      st.smarks = {}
    endif
    return
  endif
  var text = pane.MessageText()
  var a = state.Ask({op: 'trailer', kind: kind, value: value,
    text: empty(text) ? '' : join(text, "\n") .. "\n"})
  if !a.ok
    return
  endif
  SetMessage(a.text)
  echo 'carve: added ' .. kind
enddef

# The commit on the Series cursor row, '' on another row.
def SeriesCommit(): string
  var st = state.S()
  # the rows show the series as it would be while a commit is placed
  if !empty(st.place)
    return ''
  endif
  var ids = model.SeriesIds(st.series)
  var n = line('.')
  var id = n >= 1 && n <= len(ids) ? ids[n - 1] : ''
  return id == '-' || id == '...' ? '' : id
enddef

# m in the Series pane: mark or unmark the commit, for squash into.
def SeriesMark()
  var st = state.S()
  var id = SeriesCommit()
  var n = line('.')
  if id == ''
    Err('m marks commits')
    return
  endif
  if has_key(st.smarks, id)
    remove(st.smarks, id)
  else
    st.smarks[id] = 1
  endif
  pane.DrawSeries()
  cursor(n + 1, 1)
  state.Say(keymap.Expand(len(st.smarks) .. ' commit' .. (len(st.smarks) == 1 ? '' : 's')
    .. ' marked: {squash-into} squashes them'))
enddef

# gs: the marked commits (none: the cursor's) into an older commit of the
# series picked from a list, the one below first, with its message or all
# of them edited together.
export def SquashInto()
  var st = state.S()
  if state.InProgress()
    Err('finish or abort what is in progress first')
    return
  endif
  var commits = st.series.commits
  var ids: list<string> = []
  var oldest = -1
  var cur = SeriesCommit()
  # oldest first, as the series has them
  for k in range(len(commits) - 1, -1, -1)
    var c = commits[k]
    if empty(st.smarks) ? c.id == cur : has_key(st.smarks, c.id)
      add(ids, c.id)
      oldest = oldest < 0 ? k : oldest
    endif
  endfor
  if empty(ids)
    Err(keymap.Expand(empty(st.smarks) ? 'on a commit of the series: {squash-into} squashes it'
      : 'the marked commits are not in the series'))
    return
  endif
  var older = commits[oldest + 1 :]
  if empty(older)
    Err('no older commit of the series to squash into')
    return
  endif
  var rows = mapnew(copy(older), (_, c) => printf('%-5s %s %s', c.label, c.short, c.subject))
  var title = 'Squash ' .. len(ids) .. ' commit' .. (len(ids) == 1 ? '' : 's') .. ' into which commit?'
  edit.Pick(title, rows, 1, (k) => SquashIntoTarget(older[k - 1].id, ids))
enddef

# The rewrite question first, as the TUI asks it, then the choice of the
# message, which is not one of the questions Answered asks. k squashes
# with the target's message. e puts all the messages in the Message
# pane, with the commit squashed into shown, where :w squashes and Esc
# gives up. Esc or Enter at the choice gives up.
def SquashIntoTarget(target: string, ids: list<string>)
  var st = state.S()
  if !MessageFree()
    return
  endif
  var req = {op: 'squash-into', target: target, commits: ids}
  var plan = state.Ask(extend(copy(req), {op: 'squash-into-plan'}))
  if !plan.ok
    return
  endif
  # the yes the server asks for, sent again with either message
  var a = state.Quiet(req)
  while !a.ok && has_key(a, 'ask') && has_key(a, 'again')
    var yes = edit.Confirm('Squash into', Question(a.ask))
    if yes <= 0
      state.Say(yes < 0 ? edit.SMALL : get(a, 'declined', 'nothing rewritten'))
      return
    endif
    req = extend(copy(req), a.again)
    a = {ok: false, approved: true}
  endwhile
  if a.ok || !get(a, 'approved', false)
    # done without a question, or refused: what the server said
    pane.Refresh()
    redraw
    if a.ok
      state.Say(get(a, 'msg', ''))
    else
      Err(get(a, 'err', 'failed'))
    endif
    return
  endif
  var choice = edit.Choice('Squash into', 'Which message does the squashed commit get?',
    ['e', 'k', 'E', 'K'], 'e Edit combined message    k Keep target message    Esc Cancel squash',
    'e edit   k keep   Esc cancel')
  if choice == '' || choice == 'small'
    state.Say(choice == 'small' ? edit.SMALL : 'not squashed')
    return
  endif
  if choice ==? 'k'
    if Run([req])
      st.smarks = {}
      pane.DrawSeries()
    endif
    return
  endif
  pane.Show(target)
  var what = len(ids) .. ' commit' .. (len(ids) == 1 ? '' : 's') .. ' into ' .. st.label
  WriteMessage({what: 'squash', req: req,
    title: 'Message of the squash of ' .. what .. '  (:w squashes, Esc gives up)'},
    split(plan.message, "\n"), ':w squashes ' .. what .. ', Esc gives up')
enddef

# Whether the Message pane can take a message for an action: no other
# one waits there, and no reword is unsaved, which it would replace. A
# draft of the work tree is kept first.
def MessageFree(): bool
  var st = state.S()
  var b = st.bufs.message
  if !empty(pane.PendingOf())
    Err('a message waits in the Message pane: :w it or Esc there gives up')
    return false
  endif
  if getbufvar(b, '&modified') && getbufvar(b, 'carve_shown', '') != ''
    Err('the message of ' .. getbufvar(b, 'carve_shown', '')[: 6]
      .. ' is not saved: :w rewords it, or u takes it back')
    return false
  endif
  pane.SaveDraft()
  return true
enddef

# The message of an action (pane.Pending) in the Message pane, the
# cursor there. :w and Esc take it back to the pane it came from.
def WriteMessage(p: dict<any>, lines: list<string>, say: string)
  var from = Pane()
  view.Focus('message')
  pane.Pending(extend(p, {from: from}), lines)
  state.Say(say)
enddef

# :w in the Message pane with the message of an action waiting: the
# action with it. A move stopped on a conflict is done with it too.
def PendingWrite(p: dict<any>)
  var st = state.S()
  var text = filter(pane.MessageText(), (_, l) => l !~ '^#')
  if join(text, '') =~ '^\s*$'
    Err('nothing done: the message is empty')
    return
  endif
  var ok = Run([extend(copy(p.req), {message: join(text, "\n")})])
  if ok || (p.what == 'move' && state.InProgress())
    if p.what == 'squash'
      st.smarks = {}
    endif
    pane.DrawMessage(true)
    pane.DrawSeries()
    Back(p)
  endif
enddef

# After the :w, whose autocommand puts the cursor back in the Message
# pane when it ends.
def Back(p: dict<any>)
  if get(p, 'from', '') != '' && p.from != 'message'
    var tab = tabpagenr()
    timer_start(0, (_) => {
      if tabpagenr() == tab && exists('t:carve')
        view.Focus(p.from)
      endif
    })
  endif
enddef

# Esc in the Message pane: the message of an action given up.
export def GiveUp()
  var p = pane.PendingOf()
  if empty(p)
    return
  endif
  pane.DrawMessage(true)
  Back(p)
  state.Say('given up: nothing changed')
enddef

# ga: move every unstaged change block into the commit that last touched
# its lines, after showing the plan.
export def Absorb()
  var plan = state.Ask({op: 'absorb-plan'})
  if !plan.ok
    return
  endif
  if plan.moves == 0
    state.Say(trim(plan.plan) != '' ? trim(plan.plan) : 'nothing to absorb')
  else
    var yes = edit.Confirm('Absorb', Question('Move them? ({undo} undoes it)')
      .. "\n\n" .. trim(plan.plan))
    if yes > 0
      Run([{op: 'absorb'}])
    else
      state.Say(yes < 0 ? edit.SMALL : 'not absorbed')
    endif
  endif
enddef

# u: undo the last entry (the server asks when things moved on since).
export def Undo()
  var st = state.S()
  var was = LineRows(st.diff)
  Run([{op: 'undo'}])
  pane.DrawMessage(false)
  # the cursor on what the undo brought back, as the TUI
  var now = LineRows(st.diff)
  var k = 0
  while k < len(now) && k < len(was) && now[k][1] == was[k][1]
    k += 1
  endwhile
  if k < len(now) && (k < len(was) || len(now) != len(was)) && win_gotoid(st.wins.diff)
    cursor(now[k][0], 1)
    pane.LookAhead()
  endif
enddef

# The rows of d that are lines, [row, path and text] each.
def LineRows(d: dict<any>): list<list<any>>
  var out = []
  for i in range(len(d.lines))
    if d.kinds[i] == 'line'
      add(out, [i + 1, d.paths[i] .. "\n" .. d.rows[i].op .. d.rows[i].text])
    endif
  endfor
  return out
enddef

# --- the view ------------------------------------------------------------

export def Refresh()
  var st = state.S()
  st.reread = true
  pane.Refresh()
  state.Say('read again')
enddef

# J and K: the next (older) or previous commit of the series.
export def NextCommit(dir: number)
  var st = state.S()
  var ids = [''] + mapnew(model.SeriesAll(st.series), (_, c) => c.id)
  var i = index(ids, st.commit) + dir
  if i >= len(ids) && (st.series.more || (st.below == 0 && st.series.base != ''))
    # past the last commit: older ones, as the TUI loads them
    pane.Older()
    ids = [''] + mapnew(model.SeriesAll(st.series), (_, c) => c.id)
  endif
  if i >= 0 && i < len(ids)
    pane.Show(ids[i])
  endif
enddef

# D: the commit shown (or HEAD) with its message and diff in a tab.
export def ShowCommit()
  var st = state.S()
  var id = st.commit != '' ? st.commit : 'HEAD'
  var a = state.Ask({op: 'show', commit: id, all: true})
  if !a.ok
    return
  endif
  var d = model.DiffRows(a.files, {})
  var lines = ['commit ' .. id, ''] + mapnew(state.CommitMessage(id), (_, l) => '    ' .. l) + ['']
  var ws = get(st, 'show_ws', false)
  tabnew
  setline(1, lines + d.lines)
  setlocal buftype=nofile bufhidden=wipe noswapfile nomodifiable nowrap
  pane.Colors('carvediff')
  pane.RowSyntaxHere(d.width)
  ListHere(ws)
  nnoremap <buffer> <silent> q <Cmd>tabclose<CR>
enddef

# gd: the diff loaded although it is big or skipped, as the TUI does.
export def LoadDiff()
  var st = state.S()
  state.ForceDiff()
  state.LoadDiff(true)
  pane.DrawDiff(st.cur.path)
  pane.StatusLines()
enddef

export def AllFiles()
  var st = state.S()
  st.all = !st.all
  Reload()
  state.Say(st.all ? 'all files' : 'one file')
enddef

export def Context(d: number)
  var st = state.S()
  st.ctx = max([0, st.ctx + d])
  Reload()
  pane.ShowHunk()
enddef

export def FuncContext()
  var st = state.S()
  st.fctx = !st.fctx
  Reload()
  pane.ShowHunk()
enddef

# gl: tabs and trailing spaces shown in the diff, as Vim's list does.
export def ShowWs()
  var st = state.S()
  st.show_ws = !get(st, 'show_ws', false)
  if has_key(st.wins, 'diff')
    win_execute(st.wins.diff, 'call carve#actions#ListHere(' .. (st.show_ws ? 1 : 0) .. ')')
  endif
  state.Say(st.show_ws ? 'whitespace shown: a tab as ' .. (&encoding == 'utf-8' ? "\u2192" : '>') .. ', a trailing space as ' .. (&encoding == 'utf-8' ? "\u00b7" : '.') : 'whitespace not shown')
enddef

# The current window's list as gl has it (on).
export def ListHere(on: bool)
  if on
    &l:listchars = &encoding == 'utf-8' ? "tab:\u2192 ,trail:\u00b7" : 'tab:> ,trail:.'
    setlocal list
  else
    setlocal nolist
  endif
enddef

export def IgnoreWs()
  var st = state.S()
  st.ignore_ws = !st.ignore_ws
  Reload()
  state.Say(st.ignore_ws ? 'whitespace ignored: a view only, line operations are off' : 'whitespace shown')
enddef

def Reload()
  var st = state.S()
  state.LoadDiff(true)
  pane.DrawDiff(st.cur.path)
  pane.StatusLines()
enddef

export def Help()
  view.Help()
enddef

# --- a whole commit dropped or moved ---------------------------------------

# The commit under the Series cursor for gR or gp, '' with the reason said,
# as the TUI says it.
def WholeCommit(name: string): string
  var st = state.S()
  if state.InProgress()
    Err(keymap.Expand('finish ({finish}) or abort ({abort}) what is in progress first'))
    return ''
  endif
  if !empty(st.smarks)
    var n = len(st.smarks)
    Err(keymap.Expand(printf('%d commit%s marked: %s takes one commit, {clear} clears the marks',
      n, n == 1 ? '' : 's', name)))
    return ''
  endif
  var id = SeriesCommit()
  if id == ''
    Err('the work tree is no commit: go to one with j and k')
    return ''
  endif
  if index(mapnew(copy(st.series.commits), (_, c) => c.id), id) < 0
    Err(id[: 6] .. ' is published (' .. (st.series.base != '' ? st.series.base
      : 'below the series') .. '): git carve does not rewrite it')
    return ''
  endif
  return id
enddef

# gR: the commit under the cursor out of the series, after the question
# that shows the series as it will be.
export def DropCommit()
  var id = WholeCommit('drop-commit')
  if id != ''
    Run([{op: 'drop-commit', commit: id}])
  endif
enddef

const PLACE_KEYS = ['j', 'k', '<Down>', '<Up>', 'gg', 'G', '<CR>', '<Esc>']

# While a commit is placed (gp) only its keys act. Every other carve key
# is refused here before it reads a row (keys.vim), for the rows show the
# series as it would be and not as it is. True when it refused.
export def Placing(): bool
  if empty(state.S().place)
    return false
  endif
  state.Say('moving a commit: j/k Move   Enter Preview   Esc Cancel')
  return true
enddef

# What a carve key calls (keys.vim), unless a commit is placed: in
# Series on the commit of the cursor row.
export def Gated(call: string, series: bool)
  if Placing()
    return
  endif
  if series
    pane.SyncSeries()
  endif
  execute 'call ' .. call
enddef

# gp: the commit moves through the Series window, each commit once in the
# order it would have. j and k swap it with its neighbours, gg and G take
# it to the ends, Enter asks about the order shown and Esc gives up. The
# window shows the whole series meanwhile, as the TUI shows the Series
# pane alone. The mappings of the keys before and the view come back
# after.
export def MoveCommit()
  # never twice, which would keep the keys of the first as the user's
  if !empty(state.S().place)
    return
  endif
  var id = WholeCommit('move-commit')
  if id == ''
    return
  endif
  var st = state.S()
  var row = index(mapnew(copy(st.series.commits), (_, c) => c.id), id)
  st.place = {row: row, at: row, height: winheight(0), view: winsaveview(),
    maps: mapnew(copy(PLACE_KEYS), (_, k) => maparg(k, 'n', false, true))}
  for k in PLACE_KEYS
    execute 'nnoremap <buffer> <silent> <nowait> ' .. k
      .. ' <Cmd>call carve#actions#PlaceKey("' .. substitute(k, '<', '<lt>', '') .. '")<CR>'
  endfor
  execute 'resize ' .. min([len(st.series.commits) + 4, &lines - 8])
  PlaceDraw()
enddef

def PlaceDraw()
  pane.DrawSeries()
  pane.StatusLines()
  state.Say('j/k Move   Enter Preview   Esc Cancel')
enddef

# A key while placing.
export def PlaceKey(k: string)
  var st = state.S()
  var commits = st.series.commits
  var last = len(commits)
  if k == 'j' || k == '<Down>'
    st.place.at = min([st.place.at + 1, last - 1])
  elseif k == 'k' || k == '<Up>'
    st.place.at = max([st.place.at - 1, 0])
  elseif k == 'gg'
    st.place.at = 0
  elseif k == 'G'
    st.place.at = last - 1
  else
    var place = copy(st.place)
    PlaceEnd()
    if k == '<Esc>' || place.at == place.row
      state.Say('nothing moved')
      return
    endif
    # on top of the commit below it in the order shown, at the bottom on
    # the parent of the series
    var order = copy(commits)
    insert(order, remove(order, place.row), place.at)
    var onto = place.at + 1 < last ? order[place.at + 1].id : commits[last - 1].id .. '^'
    Run([{op: 'move-commit', commit: commits[place.row].id, onto: onto}])
    return
  endif
  PlaceDraw()
enddef

def PlaceEnd()
  var st = state.S()
  var place = st.place
  st.place = {}
  for i in range(len(PLACE_KEYS))
    execute 'silent! nunmap <buffer> ' .. PLACE_KEYS[i]
    if !empty(place.maps[i]) && place.maps[i].buffer
      mapset('n', false, place.maps[i])
    endif
  endfor
  execute 'resize ' .. place.height
  pane.DrawSeries()
  pane.StatusLines()
  winrestview(place.view)
enddef
