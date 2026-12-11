vim9script
# The data the panes show, without buffers or requests: the rows of the
# Files list, the rows of a diff with the path, kind and line numbers of
# each (from diff --json, nothing is read back from the text), the commits
# of the series, and the selections of git carve (n12 for a new-side
# line, o7 for an old-side one).

# --- Files ---------------------------------------------------------------

# The rows of the Files list as the TUI shows them: a section row {kind,
# section, count} or a file row {kind, section, path, status}. The kinds
# are commit, conflict, staged, unstaged and untracked. commit is {} for
# the work tree, else {id, label} with cfiles its files.
export def FileRows(files: list<dict<any>>, commit: dict<any>,
    cfiles: list<dict<any>>): list<dict<any>>
  var secs: list<list<any>> = []
  if !empty(commit)
    add(secs, ['commit', 'Commit ' .. commit.label,
      mapnew(cfiles, (_, f) => ({path: f.path, status: f.status}))])
  endif
  var conflicts: list<dict<any>> = []
  var staged: list<dict<any>> = []
  var unstaged: list<dict<any>> = []
  var untracked: list<dict<any>> = []
  for f in files
    if f.unmerged
      add(conflicts, {path: f.path, status: 'U'})
      continue
    endif
    if f.x != ' ' && f.x != '?'
      add(staged, {path: f.path, status: f.x})
    endif
    if f.y == '?'
      add(untracked, {path: f.path, status: '?'})
    elseif f.y != ' '
      add(unstaged, {path: f.path, status: f.y})
    endif
  endfor
  add(secs, ['conflict', 'Conflicts', conflicts])
  add(secs, ['staged', 'Staged', staged])
  add(secs, ['unstaged', 'Unstaged', unstaged])
  add(secs, ['untracked', 'Untracked', untracked])
  var rows: list<dict<any>> = []
  for [kind, name, entries] in secs
    # the empty sections are left out, except Staged and Unstaged
    if empty(entries) && kind != 'staged' && kind != 'unstaged'
      continue
    endif
    add(rows, {kind: kind, section: name, count: len(entries)})
    for e in entries
      add(rows, extend({kind: kind, section: name}, e))
    endfor
  endfor
  return rows
enddef

export def FileRowText(row: dict<any>): string
  if has_key(row, 'count')
    return row.section .. ' (' .. row.count .. ')'
  endif
  return '  ' .. row.status .. ' ' .. row.path
enddef

# The row of rows for want {kind, path}: the same row, else the same file
# in another section, else the first file of the section, else its row
# if it has files, else the first file, else the section's row or that of
# Unstaged. 1 based.
export def FindRow(rows: list<dict<any>>, want: dict<any>): number
  var tries = [
    (r) => want.path != '' && r.kind == want.kind && get(r, 'path', '') == want.path,
    (r) => want.path != '' && get(r, 'path', '') == want.path,
    (r) => r.kind == want.kind && has_key(r, 'path'),
    (r) => r.kind == want.kind && !has_key(r, 'path') && r.count > 0,
    (r) => has_key(r, 'path'),
    (r) => r.kind == want.kind,
    (r) => r.kind == 'unstaged',
  ]
  for T in tries
    for i in range(len(rows))
      if T(rows[i])
        return i + 1
      endif
    endfor
  endfor
  return 1
enddef

# --- diffs ---------------------------------------------------------------

# The header lines of git the diff pane keeps: what is not in the rows.
const KEEP = '^\(new file\|deleted file\|old mode\|new mode\|similarity\|rename \|copy \|Binary \)'

