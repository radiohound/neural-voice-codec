#!/bin/bash
# Makes a zip of the library with its sources completed, so a PlatformIO project can depend on one version of it without running setup.sh:
#   lib_deps = <address of the zip>
# Run ../setup.sh once first. Usage: ./package.sh   -> dist/NeuralVoice-<version>.zip
set -e
cd "$(dirname "$0")"
./assemble.sh
V=$(python3 -c "import json; print(json.load(open('library.json'))['version'])")
T=$(mktemp -d); D="$T/NeuralVoice"; OUT="$PWD/dist/NeuralVoice-$V.zip"
mkdir -p "$D/src" dist
cp library.json README.md "$D/"
cp -R include "$D/include"
cp src/*.c src/*.cpp src/*.h "$D/src/"
cp -R src/codec "$D/src/codec"
cp ../LICENSE ../OPUS-COPYING "$D/"
rm -f "$OUT"; (cd "$D" && zip -qr "$OUT" .); rm -rf "$T"
echo "$OUT"
