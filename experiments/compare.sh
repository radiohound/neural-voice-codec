#!/bin/bash
# Usage: experiments/compare.sh clips/x.wav   makes out/x/: original, Codec2 2400, Codec2 3200, FARGAN (unquantized features), and all four in one file.
set -e
cd "$(dirname "$0")/.."
n=$(basename "$1" .wav); d="out/$n"; mkdir -p "$d"
raw() { sox -t raw -r "$1" -e signed -b 16 -c 1 "$2" "$3"; }
sox "$1" -c 1 -r 16000 -b 16 -e signed "$d/1-original.wav" gain -n -3
sox "$d/1-original.wav" -t raw "$d/in16.s16"
sox "$d/1-original.wav" -r 8000 -t raw "$d/in8.s16"
for r in 2400 3200; do
  c2enc $r "$d/in8.s16" "$d/c2.bit" 2>/dev/null; c2dec $r "$d/c2.bit" "$d/c2.s16" 2>/dev/null
  i=2; [ $r = 3200 ] && i=3
  raw 8000 "$d/c2.s16" "$d/c2-8k.wav"; sox "$d/c2-8k.wav" -r 16000 "$d/$i-codec2-$r.wav"
done
opus/fargan_demo -features "$d/in16.s16" "$d/feat.f32"
opus/fargan_demo -fargan-synthesis "$d/feat.f32" "$d/fargan.s16"
raw 16000 "$d/fargan.s16" "$d/4-fargan.wav"
sox -n -r 16000 -c 1 -b 16 "$d/gap.wav" trim 0 0.8
g="$d/gap.wav"
sox "$d/1-original.wav" "$g" "$d/2-codec2-2400.wav" "$g" "$d/3-codec2-3200.wav" "$g" "$d/4-fargan.wav" "$d/all.wav"
rm "$d"/*.s16 "$d"/c2.bit "$d"/c2-8k.wav "$d"/feat.f32 "$g"
ls "$d"