# The rows of the diff the pane shows, from the files of diff --json or
# show --json. Each file starts with a row "<status> <path>  +a -d".
# Returns {lines, paths, kinds, rows, starts, ids, width}: kinds are file,
# hunk, line and note, rows has {op, old, new, text} for a line and {}
# else, starts maps a path to its first row and ids to its diff id, and
# width is that of a line number in the gutter.
export def DiffRows(files: list<dict<any>>, status: dict<string>): dict<any>
  var d: dict<any> = {lines: [], paths: [], kinds: [], rows: [], starts: {},
    ids: {}, width: 4}
  var top = 0
  for f in files
    for h in f.hunks
      top = max([top, h.old[0] + h.old[1], h.new[0] + h.new[1]])
    endfor
  endfor
  d.width = max([4, len(string(top))])
  var W = d.width
  var Add = (path: string, kind: string, text: string, row: dict<any>) => {
    add(d.lines, text)
    add(d.paths, path)
    add(d.kinds, kind)
    add(d.rows, row)
  }
  for f in files
    var adds = 0
    var dels = 0
    for h in f.hunks
      for r in h.rows
        adds += r[0] == '+' ? 1 : 0
        dels += r[0] == '-' ? 1 : 0
      endfor
    endfor
    d.starts[f.path] = len(d.lines) + 1
    d.ids[f.path] = f.id
    # no counts for a file whose rows were left out (carve.diffLimit)
    Add(f.path, 'file', get(status, f.path, 'M') .. ' ' .. f.path
      .. (get(f, 'limited', false) ? '' : '  +' .. adds .. ' -' .. dels), {})
    if has_key(f, 'note')
      Add(f.path, 'note', '# ' .. f.note, {})
    endif
    for l in f.head
      if l =~ KEEP
        Add(f.path, 'note', l, {})
      endif
    endfor
    # a file over carve.diffLimit has its note instead of its rows
    if !f.lineops && !get(f, 'limited', false)
      Add(f.path, 'note', '# ' .. get(f, 'why', 'whole-file operations only'), {})
    endif
    for h in f.hunks
      Add(f.path, 'hunk', printf('@@ -%d,%d +%d,%d @@', h.old[0], h.old[1],
        h.new[0], h.new[1]) .. (h.section != '' ? ' ' .. h.section : ''), {})
      for r in h.rows
        var row = {op: r[0], old: r[1], new: r[2], text: r[3]}
        Add(f.path, 'line', printf('%' .. W .. 's %' .. W .. 's %s%s',
          r[1] != 0 ? string(r[1]) : '', r[2] != 0 ? string(r[2]) : '', r[0], r[3]), row)
        if r[4] != 0
          Add(f.path, 'note', repeat(' ', 2 * W + 2) .. '\ No newline at end of file', {})
        endif
      endfor
    endfor
  endfor
  return d
enddef

# A diff of only a note, for an empty pane or an error.
export def NoteRows(lines: list<string>): dict<any>
  return {lines: lines, paths: mapnew(lines, (_, l) => ''),
    kinds: mapnew(lines, (_, l) => 'note'), rows: mapnew(lines, (_, l) => ({})),
    starts: {}, ids: {}, width: 4}
enddef

# The rows of a conflicted file from the answer to conflicts, each
# [style, conflict, text]: a row's conflict is its place in the file (0
# for the note), which O and T take.
export def ConflictRows(path: string, rows: list<list<any>>): dict<any>
  var lines = mapnew(copy(rows), (_, r) => r[2])
  return {lines: lines, paths: mapnew(copy(rows), (_, r) => path),
    kinds: mapnew(copy(rows), (_, r) => 'conflict-' .. r[0]),
    rows: mapnew(copy(rows), (_, r) => ({conflict: r[1]})),
    starts: {}, ids: {}, width: 4}
enddef

# The selection of rows: n12 for an added line, o7 for a removed one.
export def Selection(rows: list<dict<any>>): string
  var items: list<string> = []
  for r in rows
    if get(r, 'op', ' ') == '+'
      add(items, 'n' .. r.new)
    elseif get(r, 'op', ' ') == '-'
      add(items, 'o' .. r.old)
    endif
  endfor
  return join(items, ',')
enddef

# The selections of rows nums (1 based) of d by file, in their order:
# [[path, sel], ...], files without changed rows left out.
export def SelectionByPath(d: dict<any>, nums: list<number>): list<list<string>>
  var order: list<string> = []
  var by: dict<list<dict<any>>> = {}
  for n in nums
    if n < 1 || n > len(d.lines) || d.kinds[n - 1] != 'line'
      continue
    endif
    var p = d.paths[n - 1]
    if !has_key(by, p)
      by[p] = []
      add(order, p)
    endif
    add(by[p], d.rows[n - 1])
  endfor
  var out: list<list<string>> = []
  for p in order
    var sel = Selection(by[p])
    if sel != ''
      add(out, [p, sel])
    endif
  endfor
  return out
