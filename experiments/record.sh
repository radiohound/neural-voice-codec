#!/bin/bash
# Records from the Mac's default input to clips/<name>.wav, 16 kHz mono 16 bit. Usage: experiments/record.sh [name]   Ctrl+C stops.
cd "$(dirname "$0")/.." || exit 1
f="clips/${1:-walter}.wav"
[ -e "$f" ] && { echo "$f already exists; give another name"; exit 1; }
echo "Recording to $f. Talk normally. Press Ctrl+C when done."
rec -c 1 -r 16000 -b 16 "$f"
echo; sox "$f" -n stat 2>&1 | grep -E "Length|Maximum amplitude|RMS +amplitude"
