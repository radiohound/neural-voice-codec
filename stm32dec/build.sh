#!/bin/bash
# Nucleo-H753ZI decoder timing. Needs ../s3bench/src (Opus sources), ../tdeckdec (fargan.c, the exported small model, clip.f32)
# and CMSIS headers: CMSIS=<OpenRTX checkout>/platform/mcu/CMSIS ./build.sh
set -e
cd "$(dirname "$0")"; : "${CMSIS:?set CMSIS to the CMSIS folder}"
O=build; mkdir -p $O
F="-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O3 -ffast-math -fsingle-precision-constant -w -ffunction-sections -fdata-sections
 -DSTM32H743xx -DHAVE_CONFIG_H -DFLOAT_APPROX=1 -I../tdeckdec/src -I../s3bench/src -I$CMSIS/Include -I$CMSIS/Device/ST/STM32H7xx/Include"
objs=
for f in main.c startup.c nnet_m7.c clip.s ../tdeckdec/src/fargan.c ../tdeckdec/src/fargan_data.c $(ls ../s3bench/src/*.c | grep -v -E '/(fargan|fargan_data|nnet_default)\.c$'); do
  o=$O/$(basename "${f%.*}").o; arm-none-eabi-gcc $F -c "$f" -o "$o"; objs="$objs $o"
done
arm-none-eabi-gcc $F $objs -T link.ld -nostartfiles --specs=nano.specs --specs=nosys.specs -u _printf_float -Wl,--gc-sections -Wl,--print-memory-usage -o $O/fw.elf -lm
