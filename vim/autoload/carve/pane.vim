vim9script
# The buffers of the panes and what they show: Files, the diff, Series and
# Message, each drawn from the state. The cursors follow each other as in
# the TUI: the diff shows what the Files cursor is on, the Files cursor
# follows the diff through all files, and the Series cursor picks the
# commit shown. The Message pane is a buffer to write in.

import autoload 'carve/state.vim'
import autoload 'carve/model.vim'
import autoload 'carve/keys.vim' as keymap

# --- buffers -------------------------------------------------------------

export def Scratch(name: string, ft: string)
  # no swap file: the name is the same in every repository (diff.swp)
  execute 'silent noswapfile edit ' .. fnameescape(name)
  setlocal buftype=nofile bufhidden=hide noswapfile nobuflisted
  setlocal nomodifiable nowrap nonumber norelativenumber nolist
  setlocal signcolumn=no foldcolumn=0 cursorline winfixheight
  Colors(ft)
enddef

# The colours of a carve buffer, also when syntax highlighting is off.
export def Colors(name: string)
  execute 'setlocal filetype=' .. name
  if !exists('b:current_syntax')
    execute 'runtime syntax/' .. name .. '.vim'
  endif
enddef

def SetLines(buf: number, lines: list<string>)
  setbufvar(buf, '&modifiable', 1)
  silent deletebufline(buf, 1, '$')
  setbufline(buf, 1, empty(lines) ? [''] : lines)
  setbufvar(buf, '&modifiable', 0)
enddef

def Win(name: string): number
  return get(state.S().wins, name, 0)
enddef

def Buf(name: string): number
  return state.S().bufs[name]
enddef

def Shown(name: string): bool
  return Win(name) != 0 && win_id2win(Win(name)) > 0
enddef

# Run cmd in the window of pane name, if it is open.
def InWin(name: string, cmd: string)
  if Shown(name)
    win_execute(Win(name), cmd)
  endif
enddef

# --- refreshing ----------------------------------------------------------

# Everything again from the server, after a change or F5.
export def Refresh()
  var st = state.S()
  var err = state.LoadAll()
  if err != ''
    # the error stays in the view, a message would be gone at the next redraw
    st.rows = []
    SetLines(Buf('files'), split(err, "\n"))
    return
  endif
  DrawFiles()
  DrawSeries()
  state.LoadDiff(true)
  DrawDiff(st.cur.path)
  DrawMessage(false)
  StatusLines()
  if st.scanning
    var top = st.top
    var scan = st.scan
    timer_start(50, (t) => Untracked(top, scan, t), {repeat: -1})
  endif
enddef

# The untracked files into Files once their scan is done, in the view of
# top. It waits while another tab is the current one.
def Untracked(top: string, scan: number, timer: number)
  if !exists('t:carve') || t:carve.top != top
    if empty(filter(gettabinfo(), (_, t) => get(t.variables, 'carve', {})->get('top', '') == top))
      timer_stop(timer)
    endif
    return
  endif
  var st = state.S()
  var was = st.cur.path
  var got = state.TakeUntracked(scan)
  if got == 'wait'
    return
  endif
  timer_stop(timer)
  if got == 'done'
    DrawFiles()
    # the file under the cursor gone (an untracked one deleted): its diff
    if st.cur.path != was && state.LoadDiff()
      DrawDiff(st.cur.path)
    endif
    StatusLines()
  endif
enddef

# --- Files ---------------------------------------------------------------

var following = false

# A key as the bar shows it: Space, Enter, Ctrl-S.
def KeyLabel(k: string): string
  if k ==? '<Space>'
    return 'Space'
  elseif k ==? '<CR>'
    return 'Enter'
  endif
  return substitute(substitute(k, '\c^<C-\(.\)>$', 'Ctrl-\1', ''), '^<\(.*\)>$', '\1', '')
enddef

# The keys that act in pane name and what they do there, as the TUI's bar
# has them, at the right of the status line of the window in focus only.
# The titles of the diff window, longest first (Titles), and how often
# they changed.
var diff_titles: list<string> = ['']
var titles_gen = 0
# the shortest title in two, the name and what follows it
var diff_cut: list<string> = ['', '']
# the width of the title of each window but the diff, beside its bar
var title_w: dict<number> = {}

