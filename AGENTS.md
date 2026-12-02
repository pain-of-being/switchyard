# Switchyard development

## Everyday changes

Keep the edit-to-play loop short. Make the change, try the affected behavior, and get it back into the pilot's hands.

- Use the smallest check that can catch a likely mistake. A documentation edit can end with a reread. For a cockpit change, an incremental build and one look from the pilot seat will usually do.
- Add or run focused tests when they earn their keep. Good cases include a recurring bug, a change to saved loadouts, or a damage calculation that is hard to judge by eye.
- Rebuild, verify and publish the Windows playtest when adding or updating playable content or gameplay so the Steam shortcut opens the new build. Documentation and work-in-progress art studies can use focused checks.
- Use hashes, evidence bundles and broad regression suites when a specific release or debugging problem calls for them.
- When a collaborator is available, hand off long builds, release packaging or independent bug reproduction. Give them a clear scope and continue feature work. Wait when the next change actually depends on their result.
- Keep status updates short. Say what changed, what you tried, and whether anything affects the player's next run.

## Pilot gunnery

Use Elite aim for every pilot in new gameplay, training, and evaluation scenarios, including teachers, opponents, and control arms. Use an Elite-enabled simulator for new experiments. Label archived results with their original aim profile.

## Launching Windows playtests

On this Windows development machine, a local helper adds exact-path firewall
exceptions for new MechPrototype builds. File discovery is asynchronous, so launching
an executable immediately after extraction or copying can still open a firewall prompt.

Keep one player launcher, `Launch-Playtest.cmd`. Always point player shortcuts and handoffs to it. Publish playable updates under `Artifacts/Switchyard-*/Windows` before announcing their availability. The publisher and launcher retire older entry points and carry forward the pilot settings on this machine. Keep isolated checks under `Saved` or Temp and retire their launchers after the build is promoted.

For private checks of an unpublished package, use `Scripts/Launch-Playtest.ps1 -ExecutablePath <path>`.
It accepts `-ArgumentLine`, `-Wait`, `-PassThru`, and `-Hidden` for automated checks.
For an existing custom launch command, first run
`Scripts/Wait-GameFirewall.ps1 -ExecutablePath <path>` and let errors stop the launch.
Apply this check after the final copy/extraction, against the executable path that
will actually run. `Scripts/Windows.ps1 Package` already performs this check.

The local helper covers the main checkout and this user's temporary `sy-*` agent
build folders. Every packaged launch must wait for the final runtime path, including
temporary staging, review, red-test and final-copy directories. The check reads
firewall state without elevation; an unregistered build location is an error when
the helper is installed. Do not catch that error and continue launching, replace
the check with a fixed sleep, or disable global firewall notifications.
