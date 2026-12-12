# Use a predictable prompt without zsh's interactive line editor.
unsetopt zle chase_links
unset HISTFILE
PS1='pty-test> '