# The longest title of the diff window that fits beside its key bar at
# its widest, else the longest without the keys to the next files that
# fits the window and cuts the bar, else the shortest. Neither the focus
# nor the cursor line changes it. It is drawn in the status line of the
# window, which gen changes when the titles do and Vim then draws it
# again.
export def DiffTitle(gen: number): string
  var w = winwidth(0) - 2
  var room = w - 1 - strdisplaywidth(BarOf('diff', true))
  for t in diff_titles
    if strdisplaywidth(t) <= room
      return t
    endif
  endfor
  for t in diff_titles[2 :]
    if strdisplaywidth(t) <= w
      return t
    endif
  endfor
  # the name cut, so that the place and the view options stay whole
  var head = diff_cut[0]
  var keep = w - strdisplaywidth(diff_cut[1]) - 1
  if keep < 4
    return diff_titles[-1]
  endif
  while strdisplaywidth(head) > keep
    head = strcharpart(head, 0, strchars(head) - 1)
  endwhile
  return head .. (&encoding == 'utf-8' ? "\u203a" : '>') .. diff_cut[1]
enddef

export def Bar(name: string): string
  # while a status line is drawn its window is the current one, and
  # actual_curwin (a string) the one in focus
  if str2nr(get(g:, 'actual_curwin', '0')) != win_getid()
    return ''
  endif
  # whole keys that fit beside the title, ?: keys the last to go
  var out = BarKeys(name, false)
  var room = winwidth(0) - 2 - get(title_w, name, 0)
    - (name == 'diff' ? strdisplaywidth(DiffTitle(titles_gen)) : 0)
  while !empty(out) && strdisplaywidth(join(out, '  ') .. ' ') > room
    remove(out, len(out) > 1 ? -2 : -1)
  endwhile
  return empty(out) ? '' : join(out, '  ') .. ' '
enddef

# The key bar of the window name, with every key it can have when widest
# (the pair on any line).
def BarOf(name: string, widest: bool): string
  var out = BarKeys(name, widest)
  return empty(out) ? '' : join(out, '  ') .. ' '
enddef

# The keys of that bar one by one, ?: keys the last. While a commit is
# placed the command line has its keys.
def BarKeys(name: string, widest: bool): list<string>
  var st = state.S()
  var head = st.cur.path == ''
  var keys: list<list<string>>
  if name == 'series' && !empty(get(st, 'place', {}))
    return []
  elseif name == 'series'
    keys = st.commit != ''
      ? [['reword', 'reword'], ['split', 'split'], ['open-file', 'open'], ['undo', 'undo']]
      : [['commit', 'commit'], ['undo', 'undo']]
  elseif name == 'diff'
    keys = st.dkind == 'commit'
      ? [['stage', 'take out'], ['fixup-to', 'move'], ['discard', 'drop'], ['undo', 'undo']]
      : st.dkind == 'staged'
      ? [['stage', 'unstage line'], ['fixup-to', 'move'], ['undo', 'undo']]
      : [['stage', 'stage line']]
        + (widest || model.PairOf(st.diff, line('.')) != 0 ? [['mark-pair', 'pair']] : [])
        + [['fixup-to', 'move'], ['undo', 'undo']]
  elseif name == 'files'
    keys = st.cur.kind == 'commit'
      ? [['stage-file', 'take out'], ['fixup-to', 'move'], ['undo', 'undo']]
      : st.cur.kind == 'staged'
      ? [['stage-file', head ? 'unstage all' : 'unstage file'], ['undo', 'undo']]
      : head ? [['stage-file', 'stage all'], ['undo', 'undo']]
      : [['stage-file', 'stage file'], ['discard', 'discard file'], ['undo', 'undo']]
  else
    return []
  endif
  var out: list<string>
  for [action, what] in keys + [['help', 'keys']]
    var k = keymap.KeyOf(action)
    if k != ''
      add(out, KeyLabel(k) .. ': ' .. what)
    endif
  endfor
  return out
enddef

export def DrawFiles()
  var st = state.S()
  SetLines(Buf('files'), mapnew(st.rows, (_, r) => model.FileRowText(r)) + Hint())
  var n = model.FindRow(st.rows, st.cur)
  following = true
  InWin('files', 'call cursor(' .. n .. ', 1)')
  following = false
  SetCur(n)
enddef

