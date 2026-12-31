#!/bin/bash
# Speech set -> one feature file per part (20 float32 per 10 ms). Each file gets a random gain so the tables cover quiet and loud mics.
cd "$(dirname "$0")/.." || exit 1
mkdir -p data/feat
find data/libri -name '*.flac' | sort > data/files.txt
awk '{print > ("data/part." (NR % 10))}' data/files.txt
one() {
  p="$1"; n=${p##*.}
  while read -r f; do
    sox "$f" -t raw -r 16000 -e signed -b 16 -c 1 - gain -n $(( -(RANDOM % 18) - 1 ))
  done < "$p" > "data/$n.s16"
  opus/fargan_demo -features "data/$n.s16" "data/feat/$n.f32" && rm "data/$n.s16"
}
export -f one
ls data/part.* | xargs -P 10 -I{} bash -c 'one {}'
rm data/part.* data/files.txt
cat data/feat/*.f32 | wc -c
