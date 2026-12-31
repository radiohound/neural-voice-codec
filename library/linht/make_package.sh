#!/bin/sh
# Run on a 64-bit ARM Linux machine (a Raspberry Pi), after ../../setup.sh: makes linht-test.tar.gz, for a board that has no compiler.
set -e
cd "$(dirname "$0")"; W=../examples/wavtool; P=linht-test
rm -rf $P; mkdir $P
make -s -C $W clean; make -s -C $W LDFLAGS=-static; cp $W/nvtool $P/
make -s -C $W MODEL=full LDFLAGS=-static; cp $W/nvtool-full $P/
python3 - <<'PY'
import wave
w = wave.open('linht-test/clip.wav', 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
for who in ('man1', 'man2', 'woman1', 'woman2'):
    w.writeframes(wave.open('../../samples/%s-1-original.wav' % who).readframes(10**9))
w.close()
PY
cp run.sh README.txt ../../LICENSE ../../OPUS-COPYING ../../samples/CMU-ARCTIC-COPYING $P/
tar czf linht-test.tar.gz $P; ls -l linht-test.tar.gz
