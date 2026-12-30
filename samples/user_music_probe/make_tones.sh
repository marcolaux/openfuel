#!/usr/bin/env bash
# The tones for the console check of the decoders: 8 seconds each, made here with ffmpeg (Homebrew, apt), nobody's music.
#   samples/user_music_probe/make_tones.sh FOLDER
set -euo pipefail
out="${1:?folder}"
mkdir -p "$out"
two="aevalsrc='0.4*sin(2*PI*440*t)+0.1*random(0)-0.05+0.1*sin(2*PI*1200*t)|0.4*sin(2*PI*440*t)+0.1*random(1)-0.05':s=44100:d=8"
make() { local name="$1" source="$2"; shift 2; ffmpeg -hide_banner -loglevel error -y -f lavfi -i "$source" "$@" "$out/$name"; }
make mp3_320.mp3 "$two" -c:a libmp3lame -b:a 320k
make aac_320.m4a "$two" -c:a aac -b:a 320k
make heaac2_32.m4a "$two" -c:a aac_at -profile:a 28 -b:a 32k # macOS only
make aac_51.m4a "$two,aresample=48000,pan=5.1|FL=c0|FR=c1|FC=0.5*c0|LFE=0*c0|BL=0.3*c0|BR=0.3*c1" -c:a aac -b:a 384k
make alac.m4a "$two" -c:a alac
make vorbis_q8.ogg "$two" -c:a vorbis -strict -2 -q:a 8
make opus_256.opus "$two,aresample=48000" -c:a libopus -b:a 256k
make flac_16_44.flac "$two" -c:a flac -sample_fmt s16
make flac_24_96.flac "$two,aresample=96000" -c:a flac -sample_fmt s32
make wav_16_44.wav "$two" -c:a pcm_s16le
ls -l "$out"
