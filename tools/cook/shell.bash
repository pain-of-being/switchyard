# Familiar Bash defaults, scoped to this user's Ubuntu shell.
export PATH="$HOME/.local/bin:$PATH"
export EDITOR='nano'
export VISUAL='code --wait'
export HISTCONTROL=ignoreboth:erasedups
export HISTSIZE=50000
export HISTFILESIZE=100000
shopt -s histappend checkwinsize
alias ll='ls -alF --color=auto'
alias la='ls -A --color=auto'
alias ..='cd ..'
alias ...='cd ../..'
alias croot='cd "$HOME/src"'
alias open='explorer.exe'
mkcd() { mkdir -p -- "$1" && cd -- "$1"; }
export NVM_DIR="$HOME/.nvm"
[ -s "$NVM_DIR/nvm.sh" ] && . "$NVM_DIR/nvm.sh"
[ -s "$NVM_DIR/bash_completion" ] && . "$NVM_DIR/bash_completion"
[ -f /usr/share/doc/fzf/examples/key-bindings.bash ] && . /usr/share/doc/fzf/examples/key-bindings.bash
[ -f /usr/share/doc/fzf/examples/completion.bash ] && . /usr/share/doc/fzf/examples/completion.bash
[ -f "$HOME/.config/cook/env.sh" ] && . "$HOME/.config/cook/env.sh"
