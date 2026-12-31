#!/bin/bash
# Download the Opus training set (23 GB), or finish a partly downloaded one, as 8 ranges at once, then join. Safe to rerun.
D=${DATA:-$(cd "$(dirname "$0")/.." && pwd)/data}   # where the training set goes: data/, or $DATA
F="$D/tts_speech_negative_16k.sw"
U=https://media.xiph.org/lpcnet/speech/tts_speech_negative_16k.sw
TOTAL=23568205696
size() { wc -c < "$1" | tr -d ' '; }
mkdir -p "$D"; [ -f "$F" ] || : > "$F"
[ -f "$F.start" ] || size "$F" > "$F.start"
S=$(cat "$F.start"); step=$(( (TOTAL - S + 7) / 8 ))
part() {
  a=$((S + $1*step)); b=$((a + step - 1)); [ $b -ge $TOTAL ] && b=$((TOTAL-1))
  p="$F.part$1"; touch "$p"
  for try in $(seq 50); do
    have=$(size "$p"); [ $have -ge $((b-a+1)) ] && return 0
    curl -fsS --speed-limit 1000 --speed-time 60 -r $((a+have))-$b $U -w '%{stderr}%{http_code}\n' >> "$p"
    sleep 10
  done
  return 1
}
# a server that ignored the range would send the whole file, so check before starting
[ "$(curl -s -r 100-199 -o /dev/null -w '%{http_code}' $U)" = 206 ] || { echo "no range support"; exit 1; }
pids=(); for i in 0 1 2 3 4 5 6 7; do part $i & pids+=($!); done
for p in "${pids[@]}"; do wait $p || { echo "a piece failed; rerun"; exit 1; }; done
truncate -s $S "$F"
cat "$F".part[0-7] >> "$F"
[ $(size "$F") = $TOTAL ] || { echo "size wrong"; exit 1; }
rm "$F".part[0-7] "$F.start"; echo "download complete: $TOTAL bytes"
