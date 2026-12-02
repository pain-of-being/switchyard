#!/usr/bin/env bash
# WSL adaptation of the supplied Cook launcher. See CHANGES.txt.

set -Eeuo pipefail

usage() {
    cat <<'EOF'
Usage: codex-claude-collab.sh [options]

Launch an interactive Codex + Claude collaboration session in tmux from the
current directory. Add Gemini with --with-gemini. Codex is the primary agent.

Options:
      -all, --all  start a new Codex + Claude + Gemini session (Flash High)
  -n, --name NAME  tmux session name (default: derived from directory + time)
  -d, --detach     create and initialize the session without attaching
      --current-thread
                    start collaborators for an already-running Codex thread;
                    open them in a visible terminal and return to Codex
      --with-gemini  add a Gemini collaborator using Antigravity CLI (agy)
      --gemini-model MODEL
                    select a Gemini model and enable --with-gemini
      --headless    do not open a terminal window in current-thread mode
      --dry-run    validate dependencies and print the launch plan only
  -h, --help       show this help

Environment:
  CODEX_BIN        Codex executable (default: resolved from PATH)
  CLAUDE_BIN       Claude executable (default: resolved from PATH)
  GEMINI_BIN       Antigravity CLI executable (default: agy from PATH)
  GEMINI_MODEL     Gemini model (default: gemini-3.8-flash-high with -all,
                   gemini-4-argon-high otherwise)
  COOK_TERMINAL_BIN
                   terminal emulator for current-thread mode (default:
                   Windows Terminal (wt.exe), gnome-terminal, x-terminal-emulator, or xterm)

Examples:
  cook -all
  cook --with-gemini
  cook --current-thread --with-gemini
  cook --with-gemini --dry-run

Run agy once to sign in before using --with-gemini. Use agy models to check
which model identifiers your account can access.
EOF
}

die() {
    printf 'codex-claude-collab: %s\n' "$*" >&2
    exit 1
}

session_name=''
detach=false
current_thread=false
headless=false
dry_run=false
with_gemini=false
all_agents=false
gemini_model=${GEMINI_MODEL:-}
gemini_settings='{"altScreenMode":"never","clearScrollbackOnResize":false}'

while (($# > 0)); do
    case "$1" in
        -all|--all)
            all_agents=true
            with_gemini=true
            shift
            ;;
        -n|--name)
            (($# >= 2)) && [[ -n "$2" && "$2" != -* ]] || die "$1 requires a value"
            session_name=$2
            shift 2
            ;;
        -d|--detach)
            detach=true
            shift
            ;;
        --current-thread)
            current_thread=true
            shift
            ;;
        --with-gemini)
            with_gemini=true
            shift
            ;;
        --gemini-model)
            (($# >= 2)) && [[ -n "$2" && "$2" != -* ]] || die "$1 requires a model identifier"
            gemini_model=$2
            with_gemini=true
            shift 2
            ;;
        --headless)
            headless=true
            shift
            ;;
        --dry-run)
            dry_run=true
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            die "unknown option: $1"
            ;;
    esac
done

$all_agents && $current_thread && die '-all starts a new Codex session and cannot be combined with --current-thread'
if [[ -z "$gemini_model" ]]; then
    if $all_agents; then
        gemini_model='gemini-3.8-flash-high'
    else
        gemini_model='gemini-4-argon-high'
    fi
fi

$headless && ! $current_thread && die '--headless requires --current-thread'

command -v tmux >/dev/null 2>&1 || die 'tmux is not installed'

claude_bin=${CLAUDE_BIN:-$(command -v claude || true)}
[[ -n "$claude_bin" && -x "$claude_bin" ]] || die 'claude was not found on PATH'

codex_bin=''
if ! $current_thread; then
    codex_bin=${CODEX_BIN:-$(command -v codex || true)}
    [[ -n "$codex_bin" && -x "$codex_bin" ]] || die 'codex was not found on PATH'
fi

