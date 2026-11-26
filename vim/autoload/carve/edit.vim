vim9script
# The inputs of the TUI done the Vim way: text to write is a buffer that
# :w applies (a commit's lines, an amend! message), a choice of commit is
# a popup menu, and a question is confirm().

var writers: dict<func> = {}
# the window each buffer was opened from, to go back to
var backs: dict<number> = {}

# A buffer with lines to edit. :w calls Write with its lines, and the
# buffer closes when Write returns true, the cursor back where it was. :q
# gives up.
export def Buffer(name: string, lines: list<string>, ft: string,
    Write: func)
  var back = win_getid()
  botright new
  execute 'silent file ' .. fnameescape(name)
  setlocal buftype=acwrite bufhidden=wipe noswapfile nobuflisted
  if ft != ''
    execute 'setlocal filetype=' .. ft
  endif
  setline(1, empty(lines) ? [''] : lines)
  setlocal nomodified
  writers[bufnr()] = Write
  backs[bufnr()] = back
  autocmd BufWriteCmd <buffer> call carve#edit#Written()
  autocmd BufWipeout <buffer> call carve#edit#Gone(str2nr(expand('<abuf>')))
  resize 12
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

# Whether the answer to question is yes.
export def Ask(question: string): bool
  return confirm(question, "&Yes\n&No", 2) == 1
enddef

# Lines in a popup to read, closed by any key.
export def Show(title: string, lines: list<string>)
  popup_dialog(lines, {title: ' ' .. title .. ' ', filter: (id, key) => Close(id),
    padding: [0, 1, 0, 1], maxheight: &lines - 6})
enddef

# Any key closes the popup.
def Close(id: number): bool
  popup_close(id)
  return true
enddef
