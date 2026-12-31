#!/bin/bash
# Nucleo-H753ZI encoder timing. As build.sh, plus ../tdeckenc (lvn.c, tables.bin, bench.s16) and ../venv for numpy.
set -e
cd "$(dirname "$0")"; : "${CMSIS:?set CMSIS to the CMSIS folder}"
O=build/enc; mkdir -p $O; ../venv/bin/python -I make_enc.py
F="-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O3 -ffast-math -fsingle-precision-constant -w -ffunction-sections -fdata-sections
 -DSTM32H743xx -DHAVE_CONFIG_H -DFLOAT_APPROX=1 -I../tdeckdec/src -I../s3bench/src -I$CMSIS/Include -I$CMSIS/Device/ST/STM32H7xx/Include"
objs=
for f in enc.c startup.c nnet_m7.c build/lvn_m7.c encdata.s ../tdeckdec/src/fargan.c ../tdeckdec/src/fargan_data.c $(ls ../s3bench/src/*.c | grep -v -E '/(fargan|fargan_data|nnet_default)\.c$'); do
  o=$O/$(basename "${f%.*}").o; arm-none-eabi-gcc $F -c "$f" -o "$o"; objs="$objs $o"
done
arm-none-eabi-gcc $F $objs -T link_enc.ld -nostartfiles --specs=nano.specs --specs=nosys.specs -u _printf_float -Wl,--gc-sections -Wl,--print-memory-usage -o $O/fw.elf -lm