# Below the Files rows when the work tree has no changes, as in the TUI:
# what to do instead.
def Hint(): list<string>
  var st = state.S()
  if !empty(filter(copy(st.rows), (_, r) => has_key(r, 'path') && r.kind != 'commit'))
    return []
  endif
  if st.splitting
    return ['', 'Split complete -', keymap.Expand('`{finish}` to finish')]
  elseif state.InProgress()
    return ['', 'Nothing to stage']
  endif
  return ['', 'Nothing to stage -', keymap.Expand('`{split}` to split ' .. (st.commit == '' ? 'HEAD' : st.label))]
enddef

def SetCur(n: number)
  var st = state.S()
  if n >= 1 && n <= len(st.rows)
    var r = st.rows[n - 1]
    st.cur = {kind: r.kind, path: get(r, 'path', '')}
  endif
enddef

# The row of the Files list under its cursor, {} for none.
export def FileRow(): dict<any>
  var st = state.S()
  var n = line('.', Win('files'))
  return n >= 1 && n <= len(st.rows) ? st.rows[n - 1] : {}
enddef

# The Files cursor moved: the diff shows its file, loaded or reached.
export def FilesMoved()
  if following
    return
  endif
  var st = state.S()
  SetCur(line('.', Win('files')))
  if state.LoadDiff()
    DrawDiff(st.cur.path)
  elseif st.cur.path != '' && has_key(st.diff.starts, st.cur.path)
    Remember()
    GoTo(st.cur.path, get(views, shown_of .. "\n" .. st.cur.path, {}))
  endif
  StatusLines()
enddef

# --- the diff ------------------------------------------------------------

# The diff the pane shows, and the commit and section it is of.
var shown: dict<any> = {}
var shown_of = ''
# Where the view of each file was, an Anchor by shown_of and path.
var views: dict<dict<any>> = {}

# Where the diff cursor is, as the TUI keeps it. The file of its row, its
# line by its place on the side the operations leave alone (model.Places)
# with its kind and text, how many rows the cursor is above that line (a
# hunk's head), the row and its distance from the top of the window.
# Empty when the pane shows nothing.
def Anchor(): dict<any>
  if !Shown('diff') || empty(shown)
    return {}
  endif
  var d = shown
  var n = line('.', Win('diff'))
  if n < 1 || n > len(d.lines)
    return {}
  endif
  var path = d.paths[n - 1]
  var k = n
  while k <= len(d.lines) && d.paths[k - 1] == path && d.kinds[k - 1] != 'line'
    k += 1
  endwhile
  if k > len(d.lines) || d.paths[k - 1] != path
    k = n
    while k >= 1 && d.paths[k - 1] == path && d.kinds[k - 1] != 'line'
      k -= 1
    endwhile
  endif
  var line = k >= 1 && d.paths[k - 1] == path && d.kinds[k - 1] == 'line'
  var places = model.Places(d, shown_of =~ "\nstaged$")
  return {path: path, place: line ? places[k - 1] : 0,
    op: line ? d.rows[k - 1].op : '', text: line ? d.rows[k - 1].text : '',
    above: line && k > n ? k - n : 0, row: n,
    off: n - getwininfo(Win('diff'))[0].topline}
enddef

# Remember where the view of the file under the diff cursor is.
def Remember(): dict<any>
  var a = Anchor()
  if !empty(a) && a.path != ''
    views[shown_of .. "\n" .. a.path] = a
  endif
  return a
enddef

# The diff view at a's line in st.diff at the same height in the window.
# Without a, path from its first row with the cursor on its first change.
def GoTo(path: string, a: dict<any>)
  var st = state.S()
  var d = st.diff
  var n = 0
  if !empty(a) && a.op != ''
    n = model.NearestRow(d, path, a, st.dkind == 'staged')
    if n > a.above && a.above > 0
      n -= a.above
    endif
  elseif !empty(a) && a.path == '' && !has_key(d.starts, path)
    n = min([a.row, len(d.lines)])
  endif
  following = true
  if n > 0
    # no further down than the last row needs, a diff that fits from its top
    var h = Shown('diff') ? winheight(Win('diff')) : 0
    var top = min([max([n - a.off, 1]), max([len(d.lines) - h + 1, 1])])
    InWin('diff', printf('call winrestview({"topline": %d, "lnum": %d, "col": 0})', top, n))
  elseif has_key(d.starts, path)
    InWin('diff', 'call cursor(' .. d.starts[path] .. ', 1) | normal! zt')
    InWin('diff', 'call cursor(' .. model.FirstChange(d, path) .. ', 1)')
  else
    InWin('diff', 'call cursor(1, 1)')
  endif
  following = false
