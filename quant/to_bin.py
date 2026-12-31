# Writes the 2400 bit/s codebooks of a tables.npz as the flat float file the C encoder and the firmware read (tdeckenc/tables.bin).
#   python3 -I quant/to_bin.py quant/tables.npz out.bin
# The entries are put in a different order from the .npz, so that a wrong index bit lands on a similar entry. The order is part of the
# format: both ends of a link need the same file.
import sys, numpy as np

def order(b, idx):                       # split in two along the widest direction, and again: high bits coarse, low bits fine
    if len(idx) == 1:
        return idx
    x = b[idx] - b[idx].mean(0)
    s = idx[np.argsort(x @ np.linalg.svd(x, full_matrices=False)[2][0])]
    return np.concatenate([order(b, s[:len(s) // 2]), order(b, s[len(s) // 2:])])

t = np.load(sys.argv[1])
np.concatenate([t[k][order(t[k], np.arange(len(t[k])))].astype(np.float32).ravel()
                for k in ('m2400_0', 'm2400_1', 'm2400_2', 'd2400_0')]).tofile(sys.argv[2])
