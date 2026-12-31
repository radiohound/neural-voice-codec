# Reorder the tables so a wrong index bit lands on a similar entry, then rank the 48 bits of a frame by the harm a flip does.
import numpy as np, os, sys
T = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tdeckenc/tables.bin')
a = np.fromfile(T, '<f4').reshape(-1, 18)
books = [a[0:1024], a[1024:2048], a[2048:3072], a[3072:3328]]
def order(b, idx):                       # split in two along the widest direction, and again: high bits coarse, low bits fine
    if len(idx) == 1: return idx
    x = b[idx] - b[idx].mean(0)
    _, _, vt = np.linalg.svd(x, full_matrices=False)
    s = idx[np.argsort(x @ vt[0])]
    return np.concatenate([order(b, s[:len(s) // 2]), order(b, s[len(s) // 2:])])
new = [b[order(b, np.arange(len(b)))] for b in books]
feat = np.fromfile(sys.argv[1], np.float32); feat = feat[:len(feat) // 40 * 40].reshape(-1, 2, 20)
def nearest(x, c): return ((x * x).sum(1)[:, None] - 2 * x @ c.T + (c * c).sum(1)[None]).argmin(1)
def harm(bk):
    mean = (feat[:, 0, :18] + feat[:, 1, :18]) / 2; diff = (feat[:, 1, :18] - feat[:, 0, :18]) / 2
    res = mean; idx = []
    for b in bk[:3]:                     # greedy search is enough to get typical indices
        i = nearest(res, b); idx.append(i); res = res - b[i]
    idx.append(nearest(diff, bk[3]))
    names, cost = [], []
    fields = (('pitch', 6), ('pdiff', 2), ('voicing', 2), ('mean1', 10), ('mean2', 10), ('mean3', 10), ('diff', 8))
    pitch = np.clip(np.round((feat[:, :, 18].mean(1) + 1.5) * 21), 0, 63).astype(int)
    half = np.array([-.09, -.02, .02, .09]); dp = np.abs((feat[:, 1, 18] - feat[:, 0, 18])[:, None] / 2 - half).argmin(1)
    v = np.clip(np.round((feat[:, :, 19].mean(1) + .5) * 3), 0, 3).astype(int)
    W = 4.0                              # an octave of pitch error counts like this much cepstral distance (a judgement)
    for name, n in fields:
        for bit in range(n - 1, -1, -1):
            if name == 'pitch': c = W * (1 << bit) / 21 * np.ones(len(feat))
            elif name == 'pdiff': c = W * np.abs(half[dp] - half[dp ^ (1 << bit)])
            elif name == 'voicing': c = 2 * (1 << bit) / 3 * np.ones(len(feat))
            else:
                k = ('mean1', 'mean2', 'mean3', 'diff').index(name); i = idx[k]
                c = np.sqrt(((bk[k][i] - bk[k][i ^ (1 << bit)]) ** 2).sum(1))
            names.append(f'{name}.{bit}'); cost.append(c.mean())
    return names, np.array(cost)
for label, bk in (('as trained', books), ('reordered', new)):
    names, cost = harm(bk)
    top = np.argsort(-cost)[:12]
    print(f'{label}: harm of one flipped bit, averaged over all 48 bits {cost.mean():.2f}; left over after protecting the worst 12: {np.sort(cost)[:-12].mean():.2f}')
    print('  table bits: ' + ', '.join(f'{f} {cost[[n.startswith(f) for n in names]].mean():.2f}' for f in ('mean1', 'mean2', 'mean3', 'diff')))
print('protect', sorted(int(i) for i in top), [names[i] for i in sorted(top)])
np.concatenate(new).astype('<f4').tofile('tables-ordered.bin')
