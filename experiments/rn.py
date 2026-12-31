# Noisy clip -> (optionally RNNoise) -> (optionally level control) -> Codec2 3200, matched loudness. Usage: python3 -I rn.py
import subprocess as sp, wave, numpy as np
d = 'out/walter-rnnoise'
def run(*a): sp.run(list(map(str, a)), check=True, stderr=sp.DEVNULL)
def read(p):
    with wave.open(p) as w: return np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float)
def write(p, x):
    with wave.open(p, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000); w.writeframes(np.clip(x, -32767, 32767).astype('<i2').tobytes())
RAW = ['-t', 'raw', '-r', '48000', '-e', 'signed', '-b', '16', '-c', '1']
for n in ('big', 'little'): run('sox', '-R', *RAW, f'{d}/{n}48.s16', '-r', '16000', f'{d}/{n}.wav')
LEVEL = ['compand', '0.005,0.2', '6:-70,-70,-50,-35,-30,-18,-10,-8,0,-4', '0', '-70', '0.005']
src = {'noisy': 'out/walter-clean/noisy-0-mic-input.wav', 'little': f'{d}/little.wav', 'big': f'{d}/big.wav'}
parts = []
for name, s, fx in (('1-noisy-plain', 'noisy', []), ('2-rnnoise-small', 'little', []), ('3-rnnoise-small-level', 'little', LEVEL),
                    ('4-rnnoise-full', 'big', []), ('5-rnnoise-full-level', 'big', LEVEL)):
    run('sox', '-R', src[s], '-r', '8000', '-t', 'raw', '-e', 'signed', '-b', '16', f'{d}/p.s16', 'gain', '-3', *fx)
    run('c2enc', '3200', f'{d}/p.s16', f'{d}/p.bit'); run('c2dec', '3200', f'{d}/p.bit', f'{d}/o.s16')
    y = np.fromfile(f'{d}/o.s16', '<i2').astype(float)
    y *= 2200 / np.sqrt(np.mean(y ** 2)); y *= min(1, 32000 / np.abs(y).max())
    write(f'{d}/{name}.wav', y); parts += [y, np.zeros(6400)]
    print(name, len(y) / 8000, 's')
write(f'{d}/all.wav', np.concatenate(parts))
import os
for f in ('in48.s16', 'big48.s16', 'little48.s16', 'p.s16', 'p.bit', 'o.s16'): os.remove(f'{d}/{f}')
