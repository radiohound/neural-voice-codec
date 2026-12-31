# Squeezes FARGAN's features into a fixed bit rate, 20 ms (two 10 ms frames) at a time, with nothing carried between blocks.
# train:  python3 -I quant.py train <featdir> <tables.npz>
# apply:  python3 -I quant.py apply <tables.npz> <rate 2400|1600> <in.f32> <out.f32>
import sys, glob, numpy as np
NF, NC = 20, 18
# bits: pitch, pitch difference, voicing, stages for the mean of the two spectra, their half difference
RATES = {2400: (6, 2, 2, (10, 10, 10), (8,)), 1600: (6, 1, 1, (10, 9), (5,))}
# what the C receiver (lvn.c) does to 2400 after decoding: its voicing levels, and the tone detail stretched back out
VOICING_OUT = np.array([-.38, -.20, .19, .41], np.float32)
TONE_MID = np.array([
    2.60216427, -0.101463534, 1.04581785, 0.753769577, 0.125524968, -0.109296411,
    -0.523900568, -0.177814156, 0.0087104002, -0.107811801, -0.158301517, 0.0907977447,
    -0.0818540901, -0.0122500407, -0.115756534, -0.130218178, -0.0630536899, -0.0474589467], np.float32)
TONE_GAIN = np.array([
    1.0, 1.00985062, 1.01856494, 1.02899528, 1.04451621, 1.04699016,
    1.07136989, 1.10425985, 1.12459552, 1.14862359, 1.23142934, 1.29072809,
    1.38398337, 1.58082891, 1.49135613, 2.0, 2.0, 2.0], np.float32)

def load(path):
    a = np.fromfile(path, dtype=np.float32)
    return a[:len(a) // (2 * NF) * 2 * NF].reshape(-1, 2, NF)

def dist(x, c):
    return (x * x).sum(1)[:, None] - 2 * x @ c.T + (c * c).sum(1)[None]

def kmeans(x, k, rng, iters=20):
    c = x[rng.choice(len(x), k, replace=False)].copy()
    for _ in range(iters):
        i = np.concatenate([dist(x[s:s + 20000], c).argmin(1) for s in range(0, len(x), 20000)])
        n = np.bincount(i, minlength=k)
        s = np.stack([np.bincount(i, weights=x[:, d], minlength=k) for d in range(x.shape[1])], 1)
        c[n > 0] = s[n > 0] / n[n > 0, None]
        dead = np.flatnonzero(n == 0)
        c[dead] = x[rng.choice(len(x), len(dead))]
    return c.astype(np.float32)

def msvq(x, books, keep=8):
    # several stages, keeping the best few paths at each
    n, d = x.shape
    res = x[:, None, :]
    err = None
    for b in books:
        m = res.shape[1]
        ds = dist(res.reshape(-1, d), b).reshape(n, -1)
        best = np.argsort(ds, 1)[:, :keep]
        src, idx = best // len(b), best % len(b)
        res = res[np.arange(n)[:, None], src] - b[idx]
        err = np.take_along_axis(ds, best, 1)
    return x - res[np.arange(n), err.argmin(1)]

def train(featdir, out):
    rng = np.random.default_rng(1)
    a = np.concatenate([load(p) for p in sorted(glob.glob(featdir + '/*.f32'))])
    a = a[rng.permutation(len(a))[:200000]]
    mean = (a[:, 0, :NC] + a[:, 1, :NC]) / 2
    diff = (a[:, 1, :NC] - a[:, 0, :NC]) / 2
    tables = {}
    for rate, (_, _, _, ms, ds) in RATES.items():
        for name, x, stages in (('m', mean, ms), ('d', diff, ds)):
            res = x
            for s, bits in enumerate(stages):
                c = kmeans(res, 1 << bits, rng)
                tables[f'{name}{rate}_{s}'] = c
                res = res - c[dist(res, c).argmin(1)]
                print(rate, name, 'stage', s, 'error', float((res ** 2).mean()), flush=True)
    np.savez(out, **tables)

def scalar(v, lo, hi, bits):
    step = (hi - lo) / ((1 << bits) - 1)
    return lo + np.clip(np.round((v - lo) / step), 0, (1 << bits) - 1) * step

def apply(tfile, rate, inp, out):
    t = np.load(tfile)
    pb, db, vb, ms, ds = RATES[rate]
    a = load(inp)
    q = a.copy()
    mean = (a[:, 0, :NC] + a[:, 1, :NC]) / 2
    diff = (a[:, 1, :NC] - a[:, 0, :NC]) / 2
    qm = np.concatenate([msvq(mean[s:s + 500], [t[f'm{rate}_{i}'] for i in range(len(ms))]) for s in range(0, len(a), 500)])
    qd = msvq(diff, [t[f'd{rate}_0']], 1)
    q[:, 0, :NC] = qm - qd
    q[:, 1, :NC] = qm + qd
    p = scalar(a[:, :, NC].mean(1), -1.5, 1.5, pb)
    half = (a[:, 1, NC] - a[:, 0, NC]) / 2
    levels = np.array([-.09, -.02, .02, .09] if db == 2 else [-.03, .03])
    half = levels[np.abs(half[:, None] - levels).argmin(1)]
    if db == 2:                       # as the C decoder (lvn.c): the two small codes mean "steady"
        half = np.where(np.abs(half) < .05, 0, half)
    q[:, 0, NC], q[:, 1, NC] = p - half, p + half
    q[:, :, NC + 1] = scalar(a[:, :, NC + 1].mean(1), -.5, .5, vb)[:, None]
    if db == 2:                       # and no step in pitch where the frames meet (lvn_steady)
        first, prev = q[1:, 0, NC], q[:-1, 1, NC]
        first[:] = np.where(np.abs(first - prev) < .15, (first + prev) / 2, first)
    e = np.sqrt(((q[:, :, :NC] - a[:, :, :NC]) ** 2).sum(2))
    if rate == 2400:                  # as the C decoder; after the error above, which is about the tables
        q[:, :, :NC] = TONE_MID + (q[:, :, :NC] - TONE_MID) * TONE_GAIN
        q[:, :, NC + 1] = VOICING_OUT[np.clip(np.round((q[:, :, NC + 1] + .5) * 3), 0, 3).astype(int)]
    print(f'{rate} bit/s: {pb + db + vb + sum(ms) + sum(ds)} bits per 20 ms; spectrum error mean {e.mean():.3f}')
    q.astype(np.float32).tofile(out)

if sys.argv[1] == 'train':
    train(sys.argv[2], sys.argv[3])
else:
    apply(sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5])
