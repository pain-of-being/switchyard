# Ella cockpit voice pack

The 122 individual Ella recordings in `Waves/` and their imported SoundWave assets
in `Content/LocalPlaytests/BettyElla/` are versioned with Git LFS. Run `git lfs pull`
after checking out the branch. The imported assets are ready for the editor and
their directory is included in packaged builds by `Config/DefaultGame.ini`.

`Ella.json` maps each recording to its Betty event ID. The replacement text was
adapted from event labels; it is not a verified transcript of the original game.
These are generated Ella recordings, not extracted MWO audio.

To rebuild the Unreal assets, run `Scripts/ImportBettyElla.py` as an Unreal Python
commandlet with the project's pinned engine. It reads the tracked WAVs and checks
all 122 clips before importing. `-BettyActiveCuesOnly` imports only the eight
currently connected voice cues.

The connected events cover target acquisition, heat critical, override engaged,
systems offline, reactor online, and Gauss ammo low/empty. The other 114 assets
are available for future triggers; a deployment startup sequence is not yet wired.

Standard uses Ella when installed. Selecting Donald Trump gives that pack's
recordings priority, falling back to Standard only for missing cues. Settings
previews follow the pending selection before Apply.
