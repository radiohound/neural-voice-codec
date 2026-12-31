# Mic clean-up versions of a 16 kHz recording, each through Codec2 3200, at matched loudness. Usage: python3 -I clean.py in.wav outdir
import sys, subprocess as sp, wave, numpy as np
src, d = sys.argv[1], sys.argv[2]
def sox(*a): sp.run(['sox', '-R', *map(str, a)], check=True, stderr=sp.DEVNULL)
def read(p):
    with wave.open(p) as w: return np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float), w.getframerate()
def write(p, x, r):
    with wave.open(p, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(r); w.writeframes(np.clip(x, -32767, 32767).astype('<i2').tobytes())
full, r = read(src)
win = r // 2
# quietest half second of the whole recording: the noise sample for noise reduction
q = min(range(0, len(full) - win, r // 10), key=lambda i: (full[i:i + win] ** 2).mean() if (full[i:i + win] != 0).any() else 1e18)
clip, quiet = full[2 * r:14 * r], full[q:q + win]
def road(n):   # rumble plus hiss: a stand-in for a car, not a recording of one
    g = np.random.default_rng(1)
    f = np.fft.rfftfreq(n, 1 / r)
    x = np.fft.irfft(np.fft.rfft(g.standard_normal(n)) / np.maximum(f, 40) ** 0.8, n)
    return x / x.std()
speech_rms = np.sqrt(np.mean(clip[np.abs(clip) > np.percentile(np.abs(clip), 70)] ** 2))
noise = road(len(clip) + win) * speech_rms * 10 ** (-10 / 20)
HP = ['highpass', '150']
LEVEL = ['compand', '0.005,0.2', '6:-70,-70,-50,-35,-30,-18,-10,-8,0,-4', '0', '-70', '0.005']
BRIGHT = ['treble', '+6', '1500']
for tag, x, qn in (('clean', clip, quiet), ('noisy', clip + noise[:len(clip)], quiet + noise[len(clip):])):
    write(f'{d}/in.wav', x, r); write(f'{d}/q.wav', qn, r)
    sox(f'{d}/q.wav', '-n', 'noiseprof', f'{d}/prof')
    NR = ['noisered', f'{d}/prof', '0.2']
    chains = [('1-plain', []), ('2-highpass', HP), ('3-level', LEVEL), ('4-noise-reduction', NR), ('5-bright', BRIGHT), ('6-all', HP + NR + BRIGHT + LEVEL)]
    parts = []
    for name, fx in chains:
        sox(f'{d}/in.wav', f'{d}/p.wav', 'gain', '-3', *fx)
        sox(f'{d}/p.wav', '-r', '8000', '-t', 'raw', '-e', 'signed', '-b', '16', f'{d}/p.s16')
        sp.run(['c2enc', '3200', f'{d}/p.s16', f'{d}/p.bit'], check=True, stderr=sp.DEVNULL)
        sp.run(['c2dec', '3200', f'{d}/p.bit', f'{d}/o.s16'], check=True, stderr=sp.DEVNULL)
        y = np.fromfile(f'{d}/o.s16', '<i2').astype(float)
        y *= 2200 / np.sqrt(np.mean(y ** 2))
        y *= min(1, 32000 / np.abs(y).max())
        write(f'{d}/{tag}-{name}.wav', y, 8000); parts += [y, np.zeros(6400)]
        print(tag, name, 'rms %.0f' % np.sqrt(np.mean(y ** 2)))
    write(f'{d}/all-{tag}.wav', np.concatenate(parts), 8000)
    for f in ('in.wav', 'q.wav', 'p.wav', 'p.s16', 'p.bit', 'o.s16', 'prof'): sp.os.remove(f'{d}/{f}')
    if tag == 'noisy': write(f'{d}/noisy-0-mic-input.wav', clip + noise[:len(clip)], r)