enddef

# Every changed row of path in d.
export def RowsOf(d: dict<any>, path: string): list<number>
  return filter(range(1, len(d.lines)), (_, n) => d.paths[n - 1] == path && IsChange(d, n))
enddef

# The new-side text of rows nums of d (what the lines are in the commit).
export def NewText(d: dict<any>, nums: list<number>): list<string>
  var out: list<string> = []
  for n in nums
    var r = d.rows[n - 1]
    if !empty(r) && r.op != '-'
      add(out, r.text)
    endif
  endfor
  return out
enddef

# The rows of the hunk around row lnum: from its @@ row to the row before
# the next hunk or file, or [] outside a hunk.
export def HunkAt(d: dict<any>, lnum: number): list<number>
  var first = lnum
  while first >= 1 && d.kinds[first - 1] != 'hunk'
    if d.kinds[first - 1] == 'file'
      return []
    endif
    first -= 1
  endwhile
  if first < 1
    return []
  endif
  var last = first + 1
  while last <= len(d.kinds) && d.kinds[last - 1] != 'hunk' && d.kinds[last - 1] != 'file'
    last += 1
  endwhile
  return [first, last - 1]
enddef

# Whether row n of d is a changed line.
export def IsChange(d: dict<any>, n: number): bool
  return d.kinds[n - 1] == 'line' && d.rows[n - 1].op != ' '
enddef

# Whether row n of d starts a block of changed lines.
export def ChangeStart(d: dict<any>, n: number): bool
  return IsChange(d, n) && (n == 1 || !IsChange(d, n - 1))
enddef

# The row the changed row lnum pairs with on the other side: in a block
# of changed rows the k-th removed row pairs with the k-th added one. 0
# when it has none.
export def PairOf(d: dict<any>, lnum: number): number
  if !IsChange(d, lnum)
    return 0
  endif
  var first = lnum
  while first > 1 && IsChange(d, first - 1)
    first -= 1
  endwhile
  var dels: list<number> = []
  var adds: list<number> = []
  var n = first
  while n <= len(d.lines) && IsChange(d, n)
    add(d.rows[n - 1].op == '-' ? dels : adds, n)
    n += 1
  endwhile
  var minus = d.rows[lnum - 1].op == '-'
  var mine = minus ? dels : adds
  var other = minus ? adds : dels
  var k = index(mine, lnum)
  return k < len(other) ? other[k] : 0
enddef

# The next row from lnum on in direction dir (1 or -1) for which Want is
# true, or 0.
export def NextRow(d: dict<any>, lnum: number, dir: number, Want: func): number
  var n = lnum + dir
  while n >= 1 && n <= len(d.lines)
    if Want(n)
      return n
    endif
    n += dir
  endwhile
  return 0
enddef

# The row of the line want (n12, o12 or 12, new side) of path, or 0.
# The place of every row of d by the side of the diff that the operations
# leave alone, as the TUI's: the work tree's new numbers, or HEAD's old
# numbers for the staged diff. A line without a number there takes that of
# the next line of its file that has one, or one past the last before it.
# 0 for rows that are not lines.
export def Places(d: dict<any>, staged: bool): list<number>
  var side = staged ? 'old' : 'new'
  var n = len(d.lines)
  var p = repeat([0], n)
  var next = 0
  var path = ''
  for i in range(n - 1, -1, -1)
    if d.paths[i] != path
      path = d.paths[i]
      next = 0
    endif
    if d.kinds[i] == 'line'
      if d.rows[i][side] != 0
        next = d.rows[i][side]
      endif
      p[i] = next
    endif
  endfor
  var last = 0
  path = ''
  for i in range(n)
    if d.paths[i] != path
      path = d.paths[i]
      last = 0
    endif
    if d.kinds[i] == 'line'
      if d.rows[i][side] != 0
        last = d.rows[i][side]
      elseif p[i] == 0
        p[i] = last + 1
      endif
    endif
  endfor
  return p
enddef

