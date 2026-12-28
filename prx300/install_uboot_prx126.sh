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

die() { echo "" >&2; echo "ERROR: $*" >&2; exit 1; }

show_pct() {
	# show_pct <label> <done_bytes> <total_bytes>
	local label="$1" done="$2" total="$3" pct
	if [ "$total" -le 0 ]; then
		pct=100
	elif [ "$done" -ge "$total" ]; then
		pct=100
	else
		pct=$((done * 100 / total))
	fi
	printf "\r%s: %3d%% (%d/%d bytes)" "$label" "$pct" "$done" "$total" >&2
}

be32_at() {
	# Read big-endian uint32 at decimal byte offset $2 from file $1
	if command -v hexdump >/dev/null 2>&1; then
		hexdump -v -s "$2" -n 4 -e '4/1 "%02x"' "$1"
	else
		dd if="$1" bs=1 skip="$2" count=4 2>/dev/null | od -An -tx1 | tr -d ' \n'
	fi
}

copy_with_progress() {
	# copy_with_progress <label> <in_file> <out_file> <total_bytes> <block_size>
	local label="$1" inf="$2" outf="$3" total="$4" bs="$5"
	local blocks rem i=0 done_b=0
	blocks=$((total / bs))
	rem=$((total % bs))
	: > "$outf"
	show_pct "$label" 0 "$total"
	{
		while [ "$i" -lt "$blocks" ]; do
			dd bs="$bs" count=1 2>/dev/null
			i=$((i + 1))
			done_b=$((i * bs))
			show_pct "$label" "$done_b" "$total"
		done
		if [ "$rem" -gt 0 ]; then
			dd bs="$rem" count=1 2>/dev/null
			show_pct "$label" "$total" "$total"
		fi
	} < "$inf" > "$outf"
	printf "\n" >&2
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
	local usz raw_end pad_end pad_len bs=16384 blocks rem i=0 done_b=0 out_sz
	usz=$(wc -c < "$uimg" | tr -d ' ')
	raw_end=$((SPL_SIZE + usz))
	pad_end=$(( (raw_end + 2047) / 2048 * 2048 ))
	pad_len=$((pad_end - raw_end))

	show_pct "Combining mtd0 image" 0 "$pad_end"
	dd if="$spl_src" of="$out" bs=1024 count=62 2>/dev/null
	done_b=$SPL_SIZE
	show_pct "Combining mtd0 image" "$done_b" "$pad_end"

	blocks=$((usz / bs))
	rem=$((usz % bs))
	{
		while [ "$i" -lt "$blocks" ]; do
			dd bs="$bs" count=1 2>/dev/null
			i=$((i + 1))
			done_b=$((SPL_SIZE + i * bs))
			show_pct "Combining mtd0 image" "$done_b" "$pad_end"
		done
		if [ "$rem" -gt 0 ]; then
			dd bs="$rem" count=1 2>/dev/null
			done_b=$raw_end
			show_pct "Combining mtd0 image" "$done_b" "$pad_end"
		fi
	} < "$uimg" >> "$out"

	if [ "$pad_len" -gt 0 ]; then
		dd if=/dev/zero bs="$pad_len" count=1 2>/dev/null | tr '\000' '\377' >> "$out"
	fi
	show_pct "Combining mtd0 image" "$pad_end" "$pad_end"
	printf "\n" >&2

	out_sz=$(wc -c < "$out" | tr -d ' ')
	[ "$out_sz" -eq "$pad_end" ] || die "Combined image size mismatch: $out_sz != $pad_end"
	echo "Combined $out ($pad_end bytes, page-aligned: 62 KiB original SPL + $usz B U-Boot 2026.10 @ 0xf800)"
	if command -v sha256sum >/dev/null 2>&1; then
		sha256sum "$out"
	fi
}

is_mtd0_ro() {
	[ ! -w /dev/mtd0 ] && return 0
	if [ -r /sys/class/mtd/mtd0/flags ]; then
		local fl
		fl=$(cat /sys/class/mtd/mtd0/flags 2>/dev/null || echo 0)
		# MTD_WRITEABLE = 0x400
		[ $((fl & 0x400)) -eq 0 ] && return 0
	fi
	return 1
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
copy_with_progress "Backing up /dev/mtd0" /dev/mtd0 /tmp/prx126_mtd0_backup.bin "$MTD0_SIZE" 65536
combine_mtd0 /tmp/prx126_mtd0_backup.bin "$UIMG" "$TMPDIR/new_mtd0.bin"

if is_mtd0_ro; then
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

NEW_SZ=$(wc -c < "$TMPDIR/new_mtd0.bin" | tr -d ' ')
echo "Flashing /dev/mtd0 ($NEW_SZ bytes)..."
show_pct "Writing /dev/mtd0" 0 "$NEW_SZ"
if ! mtd write "$TMPDIR/new_mtd0.bin" uboot; then
	cp "$TMPDIR/new_mtd0.bin" /tmp/prx126_new_mtd0.bin
	die "mtd write uboot failed! Combined image preserved at /tmp/prx126_new_mtd0.bin"
fi
show_pct "Writing /dev/mtd0" "$NEW_SZ" "$NEW_SZ"
printf "\n" >&2

copy_with_progress "Verifying /dev/mtd0" /dev/mtd0 "$TMPDIR/verify.bin" "$NEW_SZ" 16384
cmp -s "$TMPDIR/new_mtd0.bin" "$TMPDIR/verify.bin" || die "FATAL: mtd0 readback mismatch! Restore /tmp/prx126_mtd0_backup.bin BEFORE rebooting!"
echo "SUCCESS: mtd0 flashed and byte-for-byte verified ($NEW_SZ bytes, original SPL intact)."
