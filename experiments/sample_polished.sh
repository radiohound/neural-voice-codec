#!/bin/bash
# Sample from the adversarial (polishing) run: newest checkpoint, or pass N if given.
set -e
cd "$(dirname "$0")/.."
R=${TRIAL:-trial}/adv-small/checkpoints   # training runs: trial/, or $TRIAL
C=$(ls -t "$R"/*.pth | head -1); [ -n "$1" ] && C="$R/fargan_adv_$1.pth"; n=${C##*_}; n=${n%.pth}
d=out/walter-small; mkdir -p $d
sox out/walter-q/1-original.wav -t raw $d/in.s16
opus/fargan_demo -features $d/in.s16 $d/feat.f32
python3 -I quant/quant.py apply quant/tables.npz 2400 $d/feat.f32 $d/q.f32
venv/bin/python -c "import numpy as np,sys; a=np.fromfile(sys.argv[1],dtype=np.float32).reshape(-1,20); np.pad(a,((0,0),(0,16))).tofile(sys.argv[1])" $d/q.f32
PYTHONWARNINGS=ignore venv/bin/python train/test_fargan.py "$C" $d/q.f32 $d/out.s16
sox -t raw -r 16000 -e signed -b 16 -c 1 $d/out.s16 $d/polished-2400-pass$n.wav
rm $d/in.s16 $d/feat.f32 $d/q.f32 $d/out.s16
echo "$PWD/$d/polished-2400-pass$n.wav"
