#!/usr/bin/env bash
# Hangar score: Alexander Nakarada's "Metal Interlude" then "The Collapse" (CC BY 4.0, see ATTRIBUTION.md) as one looping
# 5:40.000 programme. ffmpeg does all of it: trim to the music, one common gain, join, 48 kHz stereo PCM16. Nothing is added.
#
#   ArtSource/MenuMusic/prep_hangar_score.sh
#   OUT=/some/dir FFMPEG=/path/to/ffmpeg GAIN_DB=-4.0 ArtSource/MenuMusic/prep_hangar_score.sh
# Writes HangarScore.wav, HangarScore-Listen.mp3 and Measurements.txt into Saved/MenuMusic/Render (or $OUT).
# ffmpeg: on PATH, or set FFMPEG; if you only have Python, `uv run --with imageio-ffmpeg python -c "import imageio_ffmpeg as i;print(i.get_ffmpeg_exe())"`.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${OUT:-$HERE/../../Saved/MenuMusic/Render}"
FFMPEG="${FFMPEG:-$(command -v ffmpeg || true)}"
[ -x "$FFMPEG" ] || { echo "ffmpeg not found: put it on PATH or set FFMPEG=/path/to/ffmpeg" >&2; exit 1; }

# One gain for both songs. Their loud passages and their openings are already within 0.1 dB of each other, so this keeps the
# ends level-matched and puts the whole programme at about -17 LUFS integrated (see Measurements.txt).
GAIN_DB="${GAIN_DB:--4.0}"

# Cut points are seconds from each decoded file's first sample. Each song opens after ~0.4 s of silence and ends on its own
# reverb tail, which is inaudible (-60 dB) well before the file ends.
#   Metal Interlude  first hit 0.64 s; last chord stops 150.6 s; tail is at -65 dB by 152.35 s.   Keep 0.480 .. 152.480 (152.000 s)
#   The Collapse     first hit 0.60 s; last chord stops 186.6 s; tail is at -61 dB by 188.45 s.   Keep 0.450 .. 188.450 (188.000 s)
# Each song gets 0.15 s of room before its first hit and 0.3 s of fade on a tail already at -60 dB, so the join and the wrap
# (Collapse back to Metal Interlude) both leave about 2.0 s between the last chord and the next first hit.
M_IN=0.480 M_LEN=152.000
C_IN=0.450 C_LEN=188.000
FADE=0.300

# Compressed originals, from the artist's free-download links (details in Sources.json). Fetched only if absent.
SRC="$HERE/Source"
mkdir -p "$SRC"
fetch() { [ -f "$SRC/$1" ] || curl -fL --retry 3 -o "$SRC/$1" "$2"; }
fetch Metal_Interlude.mp3 https://d19p7hqu4j8vx0.cloudfront.net/media/media/data/mp3s/Metal_Interlude.mp3
fetch The_Collapse.mp3 https://d19p7hqu4j8vx0.cloudfront.net/media/media/The_Collapse.mp3
(cd "$SRC" && sha256sum -c ../Sources.sha256)

mkdir -p "$OUT"
WAV="$OUT/HangarScore.wav"
MP3="$OUT/HangarScore-Listen.mp3"

# 44.1 kHz MP3 -> 48 kHz (soxr), count from the first decoded sample, keep the music, fade the tail's last 0.3 s, join, gain,
# then dither once to 16 bits. -bitexact keeps the file free of encoder tags and identical on every run.
song() { # input index, in-point, length, label
  echo "[$1:a]aformat=sample_fmts=fltp:channel_layouts=stereo,asetpts=PTS-STARTPTS,aresample=48000:resampler=soxr:precision=28,\
atrim=start=$2:duration=$3,asetpts=PTS-STARTPTS,afade=t=out:st=$(awk "BEGIN{print $3 - $FADE}"):d=$FADE:curve=qsin[$4]"
}
GRAPH="$(song 0 $M_IN $M_LEN m);$(song 1 $C_IN $C_LEN c);[m][c]concat=n=2:v=0:a=1,volume=${GAIN_DB}dB:precision=double,\
aresample=48000:osf=s16:dither_method=triangular_hp"
"$FFMPEG" -hide_banner -loglevel error -y -i "$SRC/Metal_Interlude.mp3" -i "$SRC/The_Collapse.mp3" -filter_complex "$GRAPH" \
  -c:a pcm_s16le -ar 48000 -ac 2 -map_metadata -1 -fflags +bitexact -flags:a +bitexact "$WAV"

# A small listening copy. The tags carry the attribution and the note that the music was edited.
"$FFMPEG" -hide_banner -loglevel error -y -i "$WAV" -c:a libmp3lame -b:a 128k -id3v2_version 3 \
  -metadata title="Hangar Score (Metal Interlude + The Collapse)" -metadata artist="Alexander Nakarada" \
  -metadata album="Switchyard menu programme" \
  -metadata comment="Music by Alexander Nakarada, https://creatorchords.com, CC BY 4.0 https://creativecommons.org/licenses/by/4.0/. Trimmed, levelled and joined." "$MP3"

# What came out: length, integrated/short-term loudness, loudness range and true peak, and the sample peak.
{
  echo "HangarScore.wav, GAIN_DB=$GAIN_DB, $("$FFMPEG" -version | head -1)"
  "$FFMPEG" -hide_banner -nostats -i "$WAV" -af ebur128=peak=true:framelog=quiet,volumedetect -f null - 2>&1 \
    | grep -E "Duration|Stream #0:0: Audio: pcm_s16le, 48000|Integrated loudness|Loudness range|True peak|^ +(I|LRA|Peak):|LRA low|LRA high|max_volume|mean_volume"
} | tee "$OUT/Measurements.txt"
(cd "$OUT" && sha256sum HangarScore.wav HangarScore-Listen.mp3) | tee -a "$OUT/Measurements.txt"
