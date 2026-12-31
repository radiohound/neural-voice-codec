#!/bin/bash
# Needs arm-none-eabi-gcc and the CMSIS headers: CMSIS=<folder holding Include/ and Device/ST/STM32H7xx/> ./build.sh
# (OpenRTX has one at platform/mcu/CMSIS). Run ../../../setup.sh first.
# Flash: openocd -f interface/stlink.cfg -f target/stm32h7x.cfg -c "program build/fw.elf verify reset exit"
set -e
cd "$(dirname "$0")"; : "${CMSIS:?set CMSIS to the CMSIS folder}"
L=../..; mkdir -p build
F="-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O3 -ffast-math -fsingle-precision-constant -w -ffunction-sections -fdata-sections
 -DSTM32H743xx -DHAVE_CONFIG_H -DFLOAT_APPROX=1 -I$L/include -I$L/src -I$L/src/codec -I$CMSIS/Include -I$CMSIS/Device/ST/STM32H7xx/Include"
objs=
for f in main.c startup.c $L/src/*.c $L/src/codec/*.c; do
  o=build/$(basename "${f%.c}").o; arm-none-eabi-gcc $F -c "$f" -o "$o"; objs="$objs $o"
done
arm-none-eabi-gcc $F $objs -T link.ld -nostartfiles --specs=nano.specs --specs=nosys.specs -u _printf_float -Wl,--gc-sections -Wl,--print-memory-usage -o build/fw.elf -lm