gemini_bin=''
if $with_gemini; then
    gemini_bin=${GEMINI_BIN:-$(command -v agy || true)}
    [[ -n "$gemini_bin" && -x "$gemini_bin" ]] || \
        die 'Antigravity CLI (agy) was not found; install it from https://antigravity.google/docs/getting-started/ and run agy to sign in'
fi

terminal_bin=''
if $current_thread && ! $headless; then
    if [[ -n ${COOK_TERMINAL_BIN:-} ]]; then
        terminal_bin=$(command -v "$COOK_TERMINAL_BIN" || true)
    else
        for terminal_candidate in wt.exe gnome-terminal x-terminal-emulator xterm; do
            terminal_bin=$(command -v "$terminal_candidate" || true)
            [[ -n "$terminal_bin" ]] && break
        done
    fi
    [[ -n "$terminal_bin" && -x "$terminal_bin" ]] || \
        die 'no supported graphical terminal was found; use --headless to run detached'
    [[ $(basename "$terminal_bin") == wt.exe || -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]] || \
        die 'no graphical display is available; use --headless to run detached'
fi

start_dir=$(pwd -P)
if [[ -z "$session_name" ]]; then
    project_slug=$(basename "$start_dir" | LC_ALL=C tr -cs '[:alnum:]_-' '-' | sed 's/^-//; s/-$//')
    [[ -n "$project_slug" ]] || project_slug='workspace'
    session_name="codex-claude-${project_slug}-$(date +%Y%m%d-%H%M%S)-$$"
fi

[[ "$session_name" =~ ^[A-Za-z0-9_][A-Za-z0-9_-]*$ ]] || die 'session name must start with a letter, digit, or underscore and contain only letters, digits, underscores, and hyphens'

if $dry_run; then
    printf 'Working directory: %s\n' "$start_dir"
    printf 'tmux session:     %s\n' "$session_name"
    if $current_thread; then
        printf 'Codex command:    not started (the existing thread remains primary)\n'
    else
        printf 'Codex command:    %s --dangerously-bypass-approvals-and-sandbox --no-alt-screen <collaboration-prompt>\n' "$codex_bin"
    fi
    printf 'Claude command:   %s --dangerously-skip-permissions --name %s-claude <collaboration-prompt>\n' \
        "$claude_bin" "$session_name"
    if $with_gemini; then
        printf 'Gemini command:   %q --model %q --dangerously-skip-permissions --settings %q -i <collaboration-prompt>\n' \
            "$gemini_bin" "$gemini_model" "$gemini_settings"
        printf 'Gemini access:    checked against agy models on launch (not during dry run)\n'
    fi
    if $current_thread; then
        if $headless; then
            printf 'Terminal window:  not opened (--headless)\n'
        else
            printf 'Terminal window:  %s attached to the collaborator tmux session\n' "$terminal_bin"
        fi
    else
        printf 'Attach behavior:  %s\n' "$($detach && printf detached || printf interactive)"
    fi
    exit 0
fi

tmux has-session -t "$session_name" 2>/dev/null && \
    die "tmux session already exists: $session_name"

if $with_gemini; then
    if ! gemini_models=$("$gemini_bin" models); then
        die 'could not verify Gemini model access; run agy to sign in, then agy models. No collaboration session was started'
    fi
    gemini_model_available=false
    while read -r available_model _available_label; do
        available_model=${available_model%$'\r'}
        if [[ "$available_model" == "$gemini_model" ]]; then
            gemini_model_available=true
            break
        fi
    done <<< "$gemini_models"
    $gemini_model_available || \
        die "Gemini model '$gemini_model' is not available to the signed-in account. Check agy models and your account's model access. No collaboration session was started"
fi

created=false
cleanup_incomplete_session() {
    local status=$?
    if ((status != 0)) && $created && tmux has-session -t "$session_name" 2>/dev/null; then
        tmux kill-session -t "$session_name"
    fi
    exit "$status"
}
trap cleanup_incomplete_session EXIT

