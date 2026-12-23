#!/bin/bash
# SPDX-License-Identifier: GPL-2.0+
# Invoked by build.sh, using only the local, digest-pinned Mbed TLS archive.
set -euo pipefail
cd "$(dirname "$0")"
out=../out/spl
archive=../../../dl/mbedtls-3.6.8.tar.bz2
echo "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b  $archive" | sha256sum -c -
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xjf "$archive" --strip-components=1 -C "$tmp" mbedtls-3.6.8/{include,library}
flags=(-std=gnu11 -Os -EL -march=mips2 -mabi=32 -G0 -mno-abicalls -fno-pic -fno-pie
       -ffreestanding -fno-stack-protector -fstack-usage -ffunction-sections -fdata-sections
       -I. -I"$tmp/include" '-DMBEDTLS_CONFIG_FILE="mbed-config.h"' -DSTOCK_LOADER)
objs=()
for src in "$tmp"/library/{bignum,bignum_core,constant_time,md,memory_buffer_alloc,oid,platform,platform_util,rsa,sha256}.c \
           start.S boot.c ddr.c nand.c verify.c runtime.c; do
	name=${src##*/}
	obj="$out/stock-${name%.*}.o"
	objs+=("$obj")
	warn=()
	[[ $src == /* ]] || warn=(-Wall -Wextra -Werror)
	"${CROSS_COMPILE}gcc" "${flags[@]}" "${warn[@]}" -c "$src" -o "$obj"
done
"${CROSS_COMPILE}ld" -EL --gc-sections -T sram.ld -Map="$out/stock.map" -o "$out/stock.elf" "${objs[@]}"
"${CROSS_COMPILE}nm" "$out/stock.elf" > "$out/stock.symbols"
"${CROSS_COMPILE}objcopy" -O binary "$out/stock.elf" "$out/stock-test.bin"
"${CROSS_COMPILE}size" "$out/stock.elf"
