vim9script
# The Series pane of the carve view.
if exists('b:current_syntax')
  finish
endif
syntax match carveShown /^\* .*/
syntax match carveLabel /^  \zs\(HEAD\|\~\d\+\)/
highlight default carveShown cterm=bold gui=bold
highlight default carveLabel ctermfg=3 guifg=#9a6700
b:current_syntax = 'carveseries'
