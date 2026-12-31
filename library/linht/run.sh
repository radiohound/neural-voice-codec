#!/bin/sh
# NeuralVoice speed and sound test for a 64-bit ARM Linux board (made for LinHT). Nothing is installed, no root, no radio, no sound card.
#   ./run.sh         writes results.txt and three WAV files beside it. Takes under a few minutes.
cd "$(dirname "$0")" || exit 1
now() { cut -d' ' -f1 /proc/uptime; }
{
  echo "NeuralVoice test"; uname -srm
  grep -m1 -E "^CPU part" /proc/cpuinfo; grep -c ^processor /proc/cpuinfo | sed 's/^/processors: /'
  cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null | sed 's/^/clock kHz at start: /'
  grep -E "MemTotal|MemAvailable" /proc/meminfo
  for step in "encode:./nvtool encode clip.wav clip.nv" "decode-small:./nvtool decode clip.nv small.wav" "decode-full:./nvtool-full decode clip.nv full.wav"; do
    name=${step%%:*}; cmd=${step#*:}
    t0=$(now); out=$($cmd) || { echo "$name FAILED"; continue; }; t1=$(now)
    sec=$(echo "$out" | sed 's/.*, \([0-9.]*\) s/\1/')
    awk -v n="$name" -v a="$t0" -v b="$t1" -v s="$sec" 'BEGIN { printf "%-13s %.2f s for %.1f s of speech: %.1f%% of real time\n", n, b-a, s, 100*(b-a)/s }'
  done
} 2>&1 | tee results.txt
