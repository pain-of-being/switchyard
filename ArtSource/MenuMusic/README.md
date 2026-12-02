# Menu music

## Local playtest playlist

The private playtest uses the four Cymora-LoudMusic compilations in `Saved/MenuMusic/Candidates/curated_list/`. The editable cut list records each source filename, song start and end, and the evidence for each cut. IDs use the compilation volume and the song’s position in that file. [Cut list](CuratedPlaylist.json)

Volumes 2, 15, 17 and 18 contribute 10, 8, 11 and 5 songs respectively, totaling 2 h 19 min 28 s. To review a cut by ear, use the short clips in `Saved/MenuMusic/Curated/QA/`. They include the 30 joins inside the compilations and 12 breaks preserved within songs.

Run the preparation script from the project root with NumPy, SciPy and FFmpeg available. It renders a separate 48 kHz stereo WAV for each entry in `Saved/MenuMusic/Curated/Waves/`. Each song receives a constant gain so its dynamics carry through into the game. [Preparation script](prep_curated_playlist.py)

Use the project’s Win64 Editor build to run `Scripts/ImportMenuMusic.py` with `-CuratedMenuMusic`. The importer saves the songs and `DA_MenuPlaylist` under `/Game/LocalPlaytests/MenuMusic`. The game selects one song and loops it through the hangar and matches. The original recordings, rendered audio and these local UE assets stay in the project’s private playtest directories.

## Bundled hangar score

One looping 5:40 two-song background programme from Alexander Nakarada's **Metal Interlude** and **The Collapse** (CC BY 4.0, credit text in
`ATTRIBUTION.md`). The songs are used as the artist wrote them: trimmed, one gain, joined. Nothing is added.

| Path | What |
|---|---|
| `Source/Metal_Interlude.mp3`, `Source/The_Collapse.mp3` | the compressed originals from the artist's free downloads (320 kb/s, 44.1 kHz stereo) |
| `Sources.json`, `Sources.sha256` | page and download URLs, retrieval time, sizes, sha256, MP3 tags |
| `ATTRIBUTION.md` | the credit to show, the license, and what was changed |
| `prep_hangar_score.sh` | the whole render, ffmpeg only (about 7 s) |
| `Saved/MenuMusic/Render/HangarScore.wav` | **the programme: 340.000 s, 48 kHz, stereo, PCM16, 65,280,044 bytes** |
| `Saved/MenuMusic/Render/HangarScore-Listen.mp3` | listening copy, 128 kb/s, 5.4 MB, with the credit in its tags |
| `Saved/MenuMusic/Render/Measurements.txt` | what the script measured on the render, and the output sha256 |

```
ArtSource/MenuMusic/prep_hangar_score.sh                       # ffmpeg on PATH (or FFMPEG=/path/to/ffmpeg)
OUT=/other/dir GAIN_DB=-4.0 ArtSource/MenuMusic/prep_hangar_score.sh
```
It downloads an original only if it is missing, checks both against `Sources.sha256`, and re-renders byte-identically (ffmpeg n9.0.2, soxr
resampler): WAV sha256 `0081a40a374172af50a6f97224be95f96c472cb1892ea1cc4e96d74e7d97d965`.

## The programme

| Time | Content |
|---|---|
| 0:00.000 | Metal Interlude opens: 0.16 s of room, then its real first hit, so the first play has the song's own intro |
| 2:30.2 | its last chord ends and rings out |
| 2:32.000 | The Collapse starts, first hit at 2:32.15, about 1.9 s after Metal Interlude's last chord |
| 5:38.2 | its last chord ends and rings out |
| 5:40.000 | the file ends inside the tail, below -60 dBFS; the loop wraps to Metal Interlude's 0.16 s of room and first hit, about 2.0 s after The Collapse's last chord |

Both ends are the songs' own reverb tails, so there is no fade across a chord and no abrupt cut: the join and the wrap are the same kind of
transition, each about 2 s from last chord to next hit. At both, the level in the last 0.1 s before the hit is -67 and -68.5 dBFS. The wrap is
sample-exact (last and first samples are 0 and 0; the join steps 7 LSB across a smooth ramp). To tighten the pauses, shorten `M_LEN`/`C_LEN` in
the script's cut-point block (each second removed from a tail shortens the loop by a second).

## Levels

One gain (-4.0 dB) for both songs: their loud passages and openings are already within about 1 dB of each other (the finales are equal).

| Measure | Value |
|---|---|
| Integrated loudness (BS.1770 / EBU R128) | **-17.0 LUFS** (target -16 to -18); loudness range 6.5 LU |
| Sample peak / true peak | **-4.0 dBFS / -4.0 dBTP**; no sample at full scale; DC under 3e-6 |
| Short-term (3 s) median, Metal Interlude intro / finale | -22.1 / -15.0 LUFS |
| Short-term (3 s) median, The Collapse intro / finale / body | -21.0 / -15.0 / -16.5 LUFS |
| Loudest momentary (400 ms) | -12.3 LUFS (Metal Interlude, 1:45), -13.3 LUFS (The Collapse, 5:36) |

Metal Interlude is a quiet "interlude" for its first 1:40 before it builds, so the programme's loudness range is the music's own. There is 4 dB
of headroom plus the -17 LUFS level, leaving room to run the menu volume well down.

## Checks run on the render (offline, beyond the script)

* Format: RIFF/WAVE with only `fmt ` (PCM, 2 ch, 48 kHz, 16-bit) and `data` chunks; 16,320,000 frames exactly.
* Null test: each song decoded independently, scaled by -4 dB and subtracted from the render: residual -96.3 dBFS RMS (the 16-bit dither
  floor), placement sample-exact. So nothing was added and nothing was moved.
* Seams: last and first samples 0/0 at the wrap; no step larger than 7 LSB at the join; the largest steps in the file (about 0.47 of full scale,
  at 1:48 and 2:21) are music in the originals and null with them.
* The MP3 decodes to 5:40.00 with its tags.
* Two renders are byte-identical.

## Notes for the importer

Import `HangarScore.wav` as one looping sound wave; looping it sample-exactly gives the wrap described above. 48 kHz and PCM16 need no conversion.
If the importer wants metadata or a start offset: there is none, the first sample is the start of the programme.