# The row of an Anchor's line in path's lines of d, 0 for none: the
# nearest with its kind and text (at its place or moved by an edit), else
# the nearest to its place. Between two as near the one after wins, as the
# cursor goes on after Space, then the one with the same text.
export def NearestRow(d: dict<any>, path: string, a: dict<any>, staged: bool): number
  var places = Places(d, staged)
  var best = 0
  var dist = -1
  var same = 0
  var same_dist = -1
  for i in range(len(d.lines))
    if d.paths[i] != path || d.kinds[i] != 'line'
      continue
    endif
    var r = d.rows[i]
    var k = 4 * (places[i] - a.place)
    k = (k < 0 ? 2 - k : k) + (r.text == a.text ? 0 : 1)
    if r.op == a.op && r.text == a.text && k <= 4 * 200 + 3
        && (same_dist < 0 || k < same_dist)
      same = i + 1
      same_dist = k
    endif
    if dist < 0 || k < dist
      best = i + 1
      dist = k
    endif
  endfor
  return same_dist >= 0 ? same : best
enddef

# The row of path's first changed line in d, else its first row.
export def FirstChange(d: dict<any>, path: string): number
  for i in range(len(d.lines))
    if d.paths[i] == path && d.kinds[i] == 'line' && d.rows[i].op != ' '
      return i + 1
    endif
  endfor
  return get(d.starts, path, 1)
enddef

export def RowOfLine(d: dict<any>, path: string, want: string): number
  var m = matchlist(want, '^\([no]\=\)\(\d\+\)$')
  if empty(m)
    return 0
  endif
  var side = m[1] == 'o' ? 'old' : 'new'
  var num = str2nr(m[2])
  for i in range(len(d.lines))
    if d.paths[i] == path && d.kinds[i] == 'line' && d.rows[i][side] == num
      return i + 1
    endif
  endfor
  return 0
enddef

# --- the series ----------------------------------------------------------

# The series from the answer to series: {base, commits: [{id, short,
# subject, label}], older}, newest first, older the commits under it that
# were asked for (below). The labels are HEAD, ~1, ~2 as in the TUI, on
# into older, and more is whether git may have more of them.
export def Series(a: dict<any>, below: number): dict<any>
  var s = {base: a.base, commits: [], older: [],
    more: below > 0 && len(get(a, 'older', [])) >= below}
  var k = 0
  for c in a.commits + get(a, 'older', [])
    add(k < len(a.commits) ? s.commits : s.older,
      extend(copy(c), {label: k == 0 ? 'HEAD' : '~' .. k}))
    k += 1
  endfor
  return s
enddef

# Every commit of the Series pane, those under the series too.
export def SeriesAll(s: dict<any>): list<dict<any>>
  return s.commits + s.older
enddef

# What each row of the Series pane is, as the TUI has them: '' the work
# tree, a commit's id, '-' the row where the series ends (-- up --) and
# '...' the row past which older commits load.
export def SeriesIds(s: dict<any>): list<string>
  var ids = [''] + mapnew(copy(s.commits), (_, c) => c.id)
  if s.base != '' || !empty(s.older)
    add(ids, '-')
  endif
  ids += mapnew(copy(s.older), (_, c) => c.id)
  if s.more || (empty(s.older) && s.base != '')
    add(ids, '...')
  endif
  return ids
enddef

# The rows of the Series pane: the work tree first, * on the one shown,
# + on the commits marked (marked, by id), ! on a commit of the series
# with something wrong in its trailers.
export def SeriesRows(s: dict<any>, shown: string,
    marked: dict<any> = {}): list<string>
  var by: dict<dict<any>> = {}
  for c in SeriesAll(s)
    by[c.id] = c
  endfor
  var rows: list<string> = []
  for id in SeriesIds(s)
    if id == ''
      add(rows, (shown == '' ? '* ' : '  ') .. ' work tree')
    elseif id == '-'
      add(rows, ' -- ' .. (s.base != '' ? s.base : 'series') .. ' --')
    elseif id == '...'
      add(rows, ' ...')
    else
      var c = by[id]
      add(rows, (c.id == shown ? '*' : ' ')
        .. (has_key(marked, c.id) ? '+' : has_key(c, 'trailers') ? '!' : ' ')
        .. printf('%-5s %s %s', c.label, c.short, c.subject))
    endif
  endfor
  return rows
enddef
