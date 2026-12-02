# Cook for Windows + WSL

Cook coordinates Codex and Claude in Ubuntu tmux panes. This package adapts the
supplied Linux launcher to Windows/WSL; it is not a native Windows terminal broker.

## Requirements and setup

Use WSL2 with an initialized Ubuntu user, Windows Terminal, and PowerShell 7.3+
for the Windows wrappers. The default distro name is `Ubuntu-24.04`; override it
with `COOK_WSL_DISTRO` when needed.

From an ordinary Ubuntu shell in this repository:

```bash
bash tools/cook/setup-ubuntu.sh
codex login
claude auth login
cook-doctor
```

The installer changes the user's Linux development environment: it installs apt
packages and CLI tools, and adds shell/tmux configuration. It downloads provider
installers and Node LTS. Provider versions are not pinned. `--skip-system-packages`
assumes those packages have already been installed. `--with-gemini` additionally
installs the optional Gemini provider; it is not needed for the default workflow.

`cook-setup.ps1` wraps Ubuntu setup and can update an existing Windows Terminal
profile selection. Its Ubuntu profile GUID comes from the owner's configured
workstation; on another machine use the direct Bash installer and select that
machine's Ubuntu Terminal profile manually. The earlier Windows workstation
installation and profile creation are not reproduced by this package.

The PowerShell entry points can be invoked directly from this repository or copied
together to a directory on the user's PATH. `cook-setup.ps1` expects its companion
`setup-ubuntu.sh` beside it or in its parent directory. `cook.ps1` and `cook-tmux.ps1`
call the tools already installed inside Ubuntu.

## Usage

From a project directory inside Ubuntu:

```bash
cook
cook --detach
cook --current-thread
cook --current-thread --headless
cook-doctor
```

From PowerShell in a project directory, invoke `cook.ps1` by its installed or full
repository path. The current project directory is forwarded into WSL. Use
`cook-tmux.ps1` in place of tmux for capture/send/attach operations from Windows.

`--current-thread` starts the collaborator for an existing coordinator chat; it
does not launch another primary Codex or transfer desktop UI tools into the CLI.
The coordinator uses the pane information printed by the launcher.

- Windows Terminal paste: Ctrl+Shift+V.
- tmux detach: Ctrl+B, then D.
- Reattach: `tmux attach-session -t SESSION`.
- Stop a specific session: `tmux kill-session -t SESSION`.
- Read output: `tmux capture-pane -p -J -t PANE -S -200`.
- Send literal text with `tmux send-keys -t PANE -l -- 'message'`, then submit with
  a separate `tmux send-keys -t PANE Enter`.

## Behavior

This launcher preserves the owner's explicitly selected unrestricted provider
flags. Starting the process is not proof of readiness: the coordinator waits for
an actual collaborator reply before sending work. Folder trust and first-run
provider screens may still require interaction. Provider credentials remain local.

The adaptation validates session names, supports Windows Terminal for visible
current-chat sessions, joins wrapped output during capture, normalizes model-ID
line endings, and preserves explicit provider executable overrides. Optional
Gemini model defaults are inherited from the handoff and have not been validated
against the owner's account.

## Checks

From the repository root on Windows, with Node and PowerShell 7.3+ available:

```powershell
node tests/cook/test-cook.mjs
pwsh -NoProfile -File tests/cook/test-windows-wrappers.ps1
```

These use stub providers and a mocked WSL boundary. They do not make model calls.
For actual WSL tmux transport, run from this Windows-hosted checkout inside Ubuntu:

```bash
mkdir -p work
python3 tests/cook/validate-live-transport.py work/validation-live-transport.json
```

That check creates temporary sessions with stub providers and closes only those
sessions. It covers Linux and Windows-mounted paths, 13 KB literal messages,
separate submission, capture, resize, and simultaneous session isolation. It does
not prove provider authentication. All generated reports/workspaces stay under
ignored `work/` or the Linux user's validation cache.