enddef

# The view of all files at path, where it was left.
export def ToFile(path: string)
  Remember()
  GoTo(path, get(views, shown_of .. "\n" .. path, {}))
  DiffMoved()
enddef

# Draw the diff. The file the cursor was in shows where it was, after
# Space, back from the editor or with more context: the same line at the
# same height. Another file shows where its view was the last time, else
# from its first row with the cursor on its first change.
export def DrawDiff(path: string = '')
  var st = state.S()
  var a = Remember()
  var of = st.commit .. "\n" .. st.dkind
  var want = path == '' && !empty(a) ? a.path : path
  var same = of == shown_of && !empty(a) && want == a.path
  SetLines(Buf('diff'), st.diff.lines)
  RowSyntax(st.diff.width)
  DrawMarks()
  DrawEdges()
  shown = st.diff
  shown_of = of
  GoTo(want, same ? a : get(views, of .. "\n" .. want, {}))
enddef

# After the cursor landed (Space, undo): while more diff follows, a third
# of the window below it and above it, to show what comes next.
export def LookAhead()
  if !Shown('diff')
    return
  endif
  var id = Win('diff')
  var h = winheight(id)
  var m = h >= 9 ? h / 3 : (h - 1) / 2
  var n = line('.', id)
  var last = line('$', id)
  var top = getwininfo(id)[0].topline
  if n - top < m
    top = max([n - m, 1])
  endif
  if n + m > top + h - 1 && n + m <= last
    top = n + m - h + 1
  elseif n + m > last
    top = min([max([last - h + 1, 1]), max([n - m, 1])])
    top = max([top, n - h + 1])
  endif
  following = true
  win_execute(id, printf('call winrestview({"topline": %d, "lnum": %d})', top, n))
  following = false
enddef

# After more context or whole functions: the cursor's hunk whole on the
# screen where it fits, else the cursor in the middle.
export def ShowHunk()
  if !Shown('diff')
    return
  endif
  var st = state.S()
  var id = Win('diff')
  var n = line('.', id)
  var h = winheight(id)
  var d = st.diff
  var first = n
  while first > 1 && d.kinds[first - 1] != 'hunk' && d.kinds[first - 1] != 'file'
    first -= 1
  endwhile
  var last = n
  while last < len(d.lines) && d.kinds[last] != 'hunk' && d.kinds[last] != 'file'
    last += 1
  endwhile
  var top = getwininfo(id)[0].topline
  if last - first + 1 > h
    top = max([n - h / 2, 1])
  elseif first < top
    top = first
  elseif last > top + h - 1
    top = last - h + 1
  endif
  following = true
  win_execute(id, printf('call winrestview({"topline": %d, "lnum": %d})', top, n))
  following = false
enddef

# The patterns of the rows of lines, for numbers w wide.
def RowSyntax(w: number)
  var b = Buf('diff')
  if getbufvar(b, 'carve_width', 0) == w || !Shown('diff')
    return
  endif
  setbufvar(b, 'carve_width', w)
  win_execute(Win('diff'), RowPatterns(w))
enddef

# The same in the current window, for a diff shown elsewhere (D).
export def RowSyntaxHere(w: number)
  for c in RowPatterns(w)
    execute c
  endfor
enddef

def RowPatterns(w: number): list<string>
  var g = '[ 0-9]\{' .. (2 * w + 2) .. '}'
  return [
    'silent! syntax clear carveAdd carveDel carveNumbers',
    'syntax match carveAdd /^' .. g .. '+.*/ contains=carveNumbers',
    'syntax match carveDel /^' .. g .. '-.*/ contains=carveNumbers',
    'syntax match carveNumbers /^' .. g .. '/ contained',
    'syntax match carveNumbers /^' .. g .. '\ze /',
  ]
enddef

