#!/bin/bash
# Usage: experiments/compare2.sh name   (after experiments/compare.sh clips/name.wav). Puts Codec2 3200, unquantized FARGAN and quantized FARGAN side by side in out/name-q/.
set -e
cd "$(dirname "$0")/.."
s="out/$1"; d="out/$1-q"; mkdir -p "$d"
sox "$s/1-original.wav" -t raw "$d/in.s16"
opus/fargan_demo -features "$d/in.s16" "$d/feat.f32"
cp "$s/1-original.wav" "$d/1-original.wav"
cp "$s/3-codec2-3200.wav" "$d/2-codec2-3200.wav"
cp "$s/4-fargan.wav" "$d/3-fargan-unquantized.wav"
i=4
for r in 2400 1600; do
  python3 -I quant/quant.py apply quant/tables.npz $r "$d/feat.f32" "$d/q.f32"
  opus/fargan_demo -fargan-synthesis "$d/q.f32" "$d/q.s16"
  sox -t raw -r 16000 -e signed -b 16 -c 1 "$d/q.s16" "$d/$i-fargan-$r.wav"
  i=$((i+1))
done
sox -n -r 16000 -c 1 -b 16 "$d/gap.wav" trim 0 0.8
g="$d/gap.wav"
sox "$d"/1-*.wav "$g" "$d"/2-*.wav "$g" "$d"/3-*.wav "$g" "$d"/4-*.wav "$g" "$d"/5-*.wav "$d/all.wav"
rm "$d/in.s16" "$d/feat.f32" "$d/q.f32" "$d/q.s16" "$g"
