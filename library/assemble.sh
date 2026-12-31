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
python3 -c "
import numpy as np
t = np.fromfile('$R/tdeckenc/tables.bin', np.float32)
open('$C/nv_tables.c', 'w').write('// the codebooks (tdeckenc/tables.bin)\nconst float NV_TABLES[%d] = {' % t.size + ','.join('%.9ef' % v for v in t) + '};\n')
"
# Cortex-M: the codebook search uses the DSP instructions, and newlib has no aligned_alloc to rely on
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
sub('#define NP 24', '#define NP 24\n#if defined(__ARM_FEATURE_DSP) && !defined(__aarch64__)\n#include <arm_acle.h>\n#define aligned_alloc(a, n) malloc(n)\n#endif')
open(p, 'w').write(s)
PY
