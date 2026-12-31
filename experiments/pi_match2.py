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
feat = np.fromfile('mq.f32', np.float32).reshape(-1, 2, 20)
src = np.fromfile('m.f32', np.float32).reshape(-1, 20)
t = np.load('tables.npz')
e = neural.Neural()
same = total = 0; err = []; errp = []; rebuilt = []
for i in range(len(feat)):
    v = int.from_bytes(e.encode(pcm[320 * i:320 * i + 320].tobytes()), 'big')
    d = v & 255; m = [(v >> (8 + 10 * (2 - k))) & 1023 for k in range(3)]
    mean = sum(t['m2400_%d' % k][m[k]] for k in range(3)); diff = t['d2400_0'][d]
    mine = np.stack([mean - diff, mean + diff])
    total += 1; same += bool(np.abs(mine - feat[i, :, :18]).max() < 1e-3)
    err.append(np.abs(mine - feat[i, :, :18]).max())
    errp.append(abs(((v >> 42) & 63) * 3 / 63 - 1.5 - feat[i, :, 18].mean()))
print('blocks %d, spectrum identical in %d; largest value difference median %.4f, 99th percentile %.4f; pitch identical in %d' % (total, same, np.median(err), np.percentile(err, 99), sum(x < 0.03 for x in errp)))
for f in ('m.s16', 'm.f32', 'mq.f32', 'mref.s16'): os.remove(f)
