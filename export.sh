#!/bin/bash
# Exports a small model to the C weights the device tests build with (tdeckdec/src/fargan_data.c and .h), 8-bit.
# Needs ./setup.sh run first (for opus/) and venv/ with torch. Usage: ./export.sh [model.pth]
set -e
cd "$(dirname "$0")"; R=$PWD; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
M=${1:-models/small-pass100.pth}; PY=${PYTHON:-venv/bin/python}
# Opus's export tool, told the size of the model
sed -e "s|^sys.path.append(os.path.join(os.path.split(__file__)\[0\], '../weight-exchange'))|sys.path.insert(0, '$R/train'); sys.path.append('$R/opus/dnn/torch/weight-exchange')|" \
    -e "s|\*\*saved_gen\['model_kwargs'\])|**saved_gen['model_kwargs'], size='small')|" \
    -e "s|strict=False)|strict=True)|" opus/dnn/torch/fargan/dump_fargan_weights.py > "$W/dump.py"
"$PY" "$W/dump.py" "$M" "$W/out" --quantize
cp "$W/out/fargan_data.c" "$W/out/fargan_data.h" tdeckdec/src/
echo "Wrote tdeckdec/src/fargan_data.c and .h from $M"
