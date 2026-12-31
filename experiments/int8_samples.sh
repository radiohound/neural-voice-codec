#!/bin/bash
# The small model's newest polishing pass as Opus's C decoder runs it, with 8-bit weights and with full precision, for listening.
# Training runs are looked for in trial/ (or $TRIAL). Needs opus/ already built (--enable-deep-plc) and venv/. Usage: experiments/int8_samples.sh [16 kHz .wav or .s16 files ...]
set -e
cd "$(dirname "$0")/.."; R=$PWD; W=$(mktemp -d); trap '[ -n "$KEEP" ] && cp "$W"/*.s16 "$W"/*.f32 "$KEEP"/; rm -rf "$W"' EXIT
C=$(ls -t "${TRIAL:-$R/trial}"/adv-small/checkpoints/*.pth | head -1); n=${C##*_}; n=${n%.pth}
out=out/int8; mkdir -p $out
# Opus's export tool, told the size of the model
sed -e "s|^sys.path.append(os.path.join(os.path.split(__file__)\[0\], '../weight-exchange'))|sys.path.insert(0, '$R/train'); sys.path.append('$R/opus/dnn/torch/weight-exchange')|" \
    -e "s|\*\*saved_gen\['model_kwargs'\])|**saved_gen['model_kwargs'], size='small')|" \
    -e "s|strict=False)|strict=True)|" opus/dnn/torch/fargan/dump_fargan_weights.py > $W/dump.py
for v in int8 float; do
  q=; [ $v = int8 ] && q=--quantize
  PYTHONWARNINGS=ignore venv/bin/python $W/dump.py "$C" $W/w-$v $q > $W/dump.log 2>&1 || { tail $W/dump.log; exit 1; }
  cp -Rp opus $W/opus-$v; cp $W/w-$v/fargan_data.[ch] $W/opus-$v/dnn/
  make -C $W/opus-$v fargan_demo > $W/make.log 2>&1 || { tail $W/make.log; exit 1; }
done
[ $# -gt 0 ] || set -- out/walter-q/1-original.wav
for f in "$@"; do
  name=$(basename "${f%.*}"); case "$f" in */tdeck-test/*) name=tdeck-$name;; *walter-q*) name=walter;; esac
  if [[ $f == *.s16 ]]; then cp "$f" $W/in.s16; else sox "$f" -t raw -r 16000 -e signed -b 16 -c 1 $W/in.s16; fi
  opus/fargan_demo -features $W/in.s16 $W/feat.f32
  python3 -I quant/quant.py apply quant/tables.npz 2400 $W/feat.f32 $W/q.f32
  # (the C decoder reads 20 numbers a frame, as quant.py writes them; only the Python test script wants them padded to 36)
  for v in float int8; do
    $W/opus-$v/fargan_demo -fargan-synthesis $W/q.f32 $W/o.s16
    cp $W/o.s16 $W/$v.s16
    sox -t raw -r 16000 -e signed -b 16 -c 1 $W/o.s16 "$out/$name-pass$n-$v.wav"
  done
  venv/bin/python -c "import numpy as np,sys; a=np.fromfile(sys.argv[1],dtype=np.float32).reshape(-1,20); np.pad(a,((0,0),(0,16))).tofile(sys.argv[2])" $W/q.f32 $W/q36.f32
  PYTHONWARNINGS=ignore venv/bin/python train/test_fargan.py "$C" $W/q36.f32 $W/python.s16 > /dev/null
  venv/bin/python -c "
import numpy as np,sys
def spec(f):                      # loudness in 40 frequency bands every 10 ms
    x=np.fromfile(f,np.int16).astype(float); n=(len(x)-320)//160
    S=np.abs(np.fft.rfft(np.stack([x[i*160:i*160+320] for i in range(n)])*np.hanning(320)))**2
    return 10*np.log10(np.stack([S[:,k*4:k*4+4].sum(1) for k in range(40)],1)+1e4)
def lined_up(c, py):                # the Python decoder's output starts a few hundred samples later: find how many
    best = 1e9
    a, b = np.fromfile(c, np.int16), np.fromfile(py, np.int16)
    for lag in range(-640, 641, 8):
        a.astype(np.int16)[max(lag,0):].tofile(c + '.a'); b[max(-lag,0):].tofile(c + '.b')
        p, q = spec(c + '.b'), spec(c + '.a'); n = min(len(p), len(q)); loud = p[:n].max(1) > p.max() - 35
        best = min(best, np.abs(p[:n] - q[:n])[loud].mean())
    return best
for name,f in (('full precision',sys.argv[2]),('8-bit',sys.argv[3])):
    print('  %s: C decoder differs from the Python one by %.1f dB a band' % (name, lined_up(f, sys.argv[1])))
" $W/python.s16 $W/float.s16 $W/int8.s16
  venv/bin/python -c "
import numpy as np,sys
a,b=[np.fromfile(f,np.int16).astype(float) for f in sys.argv[1:3]]
print(sys.argv[3]+': difference between 8-bit and full precision is %.1f dB below the speech' % (10*np.log10((a*a).sum()/((a-b)**2).sum())))" $W/float.s16 $W/int8.s16 "$name"
done
echo "$R/$out"
