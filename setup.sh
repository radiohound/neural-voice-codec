#!/bin/bash
# Fetches what the device test firmware needs beside this repository: Opus (and its model data), copied and patched into s3bench/src,
# and short test clips made from samples/. Needs git, a C compiler, make, patch,
# autoconf, automake, libtool, curl or wget, sox and python3 with numpy. Opus's model data is downloaded from media.xiph.org.
# Usage: ./setup.sh
set -e
cd "$(dirname "$0")"
OPUS=02ba31e
[ -d opus ] || git clone https://github.com/xiph/opus.git opus
if [ ! -x opus/fargan_demo ]; then
  (cd opus && git checkout -q $OPUS && ./autogen.sh && ./configure --enable-deep-plc --disable-shared && make -j4 && make -j4 fargan_demo)
fi
rm -rf s3bench/src/x86 s3bench/src/arm
while read -r from to; do mkdir -p "$(dirname "s3bench/src/$to")"; cp "opus/$from" "s3bench/src/$to"; done < embedded/opus-files.txt
cp embedded/config.h s3bench/src/
patch -s -p1 -d s3bench/src < embedded/opus-s3.patch
# test clips (none are in the repository)
sox samples/man1-1-original.wav samples/woman1-1-original.wav -t raw -r 16000 -e signed -b 16 -c 1 tdeckenc/bench.s16 trim 0 5
cp tdeckenc/bench.s16 pagerrx/bench.s16
opus/fargan_demo -features tdeckenc/bench.s16 tdeckdec/feat.f32
python3 quant/quant.py apply quant/tables.npz 2400 tdeckdec/feat.f32 tdeckdec/clip.f32
python3 - <<'PY'
import numpy as np
pcm = np.fromfile('tdeckenc/bench.s16', np.int16)[:16000]
feat = np.fromfile('tdeckdec/clip.f32', np.float32)[:100 * 20]
open('s3bench/src/pcm.h', 'w').write('static const int16_t PCM[] = {' + ','.join(map(str, pcm)) + '};\n')
open('s3bench/src/feat.h', 'w').write('static const float FEAT[] = {' + ','.join('%.6ff' % v for v in feat) + '};\n')
PY
rm tdeckdec/feat.f32
cp tdeckdec/clip.f32 pagerdec/clip.f32
./library/assemble.sh
echo "Ready. Build a test firmware with: pio run -d tdeckenc   (or tdeckdec, pagerdec, pagerrx, s3bench)"
