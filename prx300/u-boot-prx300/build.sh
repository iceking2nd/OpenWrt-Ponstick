#!/bin/bash
# SPDX-License-Identifier: GPL-2.0+
# Build mainline U-Boot 2026.10 for MaxLinear PRX126 SFP+ PON (mips32r2 BE).
# Produces:
#   out/u-boot.bin           raw U-Boot binary (load/entry 0xa0400000)
#   out/u-boot-prx300.uimg   LZMA uImage ready for mtd0 @ 0xf800 (preserving 62 KiB SPL)
#   out/u-boot               ELF with symbols
#   out/SHA256SUMS
set -euo pipefail
cd "$(dirname "$0")"
base=$PWD
root=$(realpath ../..)

src=${UBOOT_TARBALL:-}
if [[ -z $src ]]; then
	for cand in \
		"$root/dl/u-boot-2026.10.tar.bz2" \
		"$root/../openwrt_snapshot_saturn/dl/u-boot-2026.10.tar.bz2" \
		"$root/../package_download/u-boot-2026.10.tar.bz2"; do
		if [[ -f $cand ]]; then
			src=$cand
			break
		fi
	done
fi
[[ -f $src ]] || { echo "u-boot-2026.10.tar.bz2 not found; set UBOOT_TARBALL" >&2; exit 1; }
echo "3f856da3cbbc93af51ff95fde18588a348b4a26723b01d9841e999d988481015  $src" | sha256sum -c -

export STAGING_DIR=${STAGING_DIR:-$root/staging_dir}
if [[ -z ${CROSS_COMPILE:-} ]]; then
	compilers=("$STAGING_DIR"/toolchain-mips_24kc_gcc-15.*/bin/mips-openwrt-linux-gcc \
	           "$STAGING_DIR"/toolchain-mips_24kc_*/bin/mips-openwrt-linux-gcc)
	for c in "${compilers[@]}"; do
		if [[ -x $c ]]; then
			export CROSS_COMPILE=${c%gcc}
			break
		fi
	done
fi
[[ -n ${CROSS_COMPILE:-} && -x "${CROSS_COMPILE}gcc" ]] || { echo "Set CROSS_COMPILE" >&2; exit 1; }

if [[ -n ${SOURCE_DATE_EPOCH:-} ]]; then
	export SOURCE_DATE_EPOCH
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

tar -xjf "$src" -C "$work" --strip-components=1
patch -d "$work" -p1 < prx300.patch
cp -r overlay/. "$work/"
cd "$work"

make prx126_defconfig
make -j"${JOBS:-8}" HOSTCFLAGS="-O2 -std=gnu17" u-boot.bin

raw_size=$(stat -c %s u-boot.bin)
echo "Built u-boot.bin: $raw_size bytes"

# Compress with exact PRX300 SPL LZMA1 parameters (lc=3, lp=0, pb=2, dict=8 MiB,
# explicit 64-bit little-endian uncompressed length, no end marker) matching stock SPL.
python3 - "$work/u-boot.bin" "$work/u-boot.lzma" <<'PY'
import lzma, struct, sys
raw = open(sys.argv[1], "rb").read()
comp = lzma.compress(
    raw,
    format=lzma.FORMAT_RAW,
    filters=[dict(id=lzma.FILTER_LZMA1, dict_size=8388608, lc=3, lp=0, pb=2)],
)
hdr = bytes.fromhex("5d00008000") + struct.pack("<Q", len(raw))
open(sys.argv[2], "wb").write(hdr + comp)
PY

mkimage=${MKIMAGE:-$STAGING_DIR/host/bin/mkimage}
[[ -x $mkimage ]] || mkimage=$work/tools/mkimage
"$mkimage" -A mips -O linux -T firmware -C lzma \
	-a 0xa0400000 -e 0xa0400000 \
	-n "PRX126 U-Boot 2026.10" \
	-d "$work/u-boot.lzma" "$work/u-boot-prx300.uimg"

uimg_size=$(stat -c %s "$work/u-boot-prx300.uimg")
echo "Packed u-boot-prx300.uimg: $uimg_size bytes (limit: $((0x100000 - 0xf800)) bytes)"
(( uimg_size > 64 && uimg_size <= 0x100000 - 0xf800 ))

mkdir -p "$base/out"
cp u-boot u-boot.bin u-boot-prx300.uimg .config "$base/out/"
cd "$base/out"
sha256sum u-boot.bin u-boot-prx300.uimg > SHA256SUMS
cat SHA256SUMS
