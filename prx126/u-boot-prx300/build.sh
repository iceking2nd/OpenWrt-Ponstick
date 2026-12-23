#!/bin/bash
# SPDX-License-Identifier: GPL-2.0+
set -euo pipefail
cd "$(dirname "$0")"
base=$PWD
root=$(realpath ../..)
src=${UBOOT_TARBALL:-$root/dl/u-boot-2024.01.tar.bz2}
echo "b99611f1ed237bf3541bdc8434b68c96a6e05967061f992443cb30aabebef5b3  $src" | sha256sum -c -
export STAGING_DIR=${STAGING_DIR:-$root/staging_dir}
if [[ -z ${CROSS_COMPILE:-} ]]; then
	compilers=("$STAGING_DIR"/toolchain-mips_24kc_gcc-15.*/bin/mips-openwrt-linux-gcc)
	[[ ${#compilers[@]} == 1 && -x ${compilers[0]} ]] || { echo 'Set CROSS_COMPILE' >&2; exit 1; }
	export CROSS_COMPILE=${compilers[0]%gcc}
fi
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1704672000}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar -xjf "$src" -C "$work" --strip-components=1
patch -d "$work" -p1 < prx126.patch
cp -r overlay/. "$work/"
cd "$work"
make prx126_ram_defconfig
make -j"${JOBS:-8}" HOSTCFLAGS="-O2 -std=gnu17" u-boot.bin
test "$(stat -c %s u-boot.bin)" -le 1048576
grep -q '^CONFIG_ENV_IS_NOWHERE=y' .config
grep -q '^CONFIG_SYS_BIG_ENDIAN=y' .config
grep -q '^CONFIG_CPU_MIPS32_R2=y' .config
if grep -Eq '^CONFIG_(NET|MTD|CMD_SAVEENV|CMD_FLASH|CMD_NAND|CMD_MEMORY|CMD_GO|CMD_BOOTM)=y' .config; then exit 1; fi
mkdir -p "$base/out"
cp u-boot u-boot.bin .config "$base/out/"
cd "$base/out"
make -C "$root/target/linux/lantiq/prx300/bootcore" BUILD_DIR="$work/core-out" \
	CROSS_COMPILE="$CROSS_COMPILE" MKIMAGE="$STAGING_DIR/host/bin/mkimage"
cp "$work/core-out/bootcore.uimg" .
python3 ../cold.py
"$STAGING_DIR/host/bin/mkimage" -A mips -O linux -T script -C none \
	-a 0 -e 0 -n "PRX126 SFP stock handoff" -d ../handoff.cmd handoff.scr
sha256sum u-boot.bin bootcore.uimg sfp466.ddr handoff.scr > SHA256SUMS
cat SHA256SUMS
