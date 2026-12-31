import os, sys, subprocess as sp, numpy as np
os.chdir(os.path.expanduser('~/neural-voice'))
sys.path.insert(0, 'app'); os.environ['LVN_DIR'] = os.getcwd() + '/lib'
from lora_aprs_pi import neural
pcm = np.fromfile('in16.s16', '<i2')[:16000 * 15]; pcm.tofile('m.s16')
def run(*a): sp.run(a, check=True, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
run('opus/fargan_demo', '-features', 'm.s16', 'm.f32')
run('python3', 'quant.py', 'apply', 'tables.npz', '2400', 'm.f32', 'mq.f32')
run('opus/fargan_demo', '-fargan-synthesis', 'mq.f32', 'mref.s16')
ref = np.fromfile('mref.s16', '<i2').astype(float)
c = neural.Neural()
ours = np.frombuffer(b''.join(c.decode(c.encode(pcm[i:i + 320].tobytes())) for i in range(0, len(pcm) - 319, 320)), '<i2').astype(float)
def spec(x):
    f = np.array([np.abs(np.fft.rfft(x[i:i + 320] * np.hanning(320))) for i in range(0, len(x) - 320, 160)])
    return 20 * np.log10(f + 30)
best = None
for lag in range(0, 641, 40):
    n = min(len(ref), len(ours) - lag)
    a, b = spec(ref[:n]), spec(ours[lag:lag + n])
    d = np.abs(a - b).mean(); corr = np.corrcoef(ref[:n], ours[lag:lag + n])[0, 1]
    if best is None or d < best[0]: best = (d, lag, corr)
print('C codec against the version you heard: spectrum difference %.2f dB at lag %d, waveform correlation %.3f' % best)
for f in ('m.s16', 'm.f32', 'mq.f32', 'mref.s16'): os.remove(f)
