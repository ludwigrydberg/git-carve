vim9script
# The view in a tab of its own, laid out as the TUI: Series and Message
# on top, Files and the diff below. Opening, closing, moving between the
# panes, hiding and zooming them.

import autoload 'carve/server.vim'
import autoload 'carve/state.vim'
import autoload 'carve/pane.vim'
import autoload 'carve/keys.vim'
import autoload 'carve/edit.vim'

# The order Tab goes through the panes, Shift-Tab back.
const ORDER = ['series', 'message', 'diff', 'files']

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
  # the buffers of a view closed window by window (:q) are left with
  # their autocommands, which would run before this view knows its own
  for what in ORDER
    var b = bufnr('^' .. escape('carve://' .. hello.top .. '/' .. what, '\\/.*~[]') .. '$')
    if b > 0
      execute 'silent! bwipeout! ' .. b
    endif
  endfor
  tabnew
  # the tab line of the TUI's top bar, unless the vimrc has one
  if &tabline == ''
    set tabline=%!carve#view#TabLine()
  endif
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
  # the view as the TUI starts it: carve.seriesPane, carve.messagePane
  # and carve.startPane
  if !get(hello, 'seriesPane', true)
    Toggle('series')
  endif
  if !get(hello, 'messagePane', true)
    Toggle('message')
  endif
  StartView()
  StartPane(get(hello, 'startPane', 'series'))
  # what an interrupted operation left, offered and named once the view
  # is up (actions.Leftovers)
  t:carve.cleanup = get(hello, 'cleanup', false)
  t:carve.kept = get(hello, 'warn', '')
enddef

# A diff from the start: the unstaged changes (conflicts first), else the
# staged ones, both of the work tree, else HEAD with its message.
def StartView()
  var st = state.S()
  for kind in ['conflict', 'unstaged', 'staged']
    var rows = filter(copy(st.rows), (_, r) => r.kind == kind && has_key(r, 'path'))
    if !empty(rows)
      if st.cur.kind != kind
        st.cur = {kind: kind, path: rows[0].path}
        pane.DrawFiles()
        pane.FilesMoved()
      endif
      return
    endif
  endfor
  if !empty(st.series.commits)
    pane.Show(st.series.commits[0].id)
  endif
enddef

# The pane carve.startPane names, Files when it is not shown or has
# nothing (the Series pane without commits, the diff without a file).
def StartPane(want: string)
  var st = state.S()
  var ok = index(['files', 'diff', 'series', 'message'], want) >= 0
  if !ok
    state.Error('carve: carve.startPane = ' .. want .. ' is not files, diff, series or message')
  endif
  var empty_pane = (want == 'series' && empty(st.series.commits))
    || (want == 'diff' && st.cur.path == '' && !st.all)
  win_gotoid(st.wins[ok && Shown(want) && !empty_pane ? want : 'files'])
enddef

# The tab line: a carve tab says what the TUI's top bar says (git-carve,
# the branch, HEAD) and what is in progress, as its status line does.
# Other tabs have the name of their file.
export def TabLine(): string
  var out = ''
  for t in range(1, tabpagenr('$'))
    out ..= (t == tabpagenr() ? '%#TabLineSel#' : '%#TabLine#') .. '%' .. t .. 'T '
    var cv = gettabvar(t, 'carve', {})
    if !empty(cv)
      var head = get(cv.series, 'commits', [])
      var at = empty(head) ? '' : '  ' .. head[0].short .. ' ' .. head[0].subject
      out ..= TabEsc('git-carve' .. (cv.branch != '' ? '  ' .. cv.branch : '') .. at
        .. (cv.status != '' ? '  ' .. cv.status : '')
        .. (get(cv, 'opkeys', '') != '' ? '  ' .. cv.opkeys : ''))
    else
      var b = tabpagebuflist(t)[tabpagewinnr(t) - 1]
      var n = fnamemodify(bufname(b), ':t')
      out ..= TabEsc(n == '' ? '[No Name]' : n) .. (getbufvar(b, '&modified') ? ' +' : '')
    endif
    out ..= ' '
  endfor
  return out .. '%#TabLineFill#%T'
enddef

def TabEsc(s: string): string
  return substitute(s, '%', '%%', 'g')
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
  execute 'silent noswapfile edit ' .. fnameescape(Name('message'))
  setlocal buftype=acwrite bufhidden=hide noswapfile nobuflisted winfixheight
  pane.Colors('gitcommit')
  Track('message')
  keys.InstallMessage()
  autocmd BufWriteCmd <buffer> call carve#actions#MessageWrite()
  autocmd InsertLeave,BufLeave <buffer> call carve#pane#SaveDraft()
  autocmd BufEnter <buffer> call carve#pane#MessageEnter()
  autocmd WinEnter <buffer> call carve#view#MessageGrow()
  autocmd WinLeave <buffer> call carve#view#MessageShrink()
enddef

