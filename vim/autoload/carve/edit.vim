vim9script
# The inputs of the TUI done the Vim way: text to write is a buffer that
# :w applies (a commit's lines, an amend! message), a choice of commit is
# a popup menu, and a question is confirm().

var writers: dict<func> = {}
# the window each buffer was opened from, to go back to
var backs: dict<number> = {}
# the sizes of the windows before it opened, put back when it closes
var layouts: dict<string> = {}

# A buffer with lines to edit. :w calls Write with its lines, and the
# buffer closes when Write returns true, the cursor back where it was. :q
# gives up.
export def Buffer(name: string, lines: list<string>, ft: string,
    Write: func)
  var back = win_getid()
  var layout = winrestcmd()
  # under the window it is opened from, which gives it the rows (its
  # fixed height let go of for that): the other panes keep theirs
  var fixed = &l:winfixheight
  setlocal nowinfixheight
  noswapfile belowright :12new
  win_execute(back, 'setlocal ' .. (fixed ? '' : 'no') .. 'winfixheight')
  execute 'silent file ' .. fnameescape(name)
  setlocal buftype=acwrite bufhidden=wipe noswapfile nobuflisted
  if ft != ''
    execute 'setlocal filetype=' .. ft
  endif
  setline(1, empty(lines) ? [''] : lines)
  setlocal nomodified
  writers[bufnr()] = Write
  backs[bufnr()] = back
  layouts[bufnr()] = layout
  autocmd BufWriteCmd <buffer> call carve#edit#Written()
  autocmd BufWipeout <buffer> call carve#edit#Gone(str2nr(expand('<abuf>')))
  setlocal statusline=\ %f\ \ (:w\ applies\ it,\ :q\ gives\ up)%=
enddef

export def Written()
  var b = bufnr()
  if !has_key(writers, b)
    return
  endif
  var Write = writers[b]
  var back = get(backs, b, 0)
  if Write(getline(1, '$'))
    setlocal nomodified
    close
    win_gotoid(back)
  endif
enddef

export def Gone(b: number)
  if has_key(writers, b)
    remove(writers, b)
  endif
  if has_key(backs, b)
    remove(backs, b)
  endif
  if has_key(layouts, b)
    # once its window is gone, the other windows get their sizes back
    var layout = remove(layouts, b)
    timer_start(0, (_) => execute(layout))
  endif
enddef

# A choice among items in a popup menu, the cursor on row cur (1 based).
# Done gets the row chosen, or nothing when the menu is closed.
export def Pick(title: string, items: list<string>, cur: number,
    Done: func)
  var id = popup_menu(items, {
    title: ' ' .. title .. ' ',
    callback: (_, n) => n > 0 ? Done(n) : 0,
    maxheight: 20, minwidth: 40, padding: [0, 1, 0, 1],
  })
  win_execute(id, 'call cursor(' .. max([cur, 1]) .. ', 1)')
enddef

# Pick with / to type a filter (smart case, as the Files filter): the
# menu then shows only the items matching it, and the last one always
# with keep_last. Done gets the index into items, from 1.
export def PickFiltered(title: string, items: list<string>, Done: func,
    keep_last = false)
  var shown = range(len(items))
  popup_menu(items, {
    title: ' ' .. title .. ' ',
    callback: (_, n) => n > 0 ? Done(shown[n - 1] + 1) : 0,
    filter: (w, key) => {
      if key != '/'
        return popup_filter_menu(w, key)
      endif
      var f = input('filter: ')
      var keep = filter(range(len(items)), (_, i) => SmartMatch(items[i], f)
        || (keep_last && i == len(items) - 1))
      if !empty(keep)
        shown = keep
        popup_settext(w, mapnew(copy(keep), (_, i) => items[i]))
        popup_setoptions(w, {title: ' ' .. title .. (f == '' ? '' : ' (filter: ' .. f .. ')') .. ' '})
        win_execute(w, 'call cursor(1, 1)')
      endif
      return true
    },
    maxheight: 20, minwidth: 40, padding: [0, 1, 0, 1],
  })
enddef

# Whether s has pat, ignoring case when pat is all lower case.
def SmartMatch(s: string, pat: string): bool
  if pat =~# '\u'
    return stridx(s, pat) >= 0
  endif
  return stridx(tolower(s), pat) >= 0
enddef

# Whether the answer to question is yes.
export def Ask(question: string): bool
  return confirm(question, "&Yes\n&No", 2) == 1
enddef

# A question with two answers that both act: 1 for yes, 0 for no, -1 for
# Esc, which gives up.
export def Choose(question: string): number
  var c = confirm(question, "&Yes\n&No", 2)
  return c == 1 ? 1 : c == 2 ? 0 : -1
enddef

# The look of a popup of text to read: the colours of the text in a frame
# (carvePopup, Normal unless set), not those of a menu.
export def TextPopup(): dict<any>
  highlight default link carvePopup Normal
  return {highlight: 'carvePopup', border: [], borderhighlight: ['carvePopup'],
    padding: [0, 1, 0, 1]}
enddef

# Lines in a popup to read, closed by any key.
export def Show(title: string, lines: list<string>)
  popup_dialog(lines, extend(TextPopup(), {title: ' ' .. title .. ' ',
    filter: (id, key) => Close(id), maxheight: &lines - 8}))
enddef

# Any key closes the popup.
def Close(id: number): bool
  popup_close(id)
  return true
enddef
