#!/usr/bin/env bash
set -Eeuo pipefail
trap 'printf "Setup stopped at line %s. Fix the reported error and rerun this script.\n" "$LINENO" >&2' ERR

skip_system=false
with_gemini=false
while (($# > 0)); do
  case "$1" in
    --skip-system-packages) skip_system=true ;;
    --with-gemini) with_gemini=true ;;
    *) printf 'Unknown setup option: %s\n' "$1" >&2; exit 1 ;;
  esac
  shift
done

[[ -n ${WSL_DISTRO_NAME:-} ]] || { printf 'Run this inside WSL Ubuntu.\n' >&2; exit 1; }
(( EUID != 0 )) || { printf 'Finish Ubuntu first-run setup and run this as your normal Linux user, not root.\n' >&2; exit 1; }
package_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
cache_dir="$HOME/.cache/cook-setup"
install_dir="$HOME/.local/share/cook"
mkdir -p "$cache_dir" "$install_dir" "$HOME/.local/bin" "$HOME/.config/cook" "$HOME/src"
export PATH="$HOME/.local/bin:$PATH"

printf '\nInstalling Ubuntu development tools (sudo may ask for your Ubuntu password)...\n'
if $skip_system; then
  printf 'System packages were installed separately by the Windows setup.\n'
else
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build gdb pkg-config \
  git git-lfs curl wget ca-certificates gnupg unzip zip jq ripgrep fd-find fzf \
  bat tmux bash-completion python3 python3-venv python3-pip shellcheck xdg-utils nano
fi

if ! git config --global --get core.autocrlf >/dev/null; then git config --global core.autocrlf input; fi
if ! git config --global --get init.defaultBranch >/dev/null; then git config --global init.defaultBranch main; fi
git lfs install --skip-repo
[[ -e "$HOME/.local/bin/fd" ]] || ln -s /usr/bin/fdfind "$HOME/.local/bin/fd"
[[ -e "$HOME/.local/bin/bat" ]] || ln -s /usr/bin/batcat "$HOME/.local/bin/bat"

printf '\nInstalling Node LTS with nvm...\n'
export NVM_DIR="$HOME/.nvm"
if [[ ! -s "$NVM_DIR/nvm.sh" ]]; then
  curl -fL --retry 3 https://raw.githubusercontent.com/nvm-sh/nvm/v0.41.0/install.sh -o "$cache_dir/install-nvm.sh"
  PROFILE=/dev/null bash "$cache_dir/install-nvm.sh"
fi
set +u
# shellcheck disable=SC1091
. "$NVM_DIR/nvm.sh"
nvm install --lts
nvm alias default 'lts/*'
set -u

printf '\nInstalling the Linux provider CLIs and uv...\n'
npm install --global @openai/codex
if ! command -v claude >/dev/null; then
  curl -fL --retry 3 https://claude.ai/install.sh -o "$cache_dir/install-claude.sh"
  bash "$cache_dir/install-claude.sh" stable
fi
if $with_gemini && ! command -v agy >/dev/null; then
  curl -fL --retry 3 https://antigravity.google/cli/install.sh -o "$cache_dir/install-agy.sh"
  bash "$cache_dir/install-agy.sh"
fi
if ! command -v uv >/dev/null; then
  curl -fL --retry 3 https://astral.sh/uv/install.sh -o "$cache_dir/install-uv.sh"
  UV_NO_MODIFY_PATH=1 sh "$cache_dir/install-uv.sh"
fi
hash -r

install -m 0755 "$package_dir/codex-claude-collab-wsl.sh" "$install_dir/codex-claude-collab.sh"
install -m 0755 "$package_dir/cook" "$HOME/.local/bin/cook"
install -m 0755 "$package_dir/cook-doctor" "$HOME/.local/bin/cook-doctor"
install -m 0644 "$package_dir/shell.bash" "$HOME/.config/cook/shell.bash"
install -m 0644 "$package_dir/tmux.conf" "$HOME/.config/cook/tmux.conf"

: > "$cache_dir/provider-env.new"
provider_tools=(codex claude)
$with_gemini && provider_tools+=(agy)
for tool in "${provider_tools[@]}"; do
  resolved=$(command -v "$tool")
  [[ "$resolved" != /mnt/* ]] || { printf 'Expected a Linux %s executable, got %s\n' "$tool" "$resolved" >&2; exit 1; }
  env_name="${tool^^}_BIN"
  [[ "$tool" != agy ]] || env_name=GEMINI_BIN
  printf -v setting 'export %s=${%s:-%q}\n' "$env_name" "$env_name" "$resolved"
  printf '%s' "$setting" >> "$cache_dir/provider-env.new"
done
install -m 0600 "$cache_dir/provider-env.new" "$HOME/.config/cook/env.sh"
rm -- "$cache_dir/provider-env.new"

if ! grep -Fq '# Cook Ubuntu development setup' "$HOME/.bashrc"; then
  cat >> "$HOME/.bashrc" <<'EOF'

# Cook Ubuntu development setup
[ -f "$HOME/.config/cook/shell.bash" ] && . "$HOME/.config/cook/shell.bash"
EOF
fi
if ! grep -Fq '.config/cook/tmux.conf' "$HOME/.tmux.conf" 2>/dev/null; then
  printf '\nsource-file ~/.config/cook/tmux.conf\n' >> "$HOME/.tmux.conf"
fi

bash -n "$install_dir/codex-claude-collab.sh"
codex --dangerously-bypass-approvals-and-sandbox --help >/dev/null
claude --help > "$cache_dir/claude-help.txt"
grep -q -- '--dangerously-skip-permissions' "$cache_dir/claude-help.txt"
if $with_gemini; then
  agy --help > "$cache_dir/agy-help.txt" 2>&1
  for flag in --model --settings --dangerously-skip-permissions; do
    grep -q -- "$flag" "$cache_dir/agy-help.txt" || { printf 'Installed agy is missing %s; check compatibility.\n' "$flag" >&2; exit 1; }
  done
fi
"$HOME/.local/bin/cook" --dry-run
$with_gemini && "$HOME/.local/bin/cook" -all --dry-run
"$HOME/.local/bin/cook" --current-thread --headless --dry-run
printf '\nSetup installed. Open a new Ubuntu terminal, then sign in separately:\n  codex login\n  claude auth login\n\nRun cook-doctor, then cook from your project directory.\n'
$with_gemini && printf 'Gemini is enabled for optional launches; run agy to sign in.\n'
printf 'Provider sign-ins and real collaborative operation have NOT been verified by this installer.\n'
