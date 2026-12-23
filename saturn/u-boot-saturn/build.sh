#!/bin/bash
# SPDX-License-Identifier: GPL-2.0+
set -euo pipefail
cd "$(dirname "$0")"
mode=${1:-ram}
case "$mode" in
	ram|bl33) ;;
	*) echo 'Usage: build.sh [ram|bl33]' >&2; exit 2 ;;
esac
base=$PWD
root=$(realpath ../..)
src=${UBOOT_TARBALL:-$root/dl/u-boot-2024.01.tar.bz2}
echo "b99611f1ed237bf3541bdc8434b68c96a6e05967061f992443cb30aabebef5b3  $src" | sha256sum -c -
export STAGING_DIR=${STAGING_DIR:-$root/staging_dir}
if [[ -z ${CROSS_COMPILE:-} ]]; then
	compilers=("$STAGING_DIR"/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc)
	[[ ${#compilers[@]} == 1 && -x ${compilers[0]} ]] || { echo 'Set CROSS_COMPILE' >&2; exit 1; }
	export CROSS_COMPILE=${compilers[0]%gcc}
fi
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1704672000}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar -xjf "$src" -C "$work" --strip-components=1
patch -d "$work" -p1 < saturn.patch
cp -r overlay/. "$work/"
cd "$work"
if [[ $mode == bl33 ]]; then
	sed -i 's/^CONFIG_SYS_LOAD_ADDR=.*/CONFIG_SYS_LOAD_ADDR=0x81000000/; /CONFIG_AUTOBOOT is not set/d; /CONFIG_SYS_PROMPT=/d' configs/saturn_ram_defconfig
	cat >>configs/saturn_ram_defconfig <<'EOF'
CONFIG_SATURN_BL33=y
CONFIG_SYS_PROMPT="Saturn-BL33> "
CONFIG_AUTOBOOT=y
CONFIG_BOOTDELAY=3
CONFIG_USE_BOOTCOMMAND=y
CONFIG_BOOTCOMMAND="slotboot auto"
EOF
fi
make saturn_ram_defconfig
make -j"${JOBS:-8}" HOSTCFLAGS="-O2 -std=gnu17" u-boot.bin
test "$(stat -c %s u-boot.bin)" -le 1048576
grep -q '^CONFIG_ENV_IS_NOWHERE=y' .config
grep -q "^CONFIG_DM_ETH=y" .config
grep -q "^CONFIG_CMD_TFTPBOOT=y" .config
grep -q "^CONFIG_TFTP_PORT=y" .config
if grep -Eq '^CONFIG_(MTD|CMD_SAVEENV|CMD_FLASH|CMD_NAND)=y' .config; then exit 1; fi
if [[ $mode == bl33 ]]; then
	grep -qx CONFIG_SATURN_BL33=y .config
	grep -qx 'CONFIG_BOOTCOMMAND="slotboot auto"' .config
	grep -qx CONFIG_BOOTDELAY=3 .config
	size=$(stat -c %s u-boot.bin)
	(( size > 0 && size % 4 == 0 && size + 128 <= 0x44150 ))
	"${CROSS_COMPILE}gcc" -EL -mabi=32 -march=mips32 -mno-abicalls -fno-pic \
		-Iarch/mips/include -DIMAGE_SIZE="$size" -c "$base/bl33.S" -o bl33.o
	"${CROSS_COMPILE}objcopy" -O binary -j .bl33 bl33.o bl33.unsigned.bin
	test "$(stat -c %s bl33.unsigned.bin)" -eq "$((size + 128))"
	mkdir -p "$base/out/bl33"
	cp u-boot u-boot.bin .config bl33.unsigned.bin "$base/out/bl33/"
	cd "$base/out/bl33"
	sha256sum bl33.unsigned.bin u-boot.bin > SHA256SUMS
	cat SHA256SUMS
	exit 0
fi
mkdir -p "$base/out"
cp u-boot u-boot.bin .config "$base/out/"
cd "$base/out"
sha256sum u-boot.bin > SHA256SUMS
cat SHA256SUMS