# The diff cursor moved: through all files the Files cursor follows.
# } and { in the view of one file: the next file of the section shown, and
# past its end the first, as the TUI.
export def StepFile(dir: number)
  var st = state.S()
  var rows = range(len(st.rows))->filter((_, i) => get(st.rows[i], 'path', '') != '' && st.rows[i].kind == st.dkind)
  var at = index(rows->copy()->map((_, i) => st.rows[i].path), st.cur.path)
  var n = at + dir
  var msg = ''
  if len(rows) < 2 || at < 0
    state.Say(printf('no %s file', dir > 0 ? 'next' : 'previous'))
    return
  endif
  if n < 0 || n >= len(rows)
    n = dir > 0 ? 0 : len(rows) - 1
    msg = dir > 0 ? 'from the first file' : 'from the last file'
  endif
  InWin('files', 'call cursor(' .. (rows[n] + 1) .. ', 1)')
  FilesMoved()
  if msg != ''
    state.Say(msg)
  endif
enddef

export def DiffMoved()
  if following
    return
  endif
  var st = state.S()
  var n = line('.', Win('diff'))
  if n < 1 || n > len(st.diff.paths) || st.diff.paths[n - 1] == ''
    return
  endif
  var p = st.diff.paths[n - 1]
  if p == st.cur.path
    return
  endif
  st.cur = {kind: st.dkind, path: p}
  following = true
  InWin('files', 'call cursor(' .. model.FindRow(st.rows, st.cur) .. ', 1)')
  following = false
  StatusLines()
enddef

# The marked rows, in their colour.
export def DrawMarks()
  var st = state.S()
  var b = Buf('diff')
  if empty(prop_type_get('carveMark'))
    prop_type_add('carveMark', {highlight: 'carveMark', priority: 20})
  endif
  prop_remove({type: 'carveMark', bufnr: b, all: true})
  for n in keys(st.marks)
    var l = str2nr(n)
    if l <= len(st.diff.lines)
      prop_add(l, 1, {type: 'carveMark', bufnr: b, length: max([len(st.diff.lines[l - 1]), 1])})
    endif
  endfor
enddef

# The paths of the files of the section shown, in their order.
def FilesOf(st: dict<any>): list<string>
  return st.rows->copy()->filter((_, r) => get(r, 'path', '') != '' && r.kind == st.dkind)->map((_, r) => r.path)
enddef

# One file at a time the rows at the ends of the diff name the files
# before and after it with the key and their place, (wrap) where } or {
# goes round. They are virtual text and the cursor never stands on one.
export def DrawEdges()
  var st = state.S()
  var b = Buf('diff')
  if empty(prop_type_get('carveEdge'))
    prop_type_add('carveEdge', {highlight: 'carveEdge'})
  endif
  prop_remove({type: 'carveEdge', bufnr: b, all: true})
  var paths = FilesOf(st)
  var at = index(paths, st.cur.path)
  var n = len(paths)
  if st.all || at < 0 || n < 2 || empty(st.diff.lines) || st.diff.paths[0] == ''
    return
  endif
  var utf = &encoding == 'utf-8'
  var Row = (i: number, dir: number): string => {
    var j = (i + n) % n
    return printf(' %s %s  %d/%d  %s%s ', dir > 0 ? (utf ? '▼' : 'v') : (utf ? '▲' : '^'),
      keymap.KeyOf(dir > 0 ? 'next-file' : 'prev-file'), j + 1, n, paths[j],
      i < 0 || i >= n ? '  (wrap)' : '')
  }
  prop_add(1, 0, {type: 'carveEdge', bufnr: b, text: Row(at - 1, -1), text_align: 'above'})
  prop_add(len(st.diff.lines), 0, {type: 'carveEdge', bufnr: b, text: Row(at + 1, 1), text_align: 'below'})
enddef

# --- Series --------------------------------------------------------------

export def DrawSeries()
  var st = state.S()
  # placing a commit: the series as it would be, the commit moved with an
  # arrow at row at, which has the cursor
  var place = get(st, 'place', {})
  var series = st.series
  if !empty(place)
    var order = copy(series.commits)
    insert(order, remove(order, place.row), place.at)
    series = extend(copy(series), {commits: mapnew(order,
      (i, c) => extend(copy(c), {label: series.commits[i].label}))})
  endif
  var rows = model.SeriesRows(series, empty(place) ? st.commit : '-', st.smarks)
  var n = max([index(model.SeriesIds(st.series), st.commit) + 1, 1])
  var win = Win('series')
  if get(st, 'moving_match', 0) > 0
    silent! matchdelete(st.moving_match, win)
    st.moving_match = 0
  endif
  if !empty(place)
    n = place.at + 2
    rows[n - 1] = ArrowRow(series.commits[place.at], winwidth(win))
  endif
  SetLines(Buf('series'), rows)
  if !empty(place)
    highlight default carveMoving term=bold,reverse cterm=bold,reverse gui=bold,reverse
    st.moving_match = matchaddpos('carveMoving', [n], 10, -1, {window: win})
  endif
  following = true
  InWin('series', 'call cursor(' .. n .. ', 1)')
  following = false
