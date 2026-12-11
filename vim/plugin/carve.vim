vim9script
# git carve in Vim: :Carve opens the view of the repository of the current
# file (or the current directory) in a tab of its own. The work is done by
# git-carve-serve, one per repository (see :help carve).

if exists('g:loaded_carve')
  finish
endif
g:loaded_carve = 1

import autoload 'carve/view.vim'
import autoload 'carve/actions.vim'

def Dir(): string
  var f = expand('%:p')
  return f != '' && f !~ '^carve://' ? fnamemodify(f, ':h') : getcwd()
enddef

def Open()
  view.Open(Dir())
  actions.Leftovers()
enddef

command! -nargs=0 Carve Open()
