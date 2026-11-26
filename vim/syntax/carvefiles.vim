vim9script
# The Files list of the carve view.
if exists('b:current_syntax')
  finish
endif
syntax match carveSection /^\a.* (\d\+)$/
syntax match carveStatus /^  \zs\S\ze /
highlight default carveSection cterm=bold gui=bold
highlight default carveStatus ctermfg=3 guifg=#9a6700
b:current_syntax = 'carvefiles'
