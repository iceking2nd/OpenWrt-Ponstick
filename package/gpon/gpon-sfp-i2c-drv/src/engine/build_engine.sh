#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# build_engine.sh CC OBJCOPY OUTDIR [c | place] — sfp_i2c_tc.bin (called by the package's Build/Compile and by the kernel's build; also
# usable by hand with the OpenWrt toolchain). Freestanding, absolute (linked at SFP_TC_LINK), no PIC, no DSP, no FPU.
#   (nothing)  what ships: sfp_i2c_tc.S assembled, so the same bytes whatever the compiler
#   c          sfp_i2c_tc.c as the compiler lays it out: the same engine, slower to answer
#   place      after a change of the source: compile it, write sfp_i2c_tc.S anew by place.order (place.py), then build that
set -e
CC=$1; OBJCOPY=$2; OUT=$3; FROM=${4:-S}
D=$(cd "$(dirname "$0")" && pwd)
CFLAGS="-march=mips32r2 -mtune=34kc -Os -G0 -fno-pic -mno-abicalls -mno-dsp -msoft-float -ffreestanding -fno-builtin \
 -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -Wall -Wextra -Werror -std=gnu11"
case $FROM in
S)	;;
c)	$CC $CFLAGS -c -o "$OUT/sfp_i2c_tc.o" "$D/sfp_i2c_tc.c" ;;
place)	$CC $CFLAGS -S -o "$OUT/compiled.s" "$D/sfp_i2c_tc.c"
	$CC $CFLAGS -c -o "$OUT/compiled.o" "$OUT/compiled.s"
	$OBJCOPY -O binary --only-section=.text "$OUT/compiled.o" "$OUT/compiled.text"
	python3 "$D/place.py" "$OUT/compiled.s" "$OUT/compiled.text" "$D/place.order" "$OUT/sfp_i2c_tc.S"
	cat "$OUT/sfp_i2c_tc.S" > "$D/sfp_i2c_tc.S" ;;
*)	echo "build_engine.sh: $FROM: not c or place" >&2; exit 3 ;;
esac
[ "$FROM" = c ] || $CC $CFLAGS -c -o "$OUT/sfp_i2c_tc.o" "$D/sfp_i2c_tc.S"
$CC $CFLAGS -c -o "$OUT/start.o" "$D/start.S"
$CC $CFLAGS -nostdlib -nostartfiles -Wl,-T,"$D/engine.ld" -Wl,--build-id=none -Wl,-z,norelro -o "$OUT/sfp_i2c_tc.elf" \
 "$OUT/start.o" "$OUT/sfp_i2c_tc.o"
$OBJCOPY -O binary --only-section=.text --only-section=.rodata --only-section=.data "$OUT/sfp_i2c_tc.elf" "$OUT/sfp_i2c_tc.bin"