gemini_pane=''
gemini_peer_context=''
start_gemini_collaborator() {
    local anchor_pane=$1
    local primary_location=$2
    local gemini_prompt gemini_command

    gemini_pane=$(tmux split-window -h -P -F '#{pane_id}' -t "$anchor_pane" -c "$start_dir")
    tmux select-pane -t "$gemini_pane" -T "Gemini - $gemini_model"
    tmux select-layout -t "$session_name:collaboration" even-horizontal >/dev/null
    tmux set-option -t "$session_name" pane-border-status top >/dev/null
    tmux set-option -t "$session_name" pane-border-format \
        '#{?pane_active,#[bold]#[fg=colour39],#[fg=colour244]} #{pane_title} #[default]' >/dev/null

    gemini_peer_context="Gemini collaborator pane: $gemini_pane. Coordinate file ownership with Codex and Gemini before editing."
    read -r -d '' gemini_prompt <<EOF || true
You are the Gemini collaborator in a Cook development session, using $gemini_model.

Shared workspace: $start_dir
Your tmux pane: $gemini_pane
Primary coordinator: $primary_location
Claude collaborator pane: $claude_pane

Collaboration workflow:
- Codex owns task interpretation, coordination, integration, verification, and the final user response.
- Your primary role is independent analysis and review. Wait for a concrete, bounded assignment from Codex.
- Do not change files unless Codex explicitly assigns implementation work and coordinates file ownership first.
- All agents share the live worktree. Inspect its current state before assigned work and avoid overlapping edits.
- Never reset, discard, or overwrite existing work. Do not commit, push, delete, or perform other consequential actions without user authorization conveyed by Codex.
- Report findings with exact file paths, evidence, commands run, test results, and remaining uncertainty. Distinguish verified issues from suggestions.
- If the requested model is unavailable or you hit an authentication or quota limit, report it to Codex; do not silently switch models.
- Remain available for follow-up work. Codex sends text through tmux and reads your output with tmux capture-pane.

For this readiness check, do not inspect project files or run tools. Reply exactly COOK GEMINI READY, then wait for an assignment.
EOF

    printf -v gemini_command \
        'exec %q --model %q --dangerously-skip-permissions --settings %q -i %q' \
        "$gemini_bin" "$gemini_model" "$gemini_settings" "$gemini_prompt"
    tmux send-keys -t "$gemini_pane" -l "$gemini_command"
    tmux send-keys -t "$gemini_pane" Enter
}

tmux new-session -d -s "$session_name" -n collaboration -c "$start_dir"
created=true
tmux set-option -w -t "$session_name:collaboration" remain-on-exit on

if $current_thread; then
    claude_pane=$(tmux display-message -p -t "$session_name:collaboration.0" '#{pane_id}')
    tmux select-pane -t "$claude_pane" -T 'Claude - collaborator'
    if $with_gemini; then
        start_gemini_collaborator "$claude_pane" 'the existing Codex thread outside tmux'
    fi

    read -r -d '' claude_prompt <<EOF || true
You are the Claude Code collaborator for a Codex thread that is already running outside tmux.

Shared workspace: $start_dir
Your tmux pane: $claude_pane
$gemini_peer_context

Collaboration workflow:
- The existing Codex thread is the primary coordinator and owns the final answer to the user.
- Wait for a concrete, bounded assignment from Codex before changing files.
- When assigned work, inspect the live shared worktree first and state which files you intend to touch.
- Avoid editing files another agent is editing. If overlap is unavoidable, stop and coordinate before writing.
- Prefer independent analysis, implementation, testing, or review that Codex can integrate.
- Never reset, discard, or overwrite existing worktree changes. Do not commit or push unless Codex explicitly asks.
- Report findings with exact file paths, commands run, test results, and any remaining uncertainty.
- Keep your final response concise and remain available for follow-up work.

