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
    following = true
    InWin('diff', 'call cursor(' .. st.diff.starts[st.cur.path] .. ', 1) | normal! zt')
    following = false
  endif
  StatusLines()
enddef

# --- the diff ------------------------------------------------------------

# Draw the diff, the cursor on path's first row, else where it was.
export def DrawDiff(path: string = '')
  var st = state.S()
  var keep = Shown('diff') ? line('.', Win('diff')) : 1
  SetLines(Buf('diff'), st.diff.lines)
  RowSyntax(st.diff.width)
  DrawMarks()
  var n = path != '' && has_key(st.diff.starts, path) ? st.diff.starts[path]
    : min([keep, len(st.diff.lines)])
  following = true
  InWin('diff', 'call cursor(' .. max([n, 1]) .. ', 1)'
    .. (path != '' ? ' | normal! zt' : ''))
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

# --- Series --------------------------------------------------------------

def DrawSeries()
  var st = state.S()
  SetLines(Buf('series'), model.SeriesRows(st.series, st.commit))
  var n = max([index(model.SeriesIds(st.series), st.commit) + 1, 1])
  following = true
  InWin('series', 'call cursor(' .. n .. ', 1)')
  following = false
enddef

var series_timer = 0

# The Series cursor moved: its commit is shown, once the cursor rests.
export def SeriesMoved()
  if following
    return
  endif
  timer_stop(series_timer)
  var tab = tabpagenr()
  series_timer = timer_start(80, (_) => ShowLater(tab))
enddef

# The timer's show, in the tab it was started in only: another tab (the
# commit of D, or another view) is not this view's.
def ShowLater(tab: number)
  if tabpagenr() == tab && exists('t:carve')
    ShowRow(line('.', Win('series')))
  endif
enddef

# The commit on the Series cursor row shown now, before a key acts on it:
# the cursor may have moved since the timer last ran (3Gs).
export def SyncSeries()
  if Pane() != 'series'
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
  if empty(text)
    state.Quiet({op: 'clear-message'})
  else
    state.Quiet({op: 'set-message', text: join(text, "\n") .. "\n"})
  endif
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

export def StatusLines()
  var st = state.S()
  # what is in progress also here: the tab line is not always shown
  var op = state.InProgress() ? '  ' .. st.status : ''
  var flags = (st.signoff ? '  [sign-off]' : '') .. (st.ignore_ws ? '  [-w: view only]' : '')
    .. (st.fctx ? '  [-W]' : '') .. (st.ctx != 3 ? '  [-U' .. st.ctx .. ']' : '')
  var where = st.commit == '' ? 'work tree' : st.label
  var dname = st.dkind == 'commit' ? 'Commit ' .. st.label
    : st.dkind == 'staged' ? 'Diff (staged)' : 'Diff (unstaged)'
  var dall = st.all && st.dkind != 'untracked' && st.dkind != 'conflict' ? '  [all files]' : ''
  var titles = {
    files: ' Files' .. (st.filter != '' ? ' /' .. st.filter : '') .. op,
    diff: ' ' .. dname .. ': ' .. st.cur.path .. dall .. flags,
    series: ' Series: ' .. where,
    message: getbufvar(Buf('message'), '&modified') && getbufvar(Buf('message'), 'carve_shown', '') != st.commit
      ? ' Message of ' .. getbufvar(Buf('message'), 'carve_shown', '')[: 6] .. ', not saved  (:w tries again)'
      : st.commit == '' ? ' Message  (c commits it, :w keeps it)'
      : ' Message of ' .. st.label .. '  (:w rewords the commit)',
  }
  for [name, title] in items(titles)
    if Shown(name)
      setwinvar(Win(name), '&statusline', Esc(title) .. '%=')
    endif
  endfor
  # the tab line has what is in progress
  redrawtabline
enddef
