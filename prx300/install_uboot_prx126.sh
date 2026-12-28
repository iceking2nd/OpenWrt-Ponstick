#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
# Safe SPL-preserving U-Boot 2026.10 installer & offline combiner for MaxLinear PRX126.
#
# ALWAYS preserves the stick's own 62 KiB SPL (0x0000..0xf7ff) so board-specific
# DDR calibration/timings are never modified.
#
# Usage:
#   sh install_uboot_prx126.sh --validate u-boot-prx300.uimg
#   sh install_uboot_prx126.sh --combine <orig_mtd0.bin> <u-boot-prx300.uimg> <out_mtd0.bin>
#   sh install_uboot_prx126.sh [--yes] <u-boot-prx300.uimg>   (run on PRX126)
set -eu

SPL_SIZE=63488       # 0xf800 (62 KiB)
MTD0_SIZE=1048576    # 0x100000 (1 MiB)
MAX_UIMG=$((MTD0_SIZE - SPL_SIZE))

die() { echo "ERROR: $*" >&2; exit 1; }

be32_at() {
	# Read big-endian uint32 at decimal byte offset $2 from file $1
	dd if="$1" bs=1 skip="$2" count=4 2>/dev/null | od -An -tx1 | tr -d ' \n'
}

validate_uimg() {
	local f="$1" sz magic load ep flags
	[ -f "$f" ] || die "File not found: $f"
	sz=$(wc -c < "$f" | tr -d ' ')
	[ "$sz" -gt 128 ] && [ "$sz" -le "$MAX_UIMG" ] || die "Invalid uImage size: $sz (max $MAX_UIMG)"
	magic=$(be32_at "$f" 0)
	[ "$magic" = "27051956" ] || die "Bad uImage magic: $magic (expected 27051956)"
	load=$(be32_at "$f" 16)
	ep=$(be32_at "$f" 20)
	[ "$load" = "a0400000" ] && [ "$ep" = "a0400000" ] || die "Unexpected load/entry: $load / $ep (expected a0400000)"
	flags=$(be32_at "$f" 28)
	[ "$flags" = "05050503" ] || die "Unexpected os/arch/type/comp: $flags (expected 05050503 = u-boot/mips/firmware/lzma)"
	echo "Validated $f ($sz bytes, load=0xa0400000, MIPS LZMA firmware uImage)"
}

validate_spl() {
	local f="$1" sz ch
	[ -f "$f" ] || die "SPL source not found: $f"
	sz=$(wc -c < "$f" | tr -d ' ')
	[ "$sz" -ge "$SPL_SIZE" ] || die "SPL source too small: $sz < $SPL_SIZE"
	ch=$(be32_at "$f" 8)
	[ "$ch" = "aa0055ff" ] || die "Invalid PRX300 SPL CH header at +0x08: $ch (expected aa0055ff)"
}

combine_mtd0() {
	local spl_src="$1" uimg="$2" out="$3"
	validate_spl "$spl_src"
	validate_uimg "$uimg"
	local usz raw_end pad_end pad_len
	usz=$(wc -c < "$uimg" | tr -d ' ')
	raw_end=$((SPL_SIZE + usz))
	pad_end=$(( (raw_end + 2047) / 2048 * 2048 ))
	pad_len=$((pad_end - raw_end))
	dd if="$spl_src" of="$out" bs=1 count="$SPL_SIZE" 2>/dev/null
	dd if="$uimg" of="$out" bs=1 seek="$SPL_SIZE" conv=notrunc 2>/dev/null
	if [ "$pad_len" -gt 0 ]; then
		tr '\000' '\377' < /dev/zero | dd of="$out" bs=1 seek="$raw_end" count="$pad_len" conv=notrunc 2>/dev/null
	fi
	echo "Combined $out ($pad_end bytes, page-aligned: 62 KiB original SPL + $usz B U-Boot 2026.10 @ 0xf800)"
	if command -v sha256sum >/dev/null 2>&1; then
		sha256sum "$out"
	fi
}

case "${1:-}" in
	--validate)
		[ $# -eq 2 ] || die "Usage: $0 --validate <u-boot-prx300.uimg>"
		validate_uimg "$2"
		exit 0
		;;
	--combine)
		[ $# -eq 4 ] || die "Usage: $0 --combine <orig_mtd0.bin> <u-boot-prx300.uimg> <out_mtd0.bin>"
		combine_mtd0 "$2" "$3" "$4"
		exit 0
		;;
	-h|--help|"")
		sed -n '2,12p' "$0"
		exit 0
		;;
esac

YES=0
if [ "$1" = "--yes" ] || [ "$1" = "-y" ]; then
	YES=1
	shift
fi
UIMG="${1:-}"
[ -n "$UIMG" ] || die "Missing u-boot-prx300.uimg argument"
validate_uimg "$UIMG"

# Verify running on PRX126
grep -q '"uboot"' /proc/mtd 2>/dev/null || die "mtd0 'uboot' not found in /proc/mtd"
grep -q '"system_sw"' /proc/mtd 2>/dev/null || die "Not a PRX126/PRX300 stick (system_sw missing)"

TMPDIR=$(mktemp -d /tmp/prx-uboot.XXXXXX)
trap 'rm -rf "$TMPDIR"' EXIT

echo "Backing up current /dev/mtd0 -> /tmp/prx126_mtd0_backup.bin ..."
dd if=/dev/mtd0 of=/tmp/prx126_mtd0_backup.bin bs=65536 count=16 2>/dev/null
combine_mtd0 /tmp/prx126_mtd0_backup.bin "$UIMG" "$TMPDIR/new_mtd0.bin"

if [ ! -w /dev/mtd0 ] || grep -qE '^mtd0:.*read-only' /proc/mtd 2>/dev/null; then
	echo ""
	echo "NOTE: /dev/mtd0 is currently read-only in Linux kernel DTS."
	echo "Combined SPL-preserving image saved to: /tmp/prx126_new_mtd0.bin"
	cp "$TMPDIR/new_mtd0.bin" /tmp/prx126_new_mtd0.bin
	echo "You can flash it from U-Boot TFTP via:"
	echo "  tftpboot 0x82000000 prx126_new_mtd0.bin && nand erase 0 0x100000 && nand write 0x82000000 0 \${filesize}"
	exit 0
fi

if [ "$YES" -ne 1 ]; then
	printf "Flash new U-Boot 2026.10 (preserving 62 KiB SPL) to /dev/mtd0? [y/N] "
	read -r ans
	[ "$ans" = "y" ] || [ "$ans" = "Y" ] || die "Aborted"
fi

mtd write "$TMPDIR/new_mtd0.bin" uboot || die "mtd write uboot failed"
NEW_SZ=$(wc -c < "$TMPDIR/new_mtd0.bin" | tr -d ' ')
dd if=/dev/mtd0 bs=1 count="$NEW_SZ" 2>/dev/null > "$TMPDIR/verify.bin"
cmp -s "$TMPDIR/new_mtd0.bin" "$TMPDIR/verify.bin" || die "FATAL: mtd0 readback mismatch! Restore /tmp/prx126_mtd0_backup.bin BEFORE rebooting!"
echo "SUCCESS: mtd0 flashed and byte-for-byte verified ($NEW_SZ bytes, original SPL intact)."
