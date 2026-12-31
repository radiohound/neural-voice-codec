# On the Pi: time each stage of the neural voice chain on a recording, one core each.
cd ~/neural-voice || exit 1
t() { local label=$1; shift; local a=$(date +%s.%N); "$@" >/dev/null 2>&1 || echo "$label FAILED"; local b=$(date +%s.%N); python3 -c "s=$b-$a; print(f'$label: {s:.2f} s for {$D:.1f} s of audio = {100*s/$D:.0f}% of one core')"; }
python3 - <<'P'
import wave, numpy as np
w=wave.open('1-original.wav'); a=np.frombuffer(w.readframes(w.getnframes()),'<i2'); a.tofile('in16.s16')
np.repeat(a,3).astype('<i2').tofile('in48.s16')   # sample-repeated 48 kHz: good enough to time RNNoise
P
D=$(python3 -c "import os; print(os.path.getsize('in16.s16')/32000)")
t "rnnoise (full model)" rnnoise/examples/rnnoise_demo in48.s16 out48.s16
t "encoder (features)" opus/fargan_demo -features in16.s16 f.f32
t "quantizer 2400" python3 quant.py apply tables.npz 2400 f.f32 q.f32
t "decoder (fargan)" opus/fargan_demo -fargan-synthesis q.f32 out16.s16
ls -l out16.s16 | awk '{print "decoded bytes", $5}'
python3 -c "import numpy as np; x=np.fromfile('out16.s16','<i2').astype(float); print('decoded rms %.0f' % np.sqrt((x**2).mean()))"
rm -f in48.s16 out48.s16
vcgencmd measure_temp; vcgencmd get_throttled