enddef

# The row of the commit c moved, in a window width columns wide: a line to
# an arrow at its id, which goes four columns to the right of the others,
# then the subject, all of the row filled for its highlight. The ! of its
# trailers stays on the line. ASCII without UTF-8 or where the arrow takes
# two columns, and a shorter line where the row would not fit.
def ArrowRow(c: dict<any>, width: number): string
  var fancy = &encoding == 'utf-8' && strdisplaywidth("\u25b6") == 1
  var stroke = fancy ? "\u2500" : '-'
  var shaft = max([1, min([9, width - 10])])
  var line = has_key(c, 'trailers') ? '!' .. repeat(stroke, shaft - 1) : repeat(stroke, shaft)
  var row = ' ' .. line .. (fancy ? "\u25b6" : '>') .. ' ' .. c.short .. ' ' .. c.subject
  return row .. repeat(' ', max([0, width - strdisplaywidth(row)]))
enddef

var series_timer = 0

# The Series cursor moved: its commit is shown, once the cursor rests.
export def SeriesMoved()
  # while placing a commit (gp) the cursor moves with it and shows nothing
  if following || !empty(state.S().place)
    return
  endif
  timer_stop(series_timer)
  var tab = tabpagenr()
  series_timer = timer_start(80, (_) => ShowLater(tab))
enddef

# The timer's show, in the tab it was started in only: another tab (the
# commit of D, or another view) is not this view's.
def ShowLater(tab: number)
  # a timer from before gp shows no row of the series as it would be
  if tabpagenr() == tab && exists('t:carve') && empty(state.S().place)
    ShowRow(line('.', Win('series')))
  endif
enddef

# The commit on the Series cursor row shown now, before a key acts on it:
# the cursor may have moved since the timer last ran (3Gs).
export def SyncSeries()
  if Pane() != 'series' || !empty(state.S().place)
    return
  endif
  timer_stop(series_timer)
  ShowRow(line('.'))
enddef

def Pane(): string
  for [name, id] in items(state.S().wins)
    if id == win_getid()
      return name
    endif
  endfor
  return ''
enddef

def ShowRow(n: number)
  if !exists('t:carve')
    return
  endif
  var st = state.S()
  var ids = model.SeriesIds(st.series)
  var id = n >= 1 && n <= len(ids) ? ids[n - 1] : ''
  if id == '...'
    # past the last commit: older ones, as the TUI loads them
    Older()
  elseif id != '-'
    Show(id)
  endif
enddef

# carve.seriesStep more commits under the series in the Series pane.
export def Older()
  var st = state.S()
  if st.below > 0 && !st.series.more
    return
  endif
  st.below += st.step
  var s = state.Quiet({op: 'series', below: string(st.below)})
  if s.ok
    st.series = model.Series(s, st.below)
  endif
  var keep = line('.', Win('series'))
  DrawSeries()
  following = true
  InWin('series', 'call cursor(' .. keep .. ', 1)')
  following = false
enddef

# Show commit (its files and diff), '' for the work tree.
export def Show(id: string)
  var st = state.S()
  if id == st.commit
    return
  endif
  SaveDraft()
  st.commit = id
  state.LoadCommit()
  st.cur = id != '' && !empty(st.cfiles) ? {kind: 'commit', path: st.cfiles[0].path}
    : {kind: '', path: ''}
  DrawSeries()
  DrawFiles()
  state.LoadDiff()
  DrawDiff(st.cur.path)
  DrawMessage(false)
  StatusLines()
enddef

# --- Message -------------------------------------------------------------