# The Message window with the focus: two fifths of the screen to read, or
# the height Ctrl-W gave it before. The top line of the diff is kept to
# be put back.
export def MessageGrow()
  var st = state.S()
  if st.zoom != '' || !Shown('diff')
    return
  endif
  st.diff_top = getwininfo(st.wins.diff)[0].topline
  execute 'resize ' .. (st.msg_read > 0 ? st.msg_read : &lines * 2 / 5)
  st.msg_set = winheight(0)
enddef

# Leaving it: a height set with Ctrl-W is kept for the next time, the
# preview and the diff's top line come back.
export def MessageShrink()
  var st = state.S()
  if st.zoom != '' || !Shown('diff') || st.diff_top == 0
    return
  endif
  # a height Ctrl-W set is kept for the session
  if winheight(0) != st.msg_set
    st.msg_read = winheight(0)
  endif
  execute 'resize ' .. get(g:, 'carve_top_height', 6)
  win_execute(st.wins.diff, 'winrestview({topline: ' .. st.diff_top .. '})')
  st.diff_top = 0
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

# ?: the help as the TUI has it, the keys of the pane first. In it j k
# (and the arrows, CTRL-D CTRL-U, g G) move, Enter runs the action, ?
# shows all keys or the pane's again, / types a filter, Esc and q close.
var help = {id: 0, pane: 'd', from: 0, all: false, filter: '', typing: false,
  rows: []}

const PANE_LETTER = {files: 'f', diff: 'd', series: 's', message: 'm'}
const PANE_TITLE = {f: 'Keys in the Files pane', d: 'Keys in the diff',
  s: 'Keys in the Series pane', m: 'Keys in the message pane'}

# After the prefix key pre in pane p (f, d or s), with no second key
# within 'timeoutlen' or one Vim does not map: that key. One typed on
# already comes at once. Else a hint on the command line says what can
# follow while it waits, with no time limit. Esc ends the sequence and
# nothing else, ? opens the list of what follows pre here.
export def Prefix(pre: string, p: string)
  var count = v:count > 0 ? string(v:count) : ''
  var menu = MenuOffered(pre, p)
  if getchar(1) == 0
    echo Hint(pre, menu)
  endif
  var key = getcharstr()
  # the hint goes, without a second line to press Enter after
  redraw
  echo ''
  if key == "\<Esc>"
    return
  endif
  if key == '?' && menu
    PrefixMenu(pre, p)
    return
  endif
  PrefixGo(pre, p, count, key)
enddef

# The rows of the list after pre in pane p, "gt  what it does".
def MenuRows(pre: string, p: string): list<string>
  var conflicts = !empty(filter(copy(state.S().rows), (_, r) => get(r, 'kind', '') == 'conflict'))
  return keys.PrefixRows(state.Help(), pre, p, state.InProgress(), conflicts)
enddef

# Whether ? after pre opens the list here: pre? is the plugin's list
# (keys.Install) and something follows pre in pane p.
def MenuOffered(pre: string, p: string): bool
  return index(get(b:, 'carve_menus', []), pre) >= 0 && !empty(MenuRows(pre, p))
enddef

# The command line while the key after pre is awaited, short where the
# long one does not fit.
def Hint(pre: string, menu: bool): string
  var head = pre .. (&encoding == 'utf-8' ? "\u2026" : '...')
  var long = head .. '  Choose an action   ' .. (menu ? '? Show commands   ' : '') .. 'Esc Cancel'
  if strdisplaywidth(long) < &columns - 1
    return long
  endif
  return head .. '  ' .. (menu ? '? commands   ' : '') .. 'Esc cancel'
enddef

# pre then ?: the keys that follow pre in pane p in a list as the trailer
# picker's. j k and the arrows move, Enter or a row's last key runs it,
# Esc and q close it and other keys do nothing.
export def PrefixMenu(pre: string, p: string)
  var rows = MenuRows(pre, p)
  if empty(rows)
    echo 'carve: nothing follows ' .. pre .. ' here'
    return
  endif
  var last = mapnew(copy(rows), (_, r) => strcharpart(r, 1, 1))
  popup_menu(rows, {
    title: ' ' .. PANE_TITLE[p] .. ' after ' .. pre .. ' ',
    callback: (_, n) => n > 0 ? feedkeys(pre .. last[n - 1], 'mi') : 0,
    filter: (id, key) => MenuKey(id, key, last),
    mapping: false, maxheight: 20, minwidth: 40, padding: [0, 1, 0, 1],
  })
enddef

# A key in the list after a prefix: moving and closing first, then the
# last key of a row, which runs it.
def MenuKey(id: number, key: string, last: list<string>): bool
  if index(['j', 'k', "\<Down>", "\<Up>", "\<CR>"], key) >= 0
    return popup_filter_menu(id, key)
  endif
  if key == "\<Esc>" || key == 'q'
    popup_close(id, -1)
    return true
  endif
  var i = index(last, key)
  if i >= 0
    popup_close(id, i + 1)
  endif
  return true