Codex will communicate by sending text to this pane and will read your response with tmux capture-pane. Reply exactly COOK COLLAB READY and then wait for an assignment.
EOF

    printf -v claude_command \
        'exec %q --dangerously-skip-permissions --name %q %q' \
        "$claude_bin" "${session_name}-claude" "$claude_prompt"

    tmux send-keys -t "$claude_pane" -l "$claude_command"
    tmux send-keys -t "$claude_pane" Enter

    if ! $headless; then
        terminal_title="Cook: $session_name"
        case $(basename "$terminal_bin") in
            wt.exe)
                [[ -n ${WSL_DISTRO_NAME:-} ]] || die 'Windows Terminal integration requires WSL'
                "$terminal_bin" -w 0 new-tab --title "$terminal_title" -- \
                    wsl.exe --distribution "$WSL_DISTRO_NAME" --exec \
                    tmux attach-session -t "$session_name" >/dev/null 2>&1
                ;;
            gnome-terminal)
                "$terminal_bin" --title="$terminal_title" -- \
                    tmux attach-session -t "$session_name" >/dev/null 2>&1
                ;;
            *)
                "$terminal_bin" -T "$terminal_title" -e \
                    tmux attach-session -t "$session_name" >/dev/null 2>&1 &
                ;;
        esac
    fi

    trap - EXIT

    printf 'Started current-thread collaboration %s in %s\n' "$session_name" "$start_dir"
    printf 'Startup is not readiness: verify a new reply from each agent.\n'
    printf 'From Windows PowerShell, replace tmux below with cook-tmux.\n'
    printf 'Claude pane: %s\n' "$claude_pane"
    if $with_gemini; then
        printf 'Gemini pane: %s (model: %s)\n' "$gemini_pane" "$gemini_model"
        printf 'Capture Gemini with: tmux capture-pane -p -J -t %q -S -200\n' "$gemini_pane"
        printf 'Send Gemini text with: tmux send-keys -t %q -l MESSAGE\n' "$gemini_pane"
        printf 'Submit Gemini text with: tmux send-keys -t %q Enter\n' "$gemini_pane"
    fi
    if $headless; then
        printf 'Visible terminal: not opened (--headless)\n'
    else
        printf 'Visible terminal: opened with %s\n' "$terminal_bin"
    fi
    printf 'Capture with: tmux capture-pane -p -J -t %q -S -200\n' "$claude_pane"
    printf 'Send text with: tmux send-keys -t %q -l MESSAGE\n' "$claude_pane"
    printf 'Submit with: tmux send-keys -t %q Enter\n' "$claude_pane"
    printf 'Attach with: tmux attach-session -t %q\n' "$session_name"
    exit 0
fi

codex_pane=$(tmux display-message -p -t "$session_name:collaboration.0" '#{pane_id}')
claude_pane=$(
    tmux split-window -h -P -F '#{pane_id}' -t "$codex_pane" -c "$start_dir"
)

tmux select-layout -t "$session_name:collaboration" even-horizontal >/dev/null
tmux select-pane -t "$codex_pane" -T 'Codex - primary'
tmux select-pane -t "$claude_pane" -T 'Claude - collaborator'
tmux set-option -t "$session_name" pane-border-status top >/dev/null
tmux set-option -t "$session_name" pane-border-format \
    '#{?pane_active,#[bold]#[fg=colour39],#[fg=colour244]} #{pane_title} #[default]' \
    >/dev/null

gemini_coordination=''
if $with_gemini; then
    start_gemini_collaborator "$claude_pane" "Codex in pane $codex_pane"
    read -r -d '' gemini_coordination <<EOF || true
Gemini collaborator pane: $gemini_pane (model: $gemini_model)
Use Gemini primarily for independent analysis and review; assign implementation only with explicit file ownership.
Send Gemini a bounded task with these separate commands:
   tmux send-keys -t '$gemini_pane' -l 'YOUR MESSAGE'
   tmux send-keys -t '$gemini_pane' Enter
Read its output with:
   tmux capture-pane -p -J -t '$gemini_pane' -S -200
Verify that Gemini replies COOK GEMINI READY before assigning work. If it needs sign-in, lacks model access, or hits a quota limit, report that limitation instead of claiming it is ready.
EOF
fi

