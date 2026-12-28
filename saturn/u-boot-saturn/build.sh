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
src=${UBOOT_TARBALL:-$root/dl/u-boot-2026.10.tar.bz2}
echo "3f856da3cbbc93af51ff95fde18588a348b4a26723b01d9841e999d988481015  $src" | sha256sum -c -
export STAGING_DIR=${STAGING_DIR:-$root/staging_dir}
if [[ -z ${CROSS_COMPILE:-} ]]; then
	compilers=("$STAGING_DIR"/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc)
	[[ ${#compilers[@]} == 1 && -x ${compilers[0]} ]] || { echo 'Set CROSS_COMPILE' >&2; exit 1; }
	export CROSS_COMPILE=${compilers[0]%gcc}
fi
if [[ -n ${SOURCE_DATE_EPOCH:-} ]]; then
	export SOURCE_DATE_EPOCH
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar -xjf "$src" -C "$work" --strip-components=1
patch -d "$work" -p1 < saturn.patch
cp -r overlay/. "$work/"
cd "$work"
if [[ $mode == bl33 ]]; then
	sed -i 's/^CONFIG_SYS_LOAD_ADDR=.*/CONFIG_SYS_LOAD_ADDR=0x81000000/; s/^CONFIG_ENV_SIZE=.*/CONFIG_ENV_SIZE=0x20000/; /CONFIG_AUTOBOOT is not set/d; /CONFIG_SYS_PROMPT=/d; /CONFIG_CMD_SAVEENV is not set/d; /CONFIG_ENV_IS_NOWHERE=y/d' configs/saturn_ram_defconfig
	cat >>configs/saturn_ram_defconfig <<'EOF'
CONFIG_SATURN_BL33=y
CONFIG_SYS_PROMPT="Saturn-BL33> "
CONFIG_AUTOBOOT=y
CONFIG_BOOTDELAY=3
CONFIG_USE_BOOTCOMMAND=y
CONFIG_BOOTCOMMAND="slotboot auto"
CONFIG_ENV_REDUNDANT=y
CONFIG_CMD_SAVEENV=y
# CONFIG_ENV_IS_NOWHERE is not set
EOF
fi
make saturn_ram_defconfig
make -j"${JOBS:-8}" HOSTCFLAGS="-O2 -std=gnu17" u-boot.bin
test "$(stat -c %s u-boot.bin)" -le 1048576
if [[ $mode == ram ]]; then
	grep -q '^CONFIG_ENV_IS_NOWHERE=y' .config
else
	! grep -q '^CONFIG_ENV_IS_DEFAULT=y' .config
fi
grep -q "^CONFIG_DM_ETH=y" .config
grep -q "^CONFIG_CMD_TFTPBOOT=y" .config
grep -q "^CONFIG_NET_TFTP_VARS=y" .config
if grep -Eq '^CONFIG_(MTD|CMD_FLASH|CMD_NAND)=y' .config; then exit 1; fi
if [[ $mode == ram ]] && grep -q '^CONFIG_CMD_SAVEENV=y' .config; then exit 1; fi
if [[ $mode == bl33 ]]; then
	grep -qx CONFIG_SATURN_BL33=y .config
	grep -qx 'CONFIG_BOOTCOMMAND="slotboot auto"' .config
	grep -qx CONFIG_BOOTDELAY=3 .config
	grep -qx CONFIG_ENV_SIZE=0x20000 .config
	grep -qx CONFIG_ENV_REDUNDANT=y .config
	grep -qx CONFIG_CMD_SAVEENV=y .config
	size=$(stat -c %s u-boot.bin)
	(( size > 0 && size % 4 == 0 && size + 256 + 64 <= 0x60000 ))
	"${CROSS_COMPILE}gcc" -EL -mabi=32 -march=mips32 -mno-abicalls -fno-pic \
		-Iarch/mips/include -DIMAGE_SIZE="$size" -c "$base/bl33.S" -o bl33.o
	"${CROSS_COMPILE}objcopy" -O binary -j .bl33 bl33.o bl33.unsigned.bin
	test "$(stat -c %s bl33.unsigned.bin)" -eq "$((size + 256))"
	mkimage=${MKIMAGE:-$STAGING_DIR/host/bin/mkimage}
	[[ -x $mkimage ]] || mkimage=$(command -v mkimage)
	"$mkimage" -A mips -O u-boot -T standalone -C none \
		-a 0xa4800000 -e 0xa4800000 \
		-n "Saturn Open-Source U-Boot" \
		-d bl33.unsigned.bin bl33.uimage
	test "$(stat -c %s bl33.uimage)" -eq "$((size + 256 + 64))"
	mkdir -p "$base/out/bl33"
	cp u-boot u-boot.bin .config bl33.unsigned.bin bl33.uimage "$base/out/bl33/"
	cd "$base/out/bl33"
	sha256sum bl33.unsigned.bin bl33.uimage u-boot.bin > SHA256SUMS
	cat SHA256SUMS
	exit 0
fi
mkdir -p "$base/out"
cp u-boot u-boot.bin .config "$base/out/"
cd "$base/out"
sha256sum u-boot.bin > SHA256SUMS
cat SHA256SUMS
