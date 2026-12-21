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

# Whether the answer to question is yes: a decision after an operation
# stopped (a move's conflict). The questions before one are Confirm.
export def Ask(question: string): bool
  return confirm(question, "&Yes\n&No", 2) == 1
enddef


# The answer keys of a confirmation, and where they do not fit.
const CONFIRM_FOOT = 'y Confirm    n / Esc / Enter Cancel'
const CONFIRM_SHORT = 'y yes   n/Esc/Enter no'
# In place of a question the window cannot hold.
export const SMALL = 'the question does not fit: nothing was done; make the window larger and try again'

# The question before a rewrite of history or a loss of work, framed as
# the TUI frames it: only y or Y says yes, n, N, Esc and Enter say no,
# the movement keys scroll and other keys wait on. The lines of question
# up to its first blank line, else its first line, are the question,
# wrapped, and the rest rows to read. Returns 1 for yes, 0 for no, -1 where the
# window cannot hold it (nothing asked, SMALL says why).
export def Confirm(title: string, question: string): number
  var k = Dialog(title, question, ['y', 'Y'], true, CONFIRM_FOOT, CONFIRM_SHORT)
  return k == 'small' ? -1 : k != '' ? 1 : 0
enddef

# A choice in the same dialog: the key of answers pressed, '' for Esc or
# Enter, 'small' where the window cannot hold it.
export def Choice(title: string, question: string, answers: list<string>,
    foot: string, short: string): string
  return Dialog(title, question, answers, false, foot, short)
enddef

# s in lines of at most w columns, broken at spaces.
def Wrap(s: string, w: number): list<string>
  var out: list<string> = []
  var line = ''
  for word in split(s, ' ', true)
    if line != '' && strdisplaywidth(line .. ' ' .. word) > w
      add(out, line)
      line = word
    else
      line = line == '' ? word : line .. ' ' .. word
    endif
  endfor
  return add(out, line)
enddef

# The lines of the dialog for a window of the size it has now, from line
# top of the part that scrolls, or [] where it does not fit. d keeps the
# most top can be and the lines a page shows.
def DialogText(d: dict<any>, top: number): list<string>
  var tw = min([96, &columns - 6])
  var foot = strdisplaywidth(d.foot) <= tw ? d.foot : d.short
  var avail = &lines - 8
  if tw < 16 || strdisplaywidth(foot) > tw || avail < 1
    return []
  endif
  var head: list<string> = []
  for l in d.head
    head += Wrap(l, tw)
  endfor
  var pinned = !empty(d.rows) && len(head) + 2 <= avail
  var body = pinned ? copy(d.rows) : head + (empty(d.rows) ? [] : [''] + d.rows)
  var fixed = pinned ? head + [''] : []
  d.page = min([len(body), avail - len(fixed)])
  d.last = len(body) - d.page
  d.top = max([0, min([top, d.last])])
  d.where = d.last > 0 ? printf('  %d-%d of %d', d.top + 1, d.top + d.page, len(body)) : ''
  return fixed + body[d.top : d.top + d.page - 1] + ['', foot]
enddef

def Dialog(title: string, question: string, answers: list<string>,
    no_keys: bool, foot: string, short: string): string
  # the question up to a blank line, else its first line, the rest rows
  var lines = split(question, "\n", true)
  var blank = index(lines, '')
  var cut = blank < 0 ? 1 : blank
  var d: dict<any> = {foot: foot, short: short, top: 0, page: 1, last: 0, where: '',
    head: lines[: cut - 1], rows: lines[cut :]}
  # the dialog has a blank line of its own above the rows
  while !empty(d.rows) && d.rows[0] == ''
    remove(d.rows, 0)
  endwhile
  var text = DialogText(d, 0)
  if empty(text)
    return 'small'
  endif
  var id = popup_create(text, extend(TextPopup(), {
    title: ' ' .. title .. d.where .. ' ', pos: 'center', wrap: false,
    zindex: 300, mapping: false}))
  var answer = ''
  try
    while true
      redraw
      var k = getcharstr()
      if index(answers, k) >= 0
        answer = k
        break
      elseif k == "\<Esc>" || k == "\r" || (no_keys && (k ==# 'n' || k ==# 'N'))
        break
      endif
      var top = d.top
      if k == 'j' || k == "\<Down>"
        top += 1
      elseif k == 'k' || k == "\<Up>"
        top -= 1
      elseif k == "\<PageDown>" || k == "\<C-F>"
        top += d.page
      elseif k == "\<PageUp>" || k == "\<C-B>"
        top -= d.page
      elseif k == "\<C-D>"
        top += max([d.page / 2, 1])
      elseif k == "\<C-U>"
        top -= max([d.page / 2, 1])
      endif
      # drawn again for the size the window has now
      text = DialogText(d, top)
      if empty(text)
        answer = 'small'
        break
      endif
      popup_settext(id, text)
      popup_setoptions(id, {title: ' ' .. title .. d.where .. ' '})
    endwhile
  catch
    # an interrupt or an error is never a yes
    answer = ''
  finally
    popup_close(id)
    redraw
  endtry
  return answer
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
