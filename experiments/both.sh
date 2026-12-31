#!/bin/bash
# Noisy clip -> FARGAN at 2400, without and with RNNoise in front.
set -e
cd "$(dirname "$0")/.."
d=out/walter-both
syn() { # in16k.wav out.wav
  sox "$1" -t raw -r 16000 -e signed -b 16 -c 1 $d/in.s16
  opus/fargan_demo -features $d/in.s16 $d/f.f32
  python3 -I quant/quant.py apply quant/tables.npz 2400 $d/f.f32 $d/q.f32
  opus/fargan_demo -fargan-synthesis $d/q.f32 $d/o.s16
  sox -t raw -r 16000 -e signed -b 16 -c 1 $d/o.s16 "$2"
}
cp out/walter-clean/noisy-0-mic-input.wav $d/1-noisy-mic.wav
syn $d/1-noisy-mic.wav $d/2-fargan-2400.wav
syn out/walter-rnnoise/big.wav $d/3-rnnoise-fargan-2400.wav
sox -n -r 16000 -c 1 -b 16 $d/gap.wav trim 0 0.8
sox $d/1-*.wav $d/gap.wav $d/2-*.wav $d/gap.wav $d/3-*.wav $d/all.wav
rm $d/in.s16 $d/f.f32 $d/q.f32 $d/o.s16 $d/gap.wav
ls $d
