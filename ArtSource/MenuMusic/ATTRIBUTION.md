# Menu music attribution

## Local playtest playlist

The local playtest uses four Cymora-LoudMusic compilations. The 34 songs are split and level-matched from those recordings. The cut list includes the original filenames and the uploader’s links. [Sources and cut times](CuratedPlaylist.json)

## Bundled fallback score

Both songs are by **Alexander Nakarada** (<https://creatorchords.com>), used from his free downloads under
**Creative Commons Attribution 4.0 International (CC BY 4.0)**, <https://creativecommons.org/licenses/by/4.0/>. Attribution is required, and the license
also requires saying that the music was changed. Exact download URLs, sizes and hashes are in `Sources.json`.

### Credit to show (credits screen, store page, anywhere the game is described)

The artist's own wording for more than one song:

    Music by Alexander Nakarada: "Metal Interlude" and "The Collapse"
    https://creatorchords.com
    Licensed under Creative Commons Attribution 4.0 International (CC BY 4.0)
    https://creativecommons.org/licenses/by/4.0/
    Edited for the game: trimmed, level-adjusted and joined into one looping programme.

Per song, if a list is wanted (his format, one song each):

    Music: Metal Interlude by Alexander Nakarada https://creatorchords.com
    Licensed under Creative Commons Attribution 4.0 International (CC BY 4.0)
    https://creativecommons.org/licenses/by/4.0/

    Music: The Collapse by Alexander Nakarada https://creatorchords.com
    Licensed under Creative Commons Attribution 4.0 International (CC BY 4.0)
    https://creativecommons.org/licenses/by/4.0/

## What was changed

`prep_hangar_score.sh` trims each song to its music (about 0.4 s of leading silence and the silent end of each file are removed), applies one
common gain of -4 dB, joins Metal Interlude and The Collapse into one 5:40 programme and converts it to 48 kHz stereo PCM16. No sound is added,
nothing is mixed over the songs, and no equalisation or compression is applied. The listening MP3 carries this credit in its ID3 comment.

The artist does not endorse this game or the edit. The artist's licensing page (<https://creatorchords.com/licensing-info/>) states that the free
version needs this attribution and that a purchased license removes the requirement; none was bought.
