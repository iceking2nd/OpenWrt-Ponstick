#!/bin/bash
# SPDX-License-Identifier: GPL-2.0+
set -eu
cd "$(dirname "$0")"
export STAGING_DIR=${STAGING_DIR:-$(realpath ../../../staging_dir)}
if [[ -z ${CROSS_COMPILE:-} ]]; then
	cc=("$STAGING_DIR"/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc)
	[[ ${#cc[@]} == 1 && -x ${cc[0]} ]] || exit 1
	CROSS_COMPILE=${cc[0]%gcc}
fi
out=../out/spl
mkdir -p "$out"
compile() { "${CROSS_COMPILE}gcc" -std=gnu11 -EL -march=mips2 -mabi=32 -G0 -Os -Wall -Wextra -Werror \
	-mno-abicalls -fno-pic -fno-pie -ffreestanding -fno-stack-protector -fstack-usage \
	-c "$1" -o "$out/${1%.*}.o"; }
compile ddr.c
# Synthetic SRAM layout for instruction-level tests only.
"${CROSS_COMPILE}ld" -EL -Ttext=0x98000000 -e saturn_ddr_init "$out/ddr.o" -o "$out/ddr-test.elf"
"${CROSS_COMPILE}objcopy" -O binary -j .text -j .rodata "$out/ddr-test.elf" "$out/ddr-test.bin"
"${CROSS_COMPILE}nm" "$out/ddr-test.elf" > "$out/symbols"
"${CROSS_COMPILE}size" "$out/ddr-test.elf"
compile start.S
compile boot.c
"${CROSS_COMPILE}ld" -EL -T sram.ld -Map="$out/sram.map" -o "$out/sram.elf" \
	"$out/start.o" "$out/boot.o" "$out/ddr.o"
"${CROSS_COMPILE}nm" "$out/sram.elf" > "$out/sram.symbols"
"${CROSS_COMPILE}objcopy" -O binary "$out/sram.elf" "$out/sram-test.bin"
"${CROSS_COMPILE}size" "$out/sram.elf"
export CROSS_COMPILE
./build-stock.sh
