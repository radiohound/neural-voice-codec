#!/bin/bash
# Completes the library with the codec's sources (kept once, in the folders the test firmwares use) and Opus's. ../setup.sh runs this.
set -e
cd "$(dirname "$0")"; R=..; C=src/codec
rm -rf $C; mkdir -p $C
cp -R $R/s3bench/src/. $C/
rm -f $C/main.cpp $C/pcm.h $C/feat.h
cp $R/tdeckenc/src/lvn.c $R/tdeckenc/src/lpcnet_enc.c $R/tdeckenc/src/pitchdnn.c $C/
cp $R/tdeckenc/src/nnet_default.c $C/nnet_s3.inc
cp $R/opus/dnn/nnet_default.c $C/nnet_c.inc
cp kernels/nnet_default.c kernels/nnet_dsp.inc $C/
cp $R/tdeckdec/src/fargan.c $R/tdeckdec/src/fargan.h $R/tdeckdec/src/fargan_data.c $R/tdeckdec/src/fargan_data.h $C/
# the full-size model's weights, for computers: make MODEL=full in examples/wavtool
mkdir -p full; cp $R/opus/dnn/fargan_data.c $R/opus/dnn/fargan_data.h full/
python3 - <<'PY'
import wave, numpy as np
a = np.frombuffer(wave.open('../samples/man1-1-original.wav').readframes(48000), np.int16)
open('examples/esp32_roundtrip/src/clip.h', 'w').write('static const int16_t CLIP[] = {' + ','.join(map(str, a)) + '};\n')
PY
python3 - "$R/tdeckenc/tables.bin" "$C" <<'PY'
import sys, numpy as np
t = np.fromfile(sys.argv[1], np.float32)
def table(decl, values): return decl + ' = {' + ','.join(values) + '};\n'
open(sys.argv[2] + '/nv_tables.c', 'w').write('// the codebooks (tdeckenc/tables.bin)\n' + table('const float NV_TABLES[%d]' % t.size, ('%.9ef' % v for v in t)))
# the search's 16-bit copies and each entry's length squared, as lvn.c makes them in RAM (NC = 18 values an entry, times 1024)
q = np.clip(np.rint(np.float32(1024) * t.reshape(-1, 18)), -32768, 32767).astype(np.int16)
n = (q.astype(np.int64) ** 2).sum(1)
open(sys.argv[2] + '/nv_qtables.c', 'w').write('// the codebooks as the search uses them, for NV_FLASH_TABLES\n#include <stdint.h>\n#include "nv_flash.h"\n#if NV_FLASH_TABLES\n'
    + table('const int16_t NV_QTABLES[%d] __attribute__((aligned(16)))' % q.size, map(str, q.ravel())) + table('const int64_t NV_QNORMS[%d]' % n.size, map(str, n)) + '#endif\n')
PY
# Cortex-M: the codebook search uses the DSP instructions, and newlib has no aligned_alloc to rely on. With NV_FLASH_TABLES
# (src/nv_flash.h) it reads its tables from nv_qtables.c instead of making them in RAM.
python3 - <<'PY'
p = 'src/codec/lvn.c'; s = open(p).read()
def sub(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
sub('#else\n    int64_t s = 0;', """#elif defined(__ARM_FEATURE_DSP) && !defined(__aarch64__)
    uint64_t t = 0;
    const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
    for (int i = 0; i < NP / 2; i++) t = __smlald(x[i], y[i], t);
    return (int64_t)t;
#else
    int64_t s = 0;""")
sub('#define NP 24', '''#include "nv_flash.h"
#if defined(__ARM_FEATURE_DSP) && !defined(__aarch64__)
#include <arm_acle.h>
#define aligned_alloc(a, n) malloc(n)
#endif
#if NV_FLASH_TABLES
#define NP 18                   /* no padding after the 18 values: only the ESP32-S3's vector search needs it */
extern const int16_t NV_QTABLES[];
extern const int64_t NV_QNORMS[];
#else
#define NP 24
#endif''')
sub('static int make_int_tables(void) {\n', '''static int make_int_tables(void) {
#if NV_FLASH_TABLES             /* already made, in flash: only point at them */
    for (int s = 0, at = 0; s < 4; at += SIZES[s], s++) { QB[s] = (int16_t *)NV_QTABLES + at * NP; QN[s] = (int64_t *)NV_QNORMS + at; }
    QFROM = BOOK[0];
#endif
''')
open(p, 'w').write(s)
PY