read -r -d '' claude_prompt <<EOF || true
You are the Claude Code collaborator in an interactive development session.

Shared workspace: $start_dir
Your tmux pane: $claude_pane
Primary Codex pane: $codex_pane
$gemini_peer_context

Collaboration workflow:
- Codex is the primary coordinator and owns the final answer to the user.
- Wait for a concrete, bounded assignment from Codex before changing files.
- When assigned work, inspect the live shared worktree first and state which files you intend to touch.
- Avoid editing files another agent is editing. If overlap is unavoidable, stop and coordinate before writing.
- Prefer independent analysis, implementation, testing, or review that Codex can integrate.
- Never reset, discard, or overwrite existing worktree changes. Do not commit or push unless Codex explicitly asks.
- Report findings with exact file paths, commands run, test results, and any remaining uncertainty.
- Keep your final response concise and remain available for follow-up work.

Codex will communicate by sending text to this pane and will read your response with tmux capture-pane. Reply exactly COOK CLAUDE READY $session_name, identify yourself as the Claude collaborator, and then wait for an assignment.
EOF

read -r -d '' codex_prompt <<EOF || true
You are the primary Codex agent in an interactive development session.

Shared workspace: $start_dir
Your tmux pane: $codex_pane
Claude collaborator pane: $claude_pane
$gemini_coordination

Use this collaboration workflow for user tasks:
1. Own task interpretation, coordination, integration, verification, and the final user response.
2. Before delegating, inspect enough context to give each collaborator a concrete, bounded, independently useful subtask.
3. Send Claude a message literally, then press Enter separately:
   tmux send-keys -t '$claude_pane' -l 'YOUR MESSAGE'
   tmux send-keys -t '$claude_pane' Enter
4. Read Claude's current output with:
   tmux capture-pane -p -J -t '$claude_pane' -S -200
5. Wait for collaborators to finish before relying on their conclusions. Review their work yourself; do not accept it blindly.
6. Coordinate file ownership before parallel edits. All agents share the same live worktree, so preserve user changes and avoid overlapping writes.
7. Use collaborators for planning, independent review, bounded implementation, or testing when that materially improves the result. Do not delegate trivial work merely to use another agent.
8. Do not commit, push, delete, or perform other consequential actions unless the user's request authorizes them.
9. Keep the user informed during longer work and return a self-contained final answer.

Start by reading Claude pane $claude_pane before sending any input. Do not send greetings or tasks into login, trust, onboarding, permission, or quota screens. Wait for an actual assistant reply saying COOK CLAUDE READY $session_name; an echoed prompt is not a reply. If setup is incomplete or the pane exited, report that and wait. Once Claude has actually replied ready, greet it, ask it to confirm readiness again, and read the new response. Check every enabled collaborator's readiness before reporting session status to the user. Do not begin unrelated repository work until the user supplies a task.
EOF

printf -v claude_command \
    'exec %q --dangerously-skip-permissions --name %q %q' \
    "$claude_bin" "${session_name}-claude" "$claude_prompt"
printf -v codex_command \
    'exec %q --dangerously-bypass-approvals-and-sandbox --no-alt-screen %q' \
    "$codex_bin" "$codex_prompt"

tmux send-keys -t "$claude_pane" -l "$claude_command"
tmux send-keys -t "$claude_pane" Enter
tmux send-keys -t "$codex_pane" -l "$codex_command"
tmux send-keys -t "$codex_pane" Enter
tmux select-pane -t "$codex_pane"

trap - EXIT

if $detach; then
    printf 'Started %s in %s\n' "$session_name" "$start_dir"
    printf 'Startup is not readiness: verify a new reply from each agent.\n'
    printf 'Attach with: tmux attach-session -t %q\n' "$session_name"
    exit 0
fi

if [[ -n ${TMUX:-} ]]; then
    exec tmux switch-client -t "$session_name"
fi
exec tmux attach-session -t "$session_name"