# Draw the message: the draft, or the message of the commit shown. A
# message being written stays until it is saved, also when the commit it
# was written for moved on (amended outside): a reword that is refused
# loses nothing.
export def DrawMessage(force: bool)
  var b = Buf('message')
  var st = state.S()
  if !force && getbufvar(b, '&modified')
    return
  endif
  var lines = state.Message()
  setbufvar(b, '&modifiable', 1)
  silent deletebufline(b, 1, '$')
  setbufline(b, 1, empty(lines) ? [''] : lines)
  setbufvar(b, 'carve_shown', st.commit)
  setbufvar(b, 'carve_loaded', lines)
  setbufvar(b, '&modified', 0)
  PendingDone(b)
enddef

# A message for an action, in the Message pane: the new commit of a move,
# an amend! commit, a squash into. p has the request :w sends with the
# message, what it is (move, amend, squash) and the title of the pane.
# Written but not saved, so no redraw replaces it until :w acts or Esc
# gives up. Esc is the pane's only while it waits.
export def Pending(p: dict<any>, lines: list<string>)
  var b = Buf('message')
  setbufvar(b, '&modifiable', 1)
  silent deletebufline(b, 1, '$')
  setbufline(b, 1, empty(lines) ? [''] : lines)
  # not the draft of the work tree, which SaveDraft would keep
  setbufvar(b, 'carve_shown', '-')
  setbufvar(b, 'carve_pending', p)
  setbufvar(b, '&modified', 1)
  InWin('message', 'nnoremap <buffer> <silent> <nowait> <Esc> <Cmd>call carve#actions#GiveUp()<CR>')
  StatusLines()
enddef

# The message waiting in the Message pane, {} for none.
export def PendingOf(): dict<any>
  return getbufvar(Buf('message'), 'carve_pending', {})
enddef

def PendingDone(b: number)
  if empty(getbufvar(b, 'carve_pending', {}))
    return
  endif
  setbufvar(b, 'carve_pending', {})
  InWin('message', 'silent! nunmap <buffer> <Esc>')
  StatusLines()
enddef

# The text of the Message pane, without its empty lines at the end.
export def MessageText(): list<string>
  var l = getbufline(Buf('message'), 1, '$')
  while !empty(l) && trim(l[-1]) == ''
    remove(l, -1)
  endwhile
  return l
enddef

# Keep the draft, as the TUI does: the next start or the TUI has it.
export def SaveDraft()
  if !exists('t:carve')
    return
  endif
  var b = Buf('message')
  if getbufvar(b, 'carve_shown', '-') != ''
    return
  endif
  var text = MessageText()
  if text == getbufvar(b, 'carve_loaded', [])
    return
  endif
  # the comment character of the template the draft starts from
  var cc = getbufvar(b, 'carve_comment', '')
  if empty(text)
    state.Quiet({op: 'clear-message'})
  elseif cc != ''
    state.Quiet({op: 'set-message', text: join(text, "\n") .. "\n", comment: cc})
  else
    state.Quiet({op: 'set-message', text: join(text, "\n") .. "\n"})
  endif
  setbufvar(b, 'carve_comment', '')
  setbufvar(b, 'carve_loaded', text)
  setbufvar(b, '&modified', 0)
enddef

# Entering the Message pane with no draft: the template to start from.
export def MessageEnter()
  var st = state.S()
  if st.commit == '' && empty(MessageText())
    var t = state.Template()
    if !empty(t)
      setline(1, t)
      setbufvar(bufnr(), 'carve_comment', st.template_comment)
      setbufvar(bufnr(), 'carve_loaded', t)
      setlocal nomodified
    endif
  endif
enddef

# Put lines into the Message pane as the draft.
export def SetDraft(lines: list<string>)
  var b = Buf('message')
  silent deletebufline(b, 1, '$')
  setbufline(b, 1, empty(lines) ? [''] : lines)
  setbufvar(b, 'carve_shown', '')
  setbufvar(b, 'carve_loaded', [])
  SaveDraft()
enddef

# --- status lines --------------------------------------------------------

def Esc(s: string): string
  return substitute(s, '%', '%%', 'g')
enddef

# The title of the Series window while a commit is placed: where it is
# among the commits of the series, and HEAD where it would be the tip.
def PlaceTitle(): string
  var st = state.S()
  return ' Series ' .. (&encoding == 'utf-8' ? "\u2014" : '-') .. ' Move commit  '
    .. (st.place.at == 0 ? 'HEAD  ' : '') .. (st.place.at + 1) .. '/' .. len(st.series.commits)
