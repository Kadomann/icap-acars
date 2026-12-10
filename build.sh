#!/bin/sh
# Build ACARS.APP (IC-705) with the Arm GNU toolchain (arm-none-eabi-gcc) and python3.
# ACARS_MODE="" sh build.sh builds without the decoder-mode registration (ACAR on the RTTY button).
# Flags as in the ICAP SDK (examples/hello/build.sh, apps/digi-common/flags.sh).
set -e
cd "$(dirname "$0")"
T=sdk
GCC=${GCC:-arm-none-eabi-gcc}
PY=${PYTHON:-python3}
CF="-mcpu=cortex-a9 -marm -mfpu=neon-vfpv3 -mfloat-abi=hard -O2 -ffreestanding -nostdlib -fno-builtin \
    -fno-pic -mword-relocations -fno-common -fno-tree-loop-distribute-patterns -fno-section-anchors \
    -fno-math-errno -Wall -Wextra -Wno-unused-parameter -I$T -Isrc"
LF="-nostdlib -T $T/app.ld -Wl,--emit-relocs -Wl,--no-dynamic-linker"
mkdir -p build/arm
OBJS=""
$GCC $CF -c $T/icap_start.S -o build/arm/icap_start.o
for f in acars_app acars_rx acars_msg rxhist country util; do
    $GCC $CF -c src/$f.c -o build/arm/$f.o
    OBJS="$OBJS build/arm/$f.o"
done
$GCC $CF $LF build/arm/icap_start.o $OBJS -lgcc -o build/arm/acars.elf
$PY $T/mkapp.py build/arm/acars.elf ACARS.APP --name ACARS --models 1 --stack 8192 --abi 3 --background ${ACARS_MODE:---mode ACAR:keep}
arm-none-eabi-size build/arm/acars.elf 2>/dev/null || true
ls -l ACARS.APP
