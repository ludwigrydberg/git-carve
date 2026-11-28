vim9script
# The view in a tab of its own, laid out as the TUI: Series and Message
# on top, Files and the diff below. Opening, closing, moving between the
# panes, hiding and zooming them.

import autoload 'carve/server.vim'
import autoload 'carve/state.vim'
import autoload 'carve/pane.vim'
import autoload 'carve/keys.vim'
import autoload 'carve/edit.vim'

const ORDER = ['files', 'diff', 'series', 'message']

def Width(): number
  return get(g:, 'carve_files_width', 40)
enddef

export def Open(dir: string)
  var hello: dict<any>
  try
    hello = server.Open(dir)
  catch /^carve:/
    state.Error(v:exception)
    return
  endtry
  # a repository has one view: a second :Carve goes to it
  for t in gettabinfo()
    if get(t.variables, 'carve', {})->get('top', '') == hello.top
      execute 'tabnext ' .. t.tabnr
      return
    endif
  endfor
  tabnew
  t:carve = state.New(hello)
  server.WhenDone(hello.top, (op, a) => Done(hello.top, op, a))
  t:carve.wins = {}
  t:carve.bufs = {}
  MakeFiles()
  aboveleft new
  MakeSeries()
  rightbelow vnew
  MakeMessage()
  win_gotoid(t:carve.wins.files)
  rightbelow vnew
  MakeDiff()
  Sizes()
  win_gotoid(t:carve.wins.files)
  augroup carve_view
    autocmd!
    # back from editing a file, or from the shell: what changed shows
    autocmd TabEnter,FocusGained * if exists('t:carve') | call carve#pane#Refresh() | endif
  augroup END
  pane.Refresh()
enddef

def Name(what: string): string
  return 'carve://' .. t:carve.top .. '/' .. what
enddef

def Track(what: string)
  t:carve.wins[what] = win_getid()
  t:carve.bufs[what] = bufnr()
enddef

def MakeFiles()
  pane.Scratch(Name('files'), 'carvefiles')
  Track('files')
  keys.Install('f')
  autocmd CursorMoved <buffer> call carve#pane#FilesMoved()
enddef

def MakeSeries()
  pane.Scratch(Name('series'), 'carveseries')
  Track('series')
  keys.Install('s')
  nnoremap <buffer> <silent> <CR> <Cmd>call carve#view#Focus('files')<CR>
  autocmd CursorMoved <buffer> call carve#pane#SeriesMoved()
enddef

def MakeDiff()
  pane.Scratch(Name('diff'), 'carvediff')
  Track('diff')
  keys.Install('d')
  command! -buffer -nargs=1 CarveLine call carve#actions#GotoLine(<q-args>)
  command! -buffer -range -bang -nargs=1 CarveSubstitute call carve#actions#Substitute(<line1>, <line2>, <q-args>, <bang>0)
  autocmd CursorMoved <buffer> call carve#pane#DiffMoved()
enddef

def MakeMessage()
  execute 'silent edit ' .. fnameescape(Name('message'))
  setlocal buftype=acwrite bufhidden=hide noswapfile nobuflisted winfixheight
  pane.Colors('gitcommit')
  Track('message')
  keys.InstallMessage()
  autocmd BufWriteCmd <buffer> call carve#actions#MessageWrite()
  autocmd InsertLeave,BufLeave <buffer> call carve#pane#SaveDraft()
  autocmd BufEnter <buffer> call carve#pane#MessageEnter()
enddef

# The lists as wide as g:carve_files_width, the top row a few lines.
def Sizes()
  var st = state.S()
  for w in ['files', 'series']
    if Shown(w)
      win_execute(st.wins[w], 'vertical resize ' .. Width())
    endif
  endfor
  for w in ['series', 'message']
    if Shown(w)
      win_execute(st.wins[w], 'resize ' .. get(g:, 'carve_top_height', 6))
    endif
  endfor
enddef

def Shown(what: string): bool
  var st = state.S()
  return has_key(st.wins, what) && win_id2win(st.wins[what]) > 0
enddef

export def Focus(what: string)
  var st = state.S()
  if !Shown(what)
    Toggle(what)
  endif
  win_gotoid(st.wins[what])
enddef

# Tab and Shift-Tab: the next or previous pane that is shown.
export def NextPane(dir: number)
  var st = state.S()
  var shown = filter(copy(ORDER), (_, w) => Shown(w))
  var i = index(mapnew(copy(shown), (_, w) => st.wins[w]), win_getid())
  Focus(shown[(i + dir + len(shown)) % len(shown)])
enddef

# gS and gc: hide the Series or Message pane, or show it again.
export def Toggle(what: string)
  var st = state.S()
  if Shown(what)
    if what == 'message'
      pane.SaveDraft()
    endif
    win_execute(st.wins[what], 'close')
    return
  endif
  var other = what == 'series' ? 'message' : 'series'
  var here = win_getid()
  if Shown(other)
    win_gotoid(st.wins[other])
    execute (what == 'series' ? 'aboveleft' : 'rightbelow') .. ' vsplit'
  else
    win_gotoid(st.wins[what == 'series' ? 'files' : 'diff'])
    aboveleft split
  endif
  execute 'buffer ' .. st.bufs[what]
  if what == 'series'
    setlocal cursorline nowrap winfixheight
  endif
  st.wins[what] = win_getid()
  Sizes()
  pane.StatusLines()
  win_gotoid(here)
enddef

# o: the pane on the whole tab, or the layout back.
export def Zoom()
  var st = state.S()
  if st.zoom != ''
    execute st.zoom
    st.zoom = ''
  else
    st.zoom = winrestcmd()
    wincmd _
    wincmd |
  endif
enddef

# A request that was not answered in time now is: the view (when its tab
# is the current one) is read again, and its outcome said.
def Done(top: string, op: string, a: dict<any>)
  if exists('t:carve') && t:carve.top == top
    pane.Refresh()
  endif
  if empty(a)
    state.Error('carve: git-carve-serve ended before it answered "' .. op .. '"')
  elseif !a.ok
    state.Error(get(a, 'err', op .. ' failed'))
  else
    state.Say(op .. ' is done' .. (get(a, 'msg', '') != '' ? ': ' .. a.msg : ''))
  endif
enddef

export def Help()
  popup_dialog(keys.HelpLines(), extend(edit.TextPopup(),
    {title: ' git carve keys ', filter: (id, key) => ClosePopup(id),
    maxheight: &lines - 6}))
enddef

export def Close()
  var st = state.S()
  pane.SaveDraft()
  var top = st.top
  for b in values(st.bufs)
    setbufvar(b, '&modified', 0)
  endfor
  tabclose
  # the server goes with the last view of its repository
  for t in gettabinfo()
    if get(t.variables, 'carve', {})->get('top', '') == top
      return
    endif
  endfor
  for b in values(st.bufs)
    if bufexists(b)
      execute 'silent! bwipeout ' .. b
    endif
  endfor
  server.Stop(top)
enddef

# Any key closes the popup.
def ClosePopup(id: number): bool
  popup_close(id)
  return true
enddef