enddef

export def StatusLines()
  var st = state.S()
  # what is in progress also here: the tab line is not always shown
  var op = state.InProgress() ? '  ' .. st.status : ''
  var flags = (st.signoff ? '  [sign-off]' : '') .. (st.ignore_ws ? '  [-w: view only]' : '')
    .. (st.fctx ? '  [-W]' : '') .. (st.ctx != 3 ? '  [-U' .. st.ctx .. ']' : '')
  var where = st.commit == '' ? 'work tree' : st.label
  # what is wrong with the trailers of the commit shown, as the TUI says
  var bad = st.commit == '' ? []
    : st.series.commits->copy()->filter((_, c) => c.id == st.commit && has_key(c, 'trailers'))
  var dname = st.dkind == 'commit' ? 'Commit ' .. st.label
    : st.dkind == 'staged' ? 'Diff (staged)' : 'Diff (unstaged)'
  var dall = st.all && st.dkind != 'untracked' && st.dkind != 'conflict' ? '  [all files]' : ''
  # where the file is among those of its section with its counts and the
  # keys, shorter in a narrow window, as the TUI
  var ofkind = FilesOf(st)
  var at = index(ofkind, st.cur.path)
  var place = at >= 0 && len(ofkind) > 1 ? printf('  %d/%d', at + 1, len(ofkind)) : ''
  var keys = place == '' ? '' : printf('  %s prev  %s next', keymap.KeyOf('prev-file'), keymap.KeyOf('next-file'))
  var few = place == '' ? '' : '  ' .. keymap.KeyOf('prev-file') .. keymap.KeyOf('next-file')
  var adds = 0
  var dels = 0
  for i in range(len(st.diff.rows))
    if st.diff.paths[i] == st.cur.path
      adds += get(st.diff.rows[i], 'op', '') == '+' ? 1 : 0
      dels += get(st.diff.rows[i], 'op', '') == '-' ? 1 : 0
    endif
  endfor
  var counts = st.cur.path == '' ? '' : printf('  +%d -%d', adds, dels)
  var base = fnamemodify(st.cur.path, ':t')
  var dshort = st.dkind == 'commit' ? 'Commit ' .. st.label : st.dkind == 'staged' ? 'Staged' : 'Unstaged'
  # the view options always stay
  var was = diff_titles
  diff_titles = [dname .. ': ' .. st.cur.path .. place .. counts .. dall .. flags .. keys,
    dname .. ': ' .. st.cur.path .. place .. counts .. dall .. flags .. few,
    dname .. ': ' .. st.cur.path .. place .. counts .. dall .. flags,
    dshort .. '  ' .. base .. place .. counts .. dall .. flags,
    (st.dkind == 'commit' ? dshort : dshort[0]) .. '  ' .. base .. place .. dall .. flags]
  diff_cut = [(st.dkind == 'commit' ? dshort : dshort[0]) .. '  ' .. base, place .. dall .. flags]
  titles_gen += diff_titles != was ? 1 : 0
  var titles = {
    files: ' Files' .. (st.filter != '' ? ' /' .. st.filter : '') .. op,
    diff: '',
    series: !empty(get(st, 'place', {})) ? PlaceTitle()
      : ' Series: ' .. where .. (empty(bad) ? '' : '  ! ' .. bad[0].trailers),
    message: !empty(PendingOf()) ? ' ' .. PendingOf().title
      : getbufvar(Buf('message'), '&modified') && getbufvar(Buf('message'), 'carve_shown', '') != st.commit
      ? ' Message of ' .. getbufvar(Buf('message'), 'carve_shown', '')[: 6] .. ', not saved  (:w tries again)'
      : st.commit == '' ? ' Message  (c commits it, :w keeps it)'
      : ' Message of ' .. st.label .. '  (:w rewords the commit)',
  }
  for [name, title] in items(titles)
    title_w[name] = strdisplaywidth(title)
    if Shown(name)
      setwinvar(Win(name), '&statusline', (name == 'diff' ? ' %{carve#pane#DiffTitle(' .. titles_gen .. ')}%<' : Esc(title))
        .. '%=%{carve#pane#Bar("' .. name .. '")}')
    endif
  endfor
  # the tab line has what is in progress
  redrawtabline
enddef
