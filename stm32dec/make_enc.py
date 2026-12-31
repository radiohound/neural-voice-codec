# Writes build/lvn_m7.c (the T-Deck's lvn.c with its dot product done by the M7) and build/qtables.bin (the search's 16-bit tables,
# made here as lvn.c makes them on the chip: times 1024, rounded, then each entry's length squared).
import numpy as np, os
os.makedirs('build', exist_ok=True)
s = open('../tdeckenc/src/lvn.c').read()
def sub(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
sub('#define NP 24', '#define NP 18')
sub('#define NOW() 0ULL', '#include "stm32h743xx.h"\n#define NOW() ((unsigned long long)DWT->CYCCNT)')
sub('lvn_us_features += NOW() - t0;', 'lvn_us_features += (uint32_t)(NOW() - t0);')
sub('lvn_us_search += NOW() - t1;', 'lvn_us_search += (uint32_t)(NOW() - t1);')
sub('#else\n    int64_t s = 0;', '''#else
    if (lvn_dsp) {
        uint64_t t = 0;
        const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
        for (int i = 0; i < NP / 2; i++) t = __SMLALD(x[i], y[i], t);
        return (int64_t)t;
    }
    int64_t s = 0;''')
sub('int lvn_fast = 1;', 'int lvn_fast = 1, lvn_dsp = 0, lvn_flash = 0;\nextern const int16_t qtables[]; extern const int64_t qnorms[];')
sub('    if (QFROM == BOOK[0]) return 1;', '''    if (lvn_flash) {                                   /* tables built into flash: no RAM */
        int at = 0;
        for (int s = 0; s < 4; s++) { QB[s] = (int16_t *)qtables + at * NP; QN[s] = (int64_t *)qnorms + at; at += SIZES[s]; }
        return 1;
    }''')
sub('int lvn_fast = 1, lvn_dsp', 'static int16_t *RB[4]; static int64_t *RN[4];\nint lvn_fast = 1, lvn_dsp')
sub('at += SIZES[s]; }\n        return 1;\n    }\n', '''at += SIZES[s]; }
        QFROM = 0; return 1;
    }
    if (QFROM == BOOK[0]) return 1;
    for (int s = 0; s < 4; s++) { QB[s] = RB[s]; QN[s] = RN[s]; }
''')
sub('            QN[s][c] = dot24(e, e);\n        }\n    }\n', '''            QN[s][c] = dot24(e, e);
        }
        RB[s] = QB[s]; RN[s] = QN[s];
    }
    QFROM = BOOK[0];
''')
open('build/lvn_m7.c', 'w').write(s)
t = np.fromfile('../tdeckenc/tables.bin', np.float32).reshape(-1, 18)
q = np.clip(np.rint(np.float32(1024) * t), -32768, 32767).astype(np.int16)
q.tofile('build/qtables.bin'); (q.astype(np.int64) ** 2).sum(1).tofile('build/qnorms.bin')
