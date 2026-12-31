#!/bin/bash
# Needs arm-none-eabi-gcc and the CMSIS headers: CMSIS=<folder with core_cm7.h> CMSIS_F7=<folder with stm32f746xx.h> ./build.sh
# (PlatformIO's framework-cmsis and framework-arduinoststm32 packages have them). Run ../../../setup.sh first.
# Flash: openocd -f interface/stlink.cfg -f target/stm32f7x.cfg -c "program build/fw.elf verify reset exit"
set -e
cd "$(dirname "$0")"; : "${CMSIS:?set CMSIS to the folder with core_cm7.h}" "${CMSIS_F7:?set CMSIS_F7 to the folder with stm32f746xx.h}"
L=../..; mkdir -p build
F="-mcpu=cortex-m7 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard -O3 -ffast-math -fsingle-precision-constant -w -ffunction-sections -fdata-sections
 -DSTM32F746xx -DHAVE_CONFIG_H -DFLOAT_APPROX=1 -I$L/include -I$L/src -I$L/src/codec -I$CMSIS -I$CMSIS_F7"
objs=
for f in main.c startup.c $L/src/*.c $L/src/codec/*.c; do
  o=build/$(basename "${f%.c}").o; arm-none-eabi-gcc $F -c "$f" -o "$o"; objs="$objs $o"
done
arm-none-eabi-gcc $F $objs -T link.ld -nostartfiles --specs=nano.specs --specs=nosys.specs -u _printf_float -Wl,--gc-sections -Wl,--print-memory-usage -o build/fw.elf -lm