enddef

# pre then key as typed: the plugin's mapping or the user's own, else
# Vim's own command, before the keys typed after them (i)
def PrefixGo(pre: string, p: string, count: string, key: string)
  var mine = index(mapnew(keys.PrefixKeys(pre, p), (_, e) => e[0]), pre .. key) >= 0
  if mine
    feedkeys(pre .. key, 'mi')
  elseif !empty(maparg(pre .. key, 'n'))
    feedkeys(count .. pre .. key, 'mi')
  else
    feedkeys(count .. pre .. key, 'ni')
  endif
enddef

export def Help()
  var st = state.S()
  help.pane = 'd'
  for [name, id] in items(st.wins)
    if id == win_getid()
      help.pane = get(PANE_LETTER, name, 'd')
    endif
  endfor
  help.from = win_getid()
  help.all = false
  help.filter = ''
  help.typing = false
  help.id = popup_create([], extend(edit.TextPopup(), {
    filter: (id, key) => HelpKey(key), mapping: false, cursorline: true,
    wrap: false, minwidth: 72, maxwidth: &columns - 4,
    minheight: 3, maxheight: &lines - 6}))
  HelpDraw()
enddef

def HelpDraw()
  var st = state.S()
  var conflicts = !empty(filter(copy(st.rows), (_, r) => get(r, 'kind', '') == 'conflict'))
  help.rows = keys.HelpRows(state.Help(), help.pane, help.all, help.filter, state.InProgress(), conflicts)
  if empty(help.rows)
    help.rows = [{text: '  (no key matches)', name: '', title: false}]
  endif
  popup_settext(help.id, mapnew(copy(help.rows), (_, r) => r.text))
  # the keys of the help in its title, which does not scroll away
  var head = help.filter != '' && !help.typing ? 'Keys that match /' .. help.filter
    : help.all ? 'All keys' : PANE_TITLE[help.pane]
  var foot = help.typing ? '/' .. help.filter .. '_  Enter: run  Esc: stop searching'
    : 'Enter: run  /: search  ?: ' .. (help.all ? 'this pane' : 'all keys') .. '  Esc: close'
  popup_setoptions(help.id, {title: ' ' .. head .. '   ' .. foot .. ' '})
  # the cursor on the first row that runs an action
  HelpMove(0, 1)
enddef

# The cursor n rows on (from the top with n 0), then on to the next row
# in direction dir that runs an action.
def HelpMove(n: number, dir: number)
  var last = len(help.rows)
  var at = n == 0 ? 1 : line('.', help.id) + n
  at = max([1, min([last, at])])
  var k = at
  while k >= 1 && k <= last && help.rows[k - 1].name == ''
    k += dir
  endwhile
  if k < 1 || k > last
    k = at
    while k >= 1 && k <= last && help.rows[k - 1].name == ''
      k -= dir
    endwhile
  endif
  win_execute(help.id, 'normal! ' .. max([1, min([last, k])]) .. 'G')
enddef

def HelpKey(key: string): bool
  if help.typing
    if key == "\<Esc>"
      help.typing = false
      help.filter = ''
    elseif key == "\<CR>"
      help.typing = false
      return HelpKey(key)
    elseif key == "\<BS>" || key == "\<C-H>"
      help.filter = help.filter[: -2]
    elseif key =~ '^[[:print:]]$'
      help.filter ..= key
    endif
    HelpDraw()
    return true
  endif
  var page = max([1, popup_getpos(help.id).core_height / 2])
  if key == 'j' || key == "\<Down>"
    HelpMove(1, 1)
  elseif key == 'k' || key == "\<Up>"
    HelpMove(-1, -1)
  elseif key == "\<C-D>" || key == "\<PageDown>" || key == "\<C-F>"
    HelpMove(page, 1)
  elseif key == "\<C-U>" || key == "\<PageUp>" || key == "\<C-B>"
    HelpMove(-page, -1)
  elseif key == 'g' || key == "\<Home>"
    HelpMove(0, 1)
  elseif key == 'G' || key == "\<End>"
    HelpMove(len(help.rows), -1)
  elseif key == '?'
    help.all = !help.all
    HelpDraw()
  elseif key == '/'
    help.typing = true
    help.filter = ''
    HelpDraw()
  elseif key == "\<CR>"
    var n = line('.', help.id)
    var name = n >= 1 && n <= len(help.rows) ? help.rows[n - 1].name : ''
    popup_close(help.id)
    win_gotoid(help.from)
    if name != ''
      # as the key would, in the pane the help was asked in, and refused
      # while a commit is placed
      var call = keys.Call(name)
      var series = help.pane == 's'
      timer_start(0, (_) => carve#actions#Gated(call, series))
    endif
  elseif key == "\<Esc>" || key == 'q' || key == "\<C-C>"
    popup_close(help.id)
  endif
  return true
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
