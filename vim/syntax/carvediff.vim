vim9script
# The diff pane of the carve view. The rows of lines get their patterns
# from the pane (pane.vim), since the width of their numbers varies.
if exists('b:current_syntax')
  finish
endif
syntax match carveHunk /^@@ .*/
syntax match carveFile /^[A-Z?] .*  +\d\+ -\d\+$/
syntax match carveNote /^# .*/
syntax match carveNote /^(no .*)$/
# a conflicted file as the TUI shows it: ours red, theirs green
syntax match carveHunk /^conflict \d\+ of \d\+, line .*/
syntax match carveDel /^< .*/
syntax match carveAdd /^> .*/
syntax match carveNote /^| .*/
syntax match carveNote /^(unmerged.*)$/
syntax match carveNote /^\(new file\|deleted file\|old mode\|new mode\|similarity\|rename \|copy \|Binary \).*/
# green and red text as in the TUI, a colour scheme or vimrc can change them
highlight default carveAdd ctermfg=2 guifg=#2da44e
highlight default carveDel ctermfg=1 guifg=#cf222e
highlight default link carveNumbers LineNr
highlight default carveHunk ctermfg=6 guifg=#0969da
highlight default carveFile cterm=bold,underline gui=bold,underline
highlight default link carveNote LineNr
highlight default carveMark ctermfg=0 ctermbg=3 guifg=#000000 guibg=#d4a72c
highlight default link carveEdge NonText
b:current_syntax = 'carvediff'
